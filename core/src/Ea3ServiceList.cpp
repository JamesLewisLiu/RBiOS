#include "rb/Ea3ServiceList.hpp"
#include "rb/AvsEvent.hpp"
#include "rb/AvsStringBuffer.hpp"
#include "rb/AvsThreadLocal.hpp"
#include "rb/Ea3Config.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <exception>
#include <mutex>

namespace rb {
namespace {
struct Table {
    // 10056354 and 1005665C: two tables of 32 entries. References are
    // indexes into the matching string arena, never truncated host pointers.
    struct Entry {
        uint32_t name, protocol, host, path, address;
        uint16_t port;
        bool observed = false;
    };
    AvsStringBuffer strings;
    std::array<Entry, 32> rows{};
    size_t count = 0;
    void clear() {
        strings.clear();
        count = 0;
    }
    void append(std::string_view name, std::string_view url,
                const Ea3ServiceList::Resolver &resolver) {
        if (count == rows.size())
            return;
        Ea3ServiceUrl parsed;
        try {
            parsed = parseEa3ServiceUrl(url);
        } catch (const Error &) {
            return;
        }
        const auto first = strings.count();
        if (strings.append(name) < 0 || strings.append(parsed.protocol) < 0 ||
            strings.append(parsed.host) < 0 || strings.append(parsed.path) < 0) {
            strings.rewind(first);
            return;
        }
        const auto address = Ea3ServiceList::resolve(parsed.host, resolver);
        rows[count++] = {first, first + 1, first + 2, first + 3, address.value_or(0), parsed.port};
    }
    void bindDirectPeer(uint32_t address) {
        // Only reuse the actual HTTP connection's peer for the configured
        // scheme, host and port. Never resolve a new host from the service list.
        if (!address || !count || rows[0].address || strings.at(rows[0].name)!="services")
            return;
        const auto same=[](std::string_view a,std::string_view b) {
            const auto lower=[](char c) { return c>='A' && c<='Z' ? c+('a'-'A') : int(c); };
            return a.size()==b.size() && std::equal(a.begin(),a.end(),b.begin(),
                [&](char x,char y) { return lower(x)==lower(y); });
        };
        const auto &origin = rows[0];
        for (size_t i=0; i<count; ++i) {
            auto &entry = rows[i];
            if (!entry.address && entry.port==origin.port &&
                same(strings.at(entry.protocol),strings.at(origin.protocol)) &&
                same(strings.at(entry.host),strings.at(origin.host))) {
                entry.address = address;
                entry.observed = true;
            }
        }
    }
    const Entry *find(std::string_view name) const {
        for (size_t i = 0; i < count; ++i)
            if (strings.at(rows[i].name) == name)
                return &rows[i];
        return nullptr;
    }
    std::optional<Ea3ServiceList::Endpoint> lookup(std::string_view name) const {
        const auto *entry = find(name);
        if (!entry || !entry->address)
            return std::nullopt;
        std::string key(name.substr(0, 15));
        key.append(".c", std::min<size_t>(2, 15 - key.size()));
        std::string_view opts;
        if (const auto *extra = find(key)) {
            opts = strings.at(extra->path);
            if (!opts.empty() && opts.front() == '/')
                opts.remove_prefix(1);
            if (!opts.empty() && opts.front() == '?')
                opts.remove_prefix(1);
        }
        return Ea3ServiceList::Endpoint{std::string(strings.at(entry->protocol)),
                                        std::string(strings.at(entry->path)), std::string(opts),
                                        entry->address, entry->port, std::string(strings.at(entry->host))};
    }
};
// Alarm disposal can overlap a callback already copied by the dispatcher.
// Detach the target synchronously before the event can be released.
struct AlarmTarget {
    std::mutex guard;
    AvsEvent *event = nullptr;
    bool expire() {
        std::lock_guard<std::mutex> lock(guard);
        return event && event->signal(2);
    }
    void detach() {
        std::lock_guard<std::mutex> lock(guard);
        event = nullptr;
    }
};
Ea3ServiceList::UrlCheck checkUrl(std::string_view text) {
    using Check = Ea3ServiceList::UrlCheck;
    try {
        const auto url = parseEa3ServiceUrl(text);
        if (url.host != "eamuse.konami.fun" && url.host != "eamuse.konami.com")
            return Check::otherHost;
        return url.path == "/service/services/services/" ? Check::canonical : Check::otherPath;
    } catch (const Error &) {
        return Check::badUrl;
    }
}
uint32_t bufferSize(const Ea3Xrpc::ServiceListInput &input) {
    if (input.bufferSize < 20 || input.bufferSize > INT32_MAX / 2)
        throw Error("Invalid service string capacity");
    return input.bufferSize;
}
} // namespace

std::optional<uint32_t> Ea3ServiceList::resolve(std::string_view host, const Resolver &resolver) {
    // 1003AA20: four decimal octets in memory order. The source keeps the
    // nonempty flag set after a dot, including zero-length interior octets.
    uint32_t value = 0, octet = 0, index = 0;
    bool seen = false;
    for (unsigned char c : host) {
        if (c >= '0' && c <= '9') {
            octet = 10 * octet + (c - '0');
            if (octet > 255)
                return std::nullopt;
            seen = true;
        } else if (c == '.') {
            if (!seen || index >= 3)
                return std::nullopt;
            value |= octet << (8 * index++);
            octet = 0;
        } else {
            if (resolver && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-'))
                return resolver(host);
            return std::nullopt;
        }
    }
    if (!seen || index != 3)
        return std::nullopt;
    return value | (octet << 24);
}
uint32_t Ea3ServiceList::retryDelay(uint32_t failures) {
    return std::min(180000u, 10000u << std::min(16u, failures));
}
struct Ea3ServiceList::Impl {
    struct Watch {
        uint64_t id;
        uint8_t *slot;
        Callback call;
        void *context;
        std::string_view name() const {
            return reinterpret_cast<const char *>(slot + 4);
        }
    };
    AvsTasks &tasks;
    AvsAlarms &alarms;
    AvsServiceMutex mutex;
    AvsEvent event;
    AvsBlockHeap::Lease storage;
    Table tables[2];
    Table *current = &tables[0], *next = &tables[1];
    uint8_t revision = 0;
    std::string initial;
    Resolver resolver;
    AvsBlockHeap::Lease notifyStorage;
    AvsResourcePool notifyPool;
    std::vector<Watch> watchers;
    uint64_t nextId = 0;
    std::shared_ptr<AlarmTarget> alarmTarget = std::make_shared<AlarmTarget>();
    uint32_t task = 0, alarm = 0;
    std::atomic<bool> stopping{false};
    std::atomic_flag writing = ATOMIC_FLAG_INIT;
    std::condition_variable_any progress;
    std::exception_ptr failure;
    uint64_t scans = 0, expirations = 0;
    uint32_t retries = 0, delay = 0;
    UrlCheck check = UrlCheck::badUrl;
    bool warnOnUnknown = false;

    Impl(AvsDescriptors &d, AvsMutexes &m, AvsSynchronizationPools &sync, AvsBlockHeap &heap,
         AvsTasks &t, AvsAlarms &a, const Ea3Xrpc::ServiceListInput &input, Resolver resolve)
        : tasks(t), alarms(a), mutex(d, m, "EA3 service list"), event(d, sync.event()),
          storage(heap.reservePrivate(int32_t(2 * bufferSize(input)))),
          tables{{AvsStringBuffer({storage.get(), input.bufferSize})},
                 {AvsStringBuffer({storage.get() + input.bufferSize, input.bufferSize})}},
          initial(input.url.substr(0, 175)), resolver(std::move(resolve)),
          notifyStorage(heap.reservePrivate(40 * input.notifiers + 36, AvsBlockHeap::End::high)),
          notifyPool(d, 28, input.notifiers, 8,
                     {notifyStorage.get(), size_t(40 * input.notifiers + 36)}) {
        watchers.reserve(input.notifiers);
    }
    void start(const Ea3Xrpc::ServiceListInput &input) {
        warnOnUnknown = input.service != 0;
        publish({});
        const auto id = tasks.create(run, reinterpret_cast<uintptr_t>(this), 4096, 2);
        if (id <= 0)
            throw Error("EA3 service-list worker creation failed");
        task = uint32_t(id);
        alarmTarget->event = &event;
        const auto handle =
            alarms.create([target = alarmTarget](uint64_t) { return target->expire(); });
        // Original 10012215 does not abort when alarm creation fails.
        if (handle > 0) {
            alarm = uint32_t(handle);
            if (alarms.set(alarm, 3600000) < 0) {
                alarms.destroy(alarm);
                alarm = 0;
            }
        }
        check = checkUrl(input.url);
        if (!waitForScan(1, 5000))
            throw Error("EA3 service-list initial refresh timed out");
    }
    ~Impl() {
        if (alarm)
            alarms.destroy(alarm);
        alarmTarget->detach();
        if (task) {
            stopping = true;
            event.signal(1);
            try {
                tasks.wait(task);
            } catch (...) { /* destroy still releases the descriptor */
            }
            try {
                tasks.destroy(task);
            } catch (...) { /* a failed task has already been joined */
            }
        }
        // Forced cancellation can leave consumers registered. Reclaim them
        // before the notifier pool and its borrowed arena go away.
        while (!watchers.empty())
            erase(watchers.size() - 1);
    }
    void publish(const std::vector<Item> &items, uint32_t peer = 0) {
        // Only one inactive bank exists. Never block a notifier holding the
        // recursive service mutex behind a writer that is about to swap.
        if (writing.test_and_set())
            throw Error("EA3 service publication already in progress");
        struct Release {
            std::atomic_flag &flag;
            ~Release() {
                flag.clear();
            }
        } release{writing};
        next->clear();
        next->append("services", initial, resolver);
        const bool hasBootstrap = next->count==1;
        for (const auto &item : items) {
            if (item.first.find('\0') != std::string::npos)
                throw Error("Invalid EA3 service name");
            next->append(item.first, item.second, resolver);
        }
        if (hasBootstrap) next->bindDirectPeer(peer);
        std::lock_guard<AvsServiceMutex> swap(mutex);
        std::swap(current, next);
        ++revision;
        event.signal(1);
    }
    void erase(size_t index) {
        auto *slot = watchers[index].slot;
        watchers.erase(watchers.begin() + index);
        std::memset(slot, 0, 28);
        notifyPool.release(slot);
    }
    void dispatch() {
        // The callback runs under the recursive AVS mutex. The ID protects
        // against removal and reuse of a pool slot during notification.
        const auto last = nextId;
        uint64_t previous = 0;
        while (true) {
            auto it = std::find_if(watchers.begin(), watchers.end(),
                                   [&](const auto &w) { return w.id > previous; });
            if (it == watchers.end() || it->id > last)
                break;
            const auto copy = *it;
            previous = copy.id;
            const auto value = current->lookup(copy.name());
            if (value && !copy.call(*value, copy.context)) {
                it = std::find_if(watchers.begin(), watchers.end(),
                                  [&](const auto &w) { return w.id == copy.id; });
                if (it != watchers.end())
                    erase(size_t(it - watchers.begin()));
            }
        }
    }
    bool refresh(std::unique_lock<AvsServiceMutex> &lock) {
        const auto generation = revision;
        bool complete = true;
        for (size_t i = 0; i < current->count; ++i) {
            if (current->rows[i].observed) continue;
            const std::string host(current->strings.at(current->rows[i].host));
            lock.unlock();
            auto value = Ea3ServiceList::resolve(host, resolver);
            lock.lock();
            if (revision != generation || stopping)
                return false;
            if (value)
                current->rows[i].address = *value;
            else
                complete = false;
        }
        return complete;
    }
    static int32_t run(uintptr_t arg) {
        auto &self = *reinterpret_cast<Impl *>(arg);
        try {
            uint32_t timeout = 0;
            while (!self.stopping) {
                uint32_t bits = 0;
                const auto status = self.event.wait(UINT32_MAX, AvsEvent::any, &bits, timeout);
                if (self.stopping)
                    break;
                if (status && status != AvsEvent::timeout)
                    throw Error("EA3 service event wait failed");
                std::unique_lock<AvsServiceMutex> lock(self.mutex);
                if (bits & 2)
                    ++self.expirations;
                if (self.refresh(lock)) {
                    self.retries = 0;
                    self.delay = 0;
                } else
                    self.delay = retryDelay(self.retries++);
                timeout = self.delay;
                if (!self.stopping)
                    self.dispatch();
                ++self.scans;
                self.progress.notify_all();
            }
        } catch (...) {
            std::lock_guard<AvsServiceMutex> lock(self.mutex);
            self.failure = std::current_exception();
            self.progress.notify_all();
            return -1;
        }
        return 0;
    }
    bool waitForScan(uint64_t minimum, uint32_t timeout) {
        std::unique_lock<AvsServiceMutex> lock(mutex);
        const bool result = progress.wait_for(lock, std::chrono::milliseconds(timeout),
                                              [&] { return scans >= minimum || failure; });
        if (failure)
            std::rethrow_exception(failure);
        return result;
    }
};
Ea3ServiceList::Ea3ServiceList(AvsDescriptors &d, AvsMutexes &m, AvsSynchronizationPools &s,
                               AvsBlockHeap &heap, AvsTasks &tasks, AvsAlarms &alarms,
                               const Ea3Xrpc::ServiceListInput &input, Resolver r)
    : impl_(std::make_unique<Impl>(d, m, s, heap, tasks, alarms, input, std::move(r))) {
    impl_->start(input);
}
Ea3ServiceList::~Ea3ServiceList() = default;
Ea3ServiceList::State Ea3ServiceList::state() const {
    auto &s = *impl_;
    std::lock_guard<AvsServiceMutex> lock(s.mutex);
    if (s.failure)
        std::rethrow_exception(s.failure);
    State info{s.mutex.token(),
               s.event.token(),
               s.task,
               s.alarm,
               s.notifyPool.descriptor(),
               s.current->strings.remaining(),
               uint32_t(s.watchers.size()),
               s.retries,
               s.delay,
               s.scans,
               s.expirations,
               s.revision,
               s.check,
               s.warnOnUnknown,
               {}};
    const auto &buf = s.current->strings;
    for (size_t i = 0; i < s.current->count; ++i) {
        const auto &v = s.current->rows[i];
        info.records.push_back({std::string(buf.at(v.name)), std::string(buf.at(v.protocol)),
                                std::string(buf.at(v.host)), std::string(buf.at(v.path)), v.address,
                                v.port});
    }
    return info;
}
void Ea3ServiceList::publish(const std::vector<Item> &items, uint32_t directPeerIPv4) {
    impl_->publish(items,directPeerIPv4);
}
std::optional<Ea3ServiceList::Endpoint> Ea3ServiceList::lookup(std::string_view name) const {
    std::lock_guard<AvsServiceMutex> lock(impl_->mutex);
    return impl_->current->lookup(name);
}
bool Ea3ServiceList::watch(std::string_view name, Callback callback, void *context) {
    if (!callback || name.find('\0') != name.npos)
        throw Error("Invalid service notifier");
    auto &s = *impl_;
    std::lock_guard<AvsServiceMutex> lock(s.mutex);
    const auto value = s.current->lookup(name);
    if (value && !callback(*value, context))
        return false;
    auto *slot = static_cast<uint8_t *>(s.notifyPool.allocate());
    if (!slot)
        return false;
    if (!name.empty())
        std::memcpy(slot + 4, name.data(), std::min<size_t>(name.size(), 15));
    s.watchers.push_back({++s.nextId, slot, callback, context});
    return true;
}
void Ea3ServiceList::unwatch(std::string_view name, Callback callback, void *context) {
    auto &s = *impl_;
    std::lock_guard<AvsServiceMutex> lock(s.mutex);
    for (size_t i = 0; i < s.watchers.size();) {
        const auto &w = s.watchers[i];
        if (w.name() == name && w.call == callback && w.context == context)
            s.erase(i);
        else
            ++i;
    }
}
bool Ea3ServiceList::waitForScan(uint64_t minimum, uint32_t timeout) const {
    return impl_->waitForScan(minimum, timeout);
}
} // namespace rb
