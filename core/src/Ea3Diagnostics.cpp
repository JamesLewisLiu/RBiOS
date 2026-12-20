#include "rb/Ea3Diagnostics.hpp"
#include "rb/AvsThreadLocal.hpp"
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace rb {
struct Ea3Diagnostics::Impl {
    AvsTasks &tasks;
    std::array<uint8_t, 1064> owner{};
    AvsOfflineDatagram icmp, udp;
    std::unique_ptr<AvsServiceMutex> mutex;
    std::unique_ptr<Ea3Balancer> timer;
    Lookup lookup;
    State info;
    std::mutex lifecycle;
    std::condition_variable changed;
    bool stopping = false;
    Impl(AvsDescriptors &d, AvsPrivateNetwork &n, AvsNetworkBootstrap &p, AvsTasks &t, Lookup query)
        : tasks(t), icmp(d, n, p), udp(d, n, p), lookup(std::move(query)) {}
    void put(unsigned at, uint32_t n) {
        std::memcpy(owner.data() + at, &n, 4);
    }
    void start(AvsDescriptors &d, AvsMutexes &m, AvsBlockHeap &heap, uint16_t tag,
               const std::function<uint64_t()> &clock, const BeforePart &before) {
        if (!clock || !lookup)
            throw Error("EA3 diagnostics dependencies missing");
#ifdef _WIN32
        put(8, uint32_t(_getpid()));
#else
        put(8, uint32_t(getpid()));
#endif
        put(12, 4096);
        if (before)
            before(Part::icmp);
        info.icmp = icmp.open(heap, AvsOfflineDatagram::Kind::icmp);
        put(32, info.icmp);
        if (before)
            before(Part::udp);
        info.udp = udp.open(heap, AvsOfflineDatagram::Kind::udp);
        put(36, info.udp);
        mutex = std::make_unique<AvsServiceMutex>(d, m, "EA3 diagnostics");
        info.mutex = mutex->token();
        put(548, info.mutex);
        timer = std::make_unique<Ea3Balancer>(heap, tag, "traceroute", 1000, false, true, clock());
        if (!timer->active())
            throw Error("EA3 diagnostic timer unavailable");
        put(16, 0);
        put(20, 4);
        put(24, 1000);
        put(28, 3);
        if (before)
            before(Part::task);
        const auto id = tasks.create(worker, reinterpret_cast<uintptr_t>(this), 4096, 2);
        if (id <= 0)
            throw Error("EA3 diagnostic task creation failed");
        info.task = uint32_t(id);
        put(4, info.task);
        std::unique_lock<std::mutex> lock(lifecycle);
        if (!changed.wait_for(lock, std::chrono::seconds(5),
                              [&] { return info.entered || info.failed; }) ||
            info.failed)
            throw Error("EA3 diagnostic task did not enter");
    }
    static int32_t worker(uintptr_t arg) {
        auto &s = *reinterpret_cast<Impl *>(arg);
        try {
            if (!AvsThreadLocal::currentDescriptor())
                throw Error("Missing EA3 diagnostics TLS");
            for (;;) {
                // 1001F610: the absent-service branch never selects a target.
                const bool present = s.lookup();
                std::unique_lock<std::mutex> lock(s.lifecycle);
                ++s.info.polls;
                s.info.entered = true;
                s.info.servicePresent = present;
                s.changed.notify_all();
                if (s.changed.wait_for(lock, std::chrono::milliseconds(100),
                                       [&] { return s.stopping; }))
                    return 0;
            }
        } catch (...) {
            std::lock_guard<std::mutex> lock(s.lifecycle);
            s.info.failed = true;
            s.changed.notify_all();
            return -1;
        }
    }
    ~Impl() {
        if (info.task) {
            {
                std::lock_guard<std::mutex> guard(lifecycle);
                stopping = true;
                owner[44] = 1;
                changed.notify_all();
            }
            try {
                tasks.wait(info.task);
            } catch (...) { /* Release the completed task. */
            }
            try {
                tasks.destroy(info.task);
            } catch (...) { /* Continue unwinding the owner. */
            }
        }
        // 1001FEB0 releases the timer and mutex, then UDP and ICMP.
        timer.reset();
        mutex.reset();
    }
};
Ea3Diagnostics::Ea3Diagnostics(AvsDescriptors &d, AvsMutexes &m, AvsBlockHeap &heap,
                               AvsPrivateNetwork &n, AvsNetworkBootstrap &p, AvsTasks &tasks,
                               uint16_t tag, const std::function<uint64_t()> &clock, Lookup lookup,
                               const BeforePart &before)
    : impl_(std::make_unique<Impl>(d, n, p, tasks, std::move(lookup))) {
    impl_->start(d, m, heap, tag, clock, before);
}
Ea3Diagnostics::~Ea3Diagnostics() = default;
Ea3Diagnostics::State Ea3Diagnostics::state() const {
    std::lock_guard<std::mutex> guard(impl_->lifecycle);
    return impl_->info;
}
bool Ea3Diagnostics::waitForPoll(uint32_t count, uint32_t ms) const {
    std::unique_lock<std::mutex> guard(impl_->lifecycle);
    return impl_->changed.wait_for(guard, std::chrono::milliseconds(ms), [&] {
        return impl_->info.polls >= count || impl_->info.failed;
    }) && !impl_->info.failed;
}
} // namespace rb
