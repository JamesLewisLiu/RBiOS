#include "rb/AvsBootClock.hpp"
#include "rb/AvsBootServices.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsPropertyPath.hpp"
#include "rb/AvsStandardServices.hpp"
#include "rb/AvsThreadLocal.hpp"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace rb;
namespace {
void check(bool test, int line) {
    if (!test) throw std::runtime_error("AVS service regression at line " + std::to_string(line));
}
#define REQUIRE(x) check(bool(x), __LINE__)
void put(AvsBootConfigImage &image, size_t offset, uint32_t value, size_t bytes = 2) {
    for (size_t i = 0; i < bytes; ++i) image[offset+i] = uint8_t(value >> (8*i));
}
struct Owner {
    AvsDescriptors descriptors{64};
    AvsMutexes mutexes{descriptors, 16};
    Owner() {
        const auto id = reinterpret_cast<uintptr_t>(this);
        AvsThreadLocal::bind(id);
        mutexes.registerCurrentThread(id);
    }
    ~Owner() {
        mutexes.unregisterCurrentThread();
        AvsThreadLocal::unbind(reinterpret_cast<uintptr_t>(this));
    }
};
void filesystem(Owner &host, const std::filesystem::path &base) {
    auto image = importAvsBootConfig();
    for (size_t i = 0; i < 4; ++i) put(image, 128 + i * 2, 1);
    put(image, 136, 0xffff);
    using Kind = AvsFilesystemResources::Kind;
    AvsArena arena(65536);
    std::unique_ptr<AvsMountedFile> open;
    uint32_t token = 0;
    REQUIRE(!std::filesystem::exists(base));
    std::filesystem::create_directory(base);
    struct Fixture {
        std::filesystem::path path;
        ~Fixture() { std::filesystem::remove(path / "test"); std::filesystem::remove(path); }
    } fixture{base};
    { std::ofstream file(base / "test", std::ios::binary); file << "hello"; }
    {
        AvsFilesystemResources fs(host.descriptors, host.mutexes, image, arena);
        auto &registry = fs.registry();
        REQUIRE(fs.linkLimit() == 65535 && registry.currentDirectory() == "/");
        REQUIRE(arena.used() == 208 + 736 + 64 + 64);
        for (auto kind : {Kind::filesystem, Kind::mount, Kind::table, Kind::file}) {
            auto &pool = fs.pool(kind);
            auto *p = static_cast<uint8_t *>(pool.allocate());
            REQUIRE(p && p >= arena.base() && p + pool.payloadSize() <= arena.base() + arena.used());
            REQUIRE(!pool.allocate());
            pool.release(p);
        }
        REQUIRE(registry.mountedCount() == 0);
        REQUIRE(registry.mount({"/",base.string(),"fs",""}) == int32_t(0x80070013u));
        registry.registerReadOnlyDefaultFilesystem();
        REQUIRE(registry.mount({"/",base.string(),"fs","posix=invalid"}) < 0);
        REQUIRE(fs.pool(Kind::mount).freeCount() == 1);
        REQUIRE(registry.mount({"/",base.string(),"fs",""}) > 0);
        REQUIRE(fs.pool(Kind::mount).freeCount() == 0);
        REQUIRE(registry.open("missing",open) < 0 && !open && fs.pool(Kind::file).freeCount() == 1);
        REQUIRE(registry.open("test",open) == 0 && fs.pool(Kind::file).freeCount() == 0);
        token = open->descriptor();
        REQUIRE(((token >> 17) & 63) == 12 && host.descriptors.lookup(token));
        std::unique_ptr<AvsMountedFile> another;
        REQUIRE(registry.open("test",another) == int32_t(0x8007000cu) && !another);
        char bytes[5];
        REQUIRE(open->read(bytes,5) == 5 && std::string(bytes,5) == "hello");
        REQUIRE(registry.unmount("/") == int32_t(0x80070010u));
        REQUIRE(host.descriptors.release(token) == 0 && !open->descriptor());
        REQUIRE(fs.pool(Kind::file).freeCount() == 1);
        open.reset();
        REQUIRE(registry.open("test",open) == 0);
        token = open->descriptor();
    }
    REQUIRE(!host.descriptors.lookup(token) && !open->descriptor());
    REQUIRE(open->close() == int32_t(0x80070009u));
    REQUIRE(host.mutexes.available() == 16);
    for (size_t bytes : {0u, 208u, 944u, 1008u, 1071u}) {
        AvsArena small(bytes);
        bool failed = false;
        try { AvsFilesystemResources fs(host.descriptors, host.mutexes, image, small); }
        catch (const std::exception &) { failed = true; }
        REQUIRE(failed && host.mutexes.available() == 16);
    }
    bool rejected = false;
    try { AvsResourcePool pool(host.descriptors, 16, 1, 8, arena.take(55)); }
    catch (const std::length_error &) { rejected = true; }
    REQUIRE(rejected);
}
void network(Owner &host) {
    auto image = importAvsBootConfig();
    for (uint32_t count : {0,1,2,64}) {
        AvsArena arena(8192);
        arena.take(4);
        put(image,1990,count);
        AvsPrivateNetwork net(host.descriptors, host.mutexes, image, arena);
        REQUIRE(std::equal(net.config().begin(), net.config().end(), image.begin() + 1988));
        REQUIRE(net.table().data == arena.base() + 16 && net.table().size == 896);
        for (size_t i = 0; i < net.table().size; ++i)
            REQUIRE(net.table().data[i] == (i % 28 >= 24 ? 255 : 0));
        REQUIRE(net.tableMutex() != net.socketMutex());
        REQUIRE(arena.used() == 16 + 896 + (count ? count * 32 + 48 : 0));
        if (count) {
            REQUIRE(net.sockets()->capacity() == count && net.sockets()->stride() == 32);
            REQUIRE(!(reinterpret_cast<uintptr_t>(net.sockets()->at(0)) & 15));
        } else REQUIRE(net.sockets() == nullptr);
    }
}
void heaps(Owner &host) {
    AvsArena arena(0x100000);
    arena.take(16);
    AvsBlockHeap heap(host.descriptors, host.mutexes, arena.tail(), AvsBlockHeap::Kind::privateHeap);
    REQUIRE(heap.geometry().blocks == (0x100000 - 16 - 60) / 72);
    auto *one = static_cast<uint8_t *>(heap.allocatePrivate(1));
    REQUIRE(one && !(reinterpret_cast<uintptr_t>(one) & 63));
    std::memset(one, 123, 64);
    auto *two = static_cast<uint8_t *>(heap.allocatePrivate(65));
    auto *three = static_cast<uint8_t *>(heap.allocatePrivate(1));
    REQUIRE(two == one + 64 && three == two + 128 && !heap.allocatePrivate(-1));
    REQUIRE(heap.release(two + 1) == int32_t(0x800b2484u));
    REQUIRE(heap.release(two + 64) == int32_t(0x800b2486u));
    REQUIRE(heap.release(two) == 0 && heap.release(one) == 0);
    REQUIRE(heap.release(one) == int32_t(0x800b2486u));
    REQUIRE(heap.allocatePrivate(129) == one && one[63] == 0);
    REQUIRE(heap.release(one) == 0 && heap.release(three) == 0);
    REQUIRE(heap.usage().usedBytes == 0 && heap.usage().peakBytes == 256);
    REQUIRE(heap.allocatePrivate(int32_t(heap.geometry().payloadBytes)) == one);
    REQUIRE(!heap.allocatePrivate(0) && heap.release(one) == 0);
    {
        AvsArena standardArena(0x2000);
        AvsBlockHeap standard(host.descriptors,host.mutexes,standardArena.tail(),AvsBlockHeap::Kind::standardHeap);
        auto first = standard.reserveStandard(17);
        auto last = standard.reserveStandard(16);
        REQUIRE(last.get() == first.get()+32 && standard.usage().usedBytes == 48);
        first.get()[0] = 42;
        auto *base = first.get();
        first.reset();
        auto reused = standard.reserveStandard(1);
        REQUIRE(reused.get() == base && !reused.get()[0] && standard.usage().usedBytes == 32);
        reused.reset();
        last.reset();
        REQUIRE(!standard.usage().usedBytes);
        auto all = standard.reserveStandard(int32_t(standard.geometry().payloadBytes));
        REQUIRE(all.get() == base);
    }
    bool failed = false;
    try { AvsStandardStreams broken(host.descriptors,heap,{stdin, nullptr, stderr}); }
    catch (const std::runtime_error &) { failed = true; }
    REQUIRE(failed && heap.usage().usedBytes == 0);
    {
        AvsStandardStreams streams(host.descriptors,heap);
        const auto first = AvsStandardStreams::firstToken;
        REQUIRE(streams.lookup(first)->mode == 1 && streams.lookup(first)->handle == stdin);
        REQUIRE(streams.lookup(first + 1)->mode == 2 && streams.lookup(first + 1)->handle == stdout);
        REQUIRE(streams.lookup(first + 2)->handle == stderr && !streams.lookup(first + 3));
        REQUIRE(heap.usage().usedBytes == 1088);
        for (const bool product : {true, false}) {
            AvsBootEnvironment env(heap,product);
            REQUIRE(heap.usage().usedBytes == 4416 && env.randomState() == 1103515245);
            const auto *avs = referAvsProperty(env.root(),"/env/avs2").node;
            REQUIRE(avs && avs->children.size() == 5);
            REQUIRE(avs->child("version")->string() == "2.15.8");
            REQUIRE(avs->child("product_mode")->string() == (product ? "1" : "0"));
        }
        REQUIRE(host.descriptors.release(first + 2) == 0 && !streams.lookup(first + 2));
        REQUIRE(heap.usage().usedBytes == 768);
    }
    REQUIRE(heap.usage().usedBytes == 0);
}
void clocks(Owner &host) {
    auto image = importAvsBootConfig();
    uint64_t wall = 1000000, now = 123;
    AvsAlarms alarms(host.descriptors,1,1,[&] { return uint32_t(now); });
    AvsBootClock::Sources sources{[&] { return wall; },[&] { return now; },28800};
    put(image,2264,uint32_t(-1),4); put(image,2268,uint32_t(-33),4);
    for (int32_t gmt : {-86400, -86399, 0, 86399, 86400, INT32_MAX}) {
        // The prior dispatch retires a queued alarm at the next cleanup pass.
        REQUIRE(alarms.poll() == 0);
        put(image,2260,uint32_t(gmt),4);
        AvsBootClock clock(host.descriptors,host.mutexes,alarms,image,sources);
        REQUIRE(clock.settings().gmtOffset == (gmt < -86399 || gmt > 86399 ? 28800 : gmt));
        REQUIRE(clock.settings().configFile == "/dev/nvram/clock.xml");
        REQUIRE(clock.settings().localOffset == -1 && clock.settings().debugMilliseconds == -33000);
        REQUIRE(alarms.state().records[0].period == 60000);
        REQUIRE(clock.rawMilliseconds(0) == wall && clock.rawMilliseconds(6) == now);
        now += 60000; wall += 60005;
        REQUIRE(alarms.poll() == 1 && clock.rawMilliseconds(1) == wall);
        now += 60000; wall += 59995;
        REQUIRE(alarms.poll() == 1 && clock.rawMilliseconds(3) == wall + 5);
        REQUIRE(clock.rawMilliseconds(4) == wall && clock.rawMilliseconds(5) == wall + 5);
    }
    REQUIRE(alarms.poll() == 0 && alarms.state().used == 0);
    std::fill_n(image.begin()+2272,256,'x');
    bool failed = false;
    try { AvsBootClock invalid(host.descriptors,host.mutexes,alarms,image,sources); }
    catch (const std::invalid_argument &) { failed = true; }
    REQUIRE(failed && alarms.state().used == 0);
}
} // namespace
int main(int, char **argv) { try {
    Owner owner;
    filesystem(owner, std::filesystem::absolute(argv[0]).parent_path()/"avs-boot-services-fixture");
    network(owner);
    clocks(owner);
    heaps(owner);
    REQUIRE(owner.mutexes.available() == 16);
    std::cout << "PASS AVS filesystem leases, private records, finite heaps, environment and clocks\n";
} catch (const std::exception &e) { std::cerr << e.what() << '\n'; return 1; } }
