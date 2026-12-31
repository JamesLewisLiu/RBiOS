#include "rb/OriginalTestClock.hpp"
#include "rb/Assets.hpp"
#include <cstdio>
#include <cstring>

namespace rb {
namespace {
// 10185890 fills the two action slots of the 24-byte rows at 103721B0.
constexpr uint32_t menu = 0x100da940, saveAndExit = 0x100dac80, exitRow = 0x100daa90;
constexpr std::array<uint8_t, 4> expectedMasks{15, 15, 19, 28};

uint32_t word(const uint8_t *p) {
    uint32_t v;
    std::memcpy(&v, p, sizeof(v));
    return v;
}
void put(uint8_t *p, uint32_t v) {
    std::memcpy(p, &v, sizeof(v));
}

// AVS 255 (10019A10) counts four-year cycles from March 1969. Its leap
// rule includes 2100 and its input wraps at 32-bit Unix seconds.
std::string date(uint32_t seconds, const std::array<std::string, 7> &weekdays) {
    const unsigned days = seconds / 86400;
    const unsigned marchDays = days + 306;
    const unsigned years = (4 * marchDays + 2) / 1461;
    const unsigned inYear = marchDays - (1461 * years + 1) / 4;
    const unsigned month = (5 * inYear + 2) / 153;
    const unsigned day = inYear - (153 * month + 2) / 5 + 1;
    char text[16];
    std::snprintf(text, sizeof(text), "%04u-%02u-%02u", 1969 + years + (month >= 10),
                  (month + 2) % 12 + 1, day);
    return std::string(text) + "(" + weekdays[(days + 4) % 7] + ")";
}
} // namespace

OriginalTestClockContent OriginalTestClock::read(const Bytes &module) {
    const auto stringAt = [&](uint32_t va) {
        if (va < 0x10000000)
            throw Error("Invalid CLOCK text address");
        return cstring(module, gameTableOffset(module, va - 0x10000000, 128), 128);
    };
    OriginalTestClockContent result;
    result.title = stringAt(0x10255aa8);
    result.notSet = stringAt(0x10255abc);
    result.saving = stringAt(0x10256098);
    result.unchanged = stringAt(0x102560a4);
    result.question = stringAt(0x1025606c);
    result.yes = stringAt(0x10256148);
    result.no = stringAt(0x1025614c);
    result.slash = stringAt(0x10256134);
    Reader rows(module, gameTableOffset(module, 0x3721b0, 5 * 24));
    for (size_t i = 0; i < result.rows.size(); ++i) {
        result.rows[i] = stringAt(rows.u32());
        rows.skip(12);
        const bool blank = i == 1 || i == 2;
        if (rows.u32() != unsigned(i >= 3) || rows.u32() != (blank ? 4u : 0u) ||
            result.rows[i].empty() != blank)
            throw Error("Invalid CLOCK row");
    }
    Reader days(module, gameTableOffset(module, 0x377d24, 7 * 4));
    for (auto &day : result.weekdays) {
        day = stringAt(days.u32());
        if (day.empty())
            throw Error("Missing CLOCK weekday");
    }
    // 100DA8A0 installs the first three groups. 100DAA90 installs the fourth.
    struct Instructions {
        uint32_t controls, help, lines;
    };
    constexpr Instructions groups[] = {{0x367538, 0x367554, 3},
                                       {0x367538, 0x367564, 4},
                                       {0x367530, 0x367540, 4},
                                       {0x367664, 0x36766c, 4}};
    for (size_t i = 0; i < result.help.size(); ++i) {
        const auto &g = groups[i];
        Reader flags(module, gameTableOffset(module, g.controls, 5));
        for (unsigned bit = 0; bit < 5; ++bit) {
            const auto enabled = flags.u8();
            if (enabled > 1)
                throw Error("Invalid CLOCK button flag");
            result.masks[i] |= enabled << bit;
        }
        Reader lines(module, gameTableOffset(module, g.help, (g.lines + 1) * 4));
        for (unsigned j = 0; j < g.lines; ++j)
            result.help[i].push_back(stringAt(lines.u32()));
        if (lines.u32() || result.masks[i] != expectedMasks[i])
            throw Error("Invalid CLOCK instructions");
    }
    return result;
}

OriginalTestClock::OriginalTestClock(const OriginalTestClockContent &content,
                                     const OriginalControlTable &controls, AvsArenaSpan cabinet,
                                     Services &services)
    : content_(content), controls_(controls), services_(services) {
    if (!cabinet.data || cabinet.size != OriginalCabinet::size || content.title.empty() ||
        content.masks != expectedMasks)
        throw Error("Missing CLOCK binding");
    cabinet_ = cabinet.data + 52;
}
void OriginalTestClock::initialize(uint8_t *scene, uint8_t *callback) {
    if (scene_ || !scene || !callback)
        throw Error("Invalid CLOCK owner");
    scene_ = scene;
    callback_ = callback;
    buttons_ = {};
    group_ = Group::time;
    notice_ = Notice::none;
    clockAvailable_ = saveFailed_ = bookkeepingFailed_ = false;
    put(scene_ + 52, 0);
    put(scene_ + 92, 0);
    put(scene_ + 96, 0);
    put(scene_ + 100, 2);
    put(scene_ + 104, 1);
    put(scene_ + 132, 0);
    put(scene_ + 136, 0);
    // 100DB210 replaces both regional defaults with the live record.
    std::memcpy(scene_ + 140, cabinet_, sizeof(Record));
    std::memcpy(scene_ + 148, cabinet_, sizeof(Record));
    std::memset(callback_ + 8, 0, 60);
    put(callback_ + 8, menu);
    callback_[49] = 1;
}
void OriginalTestClock::exit() {
    scene_ = callback_ = nullptr;
}
std::optional<uint32_t> OriginalTestClock::seconds() const {
    clockAvailable_ = false;
    if (!services_.milliseconds)
        return {};
    try {
        const auto now = services_.milliseconds();
        clockAvailable_ = true;
        return uint32_t(now / 1000) + word(scene_ + 152);
    } catch (const std::exception &) {
        return {};
    }
}
void OriginalTestClock::change(uint32_t field, int direction) {
    const auto now = seconds();
    if (!now)
        return;
    // 100DA7C0 wraps minutes and seconds without carrying to the next field.
    const int unit = field == 1 ? 3600 : field == 2 ? 60 : 1;
    int delta = direction * unit;
    if (field != 1) {
        const int next = int(*now / unit % 60) + direction;
        if (next < 0)
            delta += 60 * unit;
        if (next >= 60)
            delta -= 60 * unit;
    }
    auto offset = word(scene_ + 152) + uint32_t(delta);
    if (int32_t(offset) < -43200)
        offset += 86400;
    if (int32_t(offset) > 43200)
        offset -= 86400;
    put(scene_ + 152, offset);
}
void OriginalTestClock::advance(uint32_t step) {
    put(callback_ + 44, step);
    callback_[48] = 1;
}
void OriginalTestClock::select(OriginalCabinetInput::Masks keys) {
    const auto repeat = keys.repeated;
    auto row = word(scene_ + 132), field = word(scene_ + 136);
    // 100DA940 gives horizontal movement priority. Only TEST continues
    // from the seconds column to SAVE AND EXIT when the column wraps.
    if (!row && (repeat & 0x4c)) {
        const bool left = !(repeat & 8) && (repeat & 4);
        field = (field + (left ? 3 : 1)) % 4;
        if (!field && !(repeat & 12))
            row = 3;
    } else if (field) {
        if (repeat & 2)
            change(field, -1);
        else if (repeat & 0x21)
            change(field, 1);
    } else if (repeat & 0x42) {
        row = row == 0 ? 3 : row == 3 ? 4 : 0;
    } else if (repeat & 1) {
        row = row == 0 ? 4 : row == 4 ? 3 : 0;
    } else if (row && (keys.pressed & 0x30)) {
        put(callback_ + 32, row == 3 ? saveAndExit : exitRow);
        advance(0);
    }
    put(scene_ + 132, row);
    put(scene_ + 136, field);
    group_ = row ? Group::action : field ? Group::field : Group::time;
}

void OriginalTestClock::save() {
    // Do not mark an unavailable clock as set. Normally the preceding draw
    // has already sampled it, so the write itself does not read the clock.
    if (!services_.milliseconds || (!clockAvailable_ && !seconds())) {
        saveFailed_ = true;
        return;
    }
    const auto previous = scene_[148];
    scene_[148] = 1;
    Record record;
    std::memcpy(record.data(), scene_ + 148, record.size());
    // Keep the cabinet and accounting settings intact when the mounted
    // replacement is unavailable or fails. Never write the platform clock.
    try {
        saveFailed_ = !services_.save || !services_.save(record);
    } catch (const std::exception &) {
        saveFailed_ = true;
    }
    if (saveFailed_) {
        scene_[148] = previous;
        return;
    }
    std::memcpy(cabinet_, record.data(), record.size());
    if (services_.bookkeeping) {
        try {
            services_.bookkeeping(OriginalCabinet::Command::calendar, record[0], 0);
            services_.bookkeeping(OriginalCabinet::Command::offsetSeconds, word(record.data() + 4),
                                  0);
        } catch (const std::exception &) {
            bookkeepingFailed_ = true;
        }
    }
}
bool OriginalTestClock::finish(bool direct) {
    // 100DAC80 has four steps. 100DAA90 compares the entire record, then
    // waits for confirmation before entering the save or discard interval.
    const auto step = word(callback_ + 40);
    const uint32_t last = direct ? 3 : 5;
    if (step == last)
        return true;
    if (!direct && !step) {
        if (!std::memcmp(scene_ + 140, scene_ + 148, sizeof(Record)))
            advance(last);
        else {
            group_ = Group::confirmation;
            put(scene_ + 92, 1);
            put(scene_ + 96, 1);
            advance(1);
        }
        return false;
    }
    if (!direct && step == 1) {
        if (word(scene_ + 92))
            return false;
        if (word(scene_ + 96)) {
            advance(4);
            return false;
        }
    }
    notice_ = step == 4 ? Notice::unchanged : Notice::saving;
    const uint32_t write = direct ? 1 : 2;
    if (step <= write) {
        if (step == write)
            save();
        advance(step + 1);
    } else if (word(callback_ + 56) >= 120)
        advance(last);
    return false;
}

OriginalTestDecision OriginalTestClock::update(const OriginalCabinetInput::Frame &frame,
                                               bool /*resume*/) {
    if (!scene_)
        throw Error("Inactive CLOCK update");
    // 100DB070 always runs 100DCF60 first, with no special resume branch.
    notice_ = Notice::none;
    const auto keys = buttons_.update(frame, controls_, content_.masks[size_t(group_)]);
    if (word(scene_ + 92)) {
        if (keys.repeated & 0x4c)
            put(scene_ + 96, !word(scene_ + 96));
        else if (keys.pressed & 0x30)
            put(scene_ + 92, 0);
    }
    put(scene_ + 52, word(scene_ + 52) + 1);
    // 1000DEC0 applies queued handlers and steps before ticking either counter.
    auto *c = callback_;
    if (word(c + 32)) {
        put(c + 16, word(c + 8));
        put(c + 8, word(c + 32));
        put(c + 32, 0);
        put(c + 52, 0);
        put(c + 60, 0);
    }
    if (c[48]) {
        put(c + 40, word(c + 44));
        c[48] = 0;
        put(c + 56, 0);
        put(c + 64, 0);
    }
    const auto handler = word(c + 8);
    bool leave = false;
    if (handler == menu)
        select(keys);
    else if (handler == saveAndExit || handler == exitRow)
        leave = finish(handler == saveAndExit);
    else
        throw Error("Unknown CLOCK callback");
    put(c + 52, word(c + 52) + 1);
    put(c + 56, word(c + 56) + 1);
    return leave ? OriginalTestDecision{OriginalTestAction::exit, 0, false}
                 : OriginalTestDecision{};
}

void OriginalTestClock::draw(OriginalProcesses::Draw &out) const {
    if (!scene_)
        throw Error("Inactive CLOCK draw");
    constexpr auto white = UINT32_MAX, red = 0xffff0000u;
    const auto label = [&](int x, int y, uint32_t color, const std::string &text,
                           bool center = false) {
        out.labels.push_back({x, y, color, text, center});
    };
    if (notice_ != Notice::none) {
        if (saveFailed_)
            label(384, 1190, red, "Cannot save rb_clock.xml. Settings unchanged.", true);
        else if (bookkeepingFailed_)
            label(384, 1190, red, "Clock saved. Bookkeeping update failed.", true);
        else if (notice_ == Notice::saving)
            label(384, 1190, red, content_.saving, true);
        else
            label(384, 1190, white, content_.unchanged, true);
    }
    label(384, 16, white, content_.title, true);
    int y = 1218;
    for (const auto &line : content_.help[size_t(group_)]) {
        label(384, y, white, line, true);
        y += 18;
    }
    if (word(scene_ + 92)) {
        const bool no = word(scene_ + 96) != 0;
        label(384, 1176, white, content_.question, true);
        label(386, 1194, white, content_.slash);
        label(355, 1194, no ? white : red, content_.yes);
        label(400, 1194, no ? red : white, content_.no);
    }
    for (unsigned i = 0; i < controls_.buttons.size(); ++i) {
        if (content_.masks[size_t(group_)] & (1u << i)) {
            const auto &b = controls_.buttons[i];
            out.sprites.push_back({b.sprite, b.x, b.y, 17});
        }
    }
    for (unsigned i = 0; i < content_.rows.size(); ++i)
        label(70, 70 + 18 * i, word(scene_ + 132) == i ? red : white, content_.rows[i]);
    // 100DAE40 samples again at draw time, including while the prompt is open.
    const auto now = seconds();
    if (!now) {
        label(460, 70, red, "CLOCK UNAVAILABLE");
        return;
    }
    const unsigned fields[] = {*now / 3600 % 24, *now / 60 % 60, *now % 60};
    for (unsigned i = 0; i < 3; ++i) {
        const int x = 460 + 30 * i;
        if (i < 2)
            label(x + 26, 70, white, ":");
        char text[3] = {char('0' + fields[i] / 10), char('0' + fields[i] % 10), 0};
        label(x, 70, word(scene_ + 136) == i + 1 ? red : white, text);
    }
    label(460, 88, white, date(*now, content_.weekdays));
    if (!scene_[148])
        label(610, 70, white, content_.notSet);
}
} // namespace rb
