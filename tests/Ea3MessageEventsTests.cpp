#include "rb/AvsThreadLocal.hpp"
#include "rb/Ea3MessageBuffer.hpp"
#include "rb/Ea3MessageEvents.hpp"
#include <array>
#include <cstring>
#include <iostream>
#include <string_view>
#include <utility>

namespace {
using namespace rb;
using Kind = Ea3StateMachine::Kind;
using Events = Ea3MessageEvents;
using Timers = Ea3EventLoop::Timers;
constexpr uint32_t mask = 0xb51effff;
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x))                                                                                  \
            throw Error("Message test " + std::to_string(__LINE__));                               \
    } while (false)

template <class T> void store(uint8_t *p, T value) {
    std::memcpy(p, &value, sizeof(value));
}
template <class T = uint32_t> T load(const uint8_t *p) {
    T value;
    std::memcpy(&value, p, sizeof(value));
    return value;
}
template <class F> bool rejects(F operation) {
    try {
        operation();
    } catch (const Error &) {
        return true;
    }
    return false;
}

struct Owner {
    AvsDescriptors descriptors{16};
    AvsMutexes mutexes{descriptors, 4};
    Owner() {
        const auto thread = reinterpret_cast<uintptr_t>(this);
        AvsThreadLocal::bind(thread);
        mutexes.registerCurrentThread(thread);
    }
    ~Owner() {
        mutexes.unregisterCurrentThread();
        AvsThreadLocal::unbind(reinterpret_cast<uintptr_t>(this));
    }
};

struct Rig {
    std::array<uint8_t, 156> primary{};
    std::array<uint8_t, 248> record{};
    Ea3StateMachine engine{Kind::message, {record.data(), record.size()}};
    Events events{{primary.data(), primary.size()}, {record.data(), record.size()}};
    Timers timers;
    Rig() {
        store(primary.data() + 112, mask);
    }
    uint32_t enabled() const {
        return load(primary.data() + 112);
    }
    uint32_t word(size_t offset) const {
        return load(record.data() + offset);
    }
    uint64_t expiry() const {
        return load<uint64_t>(record.data() + 176);
    }
    Ea3StateMachine::Transition dispatch(unsigned column, int32_t submission, uint64_t now) {
        return engine.dispatch(column, [&](Kind kind, char key) {
            CHECK(kind == Kind::message);
            return Ea3StateMachine::ActionResult{events.action(key, submission, now, timers)};
        });
    }
    void retry(uint64_t deadline) const {
        const auto node = timers.first();
        CHECK(node && node->kind == Kind::message && node->slot == Timers::Slot::primary);
        CHECK(node->events == 0x80000 && word(232) == node->events);
        CHECK(node->deadline == deadline && load<uint64_t>(record.data() + 216) == deadline);
    }
};

Bytes bytes(std::string_view text) {
    return Bytes(text.begin(), text.end());
}
Property item(std::string_view name, int start, int end, std::string_view data) {
    Property child;
    child.name = "item";
    child.attributes = {{"name", bytes(name)},
                        {"start", bytes(std::to_string(start))},
                        {"end", bytes(std::to_string(end))},
                        {"data", bytes(data)}};
    return child;
}
Property response(std::vector<Property> items = {}, uint32_t lifetime = 0) {
    Property root, method;
    root.name = "response";
    method.name = "message";
    if (lifetime)
        method.attributes["expire"] = bytes(std::to_string(lifetime));
    method.children = std::move(items);
    root.children.push_back(std::move(method));
    return root;
}

void lifecycle(Ea3MessageBuffer &buffer) {
    Rig s;
    CHECK(rejects([&] { Events({s.primary.data(), 155}, {s.record.data(), 248}); }));
    CHECK(rejects([&] { Events({s.primary.data(), 156}, {s.record.data(), 247}); }));
    auto root = response({item("notice", -3, 10, "first")});
    const auto receive = [&] { return s.events.receiveReply({}, &root, &buffer, 1999); };
    CHECK(rejects(receive));
    CHECK(s.dispatch(0, -7, 0).action == 'B' && s.enabled() == mask && rejects(receive));
    CHECK(s.dispatch(0, 12, 0).action == 'a' && s.enabled() == 0xb512ffff);
    CHECK(s.events.action('a', 0, 0, s.timers) == -1);
    CHECK(rejects([&] { s.dispatch(3, 0, 0); }));
    CHECK(rejects([&] { s.events.receiveReply({1, 0, 0, 0, 0}, &root, &buffer, 0); }));
    CHECK(rejects([&] { s.events.receiveReply({}, nullptr, &buffer, 0); }));
    CHECK(rejects([&] { s.events.receiveReply({}, &root, nullptr, 0); }));
    auto invalid = root;
    invalid.children.front().name = "other";
    CHECK(rejects([&] { s.events.receiveReply({}, &invalid, &buffer, 0); }));
    invalid = root;
    invalid.children.front().attributes["status"] = bytes("128");
    CHECK(rejects([&] { s.events.receiveReply({}, &invalid, &buffer, 0); }));
    invalid = root;
    invalid.attributes["fault"] = bytes("1");
    CHECK(rejects([&] { s.events.receiveReply({}, &invalid, &buffer, 0); }));
    CHECK(receive() == 0x100000 && rejects(receive));
    CHECK(rejects([&] { s.events.action('G', 0, 2100, s.timers); }));
    root.children.clear();
    CHECK(buffer.snapshot().empty() && !s.timers.first() && s.word(188) == 1);
    const auto first = s.dispatch(3, 0, 2100);
    CHECK(first.action == 'c' && first.after == 2 && first.notify == 3 && s.enabled() == mask);
    CHECK(s.expiry() == 1802100 && !s.word(40));
    s.retry(902100);
    const auto items = buffer.snapshot();
    CHECK(items.size() == 1 && items[0].name == "notice" && items[0].data == "first");
    CHECK(items[0].start == UINT32_MAX - 1 && items[0].end == 11);
    CHECK(rejects([&] { s.dispatch(3, 0, 2200); }));

    CHECK(s.dispatch(2, -1, 5000).action == 'R' && s.enabled() == mask);
    s.retry(185000);
    CHECK(s.dispatch(2, 0, 7000).action == 'f' && !s.word(188));
    CHECK(rejects([&] { s.dispatch(3, 0, 8000); }));
    s.events.expired(Events::responseBit);
    s.retry(185000);
    auto due = s.timers.expire(s.enabled());
    CHECK(!due.ready && due.deferred == Events::retryBit);
    s.events.expired(due.deferred);
    CHECK(!s.word(232) && !s.timers.first());
    CHECK(s.events.receiveReply({-18, 0, 128, 0, 37}, nullptr, nullptr, 200100) ==
          Events::responseBit);
    auto renewal = s.dispatch(3, 0, 200100);
    CHECK(renewal.action == 'G' && renewal.notify == 3 && s.enabled() == mask);
    CHECK(!s.word(40) && s.expiry() == 1802100 && buffer.snapshot().at(0).data == "first");
    s.retry(1001100);
    due = s.timers.expire(s.enabled());
    CHECK(due.ready == Events::retryBit && !due.deferred);
    s.events.expired(due.ready);
    CHECK(!s.word(232) && s.dispatch(2, 0, 1001100).action == 'f');
    root = response({}, 361);
    CHECK(s.events.receiveReply(ea3response::inspect(root, "message"), &root, &buffer, 1001200) ==
          Events::responseBit);
    CHECK(s.dispatch(3, 0, 1001200).action == 'G' && buffer.snapshot().empty());
    CHECK(s.expiry() == 1362200);
    s.retry(1181700);
    s.timers.arm(Kind::tracker, 1500000, 0x100);
    CHECK(s.dispatch(1, 0, 1001300).action == 'E' && !s.word(232) && s.enabled() == mask);
    CHECK(s.timers.first() && s.timers.first()->kind == Kind::tracker);
    CHECK(s.timers.cancel(Kind::tracker) && !s.timers.first());
}

void failures(Ea3MessageBuffer &buffer) {
    const auto valid = response({item("notice", 0, 50, "old")});
    CHECK(buffer.publishResponse(valid.children.front(), 1000));
    const auto bank = buffer.state().active;
    struct Failure {
        int32_t result;
        uint32_t detail;
    };
    constexpr Failure cases[] = {
        {-18, 128}, {-11, 503}, {-17, 917}, {-10, 910}, {INT32_MIN, 0x80000384u}};
    for (const auto &[result, detail] : cases) {
        Rig s;
        store(s.record.data() + 176, uint64_t(37));
        CHECK(s.events.action('R', 0, 1, s.timers) == 0);
        CHECK(s.dispatch(0, 0, 10).action == 'a');
        CHECK(s.events.receiveReply({result, 503, 128, 42, 37}, &valid, &buffer, 50) ==
              Events::responseBit);
        CHECK(s.word(192) == uint32_t(result) && s.word(196) == 503 && s.word(200) == 128);
        CHECK(s.word(204) == 42 && s.word(208) == 37);
        const auto failed = s.dispatch(3, 0, 100);
        CHECK(failed.action == 'D' && failed.notify == 1 && s.enabled() == mask);
        CHECK(s.word(40) == detail);
        CHECK(!s.word(232) && !s.timers.first() && s.expiry() == 37 &&
              buffer.state().active == bank);
    }

    // A late item failure must discard the complete update on either path.
    auto bad = response({item("notice", 0, 20, "new"), item("bad", 0, 30, "")}, 90);
    bad.children.front().children.back().attributes.erase("end");
    for (bool renewal : {false, true}) {
        Rig s;
        if (renewal)
            s.engine.update(2, 0, 0, 0, 63);
        CHECK(s.dispatch(renewal ? 2 : 0, 0, 20).action == (renewal ? 'f' : 'a'));
        CHECK(s.events.receiveReply(ea3response::inspect(bad, "message"), &bad, &buffer, 100) ==
              Events::responseBit);
        CHECK(s.dispatch(3, 0, 100).action == (renewal ? 'G' : 'D'));
        CHECK(s.word(192) == uint32_t(-10) && s.word(208) == 90 && s.enabled() == mask);
        CHECK(s.word(40) == (renewal ? 0u : 910u) && !s.expiry());
        CHECK(buffer.state().active == bank && !buffer.state().writers[1 - bank]);
        const auto items = buffer.snapshot();
        CHECK(items.size() == 1 && items.front().data == "old");
        if (renewal)
            s.retry(180100);
        else
            CHECK(!s.timers.first());
    }
}

void clocks(Ea3MessageBuffer &buffer) {
    // Isolated 1002B220 results include signed lifetime and unsigned clock wrap.
    struct Case {
        uint64_t now;
        uint32_t lifetime;
        uint64_t expiry, retry;
    };
    const Case cases[] = {{1999, 0, 1801999, 901999},
                          {1999, 360, 361999, 181999},
                          {1999, 361, 362999, 182499},
                          {1999, UINT32_MAX, 999, 181999},
                          {999, UINT32_MAX, UINT64_MAX, 0x80000000000001f3ull},
                          {UINT32_MAX, 0x80000000, 0xfffffe0cffffffffull, 0x7fffff06ffffffffull},
                          {UINT64_MAX - 50000, 360, 309999, 129999},
                          {UINT64_MAX - 50000, 1, UINT64_MAX - 49000, UINT64_MAX - 49500}};
    for (const auto &c : cases) {
        Rig s;
        const auto root = response({}, c.lifetime);
        CHECK(s.dispatch(0, 0, c.now).action == 'a');
        CHECK(s.events.receiveReply(ea3response::inspect(root, "message"), &root, &buffer, c.now) ==
              Events::responseBit);
        CHECK(s.dispatch(3, 0, c.now).action == 'c' && s.expiry() == c.expiry);
        s.retry(c.retry);
    }
}

void trackerWindows(Ea3MessageBuffer &buffer) {
    Rig s;
    std::array<uint8_t, 344> record{};
    const AvsArenaSpan tracker{record.data(), record.size()};
    store(record.data() + 340, UINT32_MAX);
    const auto send = [&](std::vector<Property> items) {
        const auto root = response(std::move(items));
        const bool initial = (s.engine.state() & 63) == 0;
        CHECK(s.dispatch(initial ? 0 : 2, 0, 100900).action == (initial ? 'a' : 'f'));
        CHECK(s.events.receiveReply({}, &root, &buffer, 100900) == Events::responseBit);
        CHECK(s.dispatch(3, 0, 100900).action == (initial ? 'c' : 'G'));
        const auto bits = s.events.takeTrackerWake(tracker);
        CHECK(s.events.takeTrackerWake(tracker) == 0);
        return bits;
    };
    const auto window = [&](uint32_t start, uint32_t end, uint32_t value) {
        CHECK(load(record.data() + 332) == start && load(record.data() + 336) == end);
        CHECK(load(record.data() + 340) == value);
    };
    constexpr auto name = "sys.pcbtracker.alive.callback";
    CHECK(!send({item(name, -2, 0, "1"), item(name, 3601, 5000, "2"),
                 item("sys.services.get.callback", 0, 300, "3")}));
    window(0, 0, UINT32_MAX);
    CHECK(send({item(name, -1, 300, "1"), item(name, 0, 210, "2"), item(name, 0, 208, "3"),
                item(name, 2, 400, "4")}) == 0x800);
    window(100, 400, 3);
    CHECK(!send({item(name, 400, 810, " +3s")}));
    window(100, 400, 3);
    CHECK(send({item(name, 300, 390, "4"), item(name, 300, 325, "7")}) == Events::trackerWakeBit);
    window(400, 490, 7);
    CHECK(send({item(name, 3600, 86400, "12345678901234567")}) == Events::trackerWakeBit);
    window(3700, 86500, 2249056121u);
    CHECK(send({item(name, 150, 86401, "-23x")}) == Events::trackerWakeBit);
    window(250, 100, uint32_t(-23));

    // A failed renewal returns success to G. It must never replay a window
    // from the old bank or release another writer's reservation.
    const auto bank = buffer.state().active;
    CHECK(buffer.begin());
    CHECK(!send({item(name, 0, 100, "10")}));
    CHECK(s.word(192) == uint32_t(-10) && buffer.state().active == bank);
    CHECK(buffer.state().writers[1 - bank] == 1);
    buffer.finish(false);
    window(250, 100, uint32_t(-23));
    CHECK(send({item(name, 0, 100, "10")}) == Events::trackerWakeBit);
    window(100, 200, 10);
}
} // namespace

int main() {
    try {
        Owner owner;
        AvsArena arena(0x4000);
        AvsBlockHeap heap(owner.descriptors, owner.mutexes, arena.tail(),
                          AvsBlockHeap::Kind::privateHeap);
        auto buffer = Ea3MessageBuffer::create(owner.descriptors, owner.mutexes, heap);
        CHECK(buffer);
        lifecycle(*buffer);
        failures(*buffer);
        clocks(*buffer);
        trackerWindows(*buffer);
        buffer.reset();
        CHECK(!heap.usage().usedBytes);
        std::cout
            << "PASS EA3 message callbacks, atomic publication, retries and tracker windows\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
