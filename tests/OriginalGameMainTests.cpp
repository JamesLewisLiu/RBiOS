#include "OriginalDisplayRecorder.hpp"
#include "rb/Binary.hpp"
#include "rb/OriginalGameMain.hpp"
#include <algorithm>
#include <cstring>
#include <iostream>
#include <sstream>

namespace {
using namespace rb;
using Game = OriginalGameMain;
void check(bool ok, int line) {
    if (!ok)
        throw std::logic_error("Original game main assertion at " + std::to_string(line));
}
#define CHECK(x) check(bool(x), __LINE__)
using Recorder = rb::test::DisplayRecorder;
void dataLifetime(bool cancel) {
    Game game;
    auto driver = std::make_shared<Recorder>(3);
    CHECK(game.enter(OriginalEntryIdentity{},
                     {driver, {}, [](uint32_t ms) { return ms == 3000; }, 0}) ==
          Game::Outcome::awaitingGameData);
    OriginalGameTables tables;
    tables.itemCounts.fill(2);
    try {
        game.prepareGameData(
            tables, [] { return 42; }, [] { return std::nullopt; },
            [&](OriginalGameData::Kind kind) {
                if (cancel && kind == OriginalGameData::Kind::musicInfo)
                    throw Error("stopped before music");
            });
        CHECK(!cancel && game.state().data.initialized == 10 && game.state().data.bytes == 7569112);
        CHECK(!game.state().initializationComplete && !game.state().returnCode && !driver->closes);
    } catch (const Error &err) {
        CHECK(cancel && std::string(err.what()) == "stopped before music");
        CHECK(driver->closes == 1 && !game.state().data.owners && !game.state().allocatorBound);
    }
    game.stop();
    CHECK(driver->closes == 1 && !game.state().data.allocations);
}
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
        dataLifetime(false);
        dataLifetime(true);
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
