#include "rb/OriginalTestGame.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace rb {
namespace {
// 10185C60 installs these handlers in the 24-byte rows at 10372318.
constexpr std::array<uint32_t, 12> handlers{0x100d77d0, 0x100d7730, 0x100d7680, 0x100d75d0,
                                            0x100d7530, 0x100d7400, 0x100d7270, 0x100d7320,
                                            0,          0x100d71f0, 0x100d8170, 0x100d7df0};
constexpr unsigned opening = 128, edit = 176, selected = 228;
constexpr unsigned normalRounds = 16, localRounds = 20, language = 32, closeSetting = 36,
                   closeTime = 40, continuations = 44;
constexpr uint32_t adjustmentHelp = 0x10367488, actionHelp = 0x1036749c, promptHelp = 0x1036766c;

uint32_t word(const uint8_t *p) {
    uint32_t v;
    std::memcpy(&v, p, sizeof(v));
    return v;
}
void put(uint8_t *p, uint32_t v) {
    std::memcpy(p, &v, sizeof(v));
}

struct Instructions {
    uint8_t mask;
    const std::vector<std::string> &lines;
};
Instructions instructions(const OriginalTestContent &content, uint32_t help) {
    if (help == promptHelp)
        return {content.sound.masks[4], content.sound.help[4]};
    const unsigned group = help == actionHelp ? 1 : 0;
    return {content.game.masks[group], content.game.help[group]};
}

uint32_t cycle(uint32_t current, int limit, bool forward) {
    if (forward)
        return int32_t(current + 1) >= limit ? 0 : current + 1;
    return int32_t(current) > 0 ? current - 1 : uint32_t(limit - 1);
}
std::string closingText(int minutes) {
    // 10092950 uses signed division and the raw CP932 suffix from 10235628.
    char text[32];
    std::snprintf(text, sizeof(text), "%02d:%02d", minutes / 60, minutes % 60);
    return std::string(text) + " (24\x8e\x9e\x8a\xd4\x95\x5c\x8b\x4c)";
}
} // namespace

OriginalTestGame::OriginalTestGame(const OriginalTestContent &content,
                                   const OriginalControlTable &controls, AvsArenaSpan cabinet,
                                   Services &services)
    : content_(content), controls_(controls), services_(services), cabinet_(cabinet.data) {
    if (!cabinet_ || cabinet.size != OriginalCabinet::size || services.region > 3 ||
        content.game.title.empty() || content.game.masks != std::array<uint8_t, 2>{15, 19} ||
        content.sound.masks[4] != 28)
        throw Error("Missing GAME OPTIONS binding");
}

void OriginalTestGame::initialize(uint8_t *scene, uint8_t *callback) {
    if (scene_ || !scene || !callback)
        throw Error("Invalid GAME OPTIONS owner");
    // 10093E10 supplies all twelve factory words, including the four outside the file.
    std::array<uint8_t, OriginalCabinet::size> defaults{};
    OriginalCabinet::defaults({defaults.data(), defaults.size()}, services_.region);
    std::memcpy(defaults_.data(), defaults.data() + 4, defaults_.size());

    scene_ = scene;
    callback_ = callback;
    buttons_ = {};
    notice_ = Notice::none;
    saveFailed_ = false;
    // 100D7CF0 replaces both factory copies with the live cabinet settings.
    put(scene_ + 52, 0);
    put(scene_ + 72, 0x102554a4);
    put(scene_ + 84, adjustmentHelp);
    put(scene_ + 88, 0);
    put(scene_ + 92, 0);
    put(scene_ + 96, 0);
    put(scene_ + 100, 2);
    put(scene_ + 104, 1);
    std::memcpy(scene_ + edit, cabinet_ + 4, defaults_.size());
    std::memcpy(scene_ + opening, scene_ + edit, defaults_.size());
    put(scene_ + selected, 0);
    std::memset(callback_ + 8, 0, 60);
    put(callback_ + 8, handlers[0]);
    callback_[49] = 1;
}

void OriginalTestGame::exit() {
    if (!scene_)
        return;
    // 100D73C0 resets the live continuation count even after a discard.
    put(cabinet_ + 16, word(cabinet_ + 48));
    scene_ = callback_ = nullptr;
    if (services_.resetContinuation)
        services_.resetContinuation();
}

bool OriginalTestGame::hidden(uint32_t row) const {
    return row == 2 || row == 3 || (row == 6 && word(scene_ + edit + closeSetting) != 1) ||
           (row == 7 && services_.region != 1 && services_.region != 2);
}
void OriginalTestGame::advance(uint32_t step) {
    put(callback_ + 44, step);
    callback_[48] = 1;
}
void OriginalTestGame::select(int direction) {
    // 100D70A0 / 100D7130 skip the visible separator as well as hidden rows.
    auto row = word(scene_ + selected);
    do {
        row = (row + (direction > 0 ? 1 : 11)) % 12;
    } while (!handlers[row] || hidden(row));
    put(scene_ + selected, row);
    put(scene_ + 84, row < 8 ? adjustmentHelp : actionHelp);
    put(callback_ + 32, handlers[row]);
    advance(0);
}

void OriginalTestGame::adjust(uint32_t row, uint32_t repeated) {
    auto *settings = scene_ + edit;
    const bool forward = (repeated & 0x28) != 0;
    if (!forward && !(repeated & 4))
        return;
    if (row == 0 || row == 1 || row == 4) {
        auto *field = settings + (row == 0 ? normalRounds : row == 1 ? localRounds : continuations);
        put(field, cycle(word(field), row == 4 ? 7 : 3, forward));
    } else if (row == 5) {
        // 100D7400 only requires a set clock when turning shop close on.
        const auto value = word(settings + closeSetting);
        if (!value && !cabinet_[52])
            advance(1);
        else
            put(settings + closeSetting, cycle(value, 2, true));
    } else if (row == 6) {
        // 100D7270 preserves odd minutes going backwards, but resets to zero going forward.
        const auto value = word(settings + closeTime);
        auto next = forward ? value + 5 : value - 5;
        if (forward && int32_t(next) >= 1440)
            next = 0;
        if (!forward && int32_t(next) < 0)
            next += 1440;
        put(settings + closeTime, next);
    } else if (row == 7) {
        // 10093CF0 / 10093D10 walk the five display indices through 10065140.
        auto next = std::min(word(settings + language), 4u);
        do {
            next = cycle(next, 5, forward);
        } while (next != 0 && !(services_.region == 2 && next == 2));
        put(settings + language, next);
    }
}

void OriginalTestGame::save(bool direct) {
    // Both routes publish the new settings before the file callback. Roll them
    // back if the writer is missing or fails, before any refresh is requested.
    auto *live = cabinet_ + 4;
    const auto *settings = scene_ + edit;
    Settings previous;
    std::memcpy(previous.data(), live, previous.size());
    std::memcpy(live, settings, previous.size());
    OriginalCabinet::GameRecord record;
    std::memcpy(record.data(), cabinet_ + 20, record.size());
    try {
        saveFailed_ = !services_.save || !services_.save(record);
    } catch (...) {
        saveFailed_ = true;
    }
    if (saveFailed_) {
        std::memcpy(live, previous.data(), previous.size());
        return;
    }

    // 100D7010 checks both closing fields. Only 100D8170 also calls 100D71C0.
    const auto *before = scene_ + opening;
    if (services_.refreshClosing && (word(before + closeSetting) != word(settings + closeSetting) ||
                                     word(before + closeTime) != word(settings + closeTime)))
        services_.refreshClosing();
    if (direct && services_.languageChanged && word(before + language) != word(settings + language))
        services_.languageChanged();
}

bool OriginalTestGame::finish(bool direct) {
    // 100D8170 (SAVE AND EXIT) and 100D7DF0 (EXIT) both start at step zero.
    // EXIT inserts a comparison and a default-NO question before the write.
    const auto step = word(callback_ + 40);
    const uint32_t saved = direct ? 6 : 8, last = direct ? 7 : 10;
    if (step == last)
        return true;
    if (!direct && step == 1) {
        if (!std::memcmp(scene_ + opening, scene_ + edit, defaults_.size())) {
            advance(last);
        } else {
            put(scene_ + 84, promptHelp);
            put(scene_ + 88, 0x1025606c);
            put(scene_ + 92, 1);
            put(scene_ + 96, 1);
            advance(2);
        }
    } else if (!direct && step == 2) {
        if (!word(scene_ + 92)) {
            if (word(scene_ + 96)) {
                advance(9);
            } else {
                notice_ = Notice::saving;
                advance(3);
            }
        }
    } else if (step == (direct ? 1u : 3u)) {
        notice_ = Notice::saving;
        save(direct);
        // Publication state 5 takes the offline branch of 100DCAE0.
        advance(saved);
    } else if (step == saved || (!direct && step == 9)) {
        notice_ = step == 9 ? Notice::unchanged : Notice::saving;
        if (word(callback_ + 56) >= 120)
            advance(last);
    } else {
        throw Error("Unexpected GAME OPTIONS exit step");
    }
    return false;
}

OriginalTestDecision OriginalTestGame::update(const OriginalCabinetInput::Frame &frame,
                                              bool /*resume*/) {
    if (!scene_)
        throw Error("Inactive GAME OPTIONS update");
    // 100D7870 calls 100DCF60 first, including on resume.
    notice_ = Notice::none;
    const auto help = instructions(content_, word(scene_ + 84));
    const auto keys = buttons_.update(frame, controls_, help.mask);
    if (word(scene_ + 92)) {
        if (keys.repeated & 0x4c)
            put(scene_ + 96, !word(scene_ + 96));
        else if (keys.pressed & 0x30)
            put(scene_ + 92, 0);
    }
    put(scene_ + 52, word(scene_ + 52) + 1);

    // 1000DEC0 moves each handler address and its adjustment together,
    // then applies the pending step before the handler runs.
    auto *c = callback_;
    if (word(c + 32)) {
        std::memcpy(c + 16, c + 8, 8);
        std::memcpy(c + 8, c + 32, 8);
        std::memset(c + 32, 0, 8);
        put(c + 52, 0);
        put(c + 60, 0);
    }
    if (c[48]) {
        put(c + 40, word(c + 44));
        c[48] = 0;
        put(c + 56, 0);
        put(c + 64, 0);
    }
    const auto row = word(scene_ + selected);
    if (row >= handlers.size() || !handlers[row] || handlers[row] != word(c + 8))
        throw Error("Unknown GAME OPTIONS callback");
    bool leave = false;
    if (!word(c + 40)) {
        if (keys.repeated & 0x42)
            select(1);
        else if (keys.repeated & 1)
            select(-1);
        else if (row < 8)
            adjust(row, keys.repeated);
        else if (keys.pressed & 0x30) {
            if (row == 9)
                std::memcpy(scene_ + edit, defaults_.data(), defaults_.size());
            else
                advance(1);
        }
    } else if (row == 5) {
        notice_ = Notice::clockWarning;
        if (word(c + 56) >= 120)
            advance(0);
    } else if (row == 10 || row == 11) {
        leave = finish(row == 10);
    } else {
        throw Error("Unexpected GAME OPTIONS step");
    }
    put(c + 52, word(c + 52) + 1);
    put(c + 56, word(c + 56) + 1);
    return leave ? OriginalTestDecision{OriginalTestAction::exit} : OriginalTestDecision{};
}

void OriginalTestGame::draw(OriginalProcesses::Draw &out) const {
    if (!scene_)
        throw Error("Inactive GAME OPTIONS draw");
    constexpr uint32_t white = 0xffffffff, red = 0xffff0000, green = 0xff00ff00;
    const auto &game = content_.game;
    const auto &shared = content_.sound;
    const auto label = [&](int x, int y, uint32_t color, const std::string &text,
                           bool centered = false) {
        out.labels.push_back({x, y, color, text, centered});
    };
    // The update callback emits its notice before the 100D78C0 draw pass.
    if (notice_ == Notice::clockWarning)
        label(384, 1190, red, game.clockWarning, true);
    else if (notice_ == Notice::saving)
        label(384, 1190, red,
              saveFailed_ ? "Cannot save rb_game.xml. Settings unchanged." : shared.saving, true);
    else if (notice_ == Notice::unchanged)
        label(384, 1190, white, shared.unchanged, true);

    // Hidden rows retain their vertical space. The separator and the three
    // action rows each emit an empty value at x=460.
    for (unsigned row = 0; row < game.rows.size(); ++row) {
        if (hidden(row))
            continue;
        const int y = 70 + 18 * int(row);
        label(70, y, word(scene_ + selected) == row ? red : white, game.rows[row]);
        const auto option = [&](unsigned offset, const auto &choices) {
            const auto value = word(scene_ + edit + offset);
            const auto index = std::clamp(int32_t(value), 0, int(choices.size()) - 1);
            label(460, y, value == word(defaults_.data() + offset) ? green : red, choices[index]);
        };
        switch (row) {
        case 0:
        case 1:
            option(row == 0 ? normalRounds : localRounds, game.rounds);
            break;
        case 4:
            option(continuations, game.continuations);
            break;
        case 5:
            option(closeSetting, game.onOff);
            break;
        case 6: {
            const auto minutes = word(scene_ + edit + closeTime);
            label(460, y, minutes == word(defaults_.data() + closeTime) ? green : red,
                  closingText(int32_t(minutes)));
            break;
        }
        case 7:
            option(language, game.languages);
            break;
        default:
            label(460, y, white, "");
            break;
        }
    }
    label(384, 16, white, game.title, true);
    const auto help = instructions(content_, word(scene_ + 84));
    int y = 1218;
    for (const auto &line : help.lines) {
        label(384, y, white, line, true);
        y += 18;
    }
    if (word(scene_ + 92)) {
        const bool no = word(scene_ + 96) != 0;
        label(384, 1176, white, shared.question, true);
        label(386, 1194, white, shared.slash);
        label(355, 1194, no ? white : red, shared.yes);
        label(400, 1194, no ? red : white, shared.no);
    }
    for (unsigned i = 0; i < controls_.buttons.size(); ++i) {
        if (help.mask & (1u << i)) {
            const auto &b = controls_.buttons[i];
            out.sprites.push_back({b.sprite, b.x, b.y, 17});
        }
    }
}
} // namespace rb
