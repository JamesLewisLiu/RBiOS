#include "rb/OriginalTestNetwork.hpp"
#include <algorithm>
#include <cstring>
#include <iostream>

namespace {
using namespace rb;
using Page = OriginalTestNetwork;
using Frame = OriginalCabinetInput::Frame;
constexpr unsigned up = 1, down = 2, left = 4, right = 8, enter = 16, service = 32, testKey = 64;
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x))                                                                                  \
            throw Error("NETWORK OPTIONS test at " + std::to_string(__LINE__));                    \
    } while (false)

uint32_t word(const uint8_t *p) {
    uint32_t n;
    std::memcpy(&n, p, 4);
    return n;
}

struct Rig {
    OriginalTestNetworkContent content;
    OriginalControlTable controls;
    std::array<uint8_t, OriginalCabinet::size> cabinet{};
    std::array<uint8_t, Page::sceneSize> scene{};
    std::array<uint8_t, Page::callbackSize> callback{};
    Page::Services services;
    std::array<char, 25> name{};
    unsigned writes = 0;
    Page::Record saved{};
    std::unique_ptr<Page> page;
    Rig() {
        content.title = "Network";
        content.resumed = "Resumed";
        content.mask = 19;
        content.promptMask = 28;
        content.values = {"OFF", "ON"};
        content.unset = "Unset";
        content.areas[0] = "No area";
        content.areas[54] = "Last area";
        content.question = "Save?";
        content.saving = "Saving";
        content.unchanged = "Unchanged";
        content.reboot = "Reboot";
        content.rows[1] = {50, "Shop"};
        content.rows[2] = {INT32_MIN, "Area", 2};
        content.rows[3] = {49, "Check"};
        content.rows[4] = {INT32_MIN, "", 4};
        for (unsigned i = 0; i < 5; ++i)
            controls.buttons[i] = {std::to_string(i), int32_t(i * 64), 800};
        services.save = [&](const Page::Record &record) {
            ++writes;
            saved = record;
            return !std::memcmp(cabinet.data() + 248, scene.data() + 128, 32);
        };
    }
    void reset(uint32_t setting = 3, uint32_t enabled = 1) {
        scene.fill(0);
        callback.fill(0);
        scene[192] = 17;
        callback[0] = 11;
        cabinet.fill(0);
        std::memcpy(cabinet.data() + 248, &enabled, 4);
        std::memcpy(cabinet.data() + 252, "ARCADE", 6);
        cabinet[277] = 0xaa;
        cabinet[279] = 0xbb;
        writes = 0;
        services.regionSetting = setting;
        page = std::make_unique<Page>(content, controls,
                                      AvsArenaSpan{cabinet.data(), cabinet.size()}, services);
        page->initialize(scene.data(), callback.data());
        CHECK(scene[192] == 17 && callback[0] == 11 && callback[49] == 1);
        CHECK(word(callback.data() + 8) == 0x100d3da0);
        CHECK(!std::memcmp(scene.data() + 128, cabinet.data() + 248, 32));
        CHECK(!std::memcmp(scene.data() + 160, cabinet.data() + 248, 32));
    }
    int update(const Frame &frame, bool resume = false) {
        const auto result = page->update(frame, resume);
        CHECK(!result.requestEventMode);
        if (result.action == OriginalTestAction::enterScene)
            return result.scene;
        return result.action == OriginalTestAction::exit ? -1 : 0;
    }
    int step(unsigned pressed = 0, unsigned repeated = 0, bool resume = false) {
        const auto physical = [](unsigned keys) {
            return ((keys & service) << 10) | ((keys & testKey) << 8);
        };
        Frame frame;
        frame.cabinet = {physical(pressed), physical(pressed | repeated), physical(repeated)};
        frame.touch = {pressed & 31, (pressed | repeated) & 31, repeated & 31};
        return update(frame, resume);
    }
    void tap(unsigned key) {
        CHECK(!step(key, key));
    }
    OriginalProcesses::Draw draw() const {
        OriginalProcesses::Draw out;
        page->draw(out);
        return out;
    }
    bool shows(const std::string &text) const {
        const auto out = draw();
        return std::any_of(out.labels.begin(), out.labels.end(),
                           [&](const auto &label) { return label.text == text; });
    }
    void timed(unsigned step, unsigned next) {
        for (unsigned ticks = 0; ticks <= 120; ++ticks) {
            tap(down);
            CHECK(callback[40] == step && callback[56] == ticks + 1);
            CHECK(bool(callback[48]) == (ticks == 120));
        }
        CHECK(callback[44] == next);
    }
};

void navigation() {
    Rig r;
    r.reset();
    CHECK(r.draw().sprites.size() == 3 && r.shows("ARCADE") && r.shows("No area"));
    r.services.area = [] { return 54; };
    CHECK(r.shows("Last area"));
    r.services.area = [] { return 55; };
    CHECK(r.shows("No area"));
    r.services.area = []() -> uint32_t { throw Error("Unavailable"); };
    CHECK(r.shows("No area"));
    r.services.area = {};
    for (unsigned row : {1, 3, 5, 6, 7, 0}) {
        r.tap(down);
        CHECK(r.scene[196] == row);
    }
    r.tap(enter);
    CHECK(!r.scene[160] && r.shows("OFF") && !r.shows("Shop") && !r.shows("Area"));
    CHECK(!r.step(0, service) && !r.scene[160]);
    CHECK(!r.step(0, up | testKey) && r.scene[196] == 3);
    r.tap(up);
    CHECK(!r.scene[196] && r.cabinet[248] == 1);
    for (unsigned setting : {0, 1, 2}) {
        r.reset(setting, 0);
        CHECK(r.scene[196] == 1 && r.shows("ON") && r.shows("ARCADE"));
        r.tap(up);
        CHECK(r.scene[196] == 7);
        r.tap(testKey);
        CHECK(r.scene[196] == 1 && !r.scene[160]);
    }
    r.reset();
    OriginalCabinetInput input;
    CabinetControls::Sample sample;
    sample.keys = 1u << unsigned(CabinetControls::Key::service);
    CHECK(!r.update(input.advance(sample)) && !r.scene[160]);
    for (unsigned i = 0; i < 20; ++i)
        CHECK(!r.update(input.advance(sample)) && !r.scene[160]);
    sample.keys = 1u << unsigned(CabinetControls::Key::test);
    CHECK(!r.update(input.advance(sample)) && r.scene[196] == 3);
    sample.keys = 0;
    auto &point = sample.contacts[0];
    point = {0, true, true, false, 32, 832};
    CHECK(!r.update(input.advance(sample)) && r.scene[196] == 0);
    point.pressed = false;
    CHECK(!r.update(input.advance(sample)) && r.scene[196] == 0);
    point = {7, true, true, true, 288, 832};
    CHECK(!r.update(input.advance(sample)) && !r.scene[160]);
    point.claimed = false;
    CHECK(!r.update(input.advance(sample)) && r.scene[160] == 1);
    point = {0, true, true, false, 96, 832};
    CHECK(!r.update(input.advance(sample)) && r.scene[196] == 1);
    point.pressed = false;
    for (int age = 1; age < 24; ++age)
        CHECK(!r.update(input.advance(sample)) && r.scene[196] == 1);
    CHECK(!r.update(input.advance(sample)) && r.scene[196] == 3);
    CHECK(!r.writes);
    r.page->exit();
    r.page->exit();
    try {
        r.step();
        CHECK(false);
    } catch (const Error &e) {
        CHECK(std::string(e.what()).find("Inactive") != std::string::npos);
    }
}

void children() {
    Rig r;
    r.reset();
    CHECK(!r.step(service, down) && r.shows("SHOP NAME SETTING unavailable."));
    r.tap(down);
    CHECK(!r.shows("SHOP NAME SETTING unavailable."));
    r.tap(enter);
    CHECK(r.shows("NETWORK CHECK unavailable.") && r.shows("Service discovery unavailable."));
    unsigned refreshes = 0;
    r.services.refresh = [&] { ++refreshes; };
    r.services.discovery = [] { return "Offline"; };
    r.tap(service);
    CHECK(!r.step(0, service) && r.shows("Offline") && r.shows("NETWORK CHECK unavailable."));
    CHECK(refreshes == 1 && r.scene[196] == 3 && !r.writes);
    r.services.refresh = [] { throw Error("Refresh failed"); };
    r.services.discovery = []() -> std::string { throw Error("Unavailable"); };
    r.tap(enter);
    CHECK(r.shows("Service discovery refresh unavailable.") &&
          r.shows("Service discovery unavailable."));
    r.services.networkCheck = true;
    CHECK(r.step(enter) == 49 && !r.step(0, 0, true) && r.shows("Resumed"));
    r.services.shopName = &r.name;
    r.tap(up);
    CHECK(r.step(enter) == 50 && std::string(r.name.data()) == "ARCADE");
    std::memcpy(r.name.data(), "NEW", 4);
    CHECK(!r.step(0, 0, true) && r.shows("NEW") && r.scene[196] == 1);
    CHECK(!std::memcmp(r.cabinet.data() + 252, "ARCADE", 6));
    r.name.fill('x');
    CHECK(!r.step(0, 0, true) && r.shows("NEW"));
    r.page->exit();
    CHECK(!r.writes);

    // Unterminated data must not read the padding or spill into the callback link.
    r.reset();
    std::memset(r.scene.data() + 164, 'A', 25);
    CHECK(r.shows(std::string(25, 'A')));
    r.tap(down);
    r.tap(enter);
    CHECK(r.shows("SHOP NAME SETTING unavailable.") && r.scene[192] == 17);
}

void returns() {
    Rig r;
    r.reset();
    r.tap(up);
    r.tap(enter);
    CHECK(word(r.callback.data() + 32) == 0x100d4410);
    CHECK(!r.step() && r.callback[44] == 7 && !r.scene[92]);
    CHECK(r.step() == -1 && !r.writes);
    r.reset();
    r.tap(service);
    r.tap(up);
    r.tap(enter);
    CHECK(!r.step() && r.scene[92] && r.scene[96] && r.shows("Save?"));
    CHECK(r.draw().sprites.front().image == "2");
    r.tap(enter);
    CHECK(!r.scene[92] && r.callback[44] == 6);
    r.timed(6, 7);
    CHECK(r.shows("Unchanged") && r.step() == -1 && !r.writes && r.cabinet[248] == 1);
    r.reset();
    r.tap(enter);
    r.tap(up);
    r.tap(service);
    CHECK(!r.step() && r.scene[92]);
    CHECK(!r.step(enter, testKey) && r.scene[92] && !r.scene[96]);
    r.tap(right);
    r.tap(left);
    r.tap(service);
    CHECK(!r.writes && r.shows("Saving") && r.cabinet[248] == 1);
    CHECK(!r.step() && r.writes == 1 && !r.cabinet[248] && !r.saved[0]);
    r.timed(5, 8);
    CHECK(!r.step() && r.shows("Reboot") && r.writes == 1);
    CHECK(!r.step(0, service) && r.step(enter) == -1 && r.writes == 1);

    r.reset();
    r.tap(up);
    r.tap(up);
    r.tap(up);
    r.tap(enter);
    CHECK(r.scene[160] == 1 && r.shows("Unset") && r.cabinet[252] == 'A');
    CHECK(r.scene[189] == 0xaa && r.scene[191] == 0xbb && !r.writes);
    r.tap(down);
    r.tap(service);
    CHECK(word(r.callback.data() + 32) == 0x100d4730 && !r.writes);
    CHECK(!r.step() && r.shows("Saving") && !r.writes);
    CHECK(!r.step() && r.writes == 1 && !r.cabinet[252]);
    CHECK(!std::memcmp(r.cabinet.data() + 248, r.saved.data(), 32));
    r.timed(4, 5);
    CHECK(r.step() == -1 && r.writes == 1);

    for (unsigned failure = 0; failure < 3; ++failure) {
        r.reset();
        if (!failure)
            r.services.save = {};
        else if (failure == 1)
            r.services.save = [](const auto &) { return false; };
        else
            r.services.save = [](const auto &) -> bool { throw Error("Read only"); };
        r.tap(enter);
        r.tap(up);
        r.tap(up);
        r.tap(enter);
        CHECK(!r.step() && !r.page->saveFailed());
        CHECK(!r.step() && r.page->saveFailed() && r.cabinet[248] == 1);
        CHECK(r.draw().labels.front().text.find("rb_net.xml") != std::string::npos);
        r.timed(4, 5);
        CHECK(r.step() == -1 && r.cabinet[248] == 1);
    }
}

// One line per update. Keep the original byte strings intact, including the
// CP932 area names, the empty separator and the padding in the cabinet record.
void batch(const Bytes &module) {
    Rig r;
    r.content = Page::read(module);
    r.controls = OriginalControlTable::read(module);
    r.services.shopName = &r.name;
    r.services.networkCheck = true;
    const auto bytes = [](const void *data, size_t size) {
        constexpr const char *digits = "0123456789abcdef";
        const auto *p = static_cast<const uint8_t *>(data);
        for (size_t i = 0; i < size; ++i)
            std::cout << digits[p[i] >> 4] << digits[p[i] & 15];
    };
    const auto record = [&](std::initializer_list<uint32_t> fields, const std::string &text) {
        bytes(fields.begin(), fields.size() * 4);
        bytes(text.c_str(), text.size() + 1);
    };
    std::string command;
    unsigned a, b, c;
    while (std::cin >> command) {
        CHECK(std::cin >> a >> b >> c);
        if (command == "reset") {
            r.services.area = [c] { return c; };
            r.reset(a, b);
            continue;
        }
        CHECK(r.page && command == "step");
        if (c == 2)
            std::memcpy(r.name.data(), "NEW", 4);
        const auto request = r.step(a, b, c != 0);
        const auto *s = r.scene.data(), *cb = r.callback.data();
        std::cout << word(s + 52) << ' ' << word(s + 196) << ' ' << word(s + 92) << ' '
                  << word(s + 96) << ' ';
        for (int offset : {8, 16, 32, 40, 44, 52, 56})
            std::cout << word(cb + offset) << ' ';
        std::cout << unsigned(cb[48]) << ' ' << r.writes << ' ' << request << ' ';
        bytes(s + 128, 64);
        bytes(r.cabinet.data() + 248, 32);
        std::cout << ' ';
        const auto draw = r.draw();
        for (const auto &label : draw.labels)
            record({uint32_t(label.x), uint32_t(label.y), label.color, label.centered}, label.text);
        for (const auto &sprite : draw.sprites)
            record({uint32_t(sprite.x), uint32_t(sprite.y), sprite.level}, sprite.image);
        std::cout << '\n';
    }
}
} // namespace

int main(int argc, char **argv) {
    try {
        if (argc == 3 && std::string(argv[1]) == "--batch") {
            batch(rb::readFile(argv[2]));
            return 0;
        }
        CHECK(argc == 1);
        navigation();
        children();
        returns();
        std::cout << "PASS NETWORK OPTIONS controls, children, saves and timed returns\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
