#include "OriginalDisplayRecorder.hpp"
#include "TestMainRig.hpp"
#include "WindowsFontDevice.hpp"
#include "rb/Assets.hpp"
#include <algorithm>
#include <iostream>

namespace {
using namespace rb;
using Mail = OriginalProcessMail;
using Page = OriginalTestMain;
using Table = OriginalProcessTable;
void check(bool value, int line) {
    if (!value)
        throw Error("TEST dispatcher assertion at line " + std::to_string(line));
}
#define CHECK(x) check(bool(x), __LINE__)
template <class F> void rejects(F f) {
    try {
        f();
    } catch (const Error &) {
        return;
    }
    CHECK(false);
}
uint32_t word(const uint8_t *p) {
    uint32_t n;
    std::memcpy(&n, p, 4);
    return n;
}
void words(const uint8_t *p, size_t count) {
    for (size_t i = 0; i < count; ++i)
        std::cout << ' ' << word(p + 4 * i);
}
struct Owner : OriginalTestReadinessSource {
    const OriginalGameTables &tables;
    unsigned region;
    std::array<uint8_t, OriginalCabinet::size> cabinet{};
    std::array<uint8_t, 760> render{};
    uint32_t timer = 0, factories = 0, writes = 0, resets = 0, begins = 0, polls = 0;
    uint32_t layers = 0;
    int32_t status = 0;
    bool declined = false, progress = false, busy = false, fail = false;
    Page::Gates gates;
    std::string calls;
    std::vector<uint8_t *> memory;
    OriginalProcesses d;
    explicit Owner(const OriginalGameTables &t, unsigned r = 0) : tables(t), region(r) {
        render.fill(0x71);
        cabinet[60] = 1;
    }
    void beginTestWait() override {
        ++begins;
    }
    int32_t readTestWaitStatus() override {
        ++polls;
        return status;
    }
    OriginalTestBindings bindings() {
        return {[this] {
                    ++factories;
                    OriginalCabinet::TestAccess access{
                        {cabinet.data(), cabinet.size()}, timer, declined};
                    Page::Services services{*this,
                                            [] { return 5000ull; },
                                            [](auto, uint32_t, uint32_t) { return 0u; },
                                            [this](const auto &) {
                                                ++writes;
                                                return false;
                                            },
                                            [] { return -15; },
                                            [this](bool value) { progress = value; }};
                    return std::make_unique<Page>(tables, region, access, std::move(services));
                },
                [this] {
                    calls += 'D';
                    if (fail)
                        throw Error("No game data");
                },
                [this] {
                    calls += 'N';
                    ++resets;
                },
                [this] {
                    calls += 'T';
                    return 73u;
                },
                [this] { return gates; },
                [this] { return busy; },
                {render.data(), render.size()},
                &tables.test,
                [this](uint32_t id) {
                    CHECK(!progress && bool(id) != bool(layers));
                    layers = id;
                }};
    }
    void start(uint32_t failAt = UINT32_MAX) {
        test::ProcessRig::start(d, tables.processes, bindings(), [this, failAt](size_t n) {
            auto block = memory.size() == failAt ? nullptr : std::make_unique<uint8_t[]>(n);
            memory.push_back(block.get());
            return block;
        });
    }
    Mail::Queue outgoing() {
        return Mail::Queue(memory.at(32));
    }
    const uint8_t *row(unsigned n) const {
        return d.block(17).data + 16 * n;
    }
    const uint8_t *link(const uint8_t *p) const {
        const auto value = word(p);
        CHECK(value && !(value & 65535));
        return d.block((value >> 16) - 1).data;
    }
    void snapshot() const {
        const auto &s = d.state();
        std::cout << s.currentScene << ' ' << s.previousScene << ' ' << s.active << ' '
                  << unsigned(cabinet[4]) << ' ' << writes << ' ' << begins << ' ' << polls;
        words(render.data() + 736, 6);
        for (unsigned j = 0; j < 16; ++j) {
            const auto *r = row(j);
            if (!word(r + 4))
                continue;
            const auto *owner = link(r + 12), *seq = link(owner + 40);
            std::cout << ' ' << j << ' ' << word(r) << ' ' << word(r + 4) << ' ' << unsigned(r[8])
                      << ' ' << word(owner) << ' ' << word(owner + 12) << ' ' << unsigned(owner[16])
                      << ' ' << word(owner + 20) << ' ' << word(seq) << ' ' << unsigned(seq[4]);
            words(seq + 8, 3);
            if (word(r) == 3)
                words(owner + 44, 3);
            if (word(r) == 41) {
                words(owner + 52, 1);
                words(owner + 128, 4);
                for (unsigned i = 0; i < 15; ++i)
                    std::cout << ' ' << unsigned(owner[144 + i]);
            }
            if (word(r) == 39 || word(r) == 40 || word(r) == 43) {
                words(owner + 52, 1);
                if (word(r) != 43)
                    words(owner + 128, 2);
                if (word(r) == 40)
                    std::cout << ' ' << unsigned(owner[136]);
            }
            if (word(r) == 44 || word(r) == 45) {
                words(owner + 52, 1);
                words(owner + 140, 2);
                if (word(r) == 45)
                    words(owner + 172, 2);
            }
        }
        std::cout << ' ' << s.ioWatch;
        std::cout << ' ' << s.lampRequestCount;
        for (uint32_t j = 0; j < s.lampRequestCount; ++j) {
            const auto &r = s.lampRequests[j];
            std::cout << ' ' << r.group << ' ' << r.poleMask;
            for (auto channel : r.rgb)
                std::cout << ' ' << unsigned(channel);
        }
        for (auto i : {32u, 36u})
            words(d.block(i).data, 48);
        std::cout << '\n';
    }
    void frame(unsigned bits = 0, bool output = false) {
        OriginalCabinetInput::Frame input;
        const auto buttons = bits & 31;
        input.touch = {buttons, buttons, buttons};
        if (bits & 32)
            input.cabinet.pressed = 0x8000;
        if (bits & 0x10000)
            input.cabinet.pressed |= 0x4000;
        input.cabinet.held = ((bits >> 17) & 3) << 14;
        input.cabinet.repeated = ((bits >> 19) & 3) << 14;
        if (bits & 64) {
            const auto slot = (bits >> 8) % 15;
            input.contacts[slot] = {500 + slot, true, true, bool(bits & 128)};
            if (slot)
                input.contacts[0] = {99, true, true, true};
        }
        frame(input, output);
    }
    void frame(const OriginalCabinetInput::Frame &input, bool output = false) {
        CHECK(d.update({}, input));
        if (output)
            snapshot();
        const auto commands = d.draw({}, {});
        CHECK(!commands.boot);
        if (output) {
            int32_t y = -1;
            for (const auto &l : commands.labels)
                // Lamp indicators can be red as well. Compare the first
                // highlighted label here and the full batch below.
                if (l.color == 0xffff0000u && y == -1)
                    y = l.y;
            std::cout << commands.labels.size() << ' ' << commands.sprites.size() << ' ' << y
                      << '\n';
            if (d.state().displayCheck || d.state().ioPage) {
                Bytes data;
                auto add = [&](const void *p, size_t n) {
                    const auto *b = static_cast<const uint8_t *>(p);
                    if (n)
                        data.insert(data.end(), b, b + n);
                };
                for (const auto &l : commands.labels) {
                    const uint32_t fields[] = {uint32_t(l.x), uint32_t(l.y), l.color, l.centered};
                    add(fields, sizeof(fields));
                    add(l.text.c_str(), l.text.size() + 1);
                }
                for (const auto &s : commands.sprites) {
                    const uint32_t fields[] = {uint32_t(s.x), uint32_t(s.y), s.level};
                    add(fields, sizeof(fields));
                    add(s.image.c_str(), s.image.size() + 1);
                }
                for (const auto *vertices :
                     {&commands.geometry.triangles, &commands.geometry.lines})
                    add(vertices->data(), vertices->size() * sizeof(TestGeometry::Vertex));
                std::cout << d.state().lastContact << ' ' << assetMD5(data) << '\n';
            }
            snapshot();
        }
        d.finishFrame();
        if (output)
            snapshot();
    }
};
void packets() {
    std::array<uint8_t, 192> out{}, in{};
    Mail m(out.data(), in.data());
    m.outgoing.clear();
    m.incoming.clear();
    CHECK(!m.outgoing.append({0, 1, 0}) && !m.outgoing.append({2, Mail::empty, 1}));
    for (uint32_t i = 0; i < 16; ++i)
        CHECK(m.outgoing.append({i + 1, i % 3, i}));
    CHECK(!m.outgoing.append({1, 1, 0}));
    CHECK(m.outgoing.take(2)->value == 2 && m.outgoing.take(2)->value == 5);
    m.outgoing.discard(1);
    for (uint32_t i : {0, 3, 6, 8, 9, 11, 12, 14, 15})
        CHECK(m.outgoing.next()->value == i);
    CHECK(!m.outgoing.next());
    CHECK(m.incoming.append({1, 8, 0x1234}));
    rejects([&] { m.receive(8); });
    std::array<uint32_t, 5> seq{0x5345514d, 1, 3, 0, 7};
    auto *p = reinterpret_cast<uint8_t *>(seq.data());
    CHECK(m.push(38, p, 44, 67, true) && seq[3] == 44);
    CHECK(m.outgoing.next()->kind == 4 && m.outgoing.next()->kind == 7 &&
          m.outgoing.next()->id == 44);
    const auto request = m.outgoing.next();
    CHECK(request && request->value == Mail::payload && m.incoming.append(*request));
    CHECK(m.pop(38, p, 99));
    CHECK(m.receive(44)->argument == 99); // Shared transition, not a copy per recipient.
    CHECK(m.unwind(38, p, 3, 17) && m.transition().mode == 3);
    CHECK(m.unwind(38, p, 4, 17) && m.transition().mode == 4);
}
void parent(const OriginalGameTables &tables, uint32_t phase, uint32_t last, uint32_t result,
            uint32_t argument, bool output) {
    Owner owner(tables);
    OriginalTestFlow flow(owner.bindings());
    std::array<uint8_t, 192> out{}, in{};
    Mail m(out.data(), in.data());
    m.outgoing.clear();
    m.incoming.clear();
    std::array<uint32_t, 14> scene{};
    std::array<uint32_t, 5> seq{0x5345514d, 1, 2, 0, Mail::empty};
    auto *record = reinterpret_cast<uint8_t *>(scene.data());
    auto *sequence = reinterpret_cast<uint8_t *>(seq.data());
    flow.enter(record);
    const auto &display = flow.display();
    CHECK(display.active && display.enabled && display.mode == 20 && display.started == 73 &&
          display.previous == 73 && display.speed == 1.0);
    scene[11] = phase;
    scene[12] = last;
    scene[13] = argument;
    flow.step(record, sequence, m, result);
    if (output) {
        std::cout << scene[11] << ' ' << scene[12] << ' ' << scene[13] << ' ' << seq[3];
        words(out.data(), 48);
        std::cout << '\n';
    } else if (last == 67) {
        CHECK(scene[12] == 38 && !scene[13] && seq[3] == 38);
        CHECK(m.transition().mode == 2 && m.transition().argument == argument);
    } else {
        CHECK(scene[12] == Mail::empty && m.transition().mode == 3);
    }
    flow.leave();
    CHECK(!display.active && display.clearColor == UINT32_MAX);
}
void surfaceButtons(const OriginalGameTables &tables) {
    Owner o(tables);
    o.start();
    o.frame();
    o.frame();
    o.frame();
    const auto &s = o.d.state();
    const auto &buttons = tables.controls.buttons;
    const auto &down = buttons[1], &enter = buttons[4];
    auto press = [](const OriginalControlTable::Button &b, int32_t dx = 32, int32_t dy = 32) {
        OriginalCabinetInput::Frame input;
        input.contacts[0] = {17, true, true, false, b.x + dx, b.y + dy};
        return input;
    };
    auto claimed = press(enter);
    claimed.contacts[0].claimed = true;
    for (const auto &ignored : {press(enter, 0, 32), press(enter, 64, 32), press(enter, 32, 0),
                                press(enter, 32, 64), claimed}) {
        o.frame(ignored);
        CHECK(o.progress && !o.d.contains(39));
        o.frame();
    }
    o.frame(press(enter, 1, 63));
    CHECK(o.d.contains(39) && !o.progress);
    o.frame();
    CHECK(s.ioPage == 39);
    o.frame(press(buttons[2])); // LEFT is disabled on the I/O menu.
    CHECK(!s.ioKeys.pressed && !s.ioKeys.held && !s.ioKeys.repeated);
    o.frame();

    auto drag = press(down);
    o.frame(drag);
    CHECK(s.ioKeys.pressed == 2 && s.ioKeys.held == 2 && s.ioKeys.repeated == 2);
    auto &point = drag.contacts[0];
    point.pressed = false;
    o.frame(drag);
    CHECK(!s.ioKeys.pressed && s.ioKeys.held == 2 && !s.ioKeys.repeated);
    point.x = down.x;
    o.frame(drag);
    CHECK(!s.ioKeys.held);
    point.x = down.x + 32;
    o.frame(drag);
    CHECK(!s.ioKeys.pressed && !s.ioKeys.held && !s.ioKeys.repeated);
    o.frame();

    o.frame(press(enter));
    CHECK(o.d.contains(41));
    o.frame();
    CHECK(s.ioPage == 41);
    o.frame(press(enter));
    CHECK(o.d.contains(41)); // Lamp consumes the previous frame's keys.
    o.frame();
    CHECK(!o.d.contains(41));
    o.frame();
    CHECK(s.ioPage == 39);
    // From the retained lamp row, two UP presses wrap to EXIT.
    for (int i = 0; i < 2; ++i) {
        o.frame(press(buttons[0]));
        o.frame();
    }
    o.frame(press(enter));
    CHECK(!o.d.contains(39));
    o.frame();
    CHECK(!s.ioPage && s.testReturns == 1 && o.progress);
}
void lampCycle(const OriginalGameTables &tables) {
    Owner o(tables);
    o.start();
    for (auto key : {0u, 0u, 0u, 16u, 0u, 2u, 16u, 0u})
        o.frame(key);
    const auto &s = o.d.state();
    CHECK(s.ioPage == 41 && !s.ioWatch && s.physicalIoUnavailable && s.lampRequestCount == 5);
    const auto *lamp = o.link(o.row(3) + 12);
    o.frame(2);
    CHECK(word(lamp + 132) == 0 && !s.lampRequestCount);
    for (unsigned t = 1; t <= 800; ++t) {
        o.frame();
        CHECK(word(lamp + 132) == 1 && word(lamp + 136) == t % 50 &&
              word(lamp + 140) == (t / 50) % 16);
        for (unsigned j = 0; j < 15; ++j)
            CHECK(lamp[144 + j] == ((t / 50) % 16 == 15 || (t / 50) % 16 == j));
    }
    o.frame(2);
    for (unsigned t = 1; t <= 1188; ++t) {
        o.frame();
        CHECK(word(lamp + 132) == 2 && word(lamp + 128) == (t / 22) % 18 &&
              word(lamp + 140) == (t / 396) % 3);
        CHECK(s.lampRequestCount == (t == 1 ? 7u : 1u));
        const auto &pole = s.lampRequests[s.lampRequestCount - 1];
        CHECK(!pole.group && pole.poleMask == (1u << ((t / 22) % 18)) &&
              pole.rgb[(t / 396) % 3] == 127);
        if (t == 1)
            CHECK(s.lampRequests[5].poleMask == 1);
    }
    o.frame(16);
    CHECK(o.d.contains(41));
    o.frame();
    CHECK(!o.d.contains(41) && s.lampRequestCount == 6 && !s.ioPage);
    o.frame();
    CHECK(s.ioPage == 39 && !s.lampRequestCount && !s.ioWatch);
}
void local(const OriginalGameTables &tables) {
    surfaceButtons(tables);
    lampCycle(tables);
    parent(tables, 2, 67, 0, 7, false);
    parent(tables, 2, 38, 0, 7, false);
    Owner o(tables);
    o.start();
    const auto &s = o.d.state();
    CHECK(o.calls.empty() && !o.factories && !o.writes && !s.admitted && o.d.contains(3));
    o.frame();
    CHECK(o.calls == "DNT" && !o.factories && s.testActive && s.active == 1);
    o.frame();
    CHECK(s.active == 2 && o.factories == 1 && !o.writes && o.d.contains(38));
    CHECK(word(o.row(0) + 4) == 3 && !o.row(0)[8] && word(o.row(1) + 4) == 1 && o.row(1)[8] == 3);
    o.status = 1;
    o.frame();
    o.frame();
    CHECK(o.writes == 1 && o.progress && o.declined && o.begins == 1 && o.polls == 2);
    o.status = -15;
    o.frame();
    CHECK(o.polls == 3);
    o.frame(1);
    o.frame(16);
    CHECK(!o.d.contains(38) && s.active == 1 && !o.progress && word(o.row(0) + 4) == 4 &&
          o.row(0)[8] == 3);
    o.frame();
    CHECK(!s.active && !s.testActive && s.currentScene == 38 && s.previousScene == 3 &&
          s.routed == 7);
    CHECK(word(o.render.data() + 736) == UINT32_MAX && s.allocations == 37);
    rejects([&] { o.frame(); });
    for (uint32_t i = 37; i < 41; ++i) {
        Owner bad(tables);
        rejects([&] {
            bad.start(i);
            bad.frame();
            bad.frame();
        });
        CHECK(!bad.d.state().allocations && !bad.writes && !bad.progress);
    }
    Owner cancel(tables);
    cancel.start();
    cancel.frame();
    cancel.frame();
    cancel.frame();
    CHECK(cancel.progress);
    cancel.d.stop();
    CHECK(!cancel.progress && !cancel.d.state().active);
    Owner failure(tables);
    failure.start();
    failure.fail = true;
    rejects([&] { failure.frame(); });
    CHECK(failure.calls == "D" && !failure.factories && !failure.writes);
    Owner child(tables);
    child.start();
    child.frame();
    child.frame();
    child.frame();
    child.frame(16);
    child.frame();
    child.frame(2);
    child.frame(2);
    child.frame(16);
    CHECK(child.d.contains(42) && !child.layers && !child.progress);
    child.frame();
    CHECK(child.d.state().displayCheck == 42 && child.layers == 42);
    child.frame(16);
    CHECK(child.d.contains(42));
    child.frame(64);
    CHECK(child.d.contains(42));
    child.frame(32);
    CHECK(!child.d.contains(42) && !child.layers && child.d.contains(39));
    child.frame();
    CHECK(child.d.state().ioPage == 39 && word(child.link(child.row(2)+12)+132)==2);
    for (unsigned index = 41; index <= 45; ++index) {
        Owner attempt(tables);
        auto visit = [&] {
            attempt.start(index);
            for (unsigned key : {0u, 0u, 0u, 16u, 0u, 16u, 0u})
                attempt.frame(key);
        };
        if (index < 45) {
            rejects(visit);
            CHECK(!attempt.d.state().allocations && !attempt.d.state().ioWatch);
        } else {
            visit();
            CHECK(attempt.d.state().ioWatch && attempt.d.state().ioPage == 40);
            CHECK(attempt.outgoing().append({10, UINT32_MAX, 0}));
            attempt.frame();
            CHECK(!attempt.d.state().active && !attempt.d.state().ioWatch &&
                  !attempt.d.state().ioPage && attempt.d.state().allocations == 37);
        }
    }
    for (unsigned page : {44u, 45u}) {
        Owner display(tables);
        display.start();
        for (unsigned key : {0u, 0u, 0u, 2u})
            display.frame(key);
        if (page == 45)
            display.frame(2);
        display.frame(16);
        CHECK(!display.layers && display.d.contains(page) && !display.progress);
        display.frame(64 | 128);
        CHECK(display.layers == page && display.d.state().displayCheck == page);
        display.frame(16); // ENTER is not SERVICE and all page buttons are disabled.
        CHECK(display.layers == page && display.d.contains(page));
        display.d.stop();
        CHECK(!display.layers && !display.progress);
    }
    for (uint32_t index : {41u, 42u}) {
        Owner rejected(tables);
        rejected.start(index);
        for (unsigned key : {0u, 0u, 0u, 2u})
            rejected.frame(key);
        rejects([&] { rejected.frame(16); });
        CHECK(!rejected.layers && !rejected.progress && !rejected.d.state().allocations);
    }
    Owner flags(tables);
    flags.start();
    flags.frame();
    flags.frame();
    flags.frame();
    auto send = [&](uint32_t kind, uint32_t id) { CHECK(flags.outgoing().append({kind, id, 0})); };
    send(8, 38);
    flags.frame();
    flags.frame();
    CHECK(flags.d.state().testUpdates == 2 && flags.d.state().testDraws == 3);
    send(6, 38);
    send(9, 38);
    flags.frame();
    flags.frame();
    CHECK(flags.d.state().testUpdates == 3 && flags.d.state().testDraws == 4);
    send(4, 38);
    send(7, 38);
    flags.frame();
    CHECK(flags.row(1)[8] == 2);
    send(5, 38);
    flags.frame();
    flags.frame();
    CHECK(flags.d.state().testReturns == 0 && word(flags.row(1) + 4) == 2);
    send(10, UINT32_MAX);
    send(2, 38);
    flags.frame();
    CHECK(!flags.d.state().active && !flags.progress && !flags.d.state().testActive);
}
void reference(const OriginalGameTables &tables) {
    std::string op;
    while (std::cin >> op) {
        if (op == "life" || op == "checks" || op == "io" || op == "lamps") {
            unsigned region, n;
            CHECK(std::cin >> region >> n && region < 4 && n <= (op == "lamps" ? 4096u : 128u));
            Owner o(tables, region);
            o.start();
            for (unsigned i = 0; i < n; ++i) {
                unsigned input;
                CHECK(std::cin >> o.status >> input);
                o.frame(input, true);
            }
            CHECK(!o.d.state().active && o.calls == "DNT" && o.writes == 1 && !o.progress);
            if (op == "checks")
                CHECK(o.d.state().testReturns == 2 && o.d.state().routed == 19);
            if (op == "lamps")
                CHECK(o.d.state().testReturns == 1 && o.d.state().routed == 19 &&
                      o.d.state().physicalIoUnavailable && !o.d.state().ioPage);
            if (op == "io")
                CHECK(o.d.state().testReturns == 1 && o.d.state().routed == 25 &&
                      o.d.state().physicalIoUnavailable && !o.d.state().ioWatch &&
                      !o.d.state().ioPage);
        } else if (op == "route") {
            unsigned n;
            CHECK(std::cin >> n && n <= 48);
            Owner o(tables);
            o.start();
            CHECK(o.d.update({}));
            o.d.draw({}, {});
            for (unsigned i = 0; i < n; ++i) {
                Mail::Message m;
                CHECK(std::cin >> m.kind >> m.id >> m.value);
                std::cout << o.outgoing().append(m);
            }
            std::cout << '\n';
            o.d.finishFrame();
            o.snapshot();
        } else if (op == "parent") {
            unsigned phase, last, result, argument;
            CHECK(std::cin >> phase >> last >> result >> argument);
            parent(tables, phase, last, result, argument, true);
        } else if (op == "packet") {
            uint32_t mode, target, arg, flags, fill, parent;
            CHECK(std::cin >> mode >> target >> arg >> flags >> fill >> parent && fill <= 16);
            std::array<uint8_t, 192> out{}, in{};
            Mail m(out.data(), in.data());
            m.outgoing.clear();
            m.incoming.clear();
            for (uint32_t i = 0; i < fill; ++i)
                CHECK(m.outgoing.append({6, 9, i}));
            std::array<uint32_t, 5> seq{0x5345514d, 1, parent, 47, 36};
            auto *p = reinterpret_cast<uint8_t *>(seq.data());
            bool ok = false;
            if (mode == 1)
                ok = m.replace(3, p, 3, target, arg);
            else if (mode == 2)
                ok = m.push(3, p, target, arg, flags != 0);
            else if (mode == 3)
                ok = m.pop(3, p, arg);
            else if (mode == 4)
                ok = m.unwind(3, p, target, arg);
            else
                CHECK(false);
            std::cout << ok;
            words(p + 8, 3);
            words(reinterpret_cast<const uint8_t *>(&m.transition()), 6);
            words(out.data(), 48);
            std::cout << '\n';
        } else
            CHECK(false);
    }
}
} // namespace
int main(int argc, char **argv) {
    try {
        if (argc == 3 && std::string(argv[1]) == "--reference") {
            reference(OriginalGameTables::read(readFile(argv[2])));
            return 0;
        }
        test::DisplayRecorder gpu(3);
        gpu.order = "WGDPTB";
        gpu.data = OriginalDeviceSetup::prepare(true, 0);
        if (argc == 3 && std::string(argv[1]) == "--mounted") {
            auto result = test::TestMainRig::readOnly(std::filesystem::canonical(argv[2]), gpu,
                                                      test::windowsFonts(), {}, true);
            CHECK(gpu.sheets.empty() && gpu.released == 7);
            std::cout << result.frames << ' ' << result.emptyFrames << ' ' << result.buttons << ' '
                      << result.glyphs << '\n';
            return 0;
        }
        CHECK(argc == 1);
        packets();
        OriginalGameTables tables;
        test::TestMainRig::populate(tables);
        tables.processes.rows.push_back({42, 4, 0x10002480});
        local(tables);
        const auto result = test::TestMainRig::temporary(
            std::filesystem::absolute(argv[0]).parent_path() / "test-flow-rig", gpu,
            std::make_shared<test::RecordingFonts>(), {}, true);
        CHECK(result.frames == 98 && result.emptyFrames == 6 && result.buttons == 244 &&
              result.glyphs && gpu.sheets.empty());
        std::cout << "PASS TEST parent, dispatch queues, scene flags, deferred returns, mounted "
                     "rendering and cleanup\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
