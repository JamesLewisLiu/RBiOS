#include <cstring>
#include <set>
#include <cmath>
#include "OriginalDisplayRecorder.hpp"
#include "OriginalProcessRig.hpp"
#include "SwitchGestures.hpp"
#include "PropertyWire.hpp"
#include "rb/OriginalGameNetwork.hpp"
#include "rb/OriginalAfpMoviePool.hpp"
#include "rb/Ea3Pos.hpp"
#include "SoundFixture.hpp"
#include "WindowsFontDevice.hpp"
#include "ResidentFixture.hpp"
#include "rb/AfpTimeline.hpp"
#include "rb/MusicSheet.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsImageFilesystem.hpp"
#include "rb/AvsNativeFilesystem.hpp"
#include "rb/AvsTasks.hpp"
#include "rb/AvsThreadLocal.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <iostream>
#include <thread>

namespace {
using namespace rb;
namespace fs = std::filesystem;
using Fixture = rb::test::ResidentFixture;
bool versusTrace = false, rankTrace = false, multiStage = false, skipEnd = false;
bool timeoutFirst = false;
bool extraLineContact = false, switchRoute = false, reflecRoute = false, bigbangRoute = false;
bool holdRoute = false, comboRoute = false, excellentRoute = false, dangerRoute = false;
bool clockRoute = false, retireRoute = false;
std::optional<CabinetControls::Key> creditKey;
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
// Concurrent mounted sessions exercise the real loopback drivers. The
// service query must fail because the interface table is empty, even when
// another host process already owns the cabinet port.
struct GuestLoopback final : OriginalGameNetwork::Driver {
    using Driver = OriginalGameNetwork::Driver;
    std::unique_ptr<Driver> sockets;
    explicit GuestLoopback(std::unique_ptr<Driver> driver) : sockets(std::move(driver)) {}
    int32_t open(OriginalGameNetwork::Kind kind) override { return sockets->open(kind); }
    int32_t bind(int32_t id, uint16_t port) override {
        CHECK(port == 5700);
        return sockets->bind(id,0);
    }
    int32_t enable(int32_t id, unsigned option) override { return sockets->enable(id,option); }
    int32_t listen(int32_t id, unsigned backlog) override { return sockets->listen(id,backlog); }
    void close(int32_t id) noexcept override { sockets->close(id); }
};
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
// The XML reader supplies only the POS table and the cabinet coin options.
// The primary client's idle worker has no event loop or network transport.
struct MountedPos {
    AvsArena storage{0x100000};
    AvsBlockHeap heap;
    Ea3ClientSetup::Arguments args{};
    Ea3PrimaryClient client;
    Ea3Pos pos;
    OriginalGameMain::CreditBindings bindings;
    static Ea3ClientSetup::Arguments arguments() {
        Ea3ClientSetup::Arguments a{};
        a.text[0] = "";
        a.text[10] = "ascii";
        a.words[5] = 256;
        return a;
    }
    MountedPos(Thread &thread,AvsResourcePool &events,AvsTasks &tasks)
        : heap(thread.descriptors,thread.mutexes,storage.tail(),AvsBlockHeap::Kind::privateHeap),
          args(arguments()),
          client(thread.descriptors,thread.mutexes,events,tasks,heap,args,true,[] { return 41000ull; }),
          pos(thread.descriptors,thread.mutexes,heap,client,property_wire::document(true).root,1,10240,
              [](AvsArenaSpan) { return property_wire::document(true); }),
          bindings(pos) {}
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
void records(const OriginalBm2d &bm, const rb::test::DisplayRecorder &gpu, bool original,bool withFonts) {
    const auto &owner = bm.residents();
    const auto &state = owner.state();
    const auto *rows = bm.inspect(OriginalBm2d::Image::resources).data;
    CHECK(state.listReady && state.firstGroup && state.secondGroup && !state.error);
    CHECK(state.tasks == state.joined && state.mounts == state.unmounts &&
          state.mounts == state.packages);
    CHECK(gpu.sheets.count(OriginalFonts::textureId) == unsigned(withFonts));
    CHECK(gpu.sheets.size() == state.packages+unsigned(withFonts));
    CHECK(bm.heap(true).stats().used == state.utilityUsed);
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
// Compare the recorded entry sprites with independent reads of the mounted game's atlases.
void checkSummaryLayers(const fs::path &root, OriginalProcesses::CardEntry &card,
                        OriginalBm2d &bm,const test::DisplayRecorder &gpu) {
    const auto path = root/"data/graphics_rb6";
    const AfpPackage portraits(readFile((path/"characard_s_00.ifs").string()));
    const AfpPackage equipment(readFile((path/"p_wear.ifs").string()));
    const AfpPackage grades(readFile((path/"grade_icon.ifs").string()));
    const AfpPackage play(readFile((path/"playdata.ifs").string()));
    const auto draw = [&] {
        std::vector<BootLabel> labels;
        card.drawPlayers(labels,{});
        BootFrame frame;
        bm.appendCardIntro(frame);
        return frame;
    };
    constexpr unsigned progress[] = {0,1,65,129,130,0};
    constexpr unsigned values[] = {0,14,29,46,59,61};
    for (unsigned i = 0; i < std::size(values); ++i) {
        OriginalProcesses::CardSummary summary{};
        summary.grade = values[i];
        summary.gauge = progress[i];
        summary.missingCharacter = i == 1;
        summary.character = i == 5 ? 0 : i;
        summary.playerClass = i == 0 || i == 5 ? -1 : int(i)-1;
        if (i && i != 5) summary.wear = {1,2,3,4};
        const auto [icon,frame] = summary.gradeSelection();
        card.selectGrade(icon,frame);
        card.showSummary(summary);
        card.playerCue(OriginalProcesses::CardEntry::PlayerPanel::count,false);
        BootFrame panel;
        for (unsigned tick = 0; tick <= 30; ++tick) {
            panel = draw();
            if (tick != 1) continue;
            unsigned children = 0;
            for (const auto &sprite : panel.sprites) {
                const auto &v = sprite.vertices[0];
                if (v.x != 305.5f && v.x != 542.5f && v.x != 97.5f) continue;
                CHECK((v.color>>24) == 25 && sprite.scissor[1] == 74);
                ++children;
            }
            CHECK(children == 9);
        }
        const auto at = [&](float x,float y) {
            std::vector<const BootFrame::Sprite *> result;
            for (const auto &sprite : panel.sprites) {
                const auto &v = sprite.vertices[0];
                if (v.x == x-.5f && v.y == y-.5f) result.push_back(&sprite);
            }
            return result;
        };
        const auto match = [&](const BootFrame::Sprite *sprite,const AfpPackage &pack,
                               const std::string &key) {
            CHECK(gpu.sheets.at(sprite->sheet) == pack.bitmap(key).bgra);
            CHECK((sprite->vertices[0].color>>24) == 255 && sprite->scissor[1] == 83);
        };
        const auto portrait = at(306,198);
        CHECK(portrait.size() == 1);
        match(portrait[0],portraits,i == 1 ? "characard_s_999" :
              "characard_s_00"+std::to_string(summary.character));
        const auto avatar = at(543,188);
        CHECK(avatar.size() == 7);
        const bool equipped = i && i != 5;
        match(avatar[0],equipment,"bg");
        match(avatar[1],equipment,equipped ? "arm_l_04" : "arm_l_00");
        match(avatar[2],equipment,"pastel");
        match(avatar[3],equipment,equipped ? "under_03" : "under_00");
        match(avatar[4],equipment,equipped ? "top_02" : "top_00");
        match(avatar[5],equipment,equipped ? "arm_r_04" : "arm_r_00");
        match(avatar[6],equipment,equipped ? "head_01" : "head_00");
        const auto group = at(207,338);
        CHECK(group.size() == unsigned(summary.playerClass != -1));
        if (!group.empty()) match(group[0],play,"class_0"+std::to_string(i-1));
        const auto fill = at(558,399);
        CHECK(fill.size() == 1);
        CHECK((fill[0]->scissor == std::array<uint32_t,4>{428+progress[i],399,130,6}));
        CHECK(gpu.sheets.at(fill[0]->sheet) == play.bitmap("pastel_gauge_green").bgra);
        const auto key = "grade_icon_0"+std::to_string(i == 5 ? 0 : i);
        AfpTimeline movie(grades.movieBytes(key),grades.bitStreamBytes(key));
        const auto emblem = movie.sampleExportedFrame(grades,key,values[i]%12);
        CHECK(!emblem.empty());
        for (const auto &part : emblem) {
            const auto sprites = at(82+part.matrix.tx,318+part.matrix.ty);
            CHECK(sprites.size() == 1);
            match(sprites[0],grades,part.texture);
        }
    }
}
// Offline scene 27 integration. The host sink consumes exactly 735 frames per tick.
void tutorialRun(Thread &thread,OriginalBm2d &bm,AvsNativeFilesystem &files,AvsTasks &tasks,
                 const OriginalGameTables &tables,OriginalGameData &data,OriginalRandom &random,
                 uint8_t *stageRows = nullptr) {
    auto sink = std::make_shared<test::RecordingAudio>();
    OriginalSystemSound audio;
    audio.start(tables.sounds,files.registry(),tasks,sink);
    CHECK(sink->source && !audio.state().bankResult);
    bm.startFonts(tables.fonts,files.registry(),test::windowsFonts());
    if (multiStage) {
        // Process 2 inherits the BM2D layer table after the boot
        // primitives have been created and retired.
        bm.createProgressLayers();
        bm.setProgressEnabled(false);
    }
    OriginalProcesses::PostCaution post{};
    bm.bindPostCautionGraphics(post,tables,files);
    post.bindTutorialAudio(audio);
    post.bindStageFiles(files.registry(),audio);
    post.play = [&](int32_t command) { audio.play(command); };
    post.tutorialRandom = &random;
    post.tutorialTiming = tables.tutorialTiming;
    post.tutorialTicks = [] { return 41000u; };
    post.prepareTutorial = [&] { return data.prepareTutorialStage(tables,post.tutorialTicks,random,13); };
    post.tutorialSounds = [&] {
        const auto block = data.block(data.owner(OriginalGameData::Kind::stageResult));
        return OriginalProcesses::PostCaution::selectSounds(block.bytes,block.size);
    };
    post.tutorialController = [&](const MusicSheet &sheet) {
        return data.startTutorialController(tables,sheet,random);
    };
    post.tutorialSheet = [&](uint32_t seed) {
        return OriginalProcesses::PostCaution::readTutorial(files.registry(),seed);
    };
    std::array<uint8_t,760> render{};
    post.render = {render.data(),render.size()};
    post.tasks = &tasks;
    bool completed = false;
    post.tutorialCompletion = [&](bool request) {
        if (request) completed = true;
        return completed;
    };
    std::vector<unsigned> modes;
    post.displayMode = [&](unsigned mode) { modes.push_back(mode); };
    post.displayTiming = [&](unsigned mode,double rate) {
        CHECK(rate == 74);
        modes.push_back(mode);
    };
    unsigned presented = 0, submitted = 0, activeTicks = 0;
    unsigned cues = 0, holdStarts = 0, holdStops = 0;
    const auto cue = post.play;
    post.play = [&](int32_t id) { ++cues; cue(id); };
    const auto hold = post.tutorialHoldSound;
    post.tutorialHoldSound = [&](bool on) { if (on) ++holdStarts; else ++holdStops; hold(on); };
    int32_t firstNote = -1, created = 0, processed = 0;
    OriginalCabinetInput::Frame input{};
    unsigned injected = 0, manualHits = 0, lastContact = 0;
    int32_t touchedId = -1;
    auto bind = post.bindTutorialSession;
    post.bindTutorialSession = [&](SessionOptions &options,TutorialController &stage) {
        bind(options,stage);
        auto judge = options.onJudgment;
        options.onJudgment = [&,judge](const SessionJudgmentEvent &event) {
            if (judge) judge(event);
            if (event.side == 0 && event.tick >= 4368 && event.object == touchedId &&
                event.result.original.grade == 0) ++manualHits;
        };
        auto present = options.onPresentationFrame;
        options.onPresentationFrame = [&,present](const SessionSnapshot &snap) {
            present(snap);
            CHECK(snap.tick == int32_t(presented)-150);
            ++presented;
            input = {};
            if (snap.tick >= 4368) {
                for (const auto &note : snap.notes) {
                    if (note.side || note.relativeTick != 0 || note.kind != 0) continue;
                    input.contacts[0] = {++lastContact,true,true,false,note.x,note.y,false};
                    touchedId = note.object;
                    ++injected;
                    break;
                }
            }
            if (!snap.notes.empty()) {
                if (firstNote < 0) firstNote = snap.tick;
                ++activeTicks;
            }
            created = snap.created;
            processed = snap.processed;
        };
    };
    OriginalProcesses::BootServices services{};
    OriginalProcesses::AppSelection selection{};
    services.app.selection = &selection;
    services.app.postCaution = &post;
    std::array<float,735> left{},right{};
    if (!multiStage) {
        OriginalProcesses dispatcher;
        uint8_t *scene = nullptr;
        test::ProcessRig::startFollowing(dispatcher,27,[&](size_t n) {
            auto block = std::make_unique<uint8_t[]>(n);
            if (n == 0x50 && !scene) scene = block.get();
            return block;
        });
        uint32_t maximumPosition = 0;
        for (unsigned i = 0; i < 7400 && dispatcher.state().active; ++i) {
            bm.advanceBootFrame(1.f/60.f);
            CHECK(dispatcher.update(services,input));
            if (!i) CHECK(scene && tasks.wait(word(scene+68)) == 0);
            const auto commands = dispatcher.draw({},{});
            auto frame = bm.composeTestFrame(commands.labels,commands.sprites,commands.geometry);
            if (presented) {
                CHECK(commands.labels.size() == 9 && !frame.glyphs.empty());
                CHECK(commands.labels.back().style == 15 && commands.labels.back().centered);
                CHECK(commands.labels.back().x == 384 && commands.labels.back().y == 24);
            }
            bm.appendTutorial(frame);
            if (!frame.sprites.empty()) ++submitted;
            if (presented == 1) {
                for (float x : {14.f,609.f}) {
                    const auto found = std::find_if(frame.sprites.begin(),frame.sprites.end(),[&](const auto &sprite) {
                        return std::all_of(sprite.vertices.begin(),sprite.vertices.end(),[&](const auto &v) {
                            return v.x >= x-.51f && v.x <= x+143.51f && v.y >= 1244.49f && v.y <= 1338.51f;
                        }) && sprite.vertices[0].u > 0 && sprite.vertices[0].u < 1;
                    });
                    CHECK(found != frame.sprites.end());
                }
            }
            frame.advanceTransition(post.render);
            sink->source->render(left.data(),right.data(),735);
            audio.updateFrame(tables.bootText.volumeIds,tables.bootText.volumeCurve);
            maximumPosition = std::max(maximumPosition,audio.firstStreamMilliseconds());
            dispatcher.finishFrame();
            dispatcher.sampleStageClock();
        }
        std::cerr << "tutorial ticks=" << presented << " submitted=" << submitted
                  << " active=" << activeTicks << " first=" << firstNote << " notes=" << created
                  << " manual=" << manualHits << "/" << injected << " judgments=" << processed << " cues=" << cues << " holds=" << holdStarts << "/" << holdStops << " musicMs=" << maximumPosition << '\n';
        CHECK(completed && !dispatcher.state().active && firstNote == 542);
        CHECK(presented == 7055 && submitted == 7260 && activeTicks > 0);
        CHECK(created == 70 && processed == 186 && maximumPosition > 110000);
        CHECK(cues > 1 && holdStarts > 0 && holdStarts == holdStops);
        CHECK(injected && manualHits == injected);
        CHECK(modes == std::vector<unsigned>({12,14}));
        CHECK(!audio.firstStreamMilliseconds());
        dispatcher.stop();
    }

    // Each run owns its offline game network for the full dispatcher lifetime.
    auto bootImage = importAvsBootConfig();
    AvsArena arena(0x80000);
    AvsSynchronizationPools sync(thread.descriptors,bootImage);
    AvsPrivateNetwork local(thread.descriptors,thread.mutexes,bootImage,arena);
    AvsNetworkBootstrap boot(thread.descriptors,sync,local,3);
    AvsBlockHeap heap(thread.descriptors,thread.mutexes,arena.tail(),AvsBlockHeap::Kind::privateHeap);
    OriginalGameNetwork network;
    OriginalGameNetwork::Inputs net;
    net.driver = std::make_unique<GuestLoopback>(
        OriginalGameNetwork::loopback(thread.descriptors,local,boot,heap));
    AvsInterfaceTable interfaces;
    // An empty interface table drives the normal offline publication.
    // The loopback driver releases both sockets on the failed address query.
    interfaces.count = 0;
    net.interfaces = [&](unsigned selector,AvsArenaSpan dst) { return interfaces.read(selector,dst); };
    net.facility = [](unsigned,const char *) -> std::optional<uint32_t> { return {}; };
    net.ticks = [] { return 41000u; };
    OriginalGameNetwork::Inputs poll;
    poll.interfaces = net.interfaces;
    poll.facility = net.facility;
    poll.ticks = net.ticks;
    CHECK(!network.start(std::move(net)) && network.modeFlag());
    CHECK(network.state().pairFailure == OriginalGameNetwork::Failure::localAddress);
    network.pollOffline(poll);
    CHECK(!network.matchingAvailable());
    std::unique_ptr<MountedPos> mounted;
    if (creditKey) {
        mounted = std::make_unique<MountedPos>(thread,sync.event(),tasks);
        CHECK(mounted->pos.rules().size() == 35 && !mounted->pos.freeplaySetting());
        CHECK(mounted->bindings.start() == 0);
    }
    std::vector<std::string> events;
    // The same 60 Hz clock reaches cabinet entry, chart selection and card out.
    std::atomic<uint64_t> logicTicks{0};
    auto sessionTime = [&] { return 41000ull + (logicTicks.load()*1000)/60; };
    uint32_t priceSeconds = 0;
    std::vector<uint32_t> durations;
    unsigned touchSettings = 0;
    unsigned locationReads = 0;
    post.bindModeSession(data,tables,network,audio,random,sessionTime,
        [&](std::string_view path) {
            events.emplace_back(path);
            if (mounted) mounted->bindings.post(path);
        },[] { return 13u; },
        [&] { ++locationReads; return std::nullopt; },
        [&](uint32_t seconds) {
            CHECK(data.battle().active);
            const auto *account = data.block(data.owner(OriginalGameData::Kind::account)).bytes;
            const auto first = word(account+136), last = word(account+160);
            std::cout << "session-clock " << first << ' ' << last << ' ' << seconds << '\n';
            CHECK(account[20] && !account[21] && !word(account+140) && !word(account+164));
            CHECK(first >= 41000 && last > first && last <= sessionTime() && seconds == (last-first)/1000);
            durations.push_back(seconds);
        });
    const auto touchSetting = post.supplementalTouch;
    post.supplementalTouch = [&,touchSetting] {
        ++touchSettings;
        return touchSetting();
    };
    // Isolated providers record registration and keep discovery unavailable.
    // The service, its two workers and both AVS heaps run normally.
    AvsArena photoPrivate(0x600000),photoStandard(0x400000);
    AvsBlockHeap rpcHeap(thread.descriptors,thread.mutexes,photoPrivate.tail(),AvsBlockHeap::Kind::privateHeap);
    AvsBlockHeap buffers(thread.descriptors,thread.mutexes,photoStandard.tail(),AvsBlockHeap::Kind::standardHeap);
    unsigned moduleRegistrations = 0;
    OriginalPhotoService::Context photoContext{
        thread.descriptors,thread.mutexes,sync.event(),tasks,rpcHeap,buffers,
        [] {
            PropertyDocument doc;
            doc.root.name = "config";
            auto &group = doc.root.children.emplace_back();
            group.name = "uploader";
            auto &enable = group.children.emplace_back();
            enable.name = "enable";
            enable.type = 3;
            enable.value = {1};
            return doc;
        },
        [&] { ++moduleRegistrations; },[] { return false; }
    };
    const auto beforeApplication = tasks.freeCount();
    OriginalProcesses::SceneOverlays::Menu menu{};
    OriginalProcesses::SceneOverlays::Background background{};
    std::vector<unsigned> menuRows;
    unsigned barFrames = 0, clockChanges = 0;
    OriginalProcesses::SceneOverlays overlays{};
    overlays.menu = &menu;
    services.app.overlays = &overlays;
    std::unique_ptr<OriginalProcesses> session;
    std::function<void(size_t,uint8_t *)> observeAllocation;
    std::vector<unsigned> entries;
    unsigned prepares = 0, configures = 0, resets = 0, initializations = 0;
    OriginalProcesses::Scene4 attract{};
    OriginalProcesses::Application runtime{};
    OriginalProcesses::Logo appLogo{};
    OriginalProcesses::NetworkUpdate appUpdate{};
    OriginalProcesses::License appLicense{};
    OriginalProcesses::Title appTitle{};
    OriginalProcesses::CardEntry guestCard{};
    OriginalProcesses::Caution caution{};
    unsigned cautionFrames = 0, cautionStarts = 0;
    OriginalCabinet::Services cardOptions{};
    std::string cardRefresh;
    unsigned cardLoads = 0;
    unsigned guestRequests = 0, guestPolls = 0, guestResults = 0, playerCues = 0, coinStarts = 0;
    bool cardReleased = false;
    int32_t fixtureCredits = 0;
    unsigned coinSounds = 0;
    std::vector<unsigned> titleSounds;
    std::vector<unsigned> deadlines;
    std::vector<std::string> appEvents;
    unsigned appTiming = 0;
    OriginalProcesses::ServiceNotice serviceNotice{};
    int serviceStatus = 3;
    unsigned noticeStarts = 0;
    uint8_t *parent = nullptr;
    if (multiStage) {
        const auto cabinet = data.block(data.owner(OriginalGameData::Kind::cabinet));
        CHECK(cabinet.size == OriginalCabinet::size);
        std::memcpy(services.app.calibration.data(),cabinet.bytes+212,32);
        services.app.scene4 = &attract;
        selection.gameStatus = [&] { return serviceStatus; };
        services.app.logo = &appLogo;
        runtime.bind(services.app,data,tables,network,audio,post.render,0,
            [&](unsigned index) { CHECK(index <= 1); return sessionTime(); },
            [] { return std::nullopt; },[&](unsigned n) { deadlines.push_back(n); },
            [&](std::string_view path) {
                appEvents.emplace_back(path);
                if (mounted) mounted->bindings.post(path);
                else if (path == "/coin/slot1") ++fixtureCredits;
            },
            [&](unsigned mode,double rate) { CHECK(mode == 20 && rate == 1.); ++appTiming; });
        runtime.slotBalance = [&] {
            return mounted ? mounted->bindings.balance() : std::array<int32_t,2>{fixtureCredits,0};
        };
        const auto coinSound = runtime.coinSound;
        runtime.coinSound = [&,coinSound] { ++coinSounds; coinSound(); };
        services.app.license = &appLicense;
        services.app.title = &appTitle;
        runtime.bindAttract(services.app,appUpdate,data,tables,bm,audio,files,tasks,random,
            0,0,post.render,sessionTime,[&](unsigned display,double rate) {
                CHECK((display == 20 && rate == 1.) || (display == 0 && rate == 70.) ||
                      (display == 16 && rate == 750.) || display == 1 || display == 2);
            });
        cardOptions.clock = sessionTime;
        cardOptions.calendar = [] { return std::nullopt; };
        cardOptions.writeOptions = [&](OriginalCabinet::Prices value) {
            CHECK(value.start && value.normal);
            cardRefresh += 'W';
            return false; // the host fixture has no file writer
        };
        cardOptions.reloadOptions = [&] { cardRefresh += 'R'; return -15; };
        OriginalGameMain::bindCardEntry(guestCard,data,tables,cardOptions,network,audio,bm,
                                       files,tasks,0,post.render,[] { return 13u; });
        guestCard.timing = [&](unsigned id,double rate) { CHECK(id == 5 && rate == 140.); };
        const auto configureCoin = guestCard.configureCoin;
        guestCard.configureCoin = [&,configureCoin](uint32_t seconds) {
            priceSeconds = seconds;
            CHECK(seconds == sessionTime()/1000);
            configureCoin(seconds);
        };
        guestCard.price = [](const std::string &) { return -15; };
        const auto begin = guestCard.beginGuest;
        const auto status = guestCard.guestStatus;
        const auto result = guestCard.guestResult;
        guestCard.beginGuest = [&,begin] {
            CHECK(network.state().serviceState == 5 && !guestRequests);
            ++guestRequests;
            begin();
        };
        guestCard.guestStatus = [&,status] {
            ++guestPolls;
            return status();
        };
        guestCard.guestResult = [&,result] {
            ++guestResults;
            return result();
        };
        const auto cue = guestCard.playerCue;
        guestCard.playerCue = [&,cue](OriginalProcesses::CardEntry::PlayerPanel panel,bool leaving) {
            CHECK((panel == OriginalProcesses::CardEntry::PlayerPanel::tutorial) == (playerCues >= 2));
            CHECK(leaving == bool(playerCues % 2));
            ++playerCues;
            cue(panel,leaving);
        };
        guestCard.canConsume = [&](std::string_view path) -> std::optional<bool> {
            CHECK(path == "/coin/start");
            return mounted ? mounted->bindings.canConsume(path) : std::optional<bool>(fixtureCredits > 0);
        };
        guestCard.postCoin = [&](std::string_view path) {
            CHECK(path == "/coin/start" && guestCard.canConsume(path) == true);
            ++coinStarts;
            if (mounted) return mounted->bindings.post(path);
            --fixtureCredits;
            return true;
        };
        const auto loadCard = guestCard.load;
        guestCard.load = [&,loadCard](unsigned row) {
            CHECK(row==OriginalProcesses::CardEntry::rows.at(cardLoads));
            ++cardLoads;
            return loadCard(row);
        };
        const auto releaseCard = guestCard.release;
        guestCard.release = [&,releaseCard] { releaseCard(); cardReleased = true; };
        services.app.cardEntry = &guestCard;
        caution.tasks = &tasks;
        caution.render = post.render;
        caution.setDisplayMode = [](unsigned mode) { CHECK(mode == 18); };
        caution.incrementCounter = [&](unsigned index) { CHECK(index == 0); ++cautionStarts; };
        caution.extraCounter = [&] {
            return data.block(data.owner(OriginalGameData::Kind::account)).bytes[28] != 0;
        };
        bm.bindCautionGraphics(caution,tables,files);
        services.app.caution = &caution;
        const auto playTitle = appTitle.sound;
        appTitle.sound = [&,playTitle](unsigned id) {
            titleSounds.push_back(id);
            playTitle(id);
        };
        const auto prepare = services.app.prepare, configure = services.app.configure;
        const auto enter = services.app.enter;
        services.app.prepare = [&,prepare] { ++prepares; prepare(); };
        services.app.configure = [&,configure] { ++configures; configure(); };
        services.app.enter = [&,enter](unsigned id) { entries.push_back(id); enter(id); };
        serviceNotice.bind(data,audio,bm,tasks,post.render,[&](unsigned display,double rate) {
            CHECK(display == 20 && rate == 1.);
            ++noticeStarts;
        });
        services.app.notice = &serviceNotice;
        attract.bind(data,tables,audio,selection,0,sessionTime,
            [&] { ++resets; return std::nullopt; },[&]() -> std::optional<int32_t> {
                if (serviceStatus != 3) throw Error("Notice branch must not read credits");
                if (mounted) return mounted->bindings.start();
                return fixtureCredits;
            });
        const auto init = attract.initializeData;
        attract.initializeData = [&,init] {
            CHECK(resets == initializations+1);
            init();
            ++initializations;
        };
        services.app.photoService = &photoContext;
        services.createFade = [&] { return bm.createFade(tables,files); };
    }
    uint8_t *noticeOwner = nullptr;
    unsigned panels = 0;
    bool joinedNotice = false;
    bool testDrawn = false;
    unsigned touchCheckGrids = 0, touchCheckMarkers = 0;
    unsigned soundPages = 0, soundQuestions = 0, soundDiscard = 0, soundWrites = 0;
    unsigned scaleSides = 0, phaseSides = 0;
    unsigned clockFrames = 0, networkFrames = 0, systemFrames = 0, unavailableFrames = 0;
    unsigned networkChecks = 0, extraSettingsWrites = 0;
    unsigned bookPages = 0, bookFrames = 0, bookReads = 0;
    unsigned checksDrawn = 0, shopDraws = 0, shopCells = 0, netQuestions = 0, netDiscards = 0;
    unsigned gameOptionsFrames = 0, gamePrompts = 0, gameDiscards = 0, clockWarnings = 0;
    unsigned continuationResets = 0;
    int32_t markerX = 0;
    OriginalEntryIdentity guestIdentity;
    guestIdentity.apply({'M','B','R','J','A','A','2','0','1','9','1','2','1','1','0','0'});
    uint8_t *loading = nullptr;
    unsigned joinedAttract = 0, introFrames = 0, timerFrames = 0;
    bool guestHit = false;
    unsigned logoFrames = 0, licenseFrames = 0, titleFrames = 0, fades = 0;
    CabinetControls port;
    OriginalCabinetInput cabinetInput;
    port.enableNativeInput();
    port.setSurfaceActive(true);
    auto sampleCabinet = [&] {
        ++logicTicks;
        network.pollOffline(poll);
        const auto sample = cabinetInput.advance(port.sample());
        services.pressed = sample.cabinet.pressed;
        return sample;
    };
    // A scripted finger still travels through the native port, sensor grid
    // and game-side tracker. Keep a drag alive between successive updates.
    uint32_t heldContact = 0;
    auto sampleContact = [&](const CabinetControls::Contact &finger,
                             const CabinetControls::Contact &second = {}) {
        if (heldContact && (!finger.active || finger.id != heldContact)) {
            CHECK(port.endContact(heldContact));
            heldContact = 0;
        }
        if (finger.active) {
            if (heldContact) CHECK(port.moveContact(finger.id,finger.x,finger.y));
            else {
                CHECK(finger.pressed && port.beginContact(finger.id,finger.x,finger.y));
                heldContact = finger.id;
            }
        }
        if (second.active) CHECK(port.beginContact(second.id,second.x,second.y));
        auto sample = sampleCabinet();
        if (second.active) {
            CHECK(port.nativeState().contacts == 2);
            CHECK(port.endContact(second.id));
        }
        return sample;
    };
    unsigned touchFrames = 0;
    auto compose = [&](const OriginalProcesses::Draw &commands,OriginalBm2d::FrameLayers &layers) {
        auto frame = bm.composeGameFrame(commands,post.render,&layers);
        if (layers.touchSprites) ++touchFrames;
        return frame;
    };
    auto parentFrame = [&] {
        auto &end = *session;
        const auto sample = sampleCabinet();
        bm.advanceBootFrame(1.f/60.f);
        CHECK(end.update(services,sample));
        if (loading && loading[66]) {
            // Synchronize only after the native scene has admitted
            // its actual worker. The test clock has no display wait.
            CHECK(tasks.wait(word(loading+68)) == 0);
            loading = nullptr;
            ++joinedAttract;
        }
        if (noticeOwner && noticeOwner[66] && !joinedNotice) {
            CHECK(tasks.wait(word(noticeOwner+68)) == 0);
            joinedNotice = true;
        }
        const auto commands = end.draw(tables.bootText,guestIdentity);
        OriginalBm2d::FrameLayers layers;
        auto frame = compose(commands,layers);
        if (noticeOwner && !commands.sprites.empty()) {
            const auto &label = commands.labels.back();
            CHECK(label.cabinetLayer && label.rightAligned && label.style == 5);
            CHECK(label.x == 754 && label.y == 1340);
            CHECK(layers.cabinetGlyphCount && layers.cabinetGlyphBegin < frame.glyphs.size());
            for (size_t i = layers.cabinetGlyphBegin; i < frame.glyphs.size(); ++i)
                CHECK(frame.glyphs[i].x <= 756 && frame.glyphs[i].x >= 450);
        }
        if (end.contains(32) && layers.sceneSprites) {
            ++introFrames;
            if (introFrames == 140) {
                CHECK(commands.labels.size() >= 2 && commands.labels[0].middle && commands.labels[1].middle);
                CHECK(commands.labels[0].x == 384 && commands.labels[0].y == 450);
                CHECK(commands.labels[1].x == 384 && commands.labels[1].y == 833);
                CHECK(commands.labels[0].wideText == tables.cardFonts.intro[0][0]);
                CHECK(commands.labels[1].wideText == tables.cardFonts.intro[1][0]);
                CHECK(std::any_of(frame.glyphs.begin(),frame.glyphs.end(),
                    [](const FontVertex &v) { return v.color == 0xffe600c2; }));
            }
            const auto guest = guestCard.guestArea();
            if (guest.bounds[1] > guest.bounds[0]) {
                const auto x = .5f*(guest.bounds[0]+guest.bounds[1]);
                const auto y = .5f*(guest.bounds[2]+guest.bounds[3]);
                if (std::abs(guest.tx+guest.a*x+guest.c*y-384.f)<1.f &&
                    std::abs(guest.ty+guest.b*x+guest.d*y-915.f)<1.f)
                    guestHit = true;
            }
        }
        if (end.contains(32) && menu.timerEnabled) ++timerFrames;
        if (end.contains(22) && layers.sceneSprites) ++cautionFrames;
        if (end.contains(14) && layers.sceneSprites) ++logoFrames;
        if (end.contains(15) && commands.labels.size() > 1) ++licenseFrames;
        if (end.contains(16) && layers.sceneSprites) {
            CHECK(!commands.labels.empty() && commands.labels.front().text=="MBR:J:A:A:2019121100");
            ++titleFrames;
        }
        if (end.state().fadeOpacity > 0.f) {
            CHECK(layers.fadeSprites == 1 && !frame.clearOnly);
            const auto tint = frame.sprites.back().vertices[0].color;
            CHECK((tint>>24)==unsigned(end.state().fadeOpacity*255));
            ++fades;
        }
        if (skipEnd && !commands.labels.empty()) {
            const auto id = end.state().currentScene;
            if (id == 64) {
                CHECK(!frame.glyphs.empty() && !frame.sprites.empty());
                for (const auto &line : commands.labels) {
                    if (line.text == tables.test.game.title) ++gameOptionsFrames;
                    if (line.text == tables.test.game.clockWarning) ++clockWarnings;
                    if (line.text == tables.test.sound.question) ++gamePrompts;
                    if (line.text == tables.test.sound.unchanged) ++gameDiscards;
                }
            }
            if (id == 51 && end.contains(51)) {
                ++bookFrames;
                CHECK(!frame.glyphs.empty() && tables.test.bookkeeping);
                const auto &titles = tables.test.bookkeeping->pages;
                for (const auto &l : commands.labels) {
                    CHECK(l.text.find("UNAVAILABLE") == std::string::npos);
                    if (l.y == 34)
                        for (unsigned i=0; i<titles.size(); ++i)
                            if (l.text == titles[i]) bookPages |= 1u<<i;
                }
            }
            if (id == 49 && end.contains(49)) {
                ++checksDrawn;
                CHECK(!frame.glyphs.empty() && commands.labels.size() == 43 && commands.sprites.empty());
                CHECK(commands.labels[4].style == 7 && commands.labels[14].text == "UNKNOWN");
                CHECK(commands.labels.back().text == "NOT AVAILABLE");
                CHECK(commands.labels[23].text == "192.0.2.18" && commands.labels[25].text == "255.255.255.0");
            }
            if (id == 50 && end.contains(50)) {
                ++shopDraws;
                CHECK(!frame.glyphs.empty() && commands.sprites.size() == 5);
                for (const auto &l : commands.labels)
                    if (l.x >= 177 && l.y>=130 && l.y<440 && !l.text.empty()) ++shopCells;
            }
            if (end.contains(48) && !end.contains(49) && !end.contains(50)) {
                for (const auto &l : commands.labels) {
                    if (l.text == tables.test.network->question) ++netQuestions;
                    if (l.text == tables.test.network->unchanged) ++netDiscards;
                }
            }
            if (id == 48 || id == 52 || id == 65) {
                CHECK(!frame.glyphs.empty());
                if (id == 48) ++networkFrames;
                if (id == 52) ++clockFrames;
                if (id == 65) ++systemFrames;
            }
            for (const auto &line : commands.labels)
                if (line.text.find("unavailable in this build.") != std::string::npos)
                    ++unavailableFrames;
        }
        if (end.state().currentScene == 63 && !commands.labels.empty()) {
            const auto &sound = tables.test.sound;
            CHECK(!frame.glyphs.empty() && !frame.sprites.empty());
            for (const auto &line : commands.labels) {
                if (line.text == sound.title) ++soundPages;
                if (line.text == sound.question) ++soundQuestions;
                if (line.text == sound.unchanged) ++soundDiscard;
                for (unsigned i=0; i<2; ++i) {
                    if (line.x == 460 && line.text == sound.scale[i]) scaleSides |= 1u<<i;
                    if (line.x == 460 && line.text == sound.phase[i]) phaseSides |= 1u<<i;
                }
            }
        }
        if (end.state().displayCheck == 42) {
            CHECK(commands.geometry.lines.size() == 992 && frame.geometry.lines.size() == 992);
            ++touchCheckGrids;
            for (const auto &marker : commands.sprites) {
                if (marker.image != "t_white") continue;
                CHECK(marker.x > markerX && marker.y > 0);
                CHECK(std::any_of(frame.sprites.begin(),frame.sprites.end(),[&](const auto &sprite) {
                    const auto &v = sprite.vertices;
                    return v[0].x + v[5].x + 1 == 2*marker.x &&
                           v[0].y + v[5].y + 1 == 2*marker.y;
                }));
                markerX = marker.x;
                ++touchCheckMarkers;
            }
        }
        if (end.state().currentScene == 38 && !commands.labels.empty()) {
            CHECK(!frame.glyphs.empty());
            for (const auto &line : commands.labels)
                if (line.text == tables.test.title) testDrawn = true;
        }
        if (noticeOwner && !commands.sprites.empty()) {
            const auto tick = word(noticeOwner+52);
            std::cout << "notice-frame " << tick << ' ' << serviceStatus << ' '
                      << selection.ownerCode << ' ' << selection.ownerDetail;
            for (unsigned off : {96,176,200,220,224}) std::cout << ' ' << word(noticeOwner+off);
            std::cout << ' ' << word(end.errors().image().data()+24) << '\n';
            CHECK(word(noticeOwner+92) == tick && word(noticeOwner+80) == 400);
            CHECK(word(post.render.data+736) == 0xff000000u);
            const unsigned opacity = unsigned(float((std::abs(int(tick%150)-75)+25)/100.)*255);
            CHECK(commands.sprites.size() == 1 && frame.sprites.size() == 1);
            CHECK(!frame.glyphs.empty() && commands.labels.size() >= 2);
            CHECK((commands.labels[0].color>>24) == opacity);
            CHECK((frame.sprites[0].vertices[0].color>>24) == opacity);
            if (selection.ownerCode == 2014) {
                CHECK(commands.sprites[0].image == "error_line1");
                CHECK(commands.labels[1].text == "5-2014-0042");
                CHECK(commands.labels.size() == 5);
            } else {
                CHECK(commands.sprites[0].image == "error_line2");
                CHECK(commands.labels[0].x == 43 && commands.labels[0].y == 587);
                CHECK(commands.labels[1].y == 618 && commands.labels.size() == 3);
            }
            ++panels;
        }
        frame.advanceTransition(post.render);
        sink->source->render(left.data(),right.data(),735);
        audio.updateFrame(tables.bootText.volumeIds,tables.bootText.volumeCurve);
        end.finishFrame();
    };

    auto reachTitle = [&] {
        auto &end = *session;
        logoFrames = licenseFrames = titleFrames = fades = 0;
        titleSounds.clear();
        const auto before = joinedAttract;
        observeAllocation = [&](size_t bytes,uint8_t *p) {
            if (bytes == 0x1098 || bytes == 92 || bytes == 160 || bytes == 192) {
                CHECK(!loading);
                loading = p;
            }
        };
        parentFrame();
        CHECK(end.contains(13) && end.contains(4));
        bool sawLogo = false, sawLicense = false;
        for (unsigned tick = 0; tick < 9000 && titleFrames < 710; ++tick) {
            parentFrame();
            sawLogo |= end.contains(14);
            sawLicense |= end.contains(15);
        }
        std::cerr << "attract logo=" << logoFrames << " license=" << licenseFrames
                  << " title=" << titleFrames << " fades=" << fades << "\n";
        CHECK(sawLogo && sawLicense && logoFrames > 900 && licenseFrames && titleFrames == 710);
        CHECK(!loading && joinedAttract == before+4 && fades > 200);
        CHECK(end.contains(16) && end.contains(2) && end.contains(4));
        CHECK(titleSounds == std::vector<unsigned>({87,189}));
        CHECK(!appTitle.startArea().bounds[1]);
    };
    auto tap = [&](OriginalProcesses::StartArea button,uint32_t id) {
        const float tx = (button.bounds[0]+button.bounds[1])*.5f;
        const float ty = (button.bounds[2]+button.bounds[3])*.5f;
        CHECK(button.bounds[0] < button.bounds[1] && button.bounds[2] < button.bounds[3]);
        CHECK(port.beginContact(id,int(button.tx+button.a*tx+button.c*ty),
                                   int(button.ty+button.b*tx+button.d*ty)));
        parentFrame();
        CHECK(port.endContact(id));
        parentFrame();
        CHECK(!port.nativeState().contacts);
    };
    std::vector<unsigned> route;
    std::vector<std::string> entryEvents;
    unsigned entryResets = 0;
    auto startSession = [&] {
        auto &end = *session;
        for (unsigned i = 0; i < 10 && !end.contains(4); ++i) parentFrame();
        CHECK(end.contains(4) && entries == std::vector<unsigned>{4} && parent);
        parentFrame();
        CHECK(end.state().currentScene == 4 && resets == 1 && initializations == 1);
        CHECK(audio.library()[329516] && attract.first() == 13);
        reachTitle();
        const auto key = creditKey.value_or(CabinetControls::Key::coin);
        const bool service = key == CabinetControls::Key::service;
        const auto pulsePath = service ? "/coin/service" : "/coin/slot1";
        const unsigned pulses = mounted ? 2 : 1;
        if (mounted) {
            const auto slot = mounted->pos.slot(1);
            CHECK(slot.player == 1 && slot.fromCoins == 1 && slot.toCredits == 1);
            CHECK(appTitle.startCost() == 2 && !mounted->bindings.post("/coin/start"));
        }
        CHECK(!runtime.coinBlocked && !coinSounds);
        for (unsigned n = 0; n < pulses; ++n) {
            CHECK(port.set(key,true));
            for (unsigned tick = 0; tick < 4; ++tick) {
                if (tick == 3) CHECK(port.set(key,false));
                parentFrame();
                const auto credit = n+unsigned(!service || tick != 0);
                const auto delivered = std::count(appEvents.begin(),appEvents.end(),pulsePath);
                CHECK(runtime.coinActive == (tick == unsigned(service)));
                CHECK(unsigned(delivered) == credit && coinSounds == credit);
                CHECK((runtime.slotBalance() == std::array<int32_t,2>{int32_t(credit),0}));
                CHECK((appTitle.startArea().bounds[1] > 0) == (credit == pulses));
                CHECK(attract.startCoins() == int32_t(credit == pulses));
                if (mounted) CHECK(appTitle.startCost() == int32_t(pulses-credit));
            }
            if (mounted) std::cerr << "POS " << pulsePath << " credits=" << runtime.slotBalance()[0]
                                   << " remaining=" << appTitle.startCost() << '\n';
        }
        CHECK(port.nativeState().held == 0);
        // Timeout must leave the balance intact. Retry START without a new pulse.
        for (unsigned attempt = 0; attempt < 1u+unsigned(timeoutFirst); ++attempt) {
            const bool guest = !timeoutFirst || attempt != 0;
            const auto beforeStart = titleSounds.size();
            const auto beforeLoad = joinedAttract;
            cardLoads = introFrames = timerFrames = 0;
            guestHit = cardReleased = false;
            cardRefresh.clear();
            tap(appTitle.startArea(),9864);
            for (unsigned tick = 0; tick < 80 && end.contains(16); ++tick) parentFrame();
            // A retained credit skips the title animation. 100C5B10
            // starts the music before consuming the new button edge.
            CHECK(!end.contains(16) && titleSounds.size() == beforeStart+(attempt ? 4u : 2u));
            if (attempt) CHECK(titleSounds[beforeStart] == 87 && titleSounds[beforeStart+1] == 189);
            CHECK(titleSounds[titleSounds.size()-2] == 190);
            CHECK(titleSounds.back() >= 88 && titleSounds.back() <= 91);
            parentFrame();
            CHECK(!end.contains(4) && end.contains(2));
            uint8_t *cardOwner = nullptr;
            observeAllocation = [&](size_t size,uint8_t *block) {
                if (size == 0x440 && !cardOwner) loading = cardOwner = block;
            };
            parentFrame();
            CHECK(entries.back() == 32 && end.contains(32) && cardOwner);
            std::cerr << "title start routed through 16 -> 4 -> 2 -> 32\n";
            if (guest) {
                for (unsigned i = 0; i < 300 && introFrames < 140; ++i) parentFrame();
                CHECK(guestHit && menu.timerEnabled && !guestRequests);
                tap(guestCard.guestArea(),9865);
                for (unsigned choice = 0; choice < 2; ++choice) {
                    for (unsigned i = 0; i < 240 && (playerCues != 1+choice*2 || !menu.timerEnabled); ++i)
                        parentFrame();
                    CHECK(guestRequests == 1 && guestPolls == 1 && guestResults == 1);
                    CHECK(!word(cardOwner+0xf0) && guestCard.bypassed && menu.current == 15);
                    CHECK(playerCues == 1+choice*2 && menu.timerEnabled);
                    tap(guestCard.playerArea(choice),9866+choice);
                }
                for (unsigned i = 0; i < 180 && end.contains(32); ++i) parentFrame();
            } else {
                for (unsigned i = 0; i < 2100 && end.contains(32); ++i) parentFrame();
                CHECK(!guestRequests && !guestPolls && !guestResults && !coinStarts && !playerCues);
            }
            std::cerr << "card intro=" << introFrames << " timer=" << timerFrames
                      << " hit=" << guestHit << " packages=" << cardLoads << " options=" << cardRefresh << '\n';
            CHECK(!loading && joinedAttract == beforeLoad+1 && cardReleased && !end.contains(32));
            CHECK(cardLoads == OriginalProcesses::CardEntry::rows.size());
            CHECK(cardRefresh == "WR" && !data.progress().cabinet.written);
            CHECK(data.progress().cabinet.reloadResult == -15 && data.progress().cabinet.scheduleSeconds == priceSeconds);
            CHECK(guestHit && !guestCard.cardPresent);
            CHECK(!data.block(data.owner(OriginalGameData::Kind::account)).bytes[24]);
            if (guest) {
                CHECK(!runtime.slotBalance()[0] && coinStarts == 1 && guestCard.followingScene == 23);
                CHECK(!guestCard.tutorialSelected && !selection.route27);
                observeAllocation = [&](size_t size,uint8_t *block) {
                    if (size == 0x58 && !loading) loading = block;
                };
                parentFrame();
                CHECK(end.contains(22) && entries.back() == 22 && end.contains(2));
                for (unsigned i = 0; i < 260 && end.contains(22); ++i) parentFrame();
                CHECK(cautionFrames >= 120 && cautionStarts == 1 && !end.contains(22));
                CHECK(!loading && joinedAttract == beforeLoad+2);
                break;
            } else {
                CHECK(introFrames > 1800 && timerFrames >= 1800 && !guestCard.bypassed);
                parentFrame();
                CHECK(end.contains(4) && entries.back() == 4 && end.contains(2));
                CHECK(menu.current == 9 && menu.countdown == 0 && selection.testEnabled);
                const auto beforeReturn = titleFrames;
                observeAllocation = [&](size_t size,uint8_t *block) {
                    if (size == 192) loading = block;
                };
                parentFrame();
                parentFrame();
                CHECK(end.contains(16) && end.contains(4));
                for (unsigned tick=0; tick<20 && titleFrames==beforeReturn; ++tick) parentFrame();
                CHECK(titleFrames > beforeReturn && !loading && joinedAttract == beforeLoad+2);
                CHECK(!menu.current && !menu.timerEnabled);
                CHECK(runtime.slotBalance()[0] == int32_t(pulses));
                CHECK(attract.startCoins() == 1);
            }
            for (unsigned i = 0; i < 80 && !appTitle.startArea().bounds[1]; ++i) parentFrame();
            CHECK(appTitle.startArea().bounds[1] && !coinStarts && coinSounds == pulses);
            if (mounted) std::cerr << "POS timeout balance=" << runtime.slotBalance()[0] << " debit=" << coinStarts << '\n';
        }
        CHECK(guestRequests == 1 && guestPolls == 1 && guestResults == 1 && coinStarts == 1);
        CHECK(!end.contains(22) && !end.contains(23) && end.contains(2));
        CHECK(coinSounds == pulses && !runtime.slotBalance()[0]);
        if (mounted) std::cerr << "POS debit=" << coinStarts << " balance=" << runtime.slotBalance()[0]
                               << " sounds=" << coinSounds << " rules=" << mounted->pos.rules().size() << '\n';
        route = {4,32};
        if (timeoutFirst) route.insert(route.end(),{4,4,32});
        route.push_back(22);
        CHECK(entries == route);
        entryResets = timeoutFirst ? 2 : 1;
        CHECK(resets == entryResets && resets == initializations);
        entryEvents = {"/coin/reset"};
        for (unsigned i = 0; i < pulses; ++i) entryEvents.push_back(pulsePath);
        CHECK(appEvents == entryEvents);
        std::cerr << "start guest -> 32 -> 22, parent retained\n";
    };
    const uint8_t *touchOwner = nullptr, *touchSlots = nullptr;
    for (unsigned index = 0; index < (multiStage ? 1u : 3u); ++index) {
        const bool application = multiStage;
        session = std::make_unique<OriginalProcesses>();
        auto &mode = *session;
        uint8_t *owner = nullptr;
        menu = {};
        menu.apply = [](unsigned id) { CHECK(id == 1); };
        observeAllocation = [&](size_t n,uint8_t *p) {
            if (!application && n == 0x138 && !owner) owner = p;
            if (n == 64 && !parent && application) parent = p;
            if (application && n == 0x438 && !touchOwner) touchOwner = p;
            if (application && n == 0x3c4 && !touchSlots) touchSlots = p+4;
        };
        auto allocate = [&](size_t n) {
            auto block = std::make_unique<uint8_t[]>(n);
            observeAllocation(n,block.get());
            return block;
        };
        if (application) {
            overlays.background = &background;
            bm.bindSceneOverlays(overlays,tables,data,audio,files);
            const auto advance = overlays.advance;
            overlays.advance = [&,advance] {
                const auto ticks = menu.countdown;
                const auto prior = menu.current;
                const bool counting = menu.timerEnabled && ticks > 0 && menu.ready && prior;
                advance();
                if (counting && prior == menu.current) {
                    CHECK(menu.countdown == ticks-1);
                    ++clockChanges;
                }
                if (menuRows.empty() || menuRows.back() != menu.current) menuRows.push_back(menu.current);
            };
            test::ProcessRig::startGuestApplication(mode,tables.processes,allocate);
            CHECK(mode.state().tableValid && mode.state().registrations == 74);
            startSession();
            observeAllocation = [&](size_t bytes,uint8_t *p) {
                if (bytes == 0x138 && !owner) owner = p;
            };
            parentFrame();
            route.push_back(23);
            CHECK(entries == route && mode.contains(23) && mode.contains(2) && owner);
            CHECK(word(parent+44) == 23 && word(parent+48) == 23 && word(parent+52) == 22);
            std::cerr << "guest -> mode selection via 22 -> 2 -> 23\n";
        } else test::ProcessRig::startFollowing(mode,23,allocate);
        unsigned draws = 0;
        bool joined = false;
        for (unsigned tick = 0; tick < 180 && mode.state().active; ++tick) {
            bm.advanceBootFrame(1.f/60.f);
            OriginalCabinetInput::Frame sample{};
            if (draws == 46) {
                const auto area = post.modeArea(index);
                const float x = (area.bounds[0]+area.bounds[1])/2, y = (area.bounds[2]+area.bounds[3])/2;
                CHECK(x > 0 && y > 0);
                sample.contacts[0] = {21,true,true,false,int(area.tx+area.a*x+area.c*y),
                                      int(area.ty+area.b*x+area.d*y),false};
            }
            if (application) sample = sampleContact(sample.contacts[0]);
            CHECK(mode.update(services,sample));
            if (!joined && owner && owner[66]) {
                CHECK(tasks.wait(word(owner+68)) == 0);
                joined = true;
            }
            auto commands = mode.draw(tables.bootText,guestIdentity);
            OriginalBm2d::FrameLayers layers;
            auto display = compose(commands,layers);
            if (layers.sceneSprites) ++draws;
            if (application && menu.current == 1) {
                CHECK(menu.managed && menu.ready && background.mode == 0 && background.package == 3);
                CHECK(layers.menuSprites);
                ++barFrames;
            }
            display.advanceTransition(post.render);
            sink->source->render(left.data(),right.data(),735);
            audio.updateFrame(tables.bootText.volumeIds,tables.bootText.volumeCurve);
            mode.finishFrame();
            if (application && joined && !mode.contains(23)) break;
        }
        CHECK(draws == 110 && joined && !bm.state().modeLayer);
        if (application) {
            CHECK(mode.contains(2) && mode.contains(72) && !mode.contains(23));
            CHECK(entries == route && parent && word(parent+48) == 23);
            CHECK(runtime.configured && runtime.shop.active);
            CHECK(appEvents == entryEvents);
            CHECK(appLogo.timeState() == runtime.shop.state);
            CHECK(deadlines.size() == 2*(entryResets+unsigned(timeoutFirst)));
            CHECK(!audio.library()[329516]);
        } else {
            CHECK(!mode.state().active);
            mode.stop();
        }
    }
    if (multiStage) CHECK(events == std::vector<std::string>{"/coin/mode_online"});
    else CHECK(events == std::vector<std::string>({"/coin/mode_online","/coin/mode_reflesia","/coin/mode_dojo"}));
    const auto bindFriends = post.bindFriendCards;
    unsigned friendsBound = 0;
    post.bindFriendCards = [&] {
        const auto layout = bindFriends();
        CHECK(layout.x == 289 && layout.y == 57 && layout.height == 310);
        ++friendsBound;
        return layout;
    };
    const auto bindInfo = post.bindMusicInfo;
    OriginalProcesses::StartArea decideArea{}, levelArea{}, hardArea{};
    unsigned infoBound = 0;
    unsigned shopBound = 0;
    post.bindMusicInfo = [&](bool shop) {
        auto info = bindInfo(shop);
        if (shop) {
            for (bool attached : info.attached) CHECK(!attached);
            CHECK(info.controls[2].tx == 47 && info.controls[2].ty == 591);
            ++shopBound;
            return info;
        }
        for (bool attached : info.attached) CHECK(attached);
        decideArea = info.controls[0];
        levelArea = info.controls[1];
        hardArea = info.controls[5];
        for (unsigned i = 0; i < info.controls.size(); ++i) {
            const auto &area = info.controls[i];
            const float x = (area.bounds[0]+area.bounds[1])/2, y = (area.bounds[2]+area.bounds[3])/2;
            CHECK(x > 0 && y > 0);
            CabinetControls::Contacts points{};
            points[0] = {31,true,true,false,int(area.tx+area.a*x+area.c*y),
                         int(area.ty+area.b*x+area.d*y),false};
            CHECK(area.press(points) == 31u);
            points[0].claimed = true;
            CHECK(!area.press(points));
        }
        CHECK(info.controls[0].tx == 504 && info.controls[0].ty == 557);
        CHECK(info.controls[1].tx == 384 && info.controls[1].ty == 556);
        CHECK(info.controls[2].tx == 47 && info.controls[2].ty == 424);
        CHECK(info.controls[3].tx == 285 && info.controls[3].ty == 581);
        CHECK(info.controls[4].tx == 354 && info.controls[4].ty == 581);
        CHECK(info.controls[5].a > 1 && info.controls[6].tx-info.controls[5].tx == 9);
        ++infoBound;
        return info;
    };
    const auto bindPanels = post.bindMusicPanels;
    const auto buildFolder = post.buildMusicFolder;
    unsigned panelsBound = 0, foldersBuilt = 0;
    post.bindMusicPanels = [&] {
        auto layout = bindPanels();
        CHECK(layout.space > 0 && layout.stepX == 328 && layout.stepY == 154);
        CHECK(layout.left == -4 && layout.top == 774);
        ++panelsBound;
        return layout;
    };
    post.buildMusicFolder = [&](AvsArenaSpan catalog,AvsArenaSpan folder) {
        buildFolder(catalog,folder);
        const auto *f = folder.data;
        const auto count = word(f+28);
        CHECK(count && count <= 945 && word(catalog.data+192800) == 43);
        CHECK(word(catalog.data+192804+34*16+12) == count);
        CHECK(word(f+7684) == (count+2)/3 && word(f+7688) == word(f+8380));
        for (unsigned i = 0; i < count; ++i) {
            const auto offset = word(f+492912+4*i);
            CHECK(offset >= 9072 && offset+124 <= 477792 && word(f+offset+32) == i);
            const auto song = word(f+offset+20), difficulty = word(f+offset+24);
            CHECK(song && song <= 945 && difficulty < 4);
            CHECK(catalog.data[9+4*(34*945+song-1)+difficulty]);
        }
        ++foldersBuilt;
    };
    const auto loadRecommendations = post.friendRecommendations;
    const auto bindRecommendations = post.bindRecommendations;
    unsigned recommendationWindows = 0;
    post.friendRecommendations = [&] {
        auto groups = loadRecommendations();
        CHECK(groups[0].empty() && groups[1].empty());
        if (recommendationWindows) {
            // Synthetic display rows only. No network or account operations.
            constexpr unsigned skills[] = {0,9,120,1450,10928,0,0,9764};
            for (unsigned i : {0,1,2,3,4,5,7})
                groups[i/5].push_back({4+36*i,11+i,1+i,skills[i],int(i)-1,i == 1,"TEST"});
        }
        return groups;
    };
    post.bindRecommendations = [&](const OriginalProcesses::PostCaution::Recommendations &groups) {
        auto geometry = bindRecommendations(groups);
        CHECK(geometry.actions[0].tx == 125 && geometry.actions[1].tx == 404);
        CHECK(geometry.actions[0].ty == 916 && geometry.actions[1].ty == 916);
        if (!recommendationWindows++) {
            for (const auto &button : geometry.buttons) CHECK(!button.bounds[1]);
        } else {
            CHECK(geometry.buttons[0].tx == 74 && geometry.buttons[0].ty == 809);
            CHECK(!geometry.buttons[1].bounds[1] && !geometry.buttons[4].bounds[1]);
            CHECK(geometry.buttons[5].tx == 222 && geometry.buttons[6].tx == 398);
            CHECK(geometry.labels[6] == u"[f:2][sz:16][ol:1][olc:3E2710][c:FFFFFF]TEST");
            CabinetControls::Contacts touch{};
            touch[0] = {99,true,true,false,718,830,false};
            CHECK(geometry.buttons[3].press(touch) == 99u);
            touch[0].x = 722;
            CHECK(!geometry.buttons[3].press(touch));
        }
        return geometry;
    };
    const auto bindWait = post.bindRivalWait;
    post.bindRivalWait = [&] {
        auto bounds = bindWait();
        CHECK(bounds[0] == 19 && bounds[1] == 764 && bounds[2] == 730 && bounds[3] == 20);
        return bounds;
    };
    const auto sortWindow = post.bindSortWindow;
    post.bindSortWindow = [&] {
        const auto layer = sortWindow();
        CHECK(layer && bm.state().primitiveBytes == 120);
        return layer;
    };
    const auto readMemory = post.musicMemory;
    unsigned memoryCount = 0;
    post.musicMemory = [&](bool enabled) {
        auto state = readMemory(enabled);
        CHECK(!enabled && !state.event);
        if (memoryCount) {
            // Exercise the event assets in an isolated second load, with no login.
            state.enabled = state.event = true;
            state.page = 1;
            for (unsigned i = 0; i < state.cards.size(); ++i) {
                auto &card = state.cards[i];
                card.song = tables.composerSongs[i];
                card.difficulty = tables.composerDifficulties[i];
                card.level = tables.catalog.at(card.song).levels.at(card.difficulty)-1;
                card.jacket = tables.unlockSongs.at(card.song).jacket[0]+"s";
                card.cleared = i == 0 || i == 13;
            }
        }
        return state;
    };
    const auto bindMemory = post.bindMusicMemory;
    post.bindMusicMemory = [&](const auto &state,unsigned sort) {
        const auto layers = bindMemory(state,sort);
        CHECK(layers.list && layers.plate && bm.state().primitiveBytes == 120*(1024+2));
        CHECK(layers.swipe.ty == 795 && layers.swipe.bounds[1] == 768 && layers.swipe.bounds[3] == 450);
        CHECK(layers.buttons[0].tx == 2 && layers.buttons[0].ty == 671);
        CHECK(layers.buttons[2].tx == 33 && layers.buttons[3].tx == 185);
        if (state.event) {
            CHECK(!layers.cards[0].bounds[1] && !layers.cards[13].bounds[1]);
            CHECK(layers.cards[1].bounds[1] == 120 && layers.cards[20].bounds[1] == 120);
        }
        ++memoryCount;
        return layers;
    };
    unsigned selections = 0, clocks = 0, songStarts = 0;
    const auto selectSong = post.bindSelectedMusic;
    post.bindSelectedMusic = [&](const auto &choice) {
        CHECK(choice.sort < 8 && choice.category < 43 && choice.columns);
        const auto labels = selectSong(choice);
        CHECK(labels.jacket == tables.unlockSongs.at(choice.song).jacket.at(choice.difficulty));
        CHECK(!labels.jacket.empty() && labels.low > 0 && labels.high >= labels.low);
        CHECK(!labels.useText[0] || !labels.text[0].empty());
        ++selections;
        return labels;
    };
    post.displayTiming = [&](unsigned mode,double rate) {
        if (mode == 19) { CHECK(rate == 140); return; }
        if (mode == 13 || mode == 14) {
            CHECK(rate > 0 && std::isfinite(rate));
            ++songStarts;
            return;
        }
        CHECK(mode == 7 && rate == 140 && selections > clocks);
        ++clocks;
    };
    const auto requestPreview = post.preview.request;
    const auto playPreview = post.preview.play;
    const auto stopPreview = post.preview.stop;
    unsigned requestedSong = UINT32_MAX, previewPlays = 0, previewRequests = 0;
    bool previewStarted = false;
    post.preview.request = [&](unsigned song) {
        const auto ok = requestPreview(song);
        CHECK(ok);
        requestedSong = song;
        ++previewRequests;
        return ok;
    };
    post.preview.play = [&] {
        const auto ok = playPreview();
        CHECK(ok && requestedSong != UINT32_MAX && audio.firstStreamMilliseconds() > 0);
        ++previewPlays;
        previewStarted = true;
        return ok;
    };
    post.preview.stop = [&] {
        stopPreview();
        CHECK(!audio.firstStreamMilliseconds());
    };
    const auto submitSelection = post.drawMusic;
    unsigned selectionTicks = 0, guideTicks = 0, inputTicks = 0;
    unsigned genreIndex = 0, startSong = 0;
    OriginalProcesses::StartArea genreArea{};
    int initialX = 0, tapX = 0, tapY = 0;
    unsigned tapSong = 0, guideSong = 0;
    bool switchStage = false;
    unsigned reflecBonus = 0, holdPoints = 0;
    bool cardSelected = false;
    bool moved = false, switched = false, originalLevels = false;
    post.drawMusic = [&](const auto &current,std::vector<BootLabel> &labels) {
        CHECK(current.age == selectionTicks && current.gridMoving == (selectionTicks < 4));
        CHECK(!current.cards.empty() && current.cards.size() <= 15 && !current.friends.empty());
        if (current.genreVisible) {
            CHECK(!current.interactive);
            genreArea = current.genre.areas[genreIndex];
            if (!guideTicks) startSong = current.song;
            ++guideTicks;
        }
        if (current.interactive && current.method == 0x100e5b80) {
            if (!inputTicks) {
                initialX = current.cards.front().x;
                originalLevels = current.levels;
            }
            if (!inputTicks) {
                guideSong = current.song;
                if (!guideTicks) startSong = current.song;
            }
            if (inputTicks == 23) {
                const auto card = std::find_if(current.cards.begin(),current.cards.end(),[&](const auto &row) {
                    if (switchStage) return row.song == 761 && row.enabled && row.x >= 0 && row.x+170 < 768;
                    return row.x >= 0 && row.x < 440 && row.song != current.song && row.enabled;
                });
                CHECK(card != current.cards.end());
                tapX = card->x+170;
                tapY = card->y+90;
                tapSong = card->song;
            }
            if (inputTicks > 24 && current.song == tapSong) cardSelected = true;
            if (switchStage && inputTicks >= 26) {
                CHECK(current.song == 761);
                CHECK(current.difficulty == (inputTicks < 30 ? 0u : inputTicks < 34 ? 2u : 3u));
            }
            if (current.cards.front().x != initialX) moved = true;
            if (current.levels != originalLevels) switched = true;
            ++inputTicks;
        }
        submitSelection(current,labels);
        ++selectionTicks;
    };
    const auto releaseSelection = post.release;
    const auto bindVersus = post.bind;
    const auto makeStage = post.prepareBattleStage;
    const auto readRequest = post.stageRequest;
    const auto requestBank = post.requestStageMusic;
    const auto loadSheet = post.loadStageSheet;
    const auto makeActors = post.stageController;
    const auto bindResultWindows = post.bindResultUnlocks;
    const auto resultAwards = post.resultAwards;
    const auto updateAward = post.updateUnlock;
    const auto bindPlate = post.bindResultPlate;
    const auto bindResultMovies = post.bindResultMovies;
    const auto bindResultPlayer = post.bindResultPlayer;
    const auto bindResultPlayerLabels = post.bindResultPlayerLabels;
    const auto bindResultImages = post.bindResultImages;
    const auto bindResultControls = post.bindResultControls;
    const auto readResultMusic = post.resultMusic;
    const auto writeResult = post.writeStageResult;
    const auto restoreBank = post.restoreStageBank;
    const auto bindMovies = post.bindTutorialMovies;
    const auto loadStage = post.load;
    const auto prepareVs = post.prepareVersus;
    const auto bindVsControls = post.bindVersus;
    const auto drawVs = post.drawVersus;
    const auto nextBattle = post.nextBattleScene;
    const auto drawResult = post.drawResult;
    const auto startResultSound = post.startResultSound;
    // The allocator persists across all scene changes in a single battle.
    uint8_t *select = nullptr, *versus = nullptr, *resultScene = nullptr, *game = nullptr, *playing = nullptr;
    bool retired = false, vsRetired = false, stageReleased = false;
    unsigned roundsPlayed = 0;
    uint8_t *pendingSelection = nullptr;
    bool expectingSelection = false;
    std::vector<Bytes> priorRows;
    for (unsigned pass = 0; pass < (multiStage ? 6u : 2u); ++pass) {
        const bool earlyRetire = retireRoute && pass == 2;
        switchStage = (switchRoute || retireRoute) && pass == 2;
        const bool continuing = multiStage && pass;
        const unsigned id = !multiStage && pass ? 7u : 8u;
        if (!multiStage) session = std::make_unique<OriginalProcesses>();
        auto &flow = *session;
        retired = vsRetired = stageReleased = false;
        select = pendingSelection;
        pendingSelection = nullptr;
        expectingSelection = false;
        versus = resultScene = game = playing = nullptr;
        selectionTicks = guideTicks = inputTicks = 0;
        startSong = 0;
        requestedSong = UINT32_MAX;
        previewPlays = previewRequests = 0;
        moved = switched = cardSelected = false;
        genreIndex = id == 8 ? 0 : 5;

        unsigned confirmedSong = UINT32_MAX, confirmedDifficulty = UINT32_MAX;
        bool versusJoined = false, versusBound = false, finishedLocal = false;
        const auto eventsBefore = events.size();
        size_t vsPackages = 0, stagePackages = 0;

        bool resultJoined = false, resultReleased = false, resultBound = false;
        post.bindResultMovies = [&](const auto &links) {
            CHECK(resultJoined && resultScene && word(resultScene+180) == 25);
            CHECK(word(resultScene+172) == 8 && links.size() == 8);
            const auto &song = tables.catalog[confirmedSong];
            CHECK(links[1].child == (song.minimumBpm == song.maximumBpm ? 2u : 3u));
            CHECK(links[4].child == (id == 8 && !earlyRetire ? 12u : 13u));
            CHECK(word(resultScene+316) == (id == 8 && !earlyRetire ? 15u : 16u));
            bindResultMovies(links);
        };
        unsigned windows = 0, resultFrames = 0, resultSound = 0, entryFrames = 0, readyFrames = 0;
        unsigned awardFrames = 0;
        post.resultAwards = [&] {
            auto awards = resultAwards();
            // Supply one presentation-only character notice after rank up.
            if (rankTrace) awards.push_back({6,54,0,0,0});
            return awards;
        };
        post.updateUnlock = [&](const auto &award) {
            CHECK(rankTrace && award.row.group == 6 && award.row.id == 54);
            ++awardFrames;
            return updateAward(award);
        };
        bool resumed = false;
        unsigned childAfterResult = UINT32_MAX;
        OriginalProcesses::StartArea nextArea{};
        post.nextBattleScene = [&](unsigned previous) {
            const auto child = nextBattle(previous);
            if (previous == 26) {
                CHECK(resultReleased && !resumed);
                resumed = true;
                childAfterResult = child;
                expectingSelection = multiStage && child == 25;
            }
            return child;
        };
        post.startResultSound = [&] {
            CHECK(resultScene && !resultSound && word(resultScene+112) == 1);
            startResultSound();
            CHECK(audio.effect(189).variant == 2);
            ++resultSound;
        };
        post.drawResult = [&](unsigned age,const auto &numbers,auto &labels) {
            CHECK(resultScene && resultSound == 1 && resultFrames == age);
            if (age < 102) {
                CHECK(word(resultScene+80) == 0x100c2e50);
                CHECK(word(resultScene+112) == (age == 0 ? 1u : age <= 40 ? 2u : 3u));
            } else if (word(resultScene+80) == 0x100c2d10) {
                CHECK(word(resultScene+124) == age-102+1);
            }
            if (word(resultScene+80) == 0x100c2e50 || word(resultScene+80) == 0x100c2d10) ++entryFrames;
            if (word(resultScene+80) == 0x100c2300 && word(resultScene+112) == 9) ++readyFrames;
            if (word(resultScene+80) != 0x100c16c0)
                CHECK(word(render.data()+748) == (age < 40 ? 40-age : 0u));
            if (age >= 60) {
                for (unsigned side = 0; side < 2; ++side) {
                    const auto player = post.resultPlayer(side);
                    for (unsigned i = 0; i < numbers[side].size(); ++i) {
                        const auto &number = numbers[side][i];
                        int value = 0;
                        for (unsigned j = number.count; j; --j) {
                            const auto &digit = number.digits[j-1];
                            CHECK(!digit.texture.empty() && digit.alpha > 0);
                            value = 10*value+digit.texture.back()-'0';
                        }
                        CHECK(value == player.goals[i]);
                    }
                }
            }
            if (versusTrace && age >= entryFrames) {
                std::cout << "continuation " << id;
                for (unsigned offset : {80,104,112,116,124,128})
                    std::cout << ' ' << word(resultScene+offset);
                std::cout << ' ' << unsigned(resultScene[120]) << '\n';
            }
            if ((versusTrace || rankTrace) && age < entryFrames) {
                std::cout << "result " << id << ' ' << age;
                for (unsigned offset : {80,104,112,116,124,128})
                    std::cout << ' ' << word(resultScene+offset);
                std::cout << ' ' << unsigned(resultScene[120]);
                for (unsigned offset : {744,748,752,756})
                    std::cout << ' ' << word(render.data()+offset);
                std::cout << '\n';
            }
            drawResult(age,numbers,labels);
        };
        bool plate = false, entryDispatched = false;
        post.bindResultUnlocks = [&](unsigned slot) {
            CHECK(slot == windows && resultScene && slot < 2);
            CHECK(word(resultScene+344+4*slot) && word(resultScene+172) == 32+slot);
            bindResultWindows(slot);
            ++windows;
        };
        post.bindResultPlate = [&] {
            CHECK(windows == 2 && word(resultScene+172) == 34 && !word(resultScene+352));
            const auto handle = bindPlate();
            plate = handle != 0;
            return handle;
        };
        unsigned scorePanels = 0, resultLabels = 0;
        post.bindResultPlayerLabels = [&](const auto &player) {
            CHECK(player.index == resultLabels && scorePanels == resultLabels+1);
            const auto labels = bindResultPlayerLabels(player);
            CHECK(labels.area.bounds[1] > 0 && labels.area.bounds[3] > 0);
            for (unsigned i = 0; i < 4; ++i) CHECK(labels.text[i].empty() == player.labels[i].empty());
            ++resultLabels;
            return labels;
        };
        post.bindResultPlayer = [&](const auto &player) {
            CHECK(player.index == scorePanels && scorePanels < 2 && resultBound);
            const auto *stages = data.block(data.owner(OriginalGameData::Kind::stageResult)).bytes;
            const auto *row = stages+4+1780*word(stages+10684);
            const auto *score = row+1460+84*scorePanels;
            CHECK(player.goals[0] == int(word(score+8)));
            CHECK(player.goals[8] == int(word(score+44)));
            CHECK(10*player.goals[10]+player.goals[11] == int((word(score+48)&65535)/10));
            CHECK(player.color == (word(row+20)^scorePanels));
            CHECK(word(resultScene+172) == 29+scorePanels);
            bindResultPlayer(player);
            ++scorePanels;
        };
        post.resultMusic = [&] {
            auto music = readResultMusic();
            if (rankTrace) {
                // Presentation-only fixture. The card and score owners are unchanged.
                resultScene[393] = 1;
                music.characterLevel = id == 8 ? 1 : 9;
            }
            return music;
        };
        post.bindResultControls = [&](const auto &music,const auto &keys) {
            if (rankTrace) {
                CHECK(keys[14] == (id == 8 ? "characard_rankup_as_02" : "characard_rankup_as_00"));
                CHECK(keys[15] == (id == 8 ? "" : "characard_rankup_as_01"));
                CHECK(keys[16] == "characard_rankup_base_01");
                CHECK(keys[17].find("characard_r_") == 0);
            }
            CHECK(resultBound && music.song == confirmedSong);
            for (unsigned i = 3; i < 9; ++i) {
                const auto tempo = i < 6 ? music.low : music.high;
                const auto scale = i%3 == 0 ? 1 : i%3 == 1 ? 10 : 100;
                CHECK(keys[i] == "bpm_as_0"+std::to_string(tempo/scale%10));
            }
            auto controls = bindResultControls(music,keys);
            nextArea = controls.buttons[0];
            for (const auto &area : controls.buttons) CHECK(area.bounds[1] > 0 && area.bounds[3] > 0);
            return controls;
        };
        post.bindResultImages = [&](const auto &music,const auto &keys) {
            CHECK(resultScene && word(resultScene+172) == 27 && !resultBound);
            CHECK(music.difficulty == confirmedDifficulty && music.level < 15);
            CHECK(keys[0] == tables.unlockSongs.at(confirmedSong).jacket[confirmedDifficulty]);
            CHECK(keys[13].find("main_difas_") == 0);
            bindResultImages(music,keys);
            resultBound = true;
        };
        std::vector<unsigned> resultPackages;
        bool stageJoined = false;
        OriginalProcesses::PostCaution::VersusFrame vsFrame{};

        unsigned stageTicks = 0, stageHits = 0, stageTouches = 0, stageDraws = 0, songPosition = 0;
        unsigned linePairs = 0;
        test::SwitchGestures gestures;
        std::map<int,unsigned> edges;
        unsigned boundaries = 0, switchJust = 0, switchDraws = 0;
        unsigned markerDraws = 0, chainDraws = 0, titleTicks = 0;
        int stageCreated = 0, stageProcessed = 0;
        unsigned endFrames = 0;
        // A trace-only fixture also tests the retirement transition at
        // the last tick. Neither regular mounted route sets this flag.
        const bool forceRetire = versusTrace && id == 7;
        const bool expectRetire = forceRetire || earlyRetire;
        unsigned failureCues = 0, retiredTicks = 0, retiredJudgments = 0, motionTicks = 0;
        unsigned shutterTicks = 0;
        const auto shutter = post.updateShutter;
        post.updateShutter = [&](uint32_t age) {
            CHECK(expectRetire && age == shutterTicks++);
            const auto frame = shutter(age);
            CHECK(frame == std::min(age,49u));
            return frame;
        };
        int createdAtRetirement = 0;
        std::array<int32_t,2> lastScores{};
        std::map<int,MotionPoint> priorPositions;
        bool drained = false, sawNotes = false;
        const auto startsBefore = songStarts;
        OriginalCabinetInput::Frame liveInput{};
        CabinetControls::Contact flick{};
        unsigned flickMoves = 0, flicks = 0, reflected = 0;
        const bool bigbangStage = bigbangRoute && pass == 0;
        const bool holdStage = holdRoute && pass == 0;
        const bool comboStage = (comboRoute || excellentRoute) && pass == 0;
        const bool dangerStage = dangerRoute && pass == 0;
        const bool clockStage = clockRoute && pass == 0;
        unsigned extraPasses = 0, repeatedTicks = 0, renderedStageFrames = 0;
        unsigned catchupAt = 0, catchupHits = 0;
        int32_t previousChartTick = -151, maxLead = 0, maxLag = 0;
        unsigned skippedHeads = 0, warningUpdates = 0, warningPeak = 0;
        std::set<int32_t> damageTicks;
        int warningStart = -1, warningEnd = -1;
        const auto displayWarning = post.updateTutorialDisplay;
        post.updateTutorialDisplay = [&](unsigned opacity,unsigned elapsed,
                                         const OriginalProcesses::PostCaution::DangerFrame &warning) {
            if (warning.visible) {
                CHECK((dangerStage || earlyRetire) && warning.opacity >= 0 && warning.opacity <= 1);
                if (warningStart < 0) warningStart = int(stageTicks);
                if (warning.opacity == 1) ++warningPeak;
                ++warningUpdates;
            } else if (warningStart >= 0 && warningEnd < 0) warningEnd = int(stageTicks);
            displayWarning(opacity,elapsed,warning);
        };
        std::map<uint32_t,int32_t> heldFingers;
        std::set<uint32_t> tapUps;
        int32_t delayedTick = -1;
        MotionPoint delayedPoint{};
        unsigned awards = 0, awardMask = 0, comboUpdates = 0, comboCues = 0, voiceCues = 0;
        int32_t comboStart = -1, comboEnd = -1;
        const auto displayCombo = post.updateStageCombo;
        post.updateStageCombo = [&](const OriginalProcesses::PostCaution::ComboPanel &combo) {
            if (combo.kind[0] >= 0) {
                if (comboStart < 0) comboStart = int(stageTicks)+1;
                CHECK(combo.age == comboUpdates++);
                awardMask |= combo.playing;
            }
            const auto ended = displayCombo(combo);
            if (combo.kind[0] >= 0 && !(combo.waiting & combo.playing & ~ended)) comboEnd = int(stageTicks)+1;
            return ended;
        };
        unsigned holdDowns = 0, holdUps = 0, holdHeads = 0, holdTails = 0, localSparks = 0;
        unsigned bigbangHits = 0;
        unsigned emitted = 0, fadingFrames = 0, movingFrames = 0;
        unsigned rivalRows = 0, rivalPlays = 0, localPlays = 0, damagePlays = 0;
        unsigned labelsStarted = 0, impactsStarted = 0, concurrent = 0, actorTicks = 0;
        std::set<std::pair<int32_t,unsigned>> labelRequests;
        unsigned impactRequests = 0;
        std::set<std::pair<unsigned,unsigned>> wallRequests;
        std::multiset<std::array<int32_t,4>> expectedWalls;
        unsigned wallStarts = 0, wallEnds = 0;
        unsigned sparkStarts = 0, sparkViews = 0, sparkPeak = 0;
        std::map<unsigned,unsigned> instances;
        std::map<unsigned,unsigned> lastAge;
        const auto flash = post.stageFlash;
        std::array<unsigned,3> flashes{};
        post.stageFlash = [&](OriginalProcesses::PostCaution::StageFlash request) {
            ++flashes.at(unsigned(request));
            flash(request);
        };
        const auto displayEffect = post.updateStageEffect;
        post.updateStageEffect = [&](const OriginalProcesses::PostCaution::StageEffectFrame &frame) {
            if (stageTicks) {
                const auto id = 32*frame.movie+frame.slot;
                CHECK(frame.movie < 15 && frame.slot < OriginalAfpMoviePool::descriptor(frame.movie).capacity);
                if (actorTicks != stageTicks) {
                    instances.clear();
                    actorTicks = stageTicks;
                }
                if (++instances[frame.movie] == 2) ++concurrent;
                if (!frame.elapsed) {
                    if (frame.movie < 5) ++labelsStarted;
                    else if (frame.movie < 13) ++impactsStarted;
                    else {
                        const std::array<int32_t,4> key{int32_t(stageTicks),int32_t(frame.movie),
                                                        frame.x,frame.y};
                        const auto at = expectedWalls.find(key);
                        CHECK(at != expectedWalls.end());
                        expectedWalls.erase(at);
                        ++wallStarts;
                    }
                } else {
                    CHECK(lastAge.count(id) && lastAge.at(id)+1 == frame.elapsed);
                }
                if (frame.movie < 5) CHECK(frame.elapsed < 29);
                lastAge[id] = frame.elapsed;
            }
            const auto ended = displayEffect(frame);
            if (frame.movie >= 13) {
                CHECK(frame.elapsed < 60 && ended == (frame.elapsed == 59));
                if (ended) ++wallEnds;
            }
            return ended;
        };
        const auto savedPlay = post.play;
        post.play = [&](int32_t id) {
            if (id == 26352) {
                CHECK(expectRetire && !audio.firstStreamMilliseconds() && ++failureCues == 1);
                CHECK(audio.play(id) == int32_t(OriginalSoundTable::effects));
            } else if (comboStage && (id == 18752 || (id >= 16832 && id <= 17232))) {
                CHECK(comboStart >= 0 && int(stageTicks)+1 == comboStart+20);
                if (id == 18752) ++comboCues;
                else {
                    CHECK(comboCues == 1 && (id >= 17072) == excellentRoute);
                    ++voiceCues;
                }
                CHECK(audio.play(id) == int32_t(OriginalSoundTable::effects));
            } else if (stageTicks && id >= 10192 && id <= 15072) {
                if ((id >= 13552 && id <= 14592) || id == 14992) ++rivalPlays;
                else if (id == 15072) ++damagePlays;
                else ++localPlays;
                CHECK(audio.play(id) == int32_t(OriginalSoundTable::effects));
            } else savedPlay(id);
        };
        std::shared_ptr<MusicSheet> played;
        std::weak_ptr<OriginalStageController> actors;
        OriginalProcesses::PostCaution::StageRequest request{};
        uint32_t stageStamp = 0;
        bool resultWritten = false, bankRestored = false;
        auto cardStats = [&](unsigned character) {
            const auto *cards = data.block(data.owner(OriginalGameData::Kind::charaCard)).bytes+4;
            for (unsigned i = 0; i < 86; ++i)
                if (word(cards+16*i) == character)
                    return std::array<unsigned,3>{word(cards+16*i+4),word(cards+16*i+8),cards[16*i+12]};
            return std::array<unsigned,3>{};
        };
        std::array<unsigned,3> priorCard{};
        post.restoreStageBank = [&] {
            CHECK(resultWritten && !bankRestored && !post.stageResultReady);
            restoreBank();
            CHECK(!audio.musicPending() && !audio.state().musicResult && audio.state().musicEntries);
            bankRestored = true;
        };
        post.writeStageResult = [&](const OriginalStageController &stage,auto modes,auto recording) {
            CHECK(!resultWritten && stage.song == request.song && modes[0] == 0 && modes[1] == 3);
            unsigned previous = unsigned(priorRows.size());
            while (previous && (word(priorRows[previous-1].data()+8) != request.song ||
                                word(priorRows[previous-1].data()+12) != request.difficulty)) --previous;
            for (unsigned side = 0; side < 2; ++side) {
                const auto &entries = data.battle().notes[request.index][side];
                if (previous) {
                    const auto &prior = data.battle().notes[previous-1][side];
                    CHECK(entries == prior && entries.data() != prior.data());
                } else {
                    for (size_t j = 0; j < entries.size(); j += 4)
                        CHECK(word(entries.data()+j) == 0x06007fff);
                }
            }
            if (comboStage) {
                const auto &player = stage.players[0];
                CHECK(player.maxCombo == 214 && player.fullCombo && player.counts[4] == 0);
                CHECK(player.counts[1] == int(comboRoute) && player.counts[2] == 0);
                CHECK(player.counts[3] == 78 && player.counts[0] == (excellentRoute ? 136 : 135));
            }
            writeResult(stage,modes,recording);
            const auto *rows = data.block(data.owner(OriginalGameData::Kind::stageResult)).bytes;
            const auto *row = rows+4+1780*request.index;
            priorCard = cardStats(word(row+840));
            const auto *record = data.block(data.owner(OriginalGameData::Kind::musicRecord)).bytes+
                                 4+148*(request.song+945*request.difficulty);
            CHECK(word(record+8) && word(record+24) >= word(row+1468));
            CHECK((word(record+20)&65535) >= (word(row+1508)&65535));
            const auto *shop = data.block(data.owner(OriginalGameData::Kind::shopScores)).bytes+
                               4+1044*(request.song*4+request.difficulty);
            CHECK(word(shop+1040) == 1 && word(shop+32) == word(row+1468));
            CHECK(word(shop+20) == word(row+820) && word(shop+44) == word(row+1516));
            const auto *header = recording.header.data;
            CHECK(word(header+68)>>16);
            if (reflecRoute) {
                unsigned marked = 0;
                for (unsigned i = 0; i < (word(header+68)>>16); ++i) {
                    const auto *cell = recording.notes.data+4*i;
                    if (!cell[2] && !cell[3]) ++marked;
                }
                std::cerr << "JR stage=" << pass+1 << " flicks=" << flicks << " launched=" << reflected
                          << " charged=" << stage.players[0].usedJustReflec << " marked=" << marked
                          << " meter=" << stage.players[0].justReflec << '\n';
                CHECK(reflected == unsigned(stage.players[0].usedJustReflec) && marked == reflected);
                std::cerr << "JR particles emitted=" << emitted << " moving=" << movingFrames
                          << " detached=" << fadingFrames << '\n';
                if (pass == 0) {
                    CHECK(flicks == 38 && reflected == 6 && stage.players[0].justReflec == 65);
                    CHECK(emitted == 397 && movingFrames == 792 && fadingFrames == 152);
                }
                else CHECK(!flicks && !reflected && !emitted && !movingFrames && !fadingFrames &&
                           stage.players[0].justReflec == 500);
            }
            CHECK((word(header+12)&65535) == (word(row+1508)&65535));
            CHECK(word(header+12)>>16 == word(row+1468));
            const auto &notes = data.battle().notes[request.index][request.side];
            const auto *collection = data.block(data.owner(OriginalGameData::Kind::justCollection)).bytes;
            const auto *slot = collection+4+20488*request.index;
            CHECK(word(slot) == request.song && slot[4] == request.difficulty && slot[20485] == request.side);
            CHECK(!notes.empty() && !std::memcmp(slot+65,notes.data(),notes.size()));
            for (unsigned i = 0; i < 2; ++i) {
                const auto *p = row+1460+84*i;
                const auto &actor = stage.players[i];
                CHECK(word(p+44) == unsigned(actor.maxCombo));
                CHECK(word(p+64) == unsigned(actor.performanceScore(stage.difficulty)));
                CHECK(word(p+72) == modes[i] && (word(p+56) == 1) == expectRetire);
            }
            std::cerr << "result flow=" << id << " score=" << word(row+1468)
                      << " rival=" << word(row+1552) << " rate=" << (word(row+1508)&65535)
                      << " recorded=" << (word(header+68)>>16) << " just=" << word(row+1536+4*request.side)
                      << " clear=" << word(row+1516) << " outcome=" << word(row+1512) << "\n";
            resultWritten = true;
        };
        post.stageRequest = [&] {
            if (dangerStage || earlyRetire) {
                // Only the operator option is supplied in this in-memory
                // fixture. The real score events drive all health changes.
                CHECK(stageRows && word(stageRows+0x29bc) == pass);
                auto *row = stageRows+4+1780*pass;
                CHECK(!word(row+0x434) && word(row+1692) == 10000 && word(row+1712) == 10000);
                row[0x434] = 1;
            }
            request = readRequest();
            CHECK(request.song == confirmedSong && request.difficulty == confirmedDifficulty);
            CHECK(request.side == 1 && request.localGhost && !request.rivalGhost);
            CHECK(request.stamp == stageStamp && stageStamp > 0);
            CHECK(request.speed == vsFrame.speed && request.round != 6);
            CHECK(request.audioPath.find("_pre.") == std::string::npos);
            CHECK(request.chartPath.find("/data/sound/ply2/") == 0);
            return request;
        };
        post.requestStageMusic = [&](const std::string &path) {
            CHECK(path == request.audioPath && !played);
            const bool ok = requestBank(path);
            CHECK(ok && !audio.musicPending() && !audio.state().musicResult && audio.state().musicEntries == 1);
            return ok;
        };
        post.loadStageSheet = [&](const auto &r) {
            CHECK(!audio.musicPending() && r.chartPath == request.chartPath);
            played = loadSheet(r);
            CHECK(!played->objects.empty() && played->options.seed == request.stamp);
            if (switchStage) {
                CHECK(request.song == 761 && request.difficulty == 3);
                gestures.prepare(*played);
                CHECK(gestures.objects == 40 && gestures.segments == 134);
            }
            CHECK(played->options.localChartSide == int(request.side));
            CHECK(played->options.difficulty == int(request.difficulty) && !played->options.unequalSidesAllowed);
            return played;
        };
        post.stageController = [&](const MusicSheet &sheet) {
            auto value = makeActors(sheet);
            CHECK(value->mode == request.round && value->song == request.song);
            CHECK(value->difficulty == request.difficulty && value->stageStamp == request.stamp);
            CHECK(value->players[0].chartSide == int(request.side) && value->players[1].chartSide == int(!request.side));
            CHECK(!value->enabled[0] && value->enabled[1]);
            for (unsigned i = 0; i < 2; ++i) {
                const auto side = value->players[i].chartSide;
                CHECK(value->cpus[i].entries.size() == size_t(sheet.counts.objects[side]));
                CHECK(value->players[i].totalEvents > 0);
            }
            actors = value;
            return value;
        };
        post.bindTutorialMovies = [&](OriginalStageController &stage) {
            bindMovies(stage);
            CHECK(stage.timelines.size() == 37);
            for (const auto &t : stage.timelines) CHECK(t);
            for (unsigned movie : {13u,14u}) {
                const auto &t = *stage.timelines[movie];
                const auto d = OriginalAfpMoviePool::resolve(movie,stage.movieSettings);
                const auto id = t.exports.at(d.movieName);
                const auto tag = std::find_if(t.root->tags.begin(),t.root->tags.end(),
                    [id](const auto &v) { return v.id == id && v.sprite; });
                CHECK(tag != t.root->tags.end());
                CHECK(tag->sprite->frames.size() == 60 && tag->sprite->tags.empty());
            }
        };
        post.bindTutorialSession = [&](SessionOptions &options,OriginalStageController &stage) {
            CHECK(stage.mode != 6 && stage.song == confirmedSong && played);
            CHECK(options.input.supplemental && touchSettings == pass+1);
            CHECK(options.noteDisplay == stage.noteDisplay);
            options.onReflection = [&](unsigned side,unsigned destination) {
                CHECK(side < 2 && (destination <= 8 || (destination >= 16 && destination <= 24) ||
                                   (destination >= 28 && destination <= 34)));
                if (wallRequests.emplace(stageTicks,2*destination+side).second) {
                    const auto geometry = request.geometry();
                    auto point = geometry.destination(-1,destination,side == 0);
                    if (destination <= 24)
                        point.x = geometry.x(point.x >= (geometry.x(0)+geometry.x(1))/2);
                    expectedWalls.insert({int32_t(stageTicks+1),int32_t(13+side),point.x,point.y});
                }
            };
            const auto field = request.geometry();
            const auto &actual = options.input.field;
            std::cerr << "field speed=" << request.speed << " offsets=" << actual.bottomOffset << ','
                      << actual.topOffset << ',' << actual.laneOffset << " expected=" << field.bottomOffset
                      << ',' << field.topOffset << ',' << field.laneOffset << '\n';
            CHECK(actual.bottomOffset == field.bottomOffset && actual.topOffset == field.topOffset &&
                  actual.laneOffset == field.laneOffset);
            CHECK(options.input.timingMode == request.scoreOption && options.input.rejectOuter == request.goodOff);
            CHECK(options.endTick == millisecondsToTicks(played->chart.durationMs));
            bind(options,stage);
            const auto present = options.onPresentationFrame;
            options.onPresentationFrame = [&,present](const SessionSnapshot &snapshot) {
                present(snapshot);
                CHECK(snapshot.tick == int(stageTicks)-150);
                CHECK(snapshot.chartTick == previousChartTick || snapshot.chartTick == previousChartTick+1);
                if (snapshot.chartTick == previousChartTick) ++repeatedTicks;
                previousChartTick = snapshot.chartTick;
                const auto owner = actors.lock();
                CHECK(owner && std::count(owner->objectFlags.begin(),owner->objectFlags.end(),1)
                               == snapshot.created);
                unsigned cursor = 0;
                for (const auto &spark : snapshot.holdSparks) {
                    CHECK(spark.slot >= cursor && spark.slot < 200 && spark.active);
                    CHECK(spark.age > 0 && spark.age < spark.duration && spark.duration <= 25);
                    CHECK(spark.opacity == .25f);
                    cursor = spark.slot+1;
                    if (spark.age == 1) {
                        ++sparkStarts;
                        if (spark.blue == bool(request.side)) ++localSparks;
                    }
                    ++sparkViews;
                }
                sparkPeak = std::max(sparkPeak,unsigned(snapshot.holdSparks.size()));
                if (snapshot.rivalSoundKind != 6) ++rivalRows;
                CHECK(snapshot.rivalSoundCursor <= played->rivalSounds.size());
                if (reflecRoute) {
                    for (const auto &trail : snapshot.trails) {
                        if (trail.side != 1) continue;
                        unsigned visible = 0;
                        for (const auto &p : trail.particles) {
                            if (!p.opacity) continue;
                            ++visible;
                            CHECK(p.opacity <= 80 && (80-p.opacity)%3 == 0 && p.texture/3 == trail.color);
                            if (p.opacity == 80) {
                                CHECK(trail.following && !trail.phase);
                                CHECK(std::abs(p.x-trail.x) <= 18 && std::abs(p.y-trail.y) <= 18);
                                ++emitted;
                            }
                        }
                        if (!trail.following) {
                            CHECK(visible);
                            ++fadingFrames;
                        } else if (visible) ++movingFrames;
                    }
                    if (snapshot.complete) CHECK(snapshot.trails.empty());
                }
                if (snapshot.players[0].retired) {
                    CHECK(snapshot.players[1].retired && expectRetire && snapshot.battle.score == lastScores);
                    CHECK(snapshot.rivalSoundKind == 6 && !audio.firstStreamMilliseconds());
                    if (!retiredTicks) createdAtRetirement = stageCreated;
                    ++retiredTicks;
                    bool moved = false;
                    for (const auto &v : snapshot.notes) {
                        const auto prior = priorPositions.find(v.object);
                        if (prior != priorPositions.end() &&
                            (prior->second.x != v.x || prior->second.y != v.y)) moved = true;
                        priorPositions[v.object] = {v.x,v.y};
                    }
                    if (moved) ++motionTicks;
                } else lastScores = snapshot.battle.score;
                ++stageTicks;
                stageCreated = snapshot.created;
                stageProcessed = snapshot.processed;
                drained = snapshot.complete;
                if (drained && forceRetire && !snapshot.players[0].retired) game[177] = 1;
                liveInput = {};
                if (!snapshot.notes.empty()) sawNotes = true;
                if (earlyRetire || snapshot.players[0].retired) return;
                if (switchStage) {
                    gestures.sample(port,snapshot);
                    const auto &groups = snapshot.effects.groups;
                    markerDraws += unsigned(groups[0].size()+groups[1].size()+groups[2].size());
                    chainDraws += unsigned(groups[3].size()+groups[4].size());
                    for (const auto &note : snapshot.notes)
                        if (!note.side && note.kind == 4 && note.held && !note.longGraphic.draws.empty())
                            ++switchDraws;
                }
                if (holdStage || comboStage || dangerStage) {
                    // Keep a real cabinet contact on each local head through
                    // its final judgment. Simultaneous taps use the usual input.
                    for (auto it = heldFingers.begin(); it != heldFingers.end();) {
                        if (snapshot.tick < it->second) { ++it; continue; }
                        CHECK(port.endContact(it->first));
                        ++holdUps;
                        it = heldFingers.erase(it);
                    }
                    for (const auto &note : snapshot.notes) {
                        if (note.side || note.kind != 1 || note.relativeTick) continue;
                        const auto &object = played->objects.at(size_t(note.object));
                        const auto finger = 60000u+unsigned(note.object);
                        CHECK(heldFingers.emplace(finger,object.targetTick()+object.duration).second);
                        CHECK(port.beginContact(finger,note.x,note.y));
                        ++holdDowns;
                    }
                }
                if (comboStage || dangerStage) {
                    // Press every simultaneous head independently. Move the
                    // first regular tap into the GREAT window for Full Combo.
                    for (auto finger : tapUps) CHECK(port.endContact(finger));
                    tapUps.clear();
                    const auto tap = [&](uint32_t finger,int x,int y) {
                        CHECK(port.beginContact(finger,x,y));
                        CHECK(tapUps.insert(finger).second);
                        ++stageTouches;
                    };
                    if (delayedTick >= 0 && snapshot.tick == delayedTick)
                        tap(59000,delayedPoint.x,delayedPoint.y);
                    for (const auto &note : snapshot.notes) {
                        if (note.side || note.relativeTick || note.kind == 1) continue;
                        CHECK(note.kind == 0 || note.kind == 3);
                        if (dangerStage && !note.kind && skippedHeads < 5) {
                            ++skippedHeads;
                            continue;
                        }
                        if (comboRoute && !note.kind && delayedTick < 0) {
                            delayedTick = snapshot.tick+3;
                            delayedPoint = {note.x,note.y};
                        } else tap(70000u+unsigned(note.object),note.x,note.y);
                    }
                } else if (id == 8) {
                    for (const auto &note : snapshot.notes) {
                        if (note.side || note.relativeTick || (note.kind && !(bigbangStage && note.kind == 3)))
                            continue;
                        liveInput.contacts[0] = {1000+stageTouches++,true,true,false,note.x,note.y,false};
                        flickMoves = 0;
                        if (reflecRoute && !played->objects.at(size_t(note.object)).source.links.empty()) {
                            flick = liveInput.contacts[0];
                            flick.pressed = false;
                            flickMoves = 2;
                            ++flicks;
                        }
                        if (extraLineContact) {
                            // Put a second finger farther from both field lines.
                            // Use a different X so duplicate suppression cannot explain its absence.
                            const auto geometry = request.geometry();
                            const auto lower = geometry.y(4), middle = geometry.y(6);
                            const auto x = note.x < 384 ? 670 : 100;
                            if (std::abs(note.y-lower) <= 20)
                                liveInput.contacts[1] = {20000+stageTouches,true,true,false,x,lower+64,false};
                            else if (std::abs(note.y-middle) <= 20)
                                liveInput.contacts[1] = {20000+stageTouches,true,true,false,x,middle-64,false};
                        }
                        break;
                    }
                    if (flickMoves && !liveInput.contacts[0].active) {
                        flick.y -= 28;
                        liveInput.contacts[0] = flick;
                        --flickMoves;
                    }
                    for (const auto &note : snapshot.notes)
                        if (note.side && note.special && note.lifetimeTicks == 3) ++reflected;
                }
            };
            const auto observe = options.onJudgment;
            options.onJudgment = [&,observe](const SessionJudgmentEvent &event) {
                if (observe) observe(event);
                if (word(game+12) == 3) {
                    CHECK(!event.result.scored && !event.visual.has_value());
                    ++retiredJudgments;
                    return;
                }
                if ((dangerStage || earlyRetire) && !event.side && event.result.scored &&
                    (event.result.original.grade == 2 || event.result.original.grade == 4))
                    damageTicks.insert(event.tick);
                if (comboStage && !event.side) {
                    if (event.result.medal & 1) {
                        ++awards;
                        CHECK(bool(event.result.medal & 16) == excellentRoute);
                    }
                    if (event.result.original.grade == 4)
                        std::cerr << "miss object=" << event.object << " tick=" << event.tick
                                  << " kind=" << event.kind << " reason=" << event.result.original.reason << '\n';
                }
                if (event.visual && !(event.side == 1 && word(game+208) == 1)) {
                    labelRequests.emplace(event.tick,2*event.visual->lane+unsigned(event.side));
                    if (event.visual->drawImpact) ++impactRequests;
                }
                if (switchStage && !earlyRetire && !event.side && event.kind == 4 && event.result.original.reason == 5) {
                    const auto &o = played->objects.at(event.object);
                    auto &count = edges[o.source.id];
                    CHECK(event.result.scored && event.switchDirection == int(count%2));
                    if (++count == o.extraIndices.size()+1)
                        gestures.complete(o.source.id,event.tick);
                    ++boundaries;
                    if (!event.result.original.grade) ++switchJust;
                }
                if (event.side == 0 && event.result.original.grade == 0) {
                    ++stageHits;
                    if (event.kind == 3) ++bigbangHits;
                    if (event.kind == 1 && event.result.original.reason == 3) ++holdHeads;
                }
                if (event.side == 0 && event.kind == 1 && event.result.original.reason == 6 &&
                    event.result.original.grade == 3) ++holdTails;
            };
        };

        OriginalProcesses::PostCaution::VersusLayout vsLayout{};
        unsigned vsTicks = 0, readyTicks = 0, stampCount = 0;
        unsigned initialSpeed = 0, initialJust = 0;
        bool showedStamp = false;
        post.prepareVersus = [&](AvsArenaSpan scene) {
            auto setup = prepareVs(scene);
            // The real guest has no stamps. A second, trace-only fixture
            // exercises the original icon atlas and the two-row scroll bound.
            if (versusTrace && id == 7) {
                setup.stamps.clear();
                for (unsigned i = 0; i < 12; ++i) setup.stamps.push_back(i);
            }
            return setup;
        };
        post.bindVersus = [&](const auto &setup) {
            CHECK(versusBound && setup.song == confirmedSong && setup.difficulty == confirmedDifficulty);
            CHECK(!setup.players[0].name.empty() && !setup.players[1].name.empty());
            vsLayout = bindVsControls(setup);
            stampCount = unsigned(setup.stamps.size());
            CHECK(!vsLayout.jacket.empty() && vsLayout.captionSpace > 0);
            for (const auto &area : vsLayout.controls) CHECK(area.bounds[1] > 0 && area.bounds[3] > 0);
            return vsLayout;
        };
        post.drawVersus = [&](const auto &current,auto &labels) {
            CHECK(current.age == vsTicks);
            if (!vsTicks) {
                initialSpeed = current.speed;
                initialJust = current.just;
            }
            if (current.ready) {
                CHECK(current.skip && word(versus+152) == 0x100b6640);
                ++readyTicks;
            }
            if (current.stampIndex >= 0) showedStamp = true;
            if (versusTrace) {
                std::cout << "vs " << id << ' ' << current.age;
                for (unsigned field : {80,104,112,116,124,128,152,176,184,188,196,200,204,380,384,388,392,404,408})
                    std::cout << ' ' << word(versus+field);
                std::cout << ' ' << unsigned(versus[120]) << ' ' << unsigned(versus[192])
                          << ' ' << word(render.data()+744) << ' ' << word(render.data()+748)
                          << ' ' << word(render.data()+752) << ' ' << word(render.data()+756) << '\n';
            }
            drawVs(current,labels);
            vsFrame = current;
            ++vsTicks;
        };
        std::vector<unsigned> exitMethods;
        post.load = [&](unsigned row) {
            if (stageReleased) resultPackages.push_back(row);
            else if (vsRetired) {
                CHECK(row == data.stagePackages().at(stagePackages));
                ++stagePackages;
            } else if (retired) {
                CHECK(row == OriginalProcesses::PostCaution::versusPackages.at(vsPackages));
                ++vsPackages;
            }
            return loadStage(row);
        };
        post.prepareBattleStage = [&](const auto &choice) {
            CHECK(select && !retired && !select[507]);
            CHECK(word(select+88) == 0x100e3bd0 && choice.song == word(select+416));
            CHECK(choice.difficulty == word(select+420));
            confirmedSong = choice.song;
            confirmedDifficulty = choice.difficulty;
            finishedLocal = select[504];
            stageStamp = uint32_t(sessionTime()/1000);
            makeStage(choice);
        };
        post.release = [&](unsigned child) {
            if (child == 25) {
                retired = true;
                select = nullptr;
            } else if (child == 35) {
                vsRetired = true;
                versus = nullptr;
            } else if (child == 37) {
                game = playing = nullptr;
                stageReleased = true;
            } else if (child == 26) {
                resultScene = nullptr;
                resultReleased = true;
            }
            releaseSelection(child);
        };
        post.bind = [&](unsigned child) {
            bindVersus(child);
            if (child == 35) {
                CHECK(versus && retired && versusJoined && word(versus+396) == confirmedSong);
                CHECK(word(versus+400) == confirmedDifficulty && word(versus+392) == UINT32_MAX);
                CHECK(versus[417] && versus[418] && versus[419] && versus[420]);
                versusBound = true;
            }
        };
        if (!multiStage) {
            menu = {};
            menu.apply = [](unsigned row) { CHECK(row == 2 || row == 6); };
        }
        const auto free = tasks.freeCount();
        observeAllocation = [&](size_t n,uint8_t *block) {
            if (expectingSelection && n == 0x220 && !pendingSelection) pendingSelection = block;
            else if (!retired && n == 0x220 && !select) select = block;
            if (retired && !vsRetired && n == 0x1b8 && !versus) versus = block;
            if (stageReleased && n == 0x190 && !resultScene) resultScene = block;
            if (vsRetired && !stageReleased && n == 0x4c && !playing) playing = block;
            if (playing && n == 0xe4 && !game) game = block;
        };
        if (!multiStage) test::ProcessRig::startBattle(flow,id,[&](size_t n) {
            auto block = std::make_unique<uint8_t[]>(n);
            observeAllocation(n,block.get());
            return block;
        });
        std::string boundary;
        bool loaded = false;
        try {
            for (unsigned tick = 0; tick < 18000; ++tick) {
                auto sample = liveInput;
                if (rankTrace && resultFrames == 107)
                    sample.contacts[0] = {9600,true,true,false,384,680,false};
                auto press = [&](const OriginalProcesses::StartArea &area,unsigned contact) {
                    const auto x = (area.bounds[0]+area.bounds[1])*.5f;
                    const auto y = (area.bounds[2]+area.bounds[3])*.5f;
                    CHECK(x > 0 && y > 0);
                    sample.contacts[0] = {contact,true,true,false,int(area.tx+area.a*x+area.c*y),
                                            int(area.ty+area.b*x+area.d*y),false};
                };
                if (guideTicks == 20) press(genreArea,62);
                if (id == 8 && readyFrames == 4) press(nextArea,9601);
                if (inputTicks >= 4 && inputTicks < 9)
                    sample.contacts[0] = {70,true,inputTicks == 4,false,575-80*int(inputTicks-4),944,false};
                if (inputTicks == 15) press(levelArea,71);
                if (inputTicks == 24) sample.contacts[0] = {72,true,true,false,tapX,tapY,false};
                if (switchStage && (inputTicks == 29 || inputTicks == 33)) press(hardArea,81+inputTicks);
                if (inputTicks == (switchStage ? 41u : 37u)) press(decideArea,73);
                if (versus && vsFrame.ready) {
                    if (readyTicks == 3) press(vsLayout.controls[1],74);
                    if (readyTicks == 7) press(vsLayout.controls[3],75);
                    if (readyTicks == 11) press(vsLayout.controls[7],76);
                    if (readyTicks == 15 && stampCount) press(vsLayout.stamp,77);
                    if (readyTicks == 24 && id == 8) press(vsLayout.controls[0],78);
                }
                if (resultScene && plate && !entryDispatched && resultScene[120] && word(resultScene+116) == 1) {
                    CHECK(word(resultScene+80) == 0x100c2e50 && word(resultScene+172) == 35);
                    CHECK(word(resultScene+344) && word(resultScene+348) &&
                          word(resultScene+344) != word(resultScene+348));
                    CHECK(word(resultScene+356) && !word(resultScene+112));
                    CHECK(word(resultScene+124) == 1 && word(resultScene+128) == 1);
                    entryDispatched = true;
                }
                if (game && word(game+16) == 4) {
                    const auto live = actors.lock();
                    CHECK(live && (drained || earlyRetire) && word(game+12) == (expectRetire ? 3u : 2u));
                    for (const auto &p : live->players) CHECK(p.retired == expectRetire);
                }
                bm.advanceBootFrame(1.f/60.f);
                const auto drawnBefore = selectionTicks, vsBefore = vsTicks;
                const bool pair = sample.contacts[1].active;
                if (multiStage) sample = sampleContact(sample.contacts[0],sample.contacts[1]);
                const auto passesBefore = stageTicks, hitsBefore = stageHits;
                CHECK(flow.update(services,sample));
                CHECK(stageTicks <= passesBefore+2);
                if (stageTicks == passesBefore+2) {
                    ++extraPasses;
                    if (catchupAt && catchupAt == renderedStageFrames) {
                        CHECK(stageHits == hitsBefore+1 && touchSlots);
                        unsigned selected = 0;
                        for (unsigned i = 0; i < 15; ++i)
                            selected += touchSlots[64*i] && touchSlots[64*i+53];
                        CHECK(selected == 1);
                        ++catchupHits;
                    }
                }
                if (pair) {
                    CHECK(extraLineContact && touchOwner && touchSlots && word(touchOwner+0x424) == 1);
                    CHECK(word(touchOwner+0xdc) == 2 && touchOwner[424] && touchOwner[425]);
                    CHECK(flow.state().supplementalTouch && flow.state().supplementalPoints == 2);
                    unsigned live = 0;
                    for (unsigned j = 0; j < 15; ++j) {
                        const auto *slot = touchSlots+64*j;
                        if (!slot[0] || !(slot[32] & 3)) continue;
                        CHECK(word(slot+24) == word(touchOwner+224) && word(slot+28) == word(touchOwner+228));
                        ++live;
                    }
                    CHECK(live == 1);
                    ++linePairs;
                } else if (multiStage && flow.state().supplementalTouch &&
                           std::none_of(sample.contacts.begin(),sample.contacts.end(),
                                        [](const auto &point) { return point.active; })) {
                    CHECK(!flow.state().supplementalPoints);
                }
                if (resultScene && resultScene[66] && !resultJoined) {
                    CHECK(word(resultScene) == 0x10291f24 && resultScene[121]);
                    CHECK(word(resultScene+144) == 0x1028d6b4 && word(resultScene+168));
                    CHECK(word(resultScene+364) == 8 && word(resultScene+368) == UINT32_MAX);
                    CHECK(word(resultScene+372) == UINT32_MAX && !word(resultScene+384));
                    CHECK(tasks.wait(word(resultScene+68)) == 0);
                    resultJoined = true;
                }
                if (select && selectionTicks >= (switchStage ? 102u : pass == 0 ? 156u : 86u) && word(select+88)) {
                    exitMethods.push_back(word(select+88));
                    if (id == 7 && exitMethods.size() == 1) {
                        const auto &record = network.record();
                        CHECK(word(record.data()+12904) == 86 && word(record.data()+32) == 87);
                        CHECK(select[504] && record[13368]);
                    }
                }
                if (select && select[66] && !loaded) {
                    CHECK(word(select) == 0x1029090c && tasks.wait(word(select+68)) == 0);
                    loaded = true;
                }
                if (versus && versus[66] && !versusJoined) {
                    CHECK(word(versus) == 0x10292324 && tasks.wait(word(versus+68)) == 0);
                    versusJoined = true;
                }
                if (playing && playing[66] && !stageJoined) {
                    CHECK(word(playing) == 0x10290a34 && tasks.wait(word(playing+68)) == 0);
                    stageJoined = true;
                }
                const auto commands = flow.draw(tables.bootText,guestIdentity);
                if (switchStage && game) {
                    for (const auto &label : commands.labels) {
                        if (label.style != 15 || label.text != tables.unlockSongs.at(761).name) continue;
                        CHECK(label.centered && label.captionWidth && label.captionWidth < 500);
                        CHECK(label.x > 370 && label.x < 400);
                        titleTicks = std::max(titleTicks,label.captionAge);
                    }
                }
                OriginalBm2d::FrameLayers layers;
                auto frame = compose(commands,layers);
                if (resultScene && resultSound) {
                    CHECK(!frame.sprites.empty() && !frame.glyphs.empty());
                    if (resultFrames < entryFrames)
                        CHECK(frame.glyphBeforeSprite > 0 && frame.glyphBeforeSprite <= frame.sprites.size());
                    ++resultFrames;
                }
                if (game && word(game+12) == 2 && stageTicks) {
                    CHECK(bool(game[124]) == (post.tutorialClock.tick >= int32_t(word(game+224))));
                    CHECK(word(game+132) == extraPasses);
                    CHECK(word(game+108) == unsigned(stageCreated));
                    CHECK(word(game+120) == unsigned(stageProcessed));
                    if (comboStage && comboStart >= 0 && comboUpdates < 180)
                        CHECK(word(game+16) == UINT32_MAX);
                }
                if (game && word(game+12) == 4) {
                    CHECK(game[105] && bankRestored && post.stageResultReady);
                } else if (game && stageTicks) {
                    ++stageDraws;
                    if (word(game+12) == 3) ++endFrames;
                    CHECK(word(game+92) == 0 && word(game+96) == 3);
                    CHECK(word(game+208) == request.firstOption && word(game+212) == request.secondOption);
                    CHECK(!frame.glyphs.empty() && !frame.sprites.empty());
                }
                if (vsTicks != vsBefore) CHECK(!frame.glyphs.empty() && frame.sprites.size() > 40);
                if (selectionTicks != drawnBefore) CHECK(!frame.glyphs.empty() && frame.sprites.size() > 50);
                if (multiStage && resultScene && resultSound) {
                    CHECK(layers.cabinetGlyphCount > 0);
                    CHECK(commands.labels.back().rightAligned);
                    CHECK(data.menuRound() == (pass == 2 ? 3u : pass));
                }
                if (multiStage && menu.current && menu.ready) {
                    CHECK(layers.menuSprites);
                    ++barFrames;
                }
                frame.advanceTransition(post.render);
                unsigned slices = 1;
                if (stageTicks > passesBefore) {
                    ++renderedStageFrames;
                    // Exercise both directions using only the mixer cursor.
                    if (clockStage && (renderedStageFrames == 163 || renderedStageFrames == 201)) slices = 5;
                    if (clockStage && renderedStageFrames >= 179 && renderedStageFrames < 187) slices = 0;
                    if (clockStage && renderedStageFrames > 300 && !catchupAt && liveInput.contacts[0].active) {
                        catchupAt = renderedStageFrames;
                        slices = 5;
                    }
                    if (catchupAt && renderedStageFrames > catchupAt && renderedStageFrames <= catchupAt+4)
                        slices = 0;
                }
                for (unsigned slice = 0; slice < slices; ++slice)
                    sink->source->render(left.data(),right.data(),735);
                if (previewStarted) {
                    CHECK(audio.firstStreamMilliseconds() == 16);
                    previewStarted = false;
                }
                flow.finishFrame();
                flow.sampleStageClock();
                if (clockStage && stageTicks > passesBefore) {
                    maxLead = std::max(maxLead,post.tutorialClock.drift);
                    maxLag = std::min(maxLag,post.tutorialClock.drift);
                }
                audio.updateFrame(tables.bootText.volumeIds,tables.bootText.volumeCurve);
                if (stageTicks) songPosition = std::max(songPosition,audio.firstStreamMilliseconds());
                if (resumed) break;
                // Give the real worker its original 16 ms admission interval
                // in this host test, which otherwise runs without a display.
                if (audio.musicPending()) {
                    const auto deadline = std::chrono::steady_clock::now()+std::chrono::seconds(5);
                    while (audio.musicPending() && std::chrono::steady_clock::now() < deadline)
                        std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    CHECK(!audio.state().musicPending && !audio.state().musicResult);
                }
            }
        } catch (const Error &e) { boundary = e.what(); }
        std::cerr << "music flow=" << id << " rendered=" << selectionTicks << " genre=" << guideTicks
                  << " input=" << inputTicks << " start=" << startSong << " song=" << confirmedSong
                  << " moved=" << moved << " switched=" << switched << " next=" << boundary << '\n';
        std::cerr << "VS flow=" << id << " rendered=" << vsTicks << " ready=" << readyTicks
                  << " stamps=" << stampCount << " resources=" << stagePackages << '\n';
        std::cerr << "wall effects round=" << pass+1 << " requests=" << wallRequests.size()
                  << " started=" << wallStarts << " ended=" << wallEnds << '\n';
        CHECK(expectedWalls.empty() && wallStarts == wallRequests.size() && wallEnds <= wallStarts);
        if (holdStage)
            std::cerr << "hold contacts down=" << holdDowns << " up=" << holdUps << " heads=" << holdHeads
                      << " tails=" << holdTails << " local sparks=" << localSparks << '\n';
        std::cerr << "hold sparks round=" << pass+1 << " starts=" << sparkStarts
                  << " views=" << sparkViews << " peak=" << sparkPeak << '\n';
        post.updateTutorialDisplay = displayWarning;
        if (dangerStage)
            std::cerr << "danger start=" << warningStart << " end=" << warningEnd
                      << " frames=" << warningUpdates << " opaque=" << warningPeak
                      << " skipped=" << skippedHeads << '\n';
        if (expectRetire) std::cerr << "retirement ticks=" << retiredTicks << " moving=" << motionTicks
                                    << " judgments=" << retiredJudgments << " cue=" << failureCues
                                    << " launched=" << createdAtRetirement << "/" << stageCreated << '\n';
        post.updateShutter = shutter;
        post.play = savedPlay;
        post.updateStageCombo = displayCombo;
        if (comboStage)
            std::cerr << "combo awards=" << awards << " mask=" << awardMask << " start=" << comboStart
                      << " end=" << comboEnd << " updates=" << comboUpdates
                      << " sounds=" << comboCues << "/" << voiceCues << '\n';
        post.updateStageEffect = displayEffect;
        post.stageFlash = flash;
        std::cerr << "flash local=" << flashes[0] << " rival=" << flashes[1]
                  << " bigbang=" << flashes[2] << '\n';
        std::cerr << "hit effects round=" << pass+1 << " labels=" << labelsStarted
                  << " impacts=" << impactsStarted << " simultaneous=" << concurrent << '\n';
        std::cerr << "stage audio round=" << pass+1 << " events=" << rivalRows << " rival=" << rivalPlays
                  << " local=" << localPlays << " damage=" << damagePlays << '\n';
        std::cerr << "stage flow=" << id << " ticks=" << stageTicks << " draws=" << stageDraws
                  << " objects=" << stageCreated << " processed=" << stageProcessed
                  << " hits=" << stageHits << "/" << stageTouches << " end=" << endFrames
                  << " ms=" << songPosition << '\n';
        if (!boundary.empty())
            throw Error("Unexpected music selection boundary: "+boundary);
        CHECK(guideTicks == (pass == 0 ? 68u : 0u));
        CHECK(inputTicks >= 38 && moved && switched && cardSelected);
        std::cerr << "result frames=" << entryFrames << " displayed=" << resultFrames
                  << " ready=" << readyFrames << " child=" << childAfterResult << "\n";
        const bool terminal = multiStage && childAfterResult == OriginalProcessTable::end;
        CHECK(resumed && (terminal || childAfterResult == 25) && resultFrames > entryFrames);
        CHECK(network.record()[12864] && network.record()[12865]);
        CHECK(!network.record()[12916] && !network.record()[12917]);
        CHECK(!word(network.record().data()+13243));
        CHECK(readyFrames == (id == 8 ? 6u : 1801u) && !menu.timerEnabled);
        CHECK(data.battle().round == (multiStage ? pass+unsigned(!terminal) : 1u));
        CHECK(request.index == pass);
        CHECK(rankTrace ? awardFrames >= 340 : awardFrames == 0);
        post.updateUnlock = updateAward;
        post.resultAwards = resultAwards;
        CHECK(windows == 2 && plate && entryDispatched && entryFrames == (rankTrace ? 108u : 222u) && resultSound == 1);
        CHECK(bankRestored && stageReleased && post.stageResultReady);
        CHECK(resultJoined && resultBound && resultReleased && !resultScene && scorePanels == 2 && resultLabels == 2);
        std::vector<unsigned> expected{40,41,38,39,10,75,59,60,61,66,9,13,14,10,62};
        const bool alternate = word(data.block(data.owner(OriginalGameData::Kind::phase)).bytes+52) >= 2;
        expected.push_back(alternate ? 80 : 78);
        expected.push_back(alternate ? 81 : 79);
        CHECK(resultPackages == expected);
        CHECK(!game && !playing && data.battle().awards[request.index].empty());
        std::cerr << "handoff flow=" << id << " bank=restored released=37 requested=26 packages=17\n";
        if (clockStage) {
            std::cerr << "clock lead=" << maxLead << " lag=" << maxLag << " extra=" << extraPasses
                      << " held=" << repeatedTicks << " frames=" << renderedStageFrames << '\n';
            CHECK(extraPasses && repeatedTicks && maxLead > 50 && maxLag < -50);
            CHECK(catchupHits == 1);
        }
        CHECK(resultWritten && (drained || earlyRetire) && sawNotes && stageTicks > 150);
        CHECK(stageDraws == renderedStageFrames && stageTicks == renderedStageFrames+extraPasses);
        CHECK(endFrames == (expectRetire ? 121u : 0u) && retiredTicks == endFrames);
        CHECK(failureCues == unsigned(expectRetire) && shutterTicks == endFrames);
        CHECK(played && stageProcessed > 0);
        if (earlyRetire) {
            CHECK(!drained && !stageTouches && !stageHits && retiredJudgments && motionTicks > 0);
            CHECK(stageCreated > createdAtRetirement && stageCreated < int(played->objects.size()));
        } else CHECK(stageCreated == int(played->objects.size()));
        CHECK(songPosition > 1000 && songStarts == startsBefore+1 && actors.expired());
        if (multiStage || versusTrace) {
            if (!earlyRetire) CHECK(rivalRows == (switchStage ? 27u : pass ? 30u : 35u));
            CHECK(rivalPlays == rivalRows && damagePlays == damageTicks.size());
            if (dangerStage) {
                CHECK(warningStart > 0 && warningPeak && warningEnd > warningStart);
                CHECK(warningUpdates == unsigned(warningEnd-warningStart) && skippedHeads == 5);
                CHECK(warningUpdates == 3007 && warningPeak == 2967);
                CHECK(damageTicks.size() == 4 && flashes[0] == 5);
                CHECK(tapUps.empty() && heldFingers.empty() && holdDowns == 3 && holdUps == 3);
            } else if (comboStage) {
                CHECK(tapUps.empty() && heldFingers.empty() && holdDowns == 3 && holdUps == 3);
                CHECK(awards == 1 && comboCues == 1 && voiceCues == 1 && comboUpdates == 180);
                CHECK(comboStart == 5886 && comboEnd == 6065 && int(stageTicks) == comboEnd);
                CHECK(holdHeads == 3 && holdTails == 3 && stageTouches == 133);
                CHECK(!flashes[0] && !flashes[1] && flashes[2] == 14);
                CHECK(awardMask == (0x3f00u | (excellentRoute ? 0x50u : 5u)));
            } else if (holdStage) {
                CHECK(holdDowns && holdDowns == holdUps && heldFingers.empty());
                CHECK(holdHeads == 3 && holdTails == 3 && localSparks == 272 && localPlays == 121);
                CHECK(sparkStarts == 520 && sparkViews == 11980 && sparkPeak == 36);
            } else if (bigbangStage) {
                CHECK(bigbangHits == 14 && flashes[2] == bigbangHits && flashes[0] == 83);
                CHECK(localPlays == stageHits);
            } else CHECK(localPlays == (id == 7 || earlyRetire ? 0u : switchStage ? 468u : pass ? 130u : 117u));
            if (!holdStage && !comboStage) CHECK(flashes[0] > 0);
            CHECK(labelsStarted && impactsStarted && concurrent > 0);
            // The CPU can place two judgments on the same lane in a tick.
            // Only the final restart of that lane is presented.
            CHECK(labelsStarted == labelRequests.size() && impactsStarted == impactRequests);
            if (switchStage && !earlyRetire) {
                // Exit particles consume the shared stream before CPU decisions.
                CHECK(sparkStarts == 795 && sparkViews == 17844 && sparkPeak == 18);
                CHECK(labelsStarted == 1692 && impactsStarted == 1790);
                CHECK(wallStarts > 0 && wallEnds > 0 && wallStarts > wallEnds);
            }
            if (reflecRoute && !pass) CHECK(wallStarts && wallEnds);
            if (!pass) {
                CHECK(sparkStarts && sparkViews > sparkStarts && sparkPeak > 1);
                if (multiStage && !holdStage && !comboStage && !dangerStage) CHECK(sparkStarts == 248 && sparkViews == 5752 && sparkPeak == 18);
            }
        }
        if (earlyRetire) {
            CHECK(flashes[0] && damagePlays && warningStart >= 0);
        } else if (switchStage) {
            CHECK(gestures.idle() && gestures.presses == 104 && gestures.releases == 104);
            CHECK(switchDraws && boundaries == gestures.objects+gestures.segments && switchJust == boundaries);
            CHECK(stageProcessed == 1800 && stageTouches == 384 && stageHits == 557);
            std::cerr << "stage effects markers=" << markerDraws << " links=" << chainDraws
                      << " caption ticks=" << titleTicks << '\n';
            CHECK(markerDraws && chainDraws && titleTicks > 120);
            std::cerr << "WHITE HARD switches=" << gestures.objects << " boundaries=" << boundaries
                      << " JUST=" << switchJust << " presses=" << gestures.presses
                      << " releases=" << gestures.releases << " held views=" << switchDraws << '\n';
        } else if (comboStage || dangerStage) CHECK(stageHits+unsigned(comboRoute) == stageTouches+holdHeads);
        else if (holdStage) CHECK(stageTouches == 117 && stageHits >= holdHeads+holdTails);
        else if (continuing) CHECK(stageTouches == 130 && stageHits == stageTouches);
        else CHECK(id == 8 ? stageHits == 117+bigbangHits && stageTouches == stageHits :
                             !stageTouches && !stageHits);
        if (extraLineContact) {
            CHECK(linePairs > 0);
            std::cerr << "line pairs stage=" << pass+1 << " samples=" << linePairs
                      << " hits=" << stageHits << '\n';
        }
        CHECK((!guideTicks || guideSong != startSong) && confirmedSong == tapSong && retired && versusBound);
        CHECK(vsPackages == 5 && versusJoined && selectionTicks == (switchStage ? 105u : pass == 0 ? 159u : id == 7 ? 92u : 89u));
        CHECK(vsRetired && stageJoined && stagePackages == 14);
        CHECK(!flow.state().supplementalTouch && !flow.state().supplementalPoints);
        CHECK(showedStamp == (stampCount > 0));
        if (versusTrace && id == 7) CHECK(stampCount == 12);
        CHECK(readyTicks >= (id == 8 ? 24u : 720u));
        CHECK(vsFrame.speed == std::min(20u,initialSpeed+1) && vsFrame.just != initialJust);
        CHECK(vsFrame.color == 2 && vsFrame.side == 1);
        if (id == 7) {
            CHECK(exitMethods == std::vector<unsigned>({0x100e6120,0x100e6120,0x100e4a90,
                                                        0x100e4a90,0x100e49b0,0x100e3bd0}));
            const auto &record = network.record();
            CHECK(word(record.data()+32) == 3600 && word(record.data()+44) == 1800 &&
                  !word(record.data()+20) && record[13368]);
        } else {
            CHECK(exitMethods == std::vector<unsigned>({0x100e4e60,0x100e49b0,0x100e3bd0}));
        }
        CHECK(modes.size() >= 3 && modes[modes.size()-3] == 16 &&
              modes[modes.size()-2] == 15 && modes.back() == 12);
        const auto *stages = data.block(data.owner(OriginalGameData::Kind::stageResult)).bytes;
        const auto *stage = stages+4+1780*request.index;
        CHECK(word(stages+10684) == request.index+unsigned(!terminal) && bool(stage[297]) == !terminal);
        if (multiStage) {
            for (unsigned i = 0; i < priorRows.size(); ++i)
                CHECK(!std::memcmp(priorRows[i].data(),stages+4+1780*i,1780));
            priorRows.emplace_back(stage,stage+1780);
        }
        CHECK(word(stage) == (id == 7) && word(stage+8) == confirmedSong && word(stage+12) == confirmedDifficulty);
        CHECK(word(stage+16) == confirmedDifficulty && word(stage+20) == 1);
        CHECK(!stage[28] && word(stage+32) == 1 && word(stage+1176) < 16 && stage[1180]);
        CHECK(word(stage+836) == 13 && word(stage+1156) == 13);
        const auto currentCard = cardStats(word(stage+840));
        const unsigned divisor = confirmedDifficulty == 0 ? 1 : confirmedDifficulty == 1 ? 2 : 3;
        CHECK(priorCard[0] < 9 && currentCard[2] == 1);
        CHECK(currentCard[1] == priorCard[1]+word(stage+1468)/divisor);
        std::cerr << "character flow=" << id << " prior=" << priorCard[1]
                  << " xp=" << currentCard[1] << " level=" << currentCard[0] << '\n';
        const auto *config = data.block(data.owner(OriginalGameData::Kind::playerConfig)).bytes;
        CHECK(!std::memcmp(stage+1320,data.battle().setup.data()+0x98,92));
        CHECK(!std::memcmp(config+8,data.battle().setup.data()+24,128));
        CHECK(word(config+196) == vsFrame.speed && word(stage+1060) == vsFrame.speed);
        CHECK(word(config+204) == vsFrame.just && word(stage+1068) == vsFrame.just);
        CHECK(word(config+200) == 2 && word(stage+1064) == 2);
        CHECK(stage[128] && stage[204] && !word(stage+1656));
        CHECK(word(stage+1660) == (multiStage && pass == 2 && !switchStage ? 130u : 0u));
        if (multiStage) {
            constexpr unsigned xp[] = {709,1493,2277};
            CHECK(pass < 3 && terminal == (pass == 2));
            CHECK(confirmedSong == (switchStage ? 761u : pass ? 646u : 700u));
            CHECK(confirmedDifficulty == (switchStage ? 3u : 0u));
            reflecBonus += 10*reflected;
            // 14 extra JUSTs add 84 and the larger max combo adds six
            // more at 1015F6E0, taking song 700 from 709 to 799.
            if (holdStage) {
                CHECK(word(stage+1468) == 817);
                holdPoints = word(stage+1468)-709;
            }
            if (comboStage) {
                CHECK(word(stage+1468) == (excellentRoute ? 944u : 942u));
                CHECK((word(stage+1508)&65535) == (excellentRoute ? 10000u : 9977u));
                holdPoints = word(stage+1468)-709;
            }
            if (dangerStage) {
                CHECK(word(stage+1076) == 1 && word(stage+1732) > 3000);
                CHECK(word(stage+1468) == 912 && (word(stage+1508)&65535) == 9664);
                holdPoints = word(stage+1468)-709;
            }
            if (earlyRetire) CHECK(!word(stage+1732) && !word(stage+1468) && word(stage+1516) == 1);
            const auto total = earlyRetire ? 1493u : switchStage ? 1493u+3348u/3 :
                               xp[pass]+reflecBonus+holdPoints+(bigbangRoute ? 90u : 0u);
            CHECK(currentCard[0] == (earlyRetire ? priorCard[0] : pass) && currentCard[1] == total);
            const auto *record = data.block(data.owner(OriginalGameData::Kind::musicRecord)).bytes+
                                 4+148*(confirmedSong+945*confirmedDifficulty);
            CHECK(word(record+8) == (pass == 2 && !switchStage ? 2u : 1u));
        }
        for (unsigned side = 0; side < 2; ++side) {
            const auto &notes = data.battle().notes[request.index][side];
            CHECK(!notes.empty());
            unsigned hits = 0;
            for (size_t j = 0; j < notes.size(); j += 4) {
                if (side != request.side) CHECK(word(notes.data()+j) == 0x06007fff);
                if (notes[j+3] <= 1) ++hits;
            }
            CHECK(hits == word(stage+1536+4*side));
        }
        CHECK(events.size() == eventsBefore+unsigned(id == 7));
        if (id == 7) CHECK(events.back() == "/coin/single_local");
        CHECK(word(data.battle().setup.data()+0xf4) == 1);
        std::cerr << "preview flow=" << id << " requests=" << previewRequests
                  << " starts=" << previewPlays << " final=" << requestedSong << '\n';
        CHECK(previewRequests == (pass == 0 ? 2u : 1u) && previewPlays == previewRequests && requestedSong == tapSong);
        CHECK(!audio.firstStreamMilliseconds());
        CHECK(loaded && tasks.freeCount() == free && menu.current == 6);
        CHECK(finishedLocal == (id == 7) && network.state().musicSearch.attempts == unsigned(id == 8));
        CHECK(!bm.state().primitiveBytes);
        const auto &battle = data.battle();
        CHECK(battle.active && word(battle.setup.data()) == (id == 7));
        CHECK(std::count(battle.songs.begin(),battle.songs.end(),1) > 0);
        for (unsigned i = 0; i < battle.songs.size(); ++i)
            CHECK(bool(battle.songs[i]) == (std::count(battle.charts[i].begin(),battle.charts[i].end(),1) != 0));
        CHECK(files.registry().mountedCount() == 1);
        ++roundsPlayed;
        if (multiStage) {
            std::cerr << "round " << roundsPlayed << " song=" << confirmedSong << " next=" << childAfterResult << "\n";
            if (!terminal) {
                CHECK(pendingSelection && word(pendingSelection) == 0x1029090c);
                continue;
            }
            CHECK(!pendingSelection);
        }
        if (!terminal) flow.stop();
        if (terminal) {
            CHECK(flow.contains(2) && !flow.contains(8) && !flow.contains(31));
            route.insert(route.end(),{8,8});
            CHECK(entries == route);
            // Exercise a service interruption on the way back to attract.
            serviceStatus = 2;
            auto &end = flow;
            CHECK(menu.managed && menu.current == 6);
            const auto endMusic = post.startEndMusic;
            unsigned musicCalls = 0, endFrames = 0, gameFrames = 0, fadeFrames = 0;
            const auto eventsAtEnd = events.size();
            const auto playEnd = post.play;
            auto expectedRandom = random;
            const int32_t voice = 0x2000+80*(127+(expectedRandom.next()&3));
            std::vector<int32_t> endCues;
            post.play = [&](int32_t id) {
                endCues.push_back(id);
                playEnd(id);
            };
            CHECK(end.contains(72) && end.contains(73));
            CHECK(end.state().photoWindowTicks > 18000 && !end.state().photoCaptureRequested);
            const auto &uploader = end.state().photoService;
            CHECK(end.contains(74) && end.state().photoWindowTicks == end.state().photoServiceTicks);
            CHECK(uploader.enabled && uploader.waiting && !uploader.idle && !uploader.failed);
            CHECK(uploader.rpcTask && uploader.worker && uploader.worker != uploader.rpcTask);
            CHECK(uploader.capacity == 0x200000 && uploader.event && uploader.mutex && uploader.statusMutex);
            CHECK(!end.state().photoCaptureUnavailable && moduleRegistrations == 1);
            CHECK(tasks.freeCount()+2 == beforeApplication);
            std::cerr << "photo service ticks=" << end.state().photoServiceTicks
                      << " workers=2 offline waiting registered=" << moduleRegistrations << "\n";
            selection.testEnabled = false;
            post.startEndMusic = [&] {
                endMusic();
                CHECK(audio.effect(189).variant == 4);
                ++musicCalls;
            };
            uint8_t *owner = nullptr;
            bool joined = false, bound = false, timed = false, released = false;
            std::vector<unsigned> loads;
            post.load = [&](unsigned row) {
                loads.push_back(row);
                return loadStage(row);
            };
            post.bind = [&](unsigned scene) {
                CHECK(scene == 31 && owner && joined && !owner[216] && !bound);
                bindVersus(scene);
                bound = true;
            };
            post.displayTiming = [&](unsigned mode,double bpm) {
                if (mode == 17) {
                    CHECK(bpm == 1 && timed && durations.size() == 1 && !locationReads);
                    return;
                }
                CHECK(mode == 5 && bpm == 140 && bound && !timed);
                CHECK(word(owner+80) == 0x100bd3c0 && word(owner+180) == 10);
                CHECK(word(owner+172) == 6 && word(owner+208) && word(owner+212));
                timed = true;
            };
            post.release = [&](unsigned scene) {
                CHECK(scene == 31);
                releaseSelection(scene);
                released = true;
            };
            observeAllocation = [&](size_t size,uint8_t *block) {
                if (size == 232 && !owner) owner = block;
            };
            parentFrame();
            CHECK(end.contains(31) && owner && entries.back() == 31);
            std::string stopped;
            try {
                for (unsigned i = 0; i < 1100 && !released; ++i) {
                    OriginalCabinetInput::Frame sample{};
                    const unsigned gate = owner && word(owner+80) == 0x100bcb40 ? 250 : 90;
                    if (owner && (word(owner+124) == gate-1 || (skipEnd && word(owner+124) == gate)))
                        sample.contacts[0] = {i+1,true,true,false,384,680,false};
                    sample = sampleContact(sample.contacts[0]);
                    bm.advanceBootFrame(1.f/60.f);
                    CHECK(end.update(services,sample));
                    CHECK(owner && word(owner) == 0x102921a4 && owner[121]);
                    if (word(owner+124)) {
                        std::cout << "cardout";
                        for (unsigned off : {80,104,112,116,124,128}) std::cout << ' ' << word(owner+off);
                        std::cout << ' ' << unsigned(owner[120]) << '\n';
                    }
                    if (owner[66] && !joined) {
                        CHECK(tasks.wait(word(owner+68)) == 0);
                        joined = true;
                    }
                    const auto commands = end.draw(tables.bootText,guestIdentity);
                    OriginalBm2d::FrameLayers layers;
                    auto frame = compose(commands,layers);
                    if (word(owner+80) == 0x100bcb40) {
                        CHECK(!data.battle().active && locationReads == 1);
                        ++gameFrames;
                        CHECK(word(owner+124) == gameFrames);
                        if (gameFrames == 100) CHECK(frame.glyphBeforeSprite < frame.sprites.size());
                    } else if (word(owner+80) == 0x100bc7f0) {
                        ++fadeFrames;
                        if (fadeFrames > 2) CHECK(layers.fadeSprites);
                    } else if (word(owner+112) == 2) {
                        if (endFrames) {
                            CHECK(!frame.sprites.empty() && !frame.glyphs.empty());
                            CHECK(commands.labels.size() == 2 && commands.labels[0].wideText == tables.fonts.phrases[77].text);
                            CHECK(commands.labels[0].x == 384);
                            if (endFrames >= 10) CHECK((commands.labels[0].color>>24) == 255);
                        } else CHECK(commands.labels.size() == 1 && commands.labels.back().cabinetLayer);
                        ++endFrames;
                        CHECK(word(owner+128) == endFrames);
                    }
                    frame.advanceTransition(post.render);
                    sink->source->render(left.data(),right.data(),735);
                    audio.updateFrame(tables.bootText.volumeIds,tables.bootText.volumeCurve);
                    end.finishFrame();
                }
            } catch (const Error &e) { stopped = e.what(); }
            std::cerr << "card-out packages=" << loads.size() << " gameover=" << gameFrames
                      << " fade=" << fadeFrames << " duration=" << (durations.empty() ? UINT32_MAX : durations[0])
                      << " released=" << released << " next=" << stopped << '\n';
            if (!stopped.empty()) {
                end.stop();
                throw Error(stopped);
            }
            CHECK(gameFrames == (skipEnd ? 251u : 451u) && fadeFrames == 16);
            CHECK(events.size() == eventsAtEnd+1 && events.back() == "/coin/end" && selection.testEnabled);
            CHECK(random.words == expectedRandom.words);
            CHECK(endCues == std::vector<int32_t>({0x2000+213*80,voice,0x2000+194*80}));
            std::cerr << "guest display frames=" << endFrames << " music=" << musicCalls << "\n";
            CHECK(endFrames == (skipEnd ? 89u : 359u) && musicCalls == 1);
            const auto *aux = network.auxiliary().image.data();
            CHECK(word(aux+4) == 0x10083200 && word(aux+52) == 0x10083160 && !aux[96] && !aux[97]);
            CHECK(joined && bound && timed && released && tasks.freeCount() == free);
            CHECK(loads == std::vector<unsigned>({21,22,57,58}));
            const auto *account = data.block(data.owner(OriginalGameData::Kind::account)).bytes;
            CHECK(!account[20] && !account[21] && !word(account+160) && !word(account+164));
            CHECK(durations.size() == 1 && durations[0] > 0 && !data.battle().active);
            for (const auto &stage : data.battle().notes)
                for (const auto &side : stage) CHECK(side.empty());
            CHECK(end.contains(2) && !end.contains(31) && !end.contains(4));
            parentFrame();
            route.insert(route.end(),{31,4});
            CHECK(entries == route);
            std::cout << "parent-trace";
            for (auto id : entries) std::cout << ' ' << id;
            std::cout << '\n';
            CHECK(deadlines.size() == 2*(entryResets+1+unsigned(timeoutFirst)));
            for (unsigned i = 0; i < deadlines.size(); ++i) CHECK(deadlines[i] == 3+i%2);
            entryEvents.push_back("/coin/pp_event_play");
            CHECK(appEvents == entryEvents);
            CHECK(end.contains(4) && parent && word(parent+44) == 4);
            CHECK(word(parent+48) == 4 && word(parent+52) == 31);
            parentFrame();
            CHECK(end.state().currentScene == 4 && resets == entryResets+1 && initializations == resets);
            CHECK(prepares == 1 && configures == 1 && end.contains(72));
            CHECK(audio.library()[329516] && attract.first() == 20);
            CHECK(audio.library()[329517] == std::clamp(attract.volume,0,10));
            std::cerr << "app return 23 -> 8 -> 31 -> 4, parent retained\n";
            observeAllocation = [&](size_t size,uint8_t *block) {
                if (!noticeOwner && size == 240) noticeOwner = block;
            };
            parentFrame();
            CHECK(end.contains(20) && noticeOwner && word(noticeOwner) == 0x1028d42c);
            for (unsigned i = 0; i < 156; ++i) parentFrame();
            CHECK(joinedNotice && noticeStarts == 1 && panels >= 150 && end.contains(20));
            CHECK(word(noticeOwner+176) == 0x100c66b0);
            if (skipEnd) {
                selection.ownerCode = 2014;
                selection.ownerDetail = 42;
                parentFrame();
                CHECK(word(noticeOwner+200) == 0x100c66a0);
                serviceStatus = 3;
                parentFrame();
                CHECK(end.contains(20) && word(noticeOwner+176) == 0x100c66a0);
            } else {
                serviceStatus = 3;
                parentFrame();
                noticeOwner = nullptr;
                CHECK(!end.contains(20) && word(post.render.data+736) == 0xffffffffu);
                CHECK(!bm.state().progressLayers[0] && selection.testEnabled);
                reachTitle();
                CHECK(runtime.slotBalance()[0] == 0 && coinStarts == 1);
                std::cerr << "guest return -> 13 -> 14 -> 15 -> 16, balance=0\n";
            }
            std::cerr << "notice panels=" << panels << " next=" << (skipEnd ? 20 : 13) << '\n';
            if (skipEnd) {
                struct OfflineWait final : OriginalTestReadinessSource {
                    unsigned starts = 0;
                    void beginTestWait() override { ++starts; }
                    int32_t readTestWaitStatus() override { return -15; }
                } wait;
                Ea3BookkeepingData book;
                book.begin(41000);
                using BookCommand = Ea3BookkeepingData::Command;
                book.command(BookCommand::enable,1,1,41000);
                OriginalTestBindings test{};
                test.render = post.render;
                test.content = &tables.test;
                test.game.save = [&](const auto &) { ++extraSettingsWrites; return false; };
                test.game.resetContinuation = [&] {
                    ++continuationResets;
                    data.resetContinuation();
                };
                test.network.regionSetting = 0;
                test.network.discovery = [] { return std::string("Offline"); };
                test.network.refresh = [&] { ++networkChecks; };
                test.networkCheck.seconds = [&] { return uint32_t(sessionTime()/1000); };
                test.networkCheck.participation = [] { return 2; };
                test.networkCheck.adapter = [] {
                    OriginalTestNetworkCheck::Adapter adapter;
                    adapter.addresses[0] = 0x120200c0;
                    adapter.addresses[1] = 0x00ffffff;
                    return adapter;
                };
                test.network.save = [&](const auto &) { ++extraSettingsWrites; return false; };
                test.clock.milliseconds = [] { return 1798701723000ull; };
                test.bookkeeping.milliseconds = test.clock.milliseconds;
                test.bookkeeping.activeMilliseconds = [] { return 41000ull; };
                test.bookkeeping.timer = &data.testCabinet().timer;
                test.bookkeeping.command = [&](auto cmd,uint32_t a,uint32_t b) {
                    CHECK(cmd == BookCommand::enabled || cmd == BookCommand::series ||
                          cmd == BookCommand::summary || cmd == BookCommand::time ||
                          cmd == BookCommand::variableSum || cmd == BookCommand::duration);
                    ++bookReads;
                    return book.command(cmd,a,b,41000);
                };
                test.clock.save = [&](const auto &) { ++extraSettingsWrites; return false; };
                test.systemInfo.softIdCode = "MBR:J:A:A:2019121100";
                test.systemInfo.avs2Version = "2.15.8 r6631";
                test.sound.audio = &audio;
                test.sound.save = [&](const auto &) { ++soundWrites; return false; };
                test.sound.canReport = [&] { return network.state().serviceState == 0; };
                test.checkLayers = [&](uint32_t id) { bm.setDisplayCheck(id); };
                test.ticks = [] { return 41000u; };
                test.gates = [] { return OriginalTestMain::Gates{}; };
                test.transferActive = [] { return false; };
                test.resetNetwork = [&] { network.resetSession(); };
                test.main = [&] {
                    OriginalTestMain::Services local{wait,[] { return 41000ull; },
                        [&](auto command,uint32_t a,uint32_t b) { return book.command(command,a,b,41000).value; },
                        [](const auto &) { return false; },[] { return -15; },
                        [&](bool enabled) { bm.setProgressEnabled(enabled); }};
                    return std::make_unique<OriginalTestMain>(tables,0,data.testCabinet(),std::move(local));
                };
                const auto clock = test.ticks;
                test.resetData = [&,clock] { data.resetSession(tables,clock,[] { return std::nullopt; }); };
                end.bindTest(std::move(test));
                CHECK(port.set(CabinetControls::Key::test,true));
                selection.testEnabled = false;
                parentFrame();
                CHECK(end.contains(20) && !selection.testRequested);
                selection.testEnabled = true;
                parentFrame();
                CHECK(end.contains(20) && !selection.testRequested);
                CHECK(port.set(CabinetControls::Key::test,false));
                parentFrame();
                CHECK(port.set(CabinetControls::Key::test,true));
                parentFrame();
                CHECK(port.set(CabinetControls::Key::test,false));
                noticeOwner = nullptr;
                CHECK(!end.contains(20) && selection.testRequested && end.contains(4));
                parentFrame();
                CHECK(!end.contains(4) && end.contains(2));
                parentFrame();
                CHECK(end.contains(3) && !selection.testRequested && entries.back() == 3);
                CHECK(appEvents.size() == entryEvents.size()+1 && appEvents.back() == "/coin/reset");
                CHECK(runtime.shop.testing && runtime.coinBlocked && runtime.creditMode == 2 && appTiming == 1);
                for (unsigned n = 0; n < 12 && !testDrawn; ++n) parentFrame();
                CHECK(end.contains(38) && end.state().testActive && testDrawn && wait.starts == 1);
                std::cerr << "TEST from service notice via 20 -> 4 -> 2 -> 3 -> 38\n";
                // Submit iPad taps at the centers from the five-button table.
                // Every tap goes through the grid, calibration and active page.
                unsigned tapId = 60000;
                auto tap = [&](unsigned key) {
                    const auto &b = tables.controls.buttons[key];
                    CHECK(port.beginContact(++tapId,b.x+32,b.y+32));
                    parentFrame();
                    CHECK(port.endContact(tapId));
                    parentFrame();
                };
                parentFrame();
                tap(4);
                CHECK(end.contains(39) && end.state().ioPage == 39);
                tap(1);
                tap(1);
                tap(4);
                CHECK(end.contains(42) && end.state().displayCheck == 42);
                CHECK(port.beginContact(++tapId,384,680));
                parentFrame();
                CHECK(port.moveContact(tapId,544,788));
                parentFrame();
                CHECK(port.endContact(tapId));
                parentFrame();
                CHECK(end.state().displayCheck == 42 && touchCheckMarkers == 2 && touchCheckGrids >= 4);
                CHECK(port.set(CabinetControls::Key::service,true));
                parentFrame();
                CHECK(port.set(CabinetControls::Key::service,false));
                parentFrame();
                CHECK(!end.contains(42) && end.state().ioPage == 39);
                for (unsigned i = 0; i < 3; ++i) tap(0);
                tap(4);
                CHECK(!end.contains(39) && end.contains(38) && end.state().testReturns == 1);
                // Continue on the same application stack. Use calibrated
                // contacts and discard edits so this mounted run stays read-only.
                const auto cabinet = data.testCabinet().record;
                std::array<uint8_t,12> opening{};
                std::memcpy(opening.data(),cabinet.data+200,opening.size());
                for (unsigned i=0; i<5; ++i) tap(1);
                tap(4);
                CHECK(end.contains(63) && audio.library()[329516] && soundPages);
                CHECK(audio.library()[329517] == opening[0] && audio.effect(189).variant == 5);
                tap(opening[0] ? 2 : 3);
                CHECK(audio.library()[329517] != opening[0]);
                tap(1);
                CHECK(!audio.library()[329516]);
                for (unsigned i=0; i<370; ++i) parentFrame();
                tap(1);
                for (unsigned i=0; i<245; ++i) parentFrame();
                CHECK(scaleSides == 3 && phaseSides == 3);
                tap(1);
                tap(opening[4] ? 2 : 3);
                CHECK(audio.library()[329518] != opening[4]);
                tap(1);
                tap(opening[8] ? 2 : 3);
                CHECK(audio.library()[329519] != opening[8]);
                tap(1);
                tap(1);
                tap(1);
                tap(4);
                CHECK(end.contains(63) && soundQuestions && !soundWrites);
                tap(4);
                for (unsigned n=0; n<128 && end.contains(63); ++n) parentFrame();
                CHECK(!end.contains(63) && end.contains(38) && !soundWrites);
                CHECK(!std::memcmp(opening.data(),cabinet.data+200,opening.size()));
                CHECK(audio.library()[329518]==opening[4] && audio.library()[329519]==opening[8]);
                parentFrame();
                CHECK(end.state().testReturns == 2 && soundDiscard == 121);
                std::cerr << "SOUND OPTIONS frames=" << soundPages << " scale=" << scaleSides
                          << " phase=" << phaseSides << " discard=" << soundDiscard
                          << " writes=" << soundWrites << '\n';
                // Replay the exact failing destinations from the build 250 logs.
                auto waitForMain = [&](unsigned id,unsigned returns) {
                    for (unsigned n=0; n<8 && end.contains(id); ++n) parentFrame();
                    CHECK(!end.contains(id) && end.contains(38));
                    parentFrame();
                    CHECK(end.state().testReturns == returns);
                };
                // Open GAME OPTIONS through the actual main menu, change the
                // first selector and try SHOP CLOSE before discarding edits.
                const Bytes originalGame(cabinet.data+20,cabinet.data+52);
                tap(1); tap(4);
                CHECK(end.contains(64) && gameOptionsFrames);
                tap(3);
                tap(1); tap(1); tap(1);
                const bool unset = !cabinet.data[52] && !word(cabinet.data+40);
                tap(3);
                if (unset) {
                    for (unsigned n=0; n<121; ++n) parentFrame();
                    CHECK(clockWarnings == 121);
                }
                tap(0); tap(0); tap(0); tap(0);
                tap(4);
                CHECK(gamePrompts && !extraSettingsWrites);
                tap(4);
                for (unsigned n=0; n<125 && end.contains(64); ++n) parentFrame();
                waitForMain(64,3);
                CHECK(gameDiscards == 121 && continuationResets == 1 && !extraSettingsWrites);
                CHECK(std::equal(originalGame.begin(),originalGame.end(),cabinet.data+20));
                CHECK(word(cabinet.data+16) == word(cabinet.data+48));
                std::cerr << "GAME OPTIONS frames=" << gameOptionsFrames << " warnings=" << clockWarnings
                          << " discard=" << gameDiscards << " resets=" << continuationResets << '\n';
                for (unsigned i=0; i<3; ++i) tap(1);
                tap(4);
                CHECK(end.contains(48) && networkFrames);
                const Bytes originalNet(cabinet.data+248,cabinet.data+280);
                tap(4);
                CHECK(end.contains(50) && shopDraws && shopCells);
                tap(4); tap(4); // Choose the first character on the first page.
                tap(0); tap(4);
                CHECK(!end.contains(50) && end.contains(48));
                tap(1); tap(4);
                CHECK(networkChecks == 1 && end.contains(49) && checksDrawn);
                CHECK(port.set(CabinetControls::Key::service,true));
                parentFrame();
                CHECK(end.contains(49));
                CHECK(port.set(CabinetControls::Key::service,false));
                parentFrame();
                CHECK(!end.contains(49) && end.contains(48));
                parentFrame();
                tap(4);
                CHECK(networkChecks == 2 && end.contains(49));
                CHECK(port.beginContact(++tapId,384,680));
                parentFrame();
                CHECK(end.contains(49));
                CHECK(port.endContact(tapId));
                parentFrame();
                CHECK(!end.contains(49) && end.contains(48));
                parentFrame();
                tap(0); tap(0); tap(4);
                CHECK(netQuestions && !extraSettingsWrites);
                tap(4); // Decline the edit and verify the original 32 bytes.
                for (unsigned n=0;n<125 && end.contains(48);++n) parentFrame();
                waitForMain(48,4);
                CHECK(netDiscards == 121 && !extraSettingsWrites);
                CHECK(std::equal(originalNet.begin(),originalNet.end(),cabinet.data+248));
                std::cerr << "NETWORK OPTIONS name frames=" << shopDraws << " characters=" << shopCells
                          << " check frames=" << checksDrawn << " discarded=" << netDiscards << '\n';
                tap(1); tap(4);
                CHECK(end.contains(51) && bookFrames && bookReads);
                for (unsigned page=0; page<4; ++page) tap(3);
                CHECK(bookPages == 31);
                tap(2); tap(3);
                tap(4);
                waitForMain(51,5);
                CHECK(!extraSettingsWrites);
                std::cerr << "BOOKKEEPING frames=" << bookFrames << " pages=" << bookPages
                          << " reads=" << bookReads << " writes=0\n";
                tap(1); tap(4);
                CHECK(end.contains(52) && clockFrames);
                tap(0); tap(4);
                waitForMain(52,6);
                tap(1); tap(1); tap(1); tap(4);
                CHECK(end.contains(65) && systemFrames);
                CHECK(port.set(CabinetControls::Key::service,true));
                parentFrame();
                CHECK(port.set(CabinetControls::Key::service,false));
                waitForMain(65,7);
                tap(0); tap(4); // Unavailable factory reset must not tear down the owner.
                CHECK(end.contains(38) && !end.contains(66) && unavailableFrames && !extraSettingsWrites);
                std::cerr << "TEST 48 -> 38 -> 52 -> 38 -> 65 -> 38 network=" << networkFrames
                          << " clock=" << clockFrames << " info=" << systemFrames
                          << " refresh=" << networkChecks << " writes=" << extraSettingsWrites << '\n';
                tap(1); tap(1); tap(4);
                for (unsigned i=0; i<8 && !end.contains(4); ++i) parentFrame();
                CHECK(!end.contains(38) && !end.contains(3) && end.contains(4) && end.contains(2));
                CHECK(!end.state().testActive && !runtime.shop.testing && entries.back() == 4);
                CHECK(!bm.state().progressLayers[0] && word(post.render.data+736) == 0xffffffffu);
                std::cerr << "TEST touch 38 -> 39 -> 42 -> 39 -> 38 -> 63 -> 38 -> 64 -> 38 -> 48 -> 50 -> 48 -> 49 -> 48 -> 49 -> 48 -> 38 -> 51 -> 38 -> 52 -> 38 -> 65 -> 38 -> 3 -> 2 -> 4 grids="
                          << touchCheckGrids << " markers=" << touchCheckMarkers << '\n';
                end.stop();
            } else end.stop();
            CHECK(!bm.state().progressLayers[0] && tasks.freeCount() == beforeApplication);
            const auto surface = port.nativeState();
            CHECK(!surface.contacts && !surface.held && surface.samples == logicTicks.load());
            CHECK(network.state().offlineTicks == surface.samples+1);
            CHECK(touchFrames > 0);
            std::cerr << "native cabinet samples=" << surface.samples << " touch frames=" << touchFrames << " held=0 contacts=0\n";
            port.retire();
            CHECK(!port.active());
            CHECK(!rpcHeap.usage().usedBytes && !buffers.usage().usedBytes);
            std::cerr << "menu layers=" << barFrames << " clock=" << clockChanges << " rows";
            for (auto row : menuRows) std::cerr << ' ' << row;
            std::cerr << '\n';
            CHECK(barFrames > 500 && clockChanges > 0);
            CHECK(!menu.timerEnabled && menu.current == 0);
            std::vector<unsigned> expectedRows{0,9};
            if (timeoutFirst) expectedRows.insert(expectedRows.end(),{0,9});
            expectedRows.insert(expectedRows.end(),{15,0,1,2,20,0,6,2,20,0,6,2,20,0,6,0});
            CHECK(menuRows == expectedRows);
            CHECK(files.registry().mountedCount() == 1);
            break;
        }
    }
    CHECK(roundsPlayed == (multiStage ? 3u : 2u));
    CHECK(selections >= 2*roundsPlayed && clocks == roundsPlayed);
    CHECK(panelsBound == roundsPlayed && foldersBuilt == roundsPlayed && infoBound == roundsPlayed && friendsBound == roundsPlayed);
    CHECK(shopBound == roundsPlayed && recommendationWindows == roundsPlayed && memoryCount == roundsPlayed);
    network.stop();
    audio.stop();
}
OriginalCabinet::Services cabinetServices() {
    OriginalCabinet::Services services;
    services.read = [](auto) { return std::nullopt; };
    services.book = [](auto,uint32_t,uint32_t) {};
    services.clock = [] { return 0; };
    services.calendar = [] { return std::nullopt; };
    services.writeOptions = [](auto) { return false; };
    services.reloadOptions = [] { return -15; };
    return services;
}
void run(const fs::path &root, const Temporary *tmp,bool integrated = false) {
    Thread t;
    auto image = importAvsBootConfig();
    std::copy_n("posix=0", 8, image.begin() + 412);
    image[686] = image[1217] = 0;
    AvsArena arena(0x300000);
    AvsFilesystemResources resources(t.descriptors, t.mutexes, image, arena);
    AvsBlockHeap heap(t.descriptors, t.mutexes, arena.tail(), AvsBlockHeap::Kind::privateHeap);
    AvsAlarms alarms(t.descriptors, 2, 2);
    AvsThreadBootstrapPlan plan;
    plan.threadCount = plan.initialCount = creditKey ? 5 : 4;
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
        if (multiStage) {
            auto services = cabinetServices();
            std::map<const uint8_t *,uint8_t *> fixtureBlocks;
            OriginalGameData data([&](size_t n) {
                auto storage = std::make_unique<uint8_t[]>(n);
                fixtureBlocks[storage.get()] = storage.get();
                return storage;
            });
            const auto clock = [] { return 41000; };
            auto random = OriginalRandom::seeded(123);
            data.construct(tables,0,clock);
            data.initialize(tables,clock,[] { return std::nullopt; },{},&services);
            data.finish(tables,random);
            const auto before = gpu.sheets.size();
            const auto stages = data.block(data.owner(OriginalGameData::Kind::stageResult));
            CHECK(stages.size >= 0x29c0);
            tutorialRun(t,bm,files,tasks,tables,data,random,fixtureBlocks.at(stages.bytes));
            CHECK(gpu.sheets.count(OriginalFonts::textureId) && gpu.sheets.size() == before+1);
        } else if (!tmp) {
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
            post.bindUnlocks();
            for (bool normal : {true,false}) {
                post.bindMode(normal);
                CHECK(post.hasModeInfo(1) && post.smallModeInfo(1) == "mode_info_s_00");
                OriginalProcesses::PostCaution::ModeIcons icons;
                icons.count = normal ? 2 : 1;
                icons.extraButtons = normal;
                icons.labels[0] = post.smallModeInfo(1);
                if (normal) {
                    CHECK(post.hasModeInfo(2));
                    icons.labels[1] = post.smallModeInfo(2);
                }
                const auto beforeMode = gpu.sheets.size();
                CHECK(post.bindModeOverlay(icons));
                CHECK(bm.state().modeLayer && !bm.state().tutorialLayer && bm.state().primitiveBytes == 120);
                for (unsigned tick = 0; tick <= 40; ++tick) {
                    post.updateMode(tick);
                    BootFrame display;
                    bm.appendMode(display);
                    CHECK(post.modeArea(0).bounds[1] > 0 && post.modeArea(3).bounds[1] > 0);
                    CHECK((post.modeArea(1).bounds[1] > 0) == normal);
                    CHECK(!display.sprites.empty());
                    for (const auto &sprite : display.sprites) CHECK(gpu.sheets.count(sprite.sheet));
                }
                if (normal) {
                    using Post = OriginalProcesses::PostCaution;
                    CHECK(tables.unlockSongs.at(435).jacket[0] == "4k02");
                    CHECK(!tables.unlockCharacters[2].empty() && tables.unlockIcons[1][1] == "icon_shot_01");
                    const Post::Unlock notices[] = {
                        {0,435,15,0,0},{0,435,8,0,0},{6,2,0,0,0},{6,1,0,0,1},
                        {1,1,0,0,0},{2,0,0,0,0},{3,1,0,0,0},{4,0,0,0,0},{5,2,0,0,0},
                        {7,1,0,0,0},{8,1,0,0,0},{9,1,0,0,0},{10,1,0,0,0},{11,1,0,0,0},
                        {12,1,0,0,0},{13,435,0,1,0},{13,435,8,15,0},{14,1,37,0,0}
                    };
                    unsigned elapsed = 41;
                    using Phase = Post::ModeInfoFrame::Phase;
                    for (auto phase : {Phase::opening,Phase::changing,Phase::closing}) {
                        const bool first = phase == Phase::opening;
                        const unsigned duration = phase == Phase::closing ? 12 : 41;
                        bool changed = false;
                        for (unsigned age = 0; age < duration; ++age) {
                            post.updateMode(elapsed++);
                            const auto result = post.updateModeInfo({phase,first ? 0u : 1u,first ? 1u : 2u,age});
                            if (first && age == 40) {
                                CHECK(result.controls[0].tx == 264 && result.controls[0].ty == 1103);
                                CHECK(result.controls[1].tx == 195 && result.controls[2].tx == 373);
                                CHECK(!result.controls[3].bounds[1] && !result.controls[4].bounds[1]);
                            }
                            if (result.changed && !changed) {
                                CHECK(phase == Phase::changing && age == 4);
                                changed = true;
                            }
                            CHECK(result.ended == (phase == Phase::closing && age == 11));
                            BootFrame display;
                            bm.appendMode(display);
                            CHECK(!display.sprites.empty());
                            for (const auto &sprite : display.sprites) CHECK(gpu.sheets.count(sprite.sheet));
                        }
                        CHECK(changed == (phase == Phase::changing));
                    }
                    post.hideModeInfo();
                    auto sample = [&](const Post::UnlockFrame &state) {
                        post.updateMode(elapsed++);
                        BootFrame display;
                        Post::UnlockResult result{};
                        try {
                            result = post.updateUnlock(state);
                            bm.appendMode(display);
                        } catch (const std::exception &e) {
                            throw Error("Unlock group "+std::to_string(state.row.group)+" age "+
                                        std::to_string(state.age)+": "+e.what());
                        }
                        std::vector<BootLabel> labels;
                        post.drawUnlockLabels(labels);
                        CHECK(!display.sprites.empty());
                        for (const auto &sprite : display.sprites) CHECK(gpu.sheets.count(sprite.sheet));
                        if (!state.closing && state.age == 40) {
                            if (state.movie == 0) {
                                CHECK(labels.size() == 2 && !labels[0].text.empty());
                                CHECK(labels[1].text == tables.unlockSongs[435].artist);
                            } else if (state.movie == 1 || state.movie == 2) {
                                CHECK(labels.size() == 1);
                                CHECK(labels[0].text == tables.unlockCharacters[state.row.id]);
                            } else if (state.movie == 3) {
                                CHECK(result.equip.tx == 437 && result.equip.ty == 699);
                                CHECK(result.equip.bounds[1] == 164 && result.equip.bounds[3] == 58);
                            } else if (state.movie == 4) {
                                CHECK(labels.size() == 2 && labels[0].formatted);
                                CHECK(labels[0].text.find("%s") == std::string::npos);
                            }
                        }
                        return result;
                    };
                    for (auto row : notices) {
                        Post::UnlockFrame state{};
                        state.row = row;
                        state.movie = Post::unlockMovie(row);
                        state.change = row.group == 0 && row.parameter == 8;
                        sample(state);
                        state.age = 40;
                        sample(state);
                        if (state.movie == 3) {
                            state.equippedAt = 41;
                            state.age = 60;
                            CHECK(!sample(state).equip.bounds[1]);
                        }
                        if (row.group == 13 && row.parameter == 8) {
                            for (state.age = 41; state.age < 176; ++state.age)
                                CHECK(!sample(state).coverEnded);
                            state.age = 176;
                            CHECK(sample(state).coverEnded);
                            state.revealedAt = 177;
                            state.age = 217;
                            sample(state);
                        }
                        state.closing = true;
                        state.age = 0;
                        CHECK(!sample(state).ended);
                        state.age = row.group == 13 ? 19 : 14;
                        CHECK(sample(state).ended);
                        post.hideUnlock();
                        std::vector<BootLabel> labels;
                        post.drawUnlockLabels(labels);
                        CHECK(labels.empty());
                    }
                    CHECK(files.registry().mountedCount() == 1);
                }
                post.release(23);
                CHECK(!bm.state().modeLayer && !bm.state().primitiveBytes && gpu.sheets.size() == beforeMode);
                if (normal) {
                    for (auto row : OriginalProcesses::PostCaution::mode) CHECK(post.load(row));
                    CHECK(post.loadCharacter(0));
                    post.bind(23);
                }
            }
            for (auto row : OriginalProcesses::PostCaution::tutorial) CHECK(post.load(row));
            post.bind(27);
            auto tutorial = OriginalProcesses::PostCaution::readTutorial(files.registry(),41000);
            CHECK(tutorial->chart.version == 20 && tutorial->chart.durationMs == 116757);
            CHECK(tutorial->objects.size() == 70 && tutorial->options.seed == 41000);
            CHECK(tutorial->counts.objects[0]+tutorial->counts.objects[1] == 70);
            CHECK(!tutorial->initialObjects.empty());
            {
                auto services = cabinetServices();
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
                post.bindStageLines(ctl->movieSettings[0],{});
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
                post.updateTutorialDisplay(1,0,{});
                CHECK(post.tutorialPromptsDone() && !post.tutorialMovieEnded());
                for (unsigned movie : {5,9,6,10}) CHECK(!post.updateStageEffect({movie,0,0,0,1360}));
                // Four base attachments and the first JR slot per side at frame zero.
                CHECK(post.updateTutorialGauges({}) == 0x21f);
                post.resetTutorialMovies(7,2);
                const auto lines = OriginalProcesses::PostCaution::comboLines(*tutorial);
                CHECK(lines[0].x >= 0 && lines[5].x >= 0);
                post.positionComboLines(lines);
                const auto beforeTutorial = gpu.sheets.size();
                std::array<bool,4> ended{};
                for (unsigned tick = 0; tick < 205; ++tick) {
                    if (tick == 20) {
                        auto warningDraws = [&](bool visible) {
                            BootFrame output;
                            post.updateTutorialDisplay(41,tick,{0,visible,visible ? 1.f : 0.f});
                            bm.appendTutorial(output);
                            return output.sprites.size();
                        };
                        const auto base = warningDraws(false);
                        CHECK(warningDraws(true) == base+14);
                        CHECK(warningDraws(false) == base);
                    }
                    post.updateTutorialDisplay(std::min(100u,2*tick+1),tick,{});
                    if (tick >= 74) {
                        const auto ready = post.advanceReady(tick-74);
                        CHECK(ready.count == 131 && ready.index == tick-74);
                    }
                    unsigned i = 0;
                    for (unsigned movie : {5,9,6,10}) {
                        if (!ended[i]) ended[i] = post.updateStageEffect({movie,0,tick,0,1360});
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
                ctl->resetScore(random);
                SessionOptions liveOptions;
                liveOptions.endTick = 7005;
                post.bindTutorialSession(liveOptions,*ctl);
                StageSession live(*tutorial,liveOptions,*ctl,random);
                TouchState contacts{};
                unsigned activeTicks = 0;
                for (int tick = -150; tick <= 6904; ++tick) {
                    bool autoPlay = false;
                    if (tick >= 0) {
                        const auto movie = post.tutorialTimeline(unsigned(tick),1.f);
                        CHECK(movie.autoOff == 4368 && movie.current == unsigned(tick));
                        if (tick == 15) CHECK(movie.endButton.tx == 484 && movie.endButton.ty == 222);
                        if (tick == 6904) CHECK(movie.endButton.bounds[1] == 0);
                        autoPlay = tick > 0 && movie.current < movie.autoOff;
                    }
                    live.advanceLiveTick(tick,{int(autoPlay),1},contacts);
                    const auto snapshot = live.snapshot();
                    if (tick == 541) CHECK(!snapshot.created);
                    if (tick == 542) CHECK(snapshot.created == 2 && snapshot.notes.size() == 2);
                    if (!snapshot.notes.empty()) ++activeTicks;
                    if (tick%60 == 0 || tick == 542 || tick == 6904) {
                        post.updateTutorialDisplay(100,unsigned(tick+355),{});
                        BootFrame display;
                        bm.appendTutorial(display);
                        CHECK(!display.sprites.empty());
                    }
                }
                CHECK(post.tutorialMovieEnded() && activeTicks && live.snapshot().created == 70);
                CHECK(live.snapshot().processed == 186);
                CHECK(ctl->players[0].counts[4] > 0 && !ctl->players[1].counts[4]);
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
                if (integrated) {
                    post.release(27);
                    const auto before = gpu.sheets.size();
                    tutorialRun(t,bm,files,tasks,tables,data,random);
                    CHECK(gpu.sheets.count(OriginalFonts::textureId) && gpu.sheets.size() == before+1);
                }
            }
            if (!integrated) post.release(27);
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
                    std::vector<BootLabel> introLabels;
                    for (unsigned i = 0; i < (slot ? 1u : 2u); ++i) {
                        BootLabel label{0,0,0xff64350bu,"",true,
                                        uint8_t(tables.cardFonts.style(i,language)),true};
                        label.wideText = tables.cardFonts.intro[slot ? 2 : i][language==2];
                        card.drawIntroLabel(slot,slot ? "te_b_00" : i ? "te_a_01" : "te_a_00",
                                            label,introLabels);
                        CHECK(introLabels.size()==i+1 && introLabels.back().wideText==label.wideText);
                        CHECK(introLabels.back().middle && introLabels.back().x==384);
                        CHECK(introLabels.back().y==(i ? 833 : 450));
                    }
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
                if (!integrated) checkSummaryLayers(root,card,bm,gpu);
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
            records(bm, gpu, !tmp,integrated);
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
        CHECK(gpu.uploaded == gpu.released && gpu.sheets.empty() && tasks.freeCount() == plan.threadCount);
    }
    if (tmp)
        CHECK(held && !held->descriptor() && held->seek(0, 0) == err(9));
    CHECK(!heap.usage().usedBytes && !resources.pool(Kind::file).statistics().active &&
          !resources.pool(Kind::mount).statistics().active);
}
} // namespace
int main(int argc, char **argv) {
    try {
        if (argc == 3 && std::string(argv[1]) == "--menu-control") {
            const auto tables = OriginalGameTables::read(readFile(argv[2]));
            for (const auto &row : tables.menuRows)
                std::cout << "row " << tables.menuTitles.at(row.title) << ' ' << row.round << ' '
                          << row.seconds << ' ' << row.option << ' ' << row.level << ' ' << row.warning << '\n';
            for (const auto &round : tables.menuRounds) std::cout << "round " << round << '\n';
            unsigned index,event,enabled;
            int remaining;
            while (std::cin >> index >> event >> enabled >> remaining) {
                const auto &row = tables.menuRows.at(index);
                OriginalProcesses::SceneOverlays::Menu m{};
                m.configureTimer(row.seconds,row.warning != 0,event != 0);
                const auto initial = m.countdown;
                m.timerEnabled = enabled;
                m.countdown = remaining;
                const auto warning = m.advanceTimer();
                const auto value = m.displayedSeconds();
                std::cout << initial << ' ' << m.countdown << ' ' << warning << ' '
                          << value/10 << ' ' << value%10 << '\n';
            }
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--card-out-movies") {
            for (const auto &movie : OriginalProcesses::PostCaution::cardOutMovies)
                std::cout << movie.package << ' ' << movie.name << ' ' << movie.level << ' '
                          << movie.play << ' ' << movie.visible << '\n';
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--result-movies") {
            for (const auto &movie : OriginalProcesses::PostCaution::resultMovies)
                std::cout << movie.package << ' ' << movie.name << ' ' << movie.level << ' '
                          << movie.play << ' ' << movie.visible << '\n';
            return 0;
        }
        if (argc == 3 && (std::string(argv[1]) == "--multi" || std::string(argv[1]) == "--multi-skip" ||
                          std::string(argv[1]) == "--multi-guest" || std::string(argv[1]) == "--multi-coin" ||
                          std::string(argv[1]) == "--multi-service" || std::string(argv[1]) == "--multi-coin-timeout" ||
                          std::string(argv[1]) == "--multi-coin-touch" ||
                          std::string(argv[1]) == "--multi-reflec" ||
                          std::string(argv[1]) == "--multi-bigbang" ||
                          std::string(argv[1]) == "--multi-hold" ||
                          std::string(argv[1]) == "--multi-fullcombo" ||
                          std::string(argv[1]) == "--multi-excellent" ||
                          std::string(argv[1]) == "--multi-danger" ||
                          std::string(argv[1]) == "--multi-clock" ||
                          std::string(argv[1]) == "--multi-retire" ||
                          std::string(argv[1]) == "--multi-switch")) {
            const std::string_view route(argv[1]);
            skipEnd = route == "--multi-skip";
            extraLineContact = route == "--multi-coin-touch";
            switchRoute = route == "--multi-switch";
            reflecRoute = route == "--multi-reflec";
            bigbangRoute = route == "--multi-bigbang";
            holdRoute = route == "--multi-hold";
            comboRoute = route == "--multi-fullcombo";
            excellentRoute = route == "--multi-excellent";
            dangerRoute = route == "--multi-danger";
            clockRoute = route == "--multi-clock";
            retireRoute = route == "--multi-retire";
            if (route == "--multi-coin" || route == "--multi-coin-timeout" || extraLineContact ||
                switchRoute || reflecRoute || bigbangRoute || holdRoute || comboRoute || excellentRoute || dangerRoute || clockRoute || retireRoute)
                creditKey = CabinetControls::Key::coin;
            if (route == "--multi-service") creditKey = CabinetControls::Key::service;
            timeoutFirst = route == "--multi" || route == "--multi-coin-timeout";
            multiStage = true;
            run(fs::canonical(argv[2]),nullptr,true);
            return 0;
        }
        if (argc == 3 && (std::string(argv[1]) == "--tutorial" || std::string(argv[1]) == "--versus" ||
                          std::string(argv[1]) == "--result-rank")) {
            rankTrace = std::string(argv[1]) == "--result-rank";
            versusTrace = std::string(argv[1]) == "--versus";
            run(fs::canonical(argv[2]), nullptr,true);
            return 0;
        }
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
