#include "rb/Assets.hpp"
#include "rb/OriginalTestBookkeeping.hpp"
#include <cstring>
#include <iostream>
#include <optional>

namespace {
using namespace rb;
using Page = OriginalTestBookkeeping;
using Command = Ea3BookkeepingData::Command;
using Reply = Ea3BookkeepingData::Reply;
using Draw = OriginalProcesses::Draw;
using Frame = OriginalCabinetInput::Frame;
constexpr unsigned up = 1, down = 2, left = 4, right = 8, enter = 16, service = 32, testKey = 64;
constexpr uint32_t owner = 0x7005000, red = 0xffff0000, green = 0xff00ff00;
static_assert(Page::id == 51 && Page::factory == 0x10002910 && Page::tag == 0x10290c6c);
static_assert(Page::sceneSize == 720);

void check(bool ok, int line) {
    if (!ok)
        throw Error("BOOKKEEPING test at line " + std::to_string(line));
}
#define CHECK(x) check(bool(x), __LINE__)
template <class F> void rejects(F f) {
    try {
        f();
    } catch (const Error &) {
        return;
    }
    throw Error("Expected BOOKKEEPING rejection");
}

Frame input(unsigned pressed, unsigned held, unsigned repeated, unsigned contact = 0) {
    const auto panel = [](unsigned mask) {
        return ((mask & service) << 10) | ((mask & testKey) << 8);
    };
    Frame f;
    f.cabinet = {panel(pressed), panel(held), panel(repeated)};
    f.touch = {pressed & 31, held & 31, repeated & 31};
    f.contacts.back() = {14, bool(contact & 1), bool(contact & 2), bool(contact & 4), 0, 0};
    return f;
}

const BootLabel &at(const Draw &draw, int x, int y) {
    for (const auto &label : draw.labels)
        if (label.x == x && label.y == y)
            return label;
    throw Error("Missing BOOKKEEPING label at " + std::to_string(x) + "," + std::to_string(y));
}

struct Rig {
    OriginalTestBookkeepingContent content;
    OriginalControlTable controls;
    std::array<uint8_t, Page::sceneSize> scene{};
    std::array<uint8_t, OriginalCabinet::size> cabinet{}, initial{};
    Page::Services services;
    std::optional<Page> page;
    uint32_t enabled = 0, timer = 0;
    uint64_t now = 0, elapsed = 0;
    std::array<uint32_t, 4> times{}, variables{};
    std::array<std::array<uint32_t, 2>, 4> totals{};
    std::array<std::vector<uint32_t>, 4> series;
    std::vector<std::string> events;
    bool invalid = false, popped = false;

    Rig() {
        content.title = "BOOKKEEPING";
        content.menu = "MENU";
        content.on = "ON";
        content.off = "OFF";
        content.clear = "Clear";
        content.clearQuestion = "Clear all data?";
        content.sure = "Sure?";
        content.clockWarning = "Set the clock";
        content.question = "Save?";
        content.unchanged = "NO MODIFICATION";
        content.yes = "YES";
        content.no = "NO";
        content.slash = "/";
        content.dash = "-";
        content.help[0] = {"Change page", "Exit"};
        content.masks = {28, 15, 19, 28, 28, 16};
        content.pages = {"Days", "Weeks", "Weekdays", "Hours", "Summary"};
        content.rows = {"BOOKKEEPING", "CLEAR ALL DATA", "", "SAVE AND EXIT", "EXIT"};
        content.days = {"Today", "Mean", "Sum", "Yesterday", "-2", "-3", "-4", "-5", "-6", "-7"};
        content.summary = {"Active", "Play", "Average", "Longest", "Shortest", "Count", "Free"};
        content.dateDays = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
        for (unsigned i = 0; i < controls.buttons.size(); ++i)
            controls.buttons[i] = {"button", int(64 * i), 700};
        constexpr unsigned lengths[] = {8, 53, 7, 24};
        for (unsigned i = 0; i < series.size(); ++i)
            series[i].resize(lengths[i], UINT32_MAX);
        services.command = [&](Command cmd, uint32_t a, uint32_t b) -> Reply {
            record("Q", cmd, a, b);
            switch (cmd) {
            case Command::enabled:
                return {enabled, 0, {}};
            case Command::series:
                return {0, 0, series.at(b)};
            case Command::summary:
                return {0, 0, {totals.at(b)[0], totals.at(b)[1]}};
            case Command::time:
                return {times.at(a), 0, {}};
            case Command::variableSum:
                for (unsigned i = 0; i < variables.size(); ++i)
                    if (a == (1u << i))
                        return {variables[i], 0, {}};
                break;
            default:
                break;
            }
            // Keep the failure observable even if the scene catches a service error.
            invalid = true;
            throw Error("Unexpected bookkeeping query");
        };
        services.milliseconds = [&] {
            events.emplace_back("T 0");
            return now;
        };
        services.timer = &timer;
        services.activeMilliseconds = [&] {
            events.emplace_back("T 1");
            return elapsed;
        };
    }
    void record(const std::string &kind, Command cmd, uint32_t a, uint32_t b) {
        events.push_back(kind + " " + std::to_string(uint32_t(cmd)) + " " + std::to_string(a) +
                         " " + std::to_string(b));
    }
    uint32_t word(size_t offset) const {
        uint32_t value;
        std::memcpy(&value, scene.data() + offset, 4);
        return value;
    }
    void intact() const {
        CHECK(!invalid && cabinet == initial);
        CHECK(word(128) == owner && word(200) == owner);
    }
    void reset(uint32_t on, uint8_t clock = 1, int32_t offset = 0, bool writable = false) {
        if (page)
            page->exit();
        popped = false;
        timer = 0;
        elapsed = 0;
        enabled = on;
        events.clear();
        scene.fill(0);
        for (int link : {128, 200})
            std::memcpy(scene.data() + link, &owner, 4);
        cabinet.fill(0xa5);
        cabinet[52] = clock;
        cabinet[53] = cabinet[54] = cabinet[55] = 0;
        std::memcpy(cabinet.data() + 56, &offset, 4);
        initial = cabinet;
        services.fixtureWrite = {};
        if (writable)
            services.fixtureWrite = [&](Command cmd, uint32_t a, uint32_t b) {
                record("W", cmd, a, b);
                if (cmd == Command::setVariable)
                    variables.at(a) = b;
                return true; // The fixture has no backing store.
            };
        page.emplace(content, controls, AvsArenaSpan{cabinet.data(), cabinet.size()}, services);
        page->initialize(scene.data());
        intact();
        CHECK(events.size() == 1 && events.front() == "Q 3 0 0");
        CHECK(word(136) == (on ? 0x100dc210u : 0x100dbd90u));
        CHECK(word(208) == (on ? 0x100db840u : 0x100dbbc0u));
        CHECK(scene[716] == bool(on) && scene[717] == clock);
    }
    bool update(const Frame &f = {}, bool resume = false) {
        CHECK(!popped);
        const auto tick = word(52);
        const auto decision = page->update(f, resume);
        CHECK(word(52) == tick + 1 && !decision.scene && !decision.requestEventMode);
        CHECK(decision.action == OriginalTestAction::none ||
              decision.action == OriginalTestAction::exit);
        intact();
        popped = decision.action == OriginalTestAction::exit;
        return popped;
    }
    void press(unsigned key) {
        CHECK(!update(input(key, key, key)));
    }
    Draw draw() {
        Draw d;
        page->draw(d);
        intact();
        return d;
    }
};

void display() {
    Rig r;
    r.series[0][0] = 42;
    r.series[0][7] = 123456;
    r.totals[0] = {805, 115};
    r.series[1][0] = 300;
    r.series[1][1] = 301;
    r.series[1][52] = 352;
    r.reset(1, 1, 1);
    r.press(0);
    CHECK(r.word(180) == 1 && !r.word(252));
    const auto first = r.draw();
    CHECK(first.sprites.size() == 3 && at(first, 384, 34).text == "Days");
    CHECK(at(first, 490, 70).text == "   42" && at(first, 490, 70).rightAligned);
    CHECK(at(first, 490, 88).text == "  115" && at(first, 490, 106).text == "  805");
    CHECK(at(first, 490, 142).text == "-" && at(first, 490, 142).color == red);
    CHECK(at(first, 490, 250).text == "123456");
    CHECK((r.events == std::vector<std::string>{"Q 3 0 0", "Q 6 0 0", "Q 8 0 0"}));
    r.series[0][0] = 99;
    r.events.clear();
    r.press(right);
    // 100DC210 changes the heading. The old draw stages +224 at +232,
    // and only the following 1000DEC0 switches the body and samples the bank.
    CHECK(r.word(712) == 1 && r.word(224) == 0x100db700 && !r.word(232));
    const auto mixed = r.draw();
    CHECK(at(mixed, 384, 34).text == "Weeks" && at(mixed, 490, 70).text == "   42");
    CHECK(!r.word(224) && r.word(232) == 0x100db700 && r.scene[248] && r.events.empty());
    const auto weeks = r.draw();
    CHECK(r.word(208) == 0x100db700 && r.word(216) == 0x100db840 && r.word(256) == 1);
    CHECK(at(weeks, 242, 70).text == "-01:" && at(weeks, 313, 70).text == "  301");
    CHECK(at(weeks, 455, 520).text == "-52:" && at(weeks, 526, 520).text == "  352");
    CHECK((r.events == std::vector<std::string>{"Q 6 0 1", "Q 8 0 1"}));
    r.press(left);
    r.draw();
    CHECK(at(r.draw(), 490, 70).text == "   99");

    r.times = {0, 3671, 59, 3662};
    r.variables = {3, 2, 90061, 7};
    r.now = 951782398999ull;
    r.elapsed = 42765;
    r.press(left);
    r.draw();
    const auto summary = r.draw();
    CHECK(at(summary, 526, 70).text == "  25H01M01S" && at(summary, 526, 124).text == "12M14S");
    CHECK(at(summary, 526, 142).text == "61M02S" && at(summary, 526, 160).text == "00M59S");
    CHECK(at(summary, 526, 196).text == "    5" && at(summary, 526, 214).text == "    7");
    CHECK(at(summary, 526, 250).text == "23:59:59");
    ++r.now;
    CHECK(at(r.draw(), 526, 268).text == "2000-02-29(Tue)");
    // In read-only mode the displayed elapsed time advances locally. Neither
    // the borrowed timer nor the active-time variable can be updated.
    r.elapsed = 48999;
    CHECK(at(r.draw(), 526, 70).text == "  25H01M07S");
    CHECK(!r.timer && r.variables[2] == 90061);
    r.timer = 40;
    CHECK(at(r.draw(), 526, 70).text == "  25H01M09S");
    CHECK(r.timer == 40 && r.variables[2] == 90061);
    CHECK(r.update(input(service, service, service)));
    r.page->exit();
    r.intact();
}

void menus() {
    Rig r;
    r.reset(0);
    r.press(up); // The initial 10367588 mask excludes UP.
    const auto menu = r.draw();
    CHECK(menu.sprites.size() == 4 && at(menu, 384, 34).text == "MENU");
    CHECK(at(menu, 460, 70).text == "OFF" && at(menu, 460, 70).color == green);
    r.press(enter);
    CHECK(!r.scene[716]);
    Frame touch;
    touch.contacts[0] = {0, true, true, true, 224, 732};
    CHECK(!r.update(touch) && !r.scene[716]);
    touch.contacts[0].claimed = false;
    CHECK(!r.update(touch) && r.scene[716]);
    r.press(left);
    CHECK(!r.scene[716]);
    r.press(down);
    CHECK(r.word(708) == 1 && r.draw().sprites.size() == 3);
    CHECK(!r.update(input(0, testKey, testKey)) && r.word(708) == 3);
    r.press(up);
    CHECK(r.word(708) == 1);
    r.press(up);
    r.press(up);
    CHECK(r.word(708) == 4);
    r.press(enter);
    CHECK(r.word(172) == 5 && r.update());

    r.reset(1);
    CHECK(!r.update(input(service, service | testKey, service), true));
    CHECK(r.word(160) == 0x100dbd90 && r.word(224) == 0x100dbbc0);
    r.draw();
    r.press(0);
    CHECK(at(r.draw(), 460, 70).color == red);
    r.press(up);
    r.press(service);
    r.press(0);
    CHECK(r.word(168) == 5 && r.word(160) == 0x100dc210);
    r.draw();
    r.press(0);
    CHECK(r.word(180) == 1 && at(r.draw(), 384, 34).text == "Days");
    CHECK(r.update(input(enter, enter, enter)));

    r.reset(0, 0);
    r.press(right);
    CHECK(!r.scene[716] && r.word(172) == 3);
    CHECK(!r.update(input(0, 0, 0, 7)) && !r.scene[176]);
    CHECK(at(r.draw(), 384, 1190).text == r.content.clockWarning);
    CHECK(!r.update(input(0, 0, 0, 3)) && r.scene[176]);
    r.press(0);
    CHECK(!r.word(168) && !r.scene[716]);
}

void readOnly() {
    Rig r;
    r.reset(0);
    for (auto key : {right, up, enter, 0u})
        r.press(key);
    CHECK(r.word(92) == 1 && r.word(96) == 1);
    CHECK(at(r.draw(), 400, 1194).color == red);
    r.press(service); // Discard the staged change.
    CHECK(!r.scene[716] && r.word(172) == 2);
    for (unsigned i = 1; i <= 120; ++i)
        CHECK(!r.update() && r.word(184) == i);
    CHECK(at(r.draw(), 384, 1190).text == r.content.unchanged);
    CHECK(r.update() && r.word(184) == 121);
    CHECK((r.events == std::vector<std::string>{"Q 3 0 0", "Q 3 0 0", "Q 3 0 0"}));

    // No writer is installed on the normal service path, even after confirmation.
    r.reset(0);
    for (auto key : {right, down, down, enter, 0u})
        r.press(key);
    CHECK(!r.scene[716] && r.events.size() == 2);
    CHECK(at(r.draw(), 384, 1190).text.find("READ ONLY") != std::string::npos);
    r.reset(0);
    for (auto key : {0u, down, enter}) {
        r.press(key);
        r.draw();
    }
    for (const auto &question : {r.content.clearQuestion, r.content.sure}) {
        r.press(0);
        CHECK(at(r.draw(), 384, 1176).text == question);
        r.press(right);
        r.press(enter);
    }
    r.press(0);
    CHECK(at(r.draw(), 384, 1190).text.find("READ ONLY") != std::string::npos);
    for (int i = 0; i < 120; ++i)
        r.press(0);
    CHECK(r.events.size() == 1 && r.word(160) == 0x100dbd90);
    r.draw();
    r.press(0);
    CHECK(at(r.draw(), 384, 34).text == "MENU" && !r.word(708));

    r.reset(1);
    r.series[0].pop_back();
    r.press(0);
    CHECK(at(r.draw(), 384, 70).text.find("UNAVAILABLE") != std::string::npos);
    r.press(left);
    r.draw();
    r.services.milliseconds = {};
    CHECK(at(r.draw(), 526, 250).text.find("UNAVAILABLE") != std::string::npos);
    r.page->exit();
    r.page->exit();
    r.intact();
    rejects([&] { r.draw(); });
    rejects([&] { r.update(); });
    rejects([&] { r.page->initialize(nullptr); });
}

// R loads synthetic replies. U and D are independent so repeated or skipped
// draws cannot be hidden by a one-update-per-draw test harness.
void batch(Rig &r) {
    char op;
    while (std::cin >> op) {
        r.events.clear();
        Draw draw;
        if (op == 'R') {
            unsigned on, clock;
            int32_t offset;
            bool writable;
            CHECK(std::cin >> on >> clock >> offset >> r.services.region >> writable);
            for (auto &v : r.times)
                CHECK(std::cin >> v);
            for (auto &v : r.variables)
                CHECK(std::cin >> v);
            for (size_t i = 0; i < r.series.size(); ++i) {
                CHECK(std::cin >> r.totals[i][0] >> r.totals[i][1]);
                for (auto &v : r.series[i])
                    CHECK(std::cin >> v);
            }
            r.reset(on, uint8_t(clock), offset, writable);
        } else if (op == 'U') {
            unsigned pressed, held, repeated, contact;
            bool resume;
            CHECK(r.page);
            CHECK(std::cin >> pressed >> held >> repeated >> contact >> resume);
            r.update(input(pressed, held, repeated, contact), resume);
        } else if (op == 'D') {
            CHECK(r.page && (std::cin >> r.now >> r.elapsed));
            draw = r.draw();
        } else {
            CHECK(op == 'X' && r.page);
            r.page->exit();
            r.intact();
        }
        std::cout << r.popped << ' ' << r.timer;
        for (unsigned offset : {52, 72, 76, 84, 88, 92, 96, 100, 104})
            std::cout << ' ' << r.word(offset);
        for (unsigned base : {128, 200})
            for (unsigned offset : {8, 16, 24, 32, 40, 44, 48, 52, 56})
                std::cout << ' ' << r.word(base + offset);
        for (unsigned offset : {708, 712, 716})
            std::cout << ' ' << r.word(offset);
        if (op == 'D')
            for (unsigned offset = 272; offset < 708; offset += 4)
                std::cout << ' ' << r.word(offset);
        for (const auto &event : r.events)
            std::cout << '|' << event;
        for (const auto &line : draw.labels) {
            CHECK(line.style == 2 && !(line.centered && line.rightAligned));
            const int align = line.rightAligned ? 2 : line.centered ? 1 : 0;
            std::cout << '|' << line.x << ' ' << line.y << ' ' << line.color << ' ' << align << ' '
                      << line.text;
        }
        for (const auto &sprite : draw.sprites)
            std::cout << '|' << sprite.x << ' ' << sprite.y << ' ' << sprite.level << ' '
                      << sprite.image;
        std::cout << '\n';
    }
    CHECK(std::cin.eof());
}

void reference(Bytes module, bool compare) {
    Rig r;
    r.content = Page::read(module);
    r.controls = OriginalControlTable::read(module);
    CHECK(r.content.title == "BOOKKEEPING" && r.content.rows[2].empty());
    CHECK(r.content.pages[4] == "PLAY DATA SUMMARY" && r.content.weekdays[0] == "MONDAY");
    for (uint32_t rva : {0x3720f8, 0x37211c, 0x372160, 0x367588, 0x367604}) {
        auto &byte = module.at(gameTableOffset(module, rva, 1));
        byte ^= 1;
        rejects([&] { Page::read(module); });
        byte ^= 1;
    }
    if (compare)
        batch(r);
}
} // namespace

int main(int argc, char **argv) {
    try {
        if (argc == 3) {
            const std::string mode = argv[1];
            CHECK(mode == "--reference" || mode == "--batch");
            reference(rb::readFile(argv[2]), mode == "--batch");
            if (mode == "--batch")
                return 0;
        } else
            CHECK(argc == 1);
        rejects([] { Page::read({}); });
        display();
        menus();
        readOnly();
        std::cout << "PASS BOOKKEEPING pages, counters, controls, callbacks and return\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
