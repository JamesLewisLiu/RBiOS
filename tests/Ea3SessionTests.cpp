#include "rb/AvsConfigImport.hpp"
#include "rb/AvsThreadLocal.hpp"
#include "rb/Ea3Bootstrap.hpp"
#include <iostream>
#include <sstream>
#include <stdexcept>

using namespace rb;
namespace {
void check(bool ok, int line) {
    if (!ok)
        throw std::runtime_error("EA3 session assertion failed at line " + std::to_string(line));
}
#define CHECK(x) check(bool(x), __LINE__)
struct Owner {
    AvsDescriptors descriptors{160};
    AvsMutexes mutexes{descriptors, 24};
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
struct Rig : Owner {
    AvsBootConfigImage config = [] {
        auto b = importAvsBootConfig();
        b[88] = 2;
        return b;
    }();
    AvsThreadBootstrapPlan plan = planAvsThreadBootstrap(config, 3);
    AvsNativeWorkerPool workers{plan, mutexes};
    AvsTasks tasks{descriptors, workers, plan};
    AvsArena arena{0x20000};
    AvsBlockHeap heap{descriptors, mutexes, arena.tail(), AvsBlockHeap::Kind::privateHeap};
    AvsResourcePool events{descriptors, 24, 4};
    void clean() {
        CHECK(!heap.usage().usedBytes && mutexes.available() == 23 && events.freeCount() == 4);
        CHECK(tasks.freeCount() == plan.threadCount);
    }
};
Property node(std::string name, std::vector<Property> children = {}) {
    Property p;
    p.name = std::move(name);
    p.children = std::move(children);
    return p;
}
Property str(std::string name, std::string_view value) {
    auto p = node(std::move(name));
    p.type = 11;
    p.value.assign(value.begin(), value.end());
    p.value.push_back(0);
    return p;
}
Property word(std::string name, uint32_t v) {
    Property p = node(std::move(name));
    p.type = 7;
    p.value = {uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)};
    return p;
}
Property root(std::string_view group = {}) {
    return node("ea3", {node("soft", {str("model", "MBR"), str("dest", "J"), str("spec", "A"),
                                      str("rev", "A"), str("ext", "2019121100")}),
                        node("id", {str("pcbid", "0A"), str("hardid", "fixture"),
                                    str("softid", "soft"), str("accountid", "fixture")}),
                        node("sidmgr", {str("cardgid", group)})});
}
std::optional<PropertyDocument> backup(AvsArenaSpan span, int miss) {
    CHECK(span.data && span.size == 1456);
    if (miss == 9)
        return std::nullopt;
    PropertyDocument doc;
    doc.root = node("keepalive");
    unsigned index = 0;
    for (auto key : {"server", "center", "router"}) {
        auto address = word("addr", 0xc000020a + index);
        address.type = 12;
        auto p = node(key, {address, word("short_interval", 1300 + index),
                            word("long_interval", 5100 + index)});
        if (miss >= 0 && unsigned(miss / 3) == index)
            p.children.erase(p.children.begin() + miss % 3);
        doc.root.children.push_back(std::move(p));
        ++index;
    }
    return doc;
}
std::string hex(std::string_view value) {
    constexpr char alphabet[] = "0123456789abcdef";
    std::string result;
    for (unsigned char c : value) {
        result += alphabet[c >> 4];
        result += alphabet[c & 15];
    }
    return result.empty() ? "-" : result;
}
std::string unhex(std::string_view text) {
    std::string s;
    if (text == "-")
        return s;
    for (size_t i = 0; i < text.size(); i += 2)
        s += char(std::stoul(std::string(text.substr(i, 2)), nullptr, 16));
    return s;
}
void keepalive(Rig &r) {
    uint64_t clock = 11;
    auto loader = [](AvsArenaSpan area) { return backup(area, -1); };
    {
        Ea3Keepalive service(
            r.descriptors, r.mutexes, r.events, r.heap, false, [&] { return clock++; }, loader);
        auto state = service.state();
        CHECK(state.started == 11 && state.restored && state.peers.size() == 3);
        CHECK(state.peers.front().name == "router" && state.peers.front().slot == 28 &&
              state.peers.back().slot == 30);
        CHECK(state.peers.back().address == 0x0a0200c0u && state.peers[1].shortInterval == 1301);
        CHECK(!service.add("router", 0, 1, 1) && !service.add("bad", 0, 0, 1) &&
              !service.add("bad", 0, 2, 1));
        for (unsigned i = 0; i < 28; ++i)
            CHECK(service.add("test" + std::to_string(i), 0, 1, 2));
        CHECK(!service.add("extra", 0, 1, 1));
        auto token = state.peers.back().token;
        CHECK(!service.remove(state.mutex));
        CHECK(service.remove(token) && !service.remove(token) && !r.descriptors.lookup(token));
        CHECK(service.add("replacement", 0, 1, 1) && service.state().peers.front().slot == 30);
    }
    r.clean();
    for (int miss = 0; miss <= 9; ++miss) {
        Ea3Keepalive service(
            r.descriptors, r.mutexes, r.events, r.heap, false, [&] { return clock++; },
            [=](AvsArenaSpan area) { return backup(area, miss); });
        auto s = service.state();
        CHECK(!s.restored && s.peers.size() == 3);
        for (const auto &peer : s.peers)
            CHECK(!peer.address && peer.shortInterval == 1000 && peer.longInterval == 5000);
    }
    bool rejected = false;
    try {
        Ea3Keepalive service(
            r.descriptors, r.mutexes, r.events, r.heap, true, [&] { return clock++; }, loader);
    } catch (const Error &) {
        rejected = true;
    }
    CHECK(rejected);
    r.clean();
    {
        Ea3Keepalive service(r.descriptors, r.mutexes, r.events, r.heap, false,
                             [&] { return clock++; }, {});
        r.descriptors.cleanupType(16);
        CHECK(service.state().peers.empty());
    }
    r.clean();
}
void session(Rig &r) {
    CHECK(Ea3Session::cardGroup(root()) == "MBR" &&
          Ea3Session::cardGroup(root("test:a_b")) == "test:a_b");
    auto bad = root("bad group");
    bool failed = false;
    try {
        Ea3Session s(bad, r.descriptors, r.mutexes, r.events, r.tasks);
    } catch (const Error &) {
        failed = true;
    }
    CHECK(failed);
    r.clean();
    {
        AvsResourcePool single(r.descriptors, 24, 1);
        failed = false;
        try {
            Ea3Session s(root(), r.descriptors, r.mutexes, single, r.tasks);
        } catch (const std::runtime_error &) {
            failed = true;
        }
        CHECK(failed && single.freeCount() == 1);
    }
    r.clean();
    Ea3Session::Handles h{};
    {
        Ea3Session s(root(), r.descriptors, r.mutexes, r.events, r.tasks);
        h = s.handles();
        CHECK(h.wake != h.completion && s.group() == "MBR");
        for (auto id : {h.task, h.wake, h.completion, h.mutex})
            CHECK(r.descriptors.lookup(id));
        CHECK(r.events.freeCount() == 2 && r.tasks.freeCount() + 1 == r.plan.threadCount);
        for (int i = 0; i < 3; ++i)
            CHECK(s.wakeAndWait(3000));
    }
    for (auto id : {h.task, h.wake, h.completion, h.mutex})
        CHECK(!r.descriptors.lookup(id));
    r.clean();
}
void metadata(Rig &r) {
    AvsBootEnvironment env(r.heap, false);
    Ea3ClientSetup s;
    const auto image = importEa3Fields(root());
    s.configure(image);
    s.startServices(r.descriptors, r.mutexes, env);
    s.startFacility(r.descriptors, r.mutexes, image);
    CHECK(s.info().at(0) == "AVS2" && s.info().at(1) == "2.15.8 r6631" && s.encoding() == "ascii");
    CHECK(!s.addInfo("bad name", "x") && !s.addInfo("ok", "x?y"));
    CHECK(s.addInfo("a_b", "one:/two.3 @x"));
    const auto remaining = s.info().remaining();
    CHECK(!s.addInfo("item", std::string(1976, 'a')) && s.info().remaining() == remaining &&
          s.info().count() == 4);
    const auto args = s.arguments(image);
    CHECK(args.text[4] == "MBR:J:A:A:2019121100" && args.words[12] == 4096 &&
          args.words[13] == 60000);
    CHECK(!s.facilityString("location/id", 9));
    CHECK(!s.facilityCalendar());
    CHECK(!s.facilityNumber(6, "portfw/privateport"));
    auto port = node("privateport");
    port.type = 5;
    port.value = {0x12, 0x34};
    auto ip = node("globalip");
    ip.type = 12;
    ip.value = {192, 0, 2, 99};
    s.publishFacility(node("facility", {node("portfw", {port, ip})}));
    CHECK(s.facilityNumber(6, "portfw/privateport") == 0x1234);
    CHECK(s.facilityNumber(9, "portfw/globalip") == 0x630200c0u);
    CHECK(!s.facilityNumber(6, "portfw/globalip") && !s.facilityNumber(9, "portfw/globalport"));
    const Ea3ClientSetup::Calendar dates{{2026, 2, 0, 7}};
    s.publishFacility(node("facility", {node("example", {str("label", "test"), word("count", 1)})}),
                      dates);
    CHECK(s.facilityCalendar() == dates);
    CHECK(s.facilityString("example/label", 5) == "test");
    CHECK(!s.facilityString("example/label", 4) && !s.facilityString("example/count", 5));
    CHECK(!s.facilityString("location/id", 9));
    s.releaseFacility();
    CHECK(!s.facilityString("example/label", 5) && !s.facilityCalendar());
    s.releaseServices();
    s.clearLocalTag();
    CHECK(!s.localTag() && !s.info().count());
}
std::string keepaliveBatch(Rig &r, bool product, int miss, unsigned capacity) {
    std::vector<uint32_t> fillers;
    while (const auto token = r.descriptors.allocate(11, nullptr, 0))
        fillers.push_back(token);
    for (unsigned i = 0; i < 2 + capacity; ++i) {
        r.descriptors.release(fillers.back());
        fillers.pop_back();
    }
    uint64_t time = 1000;
    std::ostringstream out;
    try {
        Ea3Keepalive service(
            r.descriptors, r.mutexes, r.events, r.heap, product, [&] { return time++; },
            [=](AvsArenaSpan span) { return backup(span, miss); });
        auto s = service.state();
        out << s.started << ' ' << s.restored << ' ' << s.peers.size() << ' '
            << r.heap.usage().usedBytes;
        for (const auto &peer : s.peers)
            out << ' ' << peer.slot << ' ' << peer.name << ' ' << peer.address << ' '
                << peer.shortInterval << ' ' << peer.longInterval << ' ' << peer.started;
    } catch (const Error &) {
        out << "ERROR";
    }
    for (auto id : fillers)
        r.descriptors.release(id);
    return out.str();
}
std::string setupBatch(Rig &r, unsigned flags, uint32_t seed) {
    auto cfg = root(flags & 1 ? "group:1" : "");
    auto image = importEa3Fields(cfg);
    for (unsigned i = 0; i < 5; ++i)
        image[424 + i] = ((flags >> i) & 1) ? uint8_t(7 + i) : 0;
    for (size_t i = 0; i < 12; ++i) {
        const auto pos = i < 2 ? 332 + 4 * i : 432 + 4 * (i - 2);
        const uint32_t word = seed + uint32_t(i) * 31;
        for (size_t j = 0; j < 4; ++j)
            image[pos + j] = uint8_t(word >> (8 * j));
    }
    AvsBootEnvironment env(r.heap, false);
    Ea3Session session(cfg, r.descriptors, r.mutexes, r.events, r.tasks);
    CHECK(session.wakeAndWait(3000));
    Ea3ClientSetup setup;
    setup.configure(image);
    setup.startServices(r.descriptors, r.mutexes, env);
    setup.startFacility(r.descriptors, r.mutexes, image);
    std::ostringstream row;
    row << hex(session.group());
    for (auto flag : setup.options())
        row << ' ' << flag;
    row << ' ' << setup.localTag() << ' ' << hex(setup.info().at(0)) << ' '
        << hex(setup.info().at(1)) << ' ' << hex(setup.encoding());
    const auto args = setup.arguments(image);
    for (auto value : args.text)
        row << ' ' << hex(value);
    for (auto word : args.words)
        row << ' ' << word;
    return row.str();
}
void batch(Rig &r) {
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream in(line);
        char mode;
        in >> mode;
        if (mode == 'K') {
            bool product;
            int miss;
            unsigned limit;
            in >> product >> miss >> limit;
            std::cout << keepaliveBatch(r, product, miss, limit) << '\n';
        } else if (mode == 'S') {
            std::string group;
            in >> group;
            try {
                std::cout << hex(Ea3Session::cardGroup(root(unhex(group)))) << '\n';
            } catch (const Error &) {
                std::cout << "ERROR\n";
            }
        } else if (mode == 'P') {
            unsigned flags;
            uint32_t seed;
            in >> flags >> seed;
            std::cout << setupBatch(r, flags, seed) << '\n';
        } else
            throw Error("Unexpected EA3 session command");
        r.clean();
    }
}
} // namespace
int main(int argc, char **argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--batch") {
            Rig r;
            batch(r);
            return 0;
        }
        {
            Rig r;
            keepalive(r);
        }
        {
            Rig r;
            session(r);
            metadata(r);
            r.clean();
        }
        std::cout << "PASS EA3 keepalive backup, peer descriptors, idle session worker and client "
                     "inputs\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
