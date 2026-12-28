#pragma once
#include "rb/OriginalFonts.hpp"
#include "rb/OriginalProcesses.hpp"
#include <filesystem>
#include <map>

namespace rb::test {
// Small original test font: one unhinted rectangle, a blank space and a
// second rectangle. No system or game font is included in the tests.
struct FontFixture {
    static void half(Bytes &b, size_t at, int n) {
        b.at(at) = uint8_t(uint32_t(n) >> 8);
        b.at(at + 1) = uint8_t(n);
    }
    static void word(Bytes &b, size_t at, uint32_t n) {
        half(b, at, n >> 16);
        half(b, at + 2, n & 65535);
    }
    static uint32_t sum(Bytes b) {
        while (b.size() % 4)
            b.push_back(0);
        Reader reader(b);
        uint32_t total = 0;
        while (reader.remaining())
            total += reader.be32();
        return total;
    }
    static std::string family(unsigned index) {
        return "RBTestFace" + std::string(1, char('A' + index));
    }
    static Bytes font(unsigned index) {
        std::map<std::string, Bytes> tables;
        auto &head = tables["head"];
        head.resize(54);
        word(head, 0, 0x10000);
        word(head, 4, 0x10000);
        word(head, 12, 0x5f0f3cf5);
        half(head, 16, 3);
        half(head, 18, 1000);
        word(head, 24, 0xc0000000);
        word(head, 32, 0xc0000000);
        half(head, 36, 80);
        half(head, 40, 520);
        half(head, 42, 700);
        half(head, 46, 8);
        half(head, 48, 2);
        half(head, 50, 1);
        auto &hhea = tables["hhea"];
        hhea.resize(36);
        word(hhea, 0, 0x10000);
        half(hhea, 4, 800);
        half(hhea, 6, -200);
        half(hhea, 10, 600);
        half(hhea, 16, 520);
        half(hhea, 18, 1);
        half(hhea, 34, 4);
        auto &maxp = tables["maxp"];
        maxp.resize(32);
        word(maxp, 0, 0x10000);
        half(maxp, 4, 4);
        half(maxp, 6, 4);
        half(maxp, 8, 1);
        half(maxp, 14, 1);
        auto &os = tables["OS/2"];
        os.resize(78);
        half(os, 2, 600);
        half(os, 4, 400);
        half(os, 6, 5);
        word(os, 42, 1);
        word(os, 58, 0x54455354);
        half(os, 62, 64);
        half(os, 64, 32);
        half(os, 66, 66);
        half(os, 68, 800);
        half(os, 70, -200);
        half(os, 74, 800);
        half(os, 76, 200);
        auto &metrics = tables["hmtx"];
        metrics.resize(16);
        auto &loca = tables["loca"];
        loca.resize(20);
        auto &glyf = tables["glyf"];
        for (size_t i = 0; i < 4; ++i) {
            word(loca, 4 * i, uint32_t(glyf.size()));
            half(metrics, 4 * i, 600);
            if (i == 1)
                continue;
            half(metrics, 4 * i + 2, 80);
            auto n = glyf.size();
            glyf.resize(n + 36);
            half(glyf, n, 1);
            half(glyf, n + 2, 80);
            half(glyf, n + 6, 520);
            half(glyf, n + 8, 700);
            half(glyf, n + 10, 3);
            word(glyf, n + 14, 0x01010101);
            half(glyf, n + 18, 80);
            half(glyf, n + 22, 440);
            half(glyf, n + 28, 700);
            half(glyf, n + 32, -700);
        }
        word(loca, 16, uint32_t(glyf.size()));
        auto &cmap = tables["cmap"];
        cmap.resize(52);
        half(cmap, 2, 1);
        half(cmap, 4, 3);
        half(cmap, 6, 1);
        word(cmap, 8, 12);
        size_t p = 12;
        for (int n :
             {4, 40, 0, 6, 4, 1, 2, 32, 66, 65535, 0, 32, 65, 65535, -31, -63, 1, 0, 0, 0}) {
            half(cmap, p, n);
            p += 2;
        }
        auto &post = tables["post"];
        post.resize(32);
        word(post, 0, 0x30000);
        half(post, 8, -100);
        half(post, 10, 50);
        auto &name = tables["name"];
        name.resize(78);
        half(name, 2, 6);
        half(name, 4, 78);
        const auto familyName = family(index);
        const std::string labels[] = {familyName, "Regular",     familyName + "-1",
                                      familyName, "Version 1.0", familyName + "-Regular"};
        for (size_t i = 0; i < 6; ++i) {
            const auto base = 6 + 12 * i;
            half(name, base, 3);
            half(name, base + 2, 1);
            half(name, base + 4, 1033);
            half(name, base + 6, int(i + 1));
            half(name, base + 8, int(labels[i].size() * 2));
            half(name, base + 10, int(name.size() - 78));
            for (char c : labels[i]) {
                name.push_back(0);
                name.push_back(uint8_t(c));
            }
        }
        Bytes file(12 + 16 * tables.size());
        word(file, 0, 0x10000);
        half(file, 4, int(tables.size()));
        half(file, 6, 128);
        half(file, 8, 3);
        half(file, 10, 32);
        p = 12;
        size_t headStart = 0;
        for (const auto &[key, table] : tables) {
            if (key == "head")
                headStart = file.size();
            std::memcpy(file.data() + p, key.data(), 4);
            word(file, p + 4, sum(table));
            word(file, p + 8, uint32_t(file.size()));
            word(file, p + 12, uint32_t(table.size()));
            file.insert(file.end(), table.begin(), table.end());
            while (file.size() % 4)
                file.push_back(0);
            p += 16;
        }
        word(file, headStart + 8, 0xb1b0afba - sum(file));
        return file;
    }
    static Bytes collection() {
        Bytes bytes(20);
        word(bytes, 0, 0x74746366);
        word(bytes, 4, 0x10000);
        word(bytes, 8, 2);
        for (unsigned i = 0; i < 2; ++i) {
            auto ttf = font(i);
            const auto start = uint32_t(bytes.size());
            word(bytes, 12 + 4 * i, start);
            const auto tables = Reader(ttf, 4).be16();
            for (unsigned j = 0; j < tables; ++j) {
                const auto p = 12 + 16 * j;
                const auto offset = Reader(ttf, p + 8).be32();
                if (Reader(ttf, p).be32() == 0x68656164)
                    word(ttf, offset + 8, 0);
                word(ttf, p + 8, start + offset);
            }
            bytes.insert(bytes.end(), ttf.begin(), ttf.end());
        }
        return bytes;
    }
    static OriginalBootText labels() {
        OriginalBootText text;
        text.title = "AB";
        text.separator = "A";
        text.captions.fill("AB");
        text.status.fill("B");
        text.usb.title = {"AB", "BA"};
        text.usb.description = {"BA", "AB"};
        text.usb.number = "A";
        text.usb.sprite = "tile";
        text.usb.offsets = {{{81, 6}, {81, 34}, {9, 61}}};
        text.security = text.usb;
        text.security.number = "B";
        text.volumeIds = {23318, 9472, 9472, 23318};
        for (unsigned i = 0; i < text.volumeCurve.size(); ++i) text.volumeCurve[i] = uint8_t(i);
        return text;
    }
    static OriginalFontTables table() {
        OriginalFontTables t;
        for (unsigned i = 0; i < 4; ++i)
            t.files[i] = "/data/fonts/" + family(i) + ".ttf";
        for (unsigned i = 0; i < 20; ++i) {
            const auto name = family(i % 4);
            t.styles[i].name.assign(name.begin(), name.end());
            t.styles[i].size = 16;
            t.styles[i].charset = 1;
            t.styles[i].selector = i > 0 && i < 15 ? int(i % 5) : -1;
            if (i == 3) {
                t.styles[i].outline = 1;
                t.styles[i].color = 0xff000000;
            }
        }
        t.initial = u" AB";
        t.fixed = {u"AB", u"AB", u"AB"};
        t.encoded = {"AB", "AB"};
        for (unsigned i = 0; i < 267; ++i)
            t.phrases.push_back({17 + i % 3, u"AB"});
        return t;
    }
    static void install(const std::filesystem::path &root) {
        const auto folder = root / "data/fonts";
        if (!std::filesystem::create_directories(folder))
            throw Error("Font fixture exists");
        for (unsigned i = 0; i < 4; ++i) {
            std::ofstream f(folder / (family(i) + ".ttf"), std::ios::binary);
            const auto b = font(i);
            f.write(reinterpret_cast<const char *>(b.data()), std::streamsize(b.size()));
            if (!f)
                throw Error("Cannot write generated font");
        }
    }
    static void remove(const std::filesystem::path &root) {
        std::error_code ec;
        const auto folder = root / "data/fonts";
        for (unsigned i = 0; i < 4; ++i)
            std::filesystem::remove(folder / (family(i) + ".ttf"), ec);
        std::filesystem::remove(folder, ec);
        std::filesystem::remove(root / "data", ec);
    }
};
struct RecordingFonts final : OriginalFontDevice {
    unsigned additions = 0, selections = 0, releases = 0, stopAt = 0;
    bool add(const Bytes &, const std::vector<OriginalFontFace> &faces) override {
        ++additions;
        return !faces.empty() && stopAt != additions;
    }
    std::u16string decode932(std::string_view text) override {
        return {text.begin(), text.end()};
    }
    bool select(const OriginalFontFace &, const OriginalFontTables::Style &) override {
        return ++selections != stopAt;
    }
    std::optional<FontCoverage> glyph(char16_t c) override {
        if (c == u' ')
            return FontCoverage{0, 0, 0, 12, 6, 16, {}};
        if (c != u'A' && c != u'B')
            return std::nullopt;
        return FontCoverage{3, 2, 1, 2, 5, 16, {0, 32, 64, 64, 32, 0}};
    }
    void close() noexcept override {
        ++releases;
    }
};
} // namespace rb::test
