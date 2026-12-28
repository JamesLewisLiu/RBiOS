#include "PropertyWire.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsSynchronizationPools.hpp"
#include "rb/AvsThreadLocal.hpp"
#include "rb/Ea3Bootstrap.hpp"
#include "rb/OriginalLauncher.hpp"
#include "rb/OriginalPhotoService.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <thread>

namespace {
using namespace rb;
using Service = OriginalPhotoService;
void require(bool value,int line) {
    if (!value) throw Error("Photo service assertion at line "+std::to_string(line));
}
#define CHECK(x) require(bool(x),__LINE__)
struct Host {
    AvsDescriptors descriptors{128};
    AvsMutexes mutexes{descriptors,32};
    Host() {
        AvsThreadLocal::bind(reinterpret_cast<uintptr_t>(this));
        mutexes.registerCurrentThread(reinterpret_cast<uintptr_t>(this));
    }
    ~Host() {
        mutexes.unregisterCurrentThread();
        AvsThreadLocal::unbind(reinterpret_cast<uintptr_t>(this));
    }
};
Property field(std::string name,uint8_t type,Bytes value) {
    Property item;
    item.name = std::move(name);
    item.type = type;
    item.value = std::move(value);
    return item;
}
PropertyDocument fixture(bool enabled) {
    PropertyDocument doc;
    doc.root.name = "config";
    auto &u = doc.root.children.emplace_back();
    u.name = "uploader";
    u.children.push_back(field("enable",3,{uint8_t(enabled)}));
    return doc;
}
void exercise(const char *path,unsigned threads) {
    Host host;
    auto image = importAvsBootConfig();
    std::copy_n("posix=0",8,image.begin()+412);
    image[686] = image[1217] = 0;
    AvsArena main(0x900000),extra(0x400000);
    AvsFilesystemResources files(host.descriptors,host.mutexes,image,main);
    AvsBlockHeap heap(host.descriptors,host.mutexes,main.tail(),AvsBlockHeap::Kind::privateHeap);
    struct Trace final : AvsBlockHeap::Observer {
        std::array<uint32_t,6> requested{}, blocks{}, freed{};
        unsigned count = 0, releases = 0;
        void allocated(uint32_t block,uint32_t bytes) noexcept override {
            if (count < blocks.size()) { blocks[count]=block; requested[count]=bytes; }
            ++count;
        }
        void released(uint32_t block) noexcept override {
            if (releases < freed.size()) freed[releases]=block;
            ++releases;
        }
    } trace;
    AvsBlockHeap standard(host.descriptors,host.mutexes,extra.tail(),AvsBlockHeap::Kind::standardHeap,
                          path ? &trace : nullptr);
    AvsSynchronizationPools pools(host.descriptors,image);
    AvsThreadBootstrapPlan plan;
    plan.threadCount = plan.initialCount = threads;
    plan.minimumStack = 4096;
    plan.maximumStack = 131072;
    plan.workerStack = 65536;
    plan.affinityMask = 3;
    AvsNativeWorkerPool workers(plan,host.mutexes);
    AvsTasks tasks(host.descriptors,workers,plan);
    unsigned registrations = 0;
    std::atomic<bool> available{false};
    Service::Context context{host.descriptors,host.mutexes,pools.event(),tasks,heap,standard,
        [] { return fixture(true); },[&] { ++registrations; },[&] { return available.load(); }};
    auto checkClean = [&] {
        CHECK(!heap.usage().usedBytes && !standard.usage().usedBytes);
        CHECK(tasks.freeCount()==threads && !pools.event().statistics().active);
    };
    auto reject = [&] {
        bool rejected = false;
        try { Service service(context); }
        catch (const std::exception &) { rejected = true; }
        CHECK(rejected && tasks.freeCount()==threads && !pools.event().statistics().active);
    };
    if (path) {
        AvsAlarms alarms(host.descriptors,2,2);
        AvsNativeFilesystem fs(files,host.descriptors,host.mutexes,alarms,heap,path);
        CHECK(runAvsFilesystemBoot(image,fs)==0);
        AvsBootEnvironment env(heap,false);
        LauncherPlatform platform;
        platform.decodeXml = [](const Bytes &bytes) {
            std::string source;
            CHECK(std::cin >> source);
            CHECK(bytes==property_wire::unhex(source));
            return property_wire::document(false);
        };
        OriginalLauncher launcher(fs,env,platform,{});
        context.load = [&] { return launcher.readUploader(); };
        const auto before = heap.usage().usedBytes;
        Service service(context);
        auto state = service.state();
        CHECK(state.worker && state.waiting && !state.failed && registrations==1);
        for (auto byte : state.config) std::cout << unsigned(byte) << ' ';
        CHECK(trace.count==6 && trace.requested==state.requests);
        for (auto size : trace.requested) std::cout << size << ' ';
        std::cout << state.capacity << ' ' << state.format << '\n';
        service.stop();
        CHECK(trace.releases==6 && std::equal(trace.blocks.begin(),trace.blocks.end(),trace.freed.rbegin()));
        CHECK(tasks.freeCount()==threads && !pools.event().statistics().active);
        CHECK(heap.usage().usedBytes==before && !standard.usage().usedBytes);
        return;
    }
    if (threads==1) {
        reject(); // The transport owns the last task descriptor.
        checkClean();
        return;
    }
    const auto enabled = context.load;
    context.load = [] { return fixture(false); };
    {
        Service service(context);
        const auto s = service.state();
        CHECK(!s.enabled && !s.worker && s.rpcTask && s.statusMutex && !registrations);
        CHECK(!standard.usage().usedBytes && tasks.freeCount()==threads-1);
    }
    checkClean();
    context.load = []() -> std::optional<PropertyDocument> { return std::nullopt; };
    reject();
    checkClean();
    context.load = [] {
        auto doc = fixture(true);
        doc.root.children.front().children.push_back(field("nr_apply_files",5,{0,0}));
        return doc;
    };
    reject();
    checkClean();
    context.load = [] {
        auto doc = fixture(true);
        doc.root.children.front().children.push_back(field("sz_post_buf",7,{0xff,0xff,0xff,0xff}));
        return doc;
    };
    reject();
    checkClean();
    context.load = [] {
        auto doc = fixture(true);
        doc.root.children.front().children.front().type = 5;
        return doc;
    };
    reject();
    checkClean();
    context.load = enabled;
    size_t prefix = 0;
    for (auto request : {2097152,16384,64,2192,112,160}) {
        auto fill = standard.reserveStandard(int32_t(standard.geometry().payloadBytes-prefix));
        reject();
        CHECK(standard.usage().usedBytes==standard.geometry().payloadBytes-prefix);
        fill.reset();
        checkClean();
        prefix+=request;
    }
    CHECK(!registrations);
    const auto registry = context.registerModule;
    context.registerModule = [] { throw Error("Injected registration failure"); };
    reject();
    checkClean();
    context.registerModule = registry;
    const auto lookup = context.available;
    context.available = []() -> bool { throw Error("Injected lookup failure"); };
    reject();
    checkClean();
    context.available = lookup;
    for (int pass=0;pass<3;++pass) {
        available = false;
        Service service(context);
        const auto s = service.state();
        CHECK(s.rpcTask && s.capacity==0x200000 && s.format==Ea3PrimaryClient::format("SHIFT_JIS"));
        CHECK(s.enabled && s.waiting && !s.idle && !s.failed && s.polls);
        CHECK(s.statusMutex && s.mutex && s.event && s.worker && s.worker!=s.rpcTask);
        CHECK(s.requests == (std::array<uint32_t,6>{2097152,16384,64,2192,112,160}));
        CHECK(standard.usage().usedBytes == prefix && tasks.freeCount()==threads-2);
        if (pass==1) {
            available = true;
            const auto until = std::chrono::steady_clock::now()+std::chrono::seconds(3);
            while (!service.state().idle && std::chrono::steady_clock::now()<until)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            CHECK(service.state().idle && !service.state().waiting && !service.state().failed);
        }
        service.stop();
        service.stop();
        CHECK(!service.state().worker && !host.descriptors.lookup(s.worker));
        CHECK(!host.descriptors.lookup(s.rpcTask) && !host.descriptors.lookup(s.event));
        checkClean();
    }
}
} // namespace
int main(int argc,char **argv) {
    try {
        if (argc==3 && std::string(argv[1])=="--mounted") {
            exercise(argv[2],3);
            return 0;
        }
        CHECK(argc==1);
        exercise(nullptr,3);
        exercise(nullptr,1);
        std::cout << "PASS photo configuration, finite heaps, idle service, task failure and join\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
