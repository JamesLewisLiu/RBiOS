#include "rb/Binary.hpp"
#include "rb/OriginalGameMain.hpp"
#include <algorithm>
#include <cstring>
#include <iostream>
#include <sstream>

namespace {
using namespace rb;
using Game = OriginalGameMain;
using Device = OriginalDeviceSetup;
void check(bool ok, int line) {
    if (!ok)
        throw std::logic_error("Original game main assertion at " + std::to_string(line));
}
#define CHECK(x) check(bool(x), __LINE__)
// A recording adapter is used only in this test. The mounted command-line
// launcher has no graphics adapter and must stop at the window boundary.
struct Recorder final : OriginalDisplay {
    int branch;
    unsigned calls = 0, closes = 0;
    std::string order;
    Device data;
    explicit Recorder(int branch) : branch(branch) {}
    bool openWindow(const OriginalWindow &) override {
        order += 'W';
        return branch != 0;
    }
    bool openGraphics() override {
        order += 'G';
        return branch != 1;
    }
    bool createDevice(const Device &setup, Device::Request request) override {
        CHECK(calls < 3 && request.flags == Device::attempts[calls].flags &&
              request.type == Device::attempts[calls].type);
        order += 'D';
        data = setup;
        ++calls;
        return int(calls) == branch - 2 || branch >= 6;
    }
    void clearAndPresent(const Device &d) override {
        CHECK(d.clearColor == 0xff000000 && d.presentation[0] == 768 && d.presentation[1] == 1360 &&
              d.presentation[10] == 75);
        order += 'P';
        if (branch == 6)
            throw Error("Presentation failed");
    }
    void createTargets(const Device &d) override {
        order += 'T';
        CHECK(d.white[1].x == 767.5f && d.white[3].y == 1359.5f);
        if (branch == 7)
            throw Error("Target creation failed");
    }
    void bindApplication() override {
        order += 'B';
    }
    void close() noexcept override {
        ++closes;
        order += 'X';
    }
};
std::string run(char dest, uint32_t mode, uint32_t tick, int branch, int cancel = -1) {
    Game game;
    OriginalEntryIdentity identity;
    identity.bytes[4] = uint8_t(dest);
    auto driver = std::make_shared<Recorder>(branch);
    unsigned reads = 0, waits = 0;
    std::vector<Game::Part> parts;
    Game::Input in{driver, [&] { return tick + 7u * reads++; },
                   [&](uint32_t ms) {
                       CHECK(ms == 3000 && reads == 2);
                       ++waits;
                       return cancel != -2;
                   },
                   mode};
    try {
        auto result = game.enter(identity, in, [&](auto part) {
            parts.push_back(part);
            if (int(part) == cancel)
                throw Error("cancelled");
        });
        CHECK(cancel == -1 && reads == 2 && waits == 1);
        const auto state = game.state();
        CHECK(state.constructed && state.seeded && !state.initializationComplete);
        CHECK(state.deviceAttempts == driver->calls && game.crtState() == uint32_t(tick + 7u));
        CHECK(state.window.fitWorkArea == (mode == 4));
        if (branch <= 2) {
            CHECK(result == Game::Outcome::returned && state.returnCode == 1100 + branch &&
                  state.error == uint32_t(branch));
            CHECK(!state.allocatorPublished && !state.timerActive && !state.pathsReady &&
                  !state.applicationBound);
            CHECK(driver->order == (branch == 0 ? "WX" : branch == 1 ? "WGX" : "WGDDDX"));
        } else {
            CHECK(result == Game::Outcome::awaitingGameData && !state.returnCode && !state.error);
            CHECK(state.allocatorBound && state.allocatorPublished && state.timerActive &&
                  state.targetsReady && state.presented);
            CHECK(state.applicationBound && state.pathsReady && state.windowOpen &&
                  state.deviceReady);
            CHECK(game.moduleSearchPath() == ".;modules" &&
                  game.diagnosticNames()[2] == "./cache.dat");
            CHECK(driver->data.inverted == (dest == 'K') &&
                  driver->data.textures[0][0].u == float(dest == 'K'));
            CHECK(driver->data.textures[1][2].v == float(dest != 'K') &&
                  driver->data.white[0].u == 0);
            CHECK(driver->order == "WG" + std::string(size_t(branch - 2), 'D') + "PTB");
        }
        std::ostringstream out;
        out << state.region << ' ' << state.regionSetting;
        for (auto word : game.random().words)
            out << ' ' << word;
        out << ' ' << game.crtState() << ' ' << state.window.width << ' ' << state.window.height
            << ' ' << state.window.fullscreen << ' ' << state.deviceAttempts << ' '
            << state.returnCode.value_or(-1);
        if (branch > 2) {
            for (auto word : driver->data.presentation)
                out << ' ' << word;
            for (const auto &quad :
                 {driver->data.textures[0], driver->data.textures[1], driver->data.white}) {
                std::array<uint32_t, 28> words{};
                std::memcpy(words.data(), quad.data(), sizeof(words));
                for (auto word : words)
                    out << ' ' << word;
            }
        }
        game.stop();
        game.stop();
        CHECK(!game.state().timerActive && !game.state().windowOpen &&
              !game.state().allocatorPublished && driver->closes == 1);
        return out.str();
    } catch (const Error &e) {
        if (cancel == -1 && branch < 6)
            throw;
        CHECK(!game.state().timerActive && !game.state().allocatorPublished &&
              !game.state().windowOpen);
        if (cancel == -2)
            CHECK(waits == 1 && driver->order.empty());
        if (cancel >= 0)
            CHECK(std::string(e.what()) == "cancelled");
        if (branch >= 6)
            CHECK(driver->closes == 1);
    }
    return {};
}
} // namespace
int main(int argc, char **argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--batch") {
            char dest;
            uint32_t mode, tick;
            int branch;
            while (std::cin >> dest >> mode >> tick >> branch)
                std::cout << run(dest, mode, tick, branch) << '\n';
            return 0;
        }
        for (int branch = 0; branch <= 5; ++branch)
            for (char dest : std::string("JAKCBX"))
                for (unsigned mode = 0; mode <= 4; ++mode)
                    run(dest, mode, UINT32_MAX, branch);
        for (int phase = 0; phase <= int(Game::Part::data); ++phase)
            run('J', 0, 1, 3, phase);
        run('J', 0, 100, 3, -2);
        run('J', 0, 100, 6);
        run('J', 0, 100, 7);
        Game missing;
        CHECK(missing.enter(OriginalEntryIdentity{},
                            {nullptr, {}, [](uint32_t ms) { return ms == 3000; }, 0}) ==
              Game::Outcome::missingDisplay);
        CHECK(missing.state().constructed && missing.state().timerActive &&
              !missing.state().returnCode);
        missing.stop();
        std::cout << "PASS game main prelude, timer, region and RNG, display attempts, resources "
                     "and partial teardown\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
