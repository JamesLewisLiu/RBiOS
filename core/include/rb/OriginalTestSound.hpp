#pragma once
#include "rb/OriginalTestMain.hpp"

namespace rb {
// Scene 63 uses the same CProcessScene memory and 72-byte callback record
// as the dispatcher. Only the current application owns mixer and save services.
class OriginalTestSound {
  public:
    static constexpr uint32_t id = 63, factory = 0x10002e60, tag = 0x1029152c;
    static constexpr uint32_t sceneSize = 164, callbackSize = 72;
    struct Services {
        OriginalSystemSound *audio = nullptr;
        std::function<bool(const OriginalCabinet::SoundRecord &)> save = {};
        std::function<bool()> canReport = {}, startReport = {}, reportPending = {};
        // 10375EBC/C0 survive navigation and re-entry within this application.
        std::array<int,2> direction{1,1};
    };
    OriginalTestSound(const OriginalTestContent::Sound &, const OriginalControlTable &,
                      AvsArenaSpan cabinet, Services &);
    ~OriginalTestSound();
    OriginalTestSound(const OriginalTestSound &) = delete;
    OriginalTestSound &operator=(const OriginalTestSound &) = delete;
    void initialize(uint8_t *scene, uint8_t *callback);
    bool update(const OriginalCabinetInput::Frame &);
    void draw(OriginalProcesses::Draw &) const;
    void exit();
    bool saveFailed() const { return saveFailed_; }

  private:
    using Masks = OriginalCabinetInput::Masks;
    void advance(uint32_t step);
    bool navigate(uint32_t repeated);
    void applyLevels();
    void playCheck(bool phase);
    void changeLevel(unsigned index, Masks keys);
    bool finish(bool direct, Masks keys);
    void save();
    const OriginalTestContent::Sound &content_;
    const OriginalControlTable &controls_;
    uint8_t *cabinet_ = nullptr, *scene_ = nullptr, *callback_ = nullptr;
    Services &services_;
    OriginalCabinetInput::TestButtons buttons_;
    unsigned group_ = 0, soundIndex_ = 0;
    enum class Notice { none, saving, unchanged } notice_ = Notice::none;
    bool saveFailed_ = false, reportUnavailable_ = false;
};
} // namespace rb
