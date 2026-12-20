#pragma once
#include "rb/OriginalWordFilter.hpp"
#include <filesystem>
#include <fstream>

namespace rb::test {
struct WordFilterFixture {
    static Bytes file(uint32_t crc, std::string_view body) {
        Bytes data{
            'T',          'A', 'B', uint8_t(crc >> 24), uint8_t(crc >> 16), uint8_t(crc >> 8),
            uint8_t(crc), '\n'};
        data.insert(data.end(), body.begin(), body.end());
        return data;
    }
    static Bytes file() {
        // The second declared count deliberately differs from its row length.
        return file(0x3f113174,
                    "2,7,1,1,1,1\n1,level,2,rank,\n7,probe\n2,check\n3,sample\n4,start\n5,end\n");
    }
    static OriginalWordFilter::Removals removals() {
        OriginalWordFilter::Removals out;
        for (size_t i = 0; i < out.size(); ++i)
            out[i] = std::string{char(0x81), char(0x40 + i)};
        return out;
    }
    static void install(const std::filesystem::path &root) {
        const auto folder = root / "data/others";
        if (!std::filesystem::create_directories(folder))
            throw Error("Generated word directory exists");
        const auto bytes = file();
        std::ofstream out(folder / "taboo", std::ios::binary);
        out.write(reinterpret_cast<const char *>(bytes.data()), std::streamsize(bytes.size()));
        if (!out)
            throw Error("Cannot write generated word fixture");
    }
    static void remove(const std::filesystem::path &root) {
        std::error_code ec;
        for (auto name : {"data/others/taboo", "data/others", "data"})
            std::filesystem::remove(root / name, ec);
    }
};
} // namespace rb::test
