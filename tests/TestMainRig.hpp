#pragma once
#include "FontFixture.hpp"
#include "OriginalProcessRig.hpp"
#include "ResidentFixture.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsThreadLocal.hpp"
#include "rb/Ea3Bootstrap.hpp"
#include "rb/OriginalGameMain.hpp"
#include "rb/OriginalLauncher.hpp"
#include "rb/OriginalTestMain.hpp"
#include <filesystem>

namespace rb::test {
// A service-level fixture for process 38 or the 3 -> 38 -> 3 chain.
// Only the generated fixture gets a backup root and therefore a writer.
class TestMainRig {
    using Path = std::filesystem::path;
    static void check(bool value, int line) {
        if (!value)
            throw Error("TEST service binding failed at line " + std::to_string(line));
    }
    struct Thread {
        AvsDescriptors d{256};
        AvsMutexes m{d, 48};
        Thread() {
            const auto id = reinterpret_cast<uintptr_t>(this);
            AvsThreadLocal::bind(id);
            m.registerCurrentThread(id);
        }
        ~Thread() {
            m.unregisterCurrentThread();
            AvsThreadLocal::unbind(reinterpret_cast<uintptr_t>(this));
        }
    };
    static Property node(std::string name, std::vector<Property> children = {}) {
        Property p;
        p.name = std::move(name);
        p.children = std::move(children);
        return p;
    }
    static Property text(std::string name, std::string value) {
        auto p = node(std::move(name));
        p.type = 11;
        p.value.assign(value.begin(), value.end());
        p.value.push_back(0);
        return p;
    }
    static OriginalGameTables generated() {
        OriginalGameTables t;
        t.itemCounts.fill(1);
        ResidentFixture::tables(t);
        t.fonts = FontFixture::table();
        populate(t);
        return t;
    }

  public:
    static void populate(OriginalGameTables &t) {
        t.processes.rows = {{0, 4, OriginalProcessTable::bootFactory},
                            {3, 4, OriginalProcessTable::testFlowFactory},
                            {38, 4, OriginalProcessTable::mainTestFactory},
                            {39, 4, 0x100022f0},
                            {40, 4, 0x10002380},
                            {41, 4, 0x10002410},
                            {43, 4, 0x100024f0},
                            {44, 4, OriginalProcessTable::screenFactory},
                            {45, 4, OriginalProcessTable::colorFactory},
                            {63, 4, OriginalTestSound::factory}};
        auto &sound = t.test.sound;
        sound.title = sound.question = sound.yes = sound.no = sound.slash = "AB";
        sound.saving = sound.unchanged = "AB";
        sound.rows.fill("AB");
        sound.rows[5].clear();
        sound.percent.fill("AB");
        sound.scale.fill("AB");
        sound.phase.fill("AB");
        sound.masks = {15,3,15,19,28};
        for (auto &lines : sound.help) lines = {"AB","AB"};
        t.test.screen = t.test.color = {"AB", {"AB", "AB"}};
        t.test.screenSprite = "tile";
        auto &io = t.test.io;
        io.menuMask = 19;
        io.outputMask = 28;
        io.title = io.resumed = io.base = io.input = io.output = io.blocker = io.inputOff =
            io.outputOff = "AB";
        io.help.fill("AB");
        io.inputHelp.fill("AB");
        io.outputHelp.fill("AB");
        io.inputs.fill("AB");
        auto &l = io.lamps;
        l.title = l.subtitle = l.on = l.off = "AB";
        l.mask = 19;
        l.help.fill("AB");
        l.channels.fill("AB");
        l.rows.fill("AB");
        l.rows[3].clear();
        l.groups = {0, 0, 0, 2, 2, 2, 1, 1, 1, 3, 3, 3, 4, 4, 4};
        for (int i = 0; i < 6; ++i)
            io.entries[i] = {i == 4 ? INT32_MIN : i == 5 ? INT32_MAX : 40 + i, i == 4 ? "" : "AB"};
        t.test.colorless = "AB";
        constexpr uint8_t masks[] = {4, 6, 2, 3, 1, 5, 7};
        for (unsigned i = 0; i < 7; ++i) {
            auto &channel = t.test.channels[i];
            channel.label = "AB";
            for (unsigned j = 0; j < 3; ++j)
                channel.rgb[j] = (masks[i] >> (2 - j)) & 1;
        }
        t.test.menus = {originalTestEntries(0), originalTestEntries(1)};
        t.test.title = t.test.resumedTitle = "AB";
        t.test.help.fill("AB");
        for (auto &rows : t.test.menus)
            for (auto &r : rows)
                if (!r.label.empty())
                    r.label = "AB";
        t.controls.mainMenuEnabled = 19;
        for (unsigned n = 0; n < 5; ++n)
            t.controls.buttons[n] = {"tile", int32_t(120 + 64 * n), 700};
    }
    struct Result {
        uint32_t frames = 0, glyphs = 0, buttons = 0, emptyFrames = 0;
    };
    using Inspect = std::function<void(const BootFrame &)>;
    static Result readOnly(const Path &root, OriginalDisplay &display,
                           std::shared_ptr<OriginalFontDevice> fonts, Inspect inspect,
                           bool flow = false) {
        return exercise(root, {}, display, std::move(fonts), std::move(inspect), flow);
    }
    static Result temporary(const Path &base, OriginalDisplay &display,
                            std::shared_ptr<OriginalFontDevice> fonts, Inspect inspect,
                            bool flow = false, bool soundFlow = false) {
        namespace fs = std::filesystem;
        check(fs::create_directory(base), __LINE__);
        const auto root = base / "game", backup = base / "backup";
        struct Files {
            Path root, backup;
            ~Files() {
                std::error_code ec;
                FontFixture::remove(root);
                ResidentFixture::remove(root);
                for (const auto &p : {root, backup})
                    for (const auto &file :
                         {p / "dev/nvram/rb_book.xml", p / "dev/nvram/rb_sound.xml", p / "dev/nvram", p / "dev", p})
                        fs::remove(file, ec);
                fs::remove(root.parent_path(), ec);
            }
        } files{root, backup};
        check(fs::create_directories(root / "dev/nvram"), __LINE__);
        FontFixture::install(root);
        ResidentFixture::install(root);
        const auto original = OriginalCabinet::encodeBook({1, 2, 3, 4});
        {
            std::ofstream f(root / "dev/nvram/rb_book.xml", std::ios::binary);
            f.write(reinterpret_cast<const char *>(original.data()), original.size());
            check(f.good(), __LINE__);
        }
        const auto initialSound = OriginalCabinet::encodeSound({5,0,0,0,12,0,0,0,17});
        if (soundFlow) {
            std::ofstream file(root / "dev/nvram/rb_sound.xml",std::ios::binary);
            file.write(reinterpret_cast<const char *>(initialSound.data()),initialSound.size());
            check(file.good(),__LINE__);
        }
        auto result = exercise(root, backup, display, std::move(fonts), std::move(inspect), flow,soundFlow);
        if (soundFlow) {
            check(readFile((backup / "dev/nvram/rb_sound.xml").string()) == initialSound,__LINE__);
            check(readFile((root / "dev/nvram/rb_sound.xml").string()) ==
                  OriginalCabinet::encodeSound({7,0,0,0,14,0,0,0,15}),__LINE__);
        }
        check(readFile((backup / "dev/nvram/rb_book.xml").string()) == original, __LINE__);
        check(readFile((root / "dev/nvram/rb_book.xml").string()) ==
                  OriginalCabinet::encodeBook({9, 0, 0, 0}),
              __LINE__);
        check(!fs::exists(root / "dev/nvram/rb_clog.xml"), __LINE__);
        return result;
    }

  private:
    static Result exercise(const Path &root, const Path &backup, OriginalDisplay &display,
                           std::shared_ptr<OriginalFontDevice> fonts, Inspect inspect, bool flow, bool soundFlow = false) {
        const bool original = backup.empty();
        Thread thread;
        auto &d = thread.d;
        auto &m = thread.m;
        auto image = importAvsBootConfig();
        image[88] = 2;
        std::copy_n("posix=0", 8, image.begin() + 412);
        std::copy_n("fs", 3, image.begin() + 669);
        std::copy_n("./dev/nvram", 12, image.begin() + 686);
        image[1217] = 0;
        auto plan = planAvsThreadBootstrap(image, 3);
        AvsArena arena(0x1000000);
        AvsFilesystemResources resources(d, m, image, arena);
        AvsBlockHeap heap(d, m, arena.tail(), AvsBlockHeap::Kind::privateHeap);
        AvsAlarms alarms(d, 8, 8);
        AvsNativeWorkerPool workers(plan, m);
        AvsTasks tasks(d, workers, plan);
        AvsResourcePool events(d, 24, 10);
        AvsBootClock clock(d, m, alarms, image, AvsBootClock::nativeSources(0));
        AvsNativeFilesystem files(resources, d, m, alarms, heap, root);
        check(runAvsFilesystemBoot(image, files) == 0, __LINE__);
        AvsBootEnvironment env(heap, false);
        OriginalLauncher launcher(files, env, {}, backup);
        auto now = [&clock] { return clock.milliseconds(1); };
        Ea3Bookkeeping::IO io;
        io.read = [](unsigned) -> std::optional<Bytes> { return std::nullopt; };
        Ea3Bookkeeping books(d, m, events, heap, tasks, now, std::move(io));
        Ea3Bootstrap boot(heap);
        auto cfg =
            node("ea3", {node("soft", {text("model", "MBR"), text("dest", "J"), text("spec", "A"),
                                       text("rev", "A"), text("ext", "2019121100")}),
                         node("id", {text("pcbid", "00"), text("hardid", "fixture"),
                                     text("accountid", "fixture")})});
        boot.configure(cfg, env);
        boot.loadDebugLists(cfg);
        boot.publishProfile(env);
        boot.prepareServiceUrl();
        auto &registry = boot.startXrpc(d, m, now);
        registry.registerProtocol();
        registry.registerModules();
        Ea3ClientSetup::Arguments args{};
        args.text[0] = "00";
        args.text[10] = "ascii";
        args.words[5] = 256;
        Ea3PrimaryClient client(d, m, events, tasks, heap, args, true, now);
        auto enable = node("enable");
        enable.type = 3;
        enable.value = {1};
        const auto settings =
            node("ea3", {node("eacoin", {enable}), node("pos", {node("eacoin")})});
        Ea3Eacoin coin(
            d, m, events, tasks, heap, client, registry, settings,
            [](AvsArenaSpan) -> std::optional<PropertyDocument> { return std::nullopt; },
            [] { return false; }, true);
        const auto tables =
            original
                ? OriginalGameTables::read(readFile((root / "modules/reflecbeat.dll").string()))
                : generated();
        OriginalGameData data([](size_t n) { return std::make_unique<uint8_t[]>(n); });
        OriginalCabinet::Services cabinet;
        cabinet.clock = now;
        cabinet.calendar = []() { return std::nullopt; };
        cabinet.book = [&](auto cmd, uint32_t a, uint32_t b) { books.command(cmd, a, b); };
        cabinet.read = [&](auto key) -> std::optional<PropertyDocument> {
            if (key == OriginalCabinet::Record::book ||
                (soundFlow && key == OriginalCabinet::Record::sound))
                return launcher.readGameRecord(key);
            return std::nullopt;
        };
        cabinet.writeOptions = [](auto) { return false; };
        cabinet.reloadOptions = [] { return -15; };
        data.construct(tables, 0, now);
        data.initialize(tables, now, [] { return std::nullopt; }, {}, &cabinet);
        auto stream = OriginalRandom::seeded(32);
        data.finish(tables, stream);
        const auto path = (root / "dev/nvram/rb_book.xml").string();
        const auto before = readFile(path);
        auto access = data.testCabinet();
        OriginalCabinet::BookRecord record;
        std::copy_n(access.record.data + 244, 4, record.begin());
        check(before == OriginalCabinet::encodeBook(record), __LINE__);
        OriginalBm2d bm;
        bm.start(d, m, display, {});
        bm.startResidents(tables, files, tasks);
        check(!bm.residents().state().error, __LINE__);
        bm.startFonts(tables.fonts, files.registry(), std::move(fonts));
        check(bm.fonts().state().uploaded, __LINE__);
        Result result;
        const auto create =
            OriginalTestMain::bind(tables, 0, data, clock, books, coin, launcher, bm);
        check(bool(create) && readFile(path) == before && !bm.state().primitiveBytes, __LINE__);
        for (unsigned run = 0; run < 2; ++run) {
            if (!original) {
                std::fill_n(access.record.data + 244, 4, 0);
                access.record.data[244] = uint8_t(8 + run);
            }
            if (flow) {
                std::array<uint8_t, 760> render{};
                std::fill(render.begin() + 736, render.end(), 0x71);
                unsigned dataResets = 0, networkCalls = 0, soundWrites = 0;
                OriginalCabinetInput input;
                OriginalProcesses processes;
                ProcessRig::start(processes, tables.processes,
                                  {create,
                                   [&] {
                                       data.resetSession(tables, now, [] { return std::nullopt; });
                                       ++dataResets;
                                   },
                                   [&] { ++networkCalls; },
                                   [&] { return uint32_t(now()); },
                                   [] { return OriginalTestMain::Gates{}; },
                                   [] { return false; },
                                   {render.data(), render.size()},
                                   &tables.test,
                                   [&](uint32_t id) { bm.setDisplayCheck(id); },
                                   {nullptr, [&](const auto &bytes) {
                                       ++soundWrites;
                                       return launcher.writeTestSound(bytes);
                                   }, [] { return false; }}});
                check(!dataResets && !networkCalls && !bm.state().primitiveBytes, __LINE__);
                if (soundFlow) {
                    check(!original,__LINE__);
                    const auto *levels = access.record.data+200;
                    check(levels[0] == 5+run && levels[4] == 12+run && levels[8] == 17-run,__LINE__);
                    unsigned contact = 0;
                    auto frame = [&](bool capture = false, int button = -1) {
                        bm.advanceBootFrame(0.016676668f);
                        CabinetControls::Sample sample{};
                        if (button >= 0) {
                            const auto &b = tables.controls.buttons[button];
                            sample.contacts[0] = {++contact,true,true,false,b.x+32,b.y+32};
                        }
                        check(processes.update({},input.advance(sample)),__LINE__);
                        const auto commands = processes.draw({},{});
                        auto batch = bm.composeTestFrame(commands.labels,commands.sprites,commands.geometry);
                        processes.finishFrame();
                        if (!capture) return;
                        check(!batch.glyphs.empty() && !batch.sprites.empty(),__LINE__);
                        if (inspect) inspect(batch);
                        ++result.frames;
                        result.glyphs += uint32_t(batch.glyphs.size());
                        result.buttons += uint32_t(batch.sprites.size());
                    };
                    auto tap = [&](int button, bool capture = false) {
                        frame(false,button);
                        frame(capture);
                    };
                    frame(); frame(); frame();
                    for (unsigned j=0; j<5; ++j) tap(1);
                    tap(4,true); // Attract
                    check(processes.contains(63),__LINE__);
                    tap(3);
                    tap(1,true); // Scale
                    frame();
                    tap(1,true); // Phase
                    frame();
                    tap(1,true); // Main
                    tap(3);
                    tap(1,true); // Woofer
                    tap(2);
                    tap(1); // Factory settings, leave unchanged
                    tap(1,!run);
                    if (run) tap(1,true);
                    check(!soundWrites && levels[0] == 5+run,__LINE__);
                    tap(4,true); // SAVE AND EXIT on pass 1, EXIT on pass 2
                    if (run) {
                        check(!soundWrites,__LINE__);
                        tap(2);
                        tap(4);
                    }
                    check(soundWrites == 1 && levels[0] == 6+run && levels[4] == 13+run &&
                          levels[8] == 16-run,__LINE__);
                    for (unsigned j=0; j<121; ++j) frame();
                    check(processes.contains(63),__LINE__);
                    frame();
                    check(!processes.contains(63) && soundWrites == 1,__LINE__);
                    frame();
                    check(processes.state().testReturns == 1,__LINE__);
                    for (unsigned j=0; j<6; ++j) tap(0);
                    tap(4);
                    check(!processes.state().active && !bm.state().primitiveBytes &&
                          processes.state().allocations == 37,__LINE__);
                    continue;
                }
                const auto prior = readFile(path);
                // Visit INPUT, LAMP and OUTPUT through I/O, return to main, visit
                // both display checks, then wrap up to GAME MODE.
                using Key = CabinetControls::Key;
                constexpr auto down = 1u << unsigned(Key::down), enter = 1u << unsigned(Key::enter),
                               service = 1u << unsigned(Key::service), up = 1u << unsigned(Key::up);
                constexpr auto left = 1u << unsigned(Key::left);
                constexpr uint8_t keys[] = {
                    0,     0,  0,    enter, 0,     enter,   0,     0,     0,     down,
                    enter, 0,  down, 0,     down,  0,       enter, 0,     0,     up,
                    0,     up, 0,    up,    enter, 0,       left,  enter, 0,     down,
                    enter, 0,  down, enter, 0,     service, 0,     down,  enter, 0,
                    0,     0,  up,   0,     up,    0,       up,    enter, 0};
                CabinetControls panel;
                for (uint32_t i = 0; i < std::size(keys); ++i) {
                    bm.advanceBootFrame(0.016676668f);
                    if (i == 7)
                        check(panel.pressPanel(88), __LINE__);
                    if (i == 40)
                        check(panel.pressPanel(91), __LINE__);
                    auto sample = panel.sample();
                    sample.keys = keys[i];
                    // Replay the second pass with the page's sprite centers.
                    // Keep cabinet SERVICE on its own input channel. The same
                    // Metal readback expectations must hold for both passes.
                    if (run && sample.keys >= (1u << unsigned(Key::up))) {
                        for (unsigned j=0; j<tables.controls.buttons.size(); ++j) {
                            if (!(sample.keys & (1u << (unsigned(Key::up) + j)))) continue;
                            const auto &b = tables.controls.buttons[j];
                            sample.contacts[j] = {i,true,true,false,b.x+32,b.y+32};
                        }
                        sample.keys = 0;
                    }
                    check(processes.update({}, input.advance(sample)), __LINE__);
                    const auto commands = processes.draw({}, {});
                    if (i >= 11 && i <= 17) {
                        const auto &state = processes.state();
                        check(state.ioPage == 41 && state.physicalIoUnavailable && !state.ioWatch &&
                                  commands.labels.size() == 33 && commands.sprites.size() == 3,
                              __LINE__);
                        if (i == 11)
                            check(state.lampRequestCount == 5, __LINE__);
                    }
                    auto batch =
                        bm.composeTestFrame(commands.labels, commands.sprites, commands.geometry);
                    std::memcpy(&batch.clearColor, render.data() + 736, 4);
                    check(dataResets == 1 && networkCalls == 1 && !commands.boot &&
                              batch.clearColor == 0xff000000u && render[740] == 0x71 &&
                              std::all_of(render.begin() + 744, render.end(),
                                          [](auto b) { return b == 0; }),
                          __LINE__);
                    if (i < 2)
                        check(readFile(path) == prior && !bm.state().primitiveBytes, __LINE__);
                    if (i == 2)
                        check(bm.state().primitiveBytes == 286720 && access.logWriteDeclined &&
                                  coin.state().test.lastAdmission == -15,
                              __LINE__);
                    if (i == 6 || i == 25)
                        check(processes.state().ioWatch &&
                                  processes.state().physicalIoUnavailable &&
                                  processes.state().ioPage == (i == 6 ? 40u : 43u),
                              __LINE__);
                    if (i == 8 || i == 28)
                        check(!processes.state().ioWatch && processes.state().ioPage == 39,
                              __LINE__);
                    if (i == 34 || i == 39)
                        check(bm.state().primitiveBytes == (i == 34 ? 122880u : 163840u), __LINE__);
                    processes.finishFrame();
                    if (i == 17) {
                        const auto &state = processes.state();
                        check(state.lampRequestCount == 6 && !state.ioPage, __LINE__);
                        for (unsigned j = 1; j < 6; ++j) {
                            const auto &request = state.lampRequests[j];
                            check(request.group == j - 1 && request.rgb == std::array<uint8_t, 3>{},
                                  __LINE__);
                        }
                    }
                    if (i == 35 || i == 40)
                        check(!bm.state().primitiveBytes, __LINE__);
                    if (i < 2 || i == 48) {
                        check(batch.clearOnly && batch.sprites.empty() && batch.glyphs.empty(),
                              __LINE__);
                        ++result.emptyFrames;
                    } else if (i == 6 || i == 7) {
                        check(!batch.clearOnly && batch.sprites.empty() && !batch.glyphs.empty(),
                              __LINE__);
                    } else if (i == 34 || i == 35) {
                        check(batch.sprites.size() == 1 && batch.geometry.triangles.size() == 12 &&
                                  batch.geometry.lines.empty() && !batch.glyphs.empty(),
                              __LINE__);
                    } else if (i == 39 || i == 40) {
                        check(batch.sprites.empty() && batch.geometry.triangles.size() == 1350 &&
                                  batch.geometry.lines.size() == 18 && !batch.glyphs.empty(),
                              __LINE__);
                    } else {
                        check(!batch.clearOnly && batch.sprites.size() == 3 &&
                                  !batch.glyphs.empty(),
                              __LINE__);
                    }
                    if (inspect)
                        inspect(batch);
                    ++result.frames;
                    result.glyphs += uint32_t(batch.glyphs.size());
                    result.buttons += uint32_t(batch.sprites.size());
                }
                const auto &status = processes.state();
                check(!status.active && !status.testActive && !status.admitted &&
                          status.testUpdates == 15 && status.testDraws == 15 &&
                          status.routed == 43 && status.testReturns == 3 && !status.ioWatch &&
                          !status.ioPage && status.unavailableOutputRequests == 1 &&
                          status.lastContact == 91 && !status.displayCheck &&
                          status.allocations == 37 && !bm.state().primitiveBytes &&
                          render[736] == 255,
                      __LINE__);
                continue;
            }
            auto owner = create();
            auto &page = *owner;
            page.initialize({});
            check(page.state().bookWritten == !original && access.logWriteDeclined &&
                      !page.state().resetResult,
                  __LINE__);
            check(bm.state().primitiveBytes == 286720, __LINE__);
            const auto initial = bm.state().progressLayers;
            OriginalCabinetInput input;
            auto frame = [&](uint8_t bits, bool resume) {
                bm.advanceBootFrame(0.016676668f);
                const auto request = page.update(input.advance({bits, false, false}), {}, resume);
                const auto commands = page.draw({}, false);
                auto batch = bm.composeTestFrame(commands.labels, commands.sprites);
                check(batch.sprites.size() == 3 && !batch.glyphs.empty(), __LINE__);
                for (const auto &sprite : batch.sprites) {
                    check(sprite.sheet == batch.sprites.front().sheet, __LINE__);
                    check(sprite.vertices[5].x - sprite.vertices[0].x == (original ? 64.f : 2.f),
                          __LINE__);
                }
                if (inspect)
                    inspect(batch);
                ++result.frames;
                result.glyphs += uint32_t(batch.glyphs.size());
                result.buttons += uint32_t(batch.sprites.size());
                return request;
            };
            check(frame(0, false).action == OriginalTestAction::none &&
                      page.state().queued == OriginalTestMain::Handler::menu,
                  __LINE__);
            check(coin.state().test.lastAdmission == -15 && coin.state().waiting &&
                      !coin.state().test.pending,
                  __LINE__);
            check(frame(1, false).action == OriginalTestAction::none && page.state().selected == 1,
                  __LINE__);
            check(frame(2, false).scene == 44 && !bm.state().primitiveBytes, __LINE__);
            check(frame(2, true).action == OriginalTestAction::none &&
                      bm.state().primitiveBytes == 286720,
                  __LINE__);
            check(bm.state().progressLayers != initial, __LINE__);
            page.exit();
            check(!bm.state().primitiveBytes, __LINE__);
        }
        if (original)
            check(readFile(path) == before, __LINE__);
        bm.stop();
        return result;
    }
};
} // namespace rb::test
