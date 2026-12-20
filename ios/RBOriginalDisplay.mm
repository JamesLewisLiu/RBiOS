#import "RBBridge.h"
#import "RBBm2d.hpp"
#import <MetalKit/MetalKit.h>
#import <QuartzCore/CAMetalLayer.h>
#include "RBLauncherPlatform.hpp"
#include "rb/Binary.hpp"
#include <algorithm>
#include <chrono>
#include <future>

// Only this object touches UIKit. Each run gets a fresh token so a queued
// close from an older startup cannot remove the next run's surface.
@interface RBOriginalDisplay ()
- (BOOL)openWindow:(NSObject *)token;
- (BOOL)installDevice:(id<MTLDevice>)device token:(NSObject *)token;
- (nullable id<CAMetalDrawable>)firstDrawable:(NSObject *)token;
- (BOOL)bindApplication:(NSObject *)token;
- (void)closeWindow:(NSObject *)token;
@end

@implementation RBOriginalDisplay {
    UIView *_container;
    MTKView *_metal;
    NSObject *_owner;
    NSObject *_application;
}
- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    if (self) {
        _displayFraction = 1;
        self.backgroundColor = UIColor.blackColor;
        self.multipleTouchEnabled = YES;
    }
    return self;
}
- (void)setDisplayFraction:(double)fraction {
    _displayFraction = fraction >= 0.5 && fraction <= 1 ? fraction : 1;
    [self setNeedsLayout];
}
- (void)layoutSubviews {
    [super layoutSubviews];
    _container.frame = [RBBridge displayRectIn:self.safeAreaLayoutGuide.layoutFrame fraction:_displayFraction];
    _metal.frame = _container.bounds;
    if (_metal) {
        _metal.drawableSize = CGSizeMake(768,1360);
        UIScreen *screen = self.window.screen ?: UIScreen.mainScreen;
        _metal.preferredFramesPerSecond = MIN(120,screen.maximumFramesPerSecond);
    }
}
- (BOOL)openWindow:(NSObject *)token {
    if (!self.window || _owner) return NO;
    _owner = token;
    _container = [[UIView alloc] initWithFrame:self.bounds];
    _container.backgroundColor = UIColor.blackColor;
    [self addSubview:_container];
    [self setNeedsLayout];
    [self layoutIfNeeded];
    return !CGRectIsEmpty(_container.bounds);
}
- (BOOL)installDevice:(id<MTLDevice>)device token:(NSObject *)token {
    if (_owner != token || !_container || !device) return NO;
    _metal = [[MTKView alloc] initWithFrame:_container.bounds device:device];
    if (!_metal) return NO;
    _metal.paused = YES;
    _metal.autoResizeDrawable = NO;
    _metal.framebufferOnly = YES;
    _metal.userInteractionEnabled = NO;
    _metal.colorPixelFormat = MTLPixelFormatBGRA8Unorm;
    _metal.depthStencilPixelFormat = MTLPixelFormatDepth32Float_Stencil8;
    [_container addSubview:_metal];
    [self setNeedsLayout];
    [self layoutIfNeeded];
    return YES;
}
- (id<CAMetalDrawable>)firstDrawable:(NSObject *)token {
    if (_owner != token || !self.window || !_metal) return nil;
    return _metal.currentDrawable;
}
- (BOOL)bindApplication:(NSObject *)token {
    if (_owner != token || !_metal) return NO;
    _application = token;
    return YES;
}
- (void)closeWindow:(NSObject *)token {
    if (_owner != token) return;
    [_metal releaseDrawables];
    [_container removeFromSuperview];
    _application = nil;
    _owner = nil;
    _container = nil;
    _metal = nil;
}
- (BOOL)applicationBound { return _application != nil && _application == _owner; }
- (CGSize)gameDrawableSize { return _metal ? _metal.drawableSize : CGSizeZero; }
- (NSInteger)requestedFramesPerSecond { return _metal.preferredFramesPerSecond; }
@end

namespace {
using Setup=rb::OriginalDeviceSetup;
using Cancel=std::shared_ptr<std::atomic<bool>>;
class AppleGameDisplay final:public rb::OriginalDisplay {
    __weak RBOriginalDisplay *host_;
    NSObject *token_;
    Cancel cancelled_;
    id<MTLDevice> device_;
    id<MTLCommandQueue> queue_;
    id<MTLRenderPipelineState> pipeline_;
    id<MTLDepthStencilState> depthState_;
    id<MTLTexture> initialDepth_;
    id<MTLTexture> colors_[2]{};
    id<MTLTexture> depths_[2]{};
    id<MTLBuffer> quads_[3]{};
    id<MTLBuffer> readback_;
    std::unique_ptr<rb::AppleBm2d> bm_;
    bool closed_=false;

    bool onMain(BOOL (^work)(RBOriginalDisplay *,NSObject *)) {
        if (cancelled_->load()) throw rb::Error("Game display startup cancelled");
        if (NSThread.isMainThread) return work(host_,token_);
        auto result=std::make_shared<std::promise<bool>>();
        auto future=result->get_future();
        __weak RBOriginalDisplay *host=host_;
        NSObject *token=token_;
        auto cancel=cancelled_;
        dispatch_async(dispatch_get_main_queue(), ^{
            RBOriginalDisplay *display=host;
            result->set_value(!cancel->load() && display && work(display,token));
        });
        // Main-thread shutdown may be joining this owner. Never dispatch_sync
        // from the owner, and never leave queued blocks with stack references.
        while (future.wait_for(std::chrono::milliseconds(20))!=std::future_status::ready)
            if (cancel->load()) throw rb::Error("Game display startup cancelled");
        return future.get();
    }
    id<MTLTexture> makeTarget(bool depth) {
        auto format=depth ? MTLPixelFormatDepth32Float_Stencil8 : MTLPixelFormatBGRA8Unorm;
        MTLTextureDescriptor *desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
            width:Setup::width height:Setup::height mipmapped:NO];
        desc.storageMode=MTLStorageModePrivate;
        desc.usage=depth ? MTLTextureUsageRenderTarget : (MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead);
        return [device_ newTextureWithDescriptor:desc];
    }
  public:
    AppleGameDisplay(RBOriginalDisplay *display,Cancel cancel):host_(display),token_([NSObject new]),cancelled_(std::move(cancel)) {}
    bool openWindow(const rb::OriginalWindow &) override {
        @autoreleasepool {
            return onMain(^BOOL(RBOriginalDisplay *host,NSObject *token){return [host openWindow:token];});
        }
    }
    bool openGraphics() override {
        @autoreleasepool { device_=MTLCreateSystemDefaultDevice();return device_!=nil; }
    }
    bool createDevice(const Setup &,Setup::Request request) override {
        @autoreleasepool {
            // Metal provides a hardware pipeline, not the two Windows
            // software-vertex/reference fallbacks. Do not report those as GPU devices.
            if (request.type!=1 || request.flags!=132) return false;
            queue_=[device_ newCommandQueue];
            id<MTLLibrary> library=[device_ newDefaultLibrary];
            if (!queue_ || !library) return false;
            MTLRenderPipelineDescriptor *desc=[MTLRenderPipelineDescriptor new];
            desc.vertexFunction=[library newFunctionWithName:@"rbOriginalVertex"];
            desc.fragmentFunction=[library newFunctionWithName:@"rbOriginalFragment"];
            if (!desc.vertexFunction || !desc.fragmentFunction) return false;
            auto attachment=desc.colorAttachments[0];
            attachment.pixelFormat=MTLPixelFormatBGRA8Unorm;
            attachment.blendingEnabled=YES;
            attachment.sourceRGBBlendFactor=attachment.sourceAlphaBlendFactor=MTLBlendFactorSourceAlpha;
            attachment.destinationRGBBlendFactor=attachment.destinationAlphaBlendFactor=MTLBlendFactorOneMinusSourceAlpha;
            desc.depthAttachmentPixelFormat=desc.stencilAttachmentPixelFormat=MTLPixelFormatDepth32Float_Stencil8;
            NSError *error=nil;
            pipeline_=[device_ newRenderPipelineStateWithDescriptor:desc error:&error];
            MTLDepthStencilDescriptor *depth=[MTLDepthStencilDescriptor new];
            depth.depthCompareFunction=MTLCompareFunctionAlways;
            depth.depthWriteEnabled=NO;
            depth.frontFaceStencil=[MTLStencilDescriptor new];
            depth.backFaceStencil=[MTLStencilDescriptor new];
            depthState_=[device_ newDepthStencilStateWithDescriptor:depth];
            initialDepth_=makeTarget(true);
            if (!pipeline_ || !depthState_ || !initialDepth_) return false;
            id<MTLDevice> device=device_;
            return onMain(^BOOL(RBOriginalDisplay *host,NSObject *token){return [host installDevice:device token:token];});
        }
    }
    void clearAndPresent(const Setup &) override {
        @autoreleasepool {
            __block id<CAMetalDrawable> drawable=nil;
            const bool acquired=onMain(^BOOL(RBOriginalDisplay *host,NSObject *token){
                drawable=[host firstDrawable:token];return drawable!=nil;
            });
            if (!acquired || drawable.texture.width!=Setup::width || drawable.texture.height!=Setup::height)
                throw rb::Error("Initial Metal drawable unavailable or wrong size");
            auto pass=[MTLRenderPassDescriptor renderPassDescriptor];
            auto color=pass.colorAttachments[0];
            color.texture=drawable.texture;color.loadAction=MTLLoadActionClear;
            color.storeAction=MTLStoreActionStore;color.clearColor=MTLClearColorMake(0,0,0,1);
            pass.depthAttachment.texture=initialDepth_;pass.depthAttachment.loadAction=MTLLoadActionClear;
            pass.depthAttachment.clearDepth=1.0;pass.depthAttachment.storeAction=MTLStoreActionStore;
            pass.stencilAttachment.texture=initialDepth_;pass.stencilAttachment.loadAction=MTLLoadActionDontCare;
            pass.stencilAttachment.storeAction=MTLStoreActionDontCare;
            auto command=[queue_ commandBuffer];
            auto encoder=[command renderCommandEncoderWithDescriptor:pass];
            if (!encoder) throw rb::Error("Cannot encode original Metal clear");
            [encoder setRenderPipelineState:pipeline_];
            [encoder setCullMode:MTLCullModeNone];
            [encoder setDepthStencilState:depthState_];
            const MTLViewport viewport{0,0,Setup::width,Setup::height,0,1};
            [encoder setViewport:viewport];
            [encoder endEncoding];
            [command presentDrawable:drawable];
            [command commit];
            [command waitUntilCompleted];
            if (command.status!=MTLCommandBufferStatusCompleted) throw rb::Error("Original Metal clear failed");
        }
    }
    void createTargets(const Setup &setup) override {
        @autoreleasepool {
            for (unsigned i=0;i<2;++i) {
                colors_[i]=makeTarget(false);depths_[i]=makeTarget(true);
                if (!colors_[i] || !depths_[i]) throw rb::Error("Game render target allocation failed");
            }
            for (unsigned i=0;i<3;++i) {
                const auto &quad=i<2 ? setup.textures[i] : setup.white;
                quads_[i]=[device_ newBufferWithBytes:quad.data() length:sizeof(quad) options:MTLResourceStorageModeShared];
                if (!quads_[i]) throw rb::Error("Game screen vertex buffer allocation failed");
            }
            readback_=[device_ newBufferWithLength:Setup::width*Setup::height*4 options:MTLResourceStorageModeShared];
            if (!readback_) throw rb::Error("Game readback buffer allocation failed");
        }
    }
    void bindApplication() override {
        @autoreleasepool {
            if (!onMain(^BOOL(RBOriginalDisplay *host,NSObject *token){return [host bindApplication:token];}))
                throw rb::Error("Game window owner binding failed");
        }
    }
    std::array<uint32_t,2> bmViewport() const override {
        if (!colors_[0] || !depths_[0]) throw rb::Error("Missing BM2D render target");
        return {uint32_t(colors_[0].width),uint32_t(colors_[0].height)};
    }
    uint32_t bmInstallEffects() override {
        if (!device_ || bm_ || cancelled_->load()) throw rb::Error("BM2D device is not available");
        bm_=std::make_unique<rb::AppleBm2d>(device_);
        return bm_->count();
    }
    bool bmColorWrite() const override { return bm_ && bm_->colorWrite(); }
    bool bmUploadSheet(uint32_t key,uint32_t w,uint32_t h,const uint8_t *bgra) override {
        return bm_ && !cancelled_->load() && bm_->uploadSheet(key,w,h,bgra);
    }
    bool bmUpdateSheet(uint32_t key,uint32_t w,uint32_t h,const uint8_t *bgra) override {
        @autoreleasepool {
            if (!bm_ || cancelled_->load() || !bgra) return false;
            id<MTLTexture> texture=bm_->sheet(key);
            if (!texture || texture.width!=w || texture.height!=h) return false;
            [texture replaceRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0 withBytes:bgra bytesPerRow:4*w];
            return true;
        }
    }
    void bmReleaseSheet(uint32_t key) noexcept override {
        if (bm_) bm_->releaseSheet(key);
    }
    void bmReleaseEffects() noexcept override { bm_.reset(); }
    void close() noexcept override {
        if (closed_) return;
        closed_=true;
        bmReleaseEffects();
        __weak RBOriginalDisplay *host=host_;
        NSObject *token=token_;
        if(NSThread.isMainThread) [host closeWindow:token];
        else dispatch_async(dispatch_get_main_queue(), ^{[host closeWindow:token];});
        readback_=nil;
        for(auto &b:quads_) b=nil;
        for(auto &t:colors_) t=nil;
        for(auto &t:depths_) t=nil;
        initialDepth_=nil;depthState_=nil;pipeline_=nil;queue_=nil;device_=nil;
    }
    ~AppleGameDisplay() override {close();}
};
} // namespace
std::shared_ptr<rb::OriginalDisplay> rb::appleGameDisplay(RBOriginalDisplay *display,Cancel cancelled) {
    if (!display || !cancelled) throw rb::Error("Missing native game display or cancellation state");
    return std::make_shared<AppleGameDisplay>(display,std::move(cancelled));
}
