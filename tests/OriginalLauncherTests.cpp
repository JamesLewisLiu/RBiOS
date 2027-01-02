#include "OriginalDisplayRecorder.hpp"
#include "TestMainRig.hpp"
#include "ResidentFixture.hpp"
#include "SoundFixture.hpp"
#include "WordFilterFixture.hpp"
#include "FontFixture.hpp"
#include "WindowsFontDevice.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsNativeRuntime.hpp"
#include "rb/AvsNetworkBootstrap.hpp"
#include "rb/AvsThreadLocal.hpp"
#include "rb/AvsXmlProperty.hpp"
#include "rb/OriginalLauncher.hpp"
#include "rb/Ea3Discovery.hpp"
#include "rb/MbrSecurityPlug.hpp"
#include <algorithm>
#include <chrono>
#include <future>
#include <thread>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>

using namespace rb;
namespace fs = std::filesystem;
namespace {
using Runtime = AvsNativeRuntime;
using Stage = Runtime::Stage;
void check(bool value, int line) {
    if (!value) throw std::runtime_error("Launcher assertion failed at line " + std::to_string(line));
}
#define CHECK(x) check(bool(x),__LINE__)
struct FixtureTls final : AvsTlsProvider {
    std::unique_ptr<AvsTlsPeer> prepare(const std::string &, uint16_t) const override {
        throw std::logic_error("No outbound connection permitted in a launcher fixture");
    }
};
LauncherPlatform platform() {
    return {[] {return std::make_unique<FixtureTls>();}, {}};
}
struct Thread {
    AvsDescriptors descriptors{64};
    AvsMutexes mutexes{descriptors,16};
    Thread() {
        const auto id = reinterpret_cast<uintptr_t>(this);
        AvsThreadLocal::bind(id); mutexes.registerCurrentThread(id);
    }
    ~Thread() { mutexes.unregisterCurrentThread(); AvsThreadLocal::unbind(reinterpret_cast<uintptr_t>(this)); }
};
void transport() {
    Thread owner;
    auto image = importAvsBootConfig();
    AvsSynchronizationPools sync(owner.descriptors,image);
    AvsArena arena(0x40000);
    AvsPrivateNetwork net(owner.descriptors,owner.mutexes,image,arena);
    AvsBlockHeap heap(owner.descriptors,owner.mutexes,arena.tail(),AvsBlockHeap::Kind::privateHeap);
    constexpr auto id = AvsNetworkBootstrap::tlsProtocolId;
    {
        AvsNetworkBootstrap table(owner.descriptors,sync,net,4);
        const auto count = table.protocols().size();
        CHECK(table.retain(id)->sourceID == 0);
        bool failed = false;
        try {table.installLauncherTls(heap,platform().makeTls);} catch (const std::runtime_error &) {failed = true;}
        CHECK(failed && table.lookup(id)->sourceID == 0 && !table.tlsProvider());
        table.release(id);
        table.installLauncherTls(heap,platform().makeTls);
        CHECK(table.tlsProvider() && table.protocols().size() == count);
        CHECK(table.lookup(id)->sourceID == id && table.lookup(id)->socketBytes == 184);
        CHECK(table.lookup(0)->sourceID == 0 && table.lookup(1)->socketBytes == 12);
        CHECK(heap.usage().usedBytes == 128 && net.sockets()->statistics().active == 0);
    }
    CHECK(!heap.usage().usedBytes);
    {
        AvsNetworkBootstrap table(owner.descriptors,sync,net,4);
        bool failed = false;
        try {table.installLauncherTls(heap,[] {return std::unique_ptr<AvsTlsProvider>{};});}
        catch (const std::runtime_error &) {failed = true;}
        CHECK(failed && !table.tlsProvider() && !table.lookup(id) && !heap.usage().usedBytes);
    }
}
Property node(std::string name, std::vector<Property> children = {}) {
    Property p; p.name = std::move(name); p.children = std::move(children); return p;
}
Property text(std::string name, std::string value) {
    auto p = node(name); p.type = 11; p.value.assign(value.begin(),value.end()); p.value.push_back(0); return p;
}
Bytes encode(Property root) { PropertyDocument doc; doc.root = std::move(root); return doc.encode(); }
Property soft(std::string ext = "2019121100") {
    return node("soft",{text("model","MBR"),text("dest","J"),text("spec","A"),text("rev","A"),text("ext",ext)});
}
Bytes config(int apsValue = 0, bool withMarker = true) {
    auto aps = node("apsmanager"); aps.type = 3; aps.value = {uint8_t(apsValue)};
    auto doc = node("ea3",{node("option",{aps})});
    if (withMarker) doc.children.push_back(node("pos",{node("coin",{node("mode_reflesia")})}));
    return encode(doc);
}
struct Fixture {
    fs::path base,root,backup;
    explicit Fixture(fs::path base) : base(base),root(base/"root"),backup(base/"backup") {
        CHECK(fs::create_directory(base));
        fs::create_directories(root/"prop/defaults"); fs::create_directories(root/"dev/nvram");
        fs::create_directories(root/"dev/raw"); fs::create_directories(root/"dev/vfs/drive_e/up");
        rb::test::ResidentFixture::install(root);
        rb::test::SoundFixture::install(root);
        rb::test::WordFilterFixture::install(root);
        rb::test::FontFixture::install(root);
    }
    void write(const fs::path &name,const Bytes &bytes) const {
        std::ofstream file(root/name,std::ios::binary|std::ios::trunc);
        file.write(reinterpret_cast<const char *>(bytes.data()),std::streamsize(bytes.size()));
        CHECK(file.good());
    }
    ~Fixture() {
        std::error_code ec;
        rb::test::ResidentFixture::remove(root);
        rb::test::SoundFixture::remove(root);
        rb::test::WordFilterFixture::remove(root);
        rb::test::FontFixture::remove(root);
        for (const auto &dir : {root/"prop/defaults",root/"dev/nvram",backup/"dev/nvram",root/"prop"}) {
            for (auto name : {"clock.xml","coin.xml","ea3-config.xml","ea3-cfg.xml","eacoin.xml","testmode-v.xml",
                              "app-config.xml","ea3-ident.xml","bootstrap.xml","share-config.xml","rb_tax.xml",
                              "rb_book.xml","rb_game.xml","rb_sound.xml","rb_clock.xml","rb_net.xml"}) fs::remove(dir/name,ec);
            fs::remove(dir,ec);
        }
        for (auto dir : {root/"dev/raw",root/"dev/vfs/drive_e/up",root/"dev/vfs/drive_e",root/"dev/vfs",root/"dev",backup/"dev",backup,root,base})
            fs::remove(dir,ec);
    }
};
void testRecordPersistence(const Fixture &f) {
    using C = OriginalCabinet;
    const C::GameRecord game{1, 0, 0, 0, 2, 0, 0, 0,
                             0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88,
                             0, 0, 0, 0, 0, 0, 0, 0,
                             0x50, 0x05, 0, 0, 4, 0, 0, 0};
    auto changedGame = game;
    changedGame[4] = 0;
    const auto gameTarget = f.root / "dev/nvram/rb_game.xml";
    const auto gameBackup = f.backup / "dev/nvram/rb_game.xml";
    Bytes originalGame;
    const C::SoundRecord first{3, 0, 0, 0, 17, 0, 0, 0, 25};
    const C::SoundRecord changed{8, 0, 0, 0, 30, 0, 0, 0, 1};
    const C::ClockRecord clock{1, 0, 0, 0, 0xb0, 0xb9, 0xff, 0xff};
    C::NetworkRecord network{2, 0, 0, 0, 1};
    network.back() = 0x9a;
    const auto nvram = f.root / "dev/nvram";
    const auto backups = f.backup / "dev/nvram";
    const auto target = nvram / "rb_sound.xml";
    const auto backup = backups / "rb_sound.xml";
    const auto checkInitialRecords = [](const fs::path &dir) {
        CHECK(readFile((dir / "rb_clock.xml").string()) == C::encodeClock({}));
        CHECK(readFile((dir / "rb_net.xml").string()) == C::encodeNetwork({}));
    };
    Bytes original;
    const auto book = C::encodeBook({9, 0, 0, 0});
    f.write("dev/nvram/rb_book.xml", book);
    const auto rejects = [](auto action) {
        try {
            action();
        } catch (const Error &) {
            return;
        }
        CHECK(false);
    };
    Thread owner;
    auto image = importAvsBootConfig();
    std::copy_n("posix=0", 8, image.begin() + 412);
    std::copy_n("fs", 3, image.begin() + 669);
    std::copy_n("./dev/nvram", 12, image.begin() + 686);
    AvsArena arena(0x180000);
    AvsFilesystemResources resources(owner.descriptors, owner.mutexes, image, arena);
    AvsBlockHeap heap(owner.descriptors, owner.mutexes, arena.tail(),
                      AvsBlockHeap::Kind::privateHeap);
    AvsAlarms alarms(owner.descriptors, 2, 2);
    {
        AvsNativeFilesystem files(resources, owner.descriptors, owner.mutexes, alarms, heap,
                                  f.root);
        CHECK(runAvsFilesystemBoot(image, files) == 0);
        AvsBootEnvironment env(heap, false);
        OriginalLauncher writer(files, env, {}, f.backup);
        OriginalLauncher readOnly(files, env, {}, {});
        OriginalLauncher overlap(files, env, {}, f.root / "backup");
        CHECK(!readOnly.writeTestGame(game));
        rejects([&] { overlap.writeTestGame(game); });
        CHECK(!readOnly.writeTestSound(first));
        CHECK(!readOnly.writeTestClock(clock) && !readOnly.writeTestNetwork(network));
        rejects([&] { overlap.writeTestSound(first); });
        rejects([&] { overlap.writeTestClock(clock); });
        rejects([&] { overlap.writeTestNetwork(network); });
        rejects([&] { writer.writeTestSound({11}); });
        CHECK(!fs::exists(gameTarget) && !fs::exists(target) && !fs::exists(f.backup));
        CHECK(!fs::exists(nvram / "rb_clock.xml") && !fs::exists(nvram / "rb_net.xml"));

        CHECK(writer.writeTestSound(first));
        original = readFile(target.string());
        CHECK(original == C::encodeSound(first) && !fs::exists(backup));
        const auto saved = writer.readGameRecord(C::Record::sound);
        CHECK(saved && saved->encoding == 0 && saved->root.name == "cabinet" &&
              saved->root.children.size() == 1);
        const auto *field = saved->root.child("sound");
        CHECK(field && field->type == 10 && !field->array &&
              field->value == Bytes(first.begin(), first.end()));

        // Legal trailing padding distinguishes a byte-for-byte backup from a re-encode.
        original.resize(original.size() + 4);
        f.write("dev/nvram/rb_sound.xml", original);
        CHECK(!readOnly.writeTestSound(changed));
        CHECK(fs::create_directories(backup));
        rejects([&] { writer.writeTestSound(changed); });
        CHECK(readFile(target.string()) == original && fs::remove(backup));
        CHECK(writer.writeTestSound(changed));
        CHECK(readFile(backup.string()) == original);

        // TEST clock and network records each need their own first-version backup.
        CHECK(writer.writeTestClock({}) && writer.writeTestNetwork({}));
        CHECK(!fs::exists(backups / "rb_clock.xml") && !fs::exists(backups / "rb_net.xml"));
        CHECK(fs::create_directory(backups / "rb_clock.xml"));
        CHECK(fs::create_directory(backups / "rb_net.xml"));
        rejects([&] { writer.writeTestClock(clock); });
        rejects([&] { writer.writeTestNetwork(network); });
        checkInitialRecords(nvram);
        CHECK(fs::remove(backups / "rb_clock.xml") && fs::remove(backups / "rb_net.xml"));
        CHECK(writer.writeTestClock(clock) && writer.writeTestNetwork(network));
        checkInitialRecords(backups);
        CHECK(writer.writeTestGame(game));
        originalGame = readFile(gameTarget.string());
        CHECK(originalGame == C::encodeGame(game) && !fs::exists(gameBackup));
        originalGame.resize(originalGame.size() + 4);
        f.write("dev/nvram/rb_game.xml", originalGame);
        CHECK(!readOnly.writeTestGame(changedGame));
        CHECK(fs::create_directory(gameBackup));
        rejects([&] { writer.writeTestGame(changedGame); });
        CHECK(readFile(gameTarget.string()) == originalGame && fs::remove(gameBackup));
        CHECK(writer.writeTestGame(changedGame));
        CHECK(readFile(gameTarget.string()) == C::encodeGame(changedGame));
        CHECK(readFile(gameBackup.string()) == originalGame);
    }
    {
        // Start with fresh mounts, launcher and cabinet memory. Read only from disk.
        AvsNativeFilesystem files(resources, owner.descriptors, owner.mutexes, alarms, heap,
                                  f.root);
        CHECK(runAvsFilesystemBoot(image, files) == 0);
        AvsBootEnvironment env(heap, false);
        OriginalLauncher launcher(files, env, {}, f.backup);
        C::Services io;
        io.read = [&](C::Record key) { return launcher.readGameRecord(key); };
        io.book = [](C::Command, uint32_t, uint32_t) {};
        io.clock = [] { return 1700000000000ull; };
        io.calendar = [] { return std::nullopt; };
        io.writeOptions = [](C::Prices) { return false; };
        io.reloadOptions = [] { return -15; };
        std::array<uint8_t, C::size> memory{};
        const auto state = C::initialize({memory.data(), memory.size()}, 0, io);
        constexpr auto mask = (1u << size_t(C::Record::game)) | (1u << size_t(C::Record::sound)) | (1u << size_t(C::Record::book)) |
                              (1u << size_t(C::Record::clock)) | (1u << size_t(C::Record::net));
        CHECK(state.loaded == mask && !state.invalid && memory[244] == 9);
        CHECK(std::equal(changedGame.begin(), changedGame.end(), memory.begin() + 20));
        CHECK(memory[16] == 4 && memory[52] == 1);
        CHECK(std::equal(changed.begin(), changed.end(), memory.begin() + 200));
        CHECK(std::equal(clock.begin(), clock.end(), memory.begin() + 52));
        CHECK(std::equal(network.begin(), network.end(), memory.begin() + 248));
        CHECK(launcher.writeTestSound({}));
        CHECK(launcher.writeTestClock({}) && launcher.writeTestNetwork({}));
        CHECK(launcher.writeTestGame(game));
        CHECK(files.registry().unmount("/dev/nvram") == 0);
        CHECK(files.mount({"/dev/nvram", "./dev/raw", "fs", ""}) > 0);
        rejects([&] { launcher.writeTestGame(changedGame); });
        CHECK(!fs::exists(f.root / "dev/raw/rb_game.xml"));
        rejects([&] { launcher.writeTestSound(changed); });
        rejects([&] { launcher.writeTestClock(clock); });
        rejects([&] { launcher.writeTestNetwork(network); });
        CHECK(!fs::exists(f.root / "dev/raw/rb_sound.xml"));
        CHECK(!fs::exists(f.root / "dev/raw/rb_clock.xml") &&
              !fs::exists(f.root / "dev/raw/rb_net.xml"));
    }
    CHECK(!fs::exists(nvram / "clock.xml") && !fs::exists(backups / "clock.xml"));
    for (const auto &dir : {nvram, backups}) {
        checkInitialRecords(dir);
        CHECK(fs::remove(dir / "rb_clock.xml") && fs::remove(dir / "rb_net.xml"));
    }
    CHECK(readFile(gameTarget.string()) == C::encodeGame(game));
    CHECK(readFile(gameBackup.string()) == originalGame);
    CHECK(readFile(target.string()) == C::encodeSound({}));
    CHECK(readFile(backup.string()) == original);
    CHECK(readFile((f.root / "dev/nvram/rb_book.xml").string()) == book);
    CHECK(fs::remove(gameTarget) && fs::remove(gameBackup));
    CHECK(fs::remove(target) && fs::remove(backup) && fs::remove(f.root / "dev/nvram/rb_book.xml"));
    CHECK(fs::is_empty(target.parent_path()) && fs::is_empty(backup.parent_path()));
}
auto launch(const fs::path &root,const fs::path &backup,LauncherPlatform platform,
            const Property *config = nullptr,Runtime::BeforeStage before = {},bool interruptDelay=false,
            std::shared_ptr<rb::test::DisplayRecorder> display={},bool failAfterStart=false,
            OriginalDeviceBoot::ReadSecuritySlots readSlots=nullptr,
            std::shared_ptr<Ea3Discovery> discovery = {}) {
    auto image = importAvsBootConfig(config);
    if (!config) {
        image[88] = 2;
        image[1997] = 1;
        std::copy_n("posix=0",8,image.begin()+412);
        std::copy_n("fs",3,image.begin()+669);
        std::copy_n("./dev/nvram",12,image.begin()+686);
        if (display) std::copy_n("./dev/raw",10,image.begin()+1217);
    }
    applyAvsProductMode(image,image[0] != 0);
    Runtime::Context context{AvsArena(0x1000000),AvsArena(0x1000000),28800,root.string(),backup.string()};
    const bool observedInterface=bool(discovery && readSlots);
    if (observedInterface) {
        context.gameInterfaces.count=1;
        auto &record=context.gameInterfaces.records.front();
        const uint8_t sample[]={192,0,2,61,192,0,2,255,255,255,255,0};
        std::copy_n(sample,sizeof(sample),record.begin()+8);
    }
    context.discovery = std::move(discovery);
    std::vector<std::string> notices;
    context.onServiceNotice = [&](const std::string &line) { notices.push_back(line); };
    unsigned notifications = 0;
    std::string failure;
    context.onRuntimeFailure = [&](Stage, const std::string &message) {
        ++notifications;
        failure = message;
        throw Error("Observer failed after runtime shutdown");
    };
    context.launcher = std::move(platform);
    auto audio=std::make_shared<rb::test::RecordingAudio>();
    if (display) {
        context.sound=audio;
        context.fonts=config?rb::test::windowsFonts():std::make_shared<rb::test::RecordingFonts>();
        context.game.display = display;
        context.game.readSecuritySlots = readSlots;
        context.gameTables = [&root,config,readSlots] {
            if (config) return OriginalGameTables::read(readFile((root/"modules/reflecbeat.dll").string()));
            OriginalGameTables tables;
            tables.itemCounts.fill(2);
            rb::test::ResidentFixture::tables(tables);
            tables.sounds=rb::test::SoundFixture::table();
            tables.wordRemovals=rb::test::WordFilterFixture::removals();
            tables.fonts=rb::test::FontFixture::table();
            tables.bootText=rb::test::FontFixture::labels();
            for (auto &item : tables.bootText.service) item.base=tables.bootText.usb;
            for (auto &item : tables.bootText.device) item.base=tables.bootText.usb;
            rb::test::TestMainRig::populate(tables);
            if (readSlots) tables.processes.rows.push_back({2,4,0x10001380});
            return tables;
        };
    }
    // Keep the actual three-second delay on the mounted integration path.
    if (!config && !interruptDelay) context.game.delay = [](uint32_t ms){CHECK(ms==3000);return true;};
    if (config && config->child("log")) context.log = *config->child("log");
    if (config && config->child("sntp")) context.sntp = *config->child("sntp");
    Runtime runtime;
    Runtime::Report result;
    if (interruptDelay) {
        std::promise<void> waiting;
        auto signal=waiting.get_future();
        auto attempt=std::async(std::launch::async,[&] {
            return runtime.start(image,3,std::move(context),[&](Stage stage) {
                if (stage==Stage::gameDelay) waiting.set_value();
            });
        });
        const bool reached=signal.wait_for(std::chrono::seconds(10))==std::future_status::ready;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        runtime.requestStop();
        CHECK(reached && attempt.wait_for(std::chrono::seconds(2))==std::future_status::ready);
        result=attempt.get();
    } else result=runtime.start(image,3,std::move(context),std::move(before));
    if (config && result.ea3BootReturned && result.serviceAdmission== -7) {
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(4);
        while (!runtime.report().serviceBootPhase && std::chrono::steady_clock::now()<deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        const auto state=runtime.report();
        CHECK(state.serviceBootPhase==1 && state.serviceBootCode==2002 && state.statusPending==-1);
        CHECK(state.ea3BootReturned && state.stage==(display?Stage::gameDeviceWait:Stage::gameWindow));
    }
    if (display && readSlots && !result.failed && result.stage==Stage::gameDeviceWait) {
        const auto &device=result.game.processes.device;
        CHECK(device.joined && device.workerError && device.phase==26);
        CHECK(device.backupStatus==1 && device.gameDataStatus==1);
        CHECK(device.cardPanel && device.cardStatus==1 && device.lampPreview && device.lampStatus==1);
        CHECK(device.networkStatus==3 && device.networkCode==(observedInterface ? 2003u : 2000u));
        CHECK(result.game.processes.errorNumber==(observedInterface ? 9u : 7u));
        CHECK(result.game.graphics.smallJacketPackages==15 && result.game.graphics.smallPortraitPackages==1);
        const auto &rpc=result.game.network;
        CHECK(rpc.rpcTask && rpc.rpcCapacity==0x400000 && rpc.rpcFormat==Ea3PrimaryClient::format("SHIFT_JIS"));
        CHECK(rpc.rpcModules==7 && rpc.rpcMethods==40 && rpc.rpcPublished==34);
        if (config) {
            const auto port=display->controls();
            display->followScenes=true;
            CHECK(port->set(CabinetControls::Key::test,true));
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(6);
            while (std::chrono::steady_clock::now()<deadline) {
                const auto frame=runtime.report();
                if (frame.failed) throw Error("Scene "+std::to_string(frame.game.processes.currentScene)+" "+frame.message);
                if (frame.game.processes.currentScene==38) break;
                if (frame.game.frames.presented>result.game.frames.presented+2) port->releaseAll();
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            port->releaseAll();
            const auto next=runtime.report();
            CHECK(next.game.processes.currentScene==38);
            if (observedInterface) {
                using Key=CabinetControls::Key;
                const auto waitFrames=[&](unsigned n) {
                    const auto target=runtime.report().game.frames.presented+n;
                    while (std::chrono::steady_clock::now()<deadline) {
                        const auto snap=runtime.report();
                        if (snap.failed) throw Error(snap.message);
                        if (snap.game.frames.presented>=target) return;
                        std::this_thread::sleep_for(std::chrono::milliseconds(3));
                    }
                    throw Error("TEST lamp sequence timed out");
                };
                const auto press=[&](Key key) {
                    CHECK(port->set(key,true) && port->set(key,false));
                    waitFrames(6);
                };
                waitFrames(6);
                press(Key::enter);
                CHECK(runtime.report().game.processes.ioPage==39);
                press(Key::down);
                press(Key::enter);
                CHECK(runtime.report().game.processes.ioPage==41);
                const CabinetControls::LampColor white{127,127,127};
                for (const auto &color : port->lampPreview()) CHECK(color==white);
                press(Key::service);
                CHECK(runtime.report().game.processes.ioPage==39);
                CHECK(port->lampPreview()==CabinetControls::LampPreview{});
                std::cout << "Mounted TEST lamp commands reached 18 poles and four groups, then cleared.\n";
                press(Key::up);
                press(Key::up);
                press(Key::enter);
                CHECK(runtime.report().game.processes.testReturns==1);
                press(Key::up);
                press(Key::enter);
                waitFrames(16);
                auto returned=runtime.report();
                if (returned.game.processes.currentScene!=20)
                    throw Error("Unexpected GAME MODE scene "+std::to_string(returned.game.processes.currentScene));
                CHECK(!returned.game.processes.testActive && returned.game.network.rpcTask==rpc.rpcTask);
                CHECK(returned.game.network.serviceCode==2003 && returned.game.network.serviceState==2);
                std::cout << "Returned from TEST through GAME MODE to network notice 20.\n";
            }
            std::cout << "Network check to main TEST via cabinet input. Scene 38 reached.\n";
        }
    } else if(display && !result.failed && result.stage==Stage::gameDeviceWait){
        const auto port=display->controls();
        using Key=CabinetControls::Key;
        CHECK(port->active() && result.game.frames.input.ticks==result.game.frames.presented);
        CHECK(port->set(Key::test,true) && port->set(Key::service,true) && port->set(Key::up,true));
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
        while((runtime.report().game.frames.presented<result.game.frames.presented+2 || runtime.report().game.frames.input.panelHeld!=11) && std::chrono::steady_clock::now()<deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        auto next=runtime.report();
        CHECK(next.game.frames.input.cabinet.held==0xc000 && next.game.frames.input.touch.held==1);
        CHECK(next.game.processes.errorRoute==OriginalControlTable::Route::none && next.game.processes.errorNumber==(port->nativeState().enabled ? 2u : 1u));
        port->releaseAll();
        while(runtime.report().game.frames.input.panelHeld && std::chrono::steady_clock::now()<deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        CHECK(!runtime.report().game.frames.input.panelHeld && runtime.report().game.processes.waitingForInput);
        CHECK(next.game.processes.dialogDraws>=result.game.processes.dialogDraws+2);
        CHECK(next.game.graphics.afp.allocations==result.game.graphics.afp.allocations);
        if (failAfterStart) display->failFrame = true;
    }
    if (failAfterStart) {
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
        while (!runtime.report().failed && std::chrono::steady_clock::now()<deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    runtime.stop();
    if (observedInterface && config) {
        CHECK(!notices.empty() && notices.front().find("2003")!=std::string::npos);
        std::cout << notices.front() << '\n';
        CHECK(!runtime.report().game.network.rpcTask && display->postBootSprites);
    }
    CHECK(notifications == unsigned(failAfterStart));
    if (failAfterStart) {
        CHECK(failure == (readSlots ? "Game window closed during startup" : "Boot display failed"));
        CHECK(runtime.report().message == failure);
    }
    if(display) CHECK(!display->controls()->active() && !display->controls()->cardRequested());
    if(result.stage==Stage::gameDeviceWait && !result.failed) CHECK(runtime.report().failed==failAfterStart);
    CHECK(!runtime.report().game.graphics.initialized && !runtime.report().game.graphics.allocatorMutex);
    CHECK(!runtime.report().game.resident.listReady && runtime.report().game.resident.streamIds.empty());
    CHECK(!runtime.report().game.sound.task && !runtime.report().game.sound.device);
    CHECK(!runtime.report().game.filter.ready() && !runtime.report().game.filter.counts[6]);
    CHECK(!runtime.report().game.fonts.entered && !runtime.report().game.fonts.atlas);
    CHECK(!runtime.report().game.initializationComplete && !runtime.report().game.loopEntered && !runtime.report().game.mainTestBound);
    CHECK(!runtime.report().game.processes.active && !runtime.report().game.frameClock.samples);
    CHECK(!runtime.report().game.frames.presented && !runtime.report().game.frames.update.task);
    CHECK(!runtime.report().game.processes.device.task && !runtime.report().game.processes.errorHandler);
    CHECK(!audio->source && audio->starts==audio->closes);
    if (display) CHECK(display->sheets.empty() && display->uploaded==display->released);
    CHECK(!runtime.report().game.network.attempted && !runtime.report().game.network.allocations);
    CHECK(!runtime.report().handles.gameDrive && !runtime.report().handles.gameRamfs && !runtime.report().game.networkAllocated);
    CHECK(!runtime.report().game.data.allocations && !runtime.report().game.data.owners);
    if (display) CHECK(!display->bmBound && display->closes==1 && display->order=="WGDPTBX");
    CHECK(!runtime.report().game.timerActive && !runtime.report().game.allocatorPublished && !runtime.report().game.windowOpen);
    CHECK(!runtime.report().ea3BootReturned && !runtime.report().handles.primaryEventTask && !runtime.report().ea3Watchers);
    CHECK(!runtime.report().tlsRegistered && !runtime.report().threadPrefixReady);
    CHECK(!runtime.report().handles.diagnosticsTask && !runtime.report().handles.diagnosticsIcmp && !runtime.report().handles.diagnosticsUdp);
    CHECK(!runtime.report().secondaryClients);
    CHECK(!runtime.report().handles.statusTask && !runtime.report().handles.statusServer && runtime.report().statusPending==-1);
    CHECK(!runtime.report().handles.eacoinTask && !runtime.report().handles.eacoinEvent && !runtime.report().handles.eacoinMutex);
    CHECK(!runtime.report().eacoinEnabled && !runtime.report().eacoinWaiting && !runtime.report().eacoinSlots);
    CHECK(!runtime.report().handles.packageListTask && !runtime.report().handles.packageDownloadTask && !runtime.report().packageWaiting);
    CHECK(!runtime.report().handles.packageListPool && !runtime.report().handles.packageFilePool);
    CHECK(!runtime.report().handles.shareTask && !runtime.report().handles.shareAlarm && !runtime.report().shareFinalizers);
    CHECK(!runtime.report().handles.shareEntryPool && !runtime.report().handles.shareCommandPool);
    CHECK(!runtime.report().handles.shareSocket && !runtime.report().handles.shareListenerTask && !runtime.report().shareListening);
    CHECK(!runtime.report().handles.shareAllowMutex && !runtime.report().handles.shareCommMutex);
    CHECK(!runtime.report().handles.bookkeepingTask && !runtime.report().handles.bookkeepingEvent);
    if (result.handles.bookkeepingTask) CHECK((runtime.report().bookkeepingWriteFailures & 3u)==3u);
    CHECK(!runtime.report().handles.posMutex && !runtime.report().posConfigBytes && !runtime.report().posRules);
    CHECK(!runtime.report().handles.clientWorker && !runtime.report().clientMachines && !runtime.report().clientOperationMask);
    CHECK(!runtime.report().handles.keepaliveEvent && !runtime.report().handles.sessionTask && !runtime.report().handles.facilityMutex);
    CHECK(!runtime.report().handles.serviceListTask && !runtime.report().handles.messageMutex && !runtime.report().ea3Routes);
    CHECK(!runtime.report().handles.xrpcMutex && !runtime.report().ea3Modules && !runtime.report().ea3Methods);
    CHECK(!runtime.report().ea3ConfigReady && !runtime.report().ea3TimeReady && !runtime.report().ea3Finalizers);
    return result;
}
void startup(const Fixture &f) {
    const auto pos = node("pos",{node("coin",{text("freeplay_ref","/coin/free")})});
    auto setting = node("free");setting.type=3;setting.value={0};
    const auto options = encode(node("coin",{setting}));
    const auto active = encode(node("ea3",{node("network"),soft(),pos,node("id",{text("pcbid","00"),text("accountid","fixture-private")})}));
    const auto coin = encode(node("opt",{node("eacoin",{node("game",{node("nstart")})})}));
    const auto machine = config();
    f.write("prop/ea3-config.xml",active);
    f.write("prop/defaults/ea3-config.xml",machine);
    f.write("prop/defaults/eacoin.xml",coin);
    f.write("prop/coin.xml",{7,0,245});
    f.write("prop/defaults/coin.xml",options);
    f.write("prop/testmode-v.xml",{0,2,0});
    std::vector<Stage> observed;
    auto r = launch(f.root,f.backup,platform(),nullptr,[&](Stage stage) {
        if (stage == Stage::gameAps || !observed.empty()) observed.push_back(stage);
    });
    CHECK(observed == std::vector<Stage>({Stage::gameAps, Stage::ea3Policy, Stage::ea3Boot,
          Stage::ea3Import, Stage::ea3Debug, Stage::ea3Profile, Stage::ea3Time,
          Stage::ea3Services, Stage::ea3Xrpc, Stage::ea3Protocol, Stage::ea3Modules, Stage::ea3ServiceList,
          Stage::ea3Messages, Stage::ea3Routes, Stage::ea3Keepalive, Stage::ea3Session, Stage::ea3Options,
          Stage::ea3Metadata, Stage::ea3Facility, Stage::ea3ClientInput, Stage::ea3Client,
          Stage::ea3ClientWorker, Stage::ea3CoreMachines, Stage::ea3OptionalModules, Stage::ea3Pos,
          Stage::ea3PosConfiguration, Stage::ea3PosOptions, Stage::ea3PosRules, Stage::ea3Bookkeeping, Stage::ea3Share,
          Stage::ea3ShareConfiguration, Stage::ea3ShareDirectory, Stage::ea3ShareEntries, Stage::ea3ShareFiles,
          Stage::ea3ShareControl, Stage::ea3ShareCommands, Stage::ea3ShareServer, Stage::ea3ShareListener,
          Stage::ea3ShareCircle, Stage::ea3ShareCircleConfig, Stage::ea3ShareInterface, Stage::ea3SharePackages,
          Stage::ea3PackageBuffers, Stage::ea3PackageMachine, Stage::ea3PackageListTask, Stage::ea3PackageDownloadTask,
          Stage::ea3ShareFix, Stage::ea3Coin, Stage::ea3Traceroute, Stage::ea3Icmp, Stage::ea3Udp,
          Stage::ea3DiagnosticTask, Stage::ea3Status, Stage::ea3Clients,
          Stage::ea3SecondaryPos, Stage::ea3SecondaryPackages, Stage::ea3Start, Stage::ea3RegisterPrimary,
          Stage::ea3Watchers, Stage::ea3Fix, Stage::gameMain, Stage::gameWrapper, Stage::gameConstruct,
          Stage::gameInitialize, Stage::gameSeed, Stage::gameDelay, Stage::gameWindow}));
    if (r.failed) throw Error(r.message);
    CHECK(r.stage == Stage::gameWindow && r.gameInitRan && r.tlsRegistered && r.bootComplete());
    CHECK(r.launcher.appFallback && !r.launcher.identFallback && r.launcher.accountFound);
    CHECK(r.ea3ConfigReady && r.ea3TimeReady && r.ea3Finalizers == 18 && !r.secondaryClients && !r.ea3FilterCount);
    CHECK(r.game.constructed && r.game.timerActive && r.game.allocatorPublished && r.game.seeded && !r.game.region);
    CHECK(!r.game.windowOpen && !r.game.returnCode && !r.game.initializationComplete);
    CHECK(r.ea3BootReturned && r.handles.primaryEventTask && r.ea3Watchers==2);
    CHECK(r.serviceAdmission== -7 && r.primaryDispatches==3 && r.primaryGroup==1);
    CHECK(r.diagnosticsWaiting && r.handles.diagnosticsIcmp && r.handles.diagnosticsUdp && r.handles.diagnosticsTask);
    CHECK(r.handles.statusTask && r.handles.statusServer && r.handles.statusMutex);
    CHECK((!r.statusPending && !r.serviceBootPhase) || (r.statusPending==-1 && r.serviceBootPhase==1 && r.serviceBootCode==2002));
    CHECK(!r.eacoinEnabled && !r.eacoinSlots && !r.handles.eacoinTask && !r.eacoinTracking);
    CHECK(r.handles.bookkeepingMutex && r.handles.bookkeepingEvent && r.handles.bookkeepingTask);
    CHECK(!r.bookkeepingLoaded && !r.bookkeepingInvalid);
    CHECK(!r.shareConfigLoaded && r.shareFinalizers==9 && r.shareWriteFailures==1);
    CHECK(r.packageWaiting && !r.packageUnavailableWorkers && r.handles.packageListTask && r.handles.packageDownloadTask);
    CHECK(r.handles.packageListPool && r.handles.packageFilePool && r.handles.packageMutex && r.handles.packageEvent && r.handles.packageSwapMutex);
    CHECK(r.shareListening && r.shareBindCalls && r.shareInterfaceUnavailable && r.shareCircleWorkBytes==24360);
    CHECK(r.handles.shareSocket && r.handles.shareListenerTask && r.handles.shareAllowMutex && r.handles.shareCommMutex);
    CHECK(r.shareEntryCapacity==10 && r.shareCommandCapacity==4 && !r.shareDirectoryOpened);
    CHECK(r.handles.shareMutex && r.handles.shareEntryPool && r.handles.shareCommandPool && r.handles.shareAlarm);
    CHECK(r.handles.shareEvent && r.handles.shareTask && r.handles.shareEntryMutex && r.handles.shareCommandMutex);
    CHECK(r.handles.clientWorker && r.handles.clientEvent && r.handles.clientWake && r.handles.clientCompletion);
    CHECK(r.handles.clientRpcMutex && r.handles.clientCoreMutex && r.handles.clientEventMutex);
    CHECK(r.clientMachines==6 && r.clientOperationMask==0x7ffffffbu && r.clientBufferBytes==4096);
    CHECK(r.handles.keepaliveMutex && r.handles.keepaliveEvent && r.keepalivePeers==3 && !r.keepaliveRestored);
    CHECK(r.handles.sessionMutex && r.handles.sessionTask && r.handles.sessionWake && r.handles.sessionCompletion);
    CHECK(r.handles.servicesMutex && r.handles.facilityMutex);
    CHECK(r.handles.serviceListMutex && r.handles.serviceListTask && r.handles.serviceListAlarm);
    CHECK(r.handles.serviceListEvent && r.handles.notifierPool && r.handles.messageMutex);
    CHECK(r.serviceListCount == 1 && r.serviceRetryMs == 10000 && r.ea3Routes == 31);
    CHECK(r.handles.xrpcMutex && r.ea3Modules == 9 && r.ea3Methods == 14);
    CHECK(r.launcher.installedDefaults == 4 && !r.launcher.rebuiltFiles && r.launcher.apsMatched);
    CHECK(readFile((f.root/"dev/nvram/ea3-config.xml").string()) == machine);
    CHECK(readFile((f.root/"dev/nvram/eacoin.xml").string()) == coin);
    CHECK(readFile((f.root/"dev/nvram/coin.xml").string()) == options);
    CHECK(r.handles.posMutex && r.posConfigBytes && !r.posRules);
    CHECK(readFile((f.root/"dev/nvram/testmode-v.xml").string()) == Bytes({0,2,0}));
    for (const auto &line : r.trace) CHECK(line.find("fixture-private") == std::string::npos);
    CHECK(readFile((f.root/"prop/ea3-config.xml").string()) == active);
    const auto cancelled=launch(f.root,{},platform(),nullptr,{},true);
    CHECK(cancelled.failed && cancelled.stage==Stage::gameDelay && !cancelled.handles.primaryEventTask);
    CHECK(!cancelled.game.windowOpen && !cancelled.game.timerActive && !cancelled.game.returnCode);
    auto ec = node("enable"); ec.type=3; ec.value={1};
    auto price = node("nstart"); price.type=5; price.value={0,150};
    auto player = node("player"); player.type=3; player.value={1};
    const auto ecFile = encode(node("opt",{node("eacoin",{ec,player,node("game",{price})})}));
    auto ecPos = pos;
    ecPos.children.push_back(node("eacoin",{node("start",{text("type","consume"),text("event","fixture.ec"),
        text("player_ref","/opt/eacoin/player"),text("price_ref","/opt/eacoin/game/nstart")})}));
    auto ecConfig = node("eacoin",{ec,text("control_ref","/opt/eacoin/enable")});
    f.write("prop/ea3-config.xml",encode(node("ea3",{soft(),ecPos,ecConfig,node("network"),node("id",{text("pcbid","00")})})));
    f.write("dev/nvram/eacoin.xml",ecFile);
    r = launch(f.root,{},platform());
    CHECK(!r.failed && r.stage==Stage::gameWindow && r.eacoinEnabled && r.eacoinOptions && r.eacoinTracking);
    CHECK(r.eacoinWaiting && r.eacoinConfigBytes && r.eacoinSlots==3 && r.eacoinRules==1 && r.eacoinNames==1);
    CHECK(r.handles.eacoinTask && r.handles.eacoinMutex && r.handles.eacoinEvent);
    CHECK(r.ea3Modules==10 && r.ea3Methods==24 && r.ea3Finalizers==18);
    for (auto stage : {Stage::ea3CoinModule,Stage::ea3CoinConfiguration,Stage::ea3CoinSlots,
                       Stage::ea3CoinOptions,Stage::ea3CoinRules,Stage::ea3CoinTask,Stage::ea3Traceroute}) {
        r=launch(f.root,{},platform(),nullptr,[stage](Stage current) {
            if (current==stage) throw Error("Eacoin cancellation");
        });
        CHECK(r.failed && r.stage==stage && !r.handles.eacoinTask && !r.handles.packageListTask);
    }
    CHECK(readFile((f.root/"dev/nvram/eacoin.xml").string())==ecFile);
    // Isolated, writable cabinet. Bind the platform XML tokens to the exact
    // serialized option file and count actual reads, including the restart.
    const auto firstFile=encode(node("opt",{node("eacoin",{ec,node("slot1",{player}),node("game",{price})})}));
    ecPos.children.back().children.front().children[2]=text("player_ref","/opt/eacoin/slot1/player");
    f.write("prop/ea3-config.xml",encode(node("ea3",{soft(),ecPos,ecConfig,node("network"),node("id",{text("pcbid","00")})})));
    f.write("dev/nvram/eacoin.xml",firstFile);
    const OriginalCabinet::Prices first{247,206},second{240,200};
    unsigned parses=0;
    auto writable=platform();
    writable.decodeXml=[&](const Bytes &bytes){
        ++parses;
        CHECK(bytes==first.xml() || bytes==second.xml());
        auto amount=price;
        amount.value={0,uint8_t(bytes==first.xml()?206:200)};
        PropertyDocument result;
        result.root=node("opt",{node("eacoin",{ec,node("slot1",{player}),node("game",{amount})})});
        return result;
    };
    for(auto stop:{Stage::gameData,Stage::gameCabinetSettings}){
        auto recorder=std::make_shared<rb::test::DisplayRecorder>(3);
        const auto interrupted=launch(f.root,f.backup,writable,nullptr,[&](Stage k){
            if(k==stop)throw Error("Cancel before cabinet dispatch");
        },false,recorder);
        CHECK(interrupted.failed && interrupted.stage==stop && !interrupted.game.data.allocations);
        CHECK(readFile((f.root/"dev/nvram/eacoin.xml").string())==firstFile);
    }
    const auto updatePath = f.root/"dev/vfs/drive_e/up";
    CHECK(fs::remove(updatePath));
    CHECK(fs::remove(updatePath.parent_path()));
    CHECK(fs::remove(updatePath.parent_path().parent_path()));
    for(int pass=0;pass<2;++pass){
        if (pass) std::ofstream(updatePath/"keep") << "unchanged";
        if(pass){auto tax=node("tax");tax.type=10;tax.value={2,0,0,0,0,0,0,0};
            f.write("dev/nvram/rb_tax.xml",encode(node("cabinet",{tax})));}
        auto recorder=std::make_shared<rb::test::DisplayRecorder>(3);
        auto data=launch(f.root,f.backup,writable,nullptr,{},false,recorder);
        if (data.failed) throw Error(data.message);
        CHECK(data.stage==Stage::gameDeviceWait && data.game.data.initialized==33);
        CHECK(data.game.mainTestBound && !fs::exists(f.root/"dev/nvram/rb_book.xml") &&
              !fs::exists(f.root/"dev/nvram/rb_game.xml") &&
              !fs::exists(f.root/"dev/nvram/rb_sound.xml"));
        CHECK(data.game.initializationComplete && data.game.loopEntered && !data.game.returnCode);
        CHECK(data.game.processes.tableValid && data.game.processes.admitted && data.game.processes.active==1);
        CHECK(!data.game.processes.testRequested && !data.game.processes.testActive &&
              !data.game.processes.testUpdates && !data.game.processes.routed && !data.game.processes.currentScene);
        CHECK(data.game.processes.bootLayer==4 && data.game.processes.bootSlot==0 && data.game.processes.bootFlags==3);
        const auto &frames=data.game.frames;
        CHECK(data.game.frameClock.samples==frames.presented && data.game.frameClock.index==frames.presented%30);
        CHECK(frames.dispatched && frames.polls==frames.presented && frames.presented>=72 && frames.soundTicks==frames.presented);
        CHECK(frames.labels==33 && frames.vertices==recorder->lastFrame.size() && frames.vertices>=210);
        CHECK(recorder->frames>frames.presented && recorder->panels>=4 && frames.update.task && frames.update.waiting);
        CHECK(frames.update.removalDeclined && frames.update.directoryOpened && frames.update.enabled);
        CHECK(fs::is_directory(updatePath));
        if (pass) {
            CHECK(fs::file_size(updatePath/"keep") == 9);
            CHECK(fs::remove(updatePath/"keep"));
        }
        CHECK(frames.update.step==3 && frames.update.attempts && !frames.update.transferRequested);
        const auto &dispatch=data.game.processes;
        CHECK(dispatch.sceneDraws==frames.presented && dispatch.progressTicks==frames.presented);
        CHECK(dispatch.step==1 && dispatch.stepTicks==1 && dispatch.deviceTaskRequested);
        CHECK(dispatch.waitingForInput && dispatch.errorHandler && dispatch.errorNumber==1 && dispatch.handlerTicks==2);
        CHECK(dispatch.dialogDraws==2 && dispatch.device.joined && !dispatch.device.task && dispatch.device.workerError);
        CHECK(dispatch.device.phase==26 && dispatch.device.status==3 && dispatch.device.detail==3);
        CHECK(dispatch.device.deviceResult==-1 && dispatch.device.timeout==600 && dispatch.device.openAttempts==2);
        CHECK(dispatch.device.delays==3 && !dispatch.device.failed && dispatch.device.factoryMount<0);
        CHECK(data.game.graphics.advances==frames.presented && data.game.graphics.submissions==frames.presented);
        CHECK(data.game.graphics.dialogWidth==2 && data.game.graphics.dialogHeight==2);
        CHECK(data.game.graphics.dialogLayer==0x10030002 && data.game.graphics.dialogSheet==recorder->panelSheet);
        CHECK(data.game.graphics.progressLayers[0]==0x10010000 && data.game.graphics.progressLayers[1]==0x10020001);
        CHECK(data.game.cabinetIo==OriginalGameMain::CabinetIo::unavailable);
        CHECK(data.bootLog.find("app: LOG_INFO test")!=std::string::npos);
        CHECK(data.bootLog.find("app: LOG_WARNING test")!=std::string::npos);
        const auto &fonts=data.game.fonts;
        CHECK(fonts.loaded && fonts.uploaded && fonts.styleCount==15 && fonts.regionalCalls==267);
        CHECK(fonts.glyphs==37 && fonts.rectangles==36 && !fonts.missing && !fonts.regionalFailures);
        CHECK(data.game.filter.ready() && data.game.filter.bytes==75);
        CHECK((data.game.filter.counts==std::array<uint32_t,7>{2,1,1,1,1,1,29}));
        const auto &sound=data.game.sound;
        CHECK(sound.device && !sound.cabinetMixer && sound.taskRunning && sound.task && sound.returned);
        CHECK(sound.loaded==234 && sound.adpcm==1 && sound.pcm==233 && sound.decodedFrames==8475);
        CHECK(sound.effects==468 && sound.streams==6 && sound.extraBuffers==1 && sound.controlRows==234);
        const auto &res=data.game.resident;
        CHECK(res.listReady && res.firstGroup && res.secondGroup && !res.error);
        CHECK(res.rows==std::vector<uint32_t>({5,102,1}) && res.reused==1);
        CHECK(res.tasks==3 && res.joined==3 && res.mounts==2 && res.unmounts==2);
        CHECK(res.packages==2 && res.images==2 && res.sheets==2 && res.sheetBytes==32);
        CHECK(res.streams==1 && res.rootFrames==1 && res.streamIds.front()==0x08000000u);
        CHECK(res.utilityUsed>data.game.graphics.utility.used && recorder->released==3);
        CHECK(data.registeredFilesystems==7 && data.mountedFilesystems==4);
        CHECK(data.game.graphics.reset && data.game.graphics.colorWrite && data.game.graphics.slots==101);
        const auto &gameNet=data.game.network;
        CHECK(gameNet.attempted && !gameNet.initialized && !gameNet.pairReady && gameNet.endpointAllocated);
        CHECK(gameNet.offlineTicks==frames.presented && gameNet.serviceState==5 && gameNet.heartbeatAttempts==1);
        CHECK(gameNet.heartbeatResult==int32_t(0x80080009u) && !gameNet.forwardingReady);
        CHECK(gameNet.receiveLists==4 && gameNet.streamBindings==12 && gameNet.datagramBindings==8);
        CHECK(!gameNet.tcp && !gameNet.udp && !data.game.returnCode);
        CHECK(data.game.data.cabinet.loaded==(pass?16u:0u) && data.game.data.cabinet.written);
        CHECK(data.game.data.cabinet.playLogWriteDeclined && !fs::exists(f.root/"dev/nvram/rb_clog.xml"));
        CHECK(data.game.data.cabinet.reloadResult==0 && data.eacoinOptions && data.eacoinRules==1);
        CHECK(readFile((f.root/"dev/nvram/eacoin.xml").string())==(pass?second:first).xml());
        CHECK(readFile((f.backup/"dev/nvram/eacoin.xml").string())==firstFile);
    }
    CHECK(parses>=4);
    {
        auto display = std::make_shared<rb::test::DisplayRecorder>(3);
        auto port = display->controls();
        port->enableNativeInput();
        port->setSurfaceActive(true);
        const auto result = launch(f.root,f.backup,writable,nullptr,{},false,display);
        const auto &p = result.game.processes;
        CHECK(!result.failed && p.waitingForInput && p.errorNumber==2);
        CHECK(p.device.joined && p.device.nativeReady && p.device.nativeInput);
        CHECK(p.device.status==1 && !p.device.openAttempts && !p.device.portProvider);
        CHECK(p.device.inputSamples && p.device.settleTicks==11);
        CHECK(p.device.securityStatus==3 && p.device.securityDetail==3 && p.device.securityResult==50);
        CHECK(!port->active() && !port->nativeState().attached);
    }
    {
        auto display = std::make_shared<rb::test::DisplayRecorder>(3);
        display->controls()->enableNativeInput();
        display->controls()->setSurfaceActive(true);
        display->controls()->bindPanelDevices();
        const auto dir=f.root/"data/graphics_rb6";
        std::vector<fs::path> packages{dir/"characard_s_00.ifs"};
        for (char prefix : std::string("kltmz"))
            for (auto suffix : {"00s","01s","90s"})
                packages.push_back(dir/(std::string("mj_")+prefix+suffix+".ifs"));
        for (const auto &name : packages) CHECK(fs::copy_file(dir/"tail.ifs",name));
        const auto result = launch(f.root,f.backup,writable,nullptr,{},false,display,false,MbrSecurityPlug::update);
        for (const auto &name : packages) CHECK(fs::remove(name));
        if (result.failed) throw Error("Extended boot failed: "+result.message);
        const auto &p = result.game.processes;
        CHECK(result.stage == Stage::gameDeviceWait && result.ea3BootReturned);
        CHECK(p.device.joined && p.device.nativeReady && p.device.workerError && !p.device.openAttempts);
        CHECK(p.device.securitySlots == MbrSecurityPlug::update());
        CHECK(p.device.securityStatus == 1 && !p.device.securityDetail && !p.device.securityResult);
        CHECK(p.waitingForInput && p.errorHandler && p.errorNumber==7 && p.dialogDraws);
        CHECK(p.callbackBound && p.active == 1 && !p.testRequested);
        CHECK(result.game.frames.labels == 33 && display->panels);
    }
    {
        auto recorder = std::make_shared<rb::test::DisplayRecorder>(3);
        const auto live = launch(f.root,f.backup,writable,nullptr,{},false,recorder,true);
        CHECK(!live.failed && live.game.processes.waitingForInput);
    }
    for(unsigned mode=0;mode<3;++mode) {
        auto recorder=std::make_shared<rb::test::DisplayRecorder>(3);
        recorder->closeAtPoll=mode==0;
        recorder->failFrame=mode==1;
        const auto up=f.root/"dev/vfs/drive_e/up";
        if(mode==2) {
            CHECK(fs::remove(up));
            std::ofstream(up) << "blocked";
        }
        const auto interrupted=launch(f.root,f.backup,writable,nullptr,{},false,recorder);
        CHECK(interrupted.failed && !interrupted.game.frames.presented && !interrupted.game.frames.update.task);
        CHECK(interrupted.stage==(mode==0?Stage::gamePump:mode==1?Stage::gameFramePresent:Stage::gameUpdate));
        if(mode==2) CHECK(fs::file_size(up)==7 && fs::remove(up) && fs::create_directory(up));
    }
    for (auto stop:{Stage::gameHitChart,Stage::gameShopDaily,Stage::gameGeneralEvent,
                   Stage::gameAuxTree,Stage::gameFileCache,Stage::gameMount,Stage::gameNetwork,
                   Stage::gameNetworkConstruct,Stage::gameNetworkReset,Stage::gameReceive,Stage::gameDatagram,
                   Stage::gameStreamTable,Stage::gameDatagramTable,Stage::gamePublish,Stage::gameBmAllocator,
                   Stage::gamePostBm,Stage::gameResidentFirst,Stage::gameResidentSecond,Stage::gameSound,
                   Stage::gameSoundDevice,Stage::gameSoundTask,Stage::gameSoundBank,Stage::gameTaboo,
                   Stage::gameWordParse,Stage::gameWordAppend,Stage::gameFonts,Stage::gameFontFiles,
                   Stage::gameFontAtlas,Stage::gameFontStyles,Stage::gameErrorStatus,Stage::gameDispatcher,
                   Stage::gameBootScene,Stage::gameCabinetIo,Stage::gameLoop,Stage::gamePump,
                   Stage::gameFrameErrors,Stage::gameFrameNetwork,Stage::gameFrameGraphics,Stage::gameFrameProcesses,
                   Stage::gameSceneEnter,Stage::gameUpdate,Stage::gameProgress,Stage::gameFrameDisplay,
                   Stage::gameBootLabels,Stage::gameFramePresent,Stage::gameFrameSound,Stage::gameDeviceTask,
                   Stage::gameDeviceCollect,Stage::gameDeviceError,Stage::gameDevicePanel,Stage::gameDeviceWait}) {
        auto recorder=std::make_shared<rb::test::DisplayRecorder>(3);
        const auto interrupted=launch(f.root,f.backup,writable,nullptr,[&](Stage k){
            if(k==stop)throw Error("Cancel during late game initialization");
        },false,recorder);
        CHECK(interrupted.failed && interrupted.stage==stop && !interrupted.game.data.allocations);
        CHECK(!interrupted.handles.gameRamfs && !interrupted.handles.gameDrive && !interrupted.game.networkAllocated);
        CHECK(readFile((f.backup/"dev/nvram/eacoin.xml").string())==firstFile);
    }
    CHECK(fs::remove(f.backup/"dev/nvram/eacoin.xml"));
    f.write("dev/nvram/eacoin.xml",coin);
    auto off = node("enable_server"); off.type=52; off.value={0};
    auto nr = node("nr_files"); nr.type=5; nr.value={0,6};
    auto secondary=node("nr_clients");secondary.type=7;secondary.value={0,0,1,2};
    const auto noServer = encode(node("ea3",{soft(),pos,node("network"),node("id",{text("pcbid","00")}),
        node("client",{secondary}),
        node("share",{text("config_file","/prop/share-config.xml")}),node("debug",{node("fscache",{off})})}));
    f.write("prop/ea3-config.xml",noServer);
    f.write("prop/share-config.xml",encode(node("share",{nr,node("a"),node("b"),node("c")})));
    r = launch(f.root,{},platform());
    CHECK(!r.failed && r.stage==Stage::gameWindow && r.shareConfigLoaded && r.shareEntryCapacity==6);
    CHECK(r.secondaryClients==2 && r.ea3Finalizers==18);
    for(auto stage:{Stage::ea3SecondaryPos,Stage::ea3SecondaryPackages,Stage::ea3Start,
                        Stage::ea3RegisterPrimary,Stage::ea3Watchers,Stage::ea3Fix,Stage::gameMain,
                        Stage::gameWrapper,Stage::gameConstruct,Stage::gameInitialize,Stage::gameSeed,
                        Stage::gameDelay,Stage::gameWindow}) {
        const auto stopped=launch(f.root,{},platform(),nullptr,[stage](Stage current) {
            if(current==stage) throw Error("Cancel secondary setup");
        });
        CHECK(stopped.failed && stopped.stage==stage && !stopped.secondaryClients && !stopped.handles.statusTask);
    }
    CHECK(!r.shareListening && !r.handles.shareSocket && !r.handles.shareListenerTask && !r.shareBindCalls);
    CHECK(r.shareFinalizers==8 && r.shareInterfaceUnavailable && r.shareCircleWorkBytes==24360);
    nr.type=4;
    f.write("prop/share-config.xml",encode(node("share",{nr,node("a"),node("b"),node("c")})));
    r = launch(f.root,{},platform());
    CHECK(r.failed && r.stage==Stage::ea3ShareConfiguration && !r.handles.shareTask && !r.handles.bookkeepingTask);
    auto offline=node("service");offline.type=3;offline.value={0};
    f.write("prop/ea3-config.xml",encode(node("ea3",{soft(),pos,node("network"),node("id",{text("pcbid","00")}),
        node("option",{offline})})));
    r=launch(f.root,{},platform());
    CHECK(r.stage==Stage::gameWindow && r.ea3BootReturned && r.serviceAdmission== -3 && r.primaryGroup==1);
    const auto numeric = encode(node("ea3",{soft(),pos,node("id",{text("pcbid","00")}),
        node("network",{text("services","http://192.0.2.1/services/")})}));
    f.write("prop/ea3-config.xml",numeric);
    r=launch(f.root,{},platform());
    CHECK(!r.failed && r.stage==Stage::ea3ServiceRequest && !r.ea3BootReturned && !r.serviceAdmission);
    CHECK(!r.ea3Watchers && r.ea3Finalizers==17);
    // A saved endpoint must reach the real AVS primary event worker, even
    // when the original file names a different bootstrap server.
    struct Server final : NetworkTransport {
        unsigned requests = 0;
        int status = 200;
        NetworkResponse send(const NetworkRequest &request,const std::atomic_bool &) override {
            CHECK(request.endpoint == "http://10.9.0.19:18083/");
            const std::string body(request.body.begin(),request.body.end());
            CHECK(body.find("<services method=") != std::string::npos);
            ++requests;
            auto item = node("item");
            item.attributes["name"] = text("","local2").value;
            item.attributes["url"] = text("","http://10.9.0.19:18083/local2/").value;
            return {status,encode(node("response",{node("services",{item})}))};
        }
    };
    auto transport = std::make_shared<Server>();
    auto info = std::make_shared<Ea3Discovery>();
    info->endpoint = "http://10.9.0.19:18083/";
    info->transport = transport;
    info->cancelled = std::make_shared<std::atomic_bool>(false);
    for (int http : {200,503}) {
        transport->status = http;
        transport->requests = 0;
        r=launch(f.root,{},platform(),nullptr,{},false,{},false,nullptr,info);
        CHECK(!r.failed && r.ea3BootReturned && r.stage == Stage::gameWindow);
        CHECK(transport->requests == 1 && r.serviceAdmission == 0);
        CHECK(r.discoverySummary.find(std::to_string(http)) != std::string::npos);
        CHECK(r.serviceListCount == (http == 200 ? 2u : 1u));
        CHECK(r.trackerSubmissionUnavailable == (http == 200));
        if (http == 200) CHECK(r.trackerSummary.find("omitted pcbtracker") != std::string::npos);
        else CHECK(r.trackerSummary.empty());
    }
    const auto invalid = encode(node("ea3", {soft(), node("id", {text("pcbid","00")}),
        node("network", {text("services","https://private_fixture.invalid/")})}));
    f.write("prop/ea3-config.xml", invalid);
    r = launch(f.root,{},platform());
    CHECK(r.failed && r.stage == Stage::ea3Services && !r.ea3TimeReady && !r.ea3Finalizers);
    CHECK(r.message.find("private_fixture") == std::string::npos);
    CHECK(readFile((f.root/"prop/ea3-config.xml").string()) == invalid);
    f.write("prop/ea3-config.xml",active);
    f.write("dev/nvram/coin.xml",{9});
    f.write("prop/app-config.xml",encode(node("param")));
    r = launch(f.root,{},platform());
    CHECK(r.failed && r.stage==Stage::ea3PosOptions && !r.launcher.installedDefaults);
    CHECK(readFile((f.root/"dev/nvram/coin.xml").string()) == Bytes{9});
    f.write("dev/nvram/coin.xml",encode(node("coin")));
    r = launch(f.root,{},platform());
    CHECK(r.failed && r.stage==Stage::ea3PosRules && !r.handles.clientWorker);
    f.write("dev/nvram/coin.xml",options);
    r = launch(f.root,{},platform());
    CHECK(!r.failed && r.gameInitRan && !r.launcher.installedDefaults && !r.launcher.appFallback);
    // NVRAM damage and repair, isolated from the user's original directory.
    const auto oldEa3 = encode(node("ea3")), oldCoin = encode(node("opt"));
    f.write("dev/nvram/ea3-config.xml",oldEa3); f.write("dev/nvram/eacoin.xml",oldCoin);
    r = launch(f.root,{},platform());
    CHECK(r.failed && r.stage == Stage::gameNvram);
    CHECK(readFile((f.root/"dev/nvram/ea3-config.xml").string()) == oldEa3);
    r = launch(f.root,f.backup,platform());
    CHECK(!r.failed && r.gameInitRan && r.launcher.rebuiltFiles == 2 && r.launcher.rebuildSucceeded);
    CHECK(readFile((f.backup/"dev/nvram/ea3-config.xml").string()) == oldEa3);
    CHECK(readFile((f.backup/"dev/nvram/eacoin.xml").string()) == oldCoin);
    f.write("dev/nvram/ea3-config.xml",config(1));
    r = launch(f.root,f.backup,platform());
    CHECK(r.bootComplete() && !r.gameInitRan && r.stage == Stage::gameAps);
    CHECK(readFile((f.root/"dev/nvram/ea3-config.xml").string()) == config(1));
    f.write("dev/nvram/ea3-config.xml",machine);
    f.write("prop/ea3-config.xml",encode(node("ea3",{node("network"),soft("2019121200")})));
    r = launch(f.root,{},platform());
    CHECK(r.failed && r.stage == Stage::ea3Configuration && !r.gameInitRan);
    fs::remove(f.root/"prop/ea3-config.xml");
    f.write("prop/ea3-cfg.xml",encode(node("ea3",{node("network")})));
    f.write("prop/ea3-ident.xml",encode(node("ea3_conf",{soft()})));
    r = launch(f.root,{},platform());
    CHECK(r.failed && r.stage == Stage::ea3Import && r.launcher.identFallback && r.gameInitRan && !r.launcher.accountFound);
    f.write("prop/ea3-cfg.xml",encode(node("ea3",{node("id",{text("pcbid","00")}),node("network"),pos})));
    r = launch(f.root,{},platform());
    CHECK(!r.failed && r.ea3ConfigReady && r.launcher.identFallback && r.launcher.usedOfflineCabinetDefaults);
    for (Stage stage : {Stage::launcher,Stage::cabinetDefaults,Stage::ea3Configuration,
                        Stage::gameIdentity,Stage::gameNvram,Stage::gameAps,Stage::ea3Policy,Stage::ea3Boot,
                        Stage::ea3Import,Stage::ea3Debug,Stage::ea3Profile,Stage::ea3Time,Stage::ea3Services,Stage::ea3Xrpc,
                        Stage::ea3Protocol,Stage::ea3Modules,Stage::ea3ServiceList,Stage::ea3Messages,Stage::ea3Routes,
                        Stage::ea3Keepalive,Stage::ea3Session,Stage::ea3Options,Stage::ea3Metadata,Stage::ea3Facility,
                        Stage::ea3ClientInput,Stage::ea3Client,Stage::ea3ClientWorker,Stage::ea3CoreMachines,
                        Stage::ea3OptionalModules,Stage::ea3Pos,Stage::ea3PosConfiguration,Stage::ea3PosOptions,
                        Stage::ea3PosRules,Stage::ea3Bookkeeping,Stage::ea3Share,
                        Stage::ea3ShareConfiguration,Stage::ea3ShareDirectory,Stage::ea3ShareEntries,
                        Stage::ea3ShareFiles,Stage::ea3ShareControl,Stage::ea3ShareCommands,
                        Stage::ea3ShareServer,Stage::ea3ShareListener,Stage::ea3ShareCircle,
                        Stage::ea3ShareCircleConfig,Stage::ea3ShareInterface,Stage::ea3SharePackages,
                        Stage::ea3PackageBuffers,Stage::ea3PackageMachine,Stage::ea3PackageListTask,
                        Stage::ea3PackageDownloadTask,Stage::ea3ShareFix,Stage::ea3Coin,Stage::ea3Traceroute,
                        Stage::ea3Icmp,Stage::ea3Udp,Stage::ea3DiagnosticTask,Stage::ea3Status,Stage::ea3Clients,
                        Stage::ea3SecondaryPos,Stage::ea3SecondaryPackages,Stage::ea3Start,
                        Stage::ea3RegisterPrimary,Stage::ea3Watchers,Stage::ea3Fix,Stage::gameMain,
                        Stage::gameWrapper,Stage::gameConstruct,Stage::gameInitialize,Stage::gameSeed,
                        Stage::gameDelay,Stage::gameWindow}) {
        r = launch(f.root,{},platform(),nullptr,[=](Stage current) {
            if (stage == current) throw Error("Cancelled launcher stage");
        });
        CHECK(r.failed && r.stage == stage && !r.tlsRegistered && !r.handles.sntpTask);
    }
}
Bytes unhex(const std::string &s) {
    if (s == "-") return {};
    CHECK(!(s.size() % 2));
    Bytes data; data.reserve(s.size()/2);
    for (size_t i=0;i<s.size();i+=2) data.push_back(uint8_t(std::stoul(s.substr(i,2),nullptr,16)));
    return data;
}
void initBatch(const Fixture &f) {
    const auto coin = encode(node("opt",{node("eacoin",{node("game",{node("nstart")})})}));
    unsigned ea,ec,account;
    while (std::cin >> ea >> ec >> account) {
        auto profile = node("ea3",{node("network"),soft()});
        if (account) profile.children.push_back(node("id",{text("accountid","fixture-private")}));
        f.write("prop/ea3-config.xml",encode(profile));
        // The launcher defaults phase sees both files. Vary only the game's
        // marker checks and the availability of each repair source.
        f.write("dev/nvram/ea3-config.xml",config(0,ea == 0));
        f.write("dev/nvram/eacoin.xml",ec ? encode(node("opt")) : coin);
        if (ea == 1) f.write("prop/defaults/ea3-config.xml",config());
        else fs::remove(f.root/"prop/defaults/ea3-config.xml");
        if (ec == 1) f.write("prop/defaults/eacoin.xml",coin);
        else fs::remove(f.root/"prop/defaults/eacoin.xml");
        const auto state = launch(f.root,f.backup,platform());
        // These entry-only fixtures deliberately have no PCB ID. The game
        // returns before the separate EA3 map rejects the missing identity.
        CHECK(state.failed && state.gameInitRan && state.stage == Stage::ea3Import);
        const auto &result = state.launcher;
        std::cout << state.gameInitRan << ' ' << result.accountFound << ' ' << result.rebuildSucceeded
                  << ' ' << result.rebuiltFiles << ' ' << result.apsMatched << '\n';
    }
}
struct DiscoveryFixture final : NetworkTransport {
    unsigned calls=0;
    NetworkResponse send(const NetworkRequest &request,const std::atomic_bool &) override {
        ++calls;
        const std::string body(request.body.begin(),request.body.end());
        CHECK(body.find("<services method=")!=body.npos && body.find("srcid")==body.npos);
        auto services=node("services");
        for (int n=0;n<22;++n) {
            auto service=node("item");
            const auto name=n==0 ? std::string("pcbtracker") : "item"+std::to_string(n);
            service.attributes["name"]=text("",name).value;
            service.attributes["url"]=text("","http://192.0.2.7:18083/"+name+"/").value;
            services.children.push_back(std::move(service));
        }
        return {200,encode(node("response",{std::move(services)}))};
    }
};
void original(const fs::path &root,bool record,bool native = false,bool extended = false,bool observed = false) {
    // XML tokenization is a platform adapter. Bind each fixture tree to the
    // exact raw input; file selection and access still use the native VFS.
    std::map<Bytes,PropertyDocument> docs;
    std::string raw;
    while (std::cin >> raw) {
        unsigned encoding; CHECK(std::cin >> encoding);
        AvsXmlPropertyBuilder builder(uint8_t(encoding),true);
        std::string op;
        while (std::cin >> op && op != "X") {
            std::string name,data;
            if (op == "B") {
                unsigned count; CHECK(std::cin >> name >> count);
                std::vector<std::pair<std::string,Bytes>> attrs;
                for (unsigned i=0;i<count;++i) {
                    std::string key; CHECK(std::cin >> key >> data); attrs.emplace_back(key,unhex(data));
                }
                builder.begin(name,attrs);
            } else if (op == "E") { CHECK(std::cin >> name); builder.end(name); }
            else if (op == "T") { CHECK(std::cin >> data); builder.text(unhex(data)); }
            else throw Error("Bad XML event");
        }
        docs.emplace(unhex(raw),builder.finish());
    }
    auto host = platform();
    host.decodeXml = [&](const Bytes &data) {
        const auto match=docs.find(data);
        if (match==docs.end()) throw Error("Unmapped XML input of "+std::to_string(data.size())+" bytes");
        return match->second;
    };
    const auto avs = host.decodeXml(readFile((root/"prop/avs-config.xml").string()));
    auto display=record ? std::make_shared<rb::test::DisplayRecorder>(3) : nullptr;
    if (native) {
        display->controls()->enableNativeInput();
        display->controls()->setSurfaceActive(true);
    }
    if (extended) display->controls()->bindPanelDevices();
    std::shared_ptr<Ea3Discovery> discovery;
    auto transport=std::make_shared<DiscoveryFixture>();
    if (observed) {
        discovery=std::make_shared<Ea3Discovery>();
        discovery->endpoint="http://192.0.2.7:18083/";
        discovery->transport=transport;
        discovery->cancelled=std::make_shared<std::atomic_bool>(false);
    }
    const auto r = launch(root,{},std::move(host),&avs.root,{},false,display,false,
                          extended ? MbrSecurityPlug::update : nullptr,discovery);
    for (const auto &line : r.trace) std::cout << line << '\n';
    std::cout << Runtime::address(r.stage) << ": " << r.message << '\n';
    CHECK(r.bootComplete() && r.gameInitRan && r.ea3ConfigReady && r.ea3TimeReady);
    if (extended) {
        const auto &d=r.game.processes.device;
        CHECK(!r.failed && r.stage==Stage::gameDeviceWait && r.game.processes.errorNumber==(observed ? 9u : 7u));
        if (observed) {
            CHECK(transport->calls==1 && r.serviceBootCode==2003 && r.trackerSubmissionUnavailable);
            CHECK(r.discoverySummary.find("22 services")!=std::string::npos);
            CHECK(r.game.network.serviceState==2 && r.game.network.serviceCode==2003);
        }
        CHECK(r.game.mainTestBound && d.charts.eligible==2155 && !d.charts.repaired);
    } else if (record) {
        CHECK(r.stage==Stage::gameDeviceWait && r.game.data.owners==33 && r.game.data.initialized==33);
        CHECK(r.game.mainTestBound);
        const auto &processes=r.game.processes;
        CHECK(processes.errorReady && processes.errorVisible && processes.tableValid && processes.registrations==74);
        CHECK(processes.admitted && processes.active==1 && processes.bootLayer==4 && !processes.bootSlot);
        CHECK(processes.allocations==40 && processes.bytes==3692 && processes.bootFlags==3);
        CHECK(r.game.loopEntered && r.game.frameClock.samples==r.game.frames.presented && r.game.cabinetIo==OriginalGameMain::CabinetIo::unavailable);
        CHECK(r.game.frames.presented>=72 && display->frames>r.game.frames.presented && r.game.frames.labels==33 && display->firstVertices==960);
        CHECK(display->panels>=4 && display->panel[5].x==733.5f && display->panel[5].y==766.5f);
        CHECK(display->panel[0].u==1.f/1024 && display->panel[0].v==229.f/1024 && display->panel[5].u==701.f/1024 && display->panel[5].v==415.f/1024);
        CHECK(r.game.frames.update.directoryOpened && r.game.frames.update.task && r.game.frames.update.waiting);
        CHECK(processes.deviceTaskRequested && processes.step==1 && processes.sceneUpdates==r.game.frames.presented && processes.sceneDraws==r.game.frames.presented);
        CHECK(processes.waitingForInput && processes.errorNumber==(native ? 2u : 1u) &&
              processes.device.workerError && processes.device.joined);
        if (native) {
            CHECK(!processes.device.openAttempts && processes.device.nativeReady);
            CHECK(processes.device.securityResult == 50 && processes.device.securityStatus == 3);
        }
        CHECK(processes.device.factoryChecked && processes.device.factoryMount<0 && !processes.device.factoryMarker);
        const auto &fonts=r.game.fonts;
        CHECK(fonts.fileCount==4 && fonts.faceCount==10 && fonts.bytes==12040048);
        CHECK(fonts.loaded && fonts.uploaded && fonts.styleCount==15 && fonts.regionalCalls==267 && !fonts.regionalFailures);
        CHECK(r.game.filter.ready() && r.game.filter.bytes==8030);
        CHECK((r.game.filter.counts==std::array<uint32_t,7>{164,6,275,401,8,6,29}));
        const auto &sound=r.game.sound;
        CHECK(sound.allocated && sound.device && !sound.cabinetMixer && sound.returned && sound.reset);
        CHECK(sound.taskRunning && sound.task && sound.headerBytes==128072 && sound.opened==235);
        CHECK(sound.loaded==234 && sound.pcm==47 && sound.adpcm==187 && sound.voicePairs==676);
        CHECK(sound.decodedFrames==24876029 && sound.firstFailed==UINT32_MAX && sound.controlRows==234);
        const auto &res=r.game.resident;
        CHECK(res.listReady && res.firstGroup && res.secondGroup && !res.error);
        CHECK(res.rows==std::vector<uint32_t>({0,6,9,12,63,1}) && res.reused==0);
        CHECK(res.tasks==6 && res.joined==6 && res.mounts==6 && res.unmounts==6);
        CHECK(res.packages==6 && res.sheets==6 && res.images==241 && res.members==482);
        CHECK(res.geometry==191 && res.streams==15 && res.rootFrames==1882);
        CHECK(display->released==7 && res.sheetBytes==22020096);
        CHECK(r.game.data.hitChartRows==768 && r.game.data.auxiliaries==4 && r.game.data.shopBound);
        CHECK(r.game.networkAllocated && r.handles.gameDrive && r.handles.gameRamfs);
        const auto &graphics=r.game.graphics;
        CHECK(graphics.initialized && graphics.reset && graphics.streams==2048 && graphics.renderCapacity==4096);
        CHECK(graphics.effects==7 && graphics.sprites==8192 && graphics.layers==2048 && graphics.drawBuffers==2);
        CHECK(graphics.allocatorMutex && graphics.resourceMutex && graphics.afp.used==50656 && graphics.utility.used==98816);
        CHECK(graphics.dialogLayer==0x10110002 && graphics.dialogWidth==700 && graphics.dialogHeight==186);
        CHECK(graphics.dialogSheet==display->panelSheet && graphics.dialogImage);
        CHECK(graphics.primitiveBytes==286720 && graphics.progressLayers[0]==0x100f0000 && graphics.progressLayers[1]==0x10100001);
        const auto &gameNet=r.game.network;
        CHECK(gameNet.attempted && !gameNet.initialized && !gameNet.pairReady && gameNet.endpointAllocated);
        CHECK(gameNet.heartbeatAttempts==1 && gameNet.offlineTicks==r.game.frames.presented && gameNet.serviceState==5);
        CHECK(gameNet.receiveLists==4 && gameNet.streamBindings==12 && gameNet.datagramBindings==8);
        CHECK(!gameNet.udp && !gameNet.tcp && !r.game.returnCode);
        CHECK(r.registeredFilesystems==7 && r.mountedFilesystems==4);
        const auto &cabinet=r.game.data.cabinet;
        CHECK(cabinet.loaded==325 && !cabinet.invalid && !cabinet.written && cabinet.writeAttempted);
        CHECK(cabinet.reloadResult==0 && r.eacoinOptions && r.eacoinRules==2);
        CHECK(cabinet.playLogLoaded && !cabinet.playLogWriteDeclined);
        CHECK(r.game.data.allocations==89 && r.game.data.bytes==7689676 && r.game.data.itemCount==3040);
        CHECK(r.game.initializationComplete && !r.game.data.locationRead && r.game.data.availableCharts==273);
    } else CHECK(r.stage==Stage::gameWindow && !r.game.data.owners);
    CHECK(!r.launcher.installedDefaults && !r.launcher.rebuiltFiles && !r.clockCreated);
    if (observed) CHECK(r.ea3BootReturned && r.primaryGroup==4 && r.serviceAdmission==0);
    else CHECK(r.ea3BootReturned && r.primaryDispatches==3 && r.primaryGroup==1 && r.serviceAdmission== -7);
}
} // namespace
int main(int argc, char **argv) {try {
    if (argc == 3 && std::string(argv[1]) == "--discovery-check") {original(fs::absolute(argv[2]),true,true,true,true);return 0;}
    if (argc == 3 && std::string(argv[1]) == "--service-check") {original(fs::absolute(argv[2]),true,true,true);return 0;}
    if (argc == 3 && std::string(argv[1]) == "--native-input") {original(fs::absolute(argv[2]),true,true);return 0;}
    if (argc == 3 && std::string(argv[1]) == "--read-cabinet") {original(fs::absolute(argv[2]),false);return 0;}
    if (argc == 3 && std::string(argv[1]) == "--record-display") {original(fs::absolute(argv[2]),true);return 0;}
    transport();
    Fixture f(fs::absolute(argv[0]).parent_path()/"original-launcher-test");
    if (argc == 2 && std::string(argv[1]) == "--init-batch") {initBatch(f);return 0;}
    testRecordPersistence(f);
    startup(f);
    std::cout << "PASS launcher TLS ownership, cabinet defaults, EA3 selection and game entry checks\n";
} catch (const std::exception &e) {std::cerr << e.what() << '\n';return 1;} }
