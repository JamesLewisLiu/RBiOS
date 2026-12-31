#pragma once
#include "rb/Binary.hpp"
#include <array>
#include <atomic>
#include <functional>
#include <map>
#include <memory>

namespace rb {
class AvsMountRegistry;
class AvsTasks;

// File-backed columns 0..79 of each 81-word row. The remaining column is
// not a filename. Empty variation names occupy no native string storage.
struct OriginalSoundTable {
    static constexpr uint32_t effects = 234, variations = 80, music = 6;
    std::map<uint32_t, std::string> names;
    std::array<uint8_t, effects> large{};
    std::array<double,11> attract{};
    std::array<double,31> front{},rear{};
    static OriginalSoundTable read(const Bytes &module);
};

// A single pull source with two independent stereo speaker pairs. Control
// and AVS workers publish PCM; rendering never opens a file, allocates or waits.
class OriginalSoundSource {
  public:
    static constexpr uint32_t rate = 44100;
    OriginalSoundSource();
    OriginalSoundSource(const OriginalSoundSource &) = delete;
    OriginalSoundSource &operator=(const OriginalSoundSource &) = delete;
    bool render(float *left, float *right, uint32_t frames, float *rearLeft = nullptr,
                float *rearRight = nullptr) noexcept;
    uint64_t samplePosition() const {
        return clock_.load();
    }

  private:
    friend class OriginalSystemSound;
    struct Sample;
    std::array<std::atomic<Sample *>, OriginalSoundTable::effects + OriginalSoundTable::music>
        slots_;
    std::atomic<bool> reading_{false};
    std::atomic<uint64_t> clock_{0};
    void publish(size_t slot, Sample *);
};
class OriginalSoundOutput {
  public:
    virtual ~OriginalSoundOutput() = default;
    virtual bool open(std::shared_ptr<OriginalSoundSource>) = 0;
    virtual void close() noexcept = 0;
};

class OriginalSystemSound {
  public:
    enum class Part {
        owner,
        construct,
        device,
        mixer,
        master,
        task,
        selection,
        path,
        table,
        first,
        bank,
        reset
    };
    using Before = std::function<void(Part)>;
    using Cancel = std::function<void()>;
    struct State {
        bool allocated = false, device = false, cabinetMixer = false, taskRunning = false;
        bool headerReady = false, reset = false, returned = false;
        uint32_t streams = 0, effects = 0, extraBuffers = 0, master = 0, task = 0;
        uint32_t headerBytes = 0, opened = 0, attempts = 0, loaded = 0, pcm = 0, adpcm = 0,
                 voicePairs = 0;
        uint32_t firstFailed = UINT32_MAX, controlRows = 0, musicEntries = 0;
        uint64_t decodedFrames = 0;
        int32_t tableResult = 1, firstResult = 1, bankResult = 1, musicResult = 0;
        bool musicPending = false;
    };
    struct Effect {
        uint32_t frames = 0, copies = 0, next = 0;
        uint16_t variant = 0;
        int16_t group = -1;
        int32_t attenuation = 0;
    };
    OriginalSystemSound();
    ~OriginalSystemSound();
    OriginalSystemSound(const OriginalSystemSound &) = delete;
    OriginalSystemSound &operator=(const OriginalSystemSound &) = delete;
    void start(const OriginalSoundTable &, AvsMountRegistry &, AvsTasks &,
               std::shared_ptr<OriginalSoundOutput>, const Before &before = {},
               const Cancel &cancel = {});
    void stop() noexcept;
    State state() const;
    // Original 1006BC80 command IDs. A successful effect also refreshes
    // the selection mirror and returns its original 234-entry count.
    int32_t play(int32_t id, int32_t pan = 50);
    int32_t loopEffect(uint32_t id);
    // SOUND OPTIONS adjusts both pairs live (0..30), preserving the master,
    // secondary levels and playback cursors. Use configureCabinet at app entry.
    void setTestLevels(int front, int rear);
    // Start slot 189, variation 5 once on entering attract or the volume
    // rows. Keep the loop running between front and woofer edits.
    void playTestPreview();
    // The dispatcher stops scene voices before each one-shot, then advances
    // the index. Both checks use the bank's original stereo channels.
    void playTestScale(unsigned index); // 0..7
    void playTestPhase(unsigned index); // 0..1
    void stopEffect(uint16_t index);
    void stopSceneVoices();
    void stopFirstStream();
    // 10051960 reports zero when stopped and at least 1 ms during playback.
    uint32_t firstStreamMilliseconds() const;
    bool musicPending() const noexcept;
    int32_t requestMusic(const std::string &virtualPath, bool asynchronous);
    int32_t primeEffect(uint32_t id);
    int32_t setVariationVolume(uint32_t id,int16_t level);
    int32_t setEffectVolume(uint16_t index, int16_t value);
    void configureCabinet(int front,int rear);
    void setAttractVolume(int level,bool enabled);
    void fadeEffect(uint16_t slot,uint32_t milliseconds);
    void updateFrame(const std::array<uint32_t,4> &ids,const std::array<uint8_t,128> &curve);
    static int32_t musicPan(float shift, float setting, float header);
    static int32_t musicVolume(float master, float channel, float level);
    Effect effect(uint16_t index) const;
    // Normalized verification views; borrowed until the next control call.
    const Bytes &library() const;
    const std::array<uint8_t, 234 * 12> &controls() const;
    const std::vector<int16_t> &effectSamples(uint16_t index) const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rb
