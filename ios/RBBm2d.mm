#import "RBBm2d.hpp"
#include "rb/Binary.hpp"

namespace rb {
AppleBm2d::AppleBm2d(id<MTLDevice> device) {
    @autoreleasepool {
        sheets_ = [NSMutableDictionary new];
        id<MTLLibrary> library = [device newDefaultLibrary];
        id<MTLFunction> vertex = [library newFunctionWithName:@"rbBmVertex"];
        if (!vertex)
            throw Error("Missing compiled BM2D vertex function");
        NSArray<NSString *> *names = @[
            @"rbBmTint", @"rbBmComposite", @"rbBmGray", @"rbBmSepia", @"rbBmRaster",
            @"rbBmAlphaBlur", @"rbBmHue"
        ];
        for (NSUInteger i = 0; i < names.count; ++i) {
            auto desc = [MTLRenderPipelineDescriptor new];
            desc.label = names[i];
            desc.vertexFunction = vertex;
            desc.fragmentFunction = [library newFunctionWithName:names[i]];
            if (!desc.fragmentFunction)
                throw Error("Missing compiled BM2D pixel function");
            auto color = desc.colorAttachments[0];
            color.pixelFormat = MTLPixelFormatBGRA8Unorm;
            color.writeMask = MTLColorWriteMaskAll;
            color.blendingEnabled = YES;
            color.sourceRGBBlendFactor = color.sourceAlphaBlendFactor = MTLBlendFactorSourceAlpha;
            color.destinationRGBBlendFactor = color.destinationAlphaBlendFactor =
                MTLBlendFactorOneMinusSourceAlpha;
            desc.depthAttachmentPixelFormat = desc.stencilAttachmentPixelFormat =
                MTLPixelFormatDepth32Float_Stencil8;
            NSError *error = nil;
            pipelines_[i] = [device newRenderPipelineStateWithDescriptor:desc error:&error];
            if (!pipelines_[i])
                throw Error(std::string("BM2D pipeline creation failed: ") + names[i].UTF8String);
            writeMask_ = color.writeMask;
        }
        auto td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                     width:2
                                                                    height:2
                                                                 mipmapped:NO];
        td.usage = MTLTextureUsageShaderRead;
        td.storageMode = MTLStorageModeShared;
        white_ = [device newTextureWithDescriptor:td];
        if (!white_)
            throw Error("Cannot allocate BM2D white texture");
        const uint32_t pixels[4] = {UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX};
        [white_ replaceRegion:MTLRegionMake2D(0, 0, 2, 2)
                  mipmapLevel:0
                    withBytes:pixels
                  bytesPerRow:8];
    }
}
bool AppleBm2d::uploadSheet(uint32_t key, uint32_t width, uint32_t height, const uint8_t *bgra) {
    @autoreleasepool {
        if (!key || !sheets_ || sheet(key) || !width || !height || !bgra || width > 4096 || height > 4096)
            return false;
        auto desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                     width:width
                                                                    height:height
                                                                 mipmapped:NO];
        desc.storageMode = MTLStorageModeShared;
        desc.usage = MTLTextureUsageShaderRead;
        id<MTLTexture> texture = [white_.device newTextureWithDescriptor:desc];
        if (!texture) return false;
        [texture replaceRegion:MTLRegionMake2D(0, 0, width, height)
                  mipmapLevel:0 withBytes:bgra bytesPerRow:4 * width];
        sheets_[@(key)] = texture;
        return true;
    }
}
id<MTLTexture> AppleBm2d::sheet(uint32_t key) const {
    return sheets_[@(key)];
}
void AppleBm2d::releaseSheet(uint32_t key) noexcept {
    @autoreleasepool { [sheets_ removeObjectForKey:@(key)]; }
}
uint32_t AppleBm2d::count() const {
    uint32_t n = 0;
    for (auto &pipeline : pipelines_)
        if (pipeline)
            ++n;
    return n;
}
void AppleBm2d::encode(id<MTLRenderCommandEncoder> encoder, Effect effect, id<MTLBuffer> vertices,
                       const BmUniforms &params, id<MTLTexture> source,
                       id<MTLTexture> background) const {
    if (!encoder || !vertices || vertices.length < 4 * sizeof(BmVertex) ||
        unsigned(effect) >= unsigned(Effect::count))
        throw Error("Invalid BM2D quad");
    [encoder setRenderPipelineState:pipelines_[unsigned(effect)]];
    [encoder setCullMode:MTLCullModeNone];
    [encoder setVertexBuffer:vertices offset:0 atIndex:0];
    [encoder setVertexBytes:&params length:sizeof(params) atIndex:1];
    [encoder setFragmentBytes:&params length:sizeof(params) atIndex:0];
    [encoder setFragmentTexture:(source ?: white_) atIndex:0];
    [encoder setFragmentTexture:(background ?: white_) atIndex:1];
    [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
}
} // namespace rb
