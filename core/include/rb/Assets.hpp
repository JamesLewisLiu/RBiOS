#pragma once
#include "Property.hpp"
#include <array>
#include <functional>

namespace rb {
struct IfsEntry {
    std::string path;
    size_t offset = 0, size = 0;
};
class IfsArchive {
    Bytes bytes_;
    size_t base_ = 0;
    std::vector<IfsEntry> entries_;
    std::vector<Bytes> members_;

  public:
    explicit IfsArchive(Bytes);
    // Detached member payloads, with the original file offsets and names.
    IfsArchive(std::vector<IfsEntry>, std::vector<Bytes>);
    const std::vector<IfsEntry> &entries() const {
        return entries_;
    }
    Bytes read(const std::string &) const;
};
Bytes decodeAvsLz(const Bytes &, size_t expected, size_t limit = 64 * 1024 * 1024);
Bytes decodeTextureBytes(const Bytes &, size_t expected);
// Original-format compatibility only: IFS names, cache files and local timing tags.
// Keep the working set bounded even for large, unmodified cache entries.
class LegacyMd5 {
  public:
    void update(const uint8_t *data, size_t length);
    std::array<uint8_t, 16> finish() const;
  private:
    void block(const uint8_t *);
    uint32_t state_[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    std::array<uint8_t, 64> pending_{};
    uint64_t bytes_ = 0;
};
std::array<uint8_t,16> legacyMd5Bytes(const Bytes &);
std::string assetMD5(const Bytes &);
struct TextureInfo {
    std::string nameCP932, member;
    std::array<int32_t, 4> imageRect{}, uvRect{};
    bool compressed = false;
};
std::vector<TextureInfo> textureList(const IfsArchive &);
Bytes texturePixels(const IfsArchive &, const TextureInfo &);
struct Wave {
    uint16_t format = 0, channels = 0, blockAlign = 0, bits = 0, samplesPerBlock = 0;
    uint32_t sampleRate = 0;
    uint64_t frames = 0;
    std::vector<std::array<int16_t, 2>> coefficients;
    Bytes encoded;
    static Wave parse(const Bytes &wrapper);
    // Decode one block, suitable for streaming/seek. PCM frames are interleaved.
    std::vector<int16_t> decodeBlock(size_t index) const;
    size_t blockCount() const {
        return encoded.size() / blockAlign;
    }
};
struct Song {
    size_t index = 0;
    std::string titleCP932, artistCP932, chartPrefix, audioPrefix;
    std::array<uint8_t, 4> levels{}; // original signed bytes at catalog +460
    int32_t timingOption = 0; // catalog +464, copied to CMusicSheet2 +84; not stage end time
    std::array<uint8_t, 4> audioSuffix{}; // +549, space means unsuffixed
    std::string chartPath(unsigned difficulty) const; // 0x1008DB80
    std::string audioPath(unsigned difficulty) const; // 0x1008DAF0
};
// File-backed data only. This never loads or executes a Windows image.
size_t gameTableOffset(const Bytes &pe, uint32_t rva, size_t length);
std::vector<Song> readCatalog(const Bytes &pe);
} // namespace rb
