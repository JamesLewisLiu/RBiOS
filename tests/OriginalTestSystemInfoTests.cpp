#include "rb/Assets.hpp"
#include "rb/OriginalTestSystemInfo.hpp"
#include <cstring>
#include <iostream>

namespace {
using namespace rb;
using Page = OriginalTestSystemInfo;
using Input = OriginalCabinetInput;
using Action = OriginalTestAction;
static_assert(Page::id == 65 && Page::factory == 0x100030e0 && Page::tag == 0x1028d3ac);
static_assert(Page::sceneSize == 128 && Page::callbackSize == 0);

void check(bool ok, int line) {
    if (!ok)
        throw Error("SYSTEM INFORMATION test at line " + std::to_string(line));
}
#define CHECK(x) check(bool(x), __LINE__)
template <class F> void rejects(F f) {
    try {
        f();
    } catch (const Error &) {
        return;
    }
    throw Error("Expected SYSTEM INFORMATION failure");
}
const OriginalTestSystemInfoContent expected{"SYSTEM INFORMATION",
                                             {"TOUCH THE PANEL = EXIT", "SERVICE BUTTON = EXIT"},
                                             {"SOFT ID CODE", "BOOTSTRAP", "AVS2", "SYSTEM ID",
                                              "HARDWARE ID", "ACCOUNT KEY", "LICENSE KEY"}};
const Page::Services startup{"ABC:J:A:A:2000010100", "boot-1", "avs-2"};

struct Rig {
    OriginalControlTable controls;
    std::array<uint8_t, Page::sceneSize> scene{};
    std::array<uint8_t, OriginalCabinet::size> cabinet{};
    Page::Services services;
    Page page;
    explicit Rig(const OriginalTestSystemInfoContent &content)
        : page(content, controls, {cabinet.data(), cabinet.size()}, services) {
        cabinet.fill(0xa5);
        page.initialize(scene.data(), nullptr);
    }
    uint32_t word(size_t offset) const {
        uint32_t value;
        std::memcpy(&value, scene.data() + offset, sizeof(value));
        return value;
    }
    OriginalProcesses::Draw draw() const {
        OriginalProcesses::Draw out;
        page.draw(out);
        CHECK(out.sprites.empty() && out.labels.size() == 17);
        return out;
    }
    bool step(const Input::Frame &frame, bool resume = false) {
        const auto tick = word(52);
        const auto decision = page.update(frame, resume);
        CHECK(word(52) == tick + 1 && !decision.requestEventMode && !decision.scene);
        CHECK(decision.action == Action::none || decision.action == Action::exit);
        return decision.action == Action::exit;
    }
};

void layout() {
    Rig r(expected);
    const auto cabinet = r.cabinet;
    CHECK(!r.word(52) && r.word(72) == 0x10253c88 && r.word(84) == 0x10367050);
    CHECK(r.word(100) == 2 && r.word(104) == 1);
    const auto labels = r.draw().labels;
    for (size_t i = 0; i < labels.size(); ++i) {
        const auto &line = labels[i];
        CHECK(line.style == 2 && line.color == UINT32_MAX && line.centered == (i < 3));
    }
    CHECK(labels[0].x == 384 && labels[0].y == 16 && labels[0].text == expected.title);
    for (int i = 0; i < 2; ++i) {
        const auto &line = labels[1 + i];
        CHECK(line.x == 384 && line.y == 1218 + 18 * i && line.text == expected.help[i]);
    }
    constexpr int heights[] = {70, 88, 106, 142, 160, 178, 196};
    for (size_t i = 0; i < expected.rows.size(); ++i) {
        const auto &name = labels[3 + i * 2], &value = labels[4 + i * 2];
        CHECK(name.x == 70 && name.y == heights[i] && name.text == expected.rows[i]);
        CHECK(value.x == 460 && value.y == heights[i] && value.text == "UNAVAILABLE");
    }
    r.services = startup;
    const auto bound = r.draw().labels;
    CHECK(bound[4].text == r.services.softIdCode && bound[6].text == "boot-1");
    CHECK(bound[8].text == "avs-2");
    for (auto i : {10, 12, 14, 16})
        CHECK(bound[i].text == "UNAVAILABLE");
    r.services.bootstrapVersion.clear();
    const auto partial = r.draw().labels;
    CHECK(partial[4].text == startup.softIdCode && partial[6].text == "UNAVAILABLE" &&
          partial[8].text == startup.avs2Version);
    r.services = {std::string(32, 'X'), "bad\ntext", std::string("a\0b", 3)};
    const auto invalid = r.draw().labels;
    for (auto i : {4, 6, 8})
        CHECK(invalid[i].text == "UNAVAILABLE");
    CHECK(!r.step({}) && r.word(52) == 1);
    r.page.exit();
    CHECK(r.cabinet == cabinet);

    Page standalone(expected, r.controls, {}, r.services);
    standalone.initialize(r.scene.data(), nullptr);
    Input::Frame service;
    service.cabinet.pressed = 0x8000;
    CHECK(standalone.update(service, false).action == Action::exit);
    CHECK(!standalone.exitContact() && r.word(52) == 1);
    standalone.exit();
}

void controls() {
    Rig r(expected);
    CabinetControls panel;
    Input input;
    using Key = CabinetControls::Key;
    CHECK(panel.set(Key::test, true) && panel.set(Key::enter, true));
    CHECK(!r.step(input.advance(panel.sample())));
    CHECK(panel.set(Key::service, true) && panel.pressPanel(7));
    CHECK(r.step(input.advance(panel.sample())) && !r.page.exitContact());
    CHECK(r.word(52) == 2);
    r.page.exit();
    r.page.initialize(r.scene.data(), nullptr);
    for (int i = 0; i < 40; ++i)
        CHECK(!r.step(input.advance(panel.sample()), i == 0));
    CHECK(panel.pressPanel(0));
    CHECK(r.step(input.advance(panel.sample())) && r.page.exitContact() == 0u);
    CHECK(r.word(52) == 41);
    r.page.exit();
    r.page.exit();
    CHECK(!r.page.exitContact());
    rejects([&] { r.step({}); });
    rejects([&] { r.draw(); });
    rejects([&] { r.page.initialize(nullptr, nullptr); });
    rejects([&] { r.page.initialize(r.scene.data(), r.scene.data()); });
    r.page.initialize(r.scene.data(), nullptr);
    rejects([&] { r.page.initialize(r.scene.data(), nullptr); });
    Input::Frame frame;
    frame.contacts[0] = {3, false, true, false};
    frame.contacts[1] = {4, true, true, true};
    frame.contacts[2] = {5, true, false, false};
    frame.touch = {31, 31, 31};
    CHECK(!r.step(frame));
    frame.contacts[14] = {6, true, true, false, 767, 1359};
    CHECK(r.step(frame, true) && r.page.exitContact() == 6u);
    r.page.exit();
    r.page.initialize(r.scene.data(), nullptr);
    frame.contacts[3] = {9, true, true, false, 0, 0};
    CHECK(r.step(frame) && r.page.exitContact() == 9u && r.word(52) == 1);
}

void reference(Bytes module, bool batch) {
    const auto content = Page::read(module);
    CHECK(content.title == expected.title && content.help == expected.help &&
          content.rows == expected.rows);
    for (uint32_t rva : {0x367053, 0x367058, 0x253c88, 0x253ce4}) {
        auto &byte = module.at(gameTableOffset(module, rva, 1));
        const auto saved = byte;
        byte = rva < 0x300000 ? 0 : 0xff;
        rejects([&] { Page::read(module); });
        byte = saved;
    }
    if (!batch)
        return;
    Rig r(content);
    r.services = startup;
    const auto out = r.draw();
    for (const auto &line : out.labels)
        std::cout << line.x << ' ' << line.y << ' ' << line.centered << ' ' << unsigned(line.style)
                  << ' ' << line.color << ' ' << line.text << '\n';
    Input::Frame frame;
    uint32_t active, pressed, claimed;
    while (std::cin >> frame.cabinet.pressed >> frame.cabinet.held >> frame.cabinet.repeated >>
           active >> pressed >> claimed) {
        for (unsigned i = 0; i < frame.contacts.size(); ++i) {
            const auto bit = 1u << i;
            frame.contacts[i] = {i, bool(active & bit), bool(pressed & bit), bool(claimed & bit)};
        }
        const bool leave = r.step(frame);
        std::cout << r.word(52) << ' ' << leave << ' ' << r.page.exitContact().value_or(UINT32_MAX)
                  << '\n';
        if (leave) {
            r.page.exit();
            r.page.initialize(r.scene.data(), nullptr);
        }
    }
    CHECK(std::cin.eof());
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
        layout();
        controls();
        std::cout << "PASS SYSTEM INFORMATION layout, public fields, controls and lifecycle\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
