#include "rb/OriginalTestMain.hpp"
#include "rb/AvsBootClock.hpp"
#include "rb/Ea3Eacoin.hpp"
#include "rb/OriginalBm2d.hpp"
#include "rb/OriginalGameData.hpp"
#include "rb/OriginalLauncher.hpp"
#include <algorithm>
#include <cstring>

namespace rb {
OriginalTestMain::Factory OriginalTestMain::bind(const OriginalGameTables &tables, unsigned region,
                                                 OriginalGameData &data, AvsBootClock &clock,
                                                 Ea3Bookkeeping &books, Ea3Eacoin &coin,
                                                 OriginalLauncher &launcher,
                                                 OriginalBm2d &graphics) {
    const auto &records = tables.processes.rows;
    const auto row = std::find_if(records.begin(), records.end(), [](const auto &r) {
        return r.id == processId || r.id == OriginalProcessTable::end;
    });
    if (row == records.end() || row->id != processId)
        return {};
    if (row->factory != OriginalProcessTable::mainTestFactory || uint8_t(row->level) != 4 ||
        region > 3 || tables.test.menus[region != 0].size() != (region ? 16u : 18u) ||
        tables.test.title.empty() ||
        std::any_of(tables.controls.buttons.begin(), tables.controls.buttons.end(),
                    [](const auto &b) { return b.sprite.empty(); }))
        throw Error("Unexpected TEST process registration");
    return [&, region] {
        Services services{coin,
                          [&clock] { return clock.milliseconds(1); },
                          [&books](OriginalCabinet::Command c, uint32_t a, uint32_t b) {
                              return books.command(c, a, b).value;
                          },
                          [&launcher](const OriginalCabinet::BookRecord &record) {
                              return launcher.writeTestBook(record);
                          },
                          [&coin] { return coin.resetPending(); },
                          [&graphics](bool enabled) { graphics.setProgressEnabled(enabled); }};
        return std::make_unique<OriginalTestMain>(tables, region, data.testCabinet(),
                                                  std::move(services));
    };
}
OriginalTestMain::OriginalTestMain(const OriginalGameTables &tables, unsigned region,
                                   OriginalCabinet::TestAccess cabinet, Services services)
    : content_(tables.test), controls_(tables.controls), cabinet_(cabinet),
      services_(std::move(services)) {
    const auto &processes = tables.processes.rows;
    const auto row = std::find_if(processes.begin(), processes.end(), [](const auto &r) {
        return r.id == processId || r.id == OriginalProcessTable::end;
    });
    if (region > 3 || row == processes.end() || row->id != processId || uint8_t(row->level) != 4 ||
        row->factory != OriginalProcessTable::mainTestFactory || !cabinet.record.data ||
        cabinet.record.size != OriginalCabinet::size)
        throw Error("Invalid main TEST scene binding");
    if (!services_.milliseconds || !services_.bookkeeping || !services_.saveBook ||
        !services_.resetCoin || !services_.progress)
        throw Error("Missing main TEST service");
    rows_ = content_.menus[region != 0];
    if (rows_.size() != (region ? 16u : 18u))
        throw Error("Missing regional TEST data");
}
OriginalTestMain::~OriginalTestMain() {
    // Interruption releases the progress resources, not the normal-exit flag.
    if (state_.progressActive) {
        try {
            progress(false);
        } catch (...) {
        }
    }
}
void OriginalTestMain::mode(bool event) {
    const uint32_t value = event ? 1 : 0;
    std::memcpy(cabinet_.record.data + 4, &value, 4);
    state_.eventRequested = event;
}
void OriginalTestMain::applySettings(Gates gates) {
    uint16_t value;
    std::memcpy(&value, cabinet_.record.data + 60, 2);
    updateOriginalTestExitFlags(rows_, gates.blocked(), value);
}
void OriginalTestMain::progress(bool enabled) {
    services_.progress(enabled);
    state_.progressActive = enabled;
}
void OriginalTestMain::initialize(Gates gates) {
    if (state_.started || state_.closed)
        throw Error("Invalid TEST scene initialization");
    // 100DD7C0, 100D5AF0: the five sprite names come from the original PE.
    // Tables are copied before the exit gates change their low flag bits.
    for (const auto &button : controls_.buttons)
        if (button.sprite.empty())
            throw Error("Missing TEST button");
    title_ = content_.title;
    state_.enabled = controls_.mainMenuEnabled;
    state_.handler = Handler::wait;
    state_.started = true;
    try {
        using Command = OriginalCabinet::Command;
        // 100678C0 uses wrapping seconds, mask 4, then variable index 2.
        const auto now = uint32_t(services_.milliseconds() / 1000);
        if (cabinet_.timer) {
            const auto prior = services_.bookkeeping(Command::variableSum, 4, 0);
            services_.bookkeeping(Command::setVariable, 2, prior + (now - cabinet_.timer));
        }
        cabinet_.timer = now;
        services_.bookkeeping(Command::roll, 0, 0);
        OriginalCabinet::BookRecord record;
        std::memcpy(record.data(), cabinet_.record.data + 244, record.size());
        state_.bookWritten = services_.saveBook(record);
        // The following play-log +48 write is disallowed, including when
        // cabinet settings writes are enabled. Do not acknowledge it as saved.
        cabinet_.logWriteDeclined = true;
        mode(false);
        state_.resetResult = services_.resetCoin();
        applySettings(gates);
        progress(true);
    } catch (...) {
        state_.closed = true;
        throw;
    }
}
OriginalTestDecision OriginalTestMain::update(const OriginalCabinetInput::Frame &frame, Gates gates,
                                              bool resume, const Available &available) {
    if (!state_.started || state_.closed)
        throw Error("Inactive TEST scene");
    // 100DCF60 merges before 100D5830 processes a return from a child.
    if (resume) buttons_ = {};
    state_.keys = buttons_.update(frame, controls_, state_.enabled);
    ++state_.frames;
    if (unavailableTicks_) --unavailableTicks_;
    if (resume) {
        state_.keys.pressed = 0;
        title_ = content_.resumedTitle;
        state_.enabled = controls_.mainMenuEnabled;
        applySettings(gates);
        progress(true);
    }
    ++state_.progressTicks;
    // 1000DEC0 applies the queued callback on the next pass, never inline.
    if (state_.queued != Handler::none) {
        state_.previous = state_.handler;
        state_.handler = state_.queued;
        state_.queued = Handler::none;
        state_.handlerTicks = state_.stepTicks = 0;
    }
    OriginalTestDecision result;
    if (state_.handler == Handler::wait) {
        const auto wait = pollOriginalTestReadiness(int32_t(state_.handlerTicks), services_.wait);
        state_.waitResult = wait.normalizedStatus;
        if (wait.queueMainMenu)
            state_.queued = Handler::menu;
    } else if (state_.handler == Handler::menu) {
        result = updateOriginalTestMenu(rows_, state_.selected, state_.keys.pressed,
                                        state_.keys.repeated);
        // +40/+44 are requests for the dispatcher, not successful transitions.
        if (state_.keys.pressed || state_.keys.repeated) unavailableTicks_ = 0;
        if (result.action == OriginalTestAction::enterScene) {
            if (available && !available(uint32_t(result.scene))) {
                // Keep the same page, progress layers and selection intact.
                // No push/pop or successful device result is generated.
                unavailableTicks_ = 180;
                result = {};
            } else progress(false);
        }
        if (result.requestEventMode)
            mode(true);
    } else
        throw Error("Unknown TEST page callback");
    ++state_.handlerTicks;
    ++state_.stepTicks;
    return result;
}
OriginalTestMain::Draw OriginalTestMain::draw(Gates gates, bool transfer) const {
    if (!state_.started || state_.closed)
        throw Error("Inactive TEST display");
    if (transfer && state_.progressActive)
        throw Error("Active TEST update overlay not bound");
    Draw out;
    // 100DD700: title and instructions use the centered style-2 anchor.
    out.labels.push_back({384, 16, UINT32_MAX, title_, true});
    int y = 1218;
    for (const auto &line : content_.help) {
        out.labels.push_back({384, y, UINT32_MAX, line, true});
        y += 18;
    }
    for (size_t i = 0; i < controls_.buttons.size(); ++i) {
        if (!(state_.enabled & (1u << i)))
            continue;
        const auto &b = controls_.buttons[i];
        out.sprites.push_back({b.sprite, b.x, b.y, 17});
    }
    // 100D5920 preserves the row pitch even when an item is hidden. The
    // calling conversion truncates 0.5 * 255, rather than rounding to 128.
    y = 70;
    for (size_t i = 0; i < rows_.size(); ++i, y += 18) {
        const auto &row = rows_[i];
        const auto color = row.flags & 2                   ? 0xff7f7f7fu
                           : int32_t(i) == state_.selected ? 0xffff0000u
                                                           : UINT32_MAX;
        if (!(row.flags & 1))
            out.labels.push_back({70, y, color, row.label});
        if (gates.blocked() && row.scene == 55) {
            const auto blink = state_.frames % 60 >= 30 ? 0xff000000u : UINT32_MAX;
            out.labels.push_back({10, y, blink, content_.markerLeft});
            out.labels.push_back({320, y, blink, content_.markerRight});
        }
    }
    if (unavailableTicks_)
        out.labels.push_back({384,1190,0xffff8040u,rows_[state_.selected].label +
                              " unavailable in this build.",true});
    return out;
}
void OriginalTestMain::exit() {
    if (!state_.started || state_.closed)
        throw Error("Inactive TEST exit");
    if (state_.progressActive)
        progress(false);
    state_.normalExit = true;
    state_.closed = true;
    state_.enabled = 0;
}
} // namespace rb
