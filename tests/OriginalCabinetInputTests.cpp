#include "rb/OriginalCabinetInput.hpp"
#include "rb/OriginalTestMenu.hpp"
#include <algorithm>
#include <atomic>
#include <cstring>
#include <iostream>
#include <thread>

namespace {
using namespace rb;
using Input = OriginalCabinetInput;
using Key = CabinetControls::Key;
using Route = OriginalControlTable::Route;
void check(bool ok, int line) {
    if (!ok)
        throw Error("Cabinet input check failed at line " + std::to_string(line));
}
#define CHECK(x) check(bool(x), __LINE__)
void switches() {
    Input::Driver driver;
    driver.update(0x3e, 0x24, 65535);
    CHECK(driver.held == 127 && driver.pressed == 127 && driver.repeated == 127 &&
          !driver.released);
    CHECK(Input::translate(driver.held, true) == 0x0101c000 &&
          Input::project(driver).pressed == 0x0100c000);
    driver.update(2, 0, 4);
    CHECK(driver.stock == 65539 && driver.held == 1 && !driver.pressed && driver.released == 126 &&
          !driver.repeated);
    driver.stock = UINT32_MAX;
    driver.update(2, 0, 1);
    CHECK(!driver.stock);
    Input keys;
    CabinetControls port;
    CHECK(port.set(Key::test, true) && port.set(Key::down, true));
    for (unsigned tick = 1; tick <= 145; ++tick) {
        const auto &frame = keys.advance(port.sample());
        CHECK(frame.ticks == tick && frame.driver.held == 1 && frame.touch.held == 2);
        CHECK(frame.cabinet.pressed == (tick == 1 ? 0x4000u : 0u));
        CHECK(frame.cabinet.repeated ==
              (tick == 1 || (tick >= 19 && (tick - 19) % 12 == 0) ? 0x4000u : 0u));
        CHECK(frame.touch.repeated ==
              (tick == 1 || (tick >= 25 && tick <= 109 && (tick - 25) % 12 == 0) ||
                       (tick >= 121 && tick % 2)
                   ? 2u
                   : 0u));
    }
    CHECK(port.set(Key::service, true));
    const auto &chord = keys.advance(port.sample());
    CHECK(chord.driver.held == 3 && chord.driver.pressed == 2 && chord.driver.repeated == 2);
    CHECK(chord.testKeys(31).pressed == 0x20 && chord.testKeys(31).held == 0x62);
    auto priority = Input::merge({0xc000, 0xc000, 0xc000}, {12, 30, 31});
    CHECK(priority.pressed == 8 && priority.held == 0x62 && priority.repeated == 0x61);
    priority = Input::merge({0xc000, 0, 0}, {});
    CHECK(priority.pressed == 0x20);
    port.releaseAll();
    auto up = keys.advance(port.sample());
    CHECK(!up.panelHeld && !up.cabinet.held && !up.touch.held && up.driver.released == 3);
}
void events() {
    Input keys;
    CabinetControls port;
    CHECK(!port.set(Key::count, true));
    for (auto k : {Key::coin, Key::up, Key::enter}) {
        CHECK(port.set(k, true) && port.set(k, true) && port.set(k, false));
    }
    auto frame = keys.advance(port.sample());
    CHECK(frame.coinPulse && frame.driver.stock == 1 && !frame.driver.held &&
          frame.touch.pressed == 17);
    frame = keys.advance(port.sample());
    CHECK(!frame.coinPulse && !frame.panelHeld && frame.driver.stock == 1);
    for (unsigned i = 0; i < 500; ++i) {
        port.set(Key::test, true);
        port.set(Key::test, false);
    }
    for (unsigned i = 0; i < 9; ++i)
        keys.advance(port.sample());
    CHECK(!keys.state().panelHeld);
    port.set(Key::down, true);
    keys.advance(port.sample());
    port.set(Key::coin, true);
    port.releaseAll();
    port.set(Key::down, true);
    frame = keys.advance(port.sample());
    CHECK(!frame.panelHeld && !frame.coinPulse && !frame.touch.held);
    CHECK(keys.advance(port.sample()).touch.pressed == 2);
    // Parser fixtures only: not card identities for authentication.
    CHECK(!port.insert("") && !port.insert(std::string(16, '0')) &&
          !port.insert(std::string(16, 'g')));
    CHECK(!port.insert(std::string(15, 'a')) && !port.insert(std::string(17, 'a')));
    CHECK(port.insert(std::string(16, 'a')) && port.cardRequested());
    CHECK(!port.insert(std::string(16, 'b')));
    CabinetControls::Uid bytes{};
    CHECK(port.requestedUid(bytes) &&
          std::all_of(bytes.begin(), bytes.end(), [](auto n) { return n == 0xaa; }));
    frame = keys.advance(port.sample());
    CHECK(frame.cardChanged && frame.cardRequested);
    port.releaseAll();
    frame = keys.advance(port.sample());
    CHECK(!frame.cardChanged && frame.cardRequested && !frame.panelHeld);
    CHECK(port.eject() && !port.eject() && !port.requestedUid(bytes) &&
          bytes == CabinetControls::Uid{});
    frame = keys.advance(port.sample());
    CHECK(frame.cardChanged && !frame.cardRequested);
    CHECK(port.insert(std::string(16, 'A')));
    port.retire();
    port.retire();
    CHECK(!port.active() && !port.set(Key::up, true) && !port.insert(std::string(16, 'A')));
    CHECK(!port.requestedUid(bytes) && bytes == CabinetControls::Uid{} && !port.sample().keys);
    CabinetControls fresh;
    CHECK(fresh.active() && !fresh.cardRequested() && !fresh.sample().cardChanged);
}
void panelDevices() {
    using Color = CabinetControls::LampColor;
    const CabinetControls::LampPreview dark{};
    const Color red{127, 0, 0}, green{0, 127, 0}, blue{0, 0, 127}, mixed{1, 63, 127};
    CabinetControls port;
    auto checkBindings = [&](bool bound) {
        const auto state = port.nativeState();
        CHECK(state.cardInputBound == bound && state.lampPreviewBound == bound);
    };
    checkBindings(false);
    port.enableNativeInput();
    port.setSurfaceActive(true);
    checkBindings(false);
    port.previewLamp(1, 0, red);
    CHECK(port.lampPreview() == dark);
    port.setSurfaceActive(false);
    port.bindPanelDevices();
    checkBindings(false);
    port.previewLamp(0, 0x3ffff, red);
    port.setSurfaceActive(true);
    checkBindings(true);
    CHECK(port.lampPreview() == dark);

    port.previewLamp(0, 0x3ffff, red);
    port.previewLamp(2, 0, green);
    port.previewLamp(1, 0, blue);
    port.previewLamp(3, 0, red);
    port.previewLamp(4, 0, {1, 63, 255});
    const auto all = port.lampPreview();
    CHECK(all.size() == 22 &&
          std::all_of(all.begin(), all.begin() + 18, [&](auto c) { return c == red; }));
    CHECK(all[18] == blue && all[19] == green && all[20] == red && all[21] == mixed);
    port.previewLamp(5, 0x3ffff, {});
    port.previewLamp(UINT32_MAX, 1, red);
    CHECK(port.lampPreview() == all);

    // Each scrolling request replaces the whole pole mask, independently of groups 1..4.
    port.previewLamp(0, (1u << 17) | 1, green);
    auto expected = all;
    std::fill_n(expected.begin(), 18, Color{});
    expected[0] = expected[17] = green;
    CHECK(port.lampPreview() == expected);
    port.previewLamp(0, 2, blue);
    port.previewLamp(0, 2, blue);
    port.previewLamp(2, 0, {});
    expected[0] = expected[17] = expected[19] = Color{};
    expected[1] = blue;
    CHECK(port.lampPreview() == expected);
    port.previewLamp(0, 1u << 18, green);
    expected[1] = Color{};
    CHECK(port.lampPreview() == expected);
    CHECK(!port.nativeState().samples && !port.cardRequested());
    port.clearLampPreview();
    CHECK(port.lampPreview() == dark);
    checkBindings(true);

    port.previewLamp(0, 1, blue);
    port.previewLamp(4, 0, green);
    port.setSurfaceActive(false);
    checkBindings(false);
    CHECK(port.lampPreview() == dark);
    port.previewLamp(4, 0, red);
    port.setSurfaceActive(true);
    checkBindings(true);
    CHECK(port.lampPreview() == dark);
    port.previewLamp(1, 0, red);
    CHECK(port.lampPreview()[18] == red);
    port.retire();
    port.bindPanelDevices();
    port.enableNativeInput();
    port.setSurfaceActive(true);
    port.previewLamp(0, 1, red);
    checkBindings(false);
    CHECK(!port.active() && port.lampPreview() == dark);
}
void lampSnapshots() {
    CabinetControls port;
    port.enableNativeInput();
    port.bindPanelDevices();
    port.setSurfaceActive(true);
    const CabinetControls::LampPreview dark{};
    auto lit = dark;
    std::fill_n(lit.begin(), 18, CabinetControls::LampColor{127, 64, 1});
    std::thread writer([&] {
        for (unsigned i = 0; i < 2000; ++i) {
            port.previewLamp(0, 0x3ffff, lit[0]);
            port.clearLampPreview();
        }
    });
    bool whole = true;
    for (unsigned i = 0; i < 2000; ++i) {
        const auto colors = port.lampPreview();
        if (colors != dark && colors != lit) whole = false;
    }
    port.retire();
    writer.join();
    CHECK(whole && port.lampPreview() == dark);
}
void decisions() {
    OriginalControlTable table;
    table.mainMenuEnabled = 19;
    table.errors[7] = {1, 2};
    CHECK(table.errorRoute(1, 3, 0xc000) == Route::none);
    CHECK(table.errorRoute(7, 3, 0xc000) == Route::test &&
          table.errorRoute(7, 3, 0x8000) == Route::service);
    CHECK(table.errorRoute(7, 0, 0x8000) == Route::none &&
          table.errorRoute(UINT32_MAX, 0, 0x4000) == Route::none);
    OriginalControlTable::Button b{"demo", 120, 540};
    CHECK(!b.contains(120, 541) && !b.contains(121, 540) && !b.contains(184, 542) &&
          !b.contains(121, 604));
    CHECK(b.contains(121, 541) && b.contains(183, 603));
    Input input;
    CabinetControls controls;
    auto rows = originalTestEntries(0);
    int32_t selected = 0;
    auto tick = [&] {
        return updateOriginalTestMenu(rows, selected, table, input.advance(controls.sample()));
    };
    controls.set(Key::right, true);
    tick();
    CHECK(!input.state().testKeys(table.mainMenuEnabled).pressed &&
          input.state().testKeys(31).pressed == 8);
    controls.set(Key::test, true);
    tick();
    CHECK(selected == 1);
    for (unsigned i = 0; i < 17; ++i)
        tick();
    CHECK(selected == 1);
    tick();
    CHECK(selected == 2);
    controls.set(Key::service, true);
    const auto result = tick();
    CHECK(result.action == OriginalTestAction::enterScene && result.scene == 45);
    controls.releaseAll();
    tick();
    controls.set(Key::up, true);
    tick();
    CHECK(selected == 1);
    controls.set(Key::enter, true);
    CHECK(tick().scene == 44);
}
void race() {
    CabinetControls port;
    std::atomic<bool> begin{false};
    std::thread writer([&] {
        while (!begin.load())
            std::this_thread::yield();
        for (unsigned i = 0; i < 20000; ++i) {
            port.set(Key(i % 8), true);
            port.set(Key(i % 8), false);
            if (i % 63 == 0)
                port.releaseAll();
        }
    });
    begin.store(true);
    Input input;
    for (unsigned i = 0; i < 5000; ++i)
        input.advance(port.sample());
    port.retire();
    writer.join();
    CHECK(!input.advance(port.sample()).panelHeld && !port.active());
}
void print(Input::Masks m) {
    std::cout << m.pressed << ' ' << m.held << ' ' << m.repeated;
}
void compare(const OriginalControlTable &table) {
    Input::Driver driver;
    Input controls;
    Input::TestButtons buttons;
    std::string command;
    while (std::cin >> command) {
        uint32_t a, b, c, d;
        if (command == "calibrate") {
            std::array<int32_t,8> points{};
            for (auto &point : points) CHECK(std::cin >> point);
            const auto calibration = Input::Calibration::fromCabinet(points);
            CabinetControls::Contact point{};
            CHECK(std::cin >> point.x >> point.y);
            point.active = point.sensorCoordinates = true;
            calibration.apply(point);
            for (auto coefficient : calibration.coefficients) {
                uint32_t bits;
                std::memcpy(&bits,&coefficient,4);
                std::cout << bits << ' ';
            }
            std::cout << point.x << ' ' << point.y;
        } else if (command == "raw") {
            Input::Masks v;
            CHECK(std::cin >> a >> b >> c >> d >> v.pressed >> v.held >> v.repeated);
            CHECK(a < 256 && b < 256 && c <= UINT16_MAX && d <= UINT16_MAX);
            driver.update(uint8_t(a), uint8_t(b), uint16_t(c));
            const auto hardware = Input::project(driver);
            std::cout << driver.stock << ' ' << driver.held << ' ' << driver.pressed << ' '
                      << driver.released << ' ' << driver.repeated << ' ' << driver.countdown << ' '
                      << Input::translate(driver.held, true) << ' ';
            print(hardware);
            std::cout << ' ';
            print(Input::merge(hardware, v));
        } else if (command == "surface") {
            Input::Frame frame;
            CHECK(std::cin >> a >> b && a <= 31 && b <= frame.contacts.size());
            for (unsigned i=0; i<b; ++i) {
                auto &point = frame.contacts[i];
                point.active = true;
                CHECK(std::cin >> point.id >> point.x >> point.y >> point.pressed >> point.claimed);
            }
            print(buttons.update(frame,table,uint8_t(a)));
        } else if (command == "panel") {
            CHECK(std::cin >> a && a <= 255);
            auto &f = controls.advance({uint8_t(a), false, false});
            print(f.touch);
            std::cout << ' ';
            print(f.testKeys(table.mainMenuEnabled));
            std::cout << ' ' << f.driver.stock;
        } else if (command == "error") {
            CHECK(std::cin >> a >> b >> c);
            std::cout << unsigned(table.errorRoute(a, b, Input::translate(c)));
        } else if (command == "layout") {
            CHECK(std::cin >> a && a < 5);
            const auto &button = table.buttons[a];
            std::cout << button.sprite << ' ' << button.x << ' ' << button.y << ' '
                      << ((table.mainMenuEnabled >> a) & 1);
        } else if (command == "hit") {
            int x, y;
            CHECK(std::cin >> a >> x >> y && a < 5);
            std::cout << table.buttons[a].contains(x, y);
        } else if (command == "repeat") {
            CHECK(std::cin >> a);
            std::cout << Input::Button::repeatAt(a);
        } else
            throw Error("Unknown cabinet input command");
        std::cout << '\n';
    }
}
} // namespace
int main(int argc, char **argv) {
    try {
        if (argc == 3 && std::string(argv[1]) == "--batch") {
            compare(OriginalControlTable::read(readFile(argv[2])));
            return 0;
        }
        CHECK(argc == 1);
        {
            CabinetControls native;
            native.enableNativeInput();
            CHECK(!native.set(Key::test,true) && !native.nativeState().attached);
            native.setSurfaceActive(true);
            CHECK(native.beginContact(7,636,849) && native.beginContact(8,636,977));
            CHECK(native.cancelContact(7) && !native.endContact(7));
            CHECK(native.endContact(8));
            const auto tap = native.sample();
            CHECK(!tap.contacts[0].active && tap.contacts[1].pressed);
            CHECK(native.beginContact(9,636,849) && native.sample().contacts[0].active);
            CHECK(native.cancelContact(9) && !native.moveContact(9,636,849));
            CHECK(!native.sample().contacts[0].active);
            CHECK(native.beginContact(11,384,680) && native.beginContact(22,384,100));
            CHECK(native.set(Key::service,true) && native.set(Key::test,true));
            CHECK(native.moveContact(11,384,681) && native.endContact(11));
            const auto first = native.sample();
            CHECK(first.keys == 3 && native.nativeState().contacts == 2);
            CHECK(first.contacts[0].pressed && first.contacts[0].id == 11);
            CHECK(first.contacts[0].x == 384 && first.contacts[0].y == 680);
            CHECK(first.contacts[1].x == 384 && first.contacts[1].id == 22);
            CHECK(first.contacts[0].sensorCoordinates && first.contacts[1].sensorCoordinates);
            CHECK(!native.sample().contacts[0].active && native.nativeState().contacts == 1);
            const auto calibration = Input::Calibration::fromCabinet({0,0,768,1360,38,0,730,1360});
            CHECK(native.beginContact(33,698,720) && native.beginContact(44,695,844));
            auto points = native.sample().contacts;
            CHECK(points[0].x == 672 && points[0].y == 716 && points[2].x == 664);
            for (auto &p : points) calibration.apply(p);
            CHECK(points[0].x == 703 && points[0].y == 716 && !points[0].sensorCoordinates);
            CHECK(points[2].x == 694 && points[2].y == 842);
            calibration.apply(points[0]);
            CHECK(points[0].x == 703 && points[0].id == 33);
            native.setSurfaceActive(false);
            CHECK(!native.sample().keys && !native.nativeState().attached && !native.nativeState().samples);
            native.setSurfaceActive(true);
            CHECK(!native.sample().contacts[1].active && !native.nativeState().held);
            native.retire();
            native.setSurfaceActive(true);
            CHECK(!native.nativeState().attached && !native.active());
        }
        {
            CabinetControls port;
            Input pad;
            port.enableNativeInput();
            port.setSurfaceActive(true);
            CHECK(port.set(Key::test,true) && port.set(Key::coin,true) && port.set(Key::up,true));
            CHECK(port.beginContact(1,100,200));
            const auto before = pad.advance(port.sample());
            CHECK(before.coinPulse && before.cabinet.pressed && before.touch.pressed);
            CHECK(port.set(Key::service,true)); // Unobserved, discard when resigning.
            port.setSurfaceActive(false);
            port.releaseAll();
            CHECK(!port.set(Key::test,true) && !port.beginContact(2,10,20));
            port.setSurfaceActive(true);
            port.releaseAll();
            CHECK(port.set(Key::test,true) && port.set(Key::coin,true) && port.set(Key::up,true));
            CHECK(port.beginContact(3,200,300) && port.endContact(3));
            const auto up = pad.advance(port.sample());
            CHECK(!up.panelHeld && !up.coinPulse && !up.cabinet.held && !up.touch.held);
            CHECK(up.contacts[0].id == 3 && up.contacts[0].pressed && !up.contacts[1].active);
            const auto after = pad.advance(port.sample());
            CHECK(after.coinPulse && after.cabinet.pressed == before.cabinet.pressed);
            CHECK(after.touch.pressed == before.touch.pressed && after.panelHeld == before.panelHeld);
            CHECK(!after.contacts[0].active && !pad.advance(port.sample()).coinPulse);
            CHECK(port.nativeState().lastPressSample == 2 && port.nativeState().lastPressed == after.panelHeld);
            CHECK(port.set(Key::service,true) && port.set(Key::service,false));
            port.sample();
            port.sample();
            const auto summary = port.nativeState();
            CHECK(summary.samples == 5 && summary.lastPressSample == 4);
            CHECK(summary.lastPressed == 2 && summary.held == after.panelHeld);
            port.setSurfaceActive(false);
            CHECK(!port.nativeState().lastPressed && !port.nativeState().lastPressSample);
        }
        {
            OriginalControlTable table;
            table.buttons[0] = {"up",604,817};
            table.buttons[4] = {"enter",540,1080};
            Input::TestButtons buttons;
            Input::Frame frame;
            frame.contacts[0] = {0,true,true,false,636,849};
            frame.contacts[1] = {9,true,true,false,572,1112};
            frame.cabinet.pressed = 0x8000;
            CHECK(buttons.update(frame,table,17).pressed == 1);
            frame.cabinet = {};
            frame.contacts[0].pressed = false;
            frame.contacts[1].pressed = false;
            frame.contacts[0].claimed = true;
            CHECK(buttons.update(frame,table,17).held == 16);
            frame.contacts[0].claimed = false;
            CHECK(!buttons.update(frame,table,1).held);
            CHECK(!buttons.update(frame,table,17).held);
            frame.contacts[1].pressed = frame.contacts[1].sensorCoordinates = true;
            CHECK(!buttons.update(frame,table,17).pressed);
            frame.contacts[1].sensorCoordinates = false;
            frame.touch = {8,8,8};
            CHECK(buttons.update(frame,table,31).pressed == 8);
        }
        CabinetControls panel;
        Input input;
        for (unsigned i = 0; i < 15; ++i)
            CHECK(panel.pressPanel(i));
        CHECK(!panel.pressPanel(15));
        auto sample = panel.sample();
        CHECK(input.advance(sample).firstPanelPress() == 0u);
        sample.contacts[0].claimed = true;
        sample.contacts[1].pressed = false;
        sample.contacts[2].active = false;
        CHECK(input.advance(sample).firstPanelPress() == 3u);
        CHECK(!input.advance(panel.sample()).firstPanelPress());
        CHECK(panel.pressPanel(42));
        panel.releaseAll();
        CHECK(!input.advance(panel.sample()).firstPanelPress());
        panel.retire();
        CHECK(!panel.pressPanel(43));
        CabinetControls continuous;
        CHECK(continuous.beginContact(701, 100, 200));
        CHECK(!continuous.beginContact(701, 1, 1));
        auto down = input.advance(continuous.sample());
        CHECK(down.firstPanelPress() == 701u);
        CHECK(down.contacts[0].active && down.contacts[0].pressed &&
              down.contacts[0].x == 100 && down.contacts[0].y == 200);
        CHECK(continuous.moveContact(701, 900, -20));
        auto moved = input.advance(continuous.sample());
        CHECK(moved.contacts[0].active && !moved.contacts[0].pressed &&
              moved.contacts[0].x == 767 && moved.contacts[0].y == 0);
        CHECK(!moved.firstPanelPress());
        CHECK(continuous.endContact(701));
        CHECK(!input.advance(continuous.sample()).contacts[0].active);
        CHECK(!continuous.moveContact(701, 1, 1));
        switches();
        events();
        panelDevices();
        lampSnapshots();
        decisions();
        race();
        std::cout << "PASS cabinet edges, repeat clocks, input capture, session release and "
                     "original TEST decisions\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
