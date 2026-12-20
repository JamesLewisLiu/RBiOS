#include "rb/Assets.hpp"
#include "rb/OriginalFonts.hpp"
#include <algorithm>

namespace rb {
namespace {
size_t offset(const Bytes &pe, uint32_t address, size_t length) {
    if (address < 0x10000000)
        throw Error("Invalid font table address");
    return gameTableOffset(pe, address - 0x10000000, length);
}
std::u16string wide(const Bytes &pe, uint32_t address, size_t max) {
    Reader r(pe, offset(pe, address, 2));
    std::u16string text;
    for (size_t i = 0; i < max; ++i) {
        const auto c = r.u16();
        if (!c) {
            offset(pe, address, 2 * (i + 1));
            return text;
        }
        text += char16_t(c);
    }
    throw Error("Unterminated font text");
}
std::string narrow(const Bytes &pe, uint32_t address, size_t limit) {
    return cstring(pe, offset(pe, address, limit), limit);
}
uint32_t scalar(const Bytes &pe, uint32_t address) {
    return Reader(pe, offset(pe, address, 4)).u32();
}
uint32_t color(const Bytes &pe, uint32_t address) {
    const auto f = Reader(pe, offset(pe, address, 4)).f32();
    if (!(f >= 0 && f <= 1))
        throw Error("Invalid font color component");
    return uint32_t(f * 255.f);
}
uint32_t tag(const char (&s)[5]) {
    return uint32_t(s[0]) << 24 | uint32_t(s[1]) << 16 | uint32_t(s[2]) << 8 | uint32_t(s[3]);
}
} // namespace
OriginalFontTables OriginalFontTables::read(const Bytes &pe) {
    OriginalFontTables t;
    Reader paths(pe, offset(pe, 0x102aee8c, 16));
    for (auto &path : t.files) {
        path = narrow(pe, paths.u32(), 256);
        if (path.rfind("/data/", 0) != 0 || path.find("..") != std::string::npos ||
            path.find_first_of(":\\") != std::string::npos)
            throw Error("Invalid game font path");
    }
    // 10188030, 10188000 and 10187F20 run in this CRT table order.
    const auto dark = color(pe, 0x102975e0);
    const auto accent = 0xff000000u | color(pe, 0x102975d8) << 16 | color(pe, 0x102975dc) << 8;
    const auto korean = wide(pe, 0x101ab00c, 32);
    Reader defs(pe, offset(pe, 0x101ab028, 20 * 20));
    for (uint32_t i = 0; i < 20; ++i) {
        if (defs.u32() != i)
            throw Error("Unexpected game font index");
        auto &style = t.styles[i];
        style.name = wide(pe, defs.u32(), 32);
        style.size = defs.u32();
        const bool decorated = (defs.u32() & 255) != 0;
        style.selector = defs.i32();
        if (!style.size || style.size > 128 || style.name.empty() || style.selector < -1 ||
            style.selector > 4)
            throw Error("Invalid game font style");
        if (decorated) {
            style.outline = 1;
            style.color = i == 12   ? (0xff000000u | dark * 0x010101u)
                          : i == 15 ? accent
                                    : 0xff000000u;
        }
        if (style.name == korean)
            style.charset = 129;
    }
    t.initial = wide(pe, scalar(pe, 0x102ad07c), 4096);
    t.fixed[0] = wide(pe, 0x101aac48, 256);
    t.fixed[1] = wide(pe, 0x101aac24, 32);
    t.fixed[2] = wide(pe, 0x1024d540, 4096);
    // 1016A9D0/1016A910 concatenate bytes before conversion, not one
    // platform string per label. The actual CP932 conversion is deferred.
    for (uint32_t i = 0; i < 945; ++i) {
        const uint32_t row = 0x101b4198 + 556 * i;
        t.encoded[0] += narrow(pe, row + 56, 128);
        t.encoded[0] += narrow(pe, row + 184, 128);
    }
    t.encoded[0] += narrow(pe, 0x101aad2c, 8);
    for (uint32_t i = 0; i < 112; ++i)
        t.encoded[1] += narrow(pe, scalar(pe, 0x101b06e4 + 28 * i), 64);
    t.encoded[1] += narrow(pe, 0x101aad34, 128);
    if (t.encoded[0].size() >= 0x8000 || t.encoded[1].size() >= 0x10000)
        throw Error("Font preload text exceeds original capacity");
    // 100B0530 visits regions 0, 2 and 3, using the second pair for 2.
    for (uint32_t region : {0, 2, 3})
        for (uint32_t i = 0; i < 89; ++i) {
            const uint32_t row = 0x1024cf40 + 16 * i + (region == 2 ? 8 : 0);
            auto group = scalar(pe, row);
            if (group > 4)
                group = 0;
            const auto base = 0x1024d4d0 + 20 * group;
            auto id = scalar(pe, base + 4 * region);
            if (id == UINT32_MAX)
                id = scalar(pe, base);
            if (id >= t.styles.size())
                throw Error("Invalid regional font index");
            t.phrases.push_back({id, wide(pe, scalar(pe, row + 4), 4096)});
        }
    return t;
}
std::vector<OriginalFontFace> OriginalFontFace::read(const Bytes &font) {
    Reader file(font);
    std::vector<uint32_t> offsets;
    if (file.be32() == tag("ttcf")) {
        file.skip(4);
        const auto count = file.be32();
        if (!count || count > 64)
            throw Error("Invalid font collection count");
        for (uint32_t i = 0; i < count; ++i)
            offsets.push_back(file.be32());
    } else
        offsets.push_back(0);
    std::vector<OriginalFontFace> faces;
    for (auto base : offsets) {
        Reader face(font, base);
        if (face.be32() != 0x00010000)
            throw Error("Unsupported game font type");
        const auto count = face.be16();
        face.skip(6);
        uint32_t table = 0, size = 0;
        for (uint32_t i = 0; i < count; ++i) {
            auto id = face.be32();
            face.skip(4);
            auto off = face.be32(), n = face.be32();
            if (uint64_t(off) + n > font.size())
                throw Error("Font table outside file");
            if (id == tag("name")) {
                table = off;
                size = n;
            }
        }
        if (!table || size < 6)
            throw Error("Missing game font names");
        Reader names(font, table);
        names.skip(2);
        const auto n = names.be16(), strings = names.be16();
        if (6 + 12u * n > size || strings > size)
            throw Error("Invalid font name directory");
        auto &item = faces.emplace_back();
        for (uint32_t i = 0; i < n; ++i) {
            auto platform = names.be16();
            names.skip(2);
            auto language = names.be16(), id = names.be16();
            auto length = names.be16(), where = names.be16();
            if (platform != 3 || (id != 1 && id != 4 && id != 6 && id != 16))
                continue;
            if (uint32_t(strings) + where + length > size || (length & 1))
                throw Error("Invalid localized font name");
            Reader value(font, size_t(table) + strings + where);
            std::u16string text;
            for (unsigned k = 0; k < length; k += 2)
                text += char16_t(value.be16());
            if (text.empty() || text.find(u'\0') != std::u16string::npos)
                continue;
            if (id == 6 && (item.postScript.empty() || language == 1033))
                item.postScript = text;
            item.names.push_back(std::move(text));
        }
        if (item.postScript.empty())
            throw Error("Missing game font PostScript name");
    }
    return faces;
}
} // namespace rb
