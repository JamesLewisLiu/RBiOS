#include "rb/OriginalSystemSound.hpp"
#include "rb/Assets.hpp"
#include "rb/AvsMountRegistry.hpp"
#include "rb/AvsTasks.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>

namespace rb {
namespace {
using Table = OriginalSoundTable;
constexpr uint32_t voices = Table::effects + Table::music;
constexpr uint32_t testPreviewKey = 189 * Table::variations + 5;
constexpr uint32_t controlBase = 133132, selectionBase = 132664, pathBase = 329204,
                   scratchBase = 329520;
constexpr uint32_t streamBase = 329460, headerFlag = 329200, headerCapacity = 0x1fee0;
constexpr char soundPath[] = "/data/sound/sys_sd_rb6/";
constexpr int32_t noMemory = int32_t(0x8007000eu);
constexpr uint32_t stopped = UINT32_MAX;
static_assert(scratchBase + 0xa00000 == 0xa50730 && 8 + headerCapacity == 130792);
static_assert(std::atomic<uint64_t>::is_always_lock_free &&
              std::atomic<float>::is_always_lock_free);
template <typename T> void put(uint8_t *p, T value) {
    std::memcpy(p, &value, sizeof(T));
}
template <typename T> T get(const uint8_t *p) {
    T v;
    std::memcpy(&v, p, sizeof(T));
    return v;
}
uint32_t word(const uint8_t *p) {
    return get<uint32_t>(p);
}
int16_t half(const uint8_t *p) {
    return get<int16_t>(p);
}
float gain(int32_t value) {
    return value <= -10000 ? 0.f : float(std::pow(10., std::min(0, value) / 2000.));
}
// Both 100504D0 and 10050EE0 use the ACM destination size calculated from
// the complete data blocks. The streaming harness instead uses RIFF fact.
std::vector<int16_t> decode(Wave wave, uint32_t limit) {
    if (wave.sampleRate != OriginalSoundSource::rate || wave.channels != 2)
        throw Error("Unexpected system sound format");
    if (wave.format == 2)
        wave.frames = uint64_t(wave.blockCount()) * wave.samplesPerBlock;
    if (!wave.frames || wave.frames > limit / 4)
        throw Error("System sound exceeds decoded buffer");
    std::vector<int16_t> pcm;
    pcm.reserve(size_t(wave.frames) * 2);
    if (wave.format == 1) {
        pcm.resize(size_t(wave.frames) * 2);
        std::memcpy(pcm.data(), wave.encoded.data(), wave.encoded.size());
    } else {
        for (size_t i = 0; i < wave.blockCount(); ++i) {
            const auto block = wave.decodeBlock(i);
            pcm.insert(pcm.end(), block.begin(), block.end());
        }
    }
    if (pcm.size() != wave.frames * 2)
        throw Error("Short system sound decode");
    return pcm;
}
struct Record {
    std::array<uint8_t, 112> bytes{};
    Record() {
        // 10050460, device linkage and independent front/rear volume factors.
        put(bytes.data() + 32, 1u);
        put(bytes.data() + 72, 1.0);
        put(bytes.data() + 80, 1.0);
    }
};
struct Stream {
    std::array<uint8_t, 104> bytes{};
    Stream() {
        put(bytes.data(), 1u);
        put(bytes.data() + 88, 1.0);
        put(bytes.data() + 96, 1.0);
    }
};
static_assert(sizeof(Record) == 112 && sizeof(Stream) == 104);
} // namespace

struct OriginalSoundSource::Sample {
    std::vector<int16_t> pcm;
    const uint32_t frames, copies;
    const int16_t group;
    // A control write increments the high word, so completion of an earlier
    // render can never consume or rewind a newly retriggered voice.
    std::array<std::atomic<uint64_t>, 5> cursor;
    std::atomic<float> front{1}, rear{1}, left{1}, right{1};
    // Optional SD9 loop bounds in decoded stereo frames, fixed before publication.
    uint32_t loopStart = 0, loopEnd = 0;
    uint32_t next = 0;
    int32_t attenuation = 0;
    explicit Sample(std::vector<int16_t> samples, int16_t group)
        : pcm(std::move(samples)), frames(uint32_t(pcm.size() / 2)),
          copies((group >= 0 && group != 255) || frames * 4 > 0x400000
                     ? 1u
                     : 4u + (uint64_t(frames) * 1000 / rate >= 150)),
          group(group) {
        for (auto &v : cursor)
            v.store(stopped);
    }
    bool active() const {
        for (uint32_t i = 0; i < copies; ++i)
            if (uint32_t(cursor[i].load()) != stopped)
                return true;
        return false;
    }
    static constexpr uint64_t looping = uint64_t(1) << 63;
    void position(uint32_t index, uint32_t frame, bool loop = false) {
        const auto generation = ((cursor[index].load() >> 32) + 1) & 0x7fffffffu;
        cursor[index].store((loop ? looping : 0) | (generation << 32) | frame);
    }
    void halt() {
        for (uint32_t i = 0; i < copies; ++i)
            position(i, stopped);
    }
    void trigger(bool loop = false) {
        if (loop && loopEnd) {
            // 10050200 -> 10050090 uses a single pair outside the duplicate rotation.
            halt();
            position(0, 0, true);
            return;
        }
        // 1004FD00 then 100500C0: rewind this duplicate pair, not the bank.
        position(next, 0, loop);
        next = (next + 1) % copies;
    }
    void volume(int32_t a, int32_t b) {
        attenuation = a;
        front.store(gain(a));
        rear.store(gain(b));
    }
    void pan(int32_t p) {
        left.store(gain(-std::max(0, p)));
        right.store(gain(std::min(0, p)));
    }
};
OriginalSoundSource::OriginalSoundSource() {
    for (auto &entry : slots_)
        entry.store(nullptr);
}
void OriginalSoundSource::publish(size_t slot, Sample *sample) {
    // Exactly one serialized publisher and one non-reentrant render consumer.
    // Retire an old buffer on the publisher, after the in-flight pull finishes.
    if (slots_[slot].exchange(sample))
        while (reading_.load())
            std::this_thread::yield();
}
bool OriginalSoundSource::render(float *left, float *right, uint32_t count, float *rearLeft,
                                 float *rearRight) noexcept {
    if (!left || !right || bool(rearLeft) != bool(rearRight))
        return false;
    for (auto *p : {left, right, rearLeft, rearRight})
        if (p)
            std::fill_n(p, count, 0.f);
    if (reading_.exchange(true))
        return false;
    bool playing = false;
    for (auto &entry : slots_) {
        auto *s = entry.load();
        if (!s)
            continue;
        for (uint32_t i = 0; i < s->copies; ++i) {
            auto &voice = s->cursor[i];
            auto pos = voice.load();
            const uint32_t start = uint32_t(pos);
            if (start >= s->frames)
                continue;
            playing = true;
            const bool loop = (pos & Sample::looping) != 0;
            const auto end = loop && s->loopEnd ? s->loopEnd : s->frames;
            const auto n = loop ? count : std::min(count, s->frames - start);
            uint32_t next = start;
            const float l = s->left.load() / 32768.f, r = s->right.load() / 32768.f;
            const float a = s->front.load(), b = s->rear.load();
            for (uint32_t j = 0; j < n; ++j) {
                const auto offset = 2 * next;
                if (++next == end) next = loop ? s->loopStart : stopped;
                const float x = l * s->pcm[offset], y = r * s->pcm[offset + 1];
                left[j] += a * x;
                right[j] += a * y;
                if (rearLeft) {
                    rearLeft[j] += b * x;
                    rearRight[j] += b * y;
                }
            }
            voice.compare_exchange_strong(pos, (pos & 0xffffffff00000000ull) | next);
        }
    }
    if (playing)
        for (auto *p : {left, right, rearLeft, rearRight})
            if (p)
                for (uint32_t i = 0; i < count; ++i)
                    p[i] = std::clamp(p[i], -1.f, 1.f);
    clock_.fetch_add(count);
    reading_.store(false);
    return playing;
}

// 10051DD0: compose the source pan with the percentage passed by the caller.
int32_t OriginalSystemSound::musicPan(float shift, float setting, float header) {
    const int p = 2 * int(header * 100.f / 128.f) - 100;
    int center = int(std::log10(std::max(2, 100 - std::abs(p)) / 100.) * 2000.);
    if (p > 0)
        center = -center;
    if (!p)
        center = 0;
    const int x = 2 * int(std::clamp((setting >= 0 ? setting : 50.f) + shift, 0.f, 100.f)) - 100;
    return std::clamp(center + x * (x > 0 ? 10000 - center : 10000 + center) / 100, -10000, 10000);
}
int32_t OriginalSystemSound::musicVolume(float master, float channel, float level) {
    // 10051F10: the original saturation at master 127 precedes header trim.
    const double v = double(master) * channel / 127.;
    auto db = (master <= 0 || v <= 0) ? -10000. : std::log10(v / 127.) * 2000.;
    if (master >= 127 || v >= 127)
        db = 0;
    return std::max(-10000, int((127 - int(level)) * -37.5 + db));
}

struct OriginalSystemSound::Impl {
    using Sample = OriginalSoundSource::Sample;
    State info;
    Table names;
    Bytes image;
    std::array<uint8_t, 234 * 12> rows{};
    unsigned mixState = 0, recoveryStep = 1;
    std::array<uint16_t, Table::effects> selections{};
    std::unique_ptr<std::array<uint32_t, 2>> manager;
    std::array<std::unique_ptr<Stream>, Table::music> streams;
    std::array<std::unique_ptr<Record>, Table::effects> primary, secondary;
    std::array<std::unique_ptr<uint8_t[]>, Table::effects> extra;
    std::array<std::unique_ptr<Sample>, voices> sounds;
    std::shared_ptr<OriginalSoundSource> source;
    std::shared_ptr<OriginalSoundOutput> output;
    AvsMountRegistry *files = nullptr;
    AvsTasks *tasks = nullptr;
    mutable std::mutex gate;
    std::condition_variable wake;
    // The selection loop reads this while the worker owns the decoder lock.
    std::atomic<bool> pendingMusic{false};
    std::string musicPath;
    bool entered = false, closing = false;
    uint8_t *at(size_t offset) {
        return image.data() + offset;
    }
    uint8_t *control(uint32_t n) {
        return at(controlBase + 6 * n);
    }
    Record &record(uint16_t index) {
        return *(index ? secondary[index] : primary[0]);
    }
    void replace(size_t slot, std::unique_ptr<Sample> sample) {
        source->publish(slot, sample.get());
        sounds[slot] = std::move(sample);
    }
    void construct() {
        // 10052750: normalized owner links, no native address in a 32-bit row.
        put(at(0), 0x10296fd8u);
        for (uint32_t n = 0; n < 32678; ++n) {
            put(control(n), int16_t(127));
            put(control(n) + 2, int16_t(64));
        }
        put(at(329488), 50.f);
        for (uint32_t i = 0; i < Table::music; ++i)
            put(at(329492 + 4 * i), 127.f);
        at(329517)[0] = 10;
        put(at(329518), uint16_t(0x1e1e));
    }
    void device() {
        manager = std::make_unique<std::array<uint32_t, 2>>();
        put(at(4), 1u);
        source = std::make_shared<OriginalSoundSource>();
        if (!output || !output->open(source))
            throw Error("System audio output unavailable");
        (*manager)[1] = 1;
        info.device = true;
        for (uint32_t i = 0; i < Table::music; ++i) {
            streams[i] = std::make_unique<Stream>();
            put(at(streamBase + 4 * i), i + 1);
            ++info.streams;
        }
        for (uint32_t i = 0; i < Table::effects; ++i) {
            primary[i] = std::make_unique<Record>();
            secondary[i] = std::make_unique<Record>();
            put(at(130792 + 4 * i), 2 * i + 1);
            put(at(131728 + 4 * i), 2 * i + 2);
            info.effects += 2;
        }
        for (uint32_t i = 0; i < Table::effects; ++i)
            if (names.large[i] == 1) {
                extra[i].reset(new uint8_t[0x800000]);
                ++info.extraBuffers;
            }
    }
    void mirror() {
        std::memcpy(selections.data(), at(selectionBase), Table::effects * 2);
    }
    std::unique_ptr<AvsMountedFile> open(const std::string &path) {
        for (unsigned tryIndex = 0; tryIndex < 3; ++tryIndex) {
            std::unique_ptr<AvsMountedFile> file;
            ++info.attempts;
            if (files->open(path, file, 1, 0644) == 0) {
                ++info.opened;
                return file;
            }
        }
        return {};
    }
    int32_t header() {
        // 100531CA..10053209: success is based on opening the file. The
        // original requests more bytes than the supplied SSH actually holds.
        auto file = open(std::string(soundPath) + "sys_sound.ssh");
        if (!file)
            return 1;
        if (file->seek(0, 0) < 0)
            throw Error("System sound table seek failed");
        const auto n = file->read(at(8), headerCapacity);
        if (n < 0)
            throw Error("System sound table read failed");
        info.headerBytes = uint32_t(n);
        put(at(headerFlag), 1u);
        info.headerReady = true;
        return 0;
    }
    int32_t volume(uint16_t index, int16_t value) {
        if (index >= Table::effects || !info.device)
            return 0;
        value = std::clamp<int16_t>(value, 0, 127);
        put(control(index), value);
        auto *sample = sounds[index].get();
        if (!sample)
            return 1;
        const auto *r = record(index).bytes.data();
        const double requested =
            value ? std::log10(double(value) / 127. * (112. / 127.)) * 4000. : -10000.;
        const double base = requested + get<double>(r + 64) + 10000.;
        const auto scaled = [&](size_t offset) {
            return std::max(-10000, int(base * get<double>(r + offset) - 10000.));
        };
        sample->volume(scaled(72), scaled(80));
        return 0;
    }
    void musicGain(Sample &sample,unsigned i) {
        const auto *stream = streams[i]->bytes.data();
        const auto db = musicVolume(get<float>(at(329488)),get<float>(at(329492+4*i)),
                                    float(128-half(stream+46)));
        auto scale = [&](unsigned off) { return int((db+10000.)*get<double>(stream+off)-10000.); };
        sample.volume(scale(88),scale(96));
    }
    void cabinetLevels(int front, int rear) {
        // 10052BA0 stores each factor for all six streams but immediately
        // reapplies only stream zero, followed by the two effect banks.
        const double trim = *at(329516) ? names.attract.at(*at(329517)) : 1.;
        for (unsigned pair = 0; pair < 2; ++pair) {
            const auto level = uint8_t(std::clamp(pair ? rear : front, 0, 30));
            at(329518)[pair] = level;
            const double factor = (pair ? names.rear : names.front)[level] * trim;
            for (auto &stream : streams)
                put(stream->bytes.data() + 88 + pair * 8, factor);
            // 10052C6B and 10052CC6 explicitly pass 127 to stream zero
            // and primary effect zero, including during live edits.
            put(at(329492),127.f);
            if (sounds[Table::effects])
                musicGain(*sounds[Table::effects], 0);
            for (uint16_t i = 0; i < Table::effects; ++i) {
                put(record(i).bytes.data() + 72 + pair * 8, factor);
                volume(i, i ? half(control(i)) : 127);
            }
        }
    }
    void cabinetGain(uint8_t level) {
        // 10052910, 10050C10. The primary effect bypasses the attract trim.
        at(329517)[0] = level;
        const double trim = at(329516)[0] ? names.attract.at(level) : 1.;
        const auto front = names.front.at(at(329518)[0]);
        const auto rear = names.rear.at(at(329519)[0]);
        for (auto &stream : streams) {
            put(stream->bytes.data()+88,front*trim);
            put(stream->bytes.data()+96,rear*trim);
        }
        // Only slot zero is reapplied immediately on the original branch.
        put(at(329492),127.f);
        if (sounds[Table::effects]) musicGain(*sounds[Table::effects],0);
        for (uint16_t i = 0; i < Table::effects; ++i) {
            auto *r = record(i).bytes.data();
            put(r+72,i ? front*trim : front);
            put(r+80,i ? rear*trim : rear);
            volume(i,i ? half(control(i)) : 127);
        }
    }
    bool loadEffect(uint16_t index, uint32_t key, bool testPreview) {
        const auto found = names.names.find(key);
        if (found == names.names.end())
            return false;
        auto file = open(std::string(soundPath) + found->second + ".sd9");
        if (!file)
            return false;
        std::array<uint8_t, 32> head{};
        if (file->seek(0, 0) < 0 || file->read(head.data(), 32) != 32 ||
            half(head.data() + 30) != index)
            return false;
        const uint64_t total = uint64_t(word(head.data() + 4)) + word(head.data() + 8);
        if (total < 32 || total > 0x400000 || word(head.data()) != 0x00394453 ||
            word(head.data() + 4) < 32)
            return false;
        Bytes data(static_cast<size_t>(total));
        if (file->seek(0, 0) < 0 || file->read(data.data(), uint32_t(total)) != int32_t(total))
            return false;
        try {
            auto wave = Wave::parse(data);
            const auto format = wave.format;
            if ((data[13] == '3' && format != 1) || (data[13] != '3' && format != 2))
                return false;
            auto clip =
                std::make_unique<Sample>(decode(std::move(wave), 0x800000), half(data.data() + 14));
            if (testPreview && half(head.data() + 28)) {
                // 10051B50 -> 10050363 -> 1004ECF0. Play the intro once, then
                // repeat [start, end) from the decoded buffer (1004E8DA).
                const auto start = word(head.data() + 20), end = word(head.data() + 24);
                if (start >= end || end > clip->frames * 4 || start % 4 || end % 4)
                    return false;
                clip->loopStart = start / 4;
                clip->loopEnd = end / 4;
            }
            auto *r = record(index).bytes.data();
            const int level = 128 - half(data.data() + 18);
            if (level <= 0)
                return false;
            std::memcpy(r, data.data(), 32);
            put(r + 52, clip->copies);
            put(r + 56, 0u);
            put(r + 64, std::log10(level / 127.) * 4000.);
            put(r + 88, 0x00020001u);
            put(r + 92, 44100u);
            put(r + 96, 176400u);
            put(r + 100, 0x00100004u);
            if (!info.reset) {
                ++info.loaded;
                if (format == 1)
                    ++info.pcm;
                else
                    ++info.adpcm;
                info.decodedFrames += clip->frames;
                info.voicePairs += clip->copies;
            }
            replace(index, std::move(clip));
            return true;
        } catch (const Error &) {
            return false;
        }
    }
    bool selectEffect(uint16_t index, bool reload) {
        const uint32_t base = index * Table::variations;
        const auto requested = base + get<uint16_t>(at(selectionBase + index * 2));
        const auto key = word(at(80 + 4 * requested)) ? requested : base;
        if (!loadEffect(index, key, requested == testPreviewKey)) {
            if (info.firstFailed == UINT32_MAX)
                info.firstFailed = index;
            return false;
        }
        if (reload)
            for (size_t j = 0; j < Table::variations; ++j)
                control(base + uint32_t(j))[4] = 0;
        control(key)[4] = 1;
        return volume(index, index ? half(control(key)) : 127) == 0;
    }
    int32_t bank(const Cancel &cancel) {
        // 100520C0 resets the secondary bank only; slot zero survives.
        for (uint32_t i = 80; i < 32678; ++i)
            control(i)[4] = 0;
        if (!info.headerReady)
            return 1;
        for (uint16_t index = 1; index < Table::effects; ++index) {
            if (cancel)
                cancel();
            if (!selectEffect(index, false))
                return 1;
        }
        return 0;
    }
    bool streamsBusy() const {
        // 10052010 deliberately excludes slot zero, the preview channel.
        for (size_t k = Table::effects + 1; k < voices; ++k)
            if (sounds[k] && sounds[k]->active())
                return true;
        return false;
    }
    uint32_t firstStreamMilliseconds() const {
        const auto *sample = sounds[Table::effects].get();
        if (!sample) return 0;
        // 10051960 queries the first copy. The low 32 bits hold the
        // play cursor, including frame zero after a loop wraps.
        const auto frame = uint32_t(sample->cursor[0].load());
        if (frame >= sample->frames) return 0;
        // The two x87 stores at 10051A64 and 10051A7B round separately
        // before truncation. A playing buffer always reports at least 1 ms.
        const float seconds = float(double(frame) / OriginalSoundSource::rate);
        const float milliseconds = float(double(seconds) * 1000.);
        return std::max(1u, uint32_t(milliseconds));
    }
    int32_t loadMusic() {
        // 1006B900 -> 10053260. Only the AVS path goes to the file service.
        std::unique_ptr<AvsMountedFile> file;
        AvsFileStat stat;
        if (files->open(musicPath, file, 1, 0644) < 0 || !file->stat(stat) ||
            stat.size > 0x1a00000 || file->seek(0, 0) < 0)
            return 1;
        Bytes bank(size_t(stat.size));
        if (file->read(bank.data(), uint32_t(bank.size())) != int32_t(bank.size()))
            return 1;
        file.reset();
        for (size_t i = 0; i < Table::music && streams[i]->bytes[80]; ++i) {
            replace(Table::effects + i, nullptr);
            // Reload the bank without resetting the device gain pair.
            std::fill_n(streams[i]->bytes.data()+4,84,uint8_t(0));
        }
        info.musicEntries = 0;
        put(at(329484), 0u);
        std::memset(at(scratchBase), 0, 0xa00000);
        try {
            const auto count = Reader(bank, 20).u32();
            if (count > Table::music)
                return 1;
            Reader offsets(bank, 72);
            for (uint32_t i = 0; i < count; ++i) {
                const auto offset = offsets.u32();
                Reader entry(bank, offset);
                if (entry.u32() != 0x39584432)
                    return 1;
                const auto start = entry.u32(), length = entry.u32();
                if (start < 24 || uint64_t(start) + length > 0xa00000 ||
                    uint64_t(offset) + start + length > bank.size())
                    return 1;
                auto *scratch = at(scratchBase);
                std::memcpy(scratch, bank.data() + offset, start + length);
                auto wave = Wave::parse(Bytes(scratch + start, scratch + start + length));
                if (wave.format != 2)
                    return 1;
                auto sample = std::make_unique<Sample>(decode(std::move(wave), 0x2800000),
                                                       half(scratch + 14));
                auto *stream = streams[i]->bytes.data();
                std::memcpy(stream + 28, scratch, 24);
                put(stream + 20, sample->copies);
                put(stream + 52, 0x00020001u);
                put(stream + 56, 44100u);
                put(stream + 60, 176400u);
                put(stream + 64, 0x00100004u);
                stream[80] = 1;
                musicGain(*sample,unsigned(i));
                replace(Table::effects + i, std::move(sample));
                put(at(329484), ++info.musicEntries);
            }
        } catch (const Error &) {
            return 1;
        }
        return 0;
    }
    int32_t tryMusic() noexcept {
        try {
            return loadMusic();
        } catch (const std::bad_alloc &) {
            return noMemory;
        } catch (...) {
            return 1;
        }
    }
    static int32_t run(uintptr_t arg) {
        auto &s = *reinterpret_cast<Impl *>(arg);
        std::unique_lock<std::mutex> lock(s.gate);
        s.info.taskRunning = true;
        s.wake.notify_all();
        // 1006BEB0: dormant when no change is requested. On a request the
        // original tests active streams at 16 ms intervals and waits 1 ms
        // between arming and dispatch. Cancellation wakes either wait.
        const auto readyAfter = [&](unsigned milliseconds) {
            if (s.wake.wait_for(lock, std::chrono::milliseconds(milliseconds),
                                [&] { return s.closing; }))
                return false;
            // Both waits release gate. A synchronous load can take over or
            // a non-preview stream can start before the worker reacquires it.
            return s.pendingMusic && !s.streamsBusy();
        };
        while (!s.closing) {
            s.wake.wait(lock, [&] { return s.closing || s.pendingMusic; });
            if (!readyAfter(16) || !readyAfter(1))
                continue;
            s.info.musicResult = s.tryMusic();
            s.pendingMusic = false;
        }
        s.pendingMusic = false;
        s.info.taskRunning = false;
        return 0;
    }
    void start(const Before &before, const Cancel &cancel) {
        const auto enter = [&](Part part) {
            if (before)
                before(part);
        };
        enter(Part::owner);
        image.resize(0xa50730);
        enter(Part::construct);
        construct();
        info.allocated = true;
        enter(Part::device);
        device();
        enter(Part::mixer);
        // WinMM has no iPad cabinet mixer. Keep its unavailable result, never
        // change the user's device volume or abort the independent voice path.
        info.cabinetMixer = false;
        enter(Part::master);
        put(at(329488), 50.f);
        info.master = 50;
        enter(Part::task);
        const int32_t token = tasks->create(run, reinterpret_cast<uintptr_t>(this), 4096, 2);
        if (token <= 0)
            return;
        info.task = uint32_t(token);
        {
            std::unique_lock<std::mutex> lock(gate);
            wake.wait(lock, [&] { return info.taskRunning; });
        }
        enter(Part::selection);
        mirror();
        enter(Part::path);
        std::memcpy(at(pathBase), soundPath, sizeof(soundPath));
        enter(Part::table);
        info.tableResult = header();
        enter(Part::first);
        info.firstResult = info.headerReady && selectEffect(0, false) ? 0 : 1;
        enter(Part::bank);
        info.bankResult = bank(cancel);
        // These three results are not the return value of 1006BFE0.
        enter(Part::reset);
        for (uint32_t i = 0; i < Table::effects; ++i) {
            auto *row = rows.data() + 12 * i;
            put(row, 0.f);
            put(row + 4, 0.f);
            put(row + 8, int16_t(-1));
            put(row + 10, uint16_t(0));
            ++info.controlRows;
        }
        info.reset = true;
        info.returned = true;
    }
    int32_t playEffect(uint16_t index, uint16_t variant, bool loop = false) {
        if (index >= Table::effects)
            return 1;
        if (index && variant != get<uint16_t>(at(selectionBase + 2 * index))) {
            put(at(selectionBase + 2 * index), variant);
            replace(index, nullptr);
            auto &recordBytes = record(index).bytes;
            const auto front = get<double>(recordBytes.data()+72);
            const auto rear = get<double>(recordBytes.data()+80);
            record(index) = Record{};
            put(recordBytes.data()+72,front);
            put(recordBytes.data()+80,rear);
            if (!info.headerReady || !selectEffect(index, true))
                return 1;
        }
        auto *s = sounds[index].get();
        if (!s)
            return 1;
        // 100539B0 stops all secondary duplicates with the same exclusive
        // group, including the selected row. Ungrouped voices overlap.
        if (index && uint16_t(s->group) <= 15) {
            for (size_t i = 1; i < Table::effects; ++i) {
                if (half(secondary[i]->bytes.data() + 14) != s->group)
                    continue;
                if (!sounds[i])
                    return 1;
                sounds[i]->halt();
            }
        }
        s->trigger(loop);
        put(record(index).bytes.data() + 56, s->next);
        mirror();
        return Table::effects;
    }
    int32_t playStream(uint32_t slot, int32_t setting) {
        auto *s = sounds[Table::effects + slot].get();
        if (!s)
            return 1;
        if (uint16_t(s->group) <= 15)
            for (size_t i = Table::effects; i < voices; ++i)
                if (sounds[i] && sounds[i]->group == s->group)
                    sounds[i]->halt();
        auto *row = streams[slot]->bytes.data();
        s->pan(musicPan(0, float(setting), float(half(row + 44))));
        s->trigger();
        put(row + 24, s->next);
        return 0;
    }
    void close() noexcept {
        {
            std::lock_guard<std::mutex> lock(gate);
            if (closing)
                return;
            closing = true;
        }
        wake.notify_all();
        if (info.task) {
            tasks->wait(info.task);
            tasks->destroy(info.task);
        }
        if (output)
            output->close();
        if (source)
            for (size_t i = 0; i < voices; ++i)
                if (sounds[i])
                    replace(i, nullptr);
        output.reset();
        source.reset();
        manager.reset();
        streams = {};
        primary = {};
        secondary = {};
        extra = {};
        names = {};
        rows = {};
        selections = {};
        Bytes{}.swap(image);
        tasks = nullptr;
        files = nullptr;
        info = {};
    }
    ~Impl() {
        close();
    }
};
OriginalSystemSound::OriginalSystemSound() : impl_(std::make_unique<Impl>()) {}
OriginalSystemSound::~OriginalSystemSound() = default;
void OriginalSystemSound::start(const OriginalSoundTable &table, AvsMountRegistry &files,
                                AvsTasks &tasks, std::shared_ptr<OriginalSoundOutput> output,
                                const Before &before, const Cancel &cancel) {
    auto &s = *impl_;
    if (s.entered || s.closing)
        throw Error("System sound already entered or stopped");
    s.entered = true;
    s.names = table;
    s.files = &files;
    s.tasks = &tasks;
    s.output = std::move(output);
    try {
        s.start(before, cancel);
    } catch (...) {
        s.close();
        throw;
    }
}
void OriginalSystemSound::stop() noexcept {
    impl_->close();
}
OriginalSystemSound::State OriginalSystemSound::state() const {
    std::lock_guard<std::mutex> lock(impl_->gate);
    auto state = impl_->info;
    state.musicPending = impl_->pendingMusic.load();
    return state;
}
bool OriginalSystemSound::musicPending() const noexcept {
    return impl_->pendingMusic.load();
}
void OriginalSystemSound::configureCabinet(int front,int rear) {
    auto &s = *impl_;
    std::lock_guard<std::mutex> lock(s.gate);
    if (!s.info.reset || s.closing) throw Error("Missing application sound owner");
    // 100EDBE0 -> 100523C0, 10052BA0. The Windows mixer call at
    // 10051870 has no physical counterpart on the iPad.
    s.info.master = 50;
    put(s.at(329488),50.f);
    for (unsigned i = 0; i < Table::music; ++i)
        if (s.sounds[Table::effects+i]) s.musicGain(*s.sounds[Table::effects+i],i);
    s.cabinetLevels(front, rear);
    for (auto &voice : s.sounds) if (voice) voice->halt();
}
void OriginalSystemSound::setTestLevels(int front, int rear) {
    auto &s = *impl_;
    std::lock_guard<std::mutex> lock(s.gate);
    if (!s.info.reset || s.closing)
        throw Error("Missing test sound owner");
    // 10093FB0 applies the two cabinet gains during playback. Leave the
    // app-entry master, secondary levels and running cursors alone.
    s.cabinetLevels(front, rear);
}
void OriginalSystemSound::setAttractVolume(int level,bool enabled) {
    auto &s = *impl_;
    std::lock_guard<std::mutex> lock(s.gate);
    if (!s.info.reset || s.closing) throw Error("Missing attract sound owner");
    // 100EBA60 and 100EB9E0 apply the level before enabling the trim.
    // 100EBA40 disables the trim while retaining the last level.
    if (enabled) s.cabinetGain(uint8_t(std::clamp(level,0,10)));
    s.at(329516)[0] = uint8_t(enabled);
    s.cabinetGain(s.at(329517)[0]);
}
void OriginalSystemSound::fadeEffect(uint16_t slot,uint32_t milliseconds) {
    auto &s = *impl_;
    std::lock_guard<std::mutex> lock(s.gate);
    if (!s.info.reset || s.closing || !slot || slot >= Table::effects || !milliseconds)
        throw Error("Invalid effect fade");
    if (!s.sounds[slot] || !s.sounds[slot]->active()) return;
    // 1006AE70 stores a single-precision delta. A faster request keeps
    // the current level, and a slower one cannot prolong a pending fade.
    auto *r = s.rows.data()+12*slot;
    const float delta = float(127./milliseconds*double(16.66f));
    const float prior = get<float>(r+4);
    if (!prior) put(r,127.f);
    if (delta > prior) put(r+4,delta);
}
void OriginalSystemSound::updateFrame(const std::array<uint32_t,4> &ids,
                                      const std::array<uint8_t,128> &curve) {
    auto &s = *impl_;
    std::lock_guard<std::mutex> lock(s.gate);
    if (!s.info.reset || s.closing) throw Error("Invalid sound frame lifetime");
    std::array<unsigned,4> slots{};
    for (unsigned i = 0; i < ids.size(); ++i) {
        const auto slot = (ids[i]-0x2000u)/Table::variations;
        if (slot >= Table::effects) throw Error("Invalid sound frame control");
        slots[i] = unsigned(slot);
    }
    auto row = [&](unsigned slot) { return s.rows.data()+12*slot; };
    auto mark = [&](unsigned slot,int level) {
        auto *r = row(slot);
        put(r+8,int16_t(level));
        put(r+10,uint16_t(1));
    };
    auto active = [&](unsigned i) { return s.sounds[i] && s.sounds[i]->active(); };
    // 1006B4A0. Both control IDs can address the same row. Snapshot
    // both levels before writing either, so the increment occurs once.
    const auto a = slots[0], b = slots[3];
    const int first = half(row(a)+8), second = half(row(b)+8);
    unsigned state = 0;
    if (active(a) || active(b)) {
        const auto ms = s.pendingMusic ? 0u : s.firstStreamMilliseconds();
        state = ms && ms < 9700 ? 2 : 1;
    }
    if (!state) {
        if (first != 127) for (auto slot : slots) mark(slot,127);
    } else if (state == 2) {
        if (first > 0) mark(a,std::max(0,first-8));
        if (second > 0) mark(b,std::max(0,second-8));
    } else if (!s.mixState) {
        mark(a,127);
        mark(b,127);
    } else {
        if (s.mixState == 2) s.recoveryStep = 8;
        if (first < 127) mark(a,std::min(127,first+int(s.recoveryStep)));
        if (second < 127) mark(b,std::min(127,second+8));
    }
    s.mixState = state;
    // 1006B220 publishes each changed level to all 80 variations, including
    // currently unloaded ones. The selected voice alone changes gain.
    for (uint16_t i = 0; i < Table::effects; ++i) {
        auto *r = row(i);
        const auto delta = get<float>(r+4);
        if (!delta && !half(r+10)) continue;
        put(r+10,uint16_t(0));
        int level = half(r+8);
        if (delta) {
            const auto remaining = std::max(0.f,get<float>(r)-delta);
            put(r,remaining);
            if (!active(i) || !remaining) {
                if (!remaining && s.sounds[i]) s.sounds[i]->halt();
                put(r+4,0.f);
                level = 127;
            } else {
                level = int(double(remaining)*(level < 0 ? 127 : level)/127.);
            }
        }
        if (level < 0) continue;
        const auto volume = int16_t(std::min<unsigned>(127,curve.at(size_t(level))));
        for (unsigned j = 0; j < Table::variations; ++j) {
            auto *control = s.control(i*Table::variations+j);
            put(control,volume);
            if (control[4]) s.volume(i,volume);
        }
    }
}
int32_t OriginalSystemSound::loopEffect(uint32_t id) {
    auto &s = *impl_;
    std::lock_guard<std::mutex> lock(s.gate);
    const auto key = id-0x2000u;
    if (!s.info.reset || s.closing || key >= Table::effects*Table::variations) return 1;
    return s.playEffect(uint16_t(key/Table::variations),uint16_t(key%Table::variations),true);
}
void OriginalSystemSound::playTestPreview() {
    // 100D2290, 100D1EA0 and 100D1D70 call 10053820(189, 5), then 1006AF80.
    loopEffect(0x2000 + testPreviewKey);
}
void OriginalSystemSound::playTestScale(unsigned index) {
    // 100D2130 loads EAX from 102914FC. The stacked 50 is pan, used only
    // by the stream branch of 1006BC80. The SD9 pair already carries stereo.
    if (index < 8)
        play(0x2140 + int32_t(index * Table::variations), 50);
}
void OriginalSystemSound::playTestPhase(unsigned index) {
    // 100D1FD0 uses the same one-shot path with the table at 1029151C.
    if (index < 2)
        play(0x23c0 + int32_t(index * Table::variations), 50);
}
void OriginalSystemSound::stopEffect(uint16_t index) {
    auto &s = *impl_;
    std::lock_guard<std::mutex> lock(s.gate);
    if (!s.info.reset || s.closing || !index || index >= Table::effects) return;
    if (s.sounds[index]) s.sounds[index]->halt();
}
uint32_t OriginalSystemSound::firstStreamMilliseconds() const {
    const auto &s = *impl_;
    std::lock_guard<std::mutex> lock(s.gate);
    if (!s.info.reset || s.closing) return 0;
    return s.firstStreamMilliseconds();
}
void OriginalSystemSound::stopFirstStream() {
    // 100522F0(0) rewinds all copies of stream zero without stopping effects.
    auto &s = *impl_;
    std::lock_guard<std::mutex> lock(s.gate);
    if (!s.info.reset || s.closing) return;
    if (auto &sample = s.sounds[Table::effects]) sample->halt();
}
void OriginalSystemSound::stopSceneVoices() {
    auto &s = *impl_;
    std::lock_guard<std::mutex> lock(s.gate);
    if (!s.info.reset || s.closing) return;
    // 100522F0(-1) then 10052240. Slot zero belongs to the primary bank.
    for (size_t i = Table::effects; i < voices; ++i)
        if (s.sounds[i]) s.sounds[i]->halt();
    for (size_t i = 1; i < Table::effects; ++i)
        if (s.sounds[i]) s.sounds[i]->halt();
}

int32_t OriginalSystemSound::play(int32_t id, int32_t pan) {
    auto &s = *impl_;
    std::lock_guard<std::mutex> lock(s.gate);
    if (!s.info.reset || s.closing)
        return 1;
    if (id >= 0x2000) {
        const auto key = uint32_t(id - 0x2000);
        if (key >= Table::effects * Table::variations)
            return 1;
        return s.playEffect(uint16_t(key / Table::variations), uint16_t(key % Table::variations));
    }
    if (id >= 1 && id <= 5)
        return s.playStream(uint32_t(id - 1), pan);
    return id;
}
int32_t OriginalSystemSound::requestMusic(const std::string &path, bool asynchronous) {
    auto &s = *impl_;
    std::lock_guard<std::mutex> lock(s.gate);
    if (!s.info.reset || s.closing || path.empty() || path.front() != '/' || path.size() >= 256 ||
        path.find('\0') != std::string::npos)
        return 1;
    if (s.musicPath == path)
        return 0;
    s.musicPath = path;
    std::unique_ptr<AvsMountedFile> probe;
    if (s.files->open(path, probe, 1, 0644) < 0) {
        // A repeated request for this path takes the original same-name
        // shortcut. Do not publish the preceding bank as its result.
        s.info.musicResult = 1;
        return 1;
    }
    probe.reset();
    if (asynchronous) {
        s.pendingMusic = true;
        s.wake.notify_all();
    } else {
        s.pendingMusic = false;
        s.info.musicResult = s.tryMusic();
    }
    return 0;
}
int32_t OriginalSystemSound::primeEffect(uint32_t id) {
    auto &s = *impl_;
    std::lock_guard<std::mutex> lock(s.gate);
    const uint32_t key = id - 0x2000u;
    if (!s.info.reset || s.closing || key >= Table::effects * Table::variations)
        return 1;
    const auto index = uint16_t(key / Table::variations);
    const auto variant = uint16_t(key % Table::variations);
    // 10051CF0(0) writes the variation before 100539B0 can reload it.
    put(s.control(key), int16_t(0));
    if (variant == get<uint16_t>(s.at(selectionBase + 2 * index)))
        s.volume(index, 0);
    return s.playEffect(index, variant);
}
int32_t OriginalSystemSound::setVariationVolume(uint32_t id,int16_t level) {
    auto &s = *impl_;
    std::lock_guard<std::mutex> lock(s.gate);
    const uint32_t key = id-0x2000u;
    if (!s.info.reset || s.closing || key >= Table::effects*Table::variations) return 1;
    level = std::clamp<int16_t>(level,0,127);
    put(s.control(key),level);
    const auto index = uint16_t(key/Table::variations);
    if (key%Table::variations == get<uint16_t>(s.at(selectionBase+2*index)))
        s.volume(index,level);
    return 0;
}
int32_t OriginalSystemSound::setEffectVolume(uint16_t index, int16_t value) {
    auto &s = *impl_;
    std::lock_guard<std::mutex> lock(s.gate);
    if (s.closing || !s.info.device)
        return 1;
    return s.volume(index, value);
}
OriginalSystemSound::Effect OriginalSystemSound::effect(uint16_t index) const {
    auto &s = *impl_;
    std::lock_guard<std::mutex> lock(s.gate);
    if (index >= Table::effects || !s.sounds[index])
        throw Error("Unbound system sound");
    const auto &a = *s.sounds[index];
    return {a.frames, a.copies, a.next, s.selections[index], a.group, a.attenuation};
}
const Bytes &OriginalSystemSound::library() const {
    return impl_->image;
}
const std::array<uint8_t, 234 * 12> &OriginalSystemSound::controls() const {
    return impl_->rows;
}
const std::vector<int16_t> &OriginalSystemSound::effectSamples(uint16_t index) const {
    if (index >= Table::effects || !impl_->sounds[index])
        throw Error("Unbound system sound");
    return impl_->sounds[index]->pcm;
}
} // namespace rb
