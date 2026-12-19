#include "rb/Ea3Bookkeeping.hpp"
#include "rb/AvsPropertyStat.hpp"
#include "rb/AvsThreadLocal.hpp"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <utility>

namespace rb {
namespace {
constexpr uint32_t workspaceSize = 2560;
constexpr uint32_t stopMask = 0x80000003u;
struct Frame {
    std::array<uint8_t, 256> header{};
    size_t length = 0;
    // 1001AC30: the destination is a real, bounded type-20 descriptor.
    static void append(AvsDescriptors &descriptors, uint32_t token, const uint8_t *bytes,
                       size_t n) {
        uintptr_t payload = 0;
        if (!descriptors.lookup(token, &payload) || !payload || ((token >> 17) & 63) != 20)
            throw Error("Invalid bookkeeping header descriptor");
        auto &frame = *reinterpret_cast<Frame *>(payload);
        if (n > frame.header.size() - frame.length)
            throw Error("Bookkeeping header exceeds 256 bytes");
        std::copy_n(bytes, n, frame.header.data() + frame.length);
        frame.length += n;
    }
    void prepare(unsigned bank, const Ea3BookkeepingData &data, AvsDescriptors &d,
                 AvsBlockHeap &heap) {
        auto work = heap.reservePrivate(workspaceSize);
        const auto doc = data.document(bank);
        if (packedPropertyStat(doc.root).minimumBytes > workspaceSize)
            throw Error("Bookkeeping export workspace exhausted");
        const auto bytes = doc.encode();
        const size_t prefix = bank == 2 ? 80 : 148;
        if (bytes.size() != prefix + (bank == 2 ? 152 : 644))
            throw Error("Unexpected bookkeeping property layout");
        std::copy(bytes.begin(), bytes.end(), work.get());
        const auto token = d.allocate(20, nullptr, reinterpret_cast<uintptr_t>(this));
        if (!token)
            throw Error("Bookkeeping header descriptor exhausted");
        try {
            append(d, token, work.get(), prefix);
        } catch (...) {
            d.release(token);
            throw;
        }
        d.release(token);
    }
    Bytes encode(unsigned bank, const Ea3BookkeepingData &data) const {
        auto bytes = data.document(bank).encode();
        if (bytes.size() != length + (bank == 2 ? 152 : 644) ||
            !std::equal(header.begin(), header.begin() + length, bytes.begin()))
            throw Error("Bookkeeping property header changed");
        return bytes;
    }
};
} // namespace
struct Ea3Bookkeeping::Impl {
    AvsTasks &tasks;
    Clock clock;
    IO io;
    AvsServiceMutex mutex;
    AvsEvent event;
    std::array<Frame, 3> frames;
    Ea3BookkeepingData data;
    mutable std::mutex lifecycle;
    std::condition_variable progress;
    State info{};
    Impl(AvsDescriptors &d, AvsMutexes &m, AvsResourcePool &pool, AvsTasks &t, Clock readClock,
         IO access)
        : tasks(t), clock(std::move(readClock)), io(std::move(access)),
          mutex(d, m, "EA3 bookkeeping"), event(d, pool) {
        if (!clock || !io.read)
            throw Error("Missing bookkeeping platform inputs");
        info.mutex = mutex.token();
        info.event = event.token();
    }
    bool restore(unsigned bank, AvsBlockHeap &heap) {
        std::optional<Bytes> bytes;
        try {
            bytes = io.read(bank);
        } catch (const Error &) {
            info.invalidMask |= 1u << bank;
            return false;
        }
        if (!bytes)
            return false;
        auto area = heap.reservePrivate(workspaceSize);
        try {
            if (bytes->size() > workspaceSize)
                throw Error("Oversized bookkeeping document");
            std::copy(bytes->begin(), bytes->end(), area.get());
            const auto doc =
                PropertyDocument::decode(Bytes(area.get(), area.get() + bytes->size()));
            if (packedPropertyStat(doc.root).minimumBytes <= workspaceSize &&
                data.import(bank, doc))
                return true;
        } catch (const Error &) { /* The original read path keeps the initialized bank. */
        }
        info.invalidMask |= 1u << bank;
        return false;
    }
    void start(AvsDescriptors &d, AvsBlockHeap &heap) {
        for (unsigned i = 0; i < 3; ++i) {
            frames[i].prepare(i, data, d, heap);
            if (restore(i, heap))
                info.loadedMask |= 1u << i;
        }
        const auto id = tasks.create(worker, reinterpret_cast<uintptr_t>(this), 4096, 3);
        if (id <= 0)
            throw Error("EA3 bookkeeping worker creation failed");
        info.task = uint32_t(id);
        std::unique_lock<std::mutex> guard(lifecycle);
        if (!progress.wait_for(guard, std::chrono::seconds(5),
                               [&] { return info.entered || info.failed; }) ||
            info.failed)
            throw Error("EA3 bookkeeping worker did not enter with AVS TLS");
    }
    static int32_t worker(uintptr_t arg) {
        auto &self = *reinterpret_cast<Impl *>(arg);
        try {
            if (!AvsThreadLocal::currentDescriptor())
                throw Error("Missing bookkeeping worker TLS");
            self.data.begin(self.clock());
            {
                std::lock_guard<std::mutex> lock(self.lifecycle);
                self.info.entered = true;
                self.progress.notify_all();
            }
            uint64_t delay = 1;
            for (;;) {
                uint32_t bits = 0;
                const auto status = self.event.wait(UINT32_MAX, AvsEvent::any, &bits, delay);
                if (status && status != AvsEvent::timeout)
                    throw Error("EA3 bookkeeping wait failed");
                const auto now = self.clock();
                std::array<Bytes, 3> writes;
                {
                    std::lock_guard<AvsServiceMutex> lock(self.mutex);
                    const auto tick = self.data.tick(now, bits, status == AvsEvent::timeout);
                    delay = tick.waitMs;
                    for (unsigned i = 0; i < writes.size(); ++i)
                        if (tick.signals & (1u << i))
                            writes[i] = self.frames[i].encode(i, self.data);
                }
                // The original takes its snapshots under the mutex and releases
                // the mutex before I/O. Failed writes do not terminate dispatch.
                uint32_t attempted = 0, failed = 0;
                for (unsigned i = 0; i < writes.size(); ++i)
                    if (!writes[i].empty()) {
                        ++attempted;
                        bool saved = false;
                        try {
                            saved = self.io.write && self.io.write(i, writes[i]);
                        } catch (...) {
                            saved = false;
                        }
                        if (!saved) {
                            ++failed;
                            if (self.io.writeError)
                                self.io.writeError(i);
                        }
                    }
                {
                    std::lock_guard<std::mutex> lock(self.lifecycle);
                    self.info.attempts += attempted;
                    self.info.failures += failed;
                    ++self.info.passes;
                    self.progress.notify_all();
                }
                if (bits & 0x80000000u)
                    return 0;
            }
        } catch (...) {
            std::lock_guard<std::mutex> lock(self.lifecycle);
            self.info.failed = true;
            self.progress.notify_all();
            return -1;
        }
    }
    void stop() noexcept {
        if (!info.task)
            return;
        // 10019980 requests both activity banks even on immediate teardown.
        try {
            std::lock_guard<AvsServiceMutex> lock(mutex);
            data.rollover(clock());
        } catch (...) {
            std::lock_guard<std::mutex> lock(lifecycle);
            info.failed = true;
        }
        event.signal(stopMask);
        try {
            tasks.wait(info.task);
        } catch (...) {
            std::lock_guard<std::mutex> lock(lifecycle);
            info.failed = true;
        }
        try {
            tasks.destroy(info.task);
        } catch (...) {
            std::lock_guard<std::mutex> lock(lifecycle);
            info.failed = true;
        }
        std::lock_guard<std::mutex> lock(lifecycle);
        info.task = 0;
        info.entered = false;
        progress.notify_all();
    }
    ~Impl() {
        stop();
    }
};
Ea3Bookkeeping::Ea3Bookkeeping(AvsDescriptors &d, AvsMutexes &m, AvsResourcePool &events,
                               AvsBlockHeap &heap, AvsTasks &tasks, Clock clock, IO access)
    : impl_(std::make_unique<Impl>(d, m, events, tasks, std::move(clock), std::move(access))) {
    impl_->start(d, heap);
}
Ea3Bookkeeping::~Ea3Bookkeeping() = default;
Ea3Bookkeeping::State Ea3Bookkeeping::state() const {
    std::lock_guard<std::mutex> lock(impl_->lifecycle);
    return impl_->info;
}
Ea3BookkeepingData::Reply Ea3Bookkeeping::command(Ea3BookkeepingData::Command cmd, uint32_t a,
                                                  uint32_t b) {
    std::lock_guard<AvsServiceMutex> lock(impl_->mutex);
    const auto status = state();
    if (!status.entered || status.failed)
        throw Error("Bookkeeping task is not running");
    auto reply = impl_->data.command(cmd, a, b, impl_->clock());
    if (reply.signals && !impl_->event.signal(reply.signals))
        throw Error("Bookkeeping signal failed");
    return reply;
}
bool Ea3Bookkeeping::waitForPass(uint64_t minimum, uint32_t timeoutMs) const {
    std::unique_lock<std::mutex> lock(impl_->lifecycle);
    return impl_->progress.wait_for(lock, std::chrono::milliseconds(timeoutMs),
                                    [&] {
                                        return impl_->info.passes >= minimum ||
                                               impl_->info.failed || !impl_->info.entered;
                                    }) &&
           impl_->info.passes >= minimum && !impl_->info.failed;
}
void Ea3Bookkeeping::stop() noexcept {
    impl_->stop();
}
} // namespace rb
