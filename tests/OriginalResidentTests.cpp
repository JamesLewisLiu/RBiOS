#include <cstring>
#include <cmath>
#include "OriginalDisplayRecorder.hpp"
#include "ResidentFixture.hpp"
#include "rb/AfpTimeline.hpp"
#include "rb/MusicSheet.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsImageFilesystem.hpp"
#include "rb/AvsNativeFilesystem.hpp"
#include "rb/AvsTasks.hpp"
#include "rb/AvsThreadLocal.hpp"
#include <algorithm>
#include <iostream>

namespace {
using namespace rb;
namespace fs = std::filesystem;
using Fixture = rb::test::ResidentFixture;
using Kind = AvsFilesystemResources::Kind;
void check(bool ok, int line) {
    if (!ok)
        throw Error("Resident test failed at line " + std::to_string(line));
}
#define CHECK(x) check(bool(x), __LINE__)
uint32_t word(const uint8_t *p) {
    uint32_t n;
    std::memcpy(&n, p, 4);
    return n;
}
struct Thread {
    AvsDescriptors descriptors{128};
    AvsMutexes mutexes{descriptors, 24};
    Thread() {
        auto identity = reinterpret_cast<uintptr_t>(this);
        AvsThreadLocal::bind(identity);
        mutexes.registerCurrentThread(identity);
    }
    ~Thread() {
        mutexes.unregisterCurrentThread();
        AvsThreadLocal::unbind(reinterpret_cast<uintptr_t>(this));
    }
};
struct Temporary {
    fs::path root;
    explicit Temporary(fs::path p) : root(std::move(p)) {
        CHECK(fs::create_directory(root));
        Fixture::install(root);
    }
    void write(const Bytes &bytes) const {
        std::ofstream f(root / "broken.ifs", std::ios::binary | std::ios::trunc);
        f.write(reinterpret_cast<const char *>(bytes.data()), std::streamsize(bytes.size()));
        CHECK(f);
    }
    ~Temporary() {
        std::error_code ec;
        fs::remove(root / "broken.ifs", ec);
        Fixture::remove(root);
        fs::remove(root, ec);
    }
};
constexpr int32_t err(uint32_t code) {
    return int32_t(0x80070000u | code);
}
void fileChecks(AvsNativeFilesystem &fsys, const Temporary &tmp, AvsBlockHeap &heap) {
    const auto baseline = heap.usage().usedBytes;
    auto &vfs = fsys.registry();
    const AvsMountRequest good{"/test", "/data/graphics_rb6/boot.ifs", "imagefs", ""};
    CHECK(fsys.mount({"/test", "not-virtual", "imagefs", ""}) == err(13));
    CHECK(fsys.mount({"/test", "/absent.ifs", "imagefs", ""}) == err(2));
    for (int offset : {0, 6, 16, 20, 36}) {
        auto bytes = Fixture::image(true);
        bytes[offset] ^= 128;
        tmp.write(bytes);
        CHECK(fsys.mount({"/test", "/broken.ifs", "imagefs", ""}) == err(5));
        CHECK(vfs.mountedCount() == 1 && heap.usage().usedBytes == baseline);
    }
    auto big = Fixture::image(true);
    big[12] = 64;
    tmp.write(big);
    CHECK(fsys.mount({"/test", "/broken.ifs", "imagefs", ""}) == err(12));
    auto shortFile = Fixture::image(true);
    shortFile.pop_back();
    tmp.write(shortFile);
    CHECK(fsys.mount({"/test", "/broken.ifs", "imagefs", ""}) == err(5));
    CHECK(fsys.mount(good) > 0 && fsys.mount(good) == err(17));
    CHECK(vfs.unmount("/") == err(16));
    std::unique_ptr<AvsMountedFile> a, b;
    std::string host;
    CHECK(vfs.convertPath("/test/magic", host) == err(95) && host.empty());
    CHECK(vfs.open("/test/tex", a) == err(21));
    CHECK(vfs.open("/test/Magic", a) == err(2));
    CHECK(vfs.open("/test/magic", a, 2) == err(95));
    CHECK(vfs.open("/test/3_a-b.xml", a) == 0 && vfs.open("/test/3_a-b.xml", b) == 0);
    CHECK(a->descriptor() != b->descriptor() && vfs.unmount("/test") == err(16));
    AvsFileStat st;
    CHECK(a->stat(st) && st.size == 7 && st.type == 2 && st.links == 1 && st.permissions == 0444);
    CHECK(st.createdMilliseconds == -7 && st.modifiedMilliseconds == -7 &&
          st.accessedMilliseconds == -7);
    Bytes bytes(10, 255);
    CHECK(a->readv({{bytes.data(), 3}, {bytes.data() + 3, 6}}) == 7);
    CHECK(bytes == Bytes({0, 1, 2, 3, 4, 5, 6, 255, 255, 255}));
    CHECK(a->read(bytes.data(), 1) == 0 && b->read(bytes.data(), 2) == 2);
    CHECK(a->seek(-3, 2) == 4 && a->seek(-5, 1) == err(22) && a->seek(0, 1) == 4);
    CHECK(b->seek(4, 1) == 6 && b->read(bytes.data(), 3) == 1 && bytes[0] == 6);
    CHECK(a->read(bytes.data(), 1) == 1 && bytes[0] == 4 && a->seek(90, 0) == 90 &&
          a->read(bytes.data(), 3) == 0);
    CHECK(a->close() == 0 && a->read(bytes.data(), 1) == err(9) && b->close() == 0);
    auto archive = vfs.readImage("/test");
    CHECK(vfs.unmount("/test") == 0 && heap.usage().usedBytes == baseline);
    CHECK(archive.read("_3__a_Db_Exml") == Bytes({0, 1, 2, 3, 4, 5, 6}));
    CHECK(AvsImageFilesystem::memberPath("_1/__x_A_B_C_D_E_F_G_H") == "/1/_x $+-.:@~");
}
size_t compare(AvsNativeFilesystem &files, const OriginalGameTables &tables) {
    size_t checked = 0;
    for (const auto &row : tables.residents) {
        if (row.group != 0 && row.group != 2)
            continue;
        const auto path = "/data/graphics_rb6/" + row.name;
        CHECK(files.mount({"/check", path, "imagefs", ""}) > 0);
        auto &vfs = files.registry();
        const auto mounted = vfs.readImage("/check");
        CHECK(vfs.unmount("/check") == 0);
        auto original = IfsArchive(readFile((files.root() / path.substr(1)).string()));
        CHECK(original.entries().size() == mounted.entries().size());
        for (const auto &entry : original.entries()) {
            CHECK(original.read(entry.path) == mounted.read(entry.path));
            ++checked;
        }
    }
    return checked;
}
void records(const OriginalBm2d &bm, const rb::test::DisplayRecorder &gpu, bool original) {
    const auto &owner = bm.residents();
    const auto &state = owner.state();
    const auto *rows = bm.inspect(OriginalBm2d::Image::resources).data;
    CHECK(state.listReady && state.firstGroup && state.secondGroup && !state.error);
    CHECK(state.tasks == state.joined && state.mounts == state.unmounts &&
          state.mounts == state.packages);
    CHECK(gpu.sheets.size() == state.packages && bm.heap(true).stats().used == state.utilityUsed);
    size_t k = 0;
    for (uint32_t i = 0; i < state.packages; ++i) {
        const auto *row = rows + 792 * i;
        const auto id = state.packageIds.at(i);
        const auto &package = owner.package(id);
        const auto group = word(row + 4);
        CHECK(word(row) == i && group == (i + 1 == state.packages ? 2u : 0u));
        CHECK(word(row + 780) == (!original && i == 0 ? 2u : 1u) && word(row + 784) == 2 &&
              word(row + 788) == id);
        CHECK(std::strcmp(reinterpret_cast<const char *>(row + 8),
                          reinterpret_cast<const char *>(row + 264)) == 0);
        CHECK("/afp" + std::to_string(i) + reinterpret_cast<const char *>(row + 8) ==
              reinterpret_cast<const char *>(row + 520));
        const auto sheet = package.residentSheet();
        auto found = std::find_if(gpu.sheets.begin(), gpu.sheets.end(),
                                  [&](const auto &e) { return ((e.first >> 15) & 255) == i + 1; });
        CHECK(found != gpu.sheets.end() && found->second == sheet.bgra);
        if (i == 0) {
            const auto image = owner.bitmap(original ? "error_line1" : "tile");
            CHECK(image.sheet == found->first && image.id && image.name);
            CHECK(image.width == (original ? 700u : 2u) && image.height == (original ? 186u : 2u));
            CHECK(image.uv[0] == (original ? 1.f / 1024 : 0.f) &&
                  image.uv[3] == (original ? 415.f / 1024 : 1.f));
            if (original) {
                const auto &t = package.texture("error_line1");
                const auto source = std::find_if(
                    package.textures().begin(), package.textures().end(),
                    [&](const auto &candidate) { return candidate.nameCP932 == t.nameCP932; });
                CHECK(source != package.textures().end());
                std::cout << "bitmap " << (source - package.textures().begin()) << ' '
                          << sheet.width << ' ' << sheet.height;
                for (auto value : t.uvRect)
                    std::cout << ' ' << value * 2;
                std::cout << ' ' << image.id << ' ' << image.sheet << ' ' << image.width << ' '
                          << image.height;
                for (const auto &coord : image.uv)
                    std::cout << ' ' << word(reinterpret_cast<const uint8_t *>(&coord));
                std::cout << '\n';
            }
            bool missing = false;
            try {
                owner.bitmap("not-a-resident-name");
            } catch (const Error &) {
                missing = true;
            }
            CHECK(missing);
        }
        if (original)
            std::cout << "row " << state.rows[i] << ' ' << group << ' ' << id << ' ' << found->first
                      << ' ' << package.textures().size() << ' ' << package.movies().size();
        for (const auto &movie : package.movies()) {
            auto handle = state.streamIds.at(k);
            const auto *stream = bm.stream(uint32_t(k));
            const auto &timeline = owner.timeline(handle);
            CHECK(timeline.root && !timeline.root->frames.empty());
            CHECK(word(stream + 4) == handle && word(stream + 8) && word(stream + 16));
            const auto *base = bm.heap(true).base();
            const auto bytes = AfpTimeline::prepare(package.movieBytes(movie.name),
                                                    package.bitStreamBytes(movie.name));
            CHECK(std::memcmp(base + word(stream + 8), bytes.bytes.data(), bytes.bytes.size()) ==
                  0);
            CHECK(movie.name == reinterpret_cast<const char *>(base + word(stream + 16)));
            if (original)
                std::cout << ' ' << movie.shapes.size() << ' ' << handle;
            ++k;
        }
        if (original)
            std::cout << '\n';
    }
    CHECK(k == state.streams && !word(bm.stream(uint32_t(k)) + 4));
    if (original)
        std::cout << "totals " << state.members << ' ' << state.images << ' ' << state.geometry
                  << ' ' << state.rootFrames << ' ' << state.sheetBytes << ' ' << state.utilityUsed
                  << '\n';
    else {
        CHECK(k == 1 && state.packages == 2 && state.reused == 1 && state.rootFrames == 1);
        CHECK(gpu.sheets.begin()->second ==
              Bytes({1, 2, 3, 255, 4, 5, 6, 255, 7, 8, 9, 255, 10, 11, 12, 255}));
    }
}
void run(const fs::path &root, const Temporary *tmp) {
    Thread t;
    auto image = importAvsBootConfig();
    std::copy_n("posix=0", 8, image.begin() + 412);
    image[686] = image[1217] = 0;
    AvsArena arena(0x300000);
    AvsFilesystemResources resources(t.descriptors, t.mutexes, image, arena);
    AvsBlockHeap heap(t.descriptors, t.mutexes, arena.tail(), AvsBlockHeap::Kind::privateHeap);
    AvsAlarms alarms(t.descriptors, 2, 2);
    AvsThreadBootstrapPlan plan;
    plan.threadCount = plan.initialCount = 4;
    plan.minimumStack = 4096;
    plan.maximumStack = 131072;
    plan.workerStack = 65536;
    plan.affinityMask = 3;
    AvsNativeWorkerPool workers(plan, t.mutexes);
    AvsTasks tasks(t.descriptors, workers, plan);
    std::unique_ptr<AvsMountedFile> held;
    for (int pass = 0; pass < (tmp ? 4 : 1); ++pass) {
        AvsNativeFilesystem files(resources, t.descriptors, t.mutexes, alarms, heap, root);
        CHECK(runAvsFilesystemBoot(image, files) == 0 && files.registry().mountedCount() == 1);
        OriginalGameTables tables;
        if (tmp) {
            Fixture::tables(tables);
            if (!pass)
                fileChecks(files, *tmp, heap);
            if (pass == 1)
                tables.residents[5].name = "absent.ifs";
            if (pass == 2) {
                const auto b = Fixture::image(true, false);
                std::ofstream f(root / "data/graphics_rb6/boot.ifs",
                                std::ios::binary | std::ios::trunc);
                f.write(reinterpret_cast<const char *>(b.data()), std::streamsize(b.size()));
                CHECK(f);
            }
            if (pass == 3)
                tables.residents[1].name = "missing.ifs";
        } else {
            tables = OriginalGameTables::read(readFile((root / "modules/reflecbeat.dll").string()));
            CHECK(compare(files, tables) == 482);
        }
        rb::test::DisplayRecorder gpu(3);
        gpu.order = "WGDPTB";
        gpu.data = OriginalDeviceSetup::prepare(true, 0);
        OriginalBm2d bm;
        bm.start(t.descriptors, t.mutexes, gpu, {});
        bm.startResidents(tables, files, tasks);
        const auto &res = bm.residents().state();
        if (!tmp) {
            OriginalProcesses::Draw commands;
            auto &effect = commands.effects[0];
            effect = {1,384,680,1.f,1.f,true,true};
            BootFrame frame;
            frame.clearOnly = true;
            bm.appendTouchEffects(frame, commands);
            CHECK(!frame.clearOnly && frame.sprites.size() == 4);
            CHECK(!frame.sprites[0].additive && frame.sprites[1].additive);
            CHECK(frame.sprites[0].vertices[0].x == 333.5f);
            CHECK(frame.sprites[0].vertices[0].y == 629.5f);
            const auto initial = frame.sprites;
            for (unsigned i = 1; i <= 120; ++i) {
                frame.sprites.clear();
                effect.elapsed = i;
                bm.appendTouchEffects(frame, commands);
                CHECK(!frame.sprites.empty());
                for (const auto &sprite : frame.sprites) CHECK(gpu.sheets.count(sprite.sheet));
                if (i == 1) CHECK(frame.sprites[0].vertices[0].x != initial[0].vertices[0].x);
                if (i % 60 == 0) {
                    CHECK(frame.sprites.size() == initial.size());
                    for (size_t j = 0; j < initial.size(); ++j)
                        CHECK(!std::memcmp(frame.sprites[j].vertices.data(), initial[j].vertices.data(),
                                           sizeof(initial[j].vertices)));
                }
            }
            frame.sprites.clear();
            for (unsigned i = 1; i < commands.effects.size(); ++i)
                commands.effects[i] = {i+1, 100, 200, 0.5f, 0.5f, true, true, 60};
            bm.appendTouchEffects(frame, commands);
            CHECK(frame.sprites.size() == 60);
            CHECK(frame.sprites[0].vertices[0].color == 0xffffffff);
            CHECK(frame.sprites[4].vertices[0].color == 0x80ffffff);
            CHECK(frame.sprites[4].vertices[0].x == 74.5f && frame.sprites[4].vertices[0].y == 174.5f);
        }
        if (!tmp) {
            CHECK(tables.guestUnlocks.size() == 12);
            CHECK(tables.guestUnlocks.front().song == 691 && tables.guestUnlocks.back().song == 842);
            CHECK(tables.cardFonts.style(0,0) == 10 && tables.cardFonts.style(1,4) == 9);
            CHECK(tables.cardFonts.style(0,2) == 19 && tables.cardFonts.style(1,2) == 18);
            CHECK(!tables.cardFonts.initial[0].empty() && !tables.cardFonts.initial[1].empty());
            CHECK(tables.cardFonts.initial[0] != tables.cardFonts.initial[1]);
            const auto pages = OriginalProcesses::License::read(files,tables,[](uint32_t){return 1u;},false);
            CHECK(!pages.empty() && !pages.front().empty() && files.registry().mountedCount() == 1);
            CHECK(pages.front().front().color == 0xff000000 && pages.front().front().x == 384);
            const auto extras = OriginalProcesses::License::read(files,tables,[](uint32_t){return 0u;},true);
            CHECK(extras.size() == 1 && extras.front().size() == 3);
            CHECK(extras[0][0].y == 119 && extras[0][2].y == 167);
            CHECK(pages.front().front().style == 6 && pages.front().front().centered);
            OriginalProcesses::PostCaution post{};
            bm.bindPostCautionGraphics(post,tables,files);
            for (auto row : OriginalProcesses::PostCaution::mode) CHECK(post.load(row));
            CHECK(post.loadCharacter(0) && !post.loadCharacter(86));
            post.bind(23);
            post.bindMode(true);
            post.bindUnlocks();
            post.bindMode(false);
            CHECK(post.hasModeInfo(1) && post.smallModeInfo(1) == "mode_info_s_00");
            post.release(23);
            for (auto row : OriginalProcesses::PostCaution::tutorial) CHECK(post.load(row));
            post.bind(27);
            auto tutorial = OriginalProcesses::PostCaution::readTutorial(files.registry(),41000);
            CHECK(tutorial->chart.version == 20 && tutorial->chart.durationMs == 116757);
            CHECK(tutorial->objects.size() == 70 && tutorial->options.seed == 41000);
            CHECK(tutorial->counts.objects[0]+tutorial->counts.objects[1] == 70);
            CHECK(!tutorial->initialObjects.empty());
            {
                OriginalCabinet::Services services;
                services.read = [](auto) { return std::nullopt; };
                services.book = [](auto,uint32_t,uint32_t) {};
                services.clock = [] { return 0; };
                services.calendar = [] { return std::nullopt; };
                services.writeOptions = [](auto) { return false; };
                services.reloadOptions = [] { return -15; };
                OriginalGameData data([](size_t n) { return std::make_unique<uint8_t[]>(n); });
                const auto clock = [] { return 41000; };
                auto random = OriginalRandom::seeded(123);
                data.construct(tables,0,clock);
                data.initialize(tables,clock,[] { return std::nullopt; },{},&services);
                data.finish(tables,random);
                data.prepareTutorialStage(tables,clock,random,13);
                const auto ctl = data.startTutorialController(tables,*tutorial,random);
                ctl->setupStage(999);
                CHECK(ctl->routeState[0] == 41 && ctl->routeState[2] == 3157);
                post.bindTutorialMovies(*ctl);
                post.bindTutorialPanel();
                post.bindTutorialReady();
                post.bindTutorialDamage(ctl->movieSettings[0]);
                post.bindTutorialCombo();
                post.bindTutorialLines(ctl->movieSettings[0]);
                CHECK(ctl->framePackage == 92 && !ctl->frameTitle.empty());
                CHECK(ctl->framePlayers[1].portrait == "characard_s_008");
                CHECK(ctl->framePlayers[1].offset[1] == -10 && !ctl->framePlayers[0].text[0].empty());
                post.bindTutorialFrame(*ctl);
                CHECK(ctl->backgroundPackage == 98);
                post.bindTutorialBackground(ctl->backgroundPackage);
                const auto originalProgress = bm.createProgressLayers();
                const auto handle = post.createTutorialLayer();
                CHECK(bm.state().progressLayers == originalProgress);
                bm.setProgressEnabled(false);
                CHECK(handle && bm.state().tutorialLayer == handle && bm.state().primitiveBytes == 120);
                CHECK(!ctl->centerTop && !ctl->hideOpponentTop && ctl->topAssist);
                for (unsigned i = 0; i < 4; ++i)
                    post.bindTutorialChip(i,ctl->movieSettings[0],i < 2 ? 128 : 640,i%2 ? 431 : 871);
                post.bindTutorialScore(ctl->movieSettings[0]);
                CHECK(post.bindTutorialGauges() > 0);
                for (unsigned i = 0; i < 10; ++i) post.bindTutorialJR(i,ctl->movieSettings[i/5]);
                for (const char *grade : {"just","great","good","keep","miss"}) {
                    const auto name = std::string("cl_gauge_judge_")+grade;
                    post.bindGaugePart(name,name);
                    post.bindGaugePart(name+"_0001","cl_gauge_judge_as_00");
                }
                post.bindGaugePart("cl_gauge_ars","cl_gauge_ars_as_white_00");
                post.bindGaugePart("cl_gauge_ar_as_001","cl_gauge_ar_as_white_00");
                post.bindGaugePart("cl_gauge_ar_per","cl_gauge_ar_per_white");
                post.bindShutter();
                post.activateTutorialLayers(4,true);
                post.hideTutorialLongSprites();
                post.resetTutorialMovies(6,1);
                post.startTutorialReady();
                post.updateTutorialDisplay(1,0);
                CHECK(post.tutorialPromptsDone() && !post.tutorialMovieEnded());
                for (unsigned movie : {5,9,6,10}) CHECK(!post.tutorialEffectEnded(movie,0));
                // Four base attachments and the first JR slot per side at frame zero.
                CHECK(post.updateTutorialGauges({}) == 0x21f);
                post.resetTutorialMovies(7,2);
                const auto lines = OriginalProcesses::PostCaution::comboLines(*tutorial);
                CHECK(lines[0].x >= 0 && lines[5].x >= 0);
                post.positionComboLines(lines);
                const auto beforeTutorial = gpu.sheets.size();
                std::array<bool,4> ended{};
                for (unsigned tick = 0; tick < 205; ++tick) {
                    post.updateTutorialDisplay(std::min(100u,2*tick+1),tick);
                    if (tick >= 74) {
                        const auto ready = post.advanceReady(tick-74);
                        CHECK(ready.count == 131 && ready.index == tick-74);
                    }
                    unsigned i = 0;
                    for (unsigned movie : {5,9,6,10}) {
                        if (!ended[i]) ended[i] = post.tutorialEffectEnded(movie,tick);
                        ++i;
                    }
                    BootFrame display;
                    bm.appendTutorial(display);
                    CHECK(!display.sprites.empty() && gpu.sheets.size() > beforeTutorial);
                    for (const auto &sprite : display.sprites)
                        for (const auto &v : sprite.vertices) {
                            CHECK(std::isfinite(v.x) && std::isfinite(v.y) && v.rhw > 0);
                            CHECK(v.u >= -0.001f && v.u <= 1.001f && v.v >= -0.001f && v.v <= 1.001f);
                        }
                    BootFrame duplicate;
                    bm.appendTutorial(duplicate);
                    CHECK(duplicate.sprites.empty());
                }
                CHECK(std::all_of(ended.begin(),ended.end(),[](bool done) { return done; }));
                for (unsigned i = 0; i < 134; ++i)
                    CHECK(post.createTutorialLongSprite(i < 102 ? i%3 : 3) == i+1);
                for (unsigned i = 1; i <= 192; ++i) CHECK(post.createTutorialSpark() == i);
                const auto progress = bm.createProgressLayers();
                CHECK(progress[0] != handle && progress[1] != handle);
                bm.setProgressEnabled(false);
                CHECK(bm.state().tutorialLayer == handle && bm.state().primitiveBytes == 120);
                CHECK(TutorialController::decodeLabel(ctl->frameTitle) == u"\u30c1\u30e5\u30fc\u30c8\u30ea\u30a2\u30eb");
                CHECK(!TutorialController::decodeLabel(ctl->songTitle).empty());
                for (const auto &player : ctl->framePlayers)
                    for (const auto &label : player.text) (void)TutorialController::decodeLabel(label);
                for (const auto &timeline : ctl->timelines) CHECK(timeline);
                CHECK(ctl->cpus[0].difficulty == 18 && ctl->cpus[1].difficulty == 16);
                CHECK(ctl->cpus[0].entries.size()+ctl->cpus[1].entries.size() == 70);
                CHECK(ctl->battle.lifeFloor == 100 && ctl->battle.maxGauge[0] == 10000);
                CHECK(ctl->players[0].totalEvents == 93 && ctl->players[1].extraEvents == 58);
            }
            post.release(27);
            CHECK(!bm.state().tutorialLayer && !bm.state().primitiveBytes);
            const auto beforeOpening = gpu.sheets.size();
            for (auto row : OriginalProcesses::PostCaution::opening) CHECK(post.load(row));
            post.bind(24);
            size_t openingSprites = 0;
            for (unsigned tick = 0; tick < 500; ++tick) {
                if (tick == 344) post.openingSelect();
                if (tick == 475) post.highlight(1);
                BootFrame opening;
                bm.appendOpening(opening);
                openingSprites += opening.sprites.size();
                if (tick == 344) CHECK(!post.openingArea(3).bounds[1]);
                if (tick == 480) {
                    CabinetControls::Contacts contacts{};
                    for (unsigned i = 0; i < 4; ++i) {
                        const int x[] = {384,164,604,384};
                        contacts[0] = {1,true,true,false,x[i],i == 3 ? 1119 : 810,false};
                        for (unsigned j = 0; j < 4; ++j)
                            CHECK(post.openingArea(j).press(contacts).has_value() == (i == j));
                    }
                }
                for (const auto &sprite : opening.sprites) CHECK(gpu.sheets.count(sprite.sheet));
            }
            CHECK(openingSprites && gpu.sheets.size() > beforeOpening);
            post.release(24);
            CHECK(gpu.sheets.size() == beforeOpening && files.registry().mountedCount() == 1);
            OriginalProcesses::Caution caution{};
            bm.bindCautionGraphics(caution,tables,files);
            const auto beforeCaution = gpu.sheets.size();
            CHECK(!caution.load(28));
            CHECK(caution.load(27) && caution.load(28));
            CHECK(files.registry().mountedCount() == 1);
            caution.bind();
            caution.cue(13);
            size_t submitted = 0;
            for (unsigned tick = 0; tick < 164; ++tick) {
                BootFrame frame;
                bm.appendCaution(frame);
                submitted += frame.sprites.size();
                for (const auto &sprite : frame.sprites) CHECK(gpu.sheets.count(sprite.sheet));
            }
            CHECK(submitted && gpu.sheets.size() > beforeCaution);
            caution.release();
            CHECK(gpu.sheets.size() == beforeCaution);
            for (unsigned language : {0u,2u}) {
                OriginalProcesses::CardEntry card{};
                bm.bindCardGraphics(card,tables,files,language);
                CHECK(!card.load(20));
                for (const auto row : OriginalProcesses::CardEntry::rows) {
                    CHECK(card.load(row));
                    CHECK(files.registry().mountedCount() == 1);
                }
                card.bindIntro();
                card.bindNewMovies();
                card.hideMenuObject(false,3,"te_f_06");
                card.bindSecondMovies();
                card.bindNameMovies();
                card.bindStartMovies();
                card.bindCommonMovies();
                card.bindCommonGrade();
                card.hideStartObject(2,"paseli_rogo");
                card.bindMatchMovies(false);
                card.bindMatchMovies(true);
                card.hideMenuObject(true,0,"te_h_05");
                for (unsigned slot = 5; slot < 11; ++slot) card.setNewMovieParam(slot,0x80000001u);
                for (auto id : OriginalProcesses::CardFonts::menuIds) {
                    const auto &entry = tables.cardFonts.menu[id];
                    CHECK(entry.pool == unsigned(id != 7 && id != 40 && id != 43 && id != 44 && id != 52 && id != 56));
                    CHECK(!entry.text[0].empty() && !entry.text[1].empty());
                }
                for (const auto &pair : tables.cardFonts.intro)
                    CHECK(!pair[0].empty() && !pair[1].empty() && pair[0] != pair[1]);
                const auto beforeCard = gpu.sheets.size();
                for (unsigned slot : {0,1}) {
                    card.cueIntro(slot);
                    size_t introSprites = 0;
                    for (unsigned tick = 0; tick < 120; ++tick) {
                        card.drawIntro();
                        BootFrame introFrame;
                        bm.appendCardIntro(introFrame);
                        introSprites += introFrame.sprites.size();
                        for (const auto &sprite : introFrame.sprites) CHECK(gpu.sheets.count(sprite.sheet));
                    }
                    CHECK(introSprites && gpu.sheets.size() > beforeCard);
                    CabinetControls::Contacts points{};
                    points[0] = {42,true,true,false,384,915,false};
                    CHECK(card.guestArea().press(points).has_value() == (slot == 0));
                    points[0].x = 264;
                    CHECK(!card.guestArea().press(points));
                    {
                        CHECK(!card.introFinished());
                        card.introOut();
                        unsigned ticks = 0;
                        while (!card.introFinished() && ticks < 120) {
                            BootFrame out;
                            card.drawIntro();
                            bm.appendCardIntro(out);
                            ++ticks;
                        }
                        CHECK(ticks == (slot ? 40u : 60u) && card.introFinished());
                        card.hideIntro();
                        card.drawIntro();
                        BootFrame hidden;
                        bm.appendCardIntro(hidden);
                        CHECK(hidden.sprites.empty());
                    }
                }
                BootFrame consumed;
                bm.appendCardIntro(consumed);
                CHECK(consumed.sprites.empty());
                OriginalProcesses::CardSummary summary;
                summary.encoded = {"Test","Panel","Guest"};
                card.showSummary(summary);
                using Panel = OriginalProcesses::CardEntry::PlayerPanel;
                for (auto panel : {Panel::count,Panel::tutorial}) {
                    card.playerCue(panel,false);
                    for (unsigned tick = 0; tick < 40; ++tick) {
                        std::vector<BootLabel> labels;
                        card.drawPlayers(labels,{});
                        BootFrame players;
                        bm.appendCardIntro(players);
                        if (tick == 30) {
                            CHECK(labels.size() == 3 && !players.sprites.empty());
                            CabinetControls::Contacts input{};
                            input[0] = {42,true,true,false,384,840,false};
                            CHECK(card.playerArea(0).press(input) && !card.playerArea(1).press(input));
                            input[0].y = 1044;
                            CHECK(!card.playerArea(0).press(input) && card.playerArea(1).press(input));
                        }
                    }
                    card.playerCue(panel,true);
                    for (unsigned i = 0; i < 120 && !card.playersFinished(); ++i) {
                        BootFrame out;
                        std::vector<BootLabel> labels;
                        card.drawPlayers(labels,{});
                        bm.appendCardIntro(out);
                    }
                    CHECK(card.playersFinished());
                    CHECK(!card.playerArea(0).bounds[1] && !card.playerArea(1).bounds[1]);
                }
                card.release();
                CHECK(gpu.sheets.size() == beforeCard);
                OriginalProcesses::Title title{};
                bm.bindTitleGraphics(title,tables,files,language);
                CHECK(title.load(49) && title.load(50));
                CHECK(files.registry().mountedCount() == 1);
                title.bind(0,"title",21,false);
                title.bind(1,"start",19,false);
                title.bind(2,"start_bt_text_00",18,true);
                title.bind(3,"start_bt_text_01",18,true);
                title.bind(4,"start_bt_text_02",18,true);
                const auto beforeTitle = gpu.sheets.size();
                title.play();
                for (unsigned tick = 0; tick < 2040; ++tick) {
                    BootFrame frame;
                    frame.clearOnly = true;
                    title.drawObjects();
                    bm.appendTitle(frame);
                    CHECK(title.atBgm() == (tick >= 147));
                    CHECK(title.atSkip() == (tick >= 657));
                    bool clipped = false;
                    for (const auto &sprite : frame.sprites) {
                        CHECK(gpu.sheets.count(sprite.sheet));
                        const auto &r = sprite.scissor;
                        CHECK(r[2] && r[3] && r[0]+r[2] <= 768 && r[1]+r[3] <= 1360);
                        if (r[2] == 73 && r[1] == 515 && r[3] == 214 && sprite.additive)
                            clipped = true;
                    }
                    if (tick == 293) CHECK(clipped);
                    bm.advanceTitle();
                }
                CHECK(!title.atBgm() && !title.atSkip());
                title.skip();
                CHECK(title.atBgm() && title.atSkip());
                CHECK(!title.load(49) && title.atSkip());
                BootFrame skipped;
                title.drawObjects();
                bm.appendTitle(skipped);
                CHECK(!skipped.sprites.empty());
                BootFrame idle;
                bm.appendTitle(idle);
                CHECK(idle.sprites.empty());
                const auto promptFrame = [&](int credits, unsigned time, int cost) {
                    title.prompt(OriginalProcesses::Title::Prompt::select(credits,time,cost));
                    title.drawObjects();
                    BootFrame out;
                    bm.appendTitle(out);
                    return out;
                };
                const auto hidden = promptFrame(0,2,1).sprites.size();
                CabinetControls::Contacts contacts{};
                contacts[0] = {7,true,true,false,180,1067,false};
                CHECK(!title.startArea().press(contacts));
                const auto ready = promptFrame(1,0,1);
                const auto area = title.startArea();
                CHECK(area.press(contacts) == 7);
                contacts[1] = {0,true,true,false,385,1067,false};
                CHECK(area.press(contacts) == 0);
                contacts[1].claimed = true;
                CHECK(area.press(contacts) == 7);
                contacts[0].pressed = false;
                CHECK(!area.press(contacts));
                for (auto xy : {std::pair{179,1067},std::pair{591,1067},std::pair{385,1023},std::pair{385,1111}}) {
                    contacts[0] = {7,true,true,false,xy.first,xy.second,false};
                    CHECK(!area.press(contacts));
                }
                const auto single = promptFrame(0,0,7);
                contacts[0] = {7,true,true,false,385,1067,false};
                CHECK(!title.startArea().press(contacts));
                const auto pair = promptFrame(0,0,27);
                CHECK(ready.sprites.size() > hidden);
                CHECK(single.sprites.size() == ready.sprites.size()+1);
                CHECK(pair.sprites.size() == single.sprites.size()+1);
                const auto changed = promptFrame(0,0,28);
                CHECK(changed.sprites.size() == pair.sprites.size());
                unsigned differences = 0;
                for (size_t i = 0; i < pair.sprites.size(); ++i) {
                    const auto &before = pair.sprites[i];
                    const auto &after = changed.sprites[i];
                    if (before.sheet == after.sheet) continue;
                    ++differences;
                    CHECK(before.vertices[0].x == 355.5f && before.vertices[0].y == 1048.5f);
                    CHECK(gpu.sheets.at(before.sheet) != gpu.sheets.at(after.sheet));
                }
                CHECK(differences == 1);
                title.release();
                CHECK(gpu.sheets.size() == beforeTitle);
            }
            OriginalProcesses::Logo logo{};
            bm.bindLogoGraphics(logo,tables,files);
            CHECK(logo.load(48) && files.registry().mountedCount() == 1);
            const auto sheets = gpu.sheets.size();
            for (auto name : {"warning_ja","warning_aa","warning_ka","konami","konami_50",
                              "bemani_ja","bemani_aa","bemani_ka","e_logo","rsa_ja","rsa_aa","rsa_ka"}) {
                logo.bind(0,name,17);
                logo.visible(0,true);
                logo.cueMovie(0,true);
                for (unsigned tick = 0; tick < (std::string(name).find("konami")==0 ? 200u : 60u); ++tick) {
                    BootFrame frame;
                    frame.clearOnly = true;
                    bm.appendLogo(frame);
                    CHECK(!frame.clearOnly && !frame.sprites.empty());
                    for (const auto &sprite : frame.sprites) CHECK(gpu.sheets.count(sprite.sheet));
                }
                logo.visible(0,false);
            }
            logo.exit();
            CHECK(gpu.sheets.size() == sheets);
        }
        if (!pass)
            records(bm, gpu, !tmp);
        else {
            CHECK(res.error && !res.firstGroup && res.secondGroup == (pass != 3));
            CHECK(res.rows == std::vector<uint32_t>({5, 1}) && res.tasks == 2 && res.joined == 2);
            CHECK(res.firstFailedIndex == 5 && !res.errorCode && !res.errorDetail);
            CHECK(res.status == (pass == 1 ? err(2) : -8));
            CHECK(res.packages == (pass == 3 ? 0u : 1u) && res.streams == 0);
            const auto *row = bm.inspect(OriginalBm2d::Image::resources).data;
            CHECK(word(row + 784) == 1 && word(row + 780) == 1 && word(row + 4) == 16);
            CHECK(word(row + 788) == (pass == 1 ? 0u : uint32_t(-8)));
            CHECK(files.registry().mountedCount() == (pass == 1 ? 1u : 2u));
            if (pass == 3)
                CHECK(files.registry().open("/afp0/data/graphics_rb6/boot.ifs/magic", held) == 0);
        }
        bm.stop();
        CHECK(gpu.uploaded == gpu.released && gpu.sheets.empty() && tasks.freeCount() == 4);
    }
    if (tmp)
        CHECK(held && !held->descriptor() && held->seek(0, 0) == err(9));
    CHECK(!heap.usage().usedBytes && !resources.pool(Kind::file).statistics().active &&
          !resources.pool(Kind::mount).statistics().active);
}
} // namespace
int main(int argc, char **argv) {
    try {
        if (argc == 3 && std::string(argv[1]) == "--inspect") {
            run(fs::canonical(argv[2]), nullptr);
            return 0;
        }
        CHECK(argc == 1);
        Temporary tmp(fs::absolute(argv[0]).parent_path() / "resident-generated");
        run(tmp.root, &tmp);
        std::cout << "PASS imagefs, resident tasks, AFPU bindings, duplicate reuse, failure "
                     "continuation and teardown\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
