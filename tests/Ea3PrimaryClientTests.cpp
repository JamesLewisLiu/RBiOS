#include "rb/AvsConfigImport.hpp"
#include "rb/AvsThreadLocal.hpp"
#include "rb/Ea3Bootstrap.hpp"
#include <array>
#include <cstring>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>

using namespace rb;
namespace {
using Machine = Ea3StateMachine;
using Kind = Machine::Kind;
using Client = Ea3PrimaryClient;
void check(bool passed, int line) {
    if (!passed)
        throw std::runtime_error("EA3 primary assertion failed at line " + std::to_string(line));
}
#define CHECK(x) check(bool(x), __LINE__)
struct Trace : AvsBlockHeap::Observer {
    struct Entry {
        uint32_t block, size;
    };
    std::array<Entry, 128> records{};
    size_t count = 0;
    void allocated(uint32_t block, uint32_t size) noexcept override {
        if (count < records.size())
            records[count++] = {block, size};
    }
    void released(uint32_t block) noexcept override {
        allocated(block, UINT32_MAX);
    }
    std::string describe() const {
        std::ostringstream out;
        std::map<uint32_t, uint32_t> live;
        for (size_t i = 0; i < count; ++i) {
            const auto &e = records[i];
            if (e.size == UINT32_MAX) {
                out << '-' << live.at(e.block) << ',';
                live.erase(e.block);
            } else {
                CHECK(live.empty() || e.block < live.begin()->first);
                out << '+' << e.size << ',';
                live[e.block] = e.size;
            }
        }
        CHECK(live.empty());
        return out.str();
    }
};
struct Bound {
    AvsDescriptors descriptors{192};
    AvsMutexes mutexes{descriptors, 16};
    Bound() {
        auto id = reinterpret_cast<uintptr_t>(this);
        AvsThreadLocal::bind(id);
        mutexes.registerCurrentThread(id);
    }
    ~Bound() {
        mutexes.unregisterCurrentThread();
        AvsThreadLocal::unbind(reinterpret_cast<uintptr_t>(this));
    }
};
struct Fixture : Bound {
    AvsBootConfigImage image = [] {
        auto cfg = importAvsBootConfig();
        cfg[88] = 2;
        return cfg;
    }();
    AvsThreadBootstrapPlan plan = planAvsThreadBootstrap(image, 3);
    AvsNativeWorkerPool workers{plan, mutexes};
    AvsTasks tasks{descriptors, workers, plan};
    AvsResourcePool events{descriptors, 24, 8};
    Trace trace;
    AvsArena arena{0x100000};
    AvsBlockHeap heap{descriptors, mutexes, arena.tail(), AvsBlockHeap::Kind::privateHeap, &trace};
    void clean() {
        CHECK(events.freeCount() == 8 && mutexes.available() == 15 &&
              tasks.freeCount() == plan.threadCount);
        CHECK(heap.usage().usedBytes == 0 && heap.usage().allocations == heap.usage().releases);
    }
    Client create(const Ea3ClientSetup::Arguments &args, bool event = true) {
        return Client(descriptors, mutexes, events, tasks, heap, args, event,
                      [] { return uint64_t(1000); });
    }
};
Ea3ClientSetup::Arguments input(std::string_view encoding, uint32_t size, uint32_t timeout,
                                uint32_t count) {
    return {{"0A", "fixture", "soft", "fixture", "MBR:J:A:A:2019121100", "MBR", "J", "A", "A",
             "2019121100", encoding},
            {1, 15, 60, 15, 900, count, 128, 160, 3600, 86400, 21600, 0, size, timeout}};
}
std::string ownerCase(Fixture &r, bool events, std::string_view encoding, uint32_t size,
                      uint32_t timeout, uint32_t queue) {
    r.trace.count = 0;
    std::ostringstream out;
    Client::State s{};
    {
        auto client = r.create(input(encoding, size, timeout, queue), events);
        s = client.state();
        CHECK(s.workerEntered);
        for (auto id : {s.worker, s.wake, s.completion, s.event, s.rpcMutex, s.coreMutex})
            CHECK(r.descriptors.lookup(id));
        CHECK(((s.worker >> 17) & 63) == 2 && ((s.event >> 17) & 63) == 6 &&
              bool(s.eventMutex) == events);
        out << s.operationMask << ' ' << s.bufferCapacity << ' ' << s.format << ' ' << s.timeout
            << ' ' << s.machineCount << ' ' << r.heap.usage().usedBytes << ' '
            << r.events.statistics().active << ' ' << 15 - r.mutexes.available();
        constexpr char digits[] = "0123456789abcdef";
        for (size_t i = 0; i < 6; ++i) {
            const auto *machine = client.machine(Kind(i));
            if (!machine) {
                out << " -";
                continue;
            }
            const auto layout = Machine::layout(Kind(i));
            out << ' ' << layout.recordBytes << ':' << machine->state() << ':'
                << unsigned(layout.width) << ':' << unsigned(layout.actionCount) << ':';
            for (unsigned c = 0; c < 128; ++c) {
                const auto idx = machine->actionIndex(c);
                out << digits[idx >> 4] << digits[idx & 15];
            }
        }
    }
    for (auto id : {s.worker, s.wake, s.completion, s.event, s.rpcMutex, s.coreMutex, s.eventMutex})
        if (id)
            CHECK(!r.descriptors.lookup(id));
    out << ' ' << r.trace.describe();
    r.clean();
    return out.str();
}
std::string machineCase(unsigned kind, uint32_t initial, unsigned col, int first, int second) {
    std::array<uint8_t, 352> bytes{};
    Machine machine(Kind(kind), {bytes.data(), bytes.size()});
    machine.update(initial & 63, (initial >> 6) & 63, (initial >> 12) & 16383, initial >> 26, 63);
    CHECK(machine.state() == initial);
    std::string trace;
    auto result = machine.dispatch(col, [&](Kind k, char key) {
        CHECK(k == Kind(kind));
        trace += key;
        return Machine::ActionResult{trace.size() == 1 ? first : second,
                                     int32_t(42 + trace.size())};
    });
    uint32_t detail;
    std::memcpy(&detail, bytes.data() + 44, 4);
    std::ostringstream out;
    out << result.after << ' ' << machine.previous() << ' ' << unsigned(result.action) << ' '
        << result.notify.value_or(-99) << ' ' << detail << ' ' << (trace.empty() ? "-" : trace);
    return out.str();
}
Property branch(const char *name, std::vector<Property> children = {}) {
    Property p;
    p.name = name;
    p.children = std::move(children);
    return p;
}
Property text(const char *name, std::string_view value) {
    auto node = branch(name);
    node.type = 11;
    node.value.assign(value.begin(), value.end());
    node.value.push_back(0);
    return node;
}
std::string moduleCase(Fixture &r, unsigned mask) {
    auto optional = branch("service");
    unsigned index = 0;
    for (auto key : {"cardmng", "package", "userdata", "userid"}) {
        auto node = branch(key);
        node.type = 3;
        node.value = {uint8_t((mask & (1u << index++)) ? 7 : 0)};
        optional.children.push_back(std::move(node));
    }
    auto cfg = branch(
        "ea3", {branch("soft", {text("model", "MBR"), text("dest", "J"), text("spec", "A"),
                                text("rev", "A"), text("ext", "2019121100")}),
                branch("id", {text("pcbid", "00"), text("hardid", "fixture"),
                              text("accountid", "fixture")}),
                optional,
                branch("debug", {text("verbose", "package userid.ctou"),
                                 text("text_xml", "cardmng.inquire"), text("plain", "userdata")})});
    AvsBootEnvironment env(r.heap, false);
    Ea3Bootstrap boot(r.heap);
    boot.configure(cfg, env);
    boot.loadDebugLists(cfg);
    boot.publishProfile(env);
    boot.prepareServiceUrl();
    auto &x = boot.startXrpc(r.descriptors, r.mutexes, [] { return uint64_t(1000); });
    x.registerProtocol();
    x.registerModules();
    auto start = x.moduleCount();
    const auto used = r.heap.usage().usedBytes;
    x.registerOptionalModules();
    std::ostringstream out;
    out << x.moduleCount() - start << ' ' << r.heap.usage().usedBytes - used;
    for (size_t i = start; i < x.moduleCount(); ++i) {
        const auto &m = x.module(i);
        out << ' ' << m.name << ':' << m.internal << m.secondInternal;
        for (size_t j = 0; j < m.count; ++j) {
            const auto &fn = m.methods[j];
            const auto filters = x.filters(i, j);
            CHECK(x.lookup(m.name, fn.name) == &fn);
            out << ' ' << fn.name << ':' << fn.field16 << unsigned(fn.type) << unsigned(fn.field21)
                << unsigned(fn.field22) << unsigned(fn.field23) << ':' << filters[0] << filters[1]
                << filters[2];
        }
    }
    // 100196A0 is not gated by the optional package module flag.
    CHECK(!x.lookup("dlstatus", "done"));
    const auto beforeStatus = x.moduleCount();
    x.registerDownloadStatus();
    CHECK(x.moduleCount() == beforeStatus + 1 && !x.module(beforeStatus).internal);
    const auto *done = x.lookup("dlstatus", "done");
    const auto *progress = x.lookup("dlstatus", "progress");
    CHECK(done && progress && !done->field16 && !progress->field16);
    CHECK(done->binding == Ea3Xrpc::Binding::downloadDone);
    CHECK(progress->binding == Ea3Xrpc::Binding::downloadProgress);
    return out.str();
}
void test(Fixture &r) {
    for (bool events : {false, true}) {
        auto row = ownerCase(r, events, "SHIFT_JIS", 102400, 60000, 256);
        CHECK(row.find(events ? "2147483643 102400 152 60000 6 "
                              : "2147483584 102400 152 60000 5 ") == 0);
    }
    CHECK(Client::format("UTF8") == 184 && Client::format("bad") == 24);
    CHECK(moduleCase(r, 3).find("2 128 cardmng:00 inquire:11010:010") == 0);
    CHECK(moduleCase(r, 15).find("package:10 list:01010:100") != std::string::npos);
    r.clean();
    const auto args = input("ascii", 0, 0, 256);
    {
        auto client = r.create(args);
        CHECK(client.state().timeout == 60000 && client.state().bufferCapacity == 4096);
        bool rejected = false;
        try {
            client.dispatch(Kind::services, 0, {});
        } catch (const std::logic_error &) {
            rejected = true;
        }
        CHECK(rejected && client.machine(Kind::services)->state() == 0x80000000u);
        const auto first = client.dispatch(Kind::services, 0, [](auto, char key) {
            CHECK(key == 'a');
            return Machine::ActionResult{0};
        });
        CHECK(first.after == 0x80000001u && first.notify == -1);
        const auto second = client.dispatch(Kind::services, 3, [](auto, char key) {
            CHECK(key == 'c');
            return Machine::ActionResult{1};
        });
        CHECK(second.after == 2 && second.notify == 3);
        const auto aborted = client.dispatch(Kind::services, 3, [](auto, char key) {
            CHECK(key == 'g');
            return Machine::ActionResult{-1};
        });
        CHECK(aborted.action == 'D' && aborted.after == 0x80000000u && aborted.notify == 1);
    }
    r.clean();
    // Leave just enough space for each preceding lease in order. Exercise
    // cancellation with an admitted worker and partially initialized owners.
    uint32_t remaining = 0;
    for (uint32_t next : {156, 8280, 256, 248, 248, 344, 352, 128, 3072, 240}) {
        {
            auto pressure =
                r.heap.reservePrivate(int32_t(r.heap.geometry().payloadBytes - remaining));
            bool failed = false;
            try {
                auto client = r.create(args);
            } catch (const std::runtime_error &) {
                failed = true;
            }
            CHECK(failed);
        }
        r.clean();
        remaining += (next + 63) & ~63u;
    }
    for (int available = 0; available < 3; ++available) {
        {
            std::vector<std::unique_ptr<AvsEvent>> holders;
            while (r.events.freeCount() > uint32_t(available))
                holders.push_back(std::make_unique<AvsEvent>(r.descriptors, r.events));
            bool failed = false;
            try {
                auto client = r.create(args);
            } catch (const std::runtime_error &) {
                failed = true;
            }
            CHECK(failed);
        }
        r.clean();
    }
    for (int available = 0; available < 3; ++available) {
        std::vector<uint32_t> held;
        while (r.mutexes.available() > size_t(available))
            held.push_back(r.mutexes.create());
        bool failed = false;
        try {
            auto client = r.create(args);
        } catch (const std::runtime_error &) {
            failed = true;
        }
        for (auto id : held)
            r.mutexes.destroy(id);
        CHECK(failed);
        r.clean();
    }
    for (auto invalid : {input("ascii", UINT32_MAX, 0, 1), input("ascii", 4096, 0, UINT32_MAX)}) {
        bool failed = false;
        try {
            auto client = r.create(invalid);
        } catch (const Error &) {
            failed = true;
        }
        CHECK(failed);
        r.clean();
    }
}
void batch(Fixture &r) {
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream in(line);
        char op;
        in >> op;
        if (op == 'O') {
            bool events;
            std::string encoding;
            uint32_t size, timeout, queue;
            in >> events >> encoding >> size >> timeout >> queue;
            std::cout << ownerCase(r, events, encoding, size, timeout, queue) << '\n';
        } else if (op == 'P') {
            uint32_t value, set, clear;
            int32_t state, sub, detail;
            in >> value >> state >> sub >> detail >> set >> clear;
            std::cout << Machine::pack(value, state, sub, detail, set, clear) << '\n';
        } else if (op == 'M') {
            unsigned kind, column;
            uint32_t initial;
            int first, second;
            in >> kind >> initial >> column >> first >> second;
            std::cout << machineCase(kind, initial, column, first, second) << '\n';
        } else if (op == 'R') {
            unsigned flags;
            in >> flags;
            std::cout << moduleCase(r, flags) << '\n';
        } else
            throw Error("Unknown EA3 primary fixture");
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
        test(r);
        std::cout << "PASS EA3 primary storage, lifecycle, packed transitions and optional module "
                     "selection\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
