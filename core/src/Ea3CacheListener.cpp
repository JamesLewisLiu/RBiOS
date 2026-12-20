#include "rb/AvsThreadLocal.hpp"
#include "rb/Binary.hpp"
#include "rb/Ea3CachePeers.hpp"
#include <chrono>
#include <condition_variable>
#include <mutex>

namespace rb {
struct Ea3CacheListener::Impl {
    AvsTasks &tasks;
    std::unique_ptr<Driver> driver;
    PeerGate gate;
    std::atomic<bool> stop{false};
    mutable std::mutex mutex;
    std::condition_variable wake;
    State state;
    Impl(AvsTasks &t, std::unique_ptr<Driver> io, PeerGate check)
        : tasks(t), driver(std::move(io)), gate(std::move(check)) {}
    void start(uint16_t port, const Retry &wait) {
        if (!driver || !gate || !wait)
            throw Error("EA3 cache listener requires platform services");
        const auto socket = driver->open();
        if (socket <= 0)
            throw Error("EA3 cache TCP socket creation failed");
        state.socket = uint32_t(socket);
        if (!driver->option(4, 1)) {
            ++state.warnings;
            ++state.optionFailures;
        }
        // 10035A90: the first attempt is immediate. Test the cap only at
        // multiples of 16 after each delayed failure, not on retry 300.
        for (;;) {
            ++state.bindCalls;
            if (driver->bind(port))
                break;
            const auto retries = state.bindCalls - 1;
            if (!(retries & 15)) {
                if (retries > 300)
                    throw Error("EA3 cache loopback bind retry limit reached");
                ++state.warnings;
            }
            if (!wait())
                throw Error("EA3 cache bind cancelled");
        }
        for (auto option : {2u, 3u})
            if (!driver->option(option, 1000))
                ++state.optionFailures;
        state.port = driver->port();
        const auto token = tasks.create(worker, reinterpret_cast<uintptr_t>(this), 20480, 1);
        if (token <= 0)
            throw Error("EA3 cache listener task creation failed");
        std::unique_lock<std::mutex> guard(mutex);
        state.task = uint32_t(token);
        if (!wake.wait_for(guard, std::chrono::seconds(5),
                           [&] { return state.entered || state.failed; }) ||
            state.failed)
            throw Error("EA3 cache listener task failed to enter");
    }
    static int32_t worker(uintptr_t arg) {
        auto &owner = *reinterpret_cast<Impl *>(arg);
        try {
            return owner.run();
        } catch (...) {
            std::lock_guard<std::mutex> guard(owner.mutex);
            owner.state.failed = true;
            owner.wake.notify_all();
            return -1;
        }
    }
    int32_t run() {
        if (!AvsThreadLocal::currentDescriptor())
            throw Error("Missing cache listener TLS");
        {
            std::lock_guard<std::mutex> guard(mutex);
            state.listening = driver->listen(1);
            state.entered = true;
            wake.notify_all();
        }
        // 100354A0 ignores listen's return. Timeouts repeat immediately;
        // all other accept failures incur a short backoff.
        while (!stop.load()) {
            uint32_t address = 0;
            const auto child = driver->accept(address, stop);
            if (child > 0) {
                const bool admitted = gate(address);
                driver->releasePeer();
                // The offline circle cannot authorize a peer. Do not acknowledge
                // a request if a future adapter changes this invariant.
                if (admitted)
                    throw Error("Active cache transfers are not available");
                std::lock_guard<std::mutex> guard(mutex);
                ++state.refused;
                wake.notify_all();
            } else if (!stop.load()) {
                std::unique_lock<std::mutex> guard(mutex);
                if (child == timeout)
                    ++state.timeouts;
                else {
                    ++state.errors;
                    wake.wait_for(guard, std::chrono::milliseconds(100),
                                  [&] { return stop.load(); });
                }
            }
        }
        return 0;
    }
    ~Impl() {
        // 10035BE0: signal, join, release the task, then close the socket.
        stop.store(true);
        wake.notify_all();
        if (state.task) {
            try {
                tasks.wait(state.task);
            } catch (...) { /* Release the completed task below. */
            }
            try {
                tasks.destroy(state.task);
            } catch (...) { /* Cancellation must finish. */
            }
        }
        driver.reset();
    }
};
Ea3CacheListener::Ea3CacheListener(AvsTasks &tasks, std::unique_ptr<Driver> driver, uint16_t port,
                                   Retry wait, PeerGate gate)
    : impl_(std::make_unique<Impl>(tasks, std::move(driver), std::move(gate))) {
    impl_->start(port, wait);
}
Ea3CacheListener::~Ea3CacheListener() = default;
Ea3CacheListener::State Ea3CacheListener::state() const {
    std::lock_guard<std::mutex> guard(impl_->mutex);
    return impl_->state;
}
bool Ea3CacheListener::waitForRefusal(uint32_t count, uint32_t milliseconds) const {
    std::unique_lock<std::mutex> guard(impl_->mutex);
    return impl_->wake.wait_for(guard, std::chrono::milliseconds(milliseconds), [&] {
        return impl_->state.failed || impl_->state.refused >= count;
    }) && !impl_->state.failed;
}
} // namespace rb
