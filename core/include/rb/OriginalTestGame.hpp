#pragma once
#include "rb/OriginalTestMain.hpp"

namespace rb {
class OriginalTestGame {
  public:
    static constexpr uint32_t id = 64, factory = 0x10002ed0, tag = 0x10290e84;
    static constexpr uint32_t sceneSize = 232, callbackSize = 72;
    struct Services {
        uint32_t region = 0;
        // Publish cabinet +4..51 in RAM, persist only +20..51.
        std::function<bool(const OriginalCabinet::GameRecord &)> save = {};
        std::function<void()> refreshClosing = {}, languageChanged = {}, resetContinuation = {};
    };
    OriginalTestGame(const OriginalTestContent &, const OriginalControlTable &,
                     AvsArenaSpan cabinet, Services &);
    OriginalTestGame(const OriginalTestGame &) = delete;
    OriginalTestGame &operator=(const OriginalTestGame &) = delete;
    // The dispatcher owns both allocations and their links at scene +224 and callback +0.
    void initialize(uint8_t *scene, uint8_t *callback);
    OriginalTestDecision update(const OriginalCabinetInput::Frame &, bool resume);
    void draw(OriginalProcesses::Draw &) const;
    void exit();
    bool saveFailed() const {
        return saveFailed_;
    }

  private:
    bool hidden(uint32_t row) const;
    void select(int direction);
    void advance(uint32_t step);
    void adjust(uint32_t row, uint32_t repeated);
    bool finish(bool direct);
    void save(bool direct);
    const OriginalTestContent &content_;
    const OriginalControlTable &controls_;
    Services &services_;
    OriginalCabinetInput::TestButtons buttons_;
    uint8_t *cabinet_ = nullptr, *scene_ = nullptr, *callback_ = nullptr;
    using Settings = std::array<uint8_t, 48>;
    Settings defaults_{};
    enum class Notice { none, clockWarning, saving, unchanged } notice_ = Notice::none;
    bool saveFailed_ = false;
};
} // namespace rb
