#include "PropertyWire.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsThreadLocal.hpp"
#include "rb/AvsXmlProperty.hpp"
#include "rb/Ea3Pos.hpp"
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {
using namespace rb;
void check(bool ok, int line) {
    if (!ok)
        throw std::runtime_error("EA3 POS assertion failed at line " + std::to_string(line));
}
#define CHECK(x) check(bool(x), __LINE__)
struct Owner {
    AvsDescriptors descriptors{128};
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
struct Fixture : Owner {
    AvsBootConfigImage image = [] {
        auto cfg = importAvsBootConfig();
        cfg[88] = 2;
        return cfg;
    }();
    AvsThreadBootstrapPlan plan = planAvsThreadBootstrap(image, 3);
    AvsNativeWorkerPool workers{plan, mutexes};
    AvsTasks tasks{descriptors, workers, plan};
    AvsResourcePool events{descriptors, 24, 8};
    AvsArena arena{0x100000};
    AvsBlockHeap heap{descriptors, mutexes, arena.tail(), AvsBlockHeap::Kind::privateHeap};
    Ea3PrimaryClient start(bool pcbevent) {
        Ea3ClientSetup::Arguments args{};
        args.text[0] = "00";
        args.text[10] = "ascii";
        args.words[5] = 256;
        return Ea3PrimaryClient(descriptors, mutexes, events, tasks, heap, args, pcbevent,
                                [] { return uint64_t(1000); });
    }
    void clean() {
        CHECK(!heap.usage().usedBytes && heap.usage().allocations == heap.usage().releases);
        CHECK(events.freeCount() == 8 && mutexes.available() == 15 &&
              tasks.freeCount() == plan.threadCount);
    }
};
Property node(const char *name, std::vector<Property> children = {}) {
    Property n;
    n.name = name;
    n.children = std::move(children);
    return n;
}
Property text(const char *name, std::string_view value) {
    auto n = node(name);
    n.type = 11;
    n.value.assign(value.begin(), value.end());
    n.value.push_back(0);
    return n;
}
Property numeric(const char *name, uint8_t value) {
    auto n = node(name);
    n.type = 3;
    n.value = {value};
    return n;
}
Property cfg() {
    return node(
        "ea3",
        {node("pos",
              {node("coin", {text("freeplay_ref", "/coin/free"),
                             node("start", {text("type", "consume"), text("event", "test.start"),
                                            text("credit_ref", "/coin/price"),
                                            text("player_ref", "/coin/p")}),
                             node("input", {text("type", "throw"), text("src", "coin"),
                                            text("event", "test.input"), numeric("slot", 1),
                                            text("player_ref", "/coin/p"),
                                            text("coin_credit_ref", "/coin/ratio")}),
                             node("service", {text("type", "throw"), text("src", "service"),
                                              text("event", "test.service"),
                                              text("coin_event", "/coin/input")})})})});
}
PropertyDocument options() {
    PropertyDocument doc;
    doc.root = node(
        "coin", {numeric("free", 0), numeric("price", 2), numeric("p", 1), numeric("ratio", 8)});
    return doc;
}
void checks(Fixture &r) {
    auto root = cfg();
    auto opt = options();
    {
        auto client = r.start(true);
        auto stat = packedPropertyStat(root.children[0].children[0]);
        CHECK(stat.nodes == 19 && stat.arenaBytes % 8 == 0);
        Ea3Pos pos(r.descriptors, r.mutexes, r.heap, client, root, 1, 10240,
                   [&](AvsArenaSpan area) {
                       CHECK(area.size == 10240);
                       return opt;
                   });
        CHECK(pos.canConsume("/coin/start") == false);
        CHECK(!pos.canConsume("/coin/input").has_value());
        CHECK(!pos.canConsume("/coin/absent").has_value());
        CHECK(!pos.postLocal("/coin/start") && !pos.postLocal("/coin/absent"));
        CHECK(!pos.balance("/coin/start") && !pos.balance("/coin/absent"));
        CHECK(pos.postLocal("/coin/input") && !pos.credits(1));
        CHECK(pos.balance("/coin/input")->coins == 1 && !pos.balance("/coin/input")->credits);
        CHECK(pos.postLocal("/coin/service") && pos.credits(1) == 1);
        CHECK(!pos.balance("/coin/input")->coins && pos.balance("/coin/input")->credits == 1);
        CHECK(!pos.postLocal("/coin/start") && pos.credits(1) == 1);
        CHECK(pos.postLocal("/coin/input") && pos.postLocal("/coin/input"));
        CHECK(pos.credits(1) == 2 && pos.canConsume("/coin/start") == true);
        CHECK(pos.postLocal("/coin/start") && !pos.credits(1));
        CHECK(!pos.postLocal("/coin/start"));
        CHECK(pos.slotCapacity() == 2 && !pos.freeplaySetting() && pos.rules().size() == 3);
        CHECK(pos.slot(1).player == 1 && pos.slot(1).fromCoins == 2 && pos.slot(1).toCredits == 1);
        CHECK(pos.rules()[0].credits == 2 && pos.rules()[0].player == 1 &&
              pos.rules()[2].slots[0] == 1);
        CHECK(client.eventNameCount() == 3 && client.eventName(2) == "test.service");
        CHECK(client.registerEventName("test.start") && client.eventNameCount() == 3);
        for (unsigned i = 0; i < 66; ++i)
            CHECK(client.registerEventName("name" + std::to_string(i)));
        CHECK(client.eventNameCount() == 69 && client.eventName(68) == "name65" &&
              client.eventName(0) == "test.start");
        // The doubled table can leave a hole at the low end. Fill all
        // remaining extents, not just the largest contiguous one.
        std::vector<AvsBlockHeap::Lease> pressure;
        for (int32_t block = 1 << 19; block >= 64; block /= 2) {
            while (auto *p = static_cast<uint8_t *>(r.heap.allocatePrivate(block)))
                pressure.emplace_back(p, AvsBlockHeap::Free{&r.heap});
        }
        CHECK(r.heap.usage().usedBytes == r.heap.geometry().payloadBytes);
        CHECK(!client.registerEventName("overflow") && client.eventNameCount() == 69);
    }
    r.clean();
    {
        auto client = r.start(false);
        Ea3Pos pos(r.descriptors, r.mutexes, r.heap, client, root, 1, 10240,
                   [&](AvsArenaSpan) { return opt; });
        CHECK(pos.unregisteredNames() == 3 && !client.eventNameCount());
    }
    r.clean();
    {
        auto client = r.start(true);
        auto free = opt;
        free.root.children[0].value[0] = 1;
        Ea3Pos pos(r.descriptors,r.mutexes,r.heap,client,root,1,10240,
                   [&](AvsArenaSpan){ return free; });
        CHECK(pos.canConsume("/coin/start") == true && pos.postLocal("/coin/start"));
        CHECK(pos.postLocal("/coin/input") && !pos.balance("/coin/input")->coins);
        CHECK(!pos.credits(1));
    }
    r.clean();
    for (unsigned failure = 0; failure < 11; ++failure) {
        bool rejected = false;
        try {
            auto client = r.start(true);
            auto damaged = opt;
            auto test = root;
            auto &rules = test.children[0].children[0].children;
            if (failure == 0)
                damaged.root.children[2].value[0] = 0;
            if (failure == 1)
                damaged.root.children[3].value[0] = 33;
            if (failure == 2)
                rules[3].children[3] = text("coin_event", "/coin/start");
            if (failure == 3)
                rules[1].children[0] = text("type", "unsupported");
            if (failure == 4)
                rules[2].children[3] = numeric("slot", 2);
            if (failure == 5)
                rules[0] = text("freeplay_ref", "/coin/missing");
            if (failure == 6)
                damaged.root.children[1].type = 52;
            const unsigned slots = failure == 7 ? 255 : 1;
            const unsigned capacity = failure == 8 ? UINT32_MAX : (failure == 10 ? 863 : 10240);
            Ea3Pos pos(r.descriptors, r.mutexes, r.heap, client, test, slots, capacity,
                       [&](AvsArenaSpan) -> std::optional<PropertyDocument> {
                           if (failure == 9)
                               return {};
                           return damaged;
                       });
        } catch (const Error &) {
            rejected = true;
        }
        CHECK(rejected);
        r.clean();
    }
}
using property_wire::document;
using property_wire::hex;
using property_wire::unhex;
std::string statRow(const AvsPropertyStat &s) {
    std::ostringstream out;
    out << s.arenaBytes << ' ' << s.nodes << ' ' << s.externalBytes << ' ' << s.nameBytes << ' '
        << s.encodedNames << ' ' << s.encodedValues;
    return out.str();
}
std::string posRow(Fixture &r, bool enabled, unsigned slots, unsigned capacity,
                   const Property &root, PropertyDocument options) {
    auto client = r.start(enabled);
    Ea3Pos pos(r.descriptors, r.mutexes, r.heap, client, root, slots, capacity,
               [&](AvsArenaSpan) { return std::move(options); });
    std::ostringstream out;
    out << statRow(pos.configStat()) << ' ' << unsigned(pos.slotCapacity()) << ' '
        << unsigned(pos.freeplaySetting());
    for (size_t i = 0; i < pos.slotCapacity(); ++i) {
        auto row = pos.slot(i);
        out << ' ' << unsigned(row.player) << ':' << unsigned(row.fromCoins) << ':'
            << unsigned(row.toCredits);
    }
    out << ' ' << client.eventNameCount();
    for (size_t i = 0; i < client.eventNameCount(); ++i)
        out << ' ' << hex(client.eventName(i));
    out << ' ' << pos.rules().size();
    for (const auto &rule : pos.rules()) {
        out << ' ' << unsigned(rule.kind) << ':' << hex(rule.event) << ':' << unsigned(rule.player)
            << ':' << unsigned(rule.credits);
        for (unsigned i = 0; i < rule.slotCount; ++i)
            out << ':' << unsigned(rule.slots[i]);
    }
    return out.str();
}
void batch(Fixture &r) {
    char op;
    while (std::cin >> op) {
        if (op == 'Q') {
            std::cout << statRow(packedPropertyStat(document(true).root)) << '\n';
            continue;
        }
        CHECK(op == 'P');
        bool enabled;
        unsigned slots, capacity;
        CHECK(std::cin >> enabled >> slots >> capacity);
        auto cfg = document(true), opt = document(false);
        try {
            std::cout << posRow(r, enabled, slots, capacity, cfg.root, std::move(opt)) << '\n';
        } catch (const Error &) {
            std::cout << "ERROR\n";
        }
        r.clean();
    }
}
} // namespace
int main(int argc, char **argv) {
    try {
        Fixture fixture;
        if (argc == 2 && std::string(argv[1]) == "--batch") {
            batch(fixture);
            return 0;
        }
        checks(fixture);
        std::cout
            << "PASS EA3 POS configuration, event references, slots, table growth and cleanup\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
