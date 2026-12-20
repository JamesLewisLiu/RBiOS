#import "../ios/RBBm2d.hpp"
#import <XCTest/XCTest.h>
#include "../tests/ResidentFixture.hpp"
#include "rb/AFP.hpp"
#include <algorithm>
#include <array>
#include <stdexcept>

namespace {
using Effect = rb::AppleBm2d::Effect;
using Pixels = std::array<uint32_t, 16>;
id<MTLTexture> texture(id<MTLDevice> device, bool depth, bool target) {
    auto format = depth ? MTLPixelFormatDepth32Float_Stencil8 : MTLPixelFormatBGRA8Unorm;
    auto desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                                                                   width:4
                                                                  height:4
                                                               mipmapped:NO];
    desc.storageMode = depth ? MTLStorageModePrivate : MTLStorageModeShared;
    desc.usage = target ? MTLTextureUsageRenderTarget : MTLTextureUsageShaderRead;
    id<MTLTexture> result = [device newTextureWithDescriptor:desc];
    if (!result)
        throw std::runtime_error("BM2D test texture unavailable");
    return result;
}
} // namespace
@interface RBBm2dTests : XCTestCase
@end
@implementation RBBm2dTests
- (void)testResidentTextureLifetime {
    try {
        rb::AppleBm2d bm(MTLCreateSystemDefaultDevice());
        constexpr uint32_t key = 0x09008000;
        const auto sheet = rb::AfpPackage(rb::test::ResidentFixture::image(true)).residentSheet();
        XCTAssertTrue(bm.uploadSheet(key, sheet.width, sheet.height, sheet.bgra.data()));
        XCTAssertFalse(bm.uploadSheet(key, sheet.width, sheet.height, sheet.bgra.data()));
        id<MTLTexture> texture = bm.sheet(key);
        XCTAssertNotNil(texture);
        XCTAssertEqual(texture.pixelFormat, MTLPixelFormatBGRA8Unorm);
        rb::Bytes actual(16);
        [texture getBytes:actual.data() bytesPerRow:8 fromRegion:MTLRegionMake2D(0, 0, 2, 2) mipmapLevel:0];
        XCTAssertTrue(actual == sheet.bgra);
        bm.releaseSheet(key);
        XCTAssertNil(bm.sheet(key));
        XCTAssertNil(bm.sheet(key + 1));
    } catch (const std::exception &error) {
        XCTFail(@"Resident texture: %s", error.what());
    }
}
- (void)testBootEffectsOnMetal {
    try {
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        if (!device)
            throw std::runtime_error("No Metal device");
        rb::AppleBm2d effects(device);
        XCTAssertEqual(effects.count(), 7u);
        XCTAssertTrue(effects.colorWrite());
        auto source = texture(device, false, false), output = texture(device, false, true),
             depth = texture(device, true, true);
        const rb::BmVertex quad[] = {{-1, 1, 0, UINT32_MAX, 0, 0},
                                     {1, 1, 0, UINT32_MAX, 1, 0},
                                     {-1, -1, 0, UINT32_MAX, 0, 1},
                                     {1, -1, 0, UINT32_MAX, 1, 1}};
        auto vertices = [device newBufferWithBytes:quad
                                            length:sizeof(quad)
                                           options:MTLResourceStorageModeShared];
        auto queue = [device newCommandQueue];
        const auto draw = [&](Effect effect, rb::BmUniforms params, const Pixels *pixels) {
            auto pass = [MTLRenderPassDescriptor renderPassDescriptor];
            auto color = pass.colorAttachments[0];
            color.texture = output;
            color.clearColor = MTLClearColorMake(0, 0, 0, 0);
            color.loadAction = MTLLoadActionClear;
            color.storeAction = MTLStoreActionStore;
            pass.depthAttachment.texture = depth;
            pass.stencilAttachment.texture = depth;
            if (pixels)
                [source replaceRegion:MTLRegionMake2D(0, 0, 4, 4)
                          mipmapLevel:0
                            withBytes:pixels->data()
                          bytesPerRow:16];
            auto command = [queue commandBuffer];
            auto encoder = [command renderCommandEncoderWithDescriptor:pass];
            effects.encode(encoder, effect, vertices, params, pixels ? source : nil, nil);
            [encoder endEncoding];
            [command commit];
            [command waitUntilCompleted];
            if (command.status != MTLCommandBufferStatusCompleted)
                throw std::runtime_error("BM2D test draw failed");
            Pixels read{};
            [output getBytes:read.data()
                 bytesPerRow:16
                  fromRegion:MTLRegionMake2D(0, 0, 4, 4)
                 mipmapLevel:0];
            return read;
        };
        const auto expect = [&](uint32_t received, uint32_t expected) {
            for (unsigned shift : {0, 8, 16, 24}) {
                const int actualChannel = int((received >> shift) & 255),
                          ref = int((expected >> shift) & 255);
                XCTAssertEqualWithAccuracy(actualChannel, ref, 2, @"BGRA %08x expected %08x",
                                           received, expected);
            }
        };
        Pixels red;
        red.fill(0xffff0000u);
        expect(draw(Effect::tint, {}, nullptr)[5], 0xffffffffu);
        rb::BmUniforms tint;
        tint.multiply[0] = 0.5f;
        tint.add[1] = 0.25f;
        expect(draw(Effect::tint, tint, &red)[5], 0xff804000u);
        rb::BmUniforms composite;
        composite.multiply[3] = 0.5f;
        expect(draw(Effect::composite, composite, &red)[5], 0x40804040u);
        expect(draw(Effect::gray, {}, &red)[5], 0xff4c4c4cu);
        expect(draw(Effect::sepia, {}, &red)[5], 0xff704c00u);
        Pixels columns = red;
        for (size_t i = 1; i < columns.size(); i += 4)
            columns[i] = 0xff0000ffu;
        expect(draw(Effect::raster, {}, &columns)[7], 0xff0000ffu);
        rb::BmUniforms blur;
        blur.effect[0] = blur.effect[1] = 0.25f;
        Pixels mask;
        mask.fill(0x00ff0000u);
        mask[8] = 0xffff0000u;
        expect(draw(Effect::alphaBlur, blur, &mask)[5], 0x0d390000u);
        rb::BmUniforms hue;
        hue.effect[0] = 1.0f / 3.0f;
        expect(draw(Effect::hue, hue, &red)[5], 0xff00ff00u);
    } catch (const std::exception &error) {
        XCTFail(@"BM2D graphics: %s", error.what());
    }
}
@end
