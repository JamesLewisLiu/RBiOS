#include "SystemSoundRig.hpp"
#include "rb/Assets.hpp"
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <thread>

namespace {
using namespace rb;
using Rig = test::SystemSoundRig;
using Generated = test::SoundFixture;
using Sound = OriginalSystemSound;
using Sink = test::RecordingAudio;
namespace fs = std::filesystem;
using namespace std::chrono_literals;
void check(bool valid, int line) {
    if (!valid)
        throw Error("System sound assertion at " + std::to_string(line));
}
#define CHECK(x) check(bool(x), __LINE__)
struct Temporary {
    fs::path root;
    explicit Temporary(fs::path path) : root(std::move(path)) {
        CHECK(fs::create_directory(root));
        Generated::install(root);
    }
    ~Temporary() {
        std::error_code ec;
        Generated::remove(root);
        fs::remove(root, ec);
    }
};
template <class F> void rejects(F f) {
    try {
        f();
    } catch (const Error &) {
        return;
    }
    CHECK(false);
}
uint32_t read(const uint8_t *p) {
    uint32_t n;
    std::memcpy(&n, p, 4);
    return n;
}
constexpr int effect(int index, int variant = 0) {
    return 0x2000 + index * 80 + variant;
}
void mixTrace(Rig &rig) {
    std::array<uint8_t,128> curve{};
    for (auto &level : curve) {
        unsigned n;
        CHECK((std::cin >> n) && n <= 255);
        level = uint8_t(n);
    }
    Sound sound;
    sound.start(Generated::table(),rig.files.registry(),rig.tasks,std::make_shared<Sink>());
    CHECK(!sound.requestMusic("/data/sound/sys_sd_rb6/next.2dx",false));
    for (unsigned tick = 0; tick < 93; ++tick) {
        if (tick == 1 || tick == 62 || tick == 88) CHECK(sound.loopEffect(effect(189,1)) == 234);
        if (tick == 2) CHECK(!sound.play(1));
        if (tick == 14) sound.stopFirstStream();
        if (tick == 29 || tick == 63 || tick == 89) sound.fadeEffect(189,498);
        if (tick == 65) sound.fadeEffect(189,1000);
        if (tick == 67) sound.fadeEffect(189,166);
        if (tick == 91) sound.stopEffect(189);
        sound.updateFrame({23318,9472,9472,23318},curve);
        const auto *row = sound.controls().data()+189*12;
        const auto *values = sound.library().data()+133132+189*480;
        for (unsigned j = 1; j < 80; ++j) CHECK(values[j*6] == values[0]);
        std::cout << tick << ' ' << read(row) << ' ' << read(row+4) << ' ' << read(row+8)
                  << ' ' << unsigned(*values) << '\n';
    }
    sound.stop();
}
void cold(Rig &rig) {
    const auto free = rig.tasks.freeCount();
    const auto bytes = rig.heap.usage().usedBytes;
    auto output = std::make_shared<Sink>();
    Sound sound;
    size_t stages = 0, checks = 0;
    sound.start(
        Generated::table(), rig.files.registry(), rig.tasks, output,
        [&](Sound::Part p) {
            CHECK(size_t(p) == stages++);
            if (p == Sound::Part::device) {
                auto *image = sound.library().data();
                CHECK(sound.library().size() == 0xa50730 && read(image) == 0x10296fd8u);
                for (size_t i = 0; i < 32678; ++i) {
                    CHECK(read(image + 133132 + i * 6) == 0x0040007f && !image[133136 + i * 6]);
                }
                CHECK(read(image + 329488) == 0x42480000 && read(image + 329516) == 0x1e1e0a00);
            }
        },
        [&] { ++checks; });
    CHECK(stages == 12 && checks == 233);
    CHECK(rig.heap.usage().usedBytes == bytes && rig.tasks.freeCount() + 1 == free);
    const auto s = sound.state();
    CHECK(s.device && s.allocated && s.task && s.taskRunning && s.headerReady && !s.cabinetMixer);
    CHECK(s.headerBytes == 74952 && s.extraBuffers == 1 && s.streams == 6 && s.effects == 468 &&
          s.master == 50);
    CHECK(s.attempts == 235 && s.opened == 235 && s.pcm == 233 && s.adpcm == 1 && s.loaded == 234);
    CHECK(s.decodedFrames == 8475 && !s.tableResult && !s.firstResult && !s.bankResult &&
          s.returned && s.reset);
    for (size_t i = 0; i < 234; ++i) {
        const auto *p = sound.controls().data() + i * 12;
        CHECK(!read(p) && !read(p + 4) && read(p + 8) == 65535);
        CHECK(sound.library()[133136 + 480 * i] == 1);
    }
    CHECK(sound.effect(0).copies == 1 && sound.effect(3).copies == 4 &&
          sound.effect(4).copies == 5);
    std::array<uint8_t,128> curve{};
    for (unsigned i = 0; i < curve.size(); ++i) curve[i] = uint8_t(i);
    auto advance = [&] { sound.updateFrame({23318,9472,9472,23318},curve); };
    advance();
    advance();
    for (unsigned i = 0; i < 234; ++i)
        CHECK(read(sound.controls().data() + 12 * i + 8) ==
              ((i == 189 || i == 16) ? 127u : 65535u));
    rejects([&] { sound.updateFrame({0, 1, 2, 3}, curve); });
    CHECK(sound.effect(3).frames == 4 &&
          sound.effectSamples(3) ==
              std::vector<int16_t>({4096, -4096, 4096, -4096, 4096, -4096, 4096, -4096}));
    auto source = output->source;
    std::array<float, 16> left{}, right{}, rearL{}, rearR{};
    auto pull = [&](unsigned n) {
        return source->render(left.data(), right.data(), n, rearL.data(), rearR.data());
    };
    CHECK(!pull(8) && source->samplePosition() == 8);
    CHECK(sound.play(effect(1)) == 234 && sound.play(effect(2)) == 234);
    CHECK(pull(3));
    const auto nominal = .25f * float(std::pow(10., sound.effect(2).attenuation / 2000.));
    CHECK(std::abs(left[0] - nominal) < 0.000001 && right[0] == -left[0]);
    CHECK(left == rearL && right == rearR);
    CHECK(sound.play(effect(2)) == 234 && pull(10) && left[7] == nominal && !left[8]);
    CHECK(!pull(10));
    for (int i = 0; i < 5; ++i)
        CHECK(sound.play(effect(5)) == 234);
    CHECK(sound.effect(5).next == 1 && pull(9) && left[0] == 4 * nominal && left[8] == 0);
    CHECK(!sound.setEffectVolume(3, -1) && sound.effect(3).attenuation == -10000);
    CHECK(sound.play(effect(3)) == 234 && pull(8) && left[0] == 0 && right[0] == 0);
    CHECK(!sound.setEffectVolume(3, 255) &&
          sound.effect(3).attenuation == sound.effect(2).attenuation);
    CHECK(sound.play(effect(189, 1)) == 234 && sound.effect(189).variant == 1 && pull(9));
    CHECK(left[0] == nominal / 4 && !sound.library()[133136 + 480 * 189] &&
          sound.library()[133142 + 480 * 189]);
    CHECK(sound.play(effect(189, 2)) == 234 && sound.effect(189).variant == 2 && pull(9));
    CHECK(left[0] == nominal && sound.library()[133136 + 480 * 189]);
    CHECK(sound.play(effect(234)) == 1 && sound.play(1) == 1);
    CHECK(sound.primeEffect(0x1fff) == 1 && sound.primeEffect(effect(234)) == 1);
    CHECK(sound.primeEffect(effect(3)) == 234 && sound.effect(3).attenuation == -10000);
    CHECK(sound.primeEffect(effect(189,1)) == 234 && sound.effect(189).variant == 1);
    CHECK(sound.effect(189).attenuation == -10000 && pull(9) && !left[0] && !right[0]);
    CHECK(sound.setVariationVolume(effect(189,0),127) == 0 && sound.effect(189).attenuation == -10000);
    CHECK(sound.setVariationVolume(effect(189,1),150) == 0 && sound.effect(189).attenuation > -10000);
    CHECK(!pull(8) && sound.setVariationVolume(0x1fff,0) == 1);
    CHECK(sound.loopEffect(effect(3)) == 234);
    CHECK(!sound.setEffectVolume(3,127) && pull(13));
    CHECK(std::abs(left[0]-nominal/2) < .000001f);
    CHECK(left[12] == left[0] && right[12] == -left[12]);
    sound.stopEffect(3);
    CHECK(!pull(8));
    CHECK(sound.loopEffect(effect(3)) == 234);
    sound.configureCabinet(-4,42);
    CHECK(sound.library()[329518] == 0 && sound.library()[329519] == 30);
    CHECK(sound.effect(0).attenuation == -10000 && !pull(8));
    sound.configureCabinet(30,30);
    CHECK(sound.effect(0).attenuation > -10000);
    CHECK(sound.requestMusic("/data/sound/sys_sd_rb6/next.2dx", false) == 0);
    CHECK(sound.state().musicEntries == 2 && sound.state().musicResult == 0);
    // 100523C0 reapplies all slots using the previous factors. 10052BA0
    // updates both factor records but only reapplies slot zero immediately.
    sound.configureCabinet(0,30);
    CHECK(!sound.play(1,50) && pull(8) && !left[0] && rearL[0] > 0);
    CHECK(!sound.play(2,0) && pull(8) && left[0] > 0);
    sound.configureCabinet(30,30);
    CHECK(!sound.play(1,50) && pull(8) && left[0] > 0);
    CHECK(!sound.play(2,0) && pull(8) && !left[0] && rearL[0] > 0);
    sound.configureCabinet(30,30);
    CHECK(!sound.play(2,0) && pull(8) && left[0] > 0);
    const auto primaryGain = sound.effect(0).attenuation;
    sound.setAttractVolume(-2,true);
    CHECK(sound.library()[329516] && sound.library()[329517] == 0);
    CHECK(sound.effect(0).attenuation == primaryGain && sound.effect(3).attenuation == -10000);
    CHECK(!sound.play(1,50) && pull(8) && !left[0] && !rearL[0]);
    sound.setAttractVolume(5,true);
    const auto quiet = sound.effect(3).attenuation;
    CHECK(quiet > -10000 && quiet < sound.effect(0).attenuation);
    CHECK(sound.play(effect(3)) == 234 && pull(8) && left[0] > rearL[0] && rearL[0] > 0);
    sound.setAttractVolume(17,true);
    CHECK(sound.library()[329517] == 10 && sound.effect(3).attenuation > quiet);
    sound.setAttractVolume(0,true);
    sound.setAttractVolume(9,false);
    CHECK(!sound.library()[329516] && !sound.library()[329517] && sound.effect(3).attenuation > quiet);
    advance();
    CHECK(sound.loopEffect(effect(189,1)) == 234);
    CHECK(sound.play(1,50) == 0);
    curve[119] = 91;
    advance();
    CHECK(read(sound.controls().data()+12*189+8) == 119);
    auto gain = [&](unsigned variation) { return sound.library()[133132+6*(189*80+variation)]; };
    CHECK(gain(0) == 91 && gain(1) == 91 && gain(79) == 91);
    sound.stopFirstStream();
    advance();
    CHECK(gain(1) == 127);
    rejects([&] { sound.fadeEffect(189,0); });
    sound.fadeEffect(189,498);
    advance();
    CHECK(gain(1) == 122);
    sound.fadeEffect(189,1000);
    advance();
    CHECK(gain(1) == 118);
    sound.fadeEffect(189,100);
    for (unsigned i = 0; i < 6; ++i) advance();
    CHECK(!pull(8) && gain(1) == 127 && !read(sound.controls().data()+12*189+4));
    CHECK(sound.play(1, 50) == 0);
    CHECK(sound.firstStreamMilliseconds() == 1);
    sound.stopFirstStream();
    CHECK(!sound.firstStreamMilliseconds());
    CHECK(!pull(8));
    // Keep stream two active without pulling so the async request stays
    // pending until the synchronous two-entry bank takes its place.
    CHECK(!sound.play(2));
    CHECK(!sound.requestMusic("/data/sound/sys_sd_rb6/music.2dx", true));
    CHECK(sound.musicPending());
    CHECK(!sound.requestMusic("/data/sound/sys_sd_rb6/next.2dx", false));
    CHECK(!sound.musicPending() && !sound.state().musicResult && sound.state().musicEntries == 2);
    CHECK(!sound.play(1) && pull(3) && sound.firstStreamMilliseconds() == 1);
    CHECK(pull(1) && !sound.firstStreamMilliseconds() && !pull(1));
    CHECK(sound.play(2, 0) == 0);
    sound.stopFirstStream();
    CHECK(sound.requestMusic("/data/sound/sys_sd_rb6/music.2dx", true) == 0);
    std::this_thread::sleep_for(40ms);
    CHECK(sound.state().musicPending && sound.state().musicEntries == 2);
    CHECK(pull(8) && left[0] > 0 && !right[0]);
    auto deadline = std::chrono::steady_clock::now() + 3s;
    while (sound.state().musicPending && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(1ms);
    CHECK(!sound.state().musicPending && !sound.state().musicResult &&
          sound.state().musicEntries == 1);
    CHECK(sound.play(1, 50) == 0 && pull(8) && left[0] > 0 && left[0] == -right[0]);
    CHECK(sound.play(1, 50) == 0 && sound.play(effect(2)) == 234);
    sound.stopEffect(2);
    CHECK(pull(8) && left[0] == -right[0]);
    CHECK(sound.play(effect(2)) == 234);
    sound.stopSceneVoices();
    CHECK(!pull(8) && !left[0] && !right[0]);
    CHECK(sound.play(effect(2)) == 234 && pull(8) && left[0] != 0);
    CHECK(sound.requestMusic("/absent.2dx", true) == 1 && !sound.musicPending());
    CHECK(!sound.requestMusic("/absent.2dx", true) && !sound.musicPending());
    CHECK(sound.state().musicResult != 0 && !sound.state().musicPending);
    CHECK(Sound::musicVolume(0, 127, 127) == -10000 && Sound::musicVolume(127, 0, 127) == 0);
    CHECK(Sound::musicPan(0, -1, 64) == 0 && Sound::musicPan(10, 100, 64) == 10000);
    CHECK(Sound::musicPan(-5, 0, 64) == -10000);
    CHECK(sound.requestMusic("/data/sound/sys_sd_rb6/next.2dx", true) == 0);
    sound.stop();
    sound.stop();
    CHECK(!output->source && output->closes == 1 && output->starts == 1 &&
          !sound.state().allocated);
    CHECK(!pull(8) && rig.tasks.freeCount() == free && !rig.thread.descriptors.lookup(s.task));
    rejects([&] { sound.start(Generated::table(), rig.files.registry(), rig.tasks, output); });
}
void soundOptions(Rig &rig, const fs::path &root) {
    // Bind the generated alternative to variation 5 so a base-clip fallback is observable.
    const auto folder = Generated::dir(root);
    const auto header = readFile((folder / "sys_sound.ssh").string());
    auto modified = header;
    constexpr unsigned preview = 189 * 80 + 5;
    Generated::put(modified, 72 + 4 * preview, 1u);
    Generated::write(folder / "sys_sound.ssh", modified);
    auto table = Generated::table();
    table.names.emplace(preview, "alternative");
    auto output = std::make_shared<Sink>();
    Sound sound;
    rejects([&] { sound.setTestLevels(20, 20); });
    sound.start(table, rig.files.registry(), rig.tasks, output);
    const auto capacity = sound.effect(4).frames + 1;
    std::vector<float> left(capacity), right(capacity), rearL(capacity), rearR(capacity);
    auto pull = [&](uint32_t frames) {
        CHECK(frames <= left.size());
        return output->source->render(left.data(), right.data(), frames, rearL.data(), rearR.data());
    };
    sound.configureCabinet(30, 30);
    sound.setAttractVolume(5, true);
    sound.playTestPreview();
    CHECK(sound.effect(189).variant == 5 && sound.effect(189).next == 1);
    CHECK(Reader(sound.library(), 132664 + 2 * 189).u16() == 5);
    CHECK(!sound.library()[133136 + 480 * 189] && sound.library()[133136 + 6 * preview]);
    CHECK(sound.effectSamples(189).front() == 2048 && !sound.firstStreamMilliseconds());
    CHECK(pull(17) && left[0] > rearL[0] && rearL[0] > 0 && left[16] == left[0]);
    const auto quiet = left[0];
    sound.setTestLevels(30, 0);
    CHECK(pull(1) && left[0] == quiet && !rearL[0]);
    sound.setAttractVolume(5, false);
    CHECK(pull(1) && left[0] > quiet);
    sound.setTestLevels(30, 30);
    sound.stopSceneVoices();
    CHECK(!pull(1));

    // EAX tables at 102914FC and 1029151C. Each check advances exactly
    // one duplicate pair and leaves the recorded channel relationship intact.
    const auto opened = sound.state().opened;
    for (unsigned i = 0; i < 10; ++i) {
        const auto slot = uint16_t(4 + i);
        sound.stopSceneVoices();
        if (i < 8)
            sound.playTestScale(i);
        else
            sound.playTestPhase(i - 8);
        const auto voice = sound.effect(slot);
        CHECK(!voice.variant && voice.next == 1);
        CHECK(Reader(sound.library(), 132664 + 2 * slot).u16() == 0);
        CHECK(read(sound.library().data() + 133132 + 480 * slot) == 0x0040007f);
        CHECK(pull(voice.frames + 1) && left[0] > 0 && left[0] == -right[0]);
        CHECK(rearL[0] > 0 && rearL[0] == -rearR[0]);
        CHECK(left[voice.frames - 1] == left[0] && !left[voice.frames] && !pull(1));
    }
    sound.playTestScale(8);
    sound.playTestPhase(2);
    sound.playTestScale(UINT32_MAX);
    sound.playTestPhase(UINT32_MAX);
    CHECK(!pull(1) && sound.state().opened == opened);
    CHECK(sound.play(effect(0)) == 234);
    sound.playTestPreview();
    sound.stopSceneVoices();
    CHECK(pull(8) && left[0] > 0 && !pull(1)); // Primary effect survives.

    // The marked loop plays frames 0..4 once and repeats 2..4. Silence at
    // frame zero and after the loop distinguishes a restart or an overrun.
    auto clip = Generated::effect(189, true);
    Generated::put(clip, 20, 8u);
    Generated::put(clip, 24, 20u);
    Generated::put(clip, 28, uint16_t(1));
    for (unsigned i : {0u, 3u, 5u, 6u, 7u})
        Generated::put(clip, 32 + 44 + 4 * i, 0u);
    Generated::write(folder / "alternative.sd9", clip);
    CHECK(sound.play(effect(189)) == 234);
    sound.playTestPreview();
    CHECK(sound.effect(189).next == 0 && pull(5) && !left[0] && left[1] > 0);
    sound.setTestLevels(0, 30);
    CHECK(pull(9) && !left[0] && rearL[0] > 0);
    for (unsigned i = 0; i < 9; ++i)
        CHECK(rearL[i] == (i % 3 == 1 ? 0.f : rearL[0]));
    sound.setTestLevels(30, 0);
    CHECK(pull(1) && left[0] > 0 && !rearL[0]);
    sound.playTestPreview();
    CHECK(sound.effect(189).next == 0 && pull(2) && !left[0] && left[1] > 0);
    sound.configureCabinet(30, 30);
    CHECK(!pull(1));

    // A live edit restores the primary effect to 127, keeps secondary levels
    // and preserves playback cursors. Only the first stream is reapplied.
    CHECK(!sound.requestMusic("/data/sound/sys_sd_rb6/next.2dx", false));
    CHECK(!sound.play(1) && pull(1));
    CHECK(!sound.setEffectVolume(0, 94) && !sound.setEffectVolume(9, 32));
    CHECK(!sound.setVariationVolume(effect(189, 1), 70));
    auto expected = sound.library();
    expected[133132] = 127;
    expected[329518] = 0;
    expected[329519] = 30;
    sound.setTestLevels(-1, 31);
    CHECK(sound.library() == expected && sound.state().master == 50);
    CHECK(sound.firstStreamMilliseconds() == 1 && pull(3) && !left[0] && rearL[0] > 0);
    CHECK(!pull(1) && !sound.play(2) && pull(4) && left[0] > 0);
    CHECK(sound.play(effect(9)) == 234 && pull(1) && !left[0]);
    sound.setTestLevels(30, 0);
    CHECK(pull(7) && left[0] > 0 && !rearL[0] && !pull(1));
    sound.configureCabinet(30, 30);
    CHECK(sound.library()[133132] == 127 && sound.library()[133132 + 6 * 9] == 32);

    // Invalid decoded byte offsets must never reach the render callback.
    Generated::put(clip, 24, 36u);
    Generated::write(folder / "alternative.sd9", clip);
    CHECK(sound.play(effect(189)) == 234);
    sound.playTestPreview();
    CHECK(sound.state().firstFailed == 189 && !pull(1));
    sound.stop();
    rejects([&] { sound.setTestLevels(20, 20); });
    Generated::write(folder / "alternative.sd9", Generated::effect(189, true));
    Generated::write(folder / "sys_sound.ssh", header);
}
void interruption(Rig &rig) {
    const auto bytes = rig.heap.usage().usedBytes;
    const auto free = rig.tasks.freeCount();
    for (int k = 0; k < 14; ++k) {
        auto output = std::make_shared<Sink>();
        Sound sound;
        output->available = k != 12;
        int n = 0;
        rejects([&] {
            sound.start(
                Generated::table(), rig.files.registry(), rig.tasks, output,
                [&](Sound::Part p) {
                    if (int(p) == k)
                        throw Error("Interrupted");
                },
                [&] {
                    if (k == 13 && ++n == 119)
                        throw Error("Cancelled during bank");
                });
        });
        CHECK(!sound.state().task && !sound.state().device && !output->source);
        CHECK(rig.heap.usage().usedBytes == bytes && rig.tasks.freeCount() == free);
    }
}
void failures(Rig &rig, const fs::path &root) {
    const auto folder = Generated::dir(root);
    auto output = std::make_shared<Sink>();
    const auto run = [&](const OriginalSoundTable &table) {
        Sound s;
        s.start(table, rig.files.registry(), rig.tasks, output);
        CHECK(s.state().returned && s.state().reset && s.state().controlRows == 234);
        return s.state();
    };
    auto table = Generated::table();
    table.names[0] = "missing";
    auto s = run(table);
    CHECK(s.firstResult == 1 && s.bankResult == 0 && s.firstFailed == 0 && s.loaded == 233 &&
          s.attempts == 237);
    table.names[80] = "missing";
    s = run(table);
    CHECK(s.firstResult == 1 && s.bankResult == 1 && s.firstFailed == 0 && !s.loaded &&
          s.attempts == 7);
    for (int k = 0; k < 5; ++k) {
        auto input = Generated::effect(17);
        if (k == 0)
            input.resize(31);
        if (k == 1)
            input[30] = 34;
        if (k == 2)
            Generated::put(input, 8, 0x400000u);
        if (k == 3)
            input[32] = 0;
        if (k == 4)
            input.pop_back();
        Generated::write(folder / "sample17.sd9", input);
        s = run(Generated::table());
        CHECK(s.loaded == 17 && s.firstFailed == 17 && s.bankResult == 1 && !s.firstResult &&
              s.attempts == 19);
    }
    CHECK(fs::remove(folder / "sys_sound.ssh"));
    s = run(Generated::table());
    CHECK(!s.headerReady && s.tableResult && s.firstResult && s.bankResult && s.attempts == 3 &&
          !s.loaded);
}
void pressure(Rig &rig) {
    std::promise<void> gate;
    auto signal = gate.get_future().share();
    std::array<int32_t, 4> ids{};
    const auto block = [](uintptr_t handle) -> int32_t {
        reinterpret_cast<std::shared_future<void> *>(handle)->wait();
        return 0;
    };
    for (auto &id : ids)
        id = rig.tasks.create(block, reinterpret_cast<uintptr_t>(&signal), 4096, 2);
    Sound sound;
    try {
        sound.start(Generated::table(), rig.files.registry(), rig.tasks, std::make_shared<Sink>());
    } catch (...) {
        gate.set_value();
        throw;
    }
    gate.set_value();
    for (auto id : ids) {
        CHECK(id > 0);
        rig.tasks.destroy(uint32_t(id));
    }
    auto s = sound.state();
    CHECK(s.device && !s.task && !s.returned && !s.reset && s.opened == 0);
}
void concurrent(Rig &rig) {
    Sound sound;
    auto output = std::make_shared<Sink>();
    sound.start(Generated::table(), rig.files.registry(), rig.tasks, output);
    auto source = output->source;
    std::atomic<bool> done{false};
    auto pulls = std::async(std::launch::async, [&] {
        float l[128], r[128];
        while (!done.load()) {
            source->render(l, r, 128);
            std::this_thread::yield();
        }
    });
    while (!source->samplePosition())
        std::this_thread::yield();
    bool ok = true;
    for (int i = 0; i < 120; ++i)
        ok = ok && sound.play(effect(189, i % 2)) == 234;
    sound.stop();
    done.store(true);
    pulls.get();
    CHECK(ok && !output->source);
}
void digest(const uint8_t *p, size_t length) {
    LegacyMd5 hash;
    hash.update(p, length);
    std::cout << std::hex << std::setfill('0');
    for (auto b : hash.finish())
        std::cout << std::setw(2) << unsigned(b);
    std::cout << std::dec << '\n';
}
// Read one mounted bank and sorted frame positions through the actual pull
// source. Only the cursor in milliseconds leaves the recording sink.
void streamCursor(const fs::path &root) {
    uint32_t frames;
    std::string path;
    CHECK((std::cin >> frames) && std::getline(std::cin >> std::ws, path));
    CHECK(frames > 427770 && frames <= 0x2800000 / 4 && path.find("/data/sound/") == 0 &&
          path.find("..") == std::string::npos && fs::path(path).extension() == ".2dx");
    Rig rig(root);
    auto output = std::make_shared<Sink>();
    Sound sound;
    sound.start(OriginalSoundTable::read(readFile((root / "modules/reflecbeat.dll").string())),
                rig.files.registry(), rig.tasks, output);
    CHECK(!sound.firstStreamMilliseconds() && !sound.requestMusic(path, false));
    CHECK(!sound.state().musicResult && sound.state().musicEntries == 1);
    CHECK(!sound.firstStreamMilliseconds() && !sound.play(1));
    std::array<float, 4096> left, right;
    auto pull = [&](uint32_t count) {
        return output->source->render(left.data(), right.data(), count);
    };
    auto advance = [&](uint32_t count) {
        while (count) {
            const auto n = std::min(4096u, count);
            CHECK(pull(n));
            count -= n;
        }
    };
    uint32_t pos = 0, target;
    while (std::cin >> target) {
        CHECK(pos <= target && target <= frames);
        advance(target - pos);
        pos = target;
        const auto ms = sound.firstStreamMilliseconds();
        if (pos == 354123) CHECK(ms == 8029);
        CHECK(bool(ms) == (pos < frames));
        std::cout << ms << '\n';
    }
    CHECK(std::cin.eof() && pos == frames && !pull(1));
    // Restart at zero and check both sides of the mixer's 9700 ms cutover.
    std::array<uint8_t, 128> curve{};
    for (unsigned i = 0; i < curve.size(); ++i) curve[i] = uint8_t(i);
    auto level = [&] {
        sound.updateFrame({23318, 9472, 9472, 23318}, curve);
        return read(sound.controls().data() + 189 * 12 + 8);
    };
    CHECK(level() == 127);
    CHECK(!sound.play(1) && sound.firstStreamMilliseconds() == 1);
    CHECK(sound.loopEffect(effect(189)) == 234);
    advance(427769);
    CHECK(sound.firstStreamMilliseconds() == 9699 && level() == 119);
    CHECK(pull(1) && sound.firstStreamMilliseconds() == 9700 && level() == 127);
    // Stopping the stream leaves the effect playing across a full loop.
    sound.stopFirstStream();
    advance(sound.effect(189).frames);
    CHECK(pull(1) && !sound.firstStreamMilliseconds());
    sound.stopEffect(189);
    CHECK(!pull(1));
}
// The complete music audit consumes only relative paths and expected frame
// counts. Undo the known centered, 50/127 front gain on the actual pull
// output. No audio samples or input filenames leave the process.
void auditMusic(const fs::path &root) {
    Rig rig(root);
    auto table = OriginalSoundTable::read(readFile((root / "modules/reflecbeat.dll").string()));
    auto output = std::make_shared<Sink>();
    Sound sound;
    sound.start(table, rig.files.registry(), rig.tasks, output);
    CHECK(sound.state().loaded == 234 && sound.state().taskRunning);
    const int db = int(2000. * std::log10(50. / 127.));
    const float inverse = 32768.f / float(std::pow(10., db / 2000.));
    std::array<float, 4096> left, right;
    std::array<int16_t, 8192> stereo;
    uint32_t frames = 0;
    std::string path;
    while (std::cin >> frames && std::getline(std::cin >> std::ws, path)) {
        CHECK(frames && frames <= 0x2800000 / 4 && path.find("/data/sound/") == 0 &&
              path.find("..") == std::string::npos && fs::path(path).extension() == ".2dx");
        CHECK(!sound.requestMusic(path, false));
        CHECK(!sound.state().musicResult && sound.state().musicEntries == 1 && !sound.play(1));
        LegacyMd5 hash;
        for (uint32_t pos = 0; pos < frames;) {
            const uint32_t n = pos + 1 == frames ? 1u : std::min(4096u, frames - pos - 1);
            CHECK(output->source->render(left.data(), right.data(), n));
            for (uint32_t i = 0; i < n; ++i) {
                stereo[2 * i] = int16_t(std::round(left[i] * inverse));
                stereo[2 * i + 1] = int16_t(std::round(right[i] * inverse));
            }
            hash.update(reinterpret_cast<const uint8_t *>(stereo.data()), n * 4);
            pos += n;
        }
        CHECK(!output->source->render(left.data(), right.data(), 1));
        std::cout << std::hex << std::setfill('0');
        for (auto b : hash.finish())
            std::cout << std::setw(2) << unsigned(b);
        std::cout << std::dec << '\n';
    }
}
void inspect(const fs::path &root) {
    Rig rig(root);
    auto table = OriginalSoundTable::read(readFile((root / "modules/reflecbeat.dll").string()));
    auto output = std::make_shared<Sink>();
    Sound sound;
    sound.start(table, rig.files.registry(), rig.tasks, output, [&](Sound::Part p) {
        if (p == Sound::Part::device)
            digest(sound.library().data(), sound.library().size());
    });
    auto s = sound.state();
    CHECK(s.loaded == 234 && s.opened == 235 && s.taskRunning && !s.bankResult && s.returned);
    digest(sound.library().data(), sound.library().size());
    digest(sound.controls().data(), sound.controls().size());
    for (int i = 0; i < 234; ++i) {
        CHECK(sound.play(effect(i)) == 234);
        const auto record = sound.effect(uint16_t(i));
        CHECK(record.next == 1 % record.copies);
    }
    for (const auto &[key, name] : table.names) {
        const uint16_t slot = uint16_t(key / 80);
        if (key % 80)
            CHECK(sound.play(8192 + int(key)) == 234);
        auto meta = sound.effect(slot);
        const auto &data = sound.effectSamples(slot);
        std::cout << key << ' ' << meta.frames << ' ' << meta.copies << ' ' << meta.group << ' '
                  << meta.attenuation << ' ';
        digest(reinterpret_cast<const uint8_t *>(data.data()), data.size() * 2);
    }
    CHECK(!sound.requestMusic("/data/sound/sys_sd_rb6/sys_sound.ssh", false));
    CHECK(sound.state().musicResult != 0);
    size_t music = 0;
    for (const auto &entry : fs::directory_iterator(root / "data/sound/2dx")) {
        if (!entry.is_regular_file() || entry.is_symlink() || entry.path().extension() != ".2dx")
            continue;
        CHECK(!sound.requestMusic("/data/sound/2dx/" + entry.path().filename().string(), false));
        CHECK(!sound.state().musicResult && sound.state().musicEntries == 1 && !sound.play(1));
        ++music;
    }
    std::cout << "music " << music << '\n';
    for (int a : {0, 20, 50, 100, 127})
        for (int b : {0, 50, 127})
            for (int c : {0, 1, 64, 127})
                std::cout << "control " << a << ' ' << b << ' ' << c << ' '
                          << Sound::musicVolume(float(a), float(b), float(c)) << ' '
                          << Sound::musicPan(float(a - 50), float(b), float(c)) << '\n';
}
} // namespace
int main(int argc, char **argv) {
    try {
        if (argc == 3 && std::string(argv[1]) == "--stream-cursor") {
            streamCursor(fs::canonical(argv[2]));
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--music") {
            auditMusic(fs::canonical(argv[2]));
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--inspect") {
            inspect(fs::canonical(argv[2]));
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--mix-trace") {
            Temporary tmp(fs::absolute(argv[0]).parent_path() / "generated-mix-trace");
            Rig rig(tmp.root);
            mixTrace(rig);
            return 0;
        }
        CHECK(argc == 1);
        Temporary tmp(fs::absolute(argv[0]).parent_path() / "generated-system-sound");
        Rig rig(tmp.root);
        cold(rig);
        soundOptions(rig, tmp.root);
        interruption(rig);
        concurrent(rig);
        pressure(rig);
        failures(rig, tmp.root);
        std::cout << "PASS original sound banks, SOUND OPTIONS, volume, playback, AVS music task, "
                     "cancellation and cleanup\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
