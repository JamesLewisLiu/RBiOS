#include "rb/AvsThreadLocal.hpp"
#include "rb/Ea3SecondaryClients.hpp"
#include <cstring>
#include <iostream>
#include <sstream>

namespace {
using namespace rb;
using Clients = Ea3SecondaryClients;
void check(bool ok, int n) {
    if (!ok)
        throw std::logic_error("EA3 secondary assertion failed at line " + std::to_string(n));
}
#define CHECK(x) check(bool(x), __LINE__)
struct Owner {
    AvsDescriptors d{160};
    AvsMutexes m{d, 32};
    Owner() {
        auto id = reinterpret_cast<uintptr_t>(this);
        AvsThreadLocal::bind(id);
        m.registerCurrentThread(id);
    }
    ~Owner() {
        m.unregisterCurrentThread();
        AvsThreadLocal::unbind(reinterpret_cast<uintptr_t>(this));
    }
};
struct Trace final : AvsBlockHeap::Observer {
    struct Change {
        uint32_t index, bytes;
        size_t mutexes;
        bool acquired;
    };
    AvsMutexes &m;
    std::array<Change, 1024> entries{};
    size_t count = 0;
    explicit Trace(AvsMutexes &m) : m(m) {}
    void allocated(uint32_t index, uint32_t bytes) noexcept override {
        if (count < entries.size())
            entries[count++] = {index, bytes, m.available(), true};
    }
    void released(uint32_t index) noexcept override {
        if (count < entries.size())
            entries[count++] = {index, 0, m.available(), false};
    }
    std::string summary(size_t free) const {
        std::ostringstream out;
        uint32_t previous = UINT32_MAX;
        for (size_t i = 0; i < count; ++i) {
            const auto &change = entries[i];
            if (change.mutexes < free)
                out << " lock";
            if (change.mutexes > free)
                out << " unlock";
            free = change.mutexes;
            if (change.acquired) {
                CHECK(change.index < previous);
                previous = change.index;
                out << ' ' << change.bytes;
            } else {
                size_t j = 0;
                while (j < i && entries[j].index != change.index)
                    ++j;
                CHECK(j < i && entries[j].acquired);
                out << ' ' << -int64_t(entries[j].bytes);
            }
        }
        return out.str();
    }
};
struct Fixture : Owner {
    AvsThreadBootstrapPlan plan = [] {
        auto cfg = importAvsBootConfig();
        cfg[88] = 2;
        return planAvsThreadBootstrap(cfg, 3);
    }();
    AvsNativeWorkerPool workers{plan, m};
    AvsTasks tasks{d, workers, plan};
    AvsResourcePool events{d, 24, 8};
    AvsArena storage{0x100000};
    AvsBlockHeap heap{d, m, storage.tail(), AvsBlockHeap::Kind::privateHeap};
    Ea3ClientSetup::Arguments args{};
    std::unique_ptr<Ea3PrimaryClient> primary;
    Fixture() {
        args.text[0] = "00";
        args.text[10] = "ascii";
        args.words[5] = 32;
        primary = std::make_unique<Ea3PrimaryClient>(d, m, events, tasks, heap, args, true,
                                                     [] { return uint64_t(1000); });
    }
};
std::string sequence(Fixture &r, uint32_t count, uint32_t conf, uint32_t opt, uint32_t slots,
                     uint16_t entries, int failure = -1) {
    Ea3ConfigImage cfg{};
    const uint32_t fields[] = {count, conf, opt, slots};
    std::memcpy(cfg.data() + 480, fields, sizeof(fields));
    AvsArena work(failure == 2 ? 4096 : 0x100000);
    Trace trace(r.m);
    AvsBlockHeap heap(r.d, r.m, work.tail(), AvsBlockHeap::Kind::privateHeap, &trace);
    const auto free = r.m.available();
    unsigned visited = 0;
    std::vector<uint32_t> locks;
    bool caught = false;
    try {
        Clients owner(r.d, r.m, heap, *r.primary, cfg, entries, [&](auto part) {
            CHECK(unsigned(part) == visited++);
            if (int(part) == failure)
                throw Error("cancelled");
        });
        CHECK(&owner.primary() == r.primary.get() && owner.count() == uint8_t(count));
        CHECK(visited == 2 && free - r.m.available() == owner.count());
        for (unsigned i = 1; i <= owner.count(); ++i) {
            const auto client = owner.work(i);
            CHECK(client.configurationBytes == conf && client.optionBytes == opt &&
                  client.slots == uint8_t(slots + 1));
            CHECK(client.packageEntries == entries && client.mutex && r.d.lookup(client.mutex));
            locks.push_back(client.mutex);
        }
        for (unsigned bad : {0u, unsigned(owner.count()) + 1}) {
            bool rejected = false;
            try {
                owner.work(bad);
            } catch (const std::out_of_range &) {
                rejected = true;
            }
            CHECK(rejected);
        }
    } catch (const std::runtime_error &error) {
        if (failure < 0)
            throw;
        if (failure < 2)
            CHECK(std::string(error.what()) == "cancelled");
        caught = true;
    }
    CHECK(caught == (failure >= 0));
    CHECK(r.m.available() == free && !heap.usage().usedBytes &&
          heap.usage().allocations == heap.usage().releases);
    for (auto id : locks)
        CHECK(!r.d.lookup(id));
    CHECK(r.primary->state().workerEntered);
    return std::to_string(uint8_t(count)) + trace.summary(free);
}
} // namespace
int main(int argc, char **argv) {
    try {
        Fixture r;
        if (argc == 2 && std::string(argv[1]) == "--batch") {
            uint32_t count, conf, opt, slots;
            uint16_t entries;
            while (std::cin >> count >> conf >> opt >> slots >> entries)
                std::cout << sequence(r, count, conf, opt, slots, entries) << '\n';
            return 0;
        }
        CHECK(sequence(r, 0, 10240, 10240, 1, 10) == "0");
        CHECK(sequence(r, 256, UINT32_MAX, UINT32_MAX, 255, 10) == "0");
        CHECK(sequence(r, 257, 100, 200, 1, 3) ==
              "1 312 48 100 200 lock 48 60 4 8 1812 1812 -60 -1812 -1812 -8 -4 -48 unlock -200 "
              "-100 -48 -312");
        sequence(r, 3, 123, 456, 258, 5);
        for (int i = 0; i < 3; ++i)
            sequence(r, 2, 512, 256, 1, 4, i);
        sequence(r, 1, UINT32_MAX, 32, 3, 1, 3);
        sequence(r, 48, 32, 32, 1, 1, 4);
        std::cout << "PASS EA3 secondary ownership, slots, package buffers, finite heaps and "
                     "forward teardown\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
