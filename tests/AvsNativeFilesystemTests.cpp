#include "rb/AvsNativeFilesystem.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsNativeRuntime.hpp"
#include "rb/AvsThreadLocal.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>

using namespace rb;
namespace fs = std::filesystem;
namespace {
void require(bool condition, int line) {
    if (!condition) throw std::runtime_error("AVS native filesystem regression at line " + std::to_string(line));
}
#define CHECK(x) require(bool(x), __LINE__)
using Runtime = AvsNativeRuntime;
using Stage = Runtime::Stage;
using Kind = AvsFilesystemResources::Kind;
void put(AvsBootConfigImage &image, size_t offset, uint32_t value, size_t bytes = 2) {
    for (size_t i = 0; i < bytes; ++i) image[offset+i] = uint8_t(value >> (8*i));
}
void text(AvsBootConfigImage &image, size_t offset, const std::string &value) {
    std::copy_n(value.c_str(),value.size()+1,image.begin()+offset);
}
auto cabinet() {
    auto image = importAvsBootConfig();
    text(image,412,"posix=0"); text(image,669,"fs");
    text(image,686,"./dev/nvram"); text(image,1217,"./dev/raw");
    put(image,68,2048); put(image,104,50); put(image,106,250); put(image,112,50);
    put(image,130,500); put(image,134,256); put(image,1988,20); put(image,1990,64);
    image[1997] = 1;
    return image;
}
struct Thread {
    AvsDescriptors descriptors{64};
    AvsMutexes mutexes{descriptors,16};
    AvsArena arena{0x180000};
    Thread() {
        auto id = reinterpret_cast<uintptr_t>(this);
        AvsThreadLocal::bind(id);
        mutexes.registerCurrentThread(id);
    }
    ~Thread() {
        mutexes.unregisterCurrentThread();
        AvsThreadLocal::unbind(reinterpret_cast<uintptr_t>(this));
    }
};
struct Fixture {
    fs::path base, root, backups, clock;
    explicit Fixture(fs::path base) : base(base), root(base / "root"), backups(base / "backups"),
                                     clock(root / "dev/nvram/clock.xml") {
        CHECK(fs::create_directory(base));
        fs::create_directories(root / "dev/nvram");
        fs::create_directories(root / "dev/raw");
        fs::create_directories(root / "dev/vfs/drive_e");
        std::ofstream(root / "dev/raw/probe",std::ios::binary) << "raw";
    }
    ~Fixture() {
        std::error_code ec;
        for (auto name : {"root/prop/net.xml","root/prop","root/dev/raw/probe","root/dev/raw/link","root/dev/nvram/clock.xml",
                          "root/dev/vfs/drive_e","root/dev/vfs","root/dev/nvram","root/dev/raw",
                          "root/dev","root","backups/dev/nvram","backups/dev","backups"}) fs::remove(base / name,ec);
        fs::remove(base,ec);
    }
};
Runtime::Report launch(const fs::path &root, const fs::path &backups, const AvsBootConfigImage &image,
                       Runtime::BeforeStage before = {}, std::optional<Property> sntp = {}, std::optional<Property> log = {}) {
    Runtime runtime;
    Runtime::Context context{AvsArena(0x1000000),AvsArena(0x1000000),28800,root.string(),backups.string()};
    context.sntp = std::move(sntp);
    context.log = std::move(log);
    auto result = runtime.start(image,3,std::move(context),std::move(before));
    runtime.stop();
    CHECK(!runtime.report().handles.clockAlarm && !runtime.report().threadPrefixReady);
    return result;
}
void registration(const Fixture &fixture) {
    Thread t;
    auto image = cabinet();
    AvsFilesystemResources resources(t.descriptors,t.mutexes,image,t.arena);
    AvsBlockHeap heap(t.descriptors,t.mutexes,t.arena.tail(),AvsBlockHeap::Kind::privateHeap);
    AvsAlarms alarms(t.descriptors,2,2);
    std::unique_ptr<AvsMountedFile> lease;
    for (int i = 0; i < 3; ++i) {
        AvsNativeFilesystem backend(resources,t.descriptors,t.mutexes,alarms,heap,fixture.root);
        CHECK(backend.createFilesystem({"fs",0x10029510}) == 0);
        CHECK(backend.addFilesystem(42) == int32_t(0x80070016u));
        CHECK(runAvsFilesystemBoot(image,backend) == 0);
        CHECK(backend.registeredCount() == 6 && backend.registry().mountedCount() == 3);
        CHECK(backend.registerNetsci({}) == int32_t(0x80070006u));
        CHECK(!backend.descriptor("netsci"));
        const auto device = backend.registerNetsci(AvsNativeFilesystem::CabinetAddress{1,2,3,4,5,6});
        CHECK(device > 0 && backend.registeredCount() == 7);
        CHECK(t.descriptors.release(uint32_t(device)) == 0 && backend.registeredCount() == 6);
        CHECK(resources.pool(Kind::filesystem).statistics().active == 6);
        CHECK(resources.pool(Kind::mount).statistics().active == 3);
        CHECK(alarms.state().used == 1 && alarms.state().queue.empty());
        CHECK(heap.usage().usedBytes == 256);
        for (const auto &type : avsFilesystemTypes()) {
            const auto token = backend.descriptor(type.name == "default" ? "fs" : type.name);
            CHECK(((token >> 17) & 63) == 9 && t.descriptors.lookup(token));
            CHECK(backend.addFilesystem(backend.createFilesystem(type)) == int32_t(0x80070011u));
        }
        CHECK(backend.mount({"/x","../escape","fs",""}) < 0);
        CHECK(backend.mount({"/x","C:/escape","fs",""}) < 0);
        CHECK(backend.mount({"/x",".","nvram",""}) == int32_t(0x8007005fu));
        const auto ram=backend.createFilesystem({"ramfs",0x10027ff0});
        CHECK(ram && !backend.createFilesystem({"ramfs",0x10029510}));
        CHECK(backend.addFilesystem(ram)>0 && backend.descriptor("ramfs"));
        CHECK(backend.addFilesystem(ram)==int32_t(0x80070011u));
        CHECK(backend.mount({"/cache",".","ramfs",""})==int32_t(0x8007005fu));
        CHECK(backend.mount({"/e_drive","e:/","fs","posix=0"}) > 0);
        std::string path;
        CHECK(backend.registry().convertPath("/e_drive/foo",path) == 0);
        CHECK(fs::path(path) == fs::canonical(fixture.root) / "dev/vfs/drive_e/foo");
        std::error_code ec;
        fs::create_symlink(fixture.base / "outside",fixture.root / "dev/raw/link",ec);
        if (!ec) {
            CHECK(backend.registry().convertPath("/dev/raw/link",path) < 0);
            fs::remove(fixture.root / "dev/raw/link");
        }
        lease.reset();
        CHECK(backend.registry().open("/dev/raw/probe",lease) == 0);
        char buffer[3];
        CHECK(lease->read(buffer,3) == 3 && std::string(buffer,3) == "raw");
        CHECK(heap.usage().usedBytes == 640);
        CHECK(backend.registry().unmount("/dev/raw") == int32_t(0x80070010u));
        // Drop the boot owner with an outstanding reader and mount leases.
    }
    CHECK(!lease->descriptor() && heap.usage().usedBytes == 0 && !alarms.state().used);
    CHECK(resources.pool(Kind::filesystem).freeCount() == 8);
    CHECK(resources.pool(Kind::file).freeCount() == 256 && resources.pool(Kind::mount).freeCount() == 500);
    CHECK(t.mutexes.available() == 14);
}
void runtimeChecks(const Fixture &f) {
    CHECK(fs::remove(f.root / "dev/nvram"));
    auto image = cabinet();
    auto result = launch(f.root,{},image);
    CHECK(result.failed && result.stage == Stage::clockFile && !fs::exists(f.clock));
    CHECK(!fs::exists(f.clock.parent_path()));
    put(image,2260,uint32_t(-18000),4);
    result = launch(f.root,f.backups,image);
    CHECK(!result.failed && result.bootComplete() && result.status == Runtime::Status::booted);
    CHECK(result.stage == Stage::launcher && result.clockCreated && !result.clockRestored);
    CHECK(result.registeredFilesystems == 6 && result.mountedFilesystems == 3);
    CHECK(result.netsciRegistration == int32_t(0x80070006u));
    CHECK(result.handles.loggerTask && result.handles.loggerAlarm && result.descriptorGroup == 1);
    CHECK(result.bootLog.find("cannot add netsci") != std::string::npos);
    CHECK(result.bootLog.find("boot: finish") != std::string::npos);
    CHECK(result.registeredProtocols == 5 && result.addressCacheCapacity == 8);
    CHECK(result.sntpWaiting && !result.sntpBackup && result.sntpServerAttempts == 2);
    CHECK(((result.handles.sntpSocket >> 17) & 63) == 15 && ((result.handles.sntpTask >> 17) & 63) == 2);
    CHECK(result.handles.sntpMutex && result.handles.sntpWriteMutex);
    CHECK(((result.handles.cacheCondition >> 17) & 63) == 5);
    CHECK(result.gmtOffset == -18000 && result.localOffset == 0 && result.cabinetHeapBytes == 4672 && result.sntpHeapBytes == 5632);
    const auto bytes = readFile(f.clock.string());
    CHECK(bytes.size() == 60 && bytes[0] == 0xa0 && bytes[1] == 0x42 && bytes[2] == 0);
    const auto decoded = PropertyDocument::decode(bytes);
    CHECK(decoded.root.child("clock")->child("gmt_offset")->integers().front() == -18000);
    image = cabinet();
    result = launch(f.root,{},image);
    CHECK(!result.failed && result.clockRestored && !result.clockCreated && result.gmtOffset == -18000);
    CHECK(readFile(f.clock.string()) == bytes && !fs::exists(f.backups / "dev/nvram/clock.xml"));
    for (auto stage : {Stage::mounts,Stage::clockFile,Stage::network,Stage::sntp,Stage::netsci,Stage::logger,Stage::finish,Stage::launcher}) {
        result = launch(f.root,{},image,[=](Stage current) {
            if (stage == current) throw std::runtime_error("Interrupted");
        });
        CHECK(result.failed && result.stage == stage && !result.handles.filesystemMutex);
    }
    for (auto offset : {128,130,116,106}) {
        auto bad = image;
        put(bad,offset,offset == 128 ? 5 : offset == 130 ? 2 : offset == 116 ? 1 : 7);
        result = launch(f.root,{},bad);
        CHECK(result.failed && result.stage == Stage::mounts);
    }
    auto limited = image;
    put(limited,1990,0);
    result = launch(f.root,{},limited);
    CHECK(result.failed && result.stage == Stage::sntp && !result.sntpWaiting && !result.handles.sntpTask);
    for (uint16_t n : {8,9}) {
        limited = image; put(limited,106,n);
        result = launch(f.root,{},limited);
        CHECK(result.failed && result.stage == Stage::sntp && !result.handles.sntpSocket);
    }
    auto disabled = image; disabled[1] = 0;
    result = launch(f.root,{},disabled);
    CHECK(!result.failed && result.stage == Stage::launcher && result.sntpWaiting && result.bootComplete() && !result.netsciRegistration);
    limited = image; put(limited,114,2);
    result = launch(f.root,{},limited);
    CHECK(result.failed && result.stage == Stage::logger && !result.bootComplete());
    limited = image; put(limited,116,2);
    result = launch(f.root,{},limited);
    CHECK(result.failed && result.stage == Stage::logger && !result.bootComplete());
    limited = image; put(limited,104,1); put(limited,88,1);
    result = launch(f.root,{},limited);
    CHECK(result.failed && result.stage == Stage::logger && !result.bootComplete());
    auto external = image;
    text(external,2002,"/prop/net.xml");
    result = launch(f.root,{},external);
    CHECK(!result.failed && result.stage == Stage::launcher && result.handles.cacheCondition);
    CHECK(result.registeredProtocols == 5 && result.sntpWaiting && result.bootComplete());
    PropertyDocument networkConfig;
    networkConfig.root.name = "sntp";
    networkConfig.root.children.push_back(Property{"ea_on",52,false,{0}, {}, {}});
    auto &servers = networkConfig.root.children.emplace_back();
    servers.name = "servers";
    auto &address = servers.children.emplace_back();
    address.name = "addr"; address.type = 11; address.value = {'n','t','p','.','l','o','c','a','l',0};
    const auto networkBytes = networkConfig.encode();
    fs::create_directories(f.root / "prop");
    {
        std::ofstream file(f.root / "prop/net.xml", std::ios::binary);
        file.write(reinterpret_cast<const char *>(networkBytes.data()), std::streamsize(networkBytes.size()));
        CHECK(file.good());
    }
    result = launch(f.root,{},external);
    CHECK(!result.failed && result.stage == Stage::launcher && result.sntpServerAttempts == 0);
    { std::ofstream file(f.root / "prop/net.xml", std::ios::binary | std::ios::trunc); file << "bad"; }
    result = launch(f.root,{},external);
    CHECK(result.failed && result.stage == Stage::network && !result.handles.cacheCondition);
    for (auto offset : {155,669,686,1731}) {
        auto bad = image;
        text(bad,offset,offset == 155 ? "" : offset == 669 ? "imagefs" : offset == 686 ? "../x" : "/opt/mount.xml");
        result = launch(f.root,{},bad);
        CHECK(result.failed && result.stage == Stage::mounts);
    }
    { std::ofstream(f.clock,std::ios::binary) << "bad"; }
    result = launch(f.root,f.backups,image);
    CHECK(result.failed && result.stage == Stage::clockFile && readFile(f.clock.string()) == Bytes({'b','a','d'}));
    fs::remove(f.clock);
    text(image,2272,"/dev/raw/other.xml");
    result = launch(f.root,f.backups,image);
    CHECK(result.failed && !fs::exists(f.root / "dev/raw/other.xml"));
}
} // namespace
int main(int argc, char **argv) { try {
    if (argc == 3 && (std::string(argv[1]) == "--read-cabinet" || std::string(argv[1]) == "--read-image")) {
        // No backup destination: this validation path cannot write a clock file.
        auto image = cabinet();
        if (std::string(argv[1]) == "--read-image") {
            std::string hex;
            CHECK(std::cin >> hex);
            CHECK(hex.size() == image.size() * 2 && hex.find_first_not_of("0123456789abcdef") == std::string::npos);
            for (size_t i = 0; i < image.size(); ++i)
                image[i] = uint8_t(std::stoul(hex.substr(2*i,2),nullptr,16));
            applyAvsProductMode(image,image[0] != 0);
        }
        std::optional<Property> sntp, log;
        if (std::string(argv[1]) == "--read-image") {
            std::string key, hex;
            unsigned type;
            while (std::cin >> key >> type >> hex) {
                const bool isLog = key.rfind("log/",0) == 0;
                if (isLog) {
                    if (!log) log.emplace().name = "log";
                    key.erase(0,4);
                } else if (!sntp) {
                    sntp.emplace().name = "sntp";
                    sntp->children.emplace_back().name = "servers";
                }
                auto &parent = isLog ? *log : key == "addr" ? sntp->children.front() : *sntp;
                auto &field = parent.children.emplace_back();
                field.name = key;
                field.type = uint8_t(type);
                CHECK(!(hex.size() % 2) && hex.find_first_not_of("0123456789abcdef") == std::string::npos);
                for (size_t i = 0; i < hex.size(); i += 2)
                    field.value.push_back(uint8_t(std::stoul(hex.substr(i,2),nullptr,16)));
            }
        }
        const auto result = launch(fs::absolute(argv[2]),{},image,{},std::move(sntp),std::move(log));
        for (const auto &line : result.trace) std::cout << line << '\n';
        std::cout << Runtime::address(result.stage) << ": " << result.message << '\n';
        CHECK(!result.failed && result.clockRestored && result.stage == Stage::launcher && result.bootComplete());
        return 0;
    }
    Fixture fixture(fs::absolute(argv[0]).parent_path()/"avs-native-filesystem-test");
    if (argc == 2 && std::string(argv[1]) == "--clock-batch") {
        int32_t gmt,local;
        unsigned devices;
        while (std::cin >> gmt >> local >> devices) {
            auto image = cabinet();
            if (!(devices & 2)) image[686] = 0;
            if (!(devices & 4)) image[1217] = 0;
            put(image,2260,uint32_t(gmt),4); put(image,2264,uint32_t(local),4);
            auto saved = launch(fixture.root,fixture.backups,image);
            CHECK(saved.stage == Stage::launcher && saved.clockCreated);
            const auto data = readFile(fixture.clock.string());
            auto loaded = launch(fixture.root,{},cabinet());
            CHECK(loaded.clockRestored && loaded.stage == Stage::launcher);
            std::cout << saved.registeredFilesystems << ' ' << saved.mountedFilesystems << ' '
                      << saved.cabinetHeapBytes << ' ' << loaded.gmtOffset << ' ' << loaded.localOffset << ' ';
            const char digits[] = "0123456789abcdef";
            for (auto c : data) std::cout << digits[c >> 4] << digits[c & 15];
            std::cout << ' ' << saved.netsciRegistration << ' ' << saved.privateUsedBytes - saved.sntpHeapBytes
                      << ' ' << saved.descriptorGroup << ' ' << saved.bootComplete() << '\n';
            fs::remove(fixture.clock);
        }
        return 0;
    }
    registration(fixture);
    runtimeChecks(fixture);
    std::cout << "PASS native AVS factories, scoped filesystem boot, clock reload and failure unwinding\n";
} catch (const std::exception &e) { std::cerr << e.what() << '\n'; return 1; } }
