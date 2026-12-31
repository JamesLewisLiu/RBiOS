#include "rb/Binary.hpp"
#include "rb/OriginalTestGame.hpp"
#include <array>
#include <cstring>
#include <iostream>
#include <optional>
#include <string>

namespace {
using namespace rb;
using Page = OriginalTestGame;
using Settings = std::array<uint32_t, 12>;
constexpr uint32_t up = 1, down = 2, left = 4, right = 8, enter = 16, service = 32, testKey = 64;
constexpr Settings opening{0x80000001u, UINT32_MAX, 7, 6, 0, 0, 1, 2, 0, 1, 1435, 0};
static_assert(Page::id == 64 && Page::sceneSize == 232 && Page::callbackSize == 72);
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x))                                                                                  \
            throw Error("GAME OPTIONS test at " + std::to_string(__LINE__) + " failed " #x);       \
    } while (false)

uint32_t word(const uint8_t *p) {
    uint32_t value;
    std::memcpy(&value, p, sizeof(value));
    return value;
}
Settings settings(const uint8_t *p) {
    Settings values;
    std::memcpy(values.data(), p, sizeof(values));
    return values;
}

struct Rig {
    OriginalTestContent content;
    OriginalControlTable controls;
    std::array<uint8_t, OriginalCabinet::size> cabinet{};
    std::array<uint8_t, Page::sceneSize> scene{};
    std::array<uint8_t, Page::callbackSize> callback{};
    Settings initial{}, atWrite{};
    OriginalCabinet::GameRecord saved{};
    uint32_t frames = 0, writes = 0, writeStep = 0, resets = 0, atReset = 0;
    std::string effects;
    bool allow = true;
    Page::Services services;
    std::optional<Page> page;

    Rig() {
        auto &g = content.game;
        g.title = "Game";
        g.clockWarning = "Set the clock first";
        g.rows = {"Rounds", "Local rounds", "Premium", "Local premium", "Continuations", "Closing",
                  "Time",   "Language",     "",        "Factory",       "Save",          "Exit"};
        g.rounds = {"One", "Two", "Three", "Four", "Five"};
        g.continuations = {"Off", "1", "2", "3", "4", "5", "Unlimited"};
        g.onOff = {"Off", "On"};
        g.languages = {"Japanese", "English", "Korean", "Traditional", "Simplified"};
        g.masks = {15, 19};
        g.help[0] = {"Adjust"};
        g.help[1] = {"Execute"};
        auto &s = content.sound;
        s.saving = "Saving";
        s.unchanged = "Discarded";
        s.question = "Save changes?";
        s.yes = "Yes";
        s.no = "No";
        s.slash = "/";
        s.masks[4] = 28;
        s.help[4] = {"Confirm"};
        for (unsigned i = 0; i < controls.buttons.size(); ++i)
            controls.buttons[i] = {"tile", int32_t(64 * i), 700};
        services.save = [this](const OriginalCabinet::GameRecord &record) {
            ++writes;
            writeStep = word(callback.data() + 40);
            saved = record;
            atWrite = settings(cabinet.data() + 4);
            effects += "save";
            return allow;
        };
        services.refreshClosing = [this] { effects += " closing"; };
        services.languageChanged = [this] { effects += " language"; };
        services.resetContinuation = [this] {
            ++resets;
            atReset = word(cabinet.data() + 16);
        };
    }
    void close() {
        if (!page)
            return;
        page->exit();
        page.reset();
        // 100D73C0 copies the committed continuation limit before the reset callback.
        CHECK(resets == 1 && atReset == word(cabinet.data() + 48));
        CHECK(word(cabinet.data() + 16) == atReset);
    }
    void reset(uint32_t region = 2, uint32_t clockReady = 1, const Settings &values = opening) {
        close();
        frames = writes = resets = 0;
        effects.clear();
        scene.fill(0);
        callback.fill(0);
        cabinet.fill(0);
        initial = values;
        std::memcpy(cabinet.data() + 4, values.data(), sizeof(values));
        cabinet[52] = uint8_t(clockReady);
        services.region = region;
        page.emplace(content, controls, AvsArenaSpan{cabinet.data(), cabinet.size()}, services);
        page->initialize(scene.data(), callback.data());
        CHECK(settings(scene.data() + 128) == initial && working() == initial);
        CHECK(!row() && word(callback.data() + 8) == 0x100d77d0 && callback[49] == 1);
    }
    uint32_t row() const {
        return word(scene.data() + 228);
    }
    Settings working() const {
        return settings(scene.data() + 176);
    }
    void checkEffects() const {
        // 100D8170 and 100D7DF0 publish all twelve words but persist only W4..W11.
        CHECK(!resets && writes <= 1 && settings(scene.data() + 128) == initial);
        const auto values = working();
        CHECK(settings(cabinet.data() + 4) == (writes && allow ? values : initial));
        if (!writes) {
            CHECK(effects.empty());
            return;
        }
        CHECK((row() == 10 && writeStep == 1) || (row() == 11 && writeStep == 3));
        CHECK(atWrite == values && !std::memcmp(saved.data(), scene.data() + 192, saved.size()));
        CHECK(page->saveFailed() == !allow);
        std::string expected = "save";
        if (allow) {
            if (initial[9] != values[9] || initial[10] != values[10])
                expected += " closing";
            if (row() == 10 && initial[8] != values[8])
                expected += " language";
        }
        CHECK(effects == expected);
    }
    bool step(uint32_t pressed = 0, uint32_t held = 0, uint32_t repeated = 0) {
        const auto panel = [](uint32_t keys) {
            return ((keys & service) << 10) | ((keys & testKey) << 8);
        };
        OriginalCabinetInput::Frame input;
        input.cabinet = {panel(pressed), panel(held), panel(repeated)};
        input.touch = {pressed & 31, held & 31, repeated & 31};
        const auto result = page->update(input, false);
        ++frames;
        CHECK(word(scene.data() + 52) == frames);
        CHECK(!result.scene && !result.requestEventMode &&
              result.action != OriginalTestAction::enterScene);
        checkEffects();
        return result.action == OriginalTestAction::exit;
    }
    void press(uint32_t key) {
        CHECK(!step(key, key, key));
    }
    OriginalProcesses::Draw draw() const {
        OriginalProcesses::Draw frame;
        page->draw(frame);
        return frame;
    }
    BootLabel at(int x, int y) const {
        for (const auto &label : draw().labels)
            if (label.x == x && label.y == y)
                return label;
        throw Error("Missing GAME OPTIONS label");
    }
    void timed(uint32_t active, uint32_t next, const std::string &notice) {
        for (unsigned tick = 1; tick <= 121; ++tick) {
            press(down | enter);
            CHECK(word(callback.data() + 40) == active && word(callback.data() + 56) == tick);
            CHECK(callback[48] == (tick == 121));
            if (tick == 1 || tick == 121) {
                const auto frame = draw();
                CHECK(!frame.labels.empty() && frame.labels.front().text == notice);
            }
        }
        CHECK(word(callback.data() + 44) == next);
    }
    void snapshot(bool pop) const {
        const auto *c = callback.data();
        std::cout << row();
        for (int offset : {8, 32, 40, 44})
            std::cout << ' ' << word(c + offset);
        std::cout << ' ' << unsigned(c[48]) << ' ' << word(c + 52) << ' ' << word(c + 56);
        for (auto value : working())
            std::cout << ' ' << value;
        std::cout << ' ' << word(scene.data() + 92) << ' ' << word(scene.data() + 96) << ' '
                  << writes << ' ' << pop << '\n';
    }
};

// check_draw consumes little-endian words and NUL-terminated, unmodified module bytes.
void writeDraw(const OriginalProcesses::Draw &frame) {
    std::string line;
    const auto byte = [&](uint8_t b) {
        constexpr char digits[] = "0123456789abcdef";
        line += digits[b >> 4];
        line += digits[b & 15];
    };
    const auto number = [&](uint32_t n) {
        for (int i = 0; i < 4; ++i)
            byte(uint8_t(n >> (8 * i)));
    };
    const auto text = [&](const std::string &s) {
        for (auto ch : s)
            byte(uint8_t(ch));
        byte(0);
    };
    for (const auto &label : frame.labels) {
        number(label.x);
        number(label.y);
        number(label.color);
        number(label.centered);
        text(label.text);
    }
    for (const auto &sprite : frame.sprites) {
        number(sprite.x);
        number(sprite.y);
        number(sprite.level);
        text(sprite.image);
    }
    std::cout << line << '\n';
}

void compare(const Bytes &module, bool drawing) {
    Rig r;
    r.content = OriginalTestContent::read(module);
    r.controls = OriginalControlTable::read(module);
    std::string command;
    while (std::cin >> command) {
        if (command == "reset") {
            uint32_t region, clockReady;
            Settings values;
            CHECK(std::cin >> region >> clockReady);
            for (auto &value : values)
                CHECK(std::cin >> value);
            r.reset(region, clockReady, values);
            continue;
        }
        uint32_t pressed, held, repeated;
        CHECK(command == "step" && r.page && (std::cin >> pressed >> held >> repeated));
        // The verifier injects merged masks. Frame keeps only one touch direction, so
        // carry simultaneous DOWN on its TEST equivalent (0x42) outside the prompt.
        const auto navigation = [](uint32_t keys) {
            return (keys & (up | down)) == (up | down) ? (keys & ~down) | testKey : keys;
        };
        if (!r.scene[92]) {
            held = navigation(held);
            repeated = navigation(repeated);
        }
        const bool pop = r.step(pressed, held, repeated);
        if (drawing)
            writeDraw(r.draw());
        else
            r.snapshot(pop);
        if (pop)
            r.close();
    }
    r.close();
}

void navigation() {
    Rig r;
    r.reset();
    CHECK(!r.step(down, down) && !r.row() && r.draw().sprites.size() == 4);
    r.press(left);
    CHECK(r.working()[4] == 2 && r.at(460, 70).text == r.content.game.rounds[2]);
    r.press(service);
    CHECK(r.working() == opening);
    r.press(testKey | right);
    CHECK(r.row() == 1 && r.working() == opening);
    CHECK(word(r.callback.data() + 8) == 0x100d77d0 && word(r.callback.data() + 32) == 0x100d7730);
    CHECK(!r.step() && word(r.callback.data() + 8) == 0x100d7730 && r.callback[52] == 1);
    r.press(down);
    CHECK(r.row() == 4);
    r.press(left);
    CHECK(r.working()[11] == 6);
    r.press(down);
    r.press(down);
    CHECK(r.row() == 6);
    r.press(right);
    CHECK(r.working()[10] == 0 && r.at(460, 178).text.compare(0, 5, "00:00") == 0);
    r.press(left);
    CHECK(r.working()[10] == 1435);
    r.press(down);
    CHECK(r.row() == 7);
    r.press(service);
    CHECK(r.working()[8] == 2 && r.at(460, 196).text == r.content.game.languages[2]);
    r.press(down);
    CHECK(r.row() == 9 && r.draw().sprites.size() == 3);
    r.close();
    CHECK(!r.writes && r.atReset == opening[11]);

    r.reset(0, 0);
    for (auto row : {1u, 4u, 5u}) {
        r.press(down);
        CHECK(r.row() == row);
    }
    r.press(left);
    CHECK(!r.working()[9]);
    r.press(right);
    CHECK(!r.working()[9] && r.callback[44] == 1);
    r.timed(1, 0, r.content.game.clockWarning);
    r.press(down);
    CHECK(r.row() == 9 && !r.working()[9]);
    r.close();
}

void decisions() {
    Rig r;
    r.reset();
    r.press(left);
    r.press(right);
    r.press(up);
    r.press(enter);
    CHECK(!r.step() && !r.scene[92] && r.callback[44] == 10);
    CHECK(r.step() && !r.writes);

    // The same edits reach three distinct paths. Only direct save refreshes language.
    constexpr Settings factory{0, 0, 1, 3, 2, 2, 4, 4, 2, 0, 1380, 3};
    enum class Route { direct, confirm, discard };
    for (auto route : {Route::direct, Route::confirm, Route::discard}) {
        r.reset();
        for (int i = 0; i < 3; ++i)
            r.press(up);
        CHECK(r.row() == 9 && !r.step(0, service, service) && r.working() == opening);
        r.press(service);
        CHECK(r.working() == factory);
        r.press(down);
        const bool direct = route == Route::direct;
        if (!direct)
            r.press(down);
        r.press(enter);
        CHECK(!r.writes && !r.scene[92] && r.callback[44] == 1);
        if (!direct) {
            CHECK(!r.step() && r.scene[92] && r.scene[96] && r.draw().sprites.size() == 3);
            CHECK(r.at(384, 1176).text == r.content.sound.question);
            CHECK(!r.step(0, enter, enter) && r.scene[92]);
            if (route == Route::confirm) {
                r.press(testKey | enter);
                CHECK(r.scene[92] && !r.scene[96]);
            }
            r.press(service);
            CHECK(!r.scene[92] && !r.writes);
            if (route == Route::confirm)
                CHECK(r.at(384, 1190).text == r.content.sound.saving);
        }
        if (route == Route::discard) {
            r.timed(9, 10, r.content.sound.unchanged);
            CHECK(r.step() && !r.writes);
        } else {
            CHECK(!r.step() && r.writes == 1 && r.atWrite == factory);
            CHECK(r.effects == (direct ? "save closing language" : "save closing"));
            r.timed(direct ? 6 : 8, direct ? 7 : 10, r.content.sound.saving);
            CHECK(r.step() && r.writes == 1);
        }
        r.close();
        CHECK(r.atReset == (route == Route::discard ? opening[11] : factory[11]));
    }
}

void failedSave() {
    enum class Failure { declined, missing, exception };
    for (auto failure : {Failure::declined, Failure::missing, Failure::exception}) {
        Rig r;
        r.allow = false;
        if (failure == Failure::missing)
            r.services.save = {};
        if (failure == Failure::exception)
            r.services.save = [capture = r.services.save](const auto &record) -> bool {
                capture(record);
                throw Error("Read only");
            };
        r.reset();
        // Change both shop and language settings so an early refresh is observable.
        for (int i = 0; i < 3; ++i)
            r.press(up);
        r.press(enter);
        CHECK(r.working()[8] != opening[8] && r.working()[9] != opening[9]);
        r.press(down);
        r.press(enter);
        CHECK(!r.step() && r.page->saveFailed());
        CHECK(r.writes == (failure == Failure::missing ? 0u : 1u));
        CHECK(r.at(384, 1190).text.find("rb_game.xml") != std::string::npos);
        CHECK(settings(r.cabinet.data() + 4) == opening);
        r.close();
        CHECK(r.atReset == opening[11]);
    }
}
} // namespace

int main(int argc, char **argv) {
    try {
        if (argc == 3) {
            const std::string mode = argv[1];
            CHECK(mode == "--batch" || mode == "--draw");
            compare(rb::readFile(argv[2]), mode == "--draw");
            return 0;
        }
        CHECK(argc == 1);
        navigation();
        decisions();
        failedSave();
        std::cout
            << "PASS GAME OPTIONS navigation, clock warning, save, discard and exit callbacks\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
