#pragma once
#include "rb/Assets.hpp"
#include "rb/OriginalGameData.hpp"
#include <filesystem>
#include <fstream>

namespace rb::test {
// Test-only KBinXML, one 2x2 uncompressed image and optionally one AP2 frame.
// The two generated files never enter a production target or an original root.
struct ResidentFixture {
    static Property &node(Property &parent, std::string name, uint8_t type = 1, Bytes value = {}) {
        auto &child = parent.children.emplace_back();
        child.name = std::move(name);
        child.type = type;
        child.value = std::move(value);
        return child;
    }
    static Bytes text(std::string value) {
        value += '\0';
        return {value.begin(), value.end()};
    }
    static void word(Bytes &b, uint32_t n) {
        for (int i = 24; i >= 0; i -= 8)
            b.push_back(uint8_t(n >> i));
    }
    static Bytes image(bool movie, bool validMagic = true) {
        PropertyDocument doc;
        doc.root.name = "imgfs";
        Bytes payload;
        auto add = [&](Property &parent, std::string key, const Bytes &data) {
            Bytes value;
            word(value, uint32_t(payload.size()));
            word(value, uint32_t(data.size()));
            word(value, 0xfffffff9u);
            node(parent, std::move(key), 30, std::move(value));
            payload.insert(payload.end(), data.begin(), data.end());
        };
        add(doc.root, "magic", {'N', 'G', 'P', uint8_t(validMagic ? 'F' : 'X')});
        add(doc.root, "cversion", {'t', 'e', 's', 't'});
        PropertyDocument manifest;
        manifest.root.name = "texturelist";
        auto &sheet = node(manifest.root, "texture");
        sheet.attributes = {{"format", text("argb8888rev")}, {"min_filter", text("nearest")},
                            {"mag_filter", text("nearest")}, {"wrap_t", text("clamp")},
                            {"wrap_s", text("clamp")},       {"name", text("sample")}};
        node(sheet, "size", 19, {0, 2, 0, 2});
        auto &sprite = node(sheet, "image");
        sprite.attributes["name"] = text("tile");
        node(sprite, "imgrect", 39, {0, 0, 0, 4, 0, 0, 0, 4});
        node(sprite, "uvrect", 39, {0, 0, 0, 4, 0, 0, 0, 4});
        auto &tex = node(doc.root, "tex");
        add(tex, "texturelist_Exml", manifest.encode());
        auto hash = assetMD5({'t', 'i', 'l', 'e'});
        if (hash[0] <= '9')
            hash.insert(hash.begin(), '_');
        add(tex, hash, {1, 2, 3, 255, 4, 5, 6, 255, 7, 8, 9, 255, 10, 11, 12, 255});
        if (movie) {
            PropertyDocument list;
            list.root.name = "afplist";
            node(list.root, "afp").attributes["name"] = text("sample");
            auto &afp = node(doc.root, "afp");
            add(afp, "afplist_Exml", list.encode());
            Bytes ap2(93);
            for (auto [at, n] : std::initializer_list<std::pair<size_t, uint32_t>>{{0, 0x41503208},
                                                                                   {4, 93},
                                                                                   {8, 0x200},
                                                                                   {24, 0x42700000},
                                                                                   {36, 64},
                                                                                   {48, 92},
                                                                                   {52, 1},
                                                                                   {68, 1},
                                                                                   {76, 24},
                                                                                   {80, 24},
                                                                                   {84, 28}})
                std::memcpy(ap2.data() + at, &n, 4);
            ap2[92] = 128;
            add(afp, "sample", ap2);
            add(node(afp, "bsi"), "sample", {0, 0});
        }
        add(doc.root, "_3__a_Db_Exml", {0, 1, 2, 3, 4, 5, 6});
        auto tree = doc.encode();
        tree.resize(((tree.size() + 36 + 15) & ~size_t(15)) - 36);
        Bytes b = {0x6c, 0xad, 0x8f, 0x89, 0, 3, 0xff, 0xfc};
        word(b, 123);
        word(b, 4096);
        word(b, uint32_t(36 + tree.size()));
        const auto digest = legacyMd5Bytes(tree);
        b.insert(b.end(), digest.begin(), digest.end());
        b.insert(b.end(), tree.begin(), tree.end());
        b.insert(b.end(), payload.begin(), payload.end());
        return b;
    }
    static void tables(OriginalGameTables &t) {
        t.residents.assign(103, {"unused.ifs", 0, 9, 2});
        t.residents[1] = {"tail.ifs", 0, 2, 2};
        t.residents[5] = {"boot.ifs", 0, 0, 2};
        t.residents[102] = t.residents[5];
    }
    static void install(const std::filesystem::path &root) {
        auto dir = root / "data/graphics_rb6";
        if (!std::filesystem::create_directories(dir))
            throw Error("Resident fixture directory exists");
        for (bool movie : {false, true}) {
            const auto data = image(movie);
            std::ofstream f(dir / (movie ? "boot.ifs" : "tail.ifs"), std::ios::binary);
            f.write(reinterpret_cast<const char *>(data.data()), std::streamsize(data.size()));
            if (!f)
                throw Error("Cannot write resident fixture");
        }
    }
    static void remove(const std::filesystem::path &root) {
        std::error_code ec;
        for (auto path : {"data/graphics_rb6/boot.ifs", "data/graphics_rb6/tail.ifs",
                          "data/graphics_rb6", "data"})
            std::filesystem::remove(root / path, ec);
    }
};
} // namespace rb::test
