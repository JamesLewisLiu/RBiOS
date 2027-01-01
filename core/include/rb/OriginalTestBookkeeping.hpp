#pragma once
#include "rb/Ea3Bookkeeping.hpp"
#include "rb/OriginalTestMain.hpp"

namespace rb {
struct OriginalTestBookkeepingContent {
    std::string title, menu, clear, clearQuestion, sure, on, off, clockWarning, notSet;
    std::string question, yes, no, slash, saving, unchanged, clearing, cancelled, dash;
    std::array<std::string, 5> rows, pages;
    std::array<std::string, 10> days;
    std::array<std::string, 7> weekdays, summary, dateDays;
    std::string weekdayTotal, hourTotal;
    // Page navigation, setting, actions, save prompt, clear prompt, clock warning.
    std::array<std::vector<std::string>, 6> help;
    std::array<uint8_t, 6> masks{};
};

class OriginalTestBookkeeping {
  public:
    static constexpr uint32_t id = 51, factory = 0x10002910, tag = 0x10290c6c, sceneSize = 720;
    struct Services {
        std::function<Ea3BookkeepingData::Reply(Ea3BookkeepingData::Command, uint32_t, uint32_t)>
            command = {};
        std::function<uint64_t()> milliseconds = {}; // AVS clock 0, before cabinet +56
        // Only an explicitly mutable, isolated fixture may bind this. Return true
        // when the command was applied. Ordinary command bindings only receive reads.
        std::function<bool(Ea3BookkeepingData::Command, uint32_t, uint32_t)> fixtureWrite = {};
        uint32_t region = 0;
        // AVS clock 1 and OriginalCabinet::TestAccess::timer. The timer is
        // read-only unless fixtureWrite is bound to an isolated fixture.
        std::function<uint64_t()> activeMilliseconds = {};
        uint32_t *timer = nullptr;
    };
    static OriginalTestBookkeepingContent read(const Bytes &module);
    OriginalTestBookkeeping(const OriginalTestBookkeepingContent &, const OriginalControlTable &,
                            AvsArenaSpan cabinet, Services &);
    OriginalTestBookkeeping(const OriginalTestBookkeeping &) = delete;
    OriginalTestBookkeeping &operator=(const OriginalTestBookkeeping &) = delete;
    // The dispatcher owns the scene and sets both embedded callback links (+128, +200).
    void initialize(uint8_t *scene);
    OriginalTestDecision update(const OriginalCabinetInput::Frame &, bool resume);
    void draw(OriginalProcesses::Draw &);
    void exit();

  private:
    enum class Group { pages, setting, actions, savePrompt, clearPrompt, clockWarning };
    void instructions(Group);
    void advance(uint32_t step);
    void transition(uint32_t handler, uint32_t drawHandler);
    bool enabled();
    bool pages(OriginalCabinetInput::Masks);
    bool menu(OriginalCabinetInput::Masks, bool contact);
    void clear();
    bool write(bool changeEnabled);
    void drawMenu(OriginalProcesses::Draw &);
    void drawCounters(OriginalProcesses::Draw &, uint32_t handler);
    void drawSummary(OriginalProcesses::Draw &);
    const OriginalTestBookkeepingContent &content_;
    const OriginalControlTable &controls_;
    Services &services_;
    OriginalCabinetInput::TestButtons buttons_;
    const uint8_t *cabinet_ = nullptr;
    uint8_t *scene_ = nullptr;
    Group group_ = Group::pages;
    uint32_t firstActiveSecond_ = 0;
    bool unavailable_ = false, countersUnavailable_ = false, writeFailed_ = false;
};
} // namespace rb
