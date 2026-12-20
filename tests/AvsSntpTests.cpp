#include "rb/AvsSntp.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsThreadLocal.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
using namespace rb;
namespace fs = std::filesystem;
namespace {
void require(bool ok, int line) {
    if (!ok) throw std::runtime_error("AVS SNTP regression at line " + std::to_string(line));
}
#define CHECK(x) require(bool(x), __LINE__)
Property field(std::string name, uint8_t type = 1, uint64_t value = 0) {
    Property p;
    p.name = std::move(name);
    p.type = type;
    for (int n = type == 8 ? 8 : type == 7 ? 4 : type == 52 ? 1 : 0; n > 0; --n)
        p.value.push_back(uint8_t(value >> ((n-1)*8)));
    return p;
}
Property hosts(std::initializer_list<std::string> names) {
    Property node = field("sntp"), list = field("servers");
    for (const auto &name : names) {
        list.children.push_back(field("addr",11));
        auto &address = list.children.back();
        address.value.assign(name.begin(),name.end());
        address.value.push_back(0);
    }
    node.children.push_back(std::move(list));
    return node;
}
void settings() {
    auto c = AvsSntpSettings::read(nullptr);
    CHECK(c.eaOn && c.adjust && c.attempts == 2 && c.servers.empty());
    CHECK(c.receive == 1000 && c.interval == 3600000 && c.retry1 == 180000 && c.retry2 == 5000);
    auto p = hosts({"a", "b", "c", "d", "e"});
    p.children[0].children.insert(p.children[0].children.begin()+1,field("ignored"));
    p.children.push_back(field("adjust",52,0));
    p.children.push_back(field("recv_timeout",7,UINT32_MAX));
    p.children.push_back(field("retry_interval1",7,0));
    p.children.push_back(field("retry_interval2",6));
    c = AvsSntpSettings::read(&p,[](std::string_view name) -> std::optional<uint32_t> {
        if (name == "b") return std::nullopt;
        return uint32_t(name.at(0));
    });
    CHECK(c.attempts == 4 && c.servers == std::vector<uint32_t>({'a','c','d'}));
    CHECK(!c.adjust && c.receive == 1000ull*UINT32_MAX && c.retry1 == 0 && c.retry2 == 5000);
    c = AvsSntpSettings::read(&p);
    CHECK(c.attempts == 7 && c.servers.empty());
    p.children.push_back(field("ea_on",52,0));
    c = AvsSntpSettings::read(&p);
    CHECK(!c.eaOn && c.attempts == 0);
    auto invalid = hosts({std::string(80,'a')});
    bool rejected = false;
    try { AvsSntpSettings::read(&invalid); } catch (const Error &) { rejected = true; }
    CHECK(rejected);
    AvsSntpTimeline t{100,1000,900};
    CHECK(t.sample(130,true) == 940 && t.sample(130,false) == 1030 && t.sample(400,true) == 1300);
    t.adjusted = 1100;
    CHECK(t.sample(130,true) == 1120 && t.sample(400,true) == 1300);
}
struct Owner {
    AvsDescriptors descriptors{96};
    AvsMutexes mutexes{descriptors,32};
    Owner() {
        const auto id = reinterpret_cast<uintptr_t>(this);
        AvsThreadLocal::bind(id); mutexes.registerCurrentThread(id);
    }
    ~Owner() {
        mutexes.unregisterCurrentThread(); AvsThreadLocal::unbind(reinterpret_cast<uintptr_t>(this));
    }
};
struct Fixture {
    fs::path dir;
    explicit Fixture(fs::path root) : dir(std::move(root)) { CHECK(fs::create_directory(dir)); }
    ~Fixture() { std::error_code ec; fs::remove(dir/"sntp.xml",ec);fs::remove(dir,ec); }
    void write(const Bytes &data) {
        std::ofstream out(dir/"sntp.xml",std::ios::binary);
        out.write(reinterpret_cast<const char *>(data.data()),std::streamsize(data.size()));
        CHECK(out.good());
    }
};
void service(Fixture &fixture) {
    Owner owner;
    auto image = importAvsBootConfig();
    image[88] = 1;
    image[2268] = 2;
    auto &d = owner.descriptors;
    auto &m = owner.mutexes;
    const auto plan = planAvsThreadBootstrap(image,3);
    AvsNativeWorkerPool workers(plan,m);
    AvsTasks tasks(d,workers,plan);
    AvsSynchronizationPools sync(d,image);
    AvsArena arena(0x200000);
    AvsPrivateNetwork network(d,m,image,arena);
    AvsNetworkBootstrap protocols(d,sync,network,plan.semaphoreLimit);
    AvsFilesystemResources files(d,m,image,arena);
    auto &registry = files.registry();
    registry.registerReadOnlyDefaultFilesystem();
    CHECK(registry.mount({"/dev/nvram",fixture.dir.string(),"fs","posix=0"}) > 0);
    AvsBlockHeap heap(d,m,arena.tail(),AvsBlockHeap::Kind::privateHeap);
    {
        auto a = heap.reservePrivate(64);
        auto b = heap.reservePrivate(872,AvsBlockHeap::End::high);
        auto c = heap.reservePrivate(1,AvsBlockHeap::End::high);
        CHECK(b.get() == a.get() + heap.geometry().payloadBytes - 896 && c.get()+64 == b.get());
        b.reset();
        auto e = heap.reservePrivate(600,AvsBlockHeap::End::high);
        CHECK(e.get() == a.get() + heap.geometry().payloadBytes - 640);
        a.reset();c.reset();e.reset();
        auto all = heap.reservePrivate(int32_t(heap.geometry().payloadBytes),AvsBlockHeap::End::high);
        CHECK(!heap.allocatePrivate(1));
    }
    AvsAlarms alarms(d,2,2);
    uint64_t wall = 1000000, tick = 50;
    AvsBootClock clock(d,m,alarms,image,{[&] {return wall;},[&] {return tick;},0});
    const auto mutexCount = m.available();
    const auto taskCount = tasks.freeCount();
    const auto socketCount = network.sockets()->freeCount();
    PropertyDocument doc;
    doc.root = field("sntp");
    auto &diff = doc.root.children.emplace_back(field("diff"));
    diff.children = {field("adj_rtc",8,99),field("ntp_rtc",8,uint64_t(-345))};
    auto node = hosts({"unresolved.invalid"});
    for (int i = 0; i < 6; ++i) {
        if (i == 1) fixture.write(doc.encode());
        if (i == 2) fixture.write({1,2,3});
        if (i == 3) { diff.children.pop_back(); fixture.write(doc.encode()); }
        if (i == 4) fixture.write(Bytes(873));
        if (i == 5) node.children.push_back(field("recv_timeout",7,601));
        AvsSntp::State s;
        {
            AvsSntp service(&node,d,m,heap,network,protocols,registry,clock,tasks);
            s = service.state();
            CHECK(s.waiting && s.restored == (i == 1) && s.config.attempts == 3);
            CHECK(!s.serviceAddress && !s.servicePort);
            service.publishService(0x0100007fu,0);
            CHECK(service.state().servicePort==123 && service.state().serviceAddress==0x0100007fu);
            service.publishService(0x0100007fu,1900);
            CHECK(service.state().servicePort==1900 && service.state().waiting);
            CHECK(s.timeoutsApplied == (i != 5));
            CHECK(s.adjustedDifference == (i == 1 ? 99 : 0) && s.networkDifference == (i == 1 ? -345 : 0));
            CHECK(d.lookup(s.task) && d.lookup(s.socket) && ((s.socket >> 17) & 63) == 15);
            CHECK(m.available()+2 == mutexCount && tasks.freeCount()+1 == taskCount);
            CHECK(network.sockets()->freeCount()+1 == socketCount && heap.usage().usedBytes == 960);
            CHECK(network.table().data[28 + 24] == 1);
            tick += 17;
            const uint64_t expected = wall + tick - 50 + 2000 - (i == 1 ? 345 : 0);
            CHECK(clock.milliseconds(1) == expected && clock.milliseconds(3) == expected);
            CHECK(clock.milliseconds(6) == tick && clock.milliseconds(5) == wall + tick - 50);
        }
        CHECK(!d.lookup(s.task) && !d.lookup(s.socket) && !d.lookup(s.mutex) && !d.lookup(s.writeMutex));
        CHECK(!network.table().data[28 + 24] && network.sockets()->freeCount() == socketCount);
        CHECK(tasks.freeCount() == taskCount && m.available() == mutexCount && !heap.usage().usedBytes);
        CHECK(clock.milliseconds(1) == wall + tick - 50 + 2000 && clock.milliseconds(7) == 0);
    }
}
void batch() {
    char op;
    while (std::cin >> op) {
        if (op == 'T') {
            AvsSntpTimeline t; uint64_t tick;
            std::cin >> t.baseTick >> t.target >> t.adjusted >> tick;
            std::cout << t.sample(tick,true) << ' ' << t.sample(tick,false) << '\n';
        } else if (op == 'C') {
            int ea,adjust; unsigned hits,count; int64_t times[4];
            std::cin >> ea >> adjust >> hits >> count;
            auto n = hosts({});
            for (unsigned i=0;i<count;++i) {
                auto p = field("addr",11); p.value = {uint8_t('a'+i),0};
                n.children.front().children.push_back(p);
            }
            if (ea >= 0) n.children.push_back(field("ea_on",52,ea));
            if (adjust >= 0) n.children.push_back(field("adjust",52,adjust));
            const char *keys[] = {"recv_timeout","retry_interval1","retry_interval2","interval"};
            for (int i = 0; i < 4; ++i) {
                std::cin >> times[i];
                if (times[i] >= 0) n.children.push_back(field(keys[i],7,times[i]));
            }
            unsigned attempts = 0;
            const auto c = AvsSntpSettings::read(&n,[&](std::string_view name) -> std::optional<uint32_t> {
                const auto id = name.size() == 1 ? name[0]-'a'+1 : name == "ntp.nict.jp" ? 102 : 101;
                if (!(hits & (1u << attempts++))) return std::nullopt;
                return id;
            });
            std::cout << c.eaOn << ' ' << c.adjust << ' ' << c.receive << ' ' << c.retry1 << ' '
                      << c.retry2 << ' ' << c.interval << ' ' << c.attempts << ' ' << c.servers.size();
            for (auto id : c.servers) std::cout << ' ' << id;
            std::cout << '\n';
        } else throw std::runtime_error("Unknown SNTP comparison operation");
    }
}
} // namespace
int main(int argc,char **argv) { try {
    if (argc == 2 && std::string(argv[1]) == "--batch") { batch(); return 0; }
    settings();
    Fixture fixture(fs::absolute(argv[0]).parent_path()/"avs-sntp-fixture");
    service(fixture);
    std::cout << "PASS offline SNTP task, socket/heap ownership, clock bindings and backup restoration\n";
} catch (const std::exception &e) { std::cerr << e.what() << '\n'; return 1; } }
