#include "OriginalDisplayRecorder.hpp"
#include "TestMainRig.hpp"
#include "WindowsFontDevice.hpp"
#include "rb/Assets.hpp"
#include "rb/OriginalGameData.hpp"
#include "rb/OriginalTestMain.hpp"
#include <algorithm>
#include <iostream>
#include <sstream>

namespace {
using namespace rb;
using Main = OriginalTestMain;
using Action = OriginalTestAction;
using Handler = Main::Handler;
using Command = OriginalCabinet::Command;
void check(bool value, int line) {
    if (!value)
        throw Error("Main TEST assertion at line " + std::to_string(line));
}
#define CHECK(x) check(bool(x), __LINE__)
template <class F> void reject(F f) {
    try {
        f();
    } catch (const Error &) {
        return;
    }
    CHECK(false);
}
void put(uint8_t *p, uint32_t n) {
    std::memcpy(p, &n, 4);
}
uint32_t word(const uint8_t *p) {
    uint32_t n;
    std::memcpy(&n, p, 4);
    return n;
}
struct Machine : OriginalTestReadinessSource {
    std::array<uint8_t, 340> settings{};
    uint32_t prior = 0, seconds = 60, sum = 71;
    int32_t reset = -15, status = 1;
    bool blockedWrite = false, logDeclined = false, progress = false, failSave = false;
    std::string calls;
    OriginalCabinet::BookRecord saved{};
    Machine() {
        put(settings.data() + 4, 1);
        put(settings.data() + 60, 1);
        put(settings.data() + 244, 0x12345678);
    }
    OriginalCabinet::TestAccess access() {
        return {{settings.data(), settings.size()}, prior, logDeclined};
    }
    void beginTestWait() override {
        calls += 'A';
    }
    int32_t readTestWaitStatus() override {
        calls += 'S';
        return status;
    }
    Main::Services services() {
        return {*this,
                [&] {
                    calls += 'T';
                    return uint64_t(seconds) * 1000 + 999;
                },
                [&](Command cmd, uint32_t a, uint32_t b) {
                    if (cmd == Command::variableSum) {
                        CHECK(a == 4);
                        calls += 'V';
                        return sum;
                    }
                    if (cmd == Command::setVariable) {
                        CHECK(a == 2);
                        sum = b;
                        calls += 'U';
                        return 0u;
                    }
                    CHECK(cmd == Command::roll);
                    calls += 'B';
                    return 0u;
                },
                [&](const OriginalCabinet::BookRecord &bytes) {
                    calls += 'W';
                    if (failSave)
                        throw Error("Cabinet save declined");
                    saved = bytes;
                    return !blockedWrite;
                },
                [&] {
                    CHECK(logDeclined && !word(settings.data() + 4));
                    calls += 'R';
                    return reset;
                },
                [&](bool enabled) {
                    calls += enabled ? '+' : '-';
                    progress = enabled;
                }};
    }
};
OriginalGameTables fixture() {
    OriginalGameTables tables;
    tables.processes.rows = {{0, 4, OriginalProcessTable::bootFactory},
                             {38, 4, OriginalProcessTable::mainTestFactory}};
    tables.test.menus = {originalTestEntries(0), originalTestEntries(1)};
    tables.test.title = "AB";
    tables.test.resumedTitle = "BA";
    tables.test.help.fill("AB");
    tables.test.markerLeft = "A";
    tables.test.markerRight = "B";
    for (unsigned i = 0; i < 5; ++i)
        tables.controls.buttons[i] = {"tile", int32_t(64 * i), 700};
    tables.controls.mainMenuEnabled = 19;
    return tables;
}
Main::Gates gates(unsigned mask) {
    return {{{uint8_t(mask & 1), uint8_t(mask & 2), uint8_t(mask & 4)}}, bool(mask & 8)};
}
void local() {
    auto tables = fixture();
    for (unsigned region = 0; region < 4; ++region) {
        Machine machine;
        machine.blockedWrite = region == 2;
        Main page(tables, region, machine.access(), machine.services());
        reject([&] { page.draw({}, false); });
        reject([&] { page.update({}, {}, false); });
        page.initialize({});
        CHECK(machine.calls == "TBWR+" && machine.logDeclined && machine.progress);
        CHECK(page.state().bookWritten != machine.blockedWrite && page.state().resetResult == -15);
        CHECK(machine.prior == 60 && word(machine.saved.data()) == 0x12345678);
        CHECK(!word(machine.settings.data() + 4) && page.state().selected == 0);
        CHECK(page.rows().size() == (region ? 16u : 18u));
        reject([&] { page.initialize({}); });
        reject([&] { page.draw({}, true); });
        const auto display = page.draw({}, false);
        CHECK(display.labels.size() == page.rows().size() + 5 && display.sprites.size() == 3);
        CHECK(display.labels[0].centered && display.labels[0].x == 384 &&
              display.labels[0].y == 16);
        CHECK(display.labels[5].x == 70 && display.labels[5].y == 70 &&
              display.labels[5].color == 0xffff0000u);
        CHECK(display.sprites[2].x == 256 && display.sprites.front().level == 17);
        machine.calls.clear();
        OriginalCabinetInput::Frame keys;
        keys.cabinet = {0x8000, 0x8000, 0x8000};
        page.update(keys, {}, false);
        page.update(keys, {}, false);
        CHECK(page.state().handlerTicks == 2 && page.state().queued == Handler::none &&
              machine.calls == "ASS");
        machine.status = -15;
        CHECK(page.update(keys, {}, false).action == Action::none &&
              page.state().queued == Handler::menu);
        CHECK(page.state().waitResult == -15 && page.state().selected == 0);
        const auto decision = page.update(keys, {}, false);
        CHECK(decision.action == Action::enterScene && decision.scene == 39 && !machine.progress);
        CHECK(page.state().handlerTicks == 1 && page.state().previous == Handler::wait);
        keys.cabinet = {0x8000, 0xc000, 0x4000};
        CHECK(page.update(keys, gates(4), true).action == Action::none);
        CHECK(!page.state().keys.pressed && page.state().keys.held == 0x60 &&
              page.state().keys.repeated == 0x40);
        CHECK(page.state().selected == 1 && machine.progress && page.rows().back().flags == 2);
        CHECK(page.draw(gates(4), false).labels[0].text == "BA");
        CHECK(machine.calls == "ASSS-+");
        page.exit();
        CHECK(page.state().normalExit && !machine.progress && page.state().closed);
        reject([&] { page.exit(); });
    }
    Machine machine;
    machine.prior = 0xfffffffe;
    machine.seconds = 3;
    {
        Main page(tables, 0, machine.access(), machine.services());
        page.initialize({});
        CHECK(machine.calls == "TVUBWR+" && machine.sum == 76);
        machine.status = 0;
        page.update({}, {}, false);
        OriginalCabinetInput::Frame up;
        up.touch.repeated = 1;
        page.update(up, {}, false);
        page.update(up, {}, false);
        OriginalCabinetInput::Frame confirm;
        confirm.touch.pressed = 16;
        const auto exit = page.update(confirm, {}, false);
        CHECK(exit.action == Action::exit && exit.requestEventMode &&
              word(machine.settings.data() + 4) == 1);
    }
    CHECK(!machine.progress);
    machine.failSave = true;
    Main failed(tables, 0, machine.access(), machine.services());
    reject([&] { failed.initialize({}); });
    CHECK(failed.state().closed && !failed.state().normalExit);
    reject([&] { Main bad(tables, 4, machine.access(), machine.services()); });
    tables.processes.rows.back().factory = 0;
    reject([&] { Main bad(tables, 0, machine.access(), machine.services()); });
    const auto encoded = OriginalCabinet::encodeBook(machine.saved);
    const auto doc = PropertyDocument::decode(encoded);
    CHECK(doc.encoding == 0 && doc.root.name == "cabinet" && doc.root.children.size() == 1);
    CHECK(doc.root.child("book") && doc.root.child("book")->type == 10 &&
          doc.root.child("book")->value == Bytes(machine.saved.begin(), machine.saved.end()));
}
std::string digest(const Main::Draw &draw) {
    Bytes bytes;
    auto number = [&](uint32_t n) {
        const auto offset = bytes.size();
        bytes.resize(offset + 4);
        put(bytes.data() + offset, n);
    };
    auto text = [&](const std::string &s) {
        number(uint32_t(s.size()));
        bytes.insert(bytes.end(), s.begin(), s.end());
    };
    for (const auto &l : draw.labels) {
        number(l.x);
        number(l.y);
        number(l.color);
        number(l.centered);
        text(l.text);
    }
    for (const auto &b : draw.sprites) {
        number(b.x);
        number(b.y);
        number(b.level);
        text(b.image);
    }
    return assetMD5(bytes);
}
void reference(const OriginalGameTables &tables) {
    unsigned region, mode, mask, n;
    while (std::cin >> region >> mode >> mask >> n) {
        Machine m;
        CHECK(std::cin >> m.prior >> m.seconds >> m.reset && n <= 512);
        put(m.settings.data() + 60, mode);
        Main page(tables, region, m.access(), m.services());
        page.initialize(gates(mask));
        std::cout << m.calls << ' ' << m.prior << ' ' << m.sum << ' ' << word(m.saved.data()) << ' '
                  << page.state().resetResult << ' ' << page.rows().size() << '\n';
        for (unsigned i = 0; i < n; ++i) {
            OriginalCabinetInput::Frame frame;
            auto &h = frame.cabinet;
            auto &v = frame.touch;
            bool resumed = false;
            CHECK(std::cin >> m.status >> resumed >> mask >> mode >> h.pressed >> h.held >>
                  h.repeated >> v.pressed >> v.held >> v.repeated);
            put(m.settings.data() + 60, mode);
            m.calls.clear();
            const auto req = page.update(frame, gates(mask), resumed);
            const auto &s = page.state();
            const auto draw = page.draw(gates(mask), false);
            std::cout << (m.calls.empty() ? "." : m.calls) << ' ' << s.frames << ' '
                      << unsigned(s.handler) << ' ' << unsigned(s.queued) << ' '
                      << unsigned(s.previous) << ' ' << s.handlerTicks << ' ' << s.stepTicks << ' '
                      << s.progressTicks << ' ' << s.progressActive << ' ' << s.selected << ' '
                      << s.keys.pressed << ' ' << s.keys.held << ' ' << s.keys.repeated << ' '
                      << int(req.action) << ' ' << req.scene << ' ' << word(m.settings.data() + 4)
                      << ' ' << page.rows()[page.rows().size() - 2].flags << ' '
                      << page.rows().back().flags << ' ' << digest(draw) << '\n';
        }
        page.exit();
    }
}
} // namespace
int main(int argc, char **argv) {
    try {
        if (argc == 3 && std::string(argv[1]) == "--mounted") {
            test::DisplayRecorder gpu(3);
            gpu.order = "WGDPTB";
            gpu.data = OriginalDeviceSetup::prepare(true, 0);
            auto result = test::TestMainRig::readOnly(std::filesystem::canonical(argv[2]), gpu,
                                                      test::windowsFonts(), {});
            CHECK(gpu.sheets.empty() && gpu.released == 7);
            std::cout << result.frames << ' ' << result.buttons << ' ' << result.glyphs << '\n';
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--reference") {
            reference(OriginalGameTables::read(readFile(argv[2])));
            return 0;
        }
        CHECK(argc == 1);
        local();
        test::DisplayRecorder gpu(3);
        gpu.order = "WGDPTB";
        gpu.data = OriginalDeviceSetup::prepare(true, 0);
        auto result = test::TestMainRig::temporary(
            std::filesystem::absolute(argv[0]).parent_path() / "main-test-rig", gpu,
            std::make_shared<test::RecordingFonts>(), {});
        CHECK(result.frames == 8 && result.buttons == 24 && result.glyphs && gpu.sheets.empty());
        std::cout << "PASS main TEST owner, delayed handler, resume, region, layout, requests and "
                     "cleanup\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
