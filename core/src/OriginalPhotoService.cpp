#include "rb/OriginalPhotoService.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsPropertyStat.hpp"
#include "rb/AvsThreadLocal.hpp"
#include "rb/Ea3PrimaryClient.hpp"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>

namespace rb {
namespace {
constexpr AvsConfigField fields[] = {
    {3,0,1,"uploader/enable",0,nullptr},
    {3,1,1,"uploader/use_resume",0,nullptr},
    {7,4,4,"uploader/sz_prop_buf",16384,nullptr},
    {7,8,4,"uploader/sz_post_buf",2097152,nullptr},
    {5,12,2,"uploader/nr_apply_files",4,nullptr},
    {5,14,2,"uploader/retry_max_count",4,nullptr},
    {5,16,2,"uploader/retry_ini_interval",3,nullptr},
    {5,18,2,"uploader/retry_max_interval",15,nullptr},
    {5,20,2,"uploader/restart_max_count",2,nullptr},
    {5,22,2,"uploader/restart_interval",15,nullptr}
};
uint32_t word(const uint8_t *p) {
    uint32_t v;
    std::memcpy(&v,p,4);
    return v;
}
} // namespace
OriginalPhotoService::Config OriginalPhotoService::import(const Property &root) {
    if (root.name != "config" || root.type != 1 || packedPropertyStat(root).minimumBytes > 0x100000)
        throw Error("Invalid uploader configuration root");
    Config config{};
    for (const auto &f : fields) importAvsConfigField(&root,f,config.data(),config.size());
    return config;
}
struct OriginalPhotoService::Impl {
    Context services;
    State info;
    std::unique_ptr<Ea3StandaloneClient> rpc;
    std::array<AvsBlockHeap::Lease,6> work{};
    std::unique_ptr<AvsServiceMutex> mutex, status;
    std::unique_ptr<AvsEvent> event;
    std::optional<PropertyDocument> queue;
    std::atomic<bool> stopRequested{false};
    mutable std::mutex gate;
    std::mutex lifecycle;
    std::condition_variable changed;
    explicit Impl(const Context &context) : services(context) {}

    static int32_t run(uintptr_t value) {
        auto &s = *reinterpret_cast<Impl *>(value);
        try {
            if (!AvsThreadLocal::currentDescriptor()) throw Error("Uploader worker lacks AVS TLS");
            // 100559D0 waits for the actual service list before inspecting
            // the in-memory property root. Registration alone leaves it waiting.
            while (!s.stopRequested) {
                const bool available = s.services.available();
                {
                    std::lock_guard<std::mutex> lock(s.gate);
                    ++s.info.polls;
                    s.info.waiting = !available;
                    s.info.idle = available;
                }
                s.changed.notify_all();
                if (available) break;
                uint32_t bits = 0;
                const auto rc = s.event->wait(0x7fffffffu,AvsEvent::any,&bits,100);
                if (rc && rc != AvsEvent::timeout) throw Error("Uploader service wait failed");
            }
            while (!s.stopRequested) {
                {
                    std::lock_guard<AvsServiceMutex> guard(*s.mutex);
                    if (s.queue->root.child("item"))
                        throw Error("Photo transaction not bound");
                }
                uint32_t bits = 0;
                if (s.event->wait(0x80000000u,AvsEvent::any,&bits))
                    throw Error("Uploader item wait failed");
            }
            return 0;
        } catch (...) {
            std::lock_guard<std::mutex> lock(s.gate);
            s.info.failed = true;
            s.changed.notify_all();
            return -1;
        }
    }
    void start() {
        auto &c = services;
        if (!c.load || !c.registerModule || !c.available)
            throw Error("Missing uploader services");
        // 10053C60 -> EA3 ordinal 2. The configuration workspace is
        // released before the outer status mutex is allocated.
        rpc = std::make_unique<Ea3StandaloneClient>(c.descriptors,c.mutexes,c.events,
                                                   c.tasks,c.privateHeap,0x200000,"SHIFT_JIS");
        const auto client = rpc->state();
        info.rpcTask = client.worker;
        info.capacity = client.bufferCapacity;
        info.format = client.format;
        {
            const auto doc = c.load();
            if (!doc) throw Error("Mounted /prop/uploader.xml unavailable");
            info.config = OriginalPhotoService::import(doc->root);
        }
        info.enabled = info.config[0] != 0;
        if (info.enabled) {
            // 10055C90, six distinct standard heap reservations in PE order.
            const auto n = word(info.config.data()+12)&65535u;
            info.requests = {word(info.config.data()+8),word(info.config.data()+4),
                             16*n,548*n,28*n,32*(n+1)};
            for (size_t i=0;i<work.size();++i) {
                const auto bytes = info.requests[i];
                if (!bytes || bytes > INT32_MAX) throw Error("Invalid uploader allocation");
                work[i] = c.standardHeap.reserveStandard(int32_t(bytes));
            }
            queue.emplace();
            queue->root.name = "uploader";
            if (packedPropertyStat(queue->root).minimumBytes > info.requests[1])
                throw Error("Insufficient uploader property workspace");
            c.registerModule();
            mutex = std::make_unique<AvsServiceMutex>(c.descriptors,c.mutexes,"uploader");
            info.mutex = mutex->token();
            event = std::make_unique<AvsEvent>(c.descriptors,c.events);
            info.event = event->token();
            const auto task = c.tasks.create(run,reinterpret_cast<uintptr_t>(this),4096,2);
            if (task <= 0) throw Error("Uploader task admission failed");
            info.worker = uint32_t(task);
            std::unique_lock<std::mutex> lock(gate);
            if (!changed.wait_for(lock,std::chrono::seconds(5),[&] {return info.polls || info.failed;}) ||
                info.failed) throw Error("Uploader worker initialization failed");
        }
        status = std::make_unique<AvsServiceMutex>(c.descriptors,c.mutexes,"photo status");
        info.statusMutex = status->token();
    }
    void stop() noexcept {
        // 10055280. The worker must exit before its event, property tree,
        // allocation records or service callbacks can be released.
        std::lock_guard<std::mutex> owner(lifecycle);
        if (stopRequested.exchange(true)) return;
        if (info.worker) {
            event->signal(UINT32_MAX);
            try { services.tasks.wait(info.worker); } catch (...) {}
            try { services.tasks.destroy(info.worker); } catch (...) {}
        }
        event.reset();
        mutex.reset();
        queue.reset();
        for (auto it=work.rbegin();it!=work.rend();++it) it->reset();
        rpc.reset();
        status.reset();
        std::lock_guard<std::mutex> lock(gate);
        info = {};
    }
    ~Impl() { stop(); }
};
OriginalPhotoService::OriginalPhotoService(const Context &context)
    : impl_(std::make_unique<Impl>(context)) {
    impl_->start();
}
OriginalPhotoService::~OriginalPhotoService() = default;
OriginalPhotoService::State OriginalPhotoService::state() const {
    std::lock_guard<std::mutex> lock(impl_->gate);
    return impl_->info;
}
void OriginalPhotoService::stop() noexcept { impl_->stop(); }
} // namespace rb
