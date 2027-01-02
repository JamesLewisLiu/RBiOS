#include "PropertyWire.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsEvent.hpp"
#include "rb/AvsStringBuffer.hpp"
#include "rb/AvsThreadLocal.hpp"
#include "rb/Ea3Bootstrap.hpp"
#include <atomic>
#include <chrono>
#include <future>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <thread>

using namespace rb;
namespace {
void check(bool ok, int line) {
    if (!ok)
        throw std::runtime_error("EA3 service-list assertion failed at line " +
                                 std::to_string(line));
}
#define CHECK(x) check(bool(x), __LINE__)
using Input = Ea3Xrpc::ServiceListInput;
using List = Ea3ServiceList;
struct Owner {
    AvsDescriptors descriptors{160};
    AvsMutexes mutexes{descriptors, 32};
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
    AvsBootConfigImage image = [] {
        auto config = importAvsBootConfig();
        config[88] = 2;
        return config;
    }();
    AvsThreadBootstrapPlan plan = planAvsThreadBootstrap(image, 3);
    AvsNativeWorkerPool workers{plan, mutexes};
    AvsTasks tasks{descriptors, workers, plan};
    AvsSynchronizationPools sync{descriptors, image};
    AvsArena arena{0x40000};
    AvsBlockHeap heap{descriptors, mutexes, arena.tail(), AvsBlockHeap::Kind::privateHeap};
    uint32_t now = 123;
    AvsAlarms alarms{descriptors, 2, plan.semaphoreLimit, [this] { return now; }};
    List open(const Input &input, List::Resolver resolver = {}) {
        return List(descriptors, mutexes, sync, heap, tasks, alarms, input, std::move(resolver));
    }
    auto messages() {
        return Ea3MessageBuffer::create(descriptors, mutexes, heap);
    }
    void clean() {
        CHECK(!heap.usage().usedBytes && mutexes.available() == 31 &&
              !sync.event().statistics().active);
        // A destroy during the manual dispatch epoch retires the alarm;
        // the next dispatch pass must reclaim it without firing it again.
        if (alarms.state().used)
            CHECK(alarms.poll() == 0);
        CHECK(tasks.freeCount() == plan.threadCount && !alarms.state().used);
    }
};
void eventTests(Rig &r) {
    auto &d = r.descriptors;
    auto &pool = r.sync.event();
    AvsEvent event(d, pool);
    CHECK(((event.token() >> 17) & 63) == 6 && pool.statistics().active == 1);
    CHECK(event.signal(1) && event.signal(4));
    uint32_t value = 19;
    CHECK(event.wait(3, 0, &value, 3) == AvsEvent::timeout && !value);
    CHECK(!event.wait(3, AvsEvent::any, &value, 20) && value == 1);
    CHECK(!event.wait(4, 0, &value, 20) && value == 4);
    auto unbound = std::async(std::launch::async, [&] { return event.wait(8, 0, &value, 1); });
    CHECK(unbound.get() == AvsEvent::unbound && value == 4);
    auto consumer = std::async(std::launch::async, [&] {
        const auto id = reinterpret_cast<uintptr_t>(&event);
        AvsThreadLocal::bind(id);
        uint32_t got = 0;
        auto status = event.wait(12, AvsEvent::clearAll, &got, 3000);
        AvsThreadLocal::unbind(id);
        return status ? 0u : got;
    });
    CHECK(event.signal(13) && consumer.get() == 12);
    CHECK(event.wait(1, 0, &value, 2) == AvsEvent::timeout);
    CHECK(!d.release(event.token()) && !event.token() && !event.signal(1));
    value = 19;
    CHECK(event.wait(1, 0, &value) == AvsEvent::invalid && value == 19);
    AvsResourcePool single(d, 24, 1);
    AvsEvent e(d, single);
    bool noSlot = false;
    try {
        AvsEvent other(d, single);
    } catch (const std::runtime_error &) {
        noSlot = true;
    }
    CHECK(noSlot);
    AvsDescriptors limited(1);
    AvsResourcePool only(limited, 24, 1);
    bool noToken = false;
    try {
        AvsEvent other(limited, only);
    } catch (const std::runtime_error &) {
        noToken = true;
    }
    CHECK(noToken && only.freeCount() == 1);
}
void stringTests() {
    uint8_t bytes[32]{};
    AvsStringBuffer buf({bytes, sizeof(bytes)});
    CHECK(!buf.count() && buf.remaining() == 16);
    CHECK(buf.append("a") == 0 && buf.append("b") == 1 && buf.at(0) == "a" && buf.at(1) == "b");
    CHECK(buf.append("") == -1 && buf.count() == 2);
    buf.rewind(1);
    CHECK(buf.remaining() == 14 && buf.append("z") == 1 && buf.at(1) == "z");
    buf.clear();
    CHECK(buf.append("12345678") == -1 && buf.append("1234567") == 0);
    CHECK(buf.at(0) == "1234567");
}
struct Notify {
    unsigned hits = 0;
    bool keep = true;
    List::Endpoint last{};
    static bool call(const List::Endpoint &url, void *context) {
        auto &self = *static_cast<Notify *>(context);
        ++self.hits;
        self.last = url;
        return self.keep;
    }
};
void serviceTests(Rig &r) {
    CHECK(List::resolve("127.0.0.1") == 0x0100007fu && List::resolve("1..3.") == 0x00030001u);
    CHECK(!List::resolve("a.invalid") && !List::resolve("192.168.1.256") &&
          !List::resolve("1.2.3"));
    List::State first{};
    {
        auto list = r.open({2048, "https://site.invalid/path", 2, 1});
        first = list.state();
        CHECK(first.revision == 1 && first.scans == 1 && first.retries == 1 &&
              first.retryMilliseconds == 10000);
        CHECK(first.records.size() == 1 && first.records[0].host == "site.invalid" &&
              !list.lookup("services"));
        CHECK(r.tasks.freeCount() + 1 == r.plan.threadCount &&
              r.sync.event().statistics().active == 1);
        CHECK(r.alarms.state().minimum == r.now + 3600000 &&
              r.heap.usage().usedBytes == 4096 + 128);
        Notify a, b, c;
        CHECK(list.watch("facility", Notify::call, &a) && list.watch("facility", Notify::call, &b));
        CHECK(!list.watch("site", Notify::call, &c));
        b.keep = false;
        const std::vector<List::Item> items = {{"facility", "https://127.0.0.1:8181/a/"},
                                               {"facility.c", "http://127.0.0.1/?v=3"},
                                               {"ignored", "bad"},
                                               {"facility", "http://1.1.1.1/"}};
        list.publish(items);
        CHECK(list.waitForScan(2, 3000));
        CHECK(a.hits == 1 && b.hits == 1 && a.last.path == "/a/" && a.last.address == 0x0100007fu);
        CHECK(a.last.options == "v=3" && a.last.port == 8181 && a.last.protocol == "https");
        CHECK(list.state().watchers == 1 && list.state().records.size() == 4);
        CHECK(list.watch("facility", Notify::call, &a) && a.hits == 2);
        list.unwatch("facility", Notify::call, &a);
        CHECK(!list.state().watchers);
        CHECK(!list.watch("facility", Notify::call, &b) && b.hits == 2 && !list.state().watchers);
        CHECK(!list.lookup("Facility"));
        for (uint64_t i = 1; i <= 7; ++i) {
            r.now += 3600000;
            CHECK(r.alarms.poll() == 1 && list.waitForScan(i + 2, 3000));
            const auto state = list.state();
            CHECK(state.expirations == i &&
                  state.retryMilliseconds == List::retryDelay(uint32_t(i + 1)));
        }
        CHECK(list.state().retryMilliseconds == 180000);
        list.publish(std::vector<List::Item>(33, {"other", "http://127.0.0.1/"}));
        CHECK(list.waitForScan(10, 3000) && list.state().records.size() == 32);
        list.publish({});
        CHECK(list.waitForScan(11, 3000) && list.state().remaining == first.remaining);
    }
    {
        auto list = r.open({2048, "https://Cabinet.invalid:8443/entry", 2, 1});
        const std::vector<List::Item> routes = {{"pcbtracker","https://cabinet.invalid:8443/tracker/"},
            {"wrongport","https://cabinet.invalid:8080/"},
            {"other","https://cabinet.invalid.other:8443/"},
            {"plain","http://cabinet.invalid:8443/"},
            {"numeric","https://192.0.2.3:8443/"}};
        list.publish(routes,0x110200c0);
        CHECK(list.waitForScan(2,3000));
        CHECK(list.lookup("services") && list.lookup("services")->address==0x110200c0);
        CHECK(list.lookup("pcbtracker") && list.lookup("pcbtracker")->address==0x110200c0);
        CHECK(!list.lookup("wrongport") && !list.lookup("other") && !list.lookup("plain"));
        CHECK(list.lookup("numeric") && list.lookup("numeric")->address==0x030200c0);
        list.publish({routes.front()},0x120200c0);
        CHECK(list.waitForScan(3,3000));
        CHECK(list.lookup("pcbtracker") && list.lookup("pcbtracker")->address==0x120200c0);
        CHECK(!list.state().retries);
        list.publish(routes);
        CHECK(list.waitForScan(4,3000) && !list.lookup("pcbtracker") && !list.lookup("services"));
    }
    {
        auto list = r.open({2048, "http://192.0.2.2/custom/", 2, 1});
        list.publish({{"pcbtracker","http://cabinet.invalid/"}},0x110200c0);
        CHECK(list.lookup("services")->address==0x020200c0 && !list.lookup("pcbtracker"));
    }
    for (auto token : {first.mutex, first.event, first.task, first.alarm, first.notifyPool})
        CHECK(!r.descriptors.lookup(token));
    r.clean();
    {
        std::atomic<unsigned> attempts{};
        auto list = r.open({2048, "http://fixture.invalid/", 8, 0},
                           [&](std::string_view) -> std::optional<uint32_t> {
                               if (++attempts == 3)
                                   return 0x0100007fu;
                               return std::nullopt;
                           });
        CHECK(attempts == 2 && !list.lookup("services"));
        r.now += 3600000;
        CHECK(r.alarms.poll() == 1 && list.waitForScan(2, 3000));
        CHECK(list.lookup("services") && list.state().retries == 0 &&
              !list.state().retryMilliseconds);
        r.now += 3600000;
        CHECK(r.alarms.poll() == 1 && list.waitForScan(3, 3000));
        CHECK(list.lookup("services") && list.state().retries == 1);
    }
    r.clean();
    {
        auto list = r.open({128, "http://127.0.0.1/", 1, 0});
        auto before = list.state();
        list.publish({{"dropped", "https://127.0.0.1/" + std::string(90, 'a')}});
        CHECK(list.waitForScan(2, 3000) && list.state().remaining == before.remaining &&
              list.state().records.size() == 1);
    }
    r.clean();
    for (int mode = 0; mode < 3; ++mode) {
        bool failed = false;
        try {
            auto list =
                r.open({2048, "http://fixture.invalid/", uint8_t(mode == 0 ? 0 : 1), 1},
                       [&](std::string_view) -> std::optional<uint32_t> {
                           if (mode == 1 || (mode == 2 && AvsThreadLocal::currentDescriptor()))
                               throw Error("resolver fixture failure");
                           return std::nullopt;
                       });
        } catch (const std::exception &) {
            failed = true;
        }
        CHECK(failed);
        r.clean();
    }
    {
        auto pressure = r.heap.reservePrivate(int32_t(r.heap.geometry().payloadBytes - 4096));
        bool failed = false;
        try {
            auto list = r.open({2048, "http://site.invalid/", 8, 1});
        } catch (const std::runtime_error &) {
            failed = true;
        }
        CHECK(failed);
    }
    r.clean();
    {
        auto firstAlarm = r.alarms.create([](uint64_t) { return true; });
        auto secondAlarm = r.alarms.create([](uint64_t) { return true; });
        CHECK(firstAlarm > 0 && secondAlarm > 0);
        r.alarms.set(firstAlarm, 1000);
        r.alarms.set(secondAlarm, 1000);
        auto list = r.open({2048, "http://127.0.0.1/", 8, 1});
        CHECK(!list.state().alarm && list.state().scans == 1);
        r.alarms.destroy(firstAlarm);
        r.alarms.destroy(secondAlarm);
    }
    r.clean();
}
void staleLookup(Rig &r) {
    std::promise<void> entered, released;
    auto release = released.get_future();
    std::atomic<bool> pause{false};
    auto list =
        r.open({2048, "http://127.0.0.1/", 8, 1}, [&](std::string_view) -> std::optional<uint32_t> {
            if (AvsThreadLocal::currentDescriptor() && !pause.exchange(true)) {
                entered.set_value();
                release.wait_for(std::chrono::seconds(4));
                return 0x0100007fu;
            }
            return std::nullopt;
        });
    list.publish({{"service", "http://old.invalid/"}});
    CHECK(entered.get_future().wait_for(std::chrono::seconds(3)) == std::future_status::ready);
    list.publish({{"service", "http://192.0.2.1/"}});
    released.set_value();
    CHECK(list.waitForScan(3, 3000));
    CHECK(list.lookup("service") && list.lookup("service")->address == 0x010200c0u);
}
void deferredExpiry(Rig &r) {
    // The dispatcher has selected both callbacks. Close the service before
    // it reaches the second one, then let that callback run on the old epoch.
    std::promise<void> entered, release;
    auto ready = release.get_future();
    const auto guard = r.alarms.create([&](uint64_t) {
        entered.set_value();
        ready.wait_for(std::chrono::seconds(4));
        return false;
    });
    CHECK(guard > 0 && !r.alarms.set(guard, 3600000));
    std::future<size_t> poll;
    {
        auto list = r.open({2048, "http://127.0.0.1/", 2, 0});
        r.now += 3600000;
        poll = std::async(std::launch::async, [&] { return r.alarms.poll(); });
        CHECK(entered.get_future().wait_for(std::chrono::seconds(3)) == std::future_status::ready);
    }
    release.set_value();
    CHECK(poll.get() == 2);
    r.alarms.destroy(guard);
}
void messageTests(Rig &r) {
    auto m = r.messages();
    CHECK(m && r.heap.usage().usedBytes == 8256);
    CHECK(m->snapshot().empty() && m->begin() && !m->begin());
    CHECK(m->append("first", 3, 4, "one") && m->append("second", 4, 5, "two"));
    CHECK(m->snapshot().empty());
    m->finish(true);
    auto items = m->snapshot();
    CHECK(items.size() == 2 && items[0].name == "first" && items[1].data == "two");
    CHECK(m->begin());
    CHECK(!m->append("invalid", 4, 5, std::string(4080, 'a')));
    m->finish(false);
    CHECK(m->state().active == 1 && m->snapshot().size() == 2);
    CHECK(m->begin() && m->append("", 0, UINT32_MAX, std::string(4058, 'a')));
    CHECK(!m->append("", 0, 0, ""));
    m->finish(true);
    CHECK(m->snapshot()[0].end == UINT32_MAX);
    m.reset();
    auto pressure = r.heap.reservePrivate(int32_t(r.heap.geometry().payloadBytes));
    CHECK(!r.messages());
}
void messageResponseTests(Rig &r) {
    auto m = r.messages();
    CHECK(m);
    const auto bytes = [](std::string_view text) { return Bytes(text.begin(), text.end()); };
    AvsXmlPropertyBuilder xml(0x80, true);
    xml.begin("message", {});
    xml.begin("item", {{"name", bytes("n")},
                       {"start", bytes(" \t-3s")},
                       {"end", bytes("+012")},
                       {"data", {0x82, 0xa0}}});
    xml.end("item");
    xml.begin("other", {});
    xml.end("other");
    xml.begin("item",
              {{"name", bytes("n")}, {"start", bytes("4294967297")}, {"end", bytes("0x20")}});
    xml.begin("data", {});
    xml.text({'x'});
    xml.end("data");
    xml.end("item");
    xml.end("message");
    auto method = xml.finish().root;
    CHECK(m->publishResponse(method));
    auto items = m->snapshot();
    CHECK(items.size() == 2 && items[0].end - items[0].start == 15 &&
          items[1].start - items[0].start == 4);
    Property unrelated;
    unrelated.name = "message";
    unrelated.children.push_back(method.children[1]);
    CHECK(m->publishResponse(unrelated, 0) && m->state().active == 0 && m->snapshot().empty());

    CHECK(m->publishResponse(method, (uint64_t(UINT32_MAX) + 3) * 1000 + 999));
    items = m->snapshot();
    CHECK(items.size() == 2 && items[0].name == "n" && items[0].data == "\x82\xa0");
    CHECK(items[0].start == UINT32_MAX && items[0].end == 14);
    CHECK(items[1].name == "n" && items[1].data.empty() && items[1].start == 3 &&
          items[1].end == 2);
    CHECK(m->state().active == 1 && m->state().front[1] == 40 && m->state().back[1] == 4072);

    // A failure after the first allocation aborts the entire update.
    for (const auto *key : {"name", "start", "end"}) {
        auto bad = method;
        auto &attrs = bad.children.back().attributes;
        attrs.erase(key);
        CHECK(!m->publishResponse(bad, 0));
        attrs[key] = Bytes(32, '1');
        CHECK(!m->publishResponse(bad, 0));
        CHECK(m->state().front[0] == 20 && m->state().back[0] == 4075);
    }
    for (const auto *key : {"name", "start", "end", "data"}) {
        auto bad = method;
        bad.children.back().attributes[key] = {'a', 0, 'b', 0};
        CHECK(!m->publishResponse(bad, 0));
    }
    CHECK(m->state().active == 1 && !m->state().writers[0] && m->snapshot().at(0).end == 14);
    CHECK(m->begin() && !m->publishResponse(method, 0) && m->state().writers[0] == 1);
    m->finish(false);

    method.children.resize(1);
    auto &attrs = method.children.front().attributes;
    attrs["name"] = {};
    attrs["start"] = {0};
    attrs["end"] = Bytes(31, '0');
    attrs["data"] = Bytes(4058, 'z');
    CHECK(m->publishResponse(method, 1999));
    items = m->snapshot();
    CHECK(items.size() == 1 && items[0].name.empty() && items[0].data == std::string(4058, 'z'));
    CHECK(items[0].start == 1 && items[0].end == 1 && m->state().active == 0);
    attrs["data"].push_back('z');
    CHECK(!m->publishResponse(method, 0) && m->state().active == 0);
    CHECK(m->state().front[1] == 20 && m->state().back[1] == 4079);
    method.children.clear();
    CHECK(m->publishResponse(method) && m->state().active == 1 && m->snapshot().empty());
    CHECK(m->state().front[1] == 0 && m->state().back[1] == 4080);
}
void messageBatch(Rig &r, std::istream &input) {
    auto m = r.messages();
    CHECK(m);
    uint64_t now;
    unsigned count;
    while (input >> now >> count) {
        AvsXmlPropertyBuilder xml(0x80, true);
        xml.begin("message", {});
        for (unsigned i = 0; i < count; ++i) {
            std::string tag, token;
            CHECK(input >> tag);
            std::vector<std::pair<std::string, Bytes>> attrs;
            for (const auto *key : {"name", "start", "end", "data"}) {
                CHECK(input >> token);
                if (token != "-")
                    attrs.emplace_back(key, token == "_" ? Bytes{} : property_wire::unhex(token));
            }
            xml.begin(tag, attrs);
            xml.end(tag);
        }
        xml.end("message");
        const bool ok = m->publishResponse(xml.finish().root, now);
        const auto state = m->state();
        std::cout << '[' << ok << ',' << state.active;
        for (unsigned i = 0; i < 2; ++i) {
            CHECK(!state.readers[i] && !state.writers[i]);
            std::cout << ',' << state.front[i] << ',' << state.back[i];
        }
        std::cout << ']';
        for (const auto &item : m->snapshot())
            std::cout << property_wire::hex(item.name) << ',' << property_wire::hex(item.data)
                      << ',' << item.start << ',' << item.end << ';';
    }
}
std::string routeCase(Rig &r, unsigned count, bool allowBuffer) {
    const auto prop = [](const char *name, std::string_view text) {
        Property p;
        p.name = name;
        p.type = 11;
        p.value.assign(text.begin(), text.end());
        p.value.push_back(0);
        return p;
    };
    Property root, soft, id, network, servurl, notifiers;
    root.name = "ea3";
    soft.name = "soft";
    id.name = "id";
    network.name = "network";
    servurl.name = "servurl";
    notifiers.name = "nr_notifier";
    notifiers.type = 3;
    notifiers.value = {uint8_t(count)};
    servurl.children = {notifiers};
    soft.children = {prop("model", "MBR"), prop("dest", "J"), prop("spec", "A"), prop("rev", "A"),
                     prop("ext", "2019121100")};
    id.children = {prop("pcbid", "00"), prop("hardid", "fixture"), prop("accountid", "fixture")};
    network.children = {prop("services", "http://fixture.invalid/")};
    root.children = {soft, id, network, servurl};
    AvsBootEnvironment env(r.heap, false);
    Ea3Bootstrap boot(r.heap);
    boot.configure(root, env);
    boot.loadDebugLists(root);
    boot.publishProfile(env);
    boot.prepareServiceUrl();
    auto &x = boot.startXrpc(r.descriptors, r.mutexes, [] { return uint64_t(42); });
    x.registerProtocol();
    x.registerModules();
    const auto prior = boot.finalizerCount();
    auto &list = boot.startServiceList(r.descriptors, r.mutexes, r.sync, r.tasks, r.alarms);
    AvsBlockHeap::Lease pressure;
    if (!allowBuffer)
        pressure = r.heap.reservePrivate(
            int32_t(r.heap.geometry().payloadBytes - r.heap.usage().usedBytes));
    auto *messages = boot.startMessages(r.descriptors, r.mutexes);
    boot.prepareRoutes();
    std::ostringstream out;
    out << boot.finalizerCount() - prior << ' ' << bool(messages) << ' '
        << list.state().records.size();
    for (const auto &route : boot.routes()) {
        if (route)
            out << ' ' << unsigned(route->ownerOffset) << ':' << unsigned(route->index) << ':'
                << route->special;
        else
            out << " -";
    }
    boot.shutdown();
    CHECK(!boot.routes()[0] && !boot.finalizerCount());
    return out.str();
}
void batch(Rig &r) {
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream input(line);
        char op;
        input >> op;
        if (op == 'R') {
            unsigned count;
            bool allow;
            input >> count >> allow;
            std::cout << routeCase(r, count, allow);
        } else if (op == 'E') {
            uint32_t bits, mask, flags;
            input >> bits >> mask >> flags;
            const auto read = AvsEvent::consume(bits, mask, uint8_t(flags));
            std::cout << read << ' ' << bits;
        } else if (op == 'B') {
            uint32_t size, length;
            input >> size;
            AvsArena storage(size);
            AvsStringBuffer buf(storage.tail());
            while (input >> length) {
                const auto text = std::string(length, 'X');
                const auto result = buf.append(text);
                if (result >= 0)
                    CHECK(buf.at(result) == text);
                std::cout << result << ',' << buf.remaining() << ',' << buf.count() << ';';
            }
        } else if (op == 'A') {
            std::string name;
            input >> name;
            bool requested = false;
            auto ip = List::resolve(name, [&](std::string_view) -> std::optional<uint32_t> {
                requested = true;
                return {};
            });
            std::cout << (ip ? 1 : requested ? -1 : 0) << ' ' << ip.value_or(0);
        } else if (op == 'L') {
            std::string url;
            unsigned notifiers, enabled;
            input >> url >> notifiers >> enabled;
            auto list = r.open({2048, url, uint8_t(notifiers), uint8_t(enabled)});
            auto state = list.state();
            std::cout << unsigned(state.revision) << ' ' << state.records.size() << ' '
                      << state.remaining << ' ' << r.heap.usage().usedBytes;
            for (const auto &entry : state.records)
                std::cout << ' ' << entry.name << ' ' << entry.protocol << ' ' << entry.host << ' '
                          << entry.path << ' ' << entry.address << ' ' << entry.port;
            for (uint64_t i = 1; i <= 8; ++i) {
                CHECK(list.waitForScan(i, 3000));
                std::cout << ' ' << list.state().retryMilliseconds;
                if (i != 8) {
                    r.now += 3600000;
                    CHECK(r.alarms.poll() == 1);
                }
            }
        } else if (op == 'P') {
            messageBatch(r, input);
        } else if (op == 'M') {
            auto m = r.messages();
            CHECK(m);
            unsigned publish, n;
            while (input >> publish >> n) {
                CHECK(m->begin());
                std::cout << '[';
                for (unsigned i = 0; i < n; ++i) {
                    size_t key, val;
                    input >> key >> val;
                    std::cout << m->append(std::string(key, 'K'), i, i + 9, std::string(val, 'V'));
                }
                m->finish(publish != 0);
                const auto state = m->state();
                std::cout << ']' << state.active << ',' << state.front[0] << ',' << state.back[0]
                          << ',' << state.front[1] << ',' << state.back[1] << ':';
                for (const auto &item : m->snapshot())
                    std::cout << item.name.size() << ',' << item.data.size() << ',' << item.start
                              << ',' << item.end << ';';
            }
        } else
            throw Error("Unexpected EA3 service-list test command");
        std::cout << '\n';
        r.clean();
    }
}
} // namespace
int main(int argc, char **argv) {
    try {
        Rig r;
        if (argc == 2 && std::string(argv[1]) == "--batch") {
            batch(r);
            return 0;
        }
        eventTests(r);
        r.clean();
        stringTests();
        serviceTests(r);
        staleLookup(r);
        r.clean();
        deferredExpiry(r);
        r.clean();
        messageTests(r);
        r.clean();
        messageResponseTests(r);
        r.clean();
        CHECK(routeCase(r, 8, true).find("2 1 1 140:0:0 ") == 0);
        CHECK(routeCase(r, 8, false).find("2 0 1 140:0:0 ") == 0);
        r.clean();
        std::cout << "PASS AVS event and string buffers, EA3 publication, retries, notifier and "
                     "message lifetimes\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
