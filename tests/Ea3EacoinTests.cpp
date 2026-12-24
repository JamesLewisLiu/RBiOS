#include "PropertyWire.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsThreadLocal.hpp"
#include "rb/Ea3Bootstrap.hpp"
#include <algorithm>
#include <atomic>
#include <iostream>
#include <sstream>

namespace {
using namespace rb;
using Coin = Ea3Eacoin;
void check(bool value, int n) {
    if (!value)
        throw std::logic_error("Eacoin assertion failed at line " + std::to_string(n));
}
#define CHECK(x) check(bool(x), __LINE__)
struct Owner {
    AvsDescriptors descriptors{160};
    AvsMutexes mutexes{descriptors, 16};
    Owner() {
        auto id = reinterpret_cast<uintptr_t>(this);
        AvsThreadLocal::bind(id);
        mutexes.registerCurrentThread(id);
    }
    ~Owner() {
        mutexes.unregisterCurrentThread();
        AvsThreadLocal::unbind(reinterpret_cast<uintptr_t>(this));
    }
};
struct Trace final : AvsBlockHeap::Observer {
    std::array<uint32_t, 160> sizes{};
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
    AvsNativeWorkerPool workers{plan, mutexes};
    AvsTasks tasks{descriptors, workers, plan};
    AvsResourcePool events{descriptors, 24, 6};
    AvsArena arena{0x100000};
    Trace trace;
    AvsBlockHeap heap{descriptors, mutexes, arena.tail(), AvsBlockHeap::Kind::privateHeap, &trace};
    void clean() {
        CHECK(!heap.usage().usedBytes && heap.usage().allocations == heap.usage().releases);
        CHECK(tasks.freeCount() == plan.threadCount && mutexes.available() == 15 &&
              events.freeCount() == 6);
        trace.count = 0;
    }
};
Property node(std::string name, std::vector<Property> children = {}) {
    Property n;
    n.name = std::move(name);
    n.children = std::move(children);
    return n;
}
Property text(std::string name, std::string value) {
    auto p = node(std::move(name));
    p.type = 11;
    p.value.assign(value.begin(), value.end());
    p.value.push_back(0);
    return p;
}
Property number(std::string name, uint8_t type, Bytes value) {
    auto p = node(std::move(name));
    p.type = type;
    p.value = std::move(value);
    return p;
}
Property settings() {
    return node(
        "ea3",
        {node("eacoin", {number("enable", 3, {1}), text("control_ref", "/opt/control")}),
         node("pos",
              {node("eacoin",
                    {node("game", {node("start", {text("event", "sample"), text("type", "consume"),
                                                  text("player_ref", "/opt/player"),
                                                  text("price_ref", "/opt/price")})})})})});
}
PropertyDocument options() {
    PropertyDocument doc;
    doc.root = node(
        "opt", {number("control", 3, {1}), number("player", 3, {1}), number("price", 5, {1, 44})});
    return doc;
}
struct Client {
    Ea3ClientSetup::Arguments arguments{};
    AvsBootEnvironment env;
    Ea3Bootstrap boot;
    std::unique_ptr<Ea3PrimaryClient> primary;
    Ea3Xrpc *registry = nullptr;
    Client(Fixture &r, bool enabled) : env(r.heap, false), boot(r.heap) {
        auto cfg =
            node("ea3", {node("soft", {text("model", "MBR"), text("dest", "J"), text("spec", "A"),
                                       text("rev", "A"), text("ext", "2019121100")}),
                         node("id", {text("pcbid", "00"), text("hardid", "fixture"),
                                     text("accountid", "fixture")})});
        auto clock = [] { return uint64_t(1000); };
        boot.configure(cfg, env);
        boot.loadDebugLists(cfg);
        boot.publishProfile(env);
        boot.prepareServiceUrl();
        registry = &boot.startXrpc(r.descriptors, r.mutexes, clock);
        registry->registerProtocol();
        registry->registerModules();
        arguments.text[0] = "00";
        arguments.text[10] = "ascii";
        arguments.words[5] = 256;
        primary = std::make_unique<Ea3PrimaryClient>(r.descriptors, r.mutexes, r.events, r.tasks,
                                                     r.heap, arguments, enabled, clock);
        CHECK(!primary->eacoinTrackingRequested());
        r.trace.count = 0;
    }
};
std::string run(Fixture &r, const Property &cfg, const std::optional<PropertyDocument> &opt,
                bool pcb, bool flip = false) {
    Client client(r, pcb);
    uint32_t loads = 0;
    std::atomic<bool> ready{false};
    Coin ec(
        r.descriptors, r.mutexes, r.events, r.tasks, r.heap, *client.primary, *client.registry, cfg,
        [&](AvsArenaSpan work) {
            CHECK(work.data);
            ++loads;
            return opt;
        },
        [&] { return ready.load(); }, true);
    auto state = ec.state();
    CHECK(loads == unsigned(state.enabled) && !state.failed);
    CHECK(state.control == client.primary->eacoinTrackingRequested());
    if (state.enabled) {
        CHECK(state.mutex && state.event && state.task && state.waiting && !state.ready);
        CHECK(ec.price("/eacoin/start") == -15);
        CHECK(ec.playerSlotState("/opt/player") == -15);
        CHECK(state.serviceChecks > 0 && r.descriptors.lookup(state.task));
        CHECK(client.registry->moduleCount() == 8);
        const auto &mod = client.registry->module(7);
        CHECK(mod.name == "eacoin" && !mod.internal && !mod.secondInternal && mod.count == 10);
        for (size_t i = 0; i < mod.count; ++i) {
            auto &fn = mod.methods[i];
            CHECK(client.registry->lookup(mod.name, fn.name) == &fn && !fn.field16 &&
                  fn.type == 1 && !fn.field21 && fn.field22 == 1 && !fn.field23);
        }
        for (uint32_t i = 0; i < state.slotCount; ++i) {
            auto slot = ec.slot(i);
            CHECK(slot.index == i && !slot.state && !slot.pending && slot.result == -1);
            CHECK(std::all_of(slot.commands.begin(), slot.commands.end(),
                              [](int16_t command) { return command == -1; }));
        }
        if (flip) {
            const auto initial = state.serviceChecks;
            ready = true;
            CHECK(ec.waitForServiceCheck(initial + 1, 3000));
            if (!ec.state().ready)
                CHECK(ec.waitForServiceCheck(initial + 2, 3000));
            CHECK(ec.state().ready && !ec.state().waiting);
            CHECK(ec.playerSlotState("/opt/player") == 0);
            for (const auto &rule : ec.rules()) CHECK(ec.price(rule.path) == rule.price);
        }
    } else
        CHECK(!state.task && !state.slotCount && !state.event && !state.mutex &&
              client.registry->moduleCount() == 7);
    std::ostringstream out;
    const auto &image = ec.configuration();
    out << property_wire::hex({reinterpret_cast<const char *>(image.data()), image.size()}) << ' '
        << state.configurationBytes << ' ' << state.slotCount << ' ' << state.optionsLoaded << ' '
        << state.control << ' ' << client.primary->eventNameCount() << ' ' << ec.rules().size();
    for (const auto &rule : ec.rules())
        out << ' ' << property_wire::hex(rule.event) << ':' << unsigned(rule.player) << ':'
            << rule.price;
    out << " |";
    for (size_t i = 0; i < r.trace.count; ++i)
        out << ' ' << r.trace.sizes[i];
    return out.str();
}
void reload(Fixture &r, bool enabled) {
    Client client(r, true);
    auto opt = options();
    uint8_t *buffer = nullptr;
    auto loader = [&](AvsArenaSpan span) {
        if (buffer)
            CHECK(span.data == buffer);
        buffer = span.data;
        return opt;
    };
    Coin coin(
        r.descriptors, r.mutexes, r.events, r.tasks, r.heap, *client.primary, *client.registry,
        enabled ? settings() : node("ea3"), loader, [] { return false; }, true);
    if (!enabled) {
        CHECK(coin.reloadOptions(*client.primary, loader) == -15 && !buffer);
        return;
    }
    auto state = coin.state();
    CHECK(state.control && coin.rules().at(0).price == 300);
    opt.root.children[0].value = {0};
    opt.root.children[2].value = {0, 37};
    CHECK(coin.reloadOptions(*client.primary, loader) == 0);
    CHECK(coin.rules().size() == 1 && coin.rules().front().price == 37 &&
          coin.state().task == state.task);
    CHECK(client.primary->eventNameCount() == 1 && coin.state().control &&
          coin.slot(1).pending == 0);
    CHECK(coin.reloadOptions(*client.primary, [](AvsArenaSpan) { return std::nullopt; }) == 0);
    CHECK(!coin.state().optionsLoaded && coin.rules().empty());
    opt.root.children[1].value = {0};
    bool refused = false;
    try {
        coin.reloadOptions(*client.primary, loader);
    } catch (const Error &) {
        refused = true;
    }
    CHECK(refused && !coin.state().optionsLoaded && coin.rules().empty());
    opt = options();
    CHECK(coin.reloadOptions(*client.primary, loader) == 0 && coin.state().optionsLoaded);
    CHECK(coin.rules().front().price == 300 && client.primary->eventNameCount() == 1);
}
void test(Fixture &r) {
    reload(r, false);
    r.clean();
    reload(r, true);
    r.clean();
    auto row = run(r, settings(), options(), true, true);
    CHECK(row.find(" 3 1 1 1 1 73616d706c65:1:300 | 58 ") != row.npos);
    r.clean();
    CHECK(run(r, settings(), options(), false).find(" 3 1 1 0 1 ") != std::string::npos);
    r.clean();
    CHECK(run(r, settings(), {}, true).find(" 3 0 0 0 0 ") != std::string::npos);
    r.clean();
    CHECK(run(r, node("ea3"), {}, true).find(" 0 0 0 0 0 0 |") != std::string::npos);
    r.clean();
    for (unsigned n = 0; n < 11; ++n) {
        bool failed = false;
        try {
            Client client(r, true);
            auto cfg = settings();
            auto opt = options();
            if (n == 6)
                opt.root.children[1].value = {0};
            if (n == 7)
                opt.root.children[2].type = 4;
            if (n == 8)
                cfg.children[0].children.push_back(number("nr_vslot", 7, {255, 255, 255, 255}));
            if (n == 9)
                cfg.children[0].children.push_back(number("sz_opt_buf", 7, {0, 32, 0, 0}));
            if (n == 10)
                cfg.children.pop_back();
            Coin coin(
                r.descriptors, r.mutexes, r.events, r.tasks, r.heap, *client.primary,
                *client.registry, cfg, [&](AvsArenaSpan) { return opt; }, [] { return false; },
                true,
                [&](auto part) {
                    if (n == unsigned(part))
                        throw Error("cancelled");
                });
        } catch (const std::runtime_error &e) {
            if (n < 6)
                CHECK(std::string(e.what()) == "cancelled");
            failed = true;
        }
        CHECK(failed);
        r.clean();
    }
}
void readiness(Fixture &r, bool enabled, bool available, bool service) {
    Client client(r, true);
    Coin coin(
        r.descriptors, r.mutexes, r.events, r.tasks, r.heap, *client.primary, *client.registry,
        enabled ? settings() : node("ea3"), [](AvsArenaSpan) { return options(); },
        [&] { return available; }, service);
    const auto initial = coin.state();
    CHECK(!initial.test.pending && !initial.test.lastAdmission);
    CHECK(coin.resetPending() == (enabled ? 0 : -15));
    CHECK(coin.readTestWaitStatus() == 0);
    const auto first = pollOriginalTestReadiness(0, coin);
    // Only an outstanding abort can make the caller wait. An unavailable
    // service refuses the first call and the independent idle poll is zero.
    const auto admitted = enabled && available && service;
    CHECK(first.queueMainMenu && !first.normalizedStatus);
    const auto state = coin.state();
    CHECK(state.test.lastAdmission == (admitted ? 0 : -15) && !state.test.pending);
    CHECK(state.test.completions == unsigned(admitted));
    for (uint32_t n = 0; n < state.slotCount; ++n) {
        const auto slot = coin.slot(n);
        CHECK(slot.index == n && !slot.pending && !slot.state && slot.result == -1);
        CHECK(std::all_of(slot.commandStatus.begin(), slot.commandStatus.end(),
                          [&](int v) { return v == (admitted ? -22 : 0); }));
    }
    CHECK(pollOriginalTestReadiness(1, coin).queueMainMenu);
    CHECK(coin.state().test.completions == state.test.completions);
    coin.beginTestWait();
    CHECK(coin.state().test.pending == admitted);
    CHECK(coin.resetPending() == (enabled ? 0 : -15));
    CHECK(coin.state().test.pending == admitted && !coin.readTestWaitStatus());
    CHECK(coin.state().test.completions == 2 * unsigned(admitted));
    CHECK(coin.state().serviceChecks >= initial.serviceChecks && coin.state().task == initial.task);
}
void controls() {
    using Control = Coin::TestControl;
    unsigned flags, prior, busy, count, seed;
    while (std::cin >> flags >> prior >> busy >> count >> seed) {
        CHECK(flags < 16 && prior < 2 && busy < 2 && count > 0 && count <= 8);
        Control c;
        c.pending = prior != 0;
        Bytes slots(count * Control::slotBytes);
        for (size_t n = 0; n < slots.size(); ++n)
            slots[n] = uint8_t(37 * n + seed);
        auto apply = [&](Control::Operation op) {
            for (unsigned i = 0; i < count; ++i)
                Control::apply({slots.data() + i * Control::slotBytes, Control::slotBytes}, op);
        };
        const auto emit = [&] {
            std::cout << ' '
                      << property_wire::hex(
                             {reinterpret_cast<const char *>(slots.data()), slots.size()});
        };
        const auto rc = c.begin(flags & 1, flags & 2, flags & 4, flags & 8);
        std::cout << rc << ' ' << c.pending;
        auto poll = [&](bool active) {
            const auto action = c.poll(active);
            if (action == Control::Poll::completed)
                apply(Control::Operation::finishAbort);
            std::cout << ' ' << (action == Control::Poll::busy) << ' ' << c.pending;
            emit();
        };
        poll(busy != 0);
        poll(false);
        if (flags & 2)
            apply(Control::Operation::resetPending);
        std::cout << ' ' << ((flags & 2) ? 0 : -15);
        emit();
        std::cout << '\n';
    }
}
void batch(Fixture &r) {
    bool events, withOptions;
    while (std::cin >> events >> withOptions) {
        const auto cfg = property_wire::document(true);
        std::optional<PropertyDocument> opt;
        if (withOptions)
            opt = property_wire::document(true);
        try {
            std::cout << run(r, cfg.root, opt, events) << '\n';
        } catch (const Error &) {
            std::cout << "rejected\n";
        }
        r.clean();
    }
}
} // namespace
int main(int argc, char **argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--test-control") {
            controls();
            return 0;
        }
        Fixture r;
        if (argc == 2 && std::string(argv[1]) == "--batch") {
            batch(r);
            return 0;
        }
        test(r);
        for (unsigned mode = 0; mode < 8; ++mode) {
            readiness(r, mode & 1, mode & 2, mode & 4);
            r.clean();
        }
        std::cout << "PASS EA3 eacoin import, rules, slot records, tracker flag, idle service "
                     "transitions and rollback\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
