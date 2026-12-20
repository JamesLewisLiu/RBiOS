#include "PropertyWire.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsThreadLocal.hpp"
#include "rb/Ea3Share.hpp"
#include <algorithm>
#include <chrono>
#include <iostream>
#include <sstream>
#include <thread>
#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#else
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace {
using namespace rb;
using Listener = Ea3CacheListener;
using Circle = Ea3ShareCircle;
using Filter = Ea3CircleFilter;
constexpr auto software = "MBR:J:A:A:2019121100";
void check(bool ok, int line) {
    if (!ok)
        throw std::logic_error("Cache peer assertion failed at line " + std::to_string(line));
}
#define CHECK(v) check(bool(v), __LINE__)
struct Owner {
    AvsDescriptors d{192};
    AvsMutexes m{d, 32};
    Owner() {
        const auto id = reinterpret_cast<uintptr_t>(this);
        AvsThreadLocal::bind(id);
        m.registerCurrentThread(id);
    }
    ~Owner() {
        m.unregisterCurrentThread();
        AvsThreadLocal::unbind(reinterpret_cast<uintptr_t>(this));
    }
};
struct Trace final : AvsBlockHeap::Observer {
    struct Entry {
        uint32_t index, size;
    };
    std::array<Entry, 64> records{};
    size_t count = 0;
    void allocated(uint32_t index, uint32_t size) noexcept override {
        if (count < records.size())
            records[count++] = {index, size};
    }
    void released(uint32_t index) noexcept override {
        if (count < records.size())
            records[count++] = {index, 0};
    }
    std::string summary() const {
        std::ostringstream row;
        for (size_t i = 0; i < count; ++i) {
            if (i)
                row << ',';
            if (records[i].size)
                row << records[i].size;
            else {
                size_t j = i;
                while (j > 0 && records[--j].index != records[i].index) {
                }
                CHECK(records[j].size && j < i);
                row << '-' << records[j].size;
            }
        }
        return row.str();
    }
};
struct Fixture : Owner {
    AvsBootConfigImage boot = [] {
        auto cfg = importAvsBootConfig();
        cfg[88] = 2;
        return cfg;
    }();
    AvsThreadBootstrapPlan plan = planAvsThreadBootstrap(boot, 3);
    AvsNativeWorkerPool workers{plan, m};
    AvsResourcePool taskPool{d, AvsTasks::recordSize(), plan.threadCount,
                             AvsTasks::recordAlignment()};
    AvsTasks tasks{d, workers, plan, taskPool};
    AvsSynchronizationPools sync{d, boot};
    AvsArena arena{1024 * 1024};
    AvsPrivateNetwork network{d, m, boot, arena};
    Trace trace;
    AvsBlockHeap heap{d, m, arena.tail(), AvsBlockHeap::Kind::privateHeap, &trace};
    AvsNetworkBootstrap protocols{d, sync, network, plan.semaphoreLimit};
    void clean() {
        CHECK(tasks.freeCount() == plan.threadCount && !network.sockets()->statistics().active);
        CHECK(!heap.usage().usedBytes && m.available() == 29);
        CHECK(sync.conditionState().statistics().active == 1);
        trace.count = 0;
    }
    auto local() {
        return Listener::loopback(d, network, protocols, heap);
    }
};
struct Log {
    int waits = 0, binds = 0, options = 0, accepted = 0, released = 0, closed = 0;
};
struct Synthetic final : Listener::Driver {
    Log &log;
    int failures;
    std::string fault;
    Synthetic(Log &log, int failures, std::string fault)
        : log(log), failures(failures), fault(std::move(fault)) {}
    ~Synthetic() override {
        ++log.closed;
    }
    int32_t open() override {
        return fault == "create" ? -1 : 0x1e0004;
    }
    bool option(unsigned op, uint32_t n) override {
        CHECK((log.options == 0 && op == 4 && n == 1) ||
              (log.options == 1 && op == 2 && n == 1000) ||
              (log.options == 2 && op == 3 && n == 1000));
        ++log.options;
        return fault != "options";
    }
    bool bind(uint16_t value) override {
        CHECK(value == 5703);
        return ++log.binds > failures;
    }
    uint16_t port() const override {
        return 5703;
    }
    bool listen(unsigned backlog) override {
        CHECK(backlog == 1);
        return true;
    }
    int32_t accept(uint32_t &address, const std::atomic<bool> &stop) override {
        switch (++log.accepted) {
        case 1:
            return Listener::timeout;
        case 2:
            return int32_t(0x80080016u);
        case 3:
            address = 0x0100007f;
            return 0x1e0005;
        default:
            while (!stop.load())
                std::this_thread::yield();
            return Listener::timeout;
        }
    }
    void releasePeer() override {
        ++log.released;
    }
};
std::string bindCase(Fixture &r, int failures, const std::string &fault) {
    Log log;
    if (fault == "worker")
        while (r.taskPool.freeCount())
            CHECK(r.taskPool.allocate());
    bool admitted = false;
    try {
        Listener item(
            r.tasks, std::make_unique<Synthetic>(log, failures, fault), 5703,
            [&] {
                ++log.waits;
                return fault != "cancel";
            },
            [](uint32_t address) {
                CHECK(address == 0x0100007f);
                return false;
            });
        CHECK(item.waitForRefusal(1, 3000));
        auto state = item.state();
        CHECK(state.timeouts == 1 && state.errors == 1 && state.refused == 1 && state.entered &&
              state.listening);
        CHECK(state.port == 5703 && state.task && state.socket &&
              state.bindCalls == uint32_t(log.binds));
        CHECK(state.optionFailures == (fault == "options" ? 3u : 0u));
        CHECK(state.warnings == (fault == "options") + (unsigned(failures) + 15) / 16);
        admitted = true;
    } catch (const Error &) {
        CHECK(fault == "create" || fault == "worker" || fault == "cancel" || failures >= 305);
    }
    if (fault == "worker")
        r.taskPool.reset();
    CHECK(log.closed == 1 && log.released == int(admitted));
    r.clean();
    std::ostringstream row;
    row << admitted << ' ' << log.binds << ' ' << log.waits << ' ' << log.options << ' '
        << log.released;
    return row.str();
}
void local(Fixture &r) {
    const auto deny = [](uint32_t) { return false; };
    const auto cancel = [] { return false; };
    {
        Listener l(r.tasks, r.local(), 0, cancel, deny);
        const auto info = l.state();
        CHECK(info.entered && info.listening && !info.failed && info.port && info.bindCalls == 1);
        CHECK((info.socket & 0x7e0000u) == (15u << 17) && r.d.lookup(info.socket));
        // Only this test connects to its own ephemeral loopback endpoint. It
        // sends no bytes. An unregistered connection must be closed by AVS.
        auto socket = ::socket(AF_INET, SOCK_STREAM, 0);
#ifdef _WIN32
        CHECK(socket != INVALID_SOCKET);
#else
        CHECK(socket >= 0);
#endif
        sockaddr_in address{};
#ifdef __APPLE__
        address.sin_len = sizeof(address);
#endif
        address.sin_family = AF_INET;
        address.sin_port = htons(info.port);
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        const auto connected =
            ::connect(socket, reinterpret_cast<const sockaddr *>(&address), sizeof(address));
#ifdef _WIN32
        closesocket(socket);
#else
        ::close(socket);
#endif
        CHECK(connected == 0 && l.waitForRefusal(1, 3000) && !l.state().failed);
        bool stopped = false;
        try {
            Listener busy(
                r.tasks, r.local(), info.port,
                [&] {
                    stopped = true;
                    return false;
                },
                deny);
        } catch (const Error &) {
        }
        CHECK(stopped && r.d.lookup(info.socket));
    }
    r.clean();
    auto &sockets = *r.network.sockets();
    std::vector<void *> leases;
    while (sockets.freeCount())
        leases.push_back(sockets.allocate());
    bool exhausted = false;
    try {
        Listener busy(r.tasks, r.local(), 0, cancel, deny);
    } catch (const Error &) {
        exhausted = true;
    }
    CHECK(exhausted);
    for (auto *lease : leases)
        sockets.release(lease);
    r.clean();
}
Ea3ShareConfig config(Fixture &r, uint16_t nodes, uint16_t slots,
                      std::string_view filter = "MBR:J:A:A:-") {
    auto cfg = Ea3ShareConfig::load(
        r.heap, [](auto) -> std::optional<PropertyDocument> { return {}; }, "", software, nullptr,
        false);
    std::memcpy(cfg.image.data() + 96, &nodes, 2);
    std::memcpy(cfg.image.data() + 10, &slots, 2);
    CHECK(filter.size() < 64);
    std::fill_n(cfg.image.begin() + 102, 64, 0);
    std::copy(filter.begin(), filter.end(), cfg.image.begin() + 102);
    return cfg;
}
std::string circleCase(Fixture &r, uint16_t nodes, uint16_t slots, const std::string &mode) {
    auto cfg = config(r, nodes, slots);
    Circle circle;
    CHECK(!circle.permits(0x0100007f, 999));
    const auto query = [&](auto &bytes) -> int32_t {
        CHECK(r.sync.conditionState().statistics().active == 2);
        if (mode == "denied")
            return int32_t(0x80080013u);
        bytes[0] = 1;
        bytes[1] = mode == "loopback";
        bytes[8] = 127;
        bytes[11] = 1;
        return 28;
    };
    circle.start(r.d, r.m, r.heap, r.sync.conditionState(), r.plan.semaphoreLimit, cfg, software,
                 query);
    auto state = circle.state();
    CHECK(state.parsed && state.nodes == nodes && state.slots == slots && state.commMutex &&
          state.allowMutex);
    CHECK(state.failure == (mode == "denied"     ? Circle::Failure::interfaceUnavailable
                            : mode == "loopback" ? Circle::Failure::loopback
                                                 : Circle::Failure::adapterDown));
    CHECK(r.sync.conditionState().statistics().active == 1 && !circle.permits(0x0100007f, 999));
    CHECK((state.localAddress == std::array<uint8_t, 4>{127, 0, 0, 1}) && !state.localId);
    circle.stop();
    circle.stop();
    CHECK(!r.d.lookup(state.allowMutex) && !r.d.lookup(state.commMutex) && !circle.permits(1, 1));
    const auto row = property_wire::hex(Circle::configuration(cfg)) + " " + r.trace.summary();
    r.clean();
    return row;
}
void failureCases(Fixture &r) {
    for (int mode = 0; mode < 6; ++mode) {
        auto cfg = config(r, 20, 4, mode == 2 ? "bad" : "MBR:J:A:A:-");
        Circle circle;
        bool raised = false;
        try {
            circle.start(
                r.d, r.m, r.heap, r.sync.conditionState(), r.plan.semaphoreLimit, cfg, software,
                [&](auto &bytes) -> int32_t {
                    if (mode == 3)
                        return 0;
                    if (mode == 4) {
                        bytes[0] = bytes[1] = 1;
                        bytes[8] = 192;
                        return 28;
                    }
                    return -1;
                },
                [&](auto stage) {
                    if (mode == int(stage))
                        throw Error("Injected cancellation");
                });
        } catch (const Error &) {
            raised = true;
        }
        CHECK(raised == (mode != 2 && mode != 5));
        if (mode == 2)
            CHECK(circle.state().failure == Circle::Failure::badFilter);
        circle.stop();
        r.clean();
    }
}
template <typename T> std::string packed(const T &values) {
    return property_wire::hex({reinterpret_cast<const char *>(values.data()), values.size() * 4});
}
std::string filterCase(const std::string &text, const std::string &name) {
    const auto tag = Filter::parseTag(name);
    const auto filter = Filter::parse(text);
    if (!tag || !filter)
        return "invalid";
    return packed(*tag) + " " + packed(filter->words) + " " + (filter->matches(*tag) ? "1" : "0");
}
std::string decode(const std::string &word) {
    auto bytes = property_wire::unhex(word);
    return {bytes.begin(), bytes.end()};
}
void batch(Fixture &r) {
    std::string op;
    while (std::cin >> op) {
        if (op == "B") {
            int n;
            std::string fault;
            CHECK(std::cin >> n >> fault);
            std::cout << bindCase(r, n, fault) << '\n';
        } else if (op == "C") {
            uint16_t nodes, slots;
            std::string mode;
            CHECK(std::cin >> nodes >> slots >> mode);
            std::cout << circleCase(r, nodes, slots, mode) << '\n';
        } else if (op == "F") {
            std::string text, name;
            CHECK(std::cin >> text >> name);
            std::cout << filterCase(decode(text), decode(name)) << '\n';
        } else
            throw Error("Unexpected peer fixture");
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
        CHECK(bindCase(r, 304, "normal") == "1 305 304 3 1");
        CHECK(bindCase(r, 305, "normal") == "0 305 304 1 0");
        CHECK(bindCase(r, 0, "options") == "1 1 0 3 1");
        CHECK(bindCase(r, 0, "create") == "0 0 0 0 0");
        CHECK(bindCase(r, 0, "worker") == "0 1 0 3 0");
        CHECK(bindCase(r, 1, "cancel") == "0 1 1 1 0");
        local(r);
        CHECK(circleCase(r, 20, 4, "denied").find("20,248,80,-80,80,-80,24360,-24360,-20,-248") !=
              std::string::npos);
        circleCase(r, 16, 2, "down");
        circleCase(r, 20, 4, "loopback");
        failureCases(r);
        const auto tag = Filter::parseTag(std::string(software) + ":GRP");
        CHECK(tag && Filter::parse("MBR:J:A:A:-")->matches(*tag));
        CHECK(Filter::parse("{MBR,XYZ}:J:A:A:20191211:GR*")->matches(*tag));
        CHECK(!Filter::parse("MBR:K:-")->matches(*tag));
        CHECK(!Filter::parse("MBR:J:A:A:20191211") && !Filter::parseTag("MBR"));
        std::cout << "PASS EA3 loopback-only listener, bind retries, refusal, discovery fallback "
                     "and cleanup\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
