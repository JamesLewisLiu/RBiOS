#include "PropertyWire.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsThreadLocal.hpp"
#include "rb/Ea3Packages.hpp"
#include <algorithm>
#include <atomic>
#include <iostream>
#include <sstream>

namespace {
using namespace rb;
using Service = Ea3Packages;
using Row = Service::Record;
using Reply = std::optional<std::vector<Row>>;
void check(bool ok, int line) {
    if (!ok)
        throw std::logic_error("EA3 package assertion failed at line " + std::to_string(line));
}
#define CHECK(x) check(bool(x), __LINE__)
struct Owner {
    AvsDescriptors d{160};
    AvsMutexes m{d, 16};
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
    std::array<uint32_t, 50> sizes{};
    size_t count = 0;
    void allocated(uint32_t, uint32_t bytes) noexcept override {
        if (count < sizes.size())
            sizes[count++] = bytes;
    }
    void released(uint32_t) noexcept override {}
};
struct Fixture : Owner {
    AvsThreadBootstrapPlan plan = [] {
        auto image = importAvsBootConfig();
        image[88] = 2;
        return planAvsThreadBootstrap(image, 3);
    }();
    AvsNativeWorkerPool workers{plan, m};
    AvsTasks tasks{d, workers, plan};
    AvsResourcePool events{d, 24, 1};
    AvsArena arena{1024 * 1024};
    Trace trace;
    AvsBlockHeap heap{d, m, arena.tail(), AvsBlockHeap::Kind::privateHeap, &trace};
    std::atomic<uint64_t> ms{1700000000123ull};
    Service::Input input() {
        return {10, 4, 10, 0x1234, 1800, true, [this] {return ms.load(); }, [] {return false; },
                {}, {}};
    }
    void clean() {
        CHECK(!heap.usage().usedBytes && heap.usage().allocations == heap.usage().releases);
        CHECK(tasks.freeCount() == plan.threadCount && events.freeCount() == 1 &&
              m.available() == 15);
        trace.count = 0;
        ms = 1700000000123ull;
    }
};
Row row(char kind, uint8_t key) {
    Row out{};
    out[0] = key;
    out[603] = uint8_t(255 - key);
    const char *label = kind == 'a'   ? "md5"
                        : kind == 'b' ? "MD5"
                        : kind == 'c' ? "mD5"
                        : kind == 'd' ? "md51"
                                      : "other";
    std::copy_n(label, std::strlen(label), out.begin() + 548);
    return out;
}
std::string sequence(Fixture &r, const std::string &kinds) {
    auto input = r.input();
    input.available = [] { return true; };
    input.autoDownload = false;
    input.request = [&](uint16_t cap) -> Reply {
        CHECK(cap == 10);
        if (kinds == "error")
            return {};
        std::vector<Row> rows;
        if (kinds != "empty")
            for (char kind : kinds)
                rows.push_back(row(kind, uint8_t(rows.size() + 1)));
        return rows;
    };
    std::ostringstream out;
    {
        Service service(r.d, r.m, r.heap, r.events, r.tasks, std::move(input));
        CHECK(service.waitFor(1, 1, 0, 3000));
        const auto state = service.state();
        out << state.count << ' ' << state.generation << ' ' << state.rejectedLists;
        auto token = service.openList();
        CHECK(bool(token) == (state.count >= 0));
        if (token) {
            Row entry;
            for (int32_t i = 0; i < state.count; ++i) {
                CHECK(service.next(token, entry) == 1 && entry[603] == 255 - entry[0]);
                out << ' ' << unsigned(entry[0]);
            }
            CHECK(!service.next(token, entry) && !service.next(token, entry));
            CHECK(service.closeList(token) && !service.closeList(token) &&
                  service.next(token, entry) == -1);
        }
    }
    r.clean();
    return out.str();
}
std::string ownerCase(Fixture &r, uint16_t files, uint16_t slots, uint16_t entries,
                      uint32_t period) {
    auto input = r.input();
    input.files = files;
    input.open = slots;
    input.entries = entries;
    input.period = period;
    std::ostringstream result;
    try {
        Service service(r.d, r.m, r.heap, r.events, r.tasks, std::move(input));
        const auto s = service.state();
        CHECK(s.waiting && s.listReady && s.downloadReady && !s.unavailableWorkers && !s.failed);
        CHECK(s.listPool && s.filePool && s.descriptorMutex && s.swapMutex && s.event &&
              s.listTask && s.downloadTask);
        CHECK(r.d.lookup(s.listTask) && r.d.lookup(s.downloadTask) && !service.openList());
        CHECK(r.tasks.freeCount() + 2 == r.plan.threadCount && !r.events.freeCount());
        CHECK(r.trace.count == 9);
        for (size_t i = 0; i < 5; ++i)
            result << r.trace.sizes[i] << ' ';
        auto sizes = r.trace.sizes;
        std::sort(sizes.begin() + 5, sizes.begin() + 9);
        for (size_t i = 5; i < 9; ++i)
            result << sizes[i] << ' ';
        result << s.count << ' ' << s.generation;
    } catch (const Error &) {
        if (period)
            throw;
        result << "rejected";
    }
    r.clean();
    return result.str();
}
void lifecycle(Fixture &r) {
    for (unsigned i = 0; i < 4; ++i) {
        bool caught = false;
        try {
            Service service(r.d, r.m, r.heap, r.events, r.tasks, r.input(), [&](auto part) {
                if (i == unsigned(part))
                    throw Error("cancelled");
            });
        } catch (const Error &e) {
            caught = std::string(e.what()) == "cancelled";
        }
        CHECK(caught);
        r.clean();
    }
    {
        auto input = r.input();
        input.progress = [](uint32_t value) {
            CHECK(!value);
            return false;
        };
        Service s(r.d, r.m, r.heap, r.events, r.tasks, std::move(input));
        CHECK(!s.openList() && s.state().count == -1);
        r.ms += 3600000;
        CHECK(s.waitFor(2, 0, 2, 3000));
        const auto v = s.state();
        CHECK(v.waiting && !v.listCalls && v.checks == 1 && v.missingLists == 1 &&
              v.progressCalls == 1 && v.rejectedProgress == 1 && v.progressPercent == 0);
    }
    r.clean();
    uint32_t detached = 0;
    {
        std::atomic<unsigned> calls{0};
        auto input = r.input();
        input.files = 2;
        input.entries = 2;
        input.autoDownload = false;
        input.available = [] { return true; };
        input.request = [&](uint16_t) -> Reply {
            const unsigned n = ++calls;
            if (n == 2)
                return {};
            return std::vector<Row>{row('b', uint8_t(n))};
        };
        Service s(r.d, r.m, r.heap, r.events, r.tasks, std::move(input));
        CHECK(s.waitFor(1, 1, 0, 3000));
        auto old = s.openList();
        auto second = s.openList();
        CHECK(old && second && !s.openList() && s.closeList(second));
        CHECK(s.wakeList() && s.waitFor(1, 2, 0, 3000));
        Row record;
        CHECK(s.state().generation == 1 && s.next(old, record) == 1 && record[0] == 1);
        CHECK(s.wakeList() && s.waitFor(1, 3, 0, 3000));
        CHECK(s.next(old, record) == -1 && s.closeList(old));
        detached = s.openList();
        CHECK(detached && s.next(detached, record) == 1 && record[0] == 3);
    }
    CHECK(!r.d.lookup(detached));
    r.clean();
    {
        AvsArena tiny(16384);
        AvsBlockHeap small(r.d, r.m, tiny.tail(), AvsBlockHeap::Kind::privateHeap);
        auto in = r.input();
        in.files = 100;
        in.open = 1;
        in.entries = 1;
        Service s(r.d, r.m, small, r.events, r.tasks, std::move(in));
        CHECK(s.state().unavailableWorkers == 2 && s.state().waiting && !s.state().downloadReady);
    }
    r.clean();
}
void show(const Ea3Balancer &timer, uint64_t now) {
    const auto image = timer.image();
    std::cout << property_wire::hex({reinterpret_cast<const char *>(image.data()), image.size()})
              << ' ' << timer.due(now) << ' ' << timer.remaining(now);
}
void batch(Fixture &r) {
    std::string cmd;
    while (std::cin >> cmd) {
        if (cmd == "B") {
            std::string name;
            uint16_t seed;
            int32_t cycle, updated;
            bool strict, immediate;
            uint64_t now, later, probe;
            CHECK(std::cin >> name >> seed >> cycle >> strict >> immediate >> now >> later >>
                  updated >> probe);
            Ea3Balancer timer(r.heap, seed, name, cycle, strict, immediate, now);
            show(timer, now);
            std::cout << ' ';
            timer.mark(later);
            show(timer, later);
            std::cout << ' ';
            timer.setCycle(updated, probe);
            show(timer, probe);
            std::cout << '\n';
        } else if (cmd == "O") {
            uint16_t files, slots, entries;
            uint32_t period;
            CHECK(std::cin >> files >> slots >> entries >> period);
            std::cout << ownerCase(r, files, slots, entries, period) << '\n';
        } else if (cmd == "L") {
            std::string kinds;
            CHECK(std::cin >> kinds);
            std::cout << sequence(r, kinds) << '\n';
        } else
            throw Error("Unexpected package fixture");
        r.clean();
    }
}
} // namespace
int main(int argc, char **argv) {
    try {
        Fixture r;
        if (argc == 2 && std::string(argv[1]) == "--batch") {
            batch(r);
            return 0;
        }
        CHECK(ownerCase(r, 10, 4, 10, 1800) == "364 2604 8 6040 6040 20 20 20 6240 -1 0");
        CHECK(ownerCase(r, 10, 4, 10, 0) == "rejected");
        CHECK(sequence(r, "abcde") == "3 1 0 1 2 3");
        CHECK(sequence(r, "empty") == "0 1 0");
        CHECK(sequence(r, "error") == "-1 0 1");
        CHECK(sequence(r, "aaaaaaaaaaa") == "-1 0 1");
        lifecycle(r);
        std::cout << "PASS EA3 package timers, waiting workers, bounded list swaps, cursor "
                     "lifetime and cleanup\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
