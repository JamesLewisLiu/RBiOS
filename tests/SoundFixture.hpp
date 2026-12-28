#pragma once
#include "rb/OriginalSystemSound.hpp"
#include <filesystem>
#include <fstream>

namespace rb::test {
class RecordingAudio final : public OriginalSoundOutput {
  public:
    bool available = true;
    unsigned starts = 0, closes = 0;
    std::shared_ptr<OriginalSoundSource> source;
    bool open(std::shared_ptr<OriginalSoundSource> value) override {
        ++starts;
        if (!available || source)
            return false;
        source = std::move(value);
        return true;
    }
    void close() noexcept override {
        if (source)
            ++closes;
        source.reset();
    }
};

// Test-only little-endian stereo RIFF and SD9 records. The short ADPCM
// block has one padded frame, which must be retained for the system bank.
struct SoundFixture {
    template <typename T> static void put(Bytes &data, size_t offset, T value) {
        if (offset + sizeof(T) > data.size())
            throw Error("Invalid sound fixture offset");
        std::memcpy(data.data() + offset, &value, sizeof(value));
    }
    static Bytes pcm(int16_t amplitude = 8192, uint32_t frames = 8) {
        Bytes wave(44 + 4 * frames);
        std::memcpy(wave.data(), "RIFF", 4);
        put(wave, 4, 36 + 4 * frames);
        std::memcpy(wave.data() + 8, "WAVEfmt ", 8);
        put(wave, 16, 16u);
        put(wave, 20, 0x00020001u);
        put(wave, 24, 44100u);
        put(wave, 28, 176400u);
        put(wave, 32, 0x00100004u);
        std::memcpy(wave.data() + 36, "data", 4);
        put(wave, 40, 4 * frames);
        for (size_t i = 0; i < frames; ++i) {
            put(wave, 44 + 4 * i, amplitude);
            put(wave, 46 + 4 * i, int16_t(-amplitude));
        }
        return wave;
    }
    static Bytes adpcm() {
        Bytes wave(82);
        std::memcpy(wave.data(), "RIFF", 4);
        put(wave, 4, 74u);
        std::memcpy(wave.data() + 8, "WAVEfmt ", 8);
        put(wave, 16, 26u);
        put(wave, 20, 0x00020002u);
        put(wave, 24, 44100u);
        put(wave, 28, 176400u);
        put(wave, 32, 0x00040010u);
        put(wave, 36, 0x00040008u);
        put(wave, 40, 0x01000001u);
        std::memcpy(wave.data() + 46, "fact", 4);
        put(wave, 50, 4u);
        put(wave, 54, 3u);
        std::memcpy(wave.data() + 58, "data", 4);
        put(wave, 62, 16u);
        put(wave, 68, 0x00100010u);
        for (size_t at : {72, 76}) {
            put(wave, at, int16_t(4096));
            put(wave, at + 2, int16_t(-4096));
        }
        return wave;
    }
    static Bytes effect(uint16_t index, bool alt = false) {
        const auto data = index == 3 ? adpcm() : pcm(alt ? 2048 : 8192, index == 4 ? 6615 : 8);
        Bytes out(32);
        std::memcpy(out.data(), "SD9", 3);
        put(out, 4, 32u);
        put(out, 8, uint32_t(data.size()));
        out[12] = '1';
        out[13] = index == 3 ? '2' : '3';
        put(out, 14, int16_t(index <= 2 ? 1 : -1));
        put(out, 16, int16_t(64));
        put(out, 18, int16_t(1));
        put(out, 30, index);
        out.insert(out.end(), data.begin(), data.end());
        return out;
    }
    static Bytes music(uint32_t entries = 1) {
        const auto wave = adpcm();
        Bytes out(72 + 4 * entries);
        put(out, 16, uint32_t(out.size()));
        put(out, 20, entries);
        for (uint32_t i = 0; i < entries; ++i) {
            const auto start = uint32_t(out.size());
            put(out, 72 + 4 * i, start);
            out.resize(start + 24);
            std::memcpy(out.data() + start, "2DX9", 4);
            put(out, start + 4, 24u);
            put(out, start + 8, uint32_t(wave.size()));
            put(out, start + 14, int16_t(i));
            put(out, start + 16, int16_t(64));
            put(out, start + 18, int16_t(1));
            out.insert(out.end(), wave.begin(), wave.end());
        }
        return out;
    }
    static OriginalSoundTable table() {
        OriginalSoundTable out;
        for (unsigned i = 0; i <= 10; ++i) out.attract[i] = i/10.;
        out.front.fill(1.);
        out.rear.fill(.9);
        out.front[0] = out.rear[0] = 0.;
        for (uint32_t i = 0; i < 234; ++i)
            out.names.emplace(i * 80, "sample" + std::to_string(i));
        out.large[189] = 1;
        out.names.emplace(189 * 80 + 1, "alternative");
        return out;
    }
    static std::filesystem::path dir(const std::filesystem::path &root) {
        return root / "data/sound/sys_sd_rb6";
    }
    static void write(const std::filesystem::path &path, const Bytes &data) {
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        f.write(reinterpret_cast<const char *>(data.data()), std::streamsize(data.size()));
        if (!f)
            throw Error("Cannot write generated sound fixture");
    }
    static void install(const std::filesystem::path &root) {
        const auto folder = dir(root);
        if (!std::filesystem::create_directories(folder))
            throw Error("Generated sound directory exists");
        const auto files = table();
        Bytes header(72 + 234 * 80 * 4);
        for (const auto &[key, name] : files.names) {
            put(header, 72 + 4 * key, 1u);
            write(folder / (name + ".sd9"), effect(uint16_t(key / 80), key % 80 != 0));
        }
        write(folder / "sys_sound.ssh", header);
        write(folder / "music.2dx", music());
        write(folder / "next.2dx", music(2));
    }
    static void remove(const std::filesystem::path &root) {
        std::error_code ec;
        const auto folder = dir(root);
        const auto files = table();
        for (const auto &file : files.names)
            std::filesystem::remove(folder / (file.second + ".sd9"), ec);
        for (const auto &name : {"sys_sound.ssh", "music.2dx", "next.2dx"})
            std::filesystem::remove(folder / name, ec);
        for (const auto &directory : {folder, root / "data/sound", root / "data"})
            std::filesystem::remove(directory, ec);
    }
};
} // namespace rb::test
