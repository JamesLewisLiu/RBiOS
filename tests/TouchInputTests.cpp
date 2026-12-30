#include "rb/TouchInput.hpp"
#include <iostream>
using namespace rb;
namespace {
void check(bool value, int line) {
    if (!value) throw Error("Near-line filter test failed at line "+std::to_string(line));
}
#define CHECK(x) check(bool(x),__LINE__)
void nearLines() {
    auto cfg = TouchInputConfig::stage(FieldGeometry{});
    auto mask = [&](std::initializer_list<int32_t> ys) {
        std::vector<TouchPoint> points;
        for (auto y : ys) points.push_back({200,y});
        return cfg.nearLineMask(points.data(),points.size());
    };
    CHECK(!mask({}) && !mask({1098}));
    CHECK(mask({1138,1198,1199}) == 2);
    CHECK(!mask({1139,1198,1199}));
    CHECK(!mask({1148,1098})); // The closest point is at index one.
    CHECK(mask({1098,1148}) == 2);
    CHECK(!mask({1098,1048})); // The other line's closest sample is protected.
    CHECK(mask({1097,1099,1148}) == 4);
    CHECK(mask({871,820,1098,1148}) == 10);
    CHECK(mask({1098,871,820,1148}) == 8);
    CHECK(mask({831,771,770}) == 2);
    CHECK(!mask({830,771,770}));
    cfg.middleLower = 0;
    CHECK(!mask({1098,1148}));
    cfg.middleLower = 871;
    cfg.lowerLine = -1;
    CHECK(!mask({871,820}));
    cfg.lowerLine = 900;
    cfg.middleLower = 620;
    CHECK(mask({900,960,620,560}) == 10);
    cfg = TouchInputConfig::stage(FieldGeometry{});
    TouchInput fresh;
    fresh.advance({{100,1098},{200,1148}},cfg);
    CHECK(fresh.nextId == 1 && !fresh.state.contacts[1].active);
    fresh.advance({{200,1148}},cfg);
    CHECK(fresh.nextId == 2 && fresh.state.contacts[0].stateBits == 4);
    CHECK(fresh.state.contacts[1].x == 200 && fresh.state.contacts[1].id == 1);

    TouchInput held;
    held.advance({{200,1148}},cfg);
    held.advance({{100,1098},{201,1149}},cfg);
    const auto &a = held.state.contacts[0];
    CHECK(a.active && a.id == 0 && a.stateBits == 2 && a.x == 201 && a.y == 1149);
    CHECK(held.nextId == 2 && held.state.contacts[1].id == 1);
    held.state.contacts[0].reuseDelay = 1;
    held.advance({{100,1098},{202,1149}},cfg);
    CHECK(a.stateBits == 4 && held.nextId == 2 && !held.state.contacts[2].active);
    held.advance({},cfg);
    CHECK(!a.active && held.state.contacts[1].stateBits == 4);
}
void holdCoverage() {
    const auto config = TouchInputConfig::stage(FieldGeometry{});
    TouchInput tracker;
    const std::vector<TouchPoint> pair{{100,1098},{500,1162}};
    tracker.advance(pair,config);
    CHECK(tracker.nextId == 1 && tracker.state.supplemental.size() == 2);
    NoteTouchState note;
    note.phase = 3;
    note.x = 500;
    note.y = 1098;
    note.grace = 5;
    CHECK(!note.maintainHold(tracker.state,1.f,false) && note.grace == 6);
    CHECK(note.maintainHold(tracker.state,1.f,true) && !note.grace);
    CHECK(note.maintainSwitch(tracker.state,1.f,true) && !note.grace);
    note.segmentReverse = 1;
    CHECK(note.maintainSwitch(tracker.state,1.f,true));
    tracker.advance({{500,1162}},config);
    tracker.advance({{500,1162}},config);
    CHECK(!note.maintainSwitch(tracker.state,1.f,true));
    tracker.advance({},config);
    CHECK(tracker.state.supplemental.empty());
    for (int tick = 1; tick <= 6; ++tick) {
        CHECK(note.maintainHold(tracker.state,1.f,true) == (tick <= 5));
        CHECK(note.grace == tick);
    }
    tracker.advance(pair,config);
    tracker.reset();
    CHECK(tracker.state.supplemental.empty());
}
} // namespace
int main(int argc, char **) {
    TouchInput in;
    if (argc > 1) {
        TouchInputConfig config;
        char op;
        while (std::cin >> op) {
            if (op == 'R') {
                in.reset();
                std::cin >> in.nextId;
            } else if (op == 'C') {
                std::cin >> config.matchDistance >> config.blockTop >> config.blockHeight
                         >> config.lowerLine >> config.middleLower;
            } else if (op == 'L') {
                size_t i;
                std::cin >> i;
                auto &c = in.state.contacts.at(i);
                std::cin >> c.reuseDelay >> c.selected >> c.captured >> c.blocked;
            } else if (op == 'H' || op == 'V') {
                NoteTouchState note;
                bool enabled;
                std::cin >> enabled >> note.segmentReverse >> note.x >> note.y >> note.region
                         >> note.wide >> note.phase >> note.grace;
                in.state.lastSelectedId = -1;
                const bool ok = op == 'H' ? note.maintainHold(in.state,1.f,enabled)
                                          : note.maintainSwitch(in.state,1.f,enabled);
                std::cout << ok << ' ' << note.grace << ' ' << in.state.lastSelectedId << '\n';
            } else {
                size_t n;
                std::cin >> n;
                std::vector<TouchPoint> points(n);
                for (auto &p : points)
                    std::cin >> p.x >> p.y;
                if (op == 'M') {
                    std::cout << config.nearLineMask(points.data(),points.size()) << '\n';
                    continue;
                }
                in.advance(points,config);
                std::cout << in.nextId << ' ';
                for (size_t i = 0; i < 15; ++i) {
                    const auto &c = in.state.contacts[i];
                    const auto &h = in.history[i];
                    uint32_t bits;
                    std::memcpy(&bits, &c.reuseDelay, 4);
                    std::cout << c.active << ' ' << c.id << ' ' << c.initial.x << ' ' << c.initial.y
                              << ' ' << h.previous.x << ' ' << h.previous.y << ' ' << c.x << ' '
                              << c.y << ' ' << unsigned(c.stateBits) << ' ' << h.heldFrames << ' '
                              << h.marker << ' ' << h.stationaryFrames << ' ' << h.age << ' '
                              << h.moved << ' ' << c.selected << ' ' << c.captured << ' '
                              << h.updated << ' ' << c.blocked << ' ' << bits << ' ';
                }
                std::cout << '\n';
            }
        }
        return 0;
    }
    nearLines();
    holdCoverage();
    in.advance({{200, 1100}});
    if (in.state.contacts[0].stateBits != 1)
        return 1;
    in.advance({{200, 1100}});
    if (in.state.contacts[0].stateBits != 2)
        return 2;
    in.advance({});
    if (in.state.contacts[0].stateBits != 4)
        return 3;
    in.advance({});
    if (in.state.contacts[0].active)
        return 4;
    in.nextId = INT32_MAX;
    in.advance({{100, 1000}});
    if (in.nextId != 0)
        return 5;
    std::cout << "PASS touch association, near-line masks, held contacts and ID recycling\n";
}
