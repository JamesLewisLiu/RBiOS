#import "../ios/RBBm2d.hpp"
#import "../ios/RBGameFonts.hpp"
#include "../tests/FontFixture.hpp"
#import <XCTest/XCTest.h>
#include <algorithm>

@interface RBGameFontsTests : XCTestCase
@end
@implementation RBGameFontsTests
- (void)testPrivateCollectionAndGlyphReadback {
    try {
        const auto font = rb::appleGameFonts();
        auto bytes = rb::test::FontFixture::collection();
        const auto faces = rb::OriginalFontFace::read(bytes);
        XCTAssertEqual(faces.size(), 2u);
        XCTAssertTrue(font->add(bytes, faces));
        bytes.clear();
        bytes.shrink_to_fit();
        const auto table = rb::test::FontFixture::table();
        XCTAssertTrue(font->select(faces.at(1), table.styles[1]));
        XCTAssertTrue(font->decode932("\x82\x60\x82\x50") == u"\uff21\uff11");
        const auto bitmap = font->glyph(u'A');
        if (!bitmap || !bitmap->width || !bitmap->height)
            throw rb::Error("Generated font has no outline");
        XCTAssertEqual(bitmap->advance, 10);
        XCTAssertLessThan(bitmap->width, 32u);
        XCTAssertLessThan(bitmap->height, 32u);
        XCTAssertEqual(*std::max_element(bitmap->coverage.begin(), bitmap->coverage.end()), 64u);
        const auto space = font->glyph(u' ');
        XCTAssertTrue(space && space->coverage.empty() && space->advance > 0);
        XCTAssertFalse(font->glyph(u'\u2603').has_value());
        auto wrong = faces[0];
        wrong.postScript = u"UnavailableTestFace";
        XCTAssertFalse(font->select(wrong, table.styles[0]));
        XCTAssertTrue(font->select(faces[0], table.styles[0]));
        std::vector<uint32_t> pixels(64 * 64), readback(64 * 64);
        rb::OriginalFonts::paint(pixels.data(), 64, *bitmap, 1, 0xff000000);
        id<MTLDevice> gpu = MTLCreateSystemDefaultDevice();
        rb::AppleBm2d backend(gpu);
        const auto key = rb::OriginalFonts::textureId;
        XCTAssertTrue(
            backend.uploadSheet(key, 64, 64, reinterpret_cast<const uint8_t *>(pixels.data())));
        id<MTLTexture> atlas = backend.sheet(key);
        [atlas getBytes:readback.data()
            bytesPerRow:256
             fromRegion:MTLRegionMake2D(0, 0, 64, 64)
            mipmapLevel:0];
        XCTAssertTrue(readback == pixels);
        backend.releaseSheet(key);
        font->close();
        font->close();
        XCTAssertFalse(font->select(faces[0], table.styles[0]));
    } catch (const std::exception &e) {
        XCTFail(@"CoreText font backend: %s", e.what());
    }
}
@end
