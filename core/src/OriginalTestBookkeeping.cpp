#include "rb/OriginalTestBookkeeping.hpp"
#include "rb/Assets.hpp"
#include <cstdio>
#include <cstring>

namespace rb {
namespace {
using Command = Ea3BookkeepingData::Command;
using Draw = OriginalProcesses::Draw;
constexpr uint32_t white = UINT32_MAX, red = 0xffff0000u, green = 0xff00ff00u;
constexpr uint32_t imageBase = 0x10000000, titleText = 0x10255de8, menuText = 0x10255df4,
                   clearText = 0x10255dfc, firstQuestion = 0x10255e0c, secondQuestion = 0x10255e2c,
                   saveQuestion = 0x1025606c;
constexpr unsigned updateBase = 128, drawBase = 200, counterBase = 272, selected = 708, page = 712,
                   setting = 716, clockSet = 717;
// 10185700 and 101857A0 fill the function slots at startup. The image on
// disk contains the row flags and captions, but the slots are still zero.
constexpr uint32_t updatePages = 0x100dc210, updateMenu = 0x100dbd90, updateClear = 0x100dc350,
                   menuDraw = 0x100dbbc0, clearDraw = 0x100dbad0;
constexpr std::array<uint32_t, 5> pageDraw{0x100db840, 0x100db700, 0x100db5d0, 0x100db4a0,
                                           0x100dc4b0};
constexpr std::array<uint32_t, 5> pageText{0x10255b14, 0x10255b74, 0x10255b5c, 0x10255b44,
                                           0x10255b30};
struct Instructions {
    uint32_t flags, help, lines;
};
constexpr Instructions groups[] = {{0x10367588, 0x103675f0, 5}, {0x10367580, 0x103675b4, 4},
                                   {0x10367578, 0x103675a0, 4}, {0x10367664, 0x1036766c, 4},
                                   {0x10367590, 0x103675dc, 4}, {0x10367598, 0x10367608, 2}};
constexpr std::array<uint8_t, 6> masks{28, 15, 19, 28, 28, 16};

uint32_t word(const uint8_t *p) {
    uint32_t v;
    std::memcpy(&v, p, sizeof(v));
    return v;
}
void put(uint8_t *p, uint32_t v) {
    std::memcpy(p, &v, sizeof(v));
}
void queue(uint8_t *slot, uint32_t handler) {
    put(slot, handler);
    put(slot + 4, 0);
}
// 1000DEC0 runs independently for update and draw. A handler change resets
// handler time. Only the queued step flag resets step time.
template <typename F> void dispatch(uint8_t *c, F invoke) {
    if (word(c + 32)) {
        std::memcpy(c + 16, c + 8, 8);
        std::memcpy(c + 8, c + 32, 8);
        queue(c + 32, 0);
        put(c + 52, 0);
        put(c + 60, 0);
    }
    if (c[48]) {
        put(c + 40, word(c + 44));
        c[48] = 0;
        put(c + 56, 0);
        put(c + 64, 0);
    }
    if (word(c) && word(c + 8) && c[49]) {
        invoke(word(c + 8));
        put(c + 52, word(c + 52) + 1);
        put(c + 56, word(c + 56) + 1);
    }
}
void prompt(uint8_t *s, uint32_t text) {
    put(s + 88, text);
    put(s + 92, 1);
    put(s + 96, 1); // NO is selected on entry to each question.
}
void right(Draw &out, int x, int y, const std::string &text, uint32_t color = white) {
    out.labels.push_back({x, y, color, text});
    out.labels.back().rightAligned = true;
}
std::string countText(uint32_t value) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "%5d", int(int32_t(value)));
    return buffer;
}
void clearFailure(Draw &out, bool readOnly) {
    out.labels.push_back(
        {384, 1190, red,
         readOnly ? "CANNOT CLEAR BOOKKEEPING DATA (READ ONLY)" : "CANNOT CLEAR BOOKKEEPING DATA",
         true});
}
} // namespace

OriginalTestBookkeepingContent OriginalTestBookkeeping::read(const Bytes &module) {
    const auto text = [&](uint32_t va) {
        if (va < imageBase)
            throw Error("Invalid BOOKKEEPING text address");
        return cstring(module, gameTableOffset(module, va - imageBase, 128), 128);
    };
    OriginalTestBookkeepingContent result;
    result.title = text(titleText);
    result.menu = text(menuText);
    result.clear = text(clearText);
    result.clearQuestion = text(firstQuestion);
    result.sure = text(secondQuestion);
    result.on = text(0x10255e34);
    result.off = text(0x10255e38);
    result.clockWarning = text(0x10255e3c);
    result.notSet = text(0x10256020);
    result.question = text(saveQuestion);
    result.yes = text(0x10256148);
    result.no = text(0x1025614c);
    result.slash = text(0x10256134);
    result.saving = text(0x10256098);
    result.unchanged = text(0x102560a4);
    result.clearing = text(0x102560b4);
    result.cancelled = text(0x102560c0);
    result.dash = text(0x10255edc);
    result.weekdayTotal = text(0x10255f38);
    result.hourTotal = text(0x10255f48);

    Reader rows(module, gameTableOffset(module, 0x3720c0, 5 * 32));
    Reader pages(module, gameTableOffset(module, 0x372160, 5 * 16));
    for (size_t i = 0; i < result.rows.size(); ++i) {
        result.rows[i] = text(rows.u32());
        rows.skip(20);
        if (rows.u32() != unsigned(i == 1) || rows.u32() != (i == 2 ? 4u : 0u) ||
            result.rows[i].empty() != (i == 2))
            throw Error("Invalid BOOKKEEPING menu row");
        const auto address = pages.u32();
        pages.skip(12);
        if (address != pageText[i])
            throw Error("Invalid BOOKKEEPING page");
        result.pages[i] = text(address);
    }
    constexpr uint32_t days[] = {0x10255e70, 0x10255e78, 0x10255e8c, 0x10255ea0, 0x10255eac,
                                 0x10255eb4, 0x10255ebc, 0x10255ec4, 0x10255ecc, 0x10255ed4};
    constexpr uint32_t summary[] = {0x10255f60, 0x10255f74, 0x10255f84, 0x10255f98,
                                    0x10255fac, 0x10255fc0, 0x10255fd4};
    for (size_t i = 0; i < result.days.size(); ++i)
        result.days[i] = text(days[i]);
    Reader weekdays(module, gameTableOffset(module, 0x375a44, 7 * 4));
    Reader dateDays(module, gameTableOffset(module, 0x377d24, 7 * 4));
    for (size_t i = 0; i < result.summary.size(); ++i) {
        result.summary[i] = text(summary[i]);
        result.weekdays[i] = text(weekdays.u32());
        result.dateDays[i] = text(dateDays.u32());
    }
    for (size_t i = 0; i < result.help.size(); ++i) {
        const auto &g = groups[i];
        Reader flags(module, gameTableOffset(module, g.flags - imageBase, 5));
        for (unsigned bit = 0; bit < 5; ++bit) {
            const auto flag = flags.u8();
            if (flag > 1)
                throw Error("Invalid BOOKKEEPING button flag");
            result.masks[i] |= flag << bit;
        }
        Reader lines(module, gameTableOffset(module, g.help - imageBase, 4 * (g.lines + 1)));
        for (unsigned j = 0; j < g.lines; ++j)
            result.help[i].push_back(text(lines.u32()));
        if (lines.u32() || result.masks[i] != masks[i])
            throw Error("Invalid BOOKKEEPING instructions");
    }
    return result;
}

OriginalTestBookkeeping::OriginalTestBookkeeping(const OriginalTestBookkeepingContent &content,
                                                 const OriginalControlTable &controls,
                                                 AvsArenaSpan cabinet, Services &services)
    : content_(content), controls_(controls), services_(services), cabinet_(cabinet.data) {
    if (!cabinet_ || cabinet.size != OriginalCabinet::size || services.region > 3 ||
        content_.title.empty() || content_.masks != masks ||
        content_.help[size_t(Group::pages)].empty())
        throw Error("Missing BOOKKEEPING binding");
}
bool OriginalTestBookkeeping::enabled() {
    if (!services_.command) {
        unavailable_ = true;
        return false;
    }
    try {
        return services_.command(Command::enabled, 0, 0).value != 0;
    } catch (const std::exception &) {
        unavailable_ = true;
        return false;
    }
}
void OriginalTestBookkeeping::initialize(uint8_t *scene) {
    if (scene_ || !scene)
        throw Error("Invalid BOOKKEEPING owner");
    scene_ = scene;
    buttons_ = {};
    group_ = Group::pages;
    firstActiveSecond_ = 0;
    unavailable_ = countersUnavailable_ = writeFailed_ = false;
    put(scene_ + 52, 0);
    put(scene_ + 72, titleText);
    std::memset(scene_ + 76, 0, 24);
    put(scene_ + 100, 2);
    put(scene_ + 104, 1);
    // 100DC700 / 100DC970. Preserve the dispatcher's two scene links.
    std::memset(scene_ + updateBase + 8, 0, 60);
    std::memset(scene_ + drawBase + 8, 0, 60);
    std::memset(scene_ + counterBase, 0, clockSet + 1 - counterBase);
    scene_[setting] = enabled();
    scene_[clockSet] = cabinet_[52];
    put(scene_ + 136, scene_[setting] ? updatePages : updateMenu);
    put(scene_ + 208, scene_[setting] ? pageDraw[0] : menuDraw);
    scene_[177] = scene_[249] = 1;
}
void OriginalTestBookkeeping::exit() {
    if (!scene_)
        return;
    // 100DB3B0 -> 100DCC10 releases only the five common controls.
    buttons_ = {};
    std::memset(scene_ + 108, 0, 20);
    scene_ = nullptr;
}

void OriginalTestBookkeeping::instructions(Group group) {
    group_ = group;
    put(scene_ + 84, groups[size_t(group)].help);
}
void OriginalTestBookkeeping::advance(uint32_t step) {
    put(scene_ + 172, step);
    scene_[176] = 1;
}
void OriginalTestBookkeeping::transition(uint32_t handler, uint32_t drawHandler) {
    queue(scene_ + 160, handler);
    advance(0);
    // The draw handler consumes this request at the end of its current pass.
    queue(scene_ + 224, drawHandler);
}
bool OriginalTestBookkeeping::pages(OriginalCabinetInput::Masks keys) {
    // 100DC210 uses TEST edges for page turns, but a held TEST and a
    // SERVICE edge for the submenu. Horizontal repeat has priority.
    if (!word(scene_ + 180)) {
        instructions(Group::pages);
        put(scene_ + page, 0);
        put(scene_ + 76, pageText[0]);
    }
    const bool forward = (keys.repeated & 8) || (keys.pressed & 0x40);
    if (forward || (keys.repeated & 4)) {
        const auto next = (word(scene_ + page) + (forward ? 1 : 4)) % 5;
        put(scene_ + page, next);
        queue(scene_ + 224, pageDraw[next]);
        put(scene_ + 76, pageText[next]);
    } else if ((keys.held & 0x40) && (keys.pressed & 0x20)) {
        transition(updateMenu, menuDraw);
    } else if (keys.pressed & 0x30) {
        return true;
    }
    return false;
}

bool OriginalTestBookkeeping::write(bool changeEnabled) {
    const auto &apply = services_.fixtureWrite;
    if (!apply)
        return false;
    try {
        if (changeEnabled && !apply(Command::enable, scene_[setting], 0))
            return false;
        return apply(Command::reset, 0, 0) && apply(Command::roll, 0, 0);
    } catch (const std::exception &) {
        return false;
    }
}
bool OriginalTestBookkeeping::menu(OriginalCabinetInput::Masks keys, bool contact) {
    if (!word(scene_ + 180)) {
        instructions(Group::setting);
        put(scene_ + 76, menuText);
        put(scene_ + selected, 0);
    }
    const auto step = word(scene_ + 168), ticks = word(scene_ + 184);
    auto row = word(scene_ + selected);
    bool leave = false;
    switch (step) {
    case 0:
        if ((keys.repeated & 0x43) || (keys.pressed & 0x3c))
            writeFailed_ = false;
        if (keys.repeated & 0x43) {
            const unsigned delta = (keys.repeated & 0x42) ? 1 : 4;
            do {
                row = (row + delta) % 5;
            } while (row == 2);
            put(scene_ + selected, row);
        } else if (keys.pressed & 0x3c) {
            switch (row) {
            case 0: // 100DB360 permits turning off even with the clock unset.
                if (scene_[setting] || scene_[clockSet])
                    scene_[setting] = !scene_[setting];
                else {
                    advance(3);
                    instructions(Group::clockWarning);
                }
                break;
            case 1:
                transition(updateClear, clearDraw);
                break;
            case 3: // 100DB340
                advance(1);
                break;
            case 4: // 100DB300 compares against a fresh enabled query.
                advance(enabled() == bool(scene_[setting]) ? 5 : 4);
                break;
            default:
                throw Error("Invalid BOOKKEEPING selection");
            }
        }
        break;
    case 1:
        if (!ticks) {
            const bool current = enabled();
            if (!unavailable_ && current != bool(scene_[setting])) {
                writeFailed_ = !write(true);
                if (writeFailed_)
                    scene_[setting] = services_.fixtureWrite ? enabled() : current;
            }
        }
        leave = ticks >= 120;
        break;
    case 2:
        leave = ticks >= 120;
        break;
    case 3:
        if ((keys.pressed & 0x30) || contact)
            advance(0);
        break;
    case 4:
        if (!ticks) {
            instructions(Group::savePrompt);
            prompt(scene_, saveQuestion);
        }
        if (!word(scene_ + 92)) {
            if (word(scene_ + 96)) {
                scene_[setting] = enabled();
                advance(2);
            } else {
                advance(1);
            }
        }
        break;
    case 5:
        if (scene_[setting])
            transition(updatePages, pageDraw[0]);
        else
            leave = true;
        break;
    default:
        throw Error("Invalid BOOKKEEPING menu step");
    }
    // The common tail of 100DBD90 replaces the temporary clock instructions.
    // Step 4 keeps the action help lines with the confirmation button mask.
    instructions(row ? Group::actions : Group::setting);
    if (row && step == 4)
        group_ = Group::savePrompt;
    return leave;
}
void OriginalTestBookkeeping::clear() {
    // 100DC350 runs as its own callback. A NO at either question selects
    // the full cancellation interval. Reset and roll occur only at tick 120.
    if (!word(scene_ + 180)) {
        instructions(Group::clearPrompt);
        put(scene_ + 76, clearText);
        prompt(scene_, firstQuestion);
        writeFailed_ = false;
    }
    const auto step = word(scene_ + 168), ticks = word(scene_ + 184);
    if (step <= 1) {
        if (step == 1 && !ticks)
            prompt(scene_, secondQuestion);
        if (!word(scene_ + 92))
            advance(word(scene_ + 96) ? 3 : step + 1);
    } else if (step == 2 || step == 3) {
        if (ticks >= 120) {
            if (step == 2)
                writeFailed_ = !write(false);
            transition(updateMenu, menuDraw);
        }
    } else {
        throw Error("Invalid BOOKKEEPING clear step");
    }
}

OriginalTestDecision OriginalTestBookkeeping::update(const OriginalCabinetInput::Frame &frame,
                                                     bool /*resume*/) {
    if (!scene_)
        throw Error("Inactive BOOKKEEPING update");
    // 100DC070 always runs the common 100DCF60 prompt pass first.
    const auto keys = buttons_.update(frame, controls_, content_.masks[size_t(group_)]);
    if (word(scene_ + 92) == 1) {
        if (keys.repeated & 0x4c)
            put(scene_ + 96, !word(scene_ + 96));
        else if (keys.pressed & 0x30)
            put(scene_ + 92, 0);
    }
    put(scene_ + 52, word(scene_ + 52) + 1);
    bool leave = false;
    dispatch(scene_ + updateBase, [&](uint32_t handler) {
        if (unavailable_)
            leave = (keys.pressed & 0x30) != 0;
        else if (handler == updatePages)
            leave = pages(keys);
        else if (handler == updateMenu)
            leave = menu(keys, frame.firstPanelPress().has_value());
        else if (handler == updateClear)
            clear();
        else
            throw Error("Unknown BOOKKEEPING update callback");
    });
    return leave ? OriginalTestDecision{OriginalTestAction::exit} : OriginalTestDecision{};
}

void OriginalTestBookkeeping::drawMenu(Draw &out) {
    // 100DBBC0 draws the blank separator as an empty label.
    for (unsigned i = 0; i < content_.rows.size(); ++i)
        out.labels.push_back(
            {70, 70 + 18 * int(i), word(scene_ + selected) == i ? red : white, content_.rows[i]});
    out.labels.push_back(
        {460, 70, scene_[setting] ? red : green, scene_[setting] ? content_.on : content_.off});
    switch (word(scene_ + 168)) {
    case 0:
        if (writeFailed_)
            clearFailure(out, !services_.fixtureWrite);
        break;
    case 1:
        if (writeFailed_) {
            const auto *message = services_.fixtureWrite ? "CANNOT SAVE BOOKKEEPING"
                                                         : "CANNOT SAVE BOOKKEEPING (READ ONLY)";
            out.labels.push_back({384, 1190, red, message, true});
        } else {
            out.labels.push_back({384, 1190, red, content_.saving, true});
        }
        break;
    case 2:
        out.labels.push_back({384, 1190, white, content_.unchanged, true});
        break;
    case 3:
        out.labels.push_back({384, 1190, red, content_.clockWarning, true});
        break;
    }
}

void OriginalTestBookkeeping::drawCounters(Draw &out, uint32_t handler) {
    // 10067720, 10067670, 100675A0 and 10067420 read bank zero once
    // on the first draw of each page. EA3 returns the sum before the mean.
    constexpr unsigned offsets[] = {272, 312, 532, 568};
    constexpr unsigned lengths[] = {8, 53, 7, 24};
    unsigned period = 0;
    while (period < 4 && handler != pageDraw[period])
        ++period;
    if (period == 4)
        throw Error("Unknown BOOKKEEPING draw callback");
    auto *values = scene_ + offsets[period];
    const auto length = lengths[period];
    const unsigned first = period < 2 ? 1 : 0;
    if (!word(scene_ + 256)) {
        countersUnavailable_ = true;
        try {
            const auto series = services_.command(Command::series, 0, period);
            const auto summary = services_.command(Command::summary, 0, period);
            if (series.words.size() == length && summary.words.size() == 2) {
                if (first)
                    put(values, series.words[0]);
                auto *stats = values + first * 4;
                put(stats, summary.words[1]);
                put(stats + 4, summary.words[0]);
                std::memcpy(stats + 8, series.words.data() + first, (length - first) * 4);
                countersUnavailable_ = false;
            }
        } catch (const std::exception &) {
            // Never display a stale or partially returned bank.
        }
    }
    if (countersUnavailable_) {
        out.labels.push_back({384, 70, red, "BOOKKEEPING DATA UNAVAILABLE", true});
        return;
    }
    const auto number = [&](int x, int y, unsigned index) {
        const auto value = word(values + 4 * index);
        if (value == UINT32_MAX)
            right(out, x, y, content_.dash, red);
        else
            right(out, x, y, countText(value));
    };
    if (period == 0) {
        for (unsigned i = 0; i < content_.days.size(); ++i) {
            const int y = 70 + 18 * int(i + (i >= 3));
            out.labels.push_back({278, y, white, content_.days[i]});
            number(490, y, i);
        }
    } else if (period == 1) {
        // Weeks omit the current bucket and both summary words.
        for (unsigned i = 0; i < 52; ++i) {
            const int x = i < 26 ? 242 : 455, y = 70 + 18 * int(i % 26);
            char label[8];
            std::snprintf(label, sizeof(label), "-%02u:", i + 1);
            out.labels.push_back({x, y, white, label});
            number(x + 71, y, i + 3);
        }
    } else {
        right(out, 455, 70, period == 2 ? content_.weekdayTotal : content_.hourTotal);
        for (unsigned i = 0; i < length; ++i) {
            const int y = 88 + 18 * int(i);
            if (period == 2) {
                out.labels.push_back({313, y, white, content_.weekdays[i]});
            } else {
                char label[16];
                std::snprintf(label, sizeof(label), "%02u:00", i);
                out.labels.push_back({313, y, white, label});
            }
            number(455, y, i + 2);
        }
    }
}

void OriginalTestBookkeeping::drawSummary(Draw &out) {
    // 100DC4B0 calls 100679B0 on every draw. 100678C0 accounts elapsed
    // seconds on clock 1. For read-only banks project that delta locally.
    std::array<uint32_t, 9> values{};
    try {
        const auto sum = [&](uint32_t mask) {
            return services_.command(Command::variableSum, mask, 0).value;
        };
        uint32_t delta = 0;
        if (services_.activeMilliseconds && services_.timer) {
            const auto now = uint32_t(services_.activeMilliseconds() / 1000);
            auto prior = *services_.timer;
            if (!prior && !services_.fixtureWrite) {
                // A zero mark starts accounting on the first summary draw.
                // Keep that mark local when the borrowed timer is read-only.
                if (!firstActiveSecond_)
                    firstActiveSecond_ = now;
                prior = firstActiveSecond_;
            }
            if (prior)
                delta = now - prior;
            if (services_.fixtureWrite) {
                if (prior && !services_.fixtureWrite(Command::setVariable, 2, sum(4) + delta)) {
                    out.labels.push_back({384, 1190, red, "ACTIVE TIME UPDATE FAILED", true});
                } else {
                    *services_.timer = now;
                    delta = 0;
                }
            }
        }
        values[0] = sum(4) + delta;
        values[1] = services_.command(Command::time, 1, 0).value;
        values[3] = services_.command(Command::time, 3, 0).value;
        values[4] = services_.command(Command::time, 2, 0).value;
        values[6] = sum(1);
        values[7] = sum(2);
        values[5] = values[6] + values[7];
        if (values[5])
            values[2] = uint32_t(int64_t(int32_t(values[1])) / int32_t(values[5]));
        values[8] = sum(8);
    } catch (const std::exception &) {
        out.labels.push_back({384, 70, red, "BOOKKEEPING DATA UNAVAILABLE", true});
        return;
    }
    std::memcpy(scene_ + 672, values.data(), sizeof(values));
    constexpr unsigned fields[] = {0, 1, 2, 3, 4, 5, 8};
    constexpr int rows[] = {70, 88, 124, 142, 160, 196, 214};
    char buffer[32];
    for (unsigned i = 0; i < content_.summary.size(); ++i) {
        if (i == 6 && services_.region == 2)
            continue;
        out.labels.push_back({242, rows[i], white, content_.summary[i]});
        const unsigned value = values[fields[i]];
        if (i < 2)
            std::snprintf(buffer, sizeof(buffer), "%4uH%02uM%02uS", value / 3600, value / 60 % 60,
                          value % 60);
        else if (i < 5)
            std::snprintf(buffer, sizeof(buffer), "%02uM%02uS", value / 60, value % 60);
        else {
            right(out, 526, rows[i], countText(value));
            continue;
        }
        right(out, 526, rows[i], buffer);
    }
    // 100DC090 samples clock 0 and the live cabinet offset. AVS 255
    // converts wrapping 32-bit seconds in four-year cycles from March 1969.
    uint32_t seconds;
    try {
        seconds = uint32_t(services_.milliseconds() / 1000) + word(cabinet_ + 56);
    } catch (const std::exception &) {
        right(out, 526, 250, "CLOCK UNAVAILABLE", red);
        return;
    }
    std::snprintf(buffer, sizeof(buffer), "%02u:%02u:%02u", seconds / 3600 % 24, seconds / 60 % 60,
                  seconds % 60);
    right(out, 526, 250, buffer);
    if (!scene_[clockSet])
        out.labels.push_back({546, 250, white, content_.notSet});
    const unsigned days = seconds / 86400, marchDays = days + 306;
    const unsigned years = (4 * marchDays + 2) / 1461;
    const unsigned inYear = marchDays - (1461 * years + 1) / 4;
    const unsigned month = (5 * inYear + 2) / 153;
    const unsigned day = inYear - (153 * month + 2) / 5 + 1;
    std::snprintf(buffer, sizeof(buffer), "%04u-%02u-%02u", 1969 + years + (month >= 10),
                  (month + 2) % 12 + 1, day);
    right(out, 526, 268, std::string(buffer) + "(" + content_.dateDays[(days + 4) % 7] + ")");
}

void OriginalTestBookkeeping::draw(Draw &out) {
    if (!scene_)
        throw Error("Inactive BOOKKEEPING draw");
    // 100DC6E0 calls 100DD700 before ticking the embedded draw callback.
    out.labels.push_back({384, 16, white, content_.title, true});
    if (unavailable_) {
        out.labels.push_back({384, 70, red, "BOOKKEEPING UNAVAILABLE", true});
        out.labels.push_back({384, 1218, white, content_.help[size_t(Group::pages)].back(), true});
        return;
    }
    const auto subtitle = word(scene_ + 76);
    if (subtitle) {
        const auto &text = subtitle == menuText    ? content_.menu
                           : subtitle == clearText ? content_.clear
                                                   : content_.pages.at(word(scene_ + page));
        out.labels.push_back({384, 34, white, text, true});
    }
    if (word(scene_ + 84)) {
        const auto help = group_ == Group::savePrompt ? Group::actions : group_;
        int y = 1218;
        for (const auto &line : content_.help[size_t(help)]) {
            out.labels.push_back({384, y, white, line, true});
            y += 18;
        }
    }
    if (word(scene_ + 92) == 1) {
        const auto address = word(scene_ + 88);
        const auto &text = address == firstQuestion    ? content_.clearQuestion
                           : address == secondQuestion ? content_.sure
                                                       : content_.question;
        const bool no = word(scene_ + 96) != 0;
        out.labels.push_back({384, 1176, white, text, true});
        out.labels.push_back({386, 1194, white, content_.slash});
        out.labels.push_back({355, 1194, no ? white : red, content_.yes});
        out.labels.push_back({400, 1194, no ? red : white, content_.no});
    }
    for (unsigned i = 0; i < controls_.buttons.size(); ++i) {
        if (content_.masks[size_t(group_)] & (1u << i)) {
            const auto &button = controls_.buttons[i];
            out.sprites.push_back({button.sprite, button.x, button.y, 17});
        }
    }
    dispatch(scene_ + drawBase, [&](uint32_t handler) {
        if (handler == menuDraw) {
            drawMenu(out);
        } else if (handler == clearDraw) {
            const auto step = word(scene_ + 168);
            if (step == 2) {
                if (!services_.fixtureWrite || writeFailed_)
                    clearFailure(out, !services_.fixtureWrite);
                else
                    out.labels.push_back({384, 1190, red, content_.clearing, true});
            } else if (step == 3) {
                out.labels.push_back({384, 1190, white, content_.cancelled, true});
            }
        } else if (handler == pageDraw[4]) {
            drawSummary(out);
        } else {
            drawCounters(out, handler);
        }
        // Every original draw routine moves the requested handler (+224)
        // into the queue (+232) after drawing the current page.
        if (word(scene_ + 224)) {
            std::memcpy(scene_ + 232, scene_ + 224, 8);
            put(scene_ + 244, 0);
            scene_[248] = 1;
            queue(scene_ + 224, 0);
        }
    });
}
} // namespace rb
