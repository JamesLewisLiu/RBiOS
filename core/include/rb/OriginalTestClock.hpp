#pragma once
#include "rb/OriginalTestMain.hpp"

namespace rb {
struct OriginalTestClockContent {
    std::string title, notSet, saving, unchanged, question, yes, no, slash;
    std::array<std::string, 5> rows;
    std::array<std::string, 7> weekdays;
    // SET TIME, editing a field, SAVE AND EXIT / EXIT, confirmation.
    std::array<std::vector<std::string>, 4> help;
    std::array<uint8_t, 4> masks{};
};

class OriginalTestClock {
  public:
    static constexpr uint32_t id = 52, factory = 0x10002980, tag = 0x10290cec;
    static constexpr uint32_t sceneSize = 156, callbackSize = 72;
    using Record = std::array<uint8_t, 8>;
    struct Services {
        // AVS clock 0, before the editable cabinet offset. Never set the host clock.
        std::function<uint64_t()> milliseconds = {};
        // Cabinet +52..59, the type-10 /cabinet/clock field in rb_clock.xml.
        // Byte 0 marks the clock set, bytes 4..7 hold signed seconds.
        std::function<bool(const Record &)> save = {};
        // 10093BC0 sends calendar and offsetSeconds, in that order.
        std::function<void(OriginalCabinet::Command, uint32_t, uint32_t)> bookkeeping = {};
    };
    static OriginalTestClockContent read(const Bytes &module);
    OriginalTestClock(const OriginalTestClockContent &, const OriginalControlTable &,
                      AvsArenaSpan cabinet, Services &);
    OriginalTestClock(const OriginalTestClock &) = delete;
    OriginalTestClock &operator=(const OriginalTestClock &) = delete;
    // The dispatcher owns both allocations and their links at scene +128 and callback +0.
    void initialize(uint8_t *scene, uint8_t *callback);
    OriginalTestDecision update(const OriginalCabinetInput::Frame &, bool resume);
    void draw(OriginalProcesses::Draw &) const;
    void exit();
    bool saveFailed() const {
        return saveFailed_;
    }

  private:
    std::optional<uint32_t> seconds() const;
    void change(uint32_t field, int direction);
    void select(OriginalCabinetInput::Masks);
    void advance(uint32_t step);
    bool finish(bool direct);
    void save();
    const OriginalTestClockContent &content_;
    const OriginalControlTable &controls_;
    Services &services_;
    OriginalCabinetInput::TestButtons buttons_;
    uint8_t *cabinet_ = nullptr, *scene_ = nullptr, *callback_ = nullptr;
    enum class Group { time, field, action, confirmation } group_ = Group::time;
    enum class Notice { none, saving, unchanged } notice_ = Notice::none;
    mutable bool clockAvailable_ = false;
    bool saveFailed_ = false, bookkeepingFailed_ = false;
};
} // namespace rb
