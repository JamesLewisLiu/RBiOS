#include "rb/AvsNetworkBootstrap.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsThreadLocal.hpp"
#include <algorithm>
#include <cstring>
#include <iostream>
#include <stdexcept>

using namespace rb;
namespace {
void require(bool value, int line) {
    if (!value) throw std::runtime_error("AVS local network regression at line " + std::to_string(line));
}
#define CHECK(x) require(bool(x),__LINE__)
struct Thread {
    AvsDescriptors descriptors;
    AvsMutexes mutexes{descriptors,4};
    explicit Thread(uint32_t n = 64) : descriptors(n) {
        auto id = reinterpret_cast<uintptr_t>(this);
        AvsThreadLocal::bind(id);
        mutexes.registerCurrentThread(id);
    }
    ~Thread() {
        mutexes.unregisterCurrentThread();
        AvsThreadLocal::unbind(reinterpret_cast<uintptr_t>(this));
    }
};
void put(AvsBootConfigImage &image, size_t offset, uint16_t n) {
    image[offset] = uint8_t(n); image[offset+1] = uint8_t(n >> 8);
}
void exercise(unsigned count, unsigned expiry, unsigned flags, unsigned log, bool batch) {
    Thread owner;
    auto image = importAvsBootConfig();
    put(image,1994,uint16_t(count)); put(image,1992,uint16_t(expiry));
    image[1996] = uint8_t(log);
    for (size_t i = 0; i < 4; ++i) image[1997+i] = (flags & (1u << i)) ? 255 : 0;
    AvsArena arena(65536);
    AvsSynchronizationPools sync(owner.descriptors,image);
    AvsPrivateNetwork network(owner.descriptors,owner.mutexes,image,arena);
    const auto table = network.table();
    const std::vector<uint8_t> initial(table.data,table.data + table.size);
    const auto free = sync.conditionState().freeCount();
    uint32_t token = 0;
    {
        AvsNetworkBootstrap boot(owner.descriptors,sync,network,3);
        token = boot.conditionToken();
        CHECK(((token >> 17) & 63) == 5 && owner.descriptors.lookup(token));
        CHECK(sync.conditionState().freeCount() == free - 1);
        CHECK(network.sockets()->statistics().active == 0);
        const auto settings = boot.cacheSettings();
        CHECK(settings.logging == bool(log));
        CHECK(settings.capacity == std::min(count & 255u,16u));
        CHECK(settings.expiryUnits == std::max(1u,(expiry*1000 + 1023) / 1024));
        const auto entries = boot.freeCacheEntries();
        CHECK(entries.size() == settings.capacity);
        for (size_t i = 0; i < entries.size(); ++i) CHECK(entries[i] == i + 1);
        CHECK(boot.lookup(0)->socketBytes == 12 && boot.lookup(1)->sourceID == 1);
        CHECK(boot.lookup(0x102)->sourceID == 0 && boot.lookup(0x102)->socketBytes == 12);
        CHECK(boot.lookup(2).has_value() == bool(flags & 1));
        CHECK(boot.lookup(0x100).has_value() == bool(flags & 2));
        CHECK(boot.lookup(0x101).has_value() == bool(flags & 4));
        CHECK(boot.lookup(0x103).has_value() == bool(flags & 8));
        CHECK(!boot.lookup(0x200) && !boot.lookup(0x300));
        for (const auto &p : boot.protocols()) {
            const auto offset = *AvsNetworkBootstrap::slot(p.id)*28;
            int32_t references;
            std::memcpy(&references, table.data+offset+24,4);
            CHECK(references == 0);
        }
        if (batch) {
            std::cout << unsigned(settings.capacity) << ' ' << settings.expiryUnits << ' ' << settings.logging;
            for (auto index : entries) std::cout << ' ' << unsigned(index);
            for (const auto &p : boot.protocols())
                std::cout << ' ' << p.id << ':' << *AvsNetworkBootstrap::slot(p.id) << ':' << p.socketBytes;
            std::cout << '\n';
        }
        bool duplicate = false;
        try { AvsNetworkBootstrap second(owner.descriptors,sync,network,3); }
        catch (const std::runtime_error &) { duplicate = true; }
        CHECK(duplicate && sync.conditionState().freeCount() == free - 1 && boot.lookup(0));
    }
    CHECK(sync.conditionState().freeCount() == free && !owner.descriptors.lookup(token));
    CHECK(std::equal(initial.begin(),initial.end(),table.data));
    // A collision partway through registration rolls back only our own slots.
    auto *foreign = table.data + 28 + 24;
    std::memset(foreign,0,4);
    bool failed = false;
    try { AvsNetworkBootstrap partial(owner.descriptors,sync,network,3); }
    catch (const std::runtime_error &) { failed = true; }
    CHECK(failed && *foreign == 0 && table.data[24] == 255 && sync.conditionState().freeCount() == free);
}
void exhaustion() {
    for (unsigned available : {7,8}) {
        Thread owner(available);
        auto image = importAvsBootConfig(); put(image,114,1);
        AvsArena arena(8192);
        AvsSynchronizationPools sync(owner.descriptors,image);
        AvsPrivateNetwork network(owner.descriptors,owner.mutexes,image,arena);
        auto &pool = sync.conditionState();
        auto *slot = available == 8 ? pool.allocate() : nullptr;
        bool exhausted = false;
        try { AvsNetworkBootstrap boot(owner.descriptors,sync,network,1); }
        catch (const std::runtime_error &) { exhausted = true; }
        CHECK(exhausted);
        if (slot) pool.release(slot);
        CHECK(pool.freeCount() == 1);
        bool invalid = false;
        try { AvsNetworkBootstrap boot(owner.descriptors,sync,network,0); }
        catch (const std::invalid_argument &) { invalid = true; }
        CHECK(invalid && pool.freeCount() == 1);
    }
}
} // namespace
int main(int argc, char **argv) { try {
    if (argc > 1 && std::string(argv[1]) == "--network-batch") {
        unsigned capacity,expiry,flags,log;
        while (std::cin >> capacity >> expiry >> flags >> log) exercise(capacity,expiry,flags,log,true);
        return 0;
    }
    size_t slots = 0;
    for (uint32_t i = 0; i < 0x400; ++i) {
        auto slot = AvsNetworkBootstrap::slot(i);
        if (slot) CHECK(*slot == slots++);
    }
    CHECK(slots == 32 && !AvsNetworkBootstrap::slot(UINT32_MAX));
    for (unsigned i = 0; i < 16; ++i) exercise(i*53,i*4096,i,i%2,false);
    exercise(0xffff,0xffff,15,255,false);
    exercise(256,1,0,0,false);
    exhaustion();
    std::cout << "PASS AVS address cache, local protocol registration, collisions and condition lifetimes\n";
} catch (const std::exception &e) { std::cerr << e.what() << '\n'; return 1; } }
