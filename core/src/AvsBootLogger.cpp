#include "rb/AvsBootLogger.hpp"
#include "rb/AvsPath.hpp"
#include "rb/AvsPropertyPath.hpp"
#include "rb/AvsThreadLocal.hpp"
#include <algorithm>
#include <chrono>
#include <cstring>

namespace rb {
namespace {
const Property *field(const Property *log, const char *name) {
    return log ? referAvsProperty(*log,name).node : nullptr;
}
uint32_t number(const Property *log, const char *name, uint8_t type, uint32_t fallback) {
    const auto *node = field(log,name);
    if (!node) return fallback;
    const size_t size = type == 52 ? 1 : type == 5 ? 2 : 4;
    if (node->type != type || node->value.size() != size)
        throw Error(std::string("Invalid AVS logger field: ") + name);
    return uint32_t(node->integers().front());
}
std::string text(const Property *log, const char *key, size_t capacity, const char *fallback) {
    const auto *p = field(log,key);
    if (!p) return fallback;
    if (p->type != 11 || p->value.size() > capacity || p->value.empty() || p->value.back())
        throw Error(std::string("Invalid AVS logger string: ") + key);
    return std::string(reinterpret_cast<const char *>(p->value.data()));
}
} // namespace

AvsEarlyLog::AvsEarlyLog(const Property *log) {
    auto value = text(log,"level",8,"all");
    for (auto &c : value) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    constexpr std::string_view levels[] = {"disable","fatal","warning","info","misc","all"};
    const auto found = std::find(std::begin(levels), std::end(levels), value);
    if (found == std::end(levels)) throw Error("Invalid AVS log level");
    level_ = uint32_t(found - levels);
    buffer_.reserve(8192);
}
void AvsEarlyLog::write(uint32_t level, std::string_view line) {
    if (level <= level_ && !line.empty()) buffer_.append(line.data(),std::min(8192-buffer_.size(),line.size()));
}
AvsBootLogger::Settings AvsBootLogger::Settings::read(const Property *log) {
    Settings s;
    s.netsci = number(log,"netsci/enable",52,1) != 0;
    s.hookCount = number(log,"nr_shutdown_hook",7,8);
    s.xrpcBuffer = number(log,"netlog_xrpc_szbuf",7,0);
    s.retryCount = number(log,"netlog_xrpc_retry_count",5,3);
    s.retryTime = number(log,"netlog_xrpc_retry_time",7,1000);
    auto name = text(log,"basename",256,"/dev/raw/log/");
    auto path = resolveAvsPath("/",name);
    if (path.status < 0) throw Error("Invalid AVS logger basename");
    s.baseName = std::move(path.path);
    if (!name.empty() && name.back() == '/') s.baseName += '/';
    if (s.baseName.size() + 9 >= 248) throw Error("AVS logger basename too long");
    if (!number(log,"enable_console",52,1) || number(log,"enable_file",52,0) ||
        number(log,"enable_netlog",52,0) || (s.netsci && number(log,"enable_netsci",52,0)))
        throw Error("Unsupported AVS log destination; expected the cabinet console configuration");
    if (s.hookCount > (INT32_MAX - 20) / 16) throw Error("AVS shutdown hook storage overflow");
    const auto bytes = number(log,"sz_buf",7,4096);
    s.bufferBytes = 0;
    if (bytes) {
        if (bytes < 4) throw Error("AVS logger requires four non-empty buffer segments");
        s.bufferBytes = 4;
        while (s.bufferBytes <= bytes/2) s.bufferBytes *= 2;
        if (s.bufferBytes > INT32_MAX - 80) throw Error("AVS log buffer size overflow");
    }
    s.outputDelay = std::min(1000u,number(log,"output_delay",5,10));
    return s;
}

struct AvsBootLogger::Impl {
    struct Queue {
        AvsConditionState available;
        std::unique_ptr<AvsConditionState> space;
        AvsBlockHeap::Lease storage;
        uint32_t capacity = 0, used = 0;
        bool entered = false, stopping = false, ready = false;
        std::string console;
        Queue(AvsDescriptors &d, AvsResourcePool &pool, uint32_t limit) : available(d,pool,limit) {
            console.reserve(8192);
        }
        void deliver(std::string_view data) {
            // The console is a bounded memory sink, never a log in the game tree.
            if (data.size() > 8192) data.remove_prefix(data.size()-8192);
            if (data.size()+console.size() > 8192) console.erase(0,data.size()+console.size()-8192);
            console.append(data.data(),data.size());
        }
        void publish() {
            ready = used != 0;
            if (ready) available.wake.notify_all();
        }
        static int32_t dispatch(uintptr_t p) {
            auto &q = *reinterpret_cast<Queue *>(p);
            std::unique_lock<std::recursive_mutex> lock(q.available.mutex);
            q.entered = AvsThreadLocal::currentDescriptor() != 0;
            q.available.wake.notify_all();
            for (;;) {
                q.available.wake.wait(lock,[&] {return q.ready || q.stopping;});
                if (q.used) {
                    q.deliver({reinterpret_cast<const char *>(q.storage.get()+80),q.used});
                    q.used = 0;
                    q.space->wake.notify_all();
                }
                q.ready = false;
                if (q.stopping) return 0;
            }
        }
    };
    AvsTasks &tasks;
    AvsAlarms &alarms;
    uint32_t level, task = 0, alarm = 0;
    Settings settings;
    // The alarm service can already have copied the callback when it retires
    // a token. Detach the queue under the same gate before freeing its heap.
    struct Gate { std::mutex mutex; Queue *queue = nullptr; };
    std::shared_ptr<Gate> gate = std::make_shared<Gate>();
    std::unique_ptr<Queue> queue;
    std::unique_ptr<AvsServiceMutex> service, output;
    AvsBlockHeap::Lease hooks, console, inner, buffer, channel, outer, wrapper;

    Impl(AvsTasks &t, AvsAlarms &a, uint32_t filter) : tasks(t), alarms(a), level(filter) {}
    ~Impl() {
        { std::lock_guard<std::mutex> lock(gate->mutex); gate->queue = nullptr; }
        if (alarm) alarms.destroy(alarm);
        if (task) {
            { std::lock_guard<std::recursive_mutex> lock(queue->available.mutex);
              queue->stopping = true; queue->available.wake.notify_all(); }
            try { tasks.destroy(task); } catch (...) { /* Failed tasks have already unwound. */ }
        }
    }
    void start(const Property *log, const AvsEarlyLog &early, AvsDescriptors &d, AvsMutexes &m,
               AvsResourcePool &conditions, AvsBlockHeap &heap, uint32_t limit) {
        queue = std::make_unique<Queue>(d,conditions,limit);
        const auto created = tasks.create(Queue::dispatch,reinterpret_cast<uintptr_t>(queue.get()),4096,4);
        if (created <= 0) throw Error("Cannot start AVS log dispatcher");
        task = uint32_t(created);
        {
            std::unique_lock<std::recursive_mutex> lock(queue->available.mutex);
            if (!queue->available.wake.wait_for(lock,std::chrono::seconds(5),[&] { return queue->entered; }))
                throw Error("AVS log dispatcher did not enter with TLS");
        }
        service = std::make_unique<AvsServiceMutex>(d,m,"logger");
        settings = Settings::read(log);
        hooks = heap.reservePrivate(int32_t(16*settings.hookCount + 20));
        for (uint32_t i = 1; i < settings.hookCount; ++i) {
            // Keep the free-chain links as byte offsets, not x86 pointers.
            const uint32_t next = 20 + i*16;
            std::memcpy(hooks.get() + next - 12, &next, 4);
        }
        console = heap.reservePrivate(24);
        inner = heap.reservePrivate(20); // one active console destination
        if (settings.bufferBytes) {
            buffer = heap.reservePrivate(36);
            channel = heap.reservePrivate(64);
            queue->capacity = settings.bufferBytes;
            queue->storage = heap.reservePrivate(int32_t(settings.bufferBytes + 80));
            queue->space = std::make_unique<AvsConditionState>(d,conditions,limit);
            gate->queue = queue.get();
            const int32_t token = alarms.create([signal=gate](uint64_t) {
                std::lock_guard<std::mutex> gateLock(signal->mutex);
                if (auto *q = signal->queue) {
                    std::lock_guard<std::recursive_mutex> lock(q->available.mutex);
                    q->publish();
                }
                return false;
            });
            if (token <= 0) throw Error("AVS log alarm unavailable");
            alarm = uint32_t(token);
            outer = heap.reservePrivate(20);
        }
        wrapper = heap.reservePrivate(settings.bufferBytes ? 36 : 24);
        output = std::make_unique<AvsServiceMutex>(d,m,"logger output");
        write(1,early.bytes());
    }
    void write(uint32_t severity, std::string_view bytes) {
        if (severity > level || bytes.empty()) return;
        std::lock_guard<AvsServiceMutex> serialize(*output);
        std::unique_lock<std::recursive_mutex> lock(queue->available.mutex);
        if (!queue->capacity) { queue->deliver(bytes); return; }
        while (!bytes.empty()) {
            const size_t n = std::min<size_t>(bytes.size(),queue->capacity-queue->used);
            std::memcpy(queue->storage.get()+80+queue->used,bytes.data(),n);
            queue->used += uint32_t(n);
            bytes.remove_prefix(n);
            if (!bytes.empty() || !settings.outputDelay) {
                queue->publish();
                waitForDrain(lock);
            } else if (alarms.setOnce(alarm,settings.outputDelay) < 0) {
                throw Error("AVS log buffer alarm failed");
            }
        }
    }
    void waitForDrain(std::unique_lock<std::recursive_mutex> &lock) {
        if (!queue->space->wake.wait_for(lock,std::chrono::seconds(5),[&] {return !queue->used;}))
            throw Error("AVS log dispatcher did not drain");
    }
    std::string flush() {
        std::lock_guard<AvsServiceMutex> serialize(*output);
        std::unique_lock<std::recursive_mutex> lock(queue->available.mutex);
        if (queue->used) { queue->publish(); waitForDrain(lock); }
        return queue->console;
    }
};

AvsBootLogger::AvsBootLogger(const Property *log, const AvsEarlyLog &early, AvsDescriptors &d,
                             AvsMutexes &mutexes, AvsSynchronizationPools &sync, AvsTasks &tasks,
                             AvsAlarms &alarms, AvsBlockHeap &heap, uint32_t limit)
    : impl_(std::make_unique<Impl>(tasks,alarms,early.level())) {
    impl_->start(log,early,d,mutexes,sync.conditionState(),heap,limit);
}
AvsBootLogger::~AvsBootLogger() = default;
AvsBootLogger::Handles AvsBootLogger::handles() const {
    return {impl_->queue->available.token(),impl_->task,impl_->service->token(),
            impl_->queue->space ? impl_->queue->space->token() : 0,impl_->alarm,impl_->output->token()};
}
void AvsBootLogger::write(uint32_t level, std::string_view bytes) { impl_->write(level,bytes); }
std::string AvsBootLogger::flush() { return impl_->flush(); }
} // namespace rb
