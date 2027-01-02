#import "RBBridge.h"
#import "RBBm2d.hpp"
#import <MetalKit/MetalKit.h>
#import <TargetConditionals.h>
#import <QuartzCore/CAMetalLayer.h>
#include "RBLauncherPlatform.hpp"
#include "rb/Binary.hpp"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <future>
#include <iterator>
#include <thread>

@interface RBCabinetControls ()
- (void)setSurfaceActive:(BOOL)active;
- (void)pressPanel:(uint32_t)identifier;
- (BOOL)beginContact:(uint32_t)identifier x:(int32_t)x y:(int32_t)y;
- (BOOL)moveContact:(uint32_t)identifier x:(int32_t)x y:(int32_t)y;
- (BOOL)endContact:(uint32_t)identifier;
- (BOOL)cancelContact:(uint32_t)identifier;
- (instancetype)initWithPort:(std::shared_ptr<rb::CabinetControls>)port;
@end

@implementation RBCabinetControls {
    std::shared_ptr<rb::CabinetControls> _port;
}
- (instancetype)initWithPort:(std::shared_ptr<rb::CabinetControls>)port {
    self=[super init];
    if (self) {
        _port=std::move(port);
        _port->bindPanelDevices();
    }
    return self;
}
- (void)setSurfaceActive:(BOOL)active { _port->setSurfaceActive(active); }
- (BOOL)active {
    const auto state = _port->nativeState();
    return _port->active() && (!state.enabled || state.attached);
}
- (BOOL)cardRequested { return _port->cardRequested(); }
- (NSData *)lampPreview {
    const auto colors = _port->lampPreview();
    static_assert(sizeof(colors) == 22 * 3);
    return [NSData dataWithBytes:colors.data() length:sizeof(colors)];
}
- (NSString *)inputSummary {
    const auto state = _port->nativeState();
    if (!state.enabled || !_port->active()) return @"Input disconnected";
    if (!state.attached) return @"Input suspended";
    NSString *last = @"None";
    if (state.lastPressed) {
        NSArray<NSString *> *names = @[@"TEST", @"SERVICE", @"COIN", @"Up", @"Down", @"Left", @"Right", @"Enter"];
        NSMutableArray<NSString *> *keys = [NSMutableArray array];
        for (NSUInteger i=0; i<names.count; ++i)
            if (state.lastPressed & (1u<<i)) [keys addObject:names[i]];
        last = [NSString stringWithFormat:@"%@ at poll %u", [keys componentsJoinedByString:@" + "], state.lastPressSample];
    }
    return [NSString stringWithFormat:@"iPad I/O  %u polls  |  Keys %02X  |  Touch %u\nLast press  %@",
            state.samples, unsigned(state.held), state.contacts, last];
}
- (BOOL)sendKey:(RBCabinetKey)key down:(BOOL)down {
    using Key=rb::CabinetControls::Key;
    static constexpr Key bindings[]={Key::test,Key::service,Key::coin,Key::up,Key::down,Key::left,Key::right,Key::enter};
    static_assert(std::size(bindings)==size_t(Key::count));
    if (key<0 || size_t(key)>=std::size(bindings)) return NO;
    return _port->set(bindings[key],down);
}
- (void)releaseAll { _port->releaseAll(); }
- (void)pressPanel:(uint32_t)identifier { _port->pressPanel(identifier); }
- (BOOL)beginContact:(uint32_t)identifier x:(int32_t)x y:(int32_t)y {
    return _port->beginContact(identifier, x, y);
}
- (BOOL)moveContact:(uint32_t)identifier x:(int32_t)x y:(int32_t)y {
    return _port->moveContact(identifier, x, y);
}
- (BOOL)endContact:(uint32_t)identifier { return _port->endContact(identifier); }
- (BOOL)cancelContact:(uint32_t)identifier { return _port->cancelContact(identifier); }
- (BOOL)insertCard:(NSString *)identifier {
    // Do not create an autoreleased UTF8String, store a bookmark, or include
    // the identifier in an NSError or a diagnostic snapshot.
    if (identifier.length!=16) return NO;
    std::array<char,16> ascii{};
    for (NSUInteger i=0;i<ascii.size();++i) {
        const auto c=[identifier characterAtIndex:i];
        ascii[i]=c<128?char(c):'\0';
    }
    const auto accepted=_port->insert(std::string_view(ascii.data(),ascii.size()));
    volatile char *temporary=ascii.data();
    for (size_t i=0;i<ascii.size();++i) temporary[i]=0;
    return accepted;
}
- (BOOL)ejectCard { return _port->eject(); }
@end

// Only this object touches UIKit. Each run gets a fresh token so a queued
// close from an older startup cannot remove the next run's surface.
using Foreground = std::shared_ptr<std::atomic<bool>>;
@interface RBOriginalDisplay ()
- (BOOL)openWindow:(NSObject *)token foreground:(Foreground)foreground audio:(rb::AppleAudioStatus)audio;
- (BOOL)refreshActivity;
- (BOOL)installDevice:(id<MTLDevice>)device token:(NSObject *)token;
- (nullable CAMetalLayer *)surface:(NSObject *)token;
- (BOOL)bindApplication:(NSObject *)token port:(std::shared_ptr<rb::CabinetControls>)port;
- (void)closeWindow:(NSObject *)token;
@end

@implementation RBOriginalDisplay {
    UIView *_container;
    MTKView *_metal;
    NSObject *_owner;
    NSObject *_application;
    Foreground _foreground;
    rb::AppleAudioStatus _audio;
    BOOL _inactive;
    BOOL _acceptingInput;
    uint32_t _contactSerial;
    NSMapTable<UITouch *, NSNumber *> *_contacts;
}
- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    if (self) {
        _displayFraction = 1;
        self.backgroundColor = UIColor.blackColor;
        self.multipleTouchEnabled = YES;
        NSNotificationCenter *notifications = NSNotificationCenter.defaultCenter;
        [notifications addObserver:self selector:@selector(inputSuspended:) name:UIApplicationWillResignActiveNotification object:nil];
        [notifications addObserver:self selector:@selector(inputSuspended:) name:UIApplicationDidEnterBackgroundNotification object:nil];
        [notifications addObserver:self selector:@selector(inputResumed:) name:UIApplicationDidBecomeActiveNotification object:nil];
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
    if (_metal) {
        // Keep both the backing layer and MetalKit at one pixel per game
        // unit. Only the presentation transform follows the iPad layout.
        const CGSize size = CGSizeMake(rb::OriginalDeviceSetup::width,rb::OriginalDeviceSetup::height);
        const CGRect bounds = _container.bounds;
        _metal.contentScaleFactor = 1;
        _metal.bounds = (CGRect){CGPointZero,size};
        _metal.center = CGPointMake(CGRectGetMidX(bounds),CGRectGetMidY(bounds));
        if (!CGRectIsEmpty(bounds))
            _metal.transform = CGAffineTransformMakeScale(bounds.size.width/size.width,bounds.size.height/size.height);
        _metal.drawableSize = size;
        ((CAMetalLayer *)_metal.layer).drawableSize = size;
        UIScreen *screen = self.window.screen ?: UIScreen.mainScreen;
        _metal.preferredFramesPerSecond = MIN(120,screen.maximumFramesPerSecond);
    }
}
- (BOOL)openWindow:(NSObject *)token foreground:(Foreground)foreground audio:(rb::AppleAudioStatus)audio {
    if (!self.window || _owner) return NO;
    _owner = token;
    _foreground = std::move(foreground);
    _audio = std::move(audio);
    _container = [[UIView alloc] initWithFrame:self.bounds];
    _container.userInteractionEnabled = NO;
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
- (CAMetalLayer *)surface:(NSObject *)token {
    if (_owner != token || !_metal.window) return nil;
    [self setNeedsLayout];
    [self layoutIfNeeded];
    [_metal layoutIfNeeded];
    CAMetalLayer *layer = (CAMetalLayer *)_metal.layer;
    layer.drawableSize = CGSizeMake(rb::OriginalDeviceSetup::width,rb::OriginalDeviceSetup::height);
    return layer;
}
- (BOOL)bindApplication:(NSObject *)token port:(std::shared_ptr<rb::CabinetControls>)port {
    if (_owner != token || !_metal || !port || !port->active()) return NO;
    _application = token;
    _cabinetControls=[[RBCabinetControls alloc] initWithPort:std::move(port)];
    [self refreshActivity];
    return YES;
}
- (BOOL)convertTouch:(UITouch *)touch x:(int32_t *)x y:(int32_t *)y {
    if (!_container || CGRectIsEmpty(_container.bounds)) return NO;
    const CGPoint p=[touch locationInView:_container];
    if (!CGRectContainsPoint(_container.bounds,p)) return NO;
    const CGFloat sx=768.0 / CGRectGetWidth(_container.bounds);
    const CGFloat sy=1360.0 / CGRectGetHeight(_container.bounds);
    *x=(int32_t)floor(p.x*sx);
    *y=(int32_t)floor(p.y*sy);
    return YES;
}
- (void)touchesBegan:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    // Keep UIKit identities only for this attached display session. Coordinates
    // are mapped to the original 768 x 1360 game surface before entering C++.
    if (!_application || !_container) return;
    if (!_contacts) _contacts=[NSMapTable weakToStrongObjectsMapTable];
    for (UITouch *touch in touches) {
        int32_t x=0,y=0;
        if (![self convertTouch:touch x:&x y:&y]) continue;
        uint32_t identifier=++_contactSerial;
        if (!identifier) identifier=++_contactSerial;
        if ([_cabinetControls beginContact:identifier x:x y:y])
            [_contacts setObject:@(identifier) forKey:touch];
    }
}
- (void)touchesMoved:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    if (!_application || !_contacts) return;
    for (UITouch *touch in touches) {
        NSNumber *identifier=[_contacts objectForKey:touch];
        int32_t x=0,y=0;
        if (!identifier) continue;
        if ([self convertTouch:touch x:&x y:&y]) {
            [_cabinetControls moveContact:identifier.unsignedIntValue x:x y:y];
        } else {
            // Do not hold a button at the last in-bounds location. Returning
            // from the letterbox requires a new touch, as on the panel.
            [_cabinetControls cancelContact:identifier.unsignedIntValue];
            [_contacts removeObjectForKey:touch];
        }
    }
}
- (void)finishTouches:(NSSet<UITouch *> *)touches cancelled:(BOOL)cancelled {
    for (UITouch *touch in touches) {
        NSNumber *identifier=[_contacts objectForKey:touch];
        if (!identifier) continue;
        int32_t x=0,y=0;
        if (cancelled || ![self convertTouch:touch x:&x y:&y])
            [_cabinetControls cancelContact:identifier.unsignedIntValue];
        else
            [_cabinetControls endContact:identifier.unsignedIntValue];
        [_contacts removeObjectForKey:touch];
    }
}
- (void)touchesEnded:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    [self finishTouches:touches cancelled:NO];
}
- (void)touchesCancelled:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    [self finishTouches:touches cancelled:YES];
}
- (void)inputSuspended:(NSNotification *)notification {
    _inactive = YES;
    [self refreshActivity];
}
- (void)inputResumed:(NSNotification *)notification {
    _inactive = NO;
    [self refreshActivity];
}
- (BOOL)refreshActivity {
    if (!_foreground) return NO;
    const BOOL foreground = !_inactive && self.window && _metal.window &&
        UIApplication.sharedApplication.applicationState == UIApplicationStateActive;
    _foreground->store(foreground);
    const BOOL canPresent = foreground && (!_audio || _audio->load() == rb::AppleAudioState::ready);
    const BOOL ready = canPresent && self.applicationBound && self.multipleTouchEnabled &&
        !CGRectIsEmpty(_container.bounds);
    if (_acceptingInput == ready) return canPresent;
    _acceptingInput = ready;
    [_cabinetControls setSurfaceActive:ready];
    if (ready) {
        if (_onCabinetAttach) _onCabinetAttach(_cabinetControls);
    } else {
        [_cabinetControls releaseAll];
        [_contacts removeAllObjects];
        if (_onCabinetDetach) _onCabinetDetach();
    }
    return canPresent;
}
- (void)didMoveToWindow {
    [super didMoveToWindow];
    [self refreshActivity];
}
- (void)closeWindow:(NSObject *)token {
    if (_owner != token) return;
    _acceptingInput = NO;
    if (_foreground) _foreground->store(false);
    _foreground.reset();
    _audio.reset();
    [_cabinetControls releaseAll];
    [_contacts removeAllObjects];
    _contacts=nil;
    [_cabinetControls setSurfaceActive:NO];
    _cabinetControls=nil;
    if (_onCabinetDetach) _onCabinetDetach();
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
using Inspect=std::function<void(const uint32_t *)>;
class AppleGameDisplay final:public rb::OriginalDisplay {
    __weak RBOriginalDisplay *host_;
    NSObject *token_;
    Cancel cancelled_;
    Foreground foreground_ = std::make_shared<std::atomic<bool>>(false);
    rb::AppleAudioStatus audio_;
    id<MTLDevice> device_;
    id<MTLCommandQueue> queue_;
    id<MTLRenderPipelineState> pipeline_;
    id<MTLRenderPipelineState> glyphPipeline_, additivePipeline_;
    id<MTLRenderPipelineState> solidPipeline_;
    CAMetalLayer *surface_;
    id<MTLDepthStencilState> depthState_;
    id<MTLTexture> initialDepth_;
    id<MTLTexture> colors_[2]{};
    id<MTLTexture> depths_[2]{};
    id<MTLBuffer> quads_[3]{};
    id<MTLBuffer> indices_;
    id<MTLBuffer> readback_;
    NSMutableDictionary<NSNumber *,id<MTLTexture>> *frameSheets_;
    bool transitionReady_=false;
    std::unique_ptr<rb::AppleBm2d> bm_;
    bool closed_=false;
    bool presented_=false;
    Inspect inspect_;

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
    bool ready() const {
        return foreground_->load() && (!audio_ || audio_->load() == rb::AppleAudioState::ready);
    }
    bool waitForSurface(bool requireBinding) {
        // The same per-run flags gate the poll, first clear and later drawable
        // acquisitions. Main-thread work never waits for the audio engine.
        for (;;) {
            __block CAMetalLayer *layer=nil;
            __block bool wasReady=false;
            if (!onMain(^BOOL(RBOriginalDisplay *host,NSObject *token) {
                if (requireBinding && !host.applicationBound) return NO;
                layer = [host surface:token];
                if (!layer) return NO;
                wasReady = [host refreshActivity];
                return YES;
            })) return false;
            if (wasReady && ready()) {
                surface_ = layer;
                return true;
            }
            if (foreground_->load() && audio_) {
                const auto state = audio_->load();
                if (state == rb::AppleAudioState::restartFailed)
                    throw rb::Error("Audio output could not restart. Check the audio route and tap Retry.");
                if (state == rb::AppleAudioState::resumeRequired)
                    throw rb::Error("Audio interruption ended without automatic resume. Tap Retry to restart.");
            }
            if (NSThread.isMainThread) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }
    id<CAMetalDrawable> acquireDrawable(bool initial) {
        auto deadline = std::chrono::steady_clock::now()+std::chrono::seconds(2);
        NSUInteger width=0,height=0;
        do {
            if (cancelled_->load()) throw rb::Error("Metal presentation cancelled");
            if (!surface_ || width || height || !ready()) {
                const auto start = std::chrono::steady_clock::now();
                if (!waitForSurface(!initial))
                    throw rb::Error("Metal surface detached from the game window");
                deadline += std::chrono::steady_clock::now() - start;
            }
            // Drain rejected drawables before requesting another buffer.
            @autoreleasepool {
                id<CAMetalDrawable> candidate=[surface_ nextDrawable];
                width=candidate.texture.width;
                height=candidate.texture.height;
                if (width==Setup::width && height==Setup::height && ready()) return candidate;
            }
            if (NSThread.isMainThread) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        } while (!ready() || std::chrono::steady_clock::now()<deadline);
        const std::string prefix=initial ? "Initial Metal drawable" : "Boot Metal drawable";
        if (!width && !height) throw rb::Error(prefix+" unavailable. Keep the app in the foreground and retry.");
        throw rb::Error(prefix+" is "+std::to_string(width)+"x"+std::to_string(height)+", expected 768x1360");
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
    AppleGameDisplay(RBOriginalDisplay *display,Cancel cancel,Inspect inspect,rb::AppleAudioStatus audio)
        :host_(display),token_([NSObject new]),cancelled_(std::move(cancel)),audio_(std::move(audio)),inspect_(std::move(inspect)) {}
    bool openWindow(const rb::OriginalWindow &) override {
        @autoreleasepool {
            const auto foreground = foreground_;
            const auto audio = audio_;
            return onMain(^BOOL(RBOriginalDisplay *host,NSObject *token){
                return [host openWindow:token foreground:foreground audio:audio];
            });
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
            desc.fragmentFunction=[library newFunctionWithName:@"rbOriginalGlyphFragment"];
            if (!desc.fragmentFunction) return false;
            glyphPipeline_=[device_ newRenderPipelineStateWithDescriptor:desc error:&error];
            attachment.destinationRGBBlendFactor=MTLBlendFactorOne;
            additivePipeline_=[device_ newRenderPipelineStateWithDescriptor:desc error:&error];
            attachment.destinationRGBBlendFactor=MTLBlendFactorOneMinusSourceAlpha;
            if (!additivePipeline_) return false;
            desc.vertexFunction=[library newFunctionWithName:@"rbOriginalSolidVertex"];
            desc.fragmentFunction=[library newFunctionWithName:@"rbOriginalSolidFragment"];
            if (!desc.vertexFunction || !desc.fragmentFunction) return false;
            solidPipeline_=[device_ newRenderPipelineStateWithDescriptor:desc error:&error];
            if (!solidPipeline_) return false;
            MTLDepthStencilDescriptor *depth=[MTLDepthStencilDescriptor new];
            depth.depthCompareFunction=MTLCompareFunctionAlways;
            depth.depthWriteEnabled=NO;
            depth.frontFaceStencil=[MTLStencilDescriptor new];
            depth.backFaceStencil=[MTLStencilDescriptor new];
            depthState_=[device_ newDepthStencilStateWithDescriptor:depth];
            initialDepth_=makeTarget(true);
            if (!pipeline_ || !glyphPipeline_ || !depthState_ || !initialDepth_) return false;
            id<MTLDevice> device=device_;
            return onMain(^BOOL(RBOriginalDisplay *host,NSObject *token){return [host installDevice:device token:token];});
        }
    }
    void clearAndPresent(const Setup &) override {
        @autoreleasepool {
            id<CAMetalDrawable> drawable=acquireDrawable(true);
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
            if (!ready() && !waitForSurface(false)) throw rb::Error("Game surface closed before initial clear");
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
            constexpr uint16_t indices[]={0,1,2,0,2,3};
            indices_=[device_ newBufferWithBytes:indices length:sizeof(indices) options:MTLResourceStorageModeShared];
            if (!indices_) throw rb::Error("Game screen index allocation failed");
            readback_=[device_ newBufferWithLength:Setup::width*Setup::height*4 options:MTLResourceStorageModeShared];
            if (!readback_) throw rb::Error("Game readback buffer allocation failed");
        }
    }
    void bindApplication() override {
        @autoreleasepool {
            const auto port=controls();
            if (!onMain(^BOOL(RBOriginalDisplay *host,NSObject *token){return [host bindApplication:token port:port];}))
                throw rb::Error("Game window owner binding failed");
        }
    }
    bool pollGameEvents() override {
        @autoreleasepool { return waitForSurface(true); }
    }
    void retainFrameSheets(const rb::BootFrame &frame) override {
        @autoreleasepool {
            if (!bm_) throw rb::Error("Missing BM2D sheet owner");
            frameSheets_=[NSMutableDictionary dictionaryWithCapacity:frame.sprites.size()];
            for (const auto &sprite:frame.sprites) {
                id<MTLTexture> sheet=bm_->sheet(sprite.sheet);
                if (!sheet) throw rb::Error("Missing submitted BM2D sheet");
                frameSheets_[@(sprite.sheet)]=sheet;
            }
        }
    }
    void presentGameFrame(const rb::BootFrame &frame) override {
        @autoreleasepool {
            const auto &vertices=frame.glyphs;
            if (!bm_ || cancelled_->load() || (vertices.empty() && frame.sprites.empty())!=frame.clearOnly ||
                (frame.clearOnly && !frame.sprites.empty()) || vertices.size()%6)
                throw rb::Error("Invalid or cancelled boot frame");
            auto atlas=bm_->sheet(rb::OriginalFonts::textureId);
            auto sheets=frameSheets_;
            frameSheets_=nil;
            auto texture=[&](uint32_t key) -> id<MTLTexture> {
                return sheets ? sheets[@(key)] : bm_->sheet(key);
            };
            for(const auto &sprite:frame.sprites)
                if (!texture(sprite.sheet)) throw rb::Error("BM2D sprite texture is not resident");
            id<MTLBuffer> buffer=nil;
            if (!vertices.empty())
                buffer=[device_ newBufferWithBytes:vertices.data() length:vertices.size()*sizeof(rb::FontVertex)
                                           options:MTLResourceStorageModeShared];
            id<CAMetalDrawable> drawable=acquireDrawable(false);
            if (!vertices.empty() && (!buffer || !atlas))
                throw rb::Error("Boot frame resources unavailable");
            auto command=[queue_ commandBuffer];
            const auto draw=[&](id<MTLTexture> target,id<MTLTexture> depth,id<MTLTexture> source,
                                id<MTLBuffer> data,id<MTLRenderPipelineState> pipeline,bool screen) {
                auto pass=[MTLRenderPassDescriptor renderPassDescriptor];
                auto color=pass.colorAttachments[0];
                color.texture=target; color.loadAction=MTLLoadActionClear; color.storeAction=MTLStoreActionStore;
                const uint32_t argb=screen?0xff000000u:frame.clearColor;
                color.clearColor=MTLClearColorMake(((argb>>16)&255)/255.0,((argb>>8)&255)/255.0,
                                                   (argb&255)/255.0,(argb>>24)/255.0);
                pass.depthAttachment.texture=depth; pass.depthAttachment.loadAction=MTLLoadActionClear;
                pass.depthAttachment.storeAction=MTLStoreActionDontCare;
                pass.stencilAttachment.texture=depth; pass.stencilAttachment.loadAction=MTLLoadActionDontCare;
                pass.stencilAttachment.storeAction=MTLStoreActionDontCare;
                auto encoder=[command renderCommandEncoderWithDescriptor:pass];
                if (!encoder) throw rb::Error("Cannot encode boot frame");
                if (!screen && frame.clearOnly) {
                    // CTestModeFlow has an empty +64 callback. Keep the real
                    // clear and presentation passes without a dummy glyph.
                    [encoder endEncoding];
                    return;
                }
                [encoder setRenderPipelineState:pipeline];
                [encoder setCullMode:MTLCullModeNone];
                [encoder setDepthStencilState:depthState_];
                bool captionsDrawn = false;
                if (!screen) {
                    const MTLScissorRect full = {0,0,Setup::width,Setup::height};
                    for (size_t index = 0; index < frame.sprites.size(); ++index) {
                        if (index == frame.glyphBeforeSprite && !vertices.empty()) {
                            [encoder setScissorRect:full];
                            [encoder setRenderPipelineState:pipeline];
                            [encoder setVertexBuffer:data offset:0 atIndex:0];
                            [encoder setFragmentTexture:source atIndex:0];
                            [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:vertices.size()];
                            captionsDrawn = true;
                        }
                        const auto &sprite = frame.sprites[index];
                        const auto &clip = sprite.scissor;
                        const MTLScissorRect rect = {clip[0],clip[1],clip[2],clip[3]};
                        [encoder setScissorRect:rect];
                        [encoder setRenderPipelineState:(sprite.additive ? additivePipeline_ : pipeline)];
                        [encoder setVertexBytes:sprite.vertices.data() length:sizeof(sprite.vertices) atIndex:0];
                        [encoder setFragmentTexture:texture(sprite.sheet) atIndex:0];
                        [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:sprite.vertices.size()];
                    }
                    [encoder setScissorRect:full];
                    const auto solid=[&](const std::vector<rb::TestGeometry::Vertex> &v,MTLPrimitiveType type) {
                        if (v.empty()) return;
                        id<MTLBuffer> geometry=[device_ newBufferWithBytes:v.data() length:v.size()*sizeof(v[0])
                                                                 options:MTLResourceStorageModeShared];
                        if (!geometry) throw rb::Error("Cannot allocate TEST geometry");
                        [encoder setRenderPipelineState:solidPipeline_];
                        [encoder setVertexBuffer:geometry offset:0 atIndex:0];
                        [encoder drawPrimitives:type vertexStart:0 vertexCount:v.size()];
                    };
                    solid(frame.geometry.triangles,MTLPrimitiveTypeTriangle);
                    solid(frame.geometry.lines,MTLPrimitiveTypeLine);
                    [encoder setRenderPipelineState:pipeline];
                }
                if (!screen && (vertices.empty() || captionsDrawn)) {
                    [encoder endEncoding];
                    return;
                }
                [encoder setVertexBuffer:data offset:0 atIndex:0];
                [encoder setFragmentTexture:source atIndex:0];
                if (screen) {
                    // The original quad is stored clockwise, not in strip order.
                    [encoder drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:6 indexType:MTLIndexTypeUInt16
                                     indexBuffer:indices_ indexBufferOffset:0];
                    if (frame.transitionAlpha && transitionReady_) {
                        Setup::Quad overlay;
                        std::memcpy(overlay.data(),[quads_[1] contents],sizeof(overlay));
                        for (auto &v:overlay) v.color=(uint32_t(frame.transitionAlpha)<<24)|0xffffffu;
                        [encoder setVertexBytes:overlay.data() length:sizeof(overlay) atIndex:0];
                        [encoder setFragmentTexture:colors_[1] atIndex:0];
                        [encoder drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:6 indexType:MTLIndexTypeUInt16
                                         indexBuffer:indices_ indexBufferOffset:0];
                    }
                } else [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:vertices.size()];
                [encoder endEncoding];
            };
            draw(colors_[0],depths_[0],atlas,buffer,glyphPipeline_,false);
            if (frame.captureTransition) {
                auto copy=[command blitCommandEncoder];
                if (!copy) throw rb::Error("Cannot capture transition frame");
                [copy copyFromTexture:colors_[0] sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
                            sourceSize:MTLSizeMake(Setup::width,Setup::height,1)
                             toTexture:colors_[1] destinationSlice:0 destinationLevel:0
                     destinationOrigin:MTLOriginMake(0,0,0)];
                [copy endEncoding];
                transitionReady_=true;
            }
            if (inspect_) {
                auto copy=[command blitCommandEncoder];
                if (!copy) throw rb::Error("Cannot inspect Metal boot target");
                [copy copyFromTexture:colors_[0] sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
                           sourceSize:MTLSizeMake(Setup::width,Setup::height,1) toBuffer:readback_ destinationOffset:0
                  destinationBytesPerRow:Setup::width*4 destinationBytesPerImage:Setup::width*Setup::height*4];
                [copy endEncoding];
            }
            draw(drawable.texture,initialDepth_,colors_[0],quads_[0],pipeline_,true);
            if (!ready() && !waitForSurface(true)) throw rb::Error("Game surface closed before presentation");
            if (cancelled_->load()) throw rb::Error("Game frame cancelled");
#if TARGET_OS_SIMULATOR
            // The simulator SDK omits the minimum-duration selector. The
            // CApp clock and both rendering passes are shared with the device.
            [command presentDrawable:drawable];
#else
            [command presentDrawable:drawable afterMinimumDuration:1.0/60.0];
#endif
            [command commit];
            [command waitUntilCompleted];
            if (command.status!=MTLCommandBufferStatusCompleted) throw rb::Error("Metal boot frame failed");
            if (inspect_) inspect_(static_cast<const uint32_t *>(readback_.contents));
            if (!presented_) {
                presented_=onMain(^BOOL(RBOriginalDisplay *host,NSObject *token){
                    if (![host surface:token]) return NO;
                    if (host.onFirstGameFrame) host.onFirstGameFrame();
                    return YES;
                });
                if (!presented_) throw rb::Error("Game surface detached after first presentation");
            }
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
        controls()->retire();
        bmReleaseEffects();
        __weak RBOriginalDisplay *host=host_;
        NSObject *token=token_;
        if(NSThread.isMainThread) [host closeWindow:token];
        else dispatch_async(dispatch_get_main_queue(), ^{[host closeWindow:token];});
        frameSheets_=nil;transitionReady_=false;
        readback_=nil;indices_=nil;
        for(auto &b:quads_) b=nil;
        for(auto &t:colors_) t=nil;
        for(auto &t:depths_) t=nil;
        surface_=nil;additivePipeline_=nil;solidPipeline_=nil;glyphPipeline_=nil;initialDepth_=nil;depthState_=nil;pipeline_=nil;queue_=nil;device_=nil;
    }
    ~AppleGameDisplay() override {close();}
};
} // namespace
std::shared_ptr<rb::OriginalDisplay> rb::appleGameDisplay(RBOriginalDisplay *display,Cancel cancelled,Inspect inspect,rb::AppleAudioStatus audio) {
    if (!display || !cancelled) throw rb::Error("Missing native game display or cancellation state");
    return std::make_shared<AppleGameDisplay>(display,std::move(cancelled),std::move(inspect),std::move(audio));
}
