#include "rb/Ea3Keepalive.hpp"
#include <algorithm>
#include <mutex>
#include <utility>
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace rb {
namespace {
uint16_t processId() {
#ifdef _WIN32
    return uint16_t(_getpid());
#else
    return uint16_t(getpid());
#endif
}
constexpr size_t propertyBytes = 1456;
constexpr const char *defaultNames[] = {"server", "center", "router"};
struct Settings {
    uint32_t address, shortInterval, longInterval;
};
bool readPeer(const Property &root, const char *name, Settings &settings) {
    const auto *peer = root.child(name);
    if (!peer)
        return false;
    const auto *addr = peer->child("addr"), *low = peer->child("short_interval"),
               *high = peer->child("long_interval");
    if (!addr || !low || !high || addr->type != 12 || low->type != 7 || high->type != 7 ||
        addr->value.size() != 4 || low->value.size() != 4 || high->value.size() != 4)
        return false;
    const auto &v = addr->value;
    settings.address =
        uint32_t(v[0]) | uint32_t(v[1]) << 8 | uint32_t(v[2]) << 16 | uint32_t(v[3]) << 24;
    settings.shortInterval = uint32_t(low->integers().front());
    settings.longInterval = uint32_t(high->integers().front());
    return true;
}
} // namespace
struct Ea3Keepalive::Impl {
    struct Record {
        Impl *owner = nullptr;
        Record *next = nullptr, *previous = nullptr;
        Peer peer;
    };
    AvsDescriptors &descriptors;
    AvsBlockHeap::Lease workspace;
    std::array<Record, 31> records;
    Record *free = nullptr, *active = nullptr;
    std::unique_ptr<AvsServiceMutex> mutex;
    std::unique_ptr<AvsEvent> event;
    Clock clock;
    uint16_t process = 0;
    uint64_t started = 0;
    bool restored = false;

    Impl(AvsDescriptors &d, AvsBlockHeap &heap, Clock readClock)
        : descriptors(d), workspace(heap.reservePrivate(propertyBytes, AvsBlockHeap::End::high)),
          clock(std::move(readClock)) {
        for (size_t i = 0; i < records.size(); ++i) {
            auto &item = records[i];
            item.owner = this;
            item.peer.slot = uint32_t(i);
            push(free, item);
        }
    }
    static void push(Record *&head, Record &item) {
        item.previous = nullptr;
        item.next = head;
        if (head)
            head->previous = &item;
        head = &item;
    }
    static void unlink(Record *&head, Record &item) {
        if (item.previous)
            item.previous->next = item.next;
        else
            head = item.next;
        if (item.next)
            item.next->previous = item.previous;
    }
    static int32_t dispose(uintptr_t context) {
        auto &item = *reinterpret_cast<Record *>(context);
        auto &self = *item.owner;
        std::lock_guard<AvsServiceMutex> guard(*self.mutex);
        self.descriptors.replace(item.peer.token, nullptr, 0);
        unlink(self.active, item);
        item.peer.token = 0;
        push(self.free, item);
        return 0;
    }
    Record *find(std::string_view name) const {
        for (auto *r = active; r; r = r->next)
            if (r->peer.name == name)
                return r;
        return nullptr;
    }
    void restore(const Backup &load) {
        if (!load)
            return;
        std::array<Record *, 3> targets{};
        for (size_t i = 0; i < 3; ++i)
            if (!(targets[i] = find(defaultNames[i])))
                return;
        // 10013AD0 writes nothing until all nine property reads have succeeded.
        std::array<Settings, 3> values{};
        try {
            auto doc = load({workspace.get(), propertyBytes});
            if (!doc || doc->root.name != "keepalive")
                return;
            for (size_t i = 0; i < 3; ++i)
                if (!readPeer(doc->root, defaultNames[i], values[i]))
                    return;
        } catch (const Error &) {
            return;
        }
        for (size_t i = 0; i < 3; ++i) {
            auto &peer = targets[i]->peer;
            peer.address = values[i].address;
            peer.shortInterval = values[i].shortInterval;
            peer.longInterval = values[i].longInterval;
        }
        restored = true;
    }
    ~Impl() {
        // No raw socket or send/receive task exists on this branch.
        if (event)
            event->signal(0x80000000u);
        for (size_t i = 0; active && i < records.size(); ++i)
            descriptors.release(active->peer.token);
    }
};
Ea3Keepalive::Ea3Keepalive(AvsDescriptors &d, AvsMutexes &m, AvsResourcePool &events,
                           AvsBlockHeap &heap, bool product, Clock clock, const Backup &backup)
    : impl_(std::make_unique<Impl>(d, heap, std::move(clock))) {
    auto &s = *impl_;
    s.mutex = std::make_unique<AvsServiceMutex>(d, m, "EA3 keepalive");
    s.event = std::make_unique<AvsEvent>(d, events);
    // The offline platform never opens raw sockets. 10013741 treats this
    // failure as fatal in product mode, and disables probes otherwise.
    if (product)
        throw Error("EA3 product mode requires unavailable raw keepalive transport");
    s.process = processId();
    s.started = s.clock();
    for (const auto *name : defaultNames)
        add(name, 0, 1000, 5000);
    s.restore(backup);
}
Ea3Keepalive::~Ea3Keepalive() = default;
uint32_t Ea3Keepalive::add(std::string_view name, uint32_t address, uint32_t low, uint32_t high) {
    if (!low || low > high || name.find('\0') != name.npos)
        return 0;
    auto &s = *impl_;
    std::lock_guard<AvsServiceMutex> guard(*s.mutex);
    if (s.find(name) || !s.free)
        return 0;
    auto &item = *s.free;
    item.peer = {0, item.peer.slot, std::string(name.substr(0, 15)), address, low, high, s.clock()};
    item.peer.token = s.descriptors.allocate(16, Impl::dispose, reinterpret_cast<uintptr_t>(&item));
    if (!item.peer.token)
        return 0;
    Impl::unlink(s.free, item);
    Impl::push(s.active, item);
    s.event->signal(0x80000000u);
    return item.peer.token;
}
bool Ea3Keepalive::remove(uint32_t token) {
    auto &s = *impl_;
    std::lock_guard<AvsServiceMutex> guard(*s.mutex);
    for (auto *r = s.active; r; r = r->next)
        if (r->peer.token == token)
            return s.descriptors.release(token) == 0;
    return false;
}
Ea3Keepalive::State Ea3Keepalive::state() const {
    const auto &s = *impl_;
    std::lock_guard<AvsServiceMutex> guard(*s.mutex);
    State result{s.mutex->token(), s.event->token(), s.process, s.started, s.restored, {}};
    for (auto *r = s.active; r; r = r->next)
        result.peers.push_back(r->peer);
    return result;
}
} // namespace rb
