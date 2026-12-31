#pragma once
#include "rb/OriginalCabinet.hpp"
#include "rb/OriginalProcesses.hpp"
#include "rb/OriginalTestMenu.hpp"
#include "rb/OriginalTestReadiness.hpp"

namespace rb {
class Ea3Eacoin;
class OriginalLauncher;
class OriginalGameData;
class OriginalBm2d;
class AvsBootClock;
struct OriginalGameTables;

// CMainTestMenuScene is process 38, not the TEST flow controller (3).
// Only a scene owner may consume a request returned by update().
class OriginalTestMain {
  public:
    static constexpr uint32_t processId = 38;
    enum class Handler : uint32_t { none = 0, wait = 0x100d5710, menu = 0x100d5600 };
    struct Services {
        OriginalTestReadinessSource &wait;
        std::function<uint64_t()> milliseconds;
        std::function<uint32_t(OriginalCabinet::Command, uint32_t, uint32_t)> bookkeeping;
        std::function<bool(const OriginalCabinet::BookRecord &)> saveBook;
        std::function<int32_t()> resetCoin;
        std::function<void(bool)> progress;
    };
    struct Gates {
        std::array<uint8_t, 3> machine{};
        bool fromError = false;
        bool blocked() const {
            return machine[0] || machine[1] || machine[2] || fromError;
        }
    };
    struct State {
        Handler handler = Handler::none, queued = Handler::none, previous = Handler::none;
        uint32_t frames = 0, handlerTicks = 0, stepTicks = 0, progressTicks = 0;
        int32_t selected = 0, resetResult = 0;
        std::optional<int32_t> waitResult;
        OriginalCabinetInput::Masks keys;
        uint8_t enabled = 0;
        bool started = false, closed = false, bookWritten = false, progressActive = false;
        bool eventRequested = false, normalExit = false;
    };
    struct Draw {
        std::vector<BootLabel> labels;
        std::vector<BootPanel> sprites;
    };
    // Registration is not an entry trigger. Keep the table and native
    // services alive through any scene that is constructed from this factory.
    using Factory = std::function<std::unique_ptr<OriginalTestMain>()>;
    static Factory bind(const OriginalGameTables &, unsigned region, OriginalGameData &,
                        AvsBootClock &, Ea3Bookkeeping &, Ea3Eacoin &, OriginalLauncher &,
                        OriginalBm2d &);
    OriginalTestMain(const OriginalGameTables &, unsigned region, OriginalCabinet::TestAccess,
                     Services);
    OriginalTestMain(const OriginalTestMain &) = delete;
    OriginalTestMain &operator=(const OriginalTestMain &) = delete;
    ~OriginalTestMain();
    void initialize(Gates);
    using Available = std::function<bool(uint32_t)>;
    OriginalTestDecision update(const OriginalCabinetInput::Frame &, Gates, bool resume,
                                const Available &available = {});
    Draw draw(Gates, bool updateTransferActive) const;
    void exit();
    const State &state() const {
        return state_;
    }
    const std::vector<OriginalTestEntry> &rows() const {
        return rows_;
    }
    const OriginalTestContent::Io &ioContent() const {
        return content_.io;
    }
    AvsArenaSpan cabinetRecord() const { return cabinet_.record; }
    const OriginalControlTable &controls() const {
        return controls_;
    }

  private:
    void applySettings(Gates);
    void progress(bool enabled);
    void mode(bool event);
    const OriginalTestContent &content_;
    const OriginalControlTable &controls_;
    OriginalCabinetInput::TestButtons buttons_;
    OriginalCabinet::TestAccess cabinet_;
    Services services_;
    State state_;
    std::vector<OriginalTestEntry> rows_;
    std::string title_;
    uint32_t unavailableTicks_ = 0;
};
} // namespace rb
