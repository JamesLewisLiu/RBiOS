#include "rb/Ea3Share.hpp"
#include "rb/AvsPropertyPath.hpp"
#include "rb/AvsThreadLocal.hpp"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>

namespace rb {
namespace {
std::string profile(const AvsBootEnvironment &env, const char *path, size_t capacity) {
    const auto *node = referAvsProperty(env.root(), path).node;
    if (!node || node->type != 11 || node->value.empty() || node->value.size() > capacity ||
        node->value.back())
        throw Error("Missing or invalid EA3 share environment field");
    return node->string();
}
// 10036F30/10036FC4: high allocation, lock, then a 16-byte-aligned AVS pool.
struct MutableArray {
    AvsBlockHeap::Lease work;
    std::unique_ptr<AvsServiceMutex> lock;
    AvsResourcePool pool;
    static uint32_t bytes(uint16_t count, uint32_t size) {
        return count * ((size + 23u) & ~15u) + 67u;
    }
    MutableArray(AvsDescriptors &d, AvsMutexes &m, AvsBlockHeap &heap, uint16_t count,
                 uint32_t size)
        : work(heap.reservePrivate(int32_t(bytes(count, size)), AvsBlockHeap::End::high)),
          lock(std::make_unique<AvsServiceMutex>(d, m, "EA3 share array")),
          pool(d, size, count, 16, {work.get() + 16, bytes(count, size) - 16}) {
        const uint32_t tokens[] = {pool.descriptor(), lock->token()};
        std::memcpy(work.get(), tokens, sizeof(tokens));
    }
    ~MutableArray() {
        lock.reset();
    }
    void checkIdle() {
        std::lock_guard<AvsServiceMutex> guard(*lock);
        if (pool.firstActive())
            throw Error("Active EA3 cache commands are unavailable");
    }
};
struct Entries {
    MutableArray array;
    AvsAlarms &alarms;
    std::shared_ptr<std::atomic<uint32_t>> now = std::make_shared<std::atomic<uint32_t>>(0);
    uint32_t alarm = 0, offset = 0;
    Entries(AvsDescriptors &d, AvsMutexes &m, AvsBlockHeap &heap, AvsAlarms &alarms, uint16_t count)
        : array(d, m, heap, count, 72), alarms(alarms) {}
    void start(const Ea3ShareSchedule::Clock &clock) {
        // An in-flight callback owns only the timestamp. No cache entry has
        // been published at this point, so the dirty branch cannot fire.
        const auto token = alarms.create([stamp = now](uint64_t ms) {
            stamp->store(uint32_t(ms / 1000) + 131070u);
            return true;
        });
        if (token <= 0)
            throw Error("EA3 cache alarm creation failed");
        alarm = uint32_t(token);
        if (alarms.set(alarm, 100) < 0)
            throw Error("EA3 cache alarm scheduling failed");
        now->store(uint32_t(clock(2) / 1000) + 131070u);
        offset = uint32_t(clock(3) / 1000) - now->load();
    }
    ~Entries() {
        if (alarm)
            alarms.destroy(alarm);
    }
};
struct Commands {
    Ea3ShareSchedule schedule;
    MutableArray array;
    AvsEvent event;
    AvsTasks &tasks;
    AvsServiceMutex &owner;
    Entries &entries;
    const Ea3ShareConfig &cfg;
    std::mutex lifecycle;
    std::condition_variable progress;
    uint32_t task = 0, passes = 0;
    bool entered = false, failed = false;
    Commands(AvsDescriptors &d, AvsMutexes &m, AvsBlockHeap &heap, AvsResourcePool &events,
             AvsTasks &tasks, AvsServiceMutex &owner, Entries &entries, const Ea3ShareConfig &cfg,
             const Ea3ShareSchedule &timing)
        : schedule(timing), array(d, m, heap, cfg.word(10), 28), event(d, events), tasks(tasks),
          owner(owner), entries(entries), cfg(cfg) {}
    void start() {
        const auto token = tasks.create(worker, reinterpret_cast<uintptr_t>(this), 4096, 2);
        if (token <= 0)
            throw Error("EA3 cache command task creation failed");
        task = uint32_t(token);
        std::unique_lock<std::mutex> lock(lifecycle);
        if (!progress.wait_for(lock, std::chrono::seconds(5), [&] { return entered || failed; }) ||
            failed)
            throw Error("EA3 cache command task failed to enter");
    }
    static int32_t worker(uintptr_t arg) {
        auto &cmd = *reinterpret_cast<Commands *>(arg);
        try {
            if (!AvsThreadLocal::currentDescriptor())
                throw Error("Missing cache task TLS");
            {
                std::lock_guard<std::mutex> guard(cmd.lifecycle);
                cmd.entered = true;
                cmd.progress.notify_all();
            }
            for (;;) {
                uint32_t bits = 0;
                const auto status = cmd.event.wait(3, AvsEvent::any, &bits, 5000);
                if (bits & 1)
                    return 0;
                if (status && status != AvsEvent::timeout)
                    throw Error("EA3 cache command wait failed");
                if (cmd.cfg.image[211]) {
                    std::lock_guard<AvsServiceMutex> guard(cmd.owner);
                    cmd.entries.array.checkIdle();
                }
                // 100302F0: no requests have been enqueued before the cache
                // listener and discovery calls, so the next idle wait is 5 s.
                cmd.array.checkIdle();
                std::lock_guard<std::mutex> guard(cmd.lifecycle);
                ++cmd.passes;
                cmd.progress.notify_all();
            }
        } catch (...) {
            std::lock_guard<std::mutex> guard(cmd.lifecycle);
            cmd.failed = true;
            cmd.progress.notify_all();
            return -1;
        }
    }
    ~Commands() {
        if (!task)
            return;
        event.signal(1);
        // Task completion may rethrow a platform cleanup exception. The
        // descriptor still needs destruction after a completed wait.
        try {
            tasks.wait(task);
        } catch (...) {
            failed = true;
        }
        try {
            tasks.destroy(task);
        } catch (...) {
            failed = true;
        }
    }
};
} // namespace
struct Ea3Share::Impl {
    AvsDescriptors &descriptors;
    AvsMutexes &mutexes;
    AvsBlockHeap &privateHeap;
    AvsTasks &taskService;
    std::string software;
    AvsServiceMutex mutex;
    Ea3ShareConfig cfg;
    Ea3ShareFiles scan;
    std::unique_ptr<Entries> entries;
    std::unique_ptr<Commands> commands;
    std::array<uint8_t, 24> control{};
    Ea3ShareCircle circle;
    std::unique_ptr<Ea3CacheListener> listener;
    bool peersStarted = false;
    bool product = false;
    uint32_t discardGeneration = 0;
    std::unique_ptr<Ea3Packages> packages;
    std::function<void(uint32_t)> denied;
    alignas(4) std::array<uint8_t, 144> storage{};
    AvsFinalizer finalizers;
    Impl(AvsDescriptors &d, AvsMutexes &m, AvsBlockHeap &heap, AvsTasks &tasks, const Input &input)
        : descriptors(d), mutexes(m), privateHeap(heap), taskService(tasks),
          mutex(d, m, "EA3 share"), denied(input.denied),
          finalizers({storage.data(), storage.size()}, 16) {}
    void decline(uint32_t count) noexcept {
        if (denied && count) {
            try {
                denied(count);
            } catch (...) { /* A diagnostic cannot interrupt cleanup. */
            }
        }
    }
    void add(AvsFinalizer::Callback callback) {
        if (!finalizers.push(callback, this))
            throw Error("EA3 share finalizer full");
    }
    void start(AvsDescriptors &d, AvsMutexes &m, AvsResourcePool &events, AvsTasks &tasks,
               AvsAlarms &alarms, AvsBlockHeap &heap, AvsMountRegistry &mounts, const Input &input,
               const BeforePart &before) {
        const auto enter = [&](Part part) {
            if (before)
                before(part);
        };
        enter(Part::config);
        product = input.product;
        software = profile(input.environment, "/env/profile/soft_id_code", 24);
        cfg = Ea3ShareConfig::load(heap, input.load, input.path, software, input.debug,
                                   input.product);
        enter(Part::directory);
        // 10029720 ignores the mkdir return. A purge also attempts remove
        // and mkdir, both here and on exit. This mount never grants either.
        decline(cfg.image[84] ? 1u : 3u);
        add([](void *p) noexcept {
            auto &s = *static_cast<Impl *>(p);
            if (!s.cfg.image[84])
                s.decline(2);
        });
        enter(Part::entries);
        auto initial = std::make_unique<Entries>(d, m, heap, alarms, cfg.word(8));
        initial->start(input.clock);
        add([](void *p) noexcept { static_cast<Impl *>(p)->entries.reset(); });
        entries = std::move(initial);
        enter(Part::files);
        scan = Ea3ShareFiles::scan(mounts, heap, cfg);
        decline(scan.refusedRemovals);
        {
            std::lock_guard<AvsServiceMutex> guard(mutex);
            entries->array.checkIdle();
        }
        add([](void *) noexcept {}); // 10016640
        enter(Part::control);
        control.fill(0);
        add([](void *) noexcept {}); // 100202F0 only logs
        enter(Part::commands);
        const auto timing =
            Ea3ShareSchedule::initial(cfg, profile(input.environment, "/env/profile/system_id", 32),
                                      entries->now->load(), input.clock);
        auto worker =
            std::make_unique<Commands>(d, m, heap, events, tasks, mutex, *entries, cfg, timing);
        worker->start();
        add([](void *p) noexcept { static_cast<Impl *>(p)->commands.reset(); });
        commands = std::move(worker);
        enter(Part::server);
        // 10035A00 repeats the idempotent teardown of the optional listener.
        listener.reset();
        add([](void *p) noexcept { static_cast<Impl *>(p)->listener.reset(); });
        // The nested stack is fixed only after the remaining owners start.
    }
    ~Impl() {
        control[16] = 1;
        finalizers.unwind();
    }
};
Ea3Share::Ea3Share(AvsDescriptors &d, AvsMutexes &m, AvsResourcePool &events, AvsTasks &tasks,
                   AvsAlarms &alarms, AvsBlockHeap &heap, AvsMountRegistry &mounts,
                   const Input &input, const BeforePart &before)
    : impl_(std::make_unique<Impl>(d, m, heap, tasks, input)) {
    impl_->start(d, m, events, tasks, alarms, heap, mounts, input, before);
}
Ea3Share::~Ea3Share() = default;
void Ea3Share::startPeers(AvsPrivateNetwork &net, AvsNetworkBootstrap &protocols,
                          AvsSynchronizationPools &sync, uint32_t limit,
                          const Ea3CacheListener::Retry &retry,
                          const std::function<void(PeerPart)> &before) {
    auto &s = *impl_;
    if (s.peersStarted)
        throw Error("EA3 share peers already initialized");
    s.peersStarted = true;
    if (s.cfg.image[202]) {
        if (before)
            before(PeerPart::listener);
        s.listener = std::make_unique<Ea3CacheListener>(
            s.taskService, Ea3CacheListener::loopback(s.descriptors, net, protocols, s.privateHeap),
            s.cfg.word(200), retry,
            [&s](uint32_t ip) { return s.circle.permits(ip, s.entries->now->load()); });
        s.add([](void *p) noexcept { static_cast<Impl *>(p)->listener.reset(); });
    }
    if (before)
        before(PeerPart::selection);
    s.circle.start(s.descriptors, s.mutexes, s.privateHeap, sync.conditionState(), limit, s.cfg,
                   s.software, {}, [&](Ea3ShareCircle::Stage stage) {
                       if (before)
                           before(stage == Ea3ShareCircle::Stage::configuration
                                      ? PeerPart::configuration
                                      : PeerPart::interfaceQuery);
                   });
    s.add([](void *p) noexcept { static_cast<Impl *>(p)->circle.stop(); });
}
Ea3Packages &Ea3Share::finish(AvsResourcePool &events, Ea3Packages::Input input,
                              const Ea3Packages::BeforePart &before) {
    auto &s = *impl_;
    if (!s.circle.state().commMutex || s.packages)
        throw Error("EA3 package initialization out of order");
    auto owner = std::make_unique<Ea3Packages>(s.descriptors,s.mutexes,s.privateHeap,events,
                                               s.taskService,std::move(input),before);
    s.add([](void *p) noexcept { static_cast<Impl *>(p)->packages.reset(); });
    s.packages = std::move(owner);
    if (before) before(Ea3Packages::Part::fix);
    if (!s.finalizers.fix(s.privateHeap)) throw Error("EA3 share finalizer fixation failed");
    return *s.packages;
}
const Ea3ShareConfig &Ea3Share::config() const {
    return impl_->cfg;
}
const Ea3ShareFiles &Ea3Share::files() const {
    return impl_->scan;
}
Ea3Share::State Ea3Share::state() const {
    auto &cmd = *impl_->commands;
    auto &entries = *impl_->entries;
    std::lock_guard<std::mutex> guard(cmd.lifecycle);
    return {impl_->mutex.token(),
            entries.array.lock->token(),
            entries.array.pool.descriptor(),
            entries.alarm,
            cmd.array.lock->token(),
            cmd.array.pool.descriptor(),
            cmd.event.token(),
            cmd.task,
            entries.now->load(),
            entries.offset,
            cmd.passes,
            uint32_t(impl_->finalizers.size()),
            cmd.entered,
            cmd.failed,
            impl_->listener ? impl_->listener->state() : Ea3CacheListener::State{},
            impl_->circle.state()};
}
bool Ea3Share::applyService(std::string_view path) {
    auto &s=*impl_;
    std::lock_guard<AvsServiceMutex> guard(s.mutex);
    const bool parsed=s.cfg.applyService(path,s.product,s.discardGeneration,[&s]{s.decline(1);});
    if (s.packages) s.packages->updatePolicy(s.cfg.dword(168),s.cfg.image[87]!=0);
    return parsed;
}
bool Ea3Share::wakeCommands() {
    return impl_->commands->event.signal(2);
}
bool Ea3Share::waitForPass(uint32_t pass, uint32_t milliseconds) const {
    auto &cmd = *impl_->commands;
    std::unique_lock<std::mutex> guard(cmd.lifecycle);
    return cmd.progress.wait_for(guard, std::chrono::milliseconds(milliseconds), [&] {
        return cmd.failed || cmd.passes >= pass;
    }) && !cmd.failed;
}
} // namespace rb
