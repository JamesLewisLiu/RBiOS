#include "rb/OriginalTestClock.hpp"
#include <cstring>
#include <iostream>

namespace {
using namespace rb;
using Page = OriginalTestClock;
using Input = OriginalCabinetInput;
using Command = OriginalCabinet::Command;
constexpr unsigned up = 1, down = 2, left = 4, right = 8, enter = 16, service = 32, testKey = 64;
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x))                                                                                  \
            throw Error("CLOCK test at " + std::to_string(__LINE__));                              \
    } while (false)

uint32_t word(const uint8_t *p) {
    uint32_t n;
    std::memcpy(&n, p, 4);
    return n;
}
void put(uint8_t *p, uint32_t n) {
    std::memcpy(p, &n, 4);
}
struct Rig {
    OriginalTestClockContent content;
    OriginalControlTable controls;
    std::array<uint8_t, OriginalCabinet::size> cabinet{};
    std::array<uint8_t, Page::sceneSize> scene{};
    std::array<uint8_t, Page::callbackSize> callback{};
    Page::Services services;
    std::optional<Page> page;
    uint64_t ms = 0;
    unsigned writes = 0, samples = 0;
    Page::Record saved{};
    std::vector<std::array<uint32_t, 3>> books;

    Rig() {
        content.title = "Clock";
        content.notSet = "Not set";
        content.rows = {"Set", "", "", "Save", "Exit"};
        content.masks = {15, 15, 19, 28};
        content.weekdays = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
        content.question = "Save?";
        content.saving = "Saving";
        content.unchanged = "Discarded";
        content.yes = "Yes";
        content.no = "No";
        for (unsigned i = 0; i < 5; ++i)
            controls.buttons[i] = {"tile", int(64 * i), 700};
        services.milliseconds = [&] {
            ++samples;
            return ms;
        };
        services.save = [&](const Page::Record &record) {
            saved = record;
            ++writes;
            return true;
        };
        services.bookkeeping = [&](Command c, uint32_t a, uint32_t b) {
            books.push_back({uint32_t(c), a, b});
        };
    }
    void reset(int32_t offset = 0, uint32_t flags = 0) {
        page.reset();
        writes = samples = 0;
        books.clear();
        scene.fill(0);
        callback.fill(0);
        cabinet.fill(0xcc);
        put(cabinet.data() + 52, flags);
        put(cabinet.data() + 56, uint32_t(offset));
        put(scene.data() + 128, 0x1234);
        put(callback.data(), 0x5678);
        page.emplace(content, controls, AvsArenaSpan{cabinet.data(), cabinet.size()}, services);
        page->initialize(scene.data(), callback.data());
        CHECK(word(scene.data() + 128) == 0x1234 && word(callback.data()) == 0x5678);
        CHECK(!std::memcmp(scene.data() + 140, cabinet.data() + 52, 8));
        CHECK(!std::memcmp(scene.data() + 148, cabinet.data() + 52, 8));
        CHECK(callback[49] == 1 && word(callback.data() + 8) == 0x100da940);
    }
    int32_t offset() const {
        return int32_t(word(scene.data() + 152));
    }
    bool update(const Input::Frame &frame = {}) {
        const auto result = page->update(frame, false);
        CHECK(result.action != OriginalTestAction::enterScene && !result.scene &&
              !result.requestEventMode);
        return result.action == OriginalTestAction::exit;
    }
    bool step(unsigned pressed, unsigned held, unsigned repeated) {
        const auto panel = [](unsigned k) { return ((k & 32) << 10) | ((k & 64) << 8); };
        Input::Frame frame;
        frame.cabinet = {panel(pressed), panel(held), panel(repeated)};
        frame.touch = {pressed & 31, held & 31, repeated & 31};
        return update(frame);
    }
    void press(unsigned key) {
        CHECK(!step(key, key, key));
    }
    OriginalProcesses::Draw draw() const {
        OriginalProcesses::Draw d;
        page->draw(d);
        return d;
    }
    BootLabel at(int x, int y) const {
        for (const auto &label : draw().labels)
            if (label.x == x && label.y == y)
                return label;
        throw Error("Missing CLOCK label");
    }
    void prompt() {
        press(left);
        press(up);
        press(right);
        press(up);
        press(enter);
        CHECK(!scene[92] && callback[48] && !writes);
        CHECK(!update() && scene[92] && scene[96] && draw().sprites.size() == 3);
        CHECK(at(400, 1194).color == 0xffff0000u);
    }
    void timedReturn() {
        for (unsigned i = 0; i <= 120; ++i) {
            CHECK(!update() && word(callback.data() + 56) == i + 1);
            CHECK(bool(callback[48]) == (i == 120));
        }
        CHECK(update());
    }
};

void clockFields() {
    Rig r;
    r.reset(32400);
    CHECK(r.at(460, 70).text == "09" && r.at(610, 70).text == r.content.notSet);
    CHECK(r.at(460, 88).text == "1970-01-01(Thu)");
    r.reset();
    r.ms = 951782399999ull;
    CHECK(r.at(520, 70).text == "59" && r.at(460, 88).text == "2000-02-28(Mon)");
    ++r.ms;
    CHECK(r.at(460, 88).text == "2000-02-29(Tue)");
    r.ms = 4107542400000ull;
    CHECK(r.at(460, 88).text == "2100-02-29(Mon)");
    r.ms = 1000ull * (uint64_t(UINT32_MAX) + 1);
    CHECK(r.at(460, 88).text == "1970-01-01(Thu)");
    r.press(left);
    CHECK(r.scene[136] == 3 && r.at(520, 70).color == 0xffff0000u);
    r.press(down);
    CHECK(r.offset() == 59);
    r.press(service);
    CHECK(r.offset() == 0);
    r.press(left);
    r.press(down);
    CHECK(r.offset() == 3540);
    r.press(up);
    CHECK(r.offset() == 0);
    r.reset(39600);
    r.press(right);
    r.press(up);
    CHECK(r.offset() == 43200);
    r.press(up);
    CHECK(r.offset() == -39600);
    r.press(down);
    CHECK(r.offset() == -43200);
    r.press(down);
    CHECK(r.offset() == 39600);
    r.press(right | testKey);
    CHECK(r.scene[136] == 2 && !r.scene[132]);
    r.press(testKey);
    r.press(testKey);
    CHECK(!r.scene[136] && r.scene[132] == 3 && r.draw().sprites.size() == 3);
    r.press(down | service);
    CHECK(r.scene[132] == 4 && !r.callback[48]);
    r.press(testKey);
    CHECK(!r.scene[132] && r.draw().sprites.size() == 4);
}

void contactsAndPanel() {
    Rig r;
    r.reset();
    Input input;
    CabinetControls::Sample s;
    auto &contact = s.contacts[0];
    contact = {0, true, true, false, 4 * 64 + 32, 732};
    CHECK(!r.update(input.advance(s)) && !r.callback[48]); // ENTER is disabled.
    contact.x = 3 * 64 + 32;
    CHECK(!r.update(input.advance(s)) && r.scene[136] == 1);
    contact.pressed = false;
    for (int i = 0; i < 23; ++i)
        CHECK(!r.update(input.advance(s)) && r.scene[136] == 1);
    CHECK(!r.update(input.advance(s)) && r.scene[136] == 2);
    contact = {};
    s.keys = 1u << unsigned(CabinetControls::Key::service);
    CHECK(!r.update(input.advance(s)) && r.offset() == 60);
    for (int i = 0; i < 17; ++i)
        CHECK(!r.update(input.advance(s)) && r.offset() == 60);
    CHECK(!r.update(input.advance(s)) && r.offset() == 120);
    s.keys = 1u << unsigned(CabinetControls::Key::test);
    CHECK(!r.update(input.advance(s)) && r.scene[136] == 3);
    r.page->exit();
    r.page->exit();
    CHECK(!r.writes && word(r.cabinet.data() + 56) == 0 && word(r.scene.data() + 128) == 0x1234);
}

void decisions() {
    Rig r;
    r.reset();
    r.press(up);
    r.press(enter);
    CHECK(!r.update() && !r.scene[92] && r.update() && !r.writes);
    r.reset();
    r.prompt();
    r.press(service);
    CHECK(!r.scene[92] && r.callback[44] == 4);
    r.timedReturn();
    CHECK(!r.writes && r.books.empty() && !r.cabinet[52] && !word(r.cabinet.data() + 56));
    r.reset(-3600, 0x56341200);
    r.prompt();
    r.press(testKey);
    CHECK(!r.scene[96] && r.at(355, 1194).color == 0xffff0000u);
    r.press(enter);
    CHECK(!r.writes && r.at(384, 1190).text == r.content.saving);
    CHECK(!r.update() && r.writes == 1 && !r.page->saveFailed());
    CHECK(word(r.saved.data()) == 0x56341201 && int32_t(word(r.saved.data() + 4)) == -3599);
    CHECK(!std::memcmp(r.saved.data(), r.cabinet.data() + 52, 8));
    CHECK(r.cabinet[51] == 0xcc && r.cabinet[60] == 0xcc && !r.scene[140] && r.scene[148]);
    CHECK(r.books.size() == 2 && r.books[0][0] == uint32_t(Command::calendar) &&
          r.books[0][1] == 1 && r.books[1][0] == uint32_t(Command::offsetSeconds) &&
          int32_t(r.books[1][1]) == -3599);
    r.timedReturn();
    CHECK(r.writes == 1);
    r.reset();
    r.press(down);
    CHECK(!r.step(0, service, service) && !r.callback[48]); // Only a fresh edge executes.
    r.press(service);
    CHECK(!r.update() && !r.writes && r.at(384, 1190).text == r.content.saving);
    CHECK(!r.update() && r.writes == 1 && r.cabinet[52] == 1);
    r.timedReturn();
    CHECK(r.writes == 1);
    r.reset();
    r.press(down);
    r.press(enter);
    CHECK(!r.update());
    r.page->exit();
    CHECK(!r.writes && !r.cabinet[52]);
}

void unavailable() {
    for (int i = 0; i < 5; ++i) {
        Rig r;
        r.reset();
        if (!i)
            r.services.save = {};
        else if (i == 1)
            r.services.save = [](const auto &) { return false; };
        else if (i == 2)
            r.services.save = [](const auto &) -> bool { throw Error("Read only"); };
        else {
            if (i == 3)
                r.services.milliseconds = {};
            else
                r.services.milliseconds = []() -> uint64_t { throw Error("Clock offline"); };
            r.press(right);
            r.press(service);
            CHECK(!r.offset() && r.at(460, 70).text == "CLOCK UNAVAILABLE");
            r.press(left);
        }
        r.press(down);
        r.press(enter);
        CHECK(!r.update() && !r.update() && r.page->saveFailed());
        CHECK(r.at(384, 1190).text.find("rb_clock.xml") != std::string::npos);
        r.timedReturn();
        CHECK(r.books.empty() && !r.writes && !r.cabinet[52] && !r.scene[148]);
    }
    Rig r;
    r.reset();
    r.services.bookkeeping = [](Command, uint32_t, uint32_t) { throw Error("Stopped"); };
    r.press(down);
    r.press(enter);
    CHECK(!r.update() && !r.update() && !r.page->saveFailed());
    CHECK(r.at(384, 1190).text.find("Bookkeeping") != std::string::npos);
    r.timedReturn();
    CHECK(r.cabinet[52] && r.writes == 1);
}

// Stream the native state and draw calls to the optional isolated x86 comparison.
void compare(const Bytes &module) {
    Rig r;
    r.content = Page::read(module);
    r.controls = OriginalControlTable::read(module);
    char command;
    while (std::cin >> command) {
        if (command == 'R') {
            int32_t offset;
            uint32_t flags;
            CHECK(std::cin >> offset >> flags);
            r.reset(offset, flags);
            continue;
        }
        unsigned p, h, repeat;
        CHECK(command == 'F' && r.page && (std::cin >> r.ms >> p >> h >> repeat));
        const bool done = r.step(p, h, repeat);
        const auto draw = r.draw();
        if (r.writes) {
            CHECK(r.writes == 1 && !std::memcmp(r.saved.data(), r.cabinet.data() + 52, 8));
            CHECK(r.books.size() == 2 && r.books[0][0] == 0 && r.books[0][1] == 1 &&
                  r.books[1][0] == 1 && r.books[1][1] == word(r.saved.data() + 4));
        }
        std::cout << done << ' ' << r.writes << ' ' << r.books.size() << ' ' << r.samples;
        for (int offset : {52, 92, 96, 132, 136, 140, 144, 148, 152})
            std::cout << ' ' << word(r.scene.data() + offset);
        for (int offset : {8, 16, 32, 40, 44, 52, 56})
            std::cout << ' ' << word(r.callback.data() + offset);
        std::cout << ' ' << unsigned(r.callback[48]) << ' ' << word(r.cabinet.data() + 52) << ' '
                  << word(r.cabinet.data() + 56);
        for (const auto &label : draw.labels)
            std::cout << "|" << label.x << ' ' << label.y << ' ' << label.color << ' '
                      << label.centered << ' ' << label.text;
        for (const auto &sprite : draw.sprites)
            std::cout << "|" << sprite.x << ' ' << sprite.y << ' ' << sprite.level << ' '
                      << sprite.image;
        std::cout << '\n';
    }
}
} // namespace

int main(int argc, char **argv) {
    try {
        if (argc == 3 && std::string(argv[1]) == "--batch")
            compare(rb::readFile(argv[2]));
        else {
            CHECK(argc == 1);
            clockFields();
            contactsAndPanel();
            decisions();
            unavailable();
            std::cout << "PASS CLOCK fields, panel, touch, save, discard and timed return\n";
        }
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
