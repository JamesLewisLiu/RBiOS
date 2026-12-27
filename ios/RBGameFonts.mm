#import "RBGameFonts.hpp"
#import <CoreText/CoreText.h>
#import <Foundation/Foundation.h>
#include <cmath>

namespace rb {
namespace {
NSString *string(const std::u16string &name) {
    return [[NSString alloc] initWithBytes:name.data()
                                    length:name.size() * sizeof(char16_t)
                                  encoding:NSUTF16LittleEndianStringEncoding];
}
class AppleGameFonts final : public OriginalFontDevice {
    NSMutableDictionary<NSString *, id> *descriptors_ = [NSMutableDictionary new];
    CTFontRef active_ = nullptr;
    CGColorSpaceRef gray_ = CGColorSpaceCreateDeviceGray();

  public:
    ~AppleGameFonts() override {
        close();
    }
    bool add(const Bytes &data, const std::vector<OriginalFontFace> &faces) override {
        @autoreleasepool {
            // CoreText returns data-bound descriptors for every member of a
            // collection. Never register fonts globally or fall back by name.
            NSData *raw = [NSData dataWithBytes:data.data() length:data.size()];
            NSArray *descriptors = CFBridgingRelease(
                CTFontManagerCreateFontDescriptorsFromData((__bridge CFDataRef)raw));
            if (descriptors.count != faces.size())
                throw Error("CoreText returned " + std::to_string(descriptors.count) +
                            " faces, expected " + std::to_string(faces.size()) + " in " +
                            std::to_string(data.size()) + " font bytes");
            NSMutableDictionary *incoming = [NSMutableDictionary new];
            for (id descriptor in descriptors) {
                CTFontRef font = CTFontCreateWithFontDescriptor(
                    (__bridge CTFontDescriptorRef)descriptor, 16, nullptr);
                if (!font)
                    return false;
                NSString *key = CFBridgingRelease(CTFontCopyPostScriptName(font));
                CFRelease(font);
                if (!key.length || incoming[key] || descriptors_[key])
                    return false;
                incoming[key] = descriptor;
            }
            for (const auto &face : faces)
                if (!incoming[string(face.postScript)])
                    throw Error(std::string("CoreText missing original face ") +
                                (string(face.postScript).UTF8String ?: "(unnamed)"));
            [descriptors_ addEntriesFromDictionary:incoming];
            return true;
        }
    }
    std::u16string decode932(std::string_view bytes) override {
        @autoreleasepool {
            NSString *label =
                [[NSString alloc] initWithBytes:bytes.data()
                                         length:bytes.size()
                                       encoding:CFStringConvertEncodingToNSStringEncoding(
                                                    kCFStringEncodingDOSJapanese)];
            if (!label)
                throw Error("Invalid CP932 font preload text");
            std::u16string text(label.length, u'\0');
            if (!text.empty())
                [label getCharacters:reinterpret_cast<unichar *>(text.data())
                               range:NSMakeRange(0, label.length)];
            return text;
        }
    }
    bool select(const OriginalFontFace &face, const OriginalFontTables::Style &style) override {
        @autoreleasepool {
            if (active_) {
                CFRelease(active_);
                active_ = nullptr;
            }
            NSString *key = string(face.postScript);
            id desc = descriptors_[key];
            if (!desc || !gray_)
                return false;
            active_ = CTFontCreateWithFontDescriptor((__bridge CTFontDescriptorRef)desc, style.size,
                                                     nullptr);
            if (!active_)
                return false;
            NSString *selected = CFBridgingRelease(CTFontCopyPostScriptName(active_));
            return [key isEqualToString:selected];
        }
    }
    std::optional<FontCoverage> glyph(char16_t code) override {
        if (!active_)
            throw Error("Game font face unavailable");
        const UniChar character = code;
        CGGlyph glyph = 0;
        if (!CTFontGetGlyphsForCharacters(active_, &character, &glyph, 1))
            return std::nullopt;
        CGRect bounds = CTFontGetBoundingRectsForGlyphs(active_, kCTFontOrientationHorizontal,
                                                        &glyph, nullptr, 1);
        CGSize advance{};
        CTFontGetAdvancesForGlyphs(active_, kCTFontOrientationHorizontal, &glyph, &advance, 1);
        const double ascent = CTFontGetAscent(active_);
        FontCoverage out;
        out.advance = int32_t(std::lround(advance.width));
        out.lineHeight = int32_t(std::lround(ascent + CTFontGetDescent(active_)));
        out.top = int32_t(std::lround(ascent));
        if (CGRectIsEmpty(bounds))
            return out;
        bounds = CGRectIntegral(bounds);
        if (!std::isfinite(bounds.size.width) || !std::isfinite(bounds.size.height) ||
            bounds.size.width > 1024 || bounds.size.height > 1024)
            throw Error("Game font outline exceeds native range");
        out.width = uint32_t(bounds.size.width);
        out.height = uint32_t(bounds.size.height);
        out.originX = int32_t(bounds.origin.x);
        out.top -= int32_t(CGRectGetMaxY(bounds));
        out.coverage.resize(size_t(out.width) * out.height);
        CGContextRef context = CGBitmapContextCreate(out.coverage.data(), out.width, out.height, 8,
                                                     out.width, gray_, kCGImageAlphaNone);
        if (!context)
            throw Error("Cannot create game glyph bitmap");
        CGContextSetGrayFillColor(context, 1, 1);
        CGContextSetShouldAntialias(context, true);
        CGContextSetShouldSmoothFonts(context, false);
        CGContextSetTextMatrix(context, CGAffineTransformIdentity);
        const CGPoint origin = CGPointMake(-bounds.origin.x, -bounds.origin.y);
        CTFontDrawGlyphs(active_, &glyph, &origin, 1, context);
        CGContextRelease(context);
        for (auto &v : out.coverage)
            v = uint8_t((unsigned(v) * 64 + 127) / 255);
        return out;
    }
    void close() noexcept override {
        if (active_) {
            CFRelease(active_);
            active_ = nullptr;
        }
        if (gray_) {
            CGColorSpaceRelease(gray_);
            gray_ = nullptr;
        }
        descriptors_ = nil;
    }
};
} // namespace
std::shared_ptr<OriginalFontDevice> appleGameFonts() {
    return std::make_shared<AppleGameFonts>();
}
} // namespace rb
