#include "rb/Ea3PrimaryClient.hpp"
#include "rb/Ea3TrackerEvents.hpp"
#include "rb/Ea3MessageEvents.hpp"
#include "rb/Ea3ServiceList.hpp"
#include "rb/AvsThreadLocal.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <list>
#include <stdexcept>

namespace rb {
namespace {
void put(uint8_t *p, uint32_t value) {
    std::memcpy(p, &value, 4);
}
uint32_t get(const uint8_t *p) {
    uint32_t value;
    std::memcpy(&value, p, 4);
    return value;
}
AvsBlockHeap::Lease high(AvsBlockHeap &heap, uint64_t bytes) {
    if (bytes > INT32_MAX)
        throw Error("EA3 private work size exceeds the supported range");
    return heap.reservePrivate(int32_t(bytes), AvsBlockHeap::End::high);
}
// Separate from the local method registry: every client has its own two
// buffers and task. Startup has an empty queue and no remote operation.
class RpcWorker {
  public:
    RpcWorker(AvsTasks &tasks, AvsBlockHeap &heap, const Ea3ClientSetup::Arguments &args)
        : tasks_(tasks), capacity_(args.words[12] ? args.words[12] : 4096),
          work_(high(heap, 88ull + 2ull * capacity_)), request_{work_.get() + 88, capacity_},
          response_{request_.data + capacity_, capacity_} {
        auto *base = work_.get();
        put(base, uint32_t(request_.data - base));
        put(base + 4, capacity_);
        put(base + 12, uint32_t(response_.data - base));
        put(base + 16, capacity_);
        put(base + 28, Ea3PrimaryClient::format(args.text[10]));
    }
    void start(AvsDescriptors &d, AvsMutexes &m, AvsResourcePool &events, uint32_t timeout) {
        wake_ = std::make_unique<AvsEvent>(d, events);
        put(work_.get() + 44, wake_->token());
        mutex_ = std::make_unique<AvsServiceMutex>(d, m, "EA3 XRPC client");
        put(work_.get() + 48, mutex_->token());
        put(work_.get() + 52, 60000);
        completion_ = std::make_unique<AvsEvent>(d, events);
        put(work_.get() + 80, completion_->token());
        auto id = tasks_.create(run, reinterpret_cast<uintptr_t>(this), 32768, 2);
        if (id <= 0)
            throw Error("EA3 XRPC task creation failed");
        task_ = uint32_t(id);
        put(work_.get() + 40, task_);
        std::unique_lock<std::mutex> lock(lifecycle_);
        if (!progress_.wait_for(lock, std::chrono::seconds(5),
                                [&] { return entered_ || failed_; }) ||
            failed_)
            throw Error("EA3 XRPC worker did not enter with AVS TLS");
        if (timeout)
            put(work_.get() + 52, timeout);
    }
    ~RpcWorker() {
        if (task_) {
            {
                std::lock_guard<AvsServiceMutex> lock(*mutex_);
                work_.get()[60] = 1;
                wake_->signal(2);
            }
            try {
                tasks_.wait(task_);
            } catch (...) { /* destroy still owns the descriptor */
            }
            try {
                tasks_.destroy(task_);
            } catch (...) { /* worker has already exited */
            }
        }
        completion_.reset();
        mutex_.reset();
        wake_.reset();
    }
    std::optional<int32_t> prepare(Ea3Xrpc &registry,Ea3ServiceList &services, AvsBlockHeap &heap,
                                   bool enabled,bool halted,bool external,Ea3Xrpc::Binding binding,
                                   Ea3PrimaryClient::Work job = {}) {
        // 1000DA40 -> 1000D29C. The temporary work is released on every
        // rejected request, including a lookup without a resolved address.
        if (!mutex_ || !mutex_->token()) return -2;
        AvsBlockHeap::Lease call(static_cast<uint8_t *>(heap.allocatePrivate(440)),AvsBlockHeap::Free{&heap});
        if (!call) return -1;
        std::lock_guard<AvsServiceMutex> lock(*mutex_);
        if (work_.get()[60]) return -2;
        if (!enabled) return -3;
        unsigned index;
        switch (binding) {
        case Ea3Xrpc::Binding::servicesGet: index=0; break;
        case Ea3Xrpc::Binding::pcbtrackerAlive: index=1; break;
        case Ea3Xrpc::Binding::messageGet: index=3; break;
        case Ea3Xrpc::Binding::facilityGet: index=4; break;
        default: return -4;
        }
        if (index>=registry.moduleCount()) return -4;
        const auto &module=registry.module(index);
        const auto *method=registry.lookup(module.name,binding==Ea3Xrpc::Binding::pcbtrackerAlive ? "alive" : "get");
        if (!method || method->binding != binding) return -4;
        if (halted && !module.internal) return -5;
        if (module.name.empty()) return -6;
        // A configured transport resolves its own exact URL. Keep the
        // registry, service option and halt checks above for both routes.
        if (!external) {
            const auto endpoint=services.lookup(module.serviceName());
            if (!endpoint) return -7;
            if (endpoint->path.empty()) return -8;
            if (endpoint->path.back()=='+' && module.name.size()>=177-endpoint->path.size()) return -9;
        }
        if (!job.perform || !job.complete) return std::nullopt;
        // 1000D910 links a 440-byte call at the tail. The list owns the
        // original allocation until the worker has finished its operation.
        put(call.get()+400,uint32_t(-15));
        std::unique_lock<std::mutex> guard(lifecycle_);
        if (!entered_ || failed_) return -2;
        try {
            queue_.push_back({std::move(call),std::move(job)});
        } catch (const std::bad_alloc &) {
            return -1;
        }
        if (!wake_->signal(1)) {
            queue_.pop_back();
            return -2;
        }
        ++pending_;
        return 0;
    }
    void drain() {
        std::unique_lock<std::mutex> lock(lifecycle_);
        progress_.wait(lock,[&] { return pending_==0 || failed_; });
    }
    void describe(Ea3PrimaryClient::State &s) const {
        s.worker = task_;
        s.wake = wake_->token();
        s.completion = completion_->token();
        s.rpcMutex = mutex_->token();
        s.bufferCapacity = capacity_;
        s.format = get(work_.get() + 28);
        s.timeout = get(work_.get() + 52);
        std::lock_guard<std::mutex> lock(lifecycle_);
        s.workerEntered = entered_ && !failed_;
    }

  private:
    static int32_t run(uintptr_t context) {
        auto &self = *reinterpret_cast<RpcWorker *>(context);
        try {
            {
                std::lock_guard<std::mutex> lock(self.lifecycle_);
                self.entered_ = AvsThreadLocal::currentDescriptor() != 0;
                self.failed_ = !self.entered_;
                self.progress_.notify_all();
                if (!self.entered_)
                    return -1;
            }
            for (;;) {
                uint32_t bits = 0;
                if (self.wake_->wait(UINT32_MAX, AvsEvent::any, &bits) != 0)
                    throw Error("XRPC wait failed");
                // 1000E640 detaches the entire FIFO under the lock. Network
                // and completion calls never run under the client mutex.
                std::list<Call> batch;
                bool stopping;
                {
                    std::lock_guard<AvsServiceMutex> lock(*self.mutex_);
                    stopping=self.work_.get()[60]!=0;
                    batch.splice(batch.end(),self.queue_);
                }
                for (auto &call : batch) {
                    bool ok=true;
                    try { call.job.perform(); }
                    catch (...) { ok=false; }
                    call.storage.reset();
                    call.job.complete(ok);
                    call.job={};
                    std::lock_guard<std::mutex> guard(self.lifecycle_);
                    --self.pending_;
                    self.progress_.notify_all();
                }
                if (stopping) return 0;
            }
        } catch (...) {
            std::lock_guard<std::mutex> lock(self.lifecycle_);
            self.failed_ = true;
            self.progress_.notify_all();
            return -1;
        }
    }
    struct Call {
        AvsBlockHeap::Lease storage;
        Ea3PrimaryClient::Work job;
    };
    std::list<Call> queue_;
    size_t pending_ = 0;
    AvsTasks &tasks_;
    uint32_t capacity_;
    AvsBlockHeap::Lease work_;
    AvsArenaSpan request_, response_;
    std::unique_ptr<AvsEvent> wake_, completion_;
    std::unique_ptr<AvsServiceMutex> mutex_;
    uint32_t task_ = 0;
    mutable std::mutex lifecycle_;
    std::condition_variable progress_;
    bool entered_ = false, failed_ = false;
};
} // namespace
struct Ea3StandaloneClient::Impl : RpcWorker {
    using RpcWorker::RpcWorker;
};
Ea3StandaloneClient::Ea3StandaloneClient(AvsDescriptors &d,AvsMutexes &m,AvsResourcePool &events,
        AvsTasks &tasks,AvsBlockHeap &heap,uint32_t capacity,std::string_view encoding) {
    Ea3ClientSetup::Arguments args{};
    args.words[12] = capacity;
    args.text[10] = encoding;
    impl_ = std::make_unique<Impl>(tasks,heap,args);
    impl_->start(d,m,events,0);
}
Ea3StandaloneClient::~Ea3StandaloneClient() = default;
Ea3PrimaryClient::State Ea3StandaloneClient::state() const {
    Ea3PrimaryClient::State value{};
    impl_->describe(value);
    return value;
}
uint32_t Ea3PrimaryClient::format(std::string_view encoding) {
    // AVS 1006B960, EA3 1000E5E0. Unknown names have the same zero
    // encoding value as "none"; 1000E470 always adds the low format bits.
    static constexpr std::pair<std::string_view, uint32_t> encodings[] = {
        {"ASCII", 32},      {"EUC-JP", 96},     {"EUCJP", 96},      {"EUC_JP", 96},
        {"ISO-8859-1", 64}, {"ISO_8859-1", 64}, {"SHIFT-JIS", 128}, {"SHIFT_JIS", 128},
        {"SJIS", 128},      {"UTF-8", 160},     {"UTF8", 160}};
    const auto same = [](char c, char upper) {
        return ((c >= 'a' && c <= 'z') ? c - 32 : c) == upper;
    };
    for (const auto &entry : encodings)
        if (encoding.size() == entry.first.size() &&
            std::equal(encoding.begin(), encoding.end(), entry.first.begin(), same))
            return entry.second | 0x18;
    return 0x18;
}
struct Ea3PrimaryClient::Impl {
    struct Machine {
        AvsBlockHeap::Lease record;
        std::optional<Ea3StateMachine> engine;
    };
    const Ea3ClientSetup::Arguments arguments;
    AvsBlockHeap &heap;
    AvsBlockHeap::Lease work;
    AvsEvent event;
    std::unique_ptr<RpcWorker> rpc;
    std::unique_ptr<AvsServiceMutex> core, eventMutex;
    std::array<Machine, 6> machines;
    AvsBlockHeap::Lease eventSlots, eventQueue;
    std::vector<AvsBlockHeap::Lease> names;
    uint32_t group = 0;
    Impl(AvsDescriptors &d, AvsResourcePool &events, AvsBlockHeap &h,
         const Ea3ClientSetup::Arguments &args)
        : arguments(args), heap(h), work(high(h, 156)), event(d, events) {
        // The eleven views at +8 live in native storage. Only scalars and
        // 32-bit descriptor tokens occupy the original byte offsets.
        std::memcpy(work.get() + 52, arguments.words.data(), 56);
        put(work.get() + 108, event.token());
        put(work.get() + 112, UINT32_MAX);
    }
    void initMachine(Kind kind, AvsDescriptors &d, AvsMutexes &m, const Clock &clock) {
        auto &machine = machines.at(size_t(kind));
        const auto spec = Ea3StateMachine::layout(kind);
        uint64_t tick = kind == Kind::events ? clock() : 0;
        machine.record = high(heap, spec.recordBytes);
        auto *record = machine.record.get();
        if (kind == Kind::events) {
            // PCBEVENT samples before allocation; its clock is at +288,
            // not at the common +176 offset used by the other owners.
            const uint32_t queueCount = arguments.words[5];
            eventSlots = high(heap, 128);
            eventQueue = high(heap, 12ull * queueCount);
            std::memcpy(record + 288, &tick, 8);
            put(record + 304, 32);
            put(record + 316, queueCount);
            eventMutex = std::make_unique<AvsServiceMutex>(d, m, "EA3 PCB event");
            put(record + 296, eventMutex->token());
        } else {
            tick = clock();
            std::memcpy(record + 176, &tick, 8);
            if (kind == Kind::services)
                put(record + 248, UINT32_MAX);
            if (kind == Kind::tracker)
                put(record + 340, UINT32_MAX);
        }
        machine.engine.emplace(kind, AvsArenaSpan{record, spec.recordBytes});
        put(work.get() + 112, get(work.get() + 112) | spec.readyMask);
    }
    void start(AvsDescriptors &d, AvsMutexes &m, AvsResourcePool &events, AvsTasks &tasks,
               bool pcbEvent, const Clock &clock, const BeforePart &before) {
        if (before)
            before(Part::xrpc);
        rpc = std::make_unique<RpcWorker>(tasks, heap, arguments);
        rpc->start(d, m, events, arguments.words[13]);
        if (before)
            before(Part::core);
        put(work.get() + 112, 0);
        core = std::make_unique<AvsServiceMutex>(d, m, "EA3 primary core");
        for (Kind kind : {Kind::services, Kind::message, Kind::facility, Kind::tracker,
                          Kind::events, Kind::aps}) {
            if (kind != Kind::events || pcbEvent)
                initMachine(kind, d, m, clock);
        }
        put(work.get() + 112, get(work.get() + 112) | 0x70000000u);
    }
    ~Impl() {
        // 1000C364 joins XRPC before 10025AF0 releases the machines. This
        // also reclaims partial native allocations when startup throws.
        rpc.reset();
        if (core) {
            std::lock_guard<AvsServiceMutex> lock(*core);
            for (Kind kind : {Kind::events, Kind::tracker, Kind::aps, Kind::facility, Kind::message,
                              Kind::services}) {
                auto &machine = machines[size_t(kind)];
                if (kind == Kind::events) {
                    eventMutex.reset();
                    for (auto &name : names)
                        name.reset();
                    eventSlots.reset();
                    eventQueue.reset();
                }
                machine.engine.reset();
                machine.record.reset();
            }
        }
    }
};
Ea3PrimaryClient::Ea3PrimaryClient(AvsDescriptors &d, AvsMutexes &m, AvsResourcePool &events,
                                   AvsTasks &tasks, AvsBlockHeap &heap,
                                   const Ea3ClientSetup::Arguments &args, bool pcbEvent,
                                   const Clock &clock, const BeforePart &before) {
    if (!clock || !args.text[0].data())
        throw Error("Missing EA3 primary client inputs");
    impl_ = std::make_unique<Impl>(d, events, heap, args);
    impl_->start(d, m, events, tasks, pcbEvent, clock, before);
}
Ea3PrimaryClient::~Ea3PrimaryClient() = default;
Ea3PrimaryClient::State Ea3PrimaryClient::state() const {
    State s{};
    s.event = impl_->event.token();
    s.coreMutex = impl_->core->token();
    s.eventMutex = impl_->eventMutex ? impl_->eventMutex->token() : 0;
    impl_->rpc->describe(s);
    s.operationMask = get(impl_->work.get() + 112);
    for (const auto &machine : impl_->machines)
        if (machine.engine)
            ++s.machineCount;
    return s;
}
const Ea3StateMachine *Ea3PrimaryClient::machine(Kind kind) const {
    const auto &engine = impl_->machines.at(size_t(kind)).engine;
    return engine ? &*engine : nullptr;
}
Ea3StateMachine::Transition Ea3PrimaryClient::dispatch(Kind kind, unsigned column,
                                                       const Ea3StateMachine::Handler &handler) {
    std::lock_guard<AvsServiceMutex> lock(*impl_->core);
    auto &engine = impl_->machines.at(size_t(kind)).engine;
    if (!engine)
        throw Error("EA3 operation targets a disabled machine");
    auto transition = engine->dispatch(column, handler);
    // 10025C20..10025D38: the machine callbacks publish positive notices
    // only. Negative change notifications do not overwrite the prior status.
    if (transition.notify && *transition.notify > 0) {
        put(impl_->machines.at(size_t(kind)).record.get() + 36, uint32_t(*transition.notify));
        impl_->event.signal(0x40000000u);
    }
    return transition;
}
Ea3PrimaryClient::Notices Ea3PrimaryClient::notices() const {
    std::lock_guard<AvsServiceMutex> guard(*impl_->core);
    Notices view;
    for (size_t i=0; i<impl_->machines.size(); ++i) {
        if (const auto *record=impl_->machines[i].record.get())
            view.machines[i]={get(record+36),get(record+40),true};
    }
    view.trackerReady = get(impl_->machines.at(size_t(Kind::tracker)).record.get()+312)==1;
    view.halted = impl_->work.get()[128]!=0;
    if (const auto *events = impl_->machines.at(size_t(Kind::events)).record.get()) {
        view.eventFlag344 = events[344] != 0;
        view.eventFlag345 = events[345] != 0;
    }
    return view;
}
void Ea3PrimaryClient::resumeServices() {
    std::lock_guard<AvsServiceMutex> guard(*impl_->core);
    // 10025600, primary owner: clear only the failed machines.
    for (auto &machine : impl_->machines) {
        auto *record=machine.record.get();
        if (record && get(record+36)==1) {
            put(record+36,0);
            put(record+40,0);
        }
    }
    if (impl_->group!=2 && impl_->group!=5) impl_->event.signal(0x10000000u);
}
void Ea3PrimaryClient::bindEventTask(uint32_t task) {
    std::lock_guard<AvsServiceMutex> lock(*impl_->core);
    auto *token=impl_->work.get()+124;
    if (task && get(token)) throw Error("EA3 primary task already registered");
    put(token,task);
    if (!task) impl_->group=0;
}
uint32_t Ea3PrimaryClient::waitEvents(uint64_t timeout,bool &expired) {
    uint32_t mask,bits=0;
    {
        std::lock_guard<AvsServiceMutex> lock(*impl_->core);
        mask=get(impl_->work.get()+112)|0x80000000u;
    }
    const auto code=impl_->event.wait(mask,AvsEvent::any,&bits,timeout);
    expired=code==AvsEvent::timeout;
    if (code && !expired) throw Error("EA3 primary event wait failed");
    return bits;
}
bool Ea3PrimaryClient::signalEvents(uint32_t bits) {return impl_->event.signal(bits);}
void Ea3PrimaryClient::updateGroup(uint32_t group,std::optional<Kind> owner,uint32_t bits) {
    std::lock_guard<AvsServiceMutex> lock(*impl_->core);
    if (owner) {
        auto *record=impl_->machines.at(size_t(*owner)).record.get();
        if (!record || !bits || !impl_->event.signal(bits)) throw Error("Invalid EA3 group dispatch");
        put(record+36,2);
    }
    impl_->group=group;
}
std::optional<int32_t> Ea3PrimaryClient::submitServices(Ea3Xrpc &registry,Ea3ServiceList &services,
                                                        bool enabled,Work job) {
    const bool external=bool(job.perform);
    return impl_->rpc->prepare(registry,services,impl_->heap,enabled,impl_->work.get()[128]!=0,
                               external,Ea3Xrpc::Binding::servicesGet,std::move(job));
}
void Ea3PrimaryClient::drainRequests() {
    impl_->rpc->drain();
}
std::optional<int32_t> Ea3PrimaryClient::submitMethod(Ea3Xrpc &registry,Ea3ServiceList &services,
                                                        Kind kind,bool enabled,Work job) {
    Ea3Xrpc::Binding binding;
    switch (kind) {
    case Kind::tracker: binding=Ea3Xrpc::Binding::pcbtrackerAlive; break;
    case Kind::message: binding=Ea3Xrpc::Binding::messageGet; break;
    case Kind::facility: binding=Ea3Xrpc::Binding::facilityGet; break;
    default: return -4;
    }
    return impl_->rpc->prepare(registry,services,impl_->heap,enabled,impl_->work.get()[128]!=0,
                               false,binding,std::move(job));
}
std::string_view Ea3PrimaryClient::software() const {
    return impl_->arguments.text[4];
}
AvsArenaSpan Ea3PrimaryClient::machineStorage(Kind kind) {
    auto &machine=impl_->machines.at(size_t(kind));
    return {machine.record.get(),Ea3StateMachine::layout(kind).recordBytes};
}
Ea3TrackerEvents Ea3PrimaryClient::trackerEvents() {
    return {{impl_->work.get(),156},machineStorage(Kind::tracker)};
}
Ea3MessageEvents Ea3PrimaryClient::messageEvents() {
    return {{impl_->work.get(),156},machineStorage(Kind::message)};
}
void Ea3PrimaryClient::haltServices() {
    std::lock_guard<AvsServiceMutex> guard(*impl_->core);
    impl_->work.get()[128]=1;
}
void Ea3PrimaryClient::requestEacoinTracking() {
    std::lock_guard<AvsServiceMutex> guard(*impl_->core);
    put(impl_->machines.at(size_t(Kind::tracker)).record.get() + 316, 1);
}
bool Ea3PrimaryClient::eacoinTrackingRequested() const {
    std::lock_guard<AvsServiceMutex> guard(*impl_->core);
    return get(impl_->machines.at(size_t(Kind::tracker)).record.get() + 316) != 0;
}
bool Ea3PrimaryClient::registerEventName(std::string_view name) {
    auto &client = *impl_;
    if (!client.eventMutex || name.find('\0') != name.npos || name.size() >= INT32_MAX)
        return false;
    std::lock_guard<AvsServiceMutex> guard(*client.eventMutex);
    for (const auto &existing : client.names)
        if (std::string_view(reinterpret_cast<const char *>(existing.get())) == name)
            return true;
    auto *record = client.machines[size_t(Kind::events)].record.get();
    const auto capacity = get(record + 304);
    if (client.names.size() == capacity) {
        if (capacity > uint32_t(INT32_MAX) / 8)
            return false;
        // 10022BD0 doubles the four-byte reference table through export 169.
        // Its initial high-end extent is followed by another busy allocation.
        auto *copy = static_cast<uint8_t *>(client.heap.allocatePrivate(int32_t(capacity * 8)));
        if (!copy)
            return false;
        std::memcpy(copy, client.eventSlots.get(), capacity * 4);
        client.eventSlots.reset(copy);
        put(record + 304, capacity * 2);
    }
    auto *text = static_cast<uint8_t *>(
        client.heap.allocatePrivate(int32_t(name.size() + 1), AvsBlockHeap::End::high));
    if (!text)
        return false;
    AvsBlockHeap::Lease lease(text, AvsBlockHeap::Free{&client.heap});
    if (!name.empty())
        std::memcpy(text, name.data(), name.size());
    client.names.push_back(std::move(lease));
    const auto count = uint32_t(client.names.size());
    put(client.eventSlots.get() + 4 * (count - 1), count);
    put(record + 308, count);
    return true;
}
size_t Ea3PrimaryClient::eventNameCount() const {
    if (!impl_->eventMutex)
        return 0;
    std::lock_guard<AvsServiceMutex> guard(*impl_->eventMutex);
    return impl_->names.size();
}
std::string_view Ea3PrimaryClient::eventName(size_t index) const {
    if (!impl_->eventMutex)
        throw std::out_of_range("PCB event owner is disabled");
    std::lock_guard<AvsServiceMutex> guard(*impl_->eventMutex);
    if (index >= impl_->names.size())
        throw std::out_of_range("Invalid PCB event index");
    const auto binding = get(impl_->eventSlots.get() + 4 * index);
    return reinterpret_cast<const char *>(impl_->names.at(binding - 1).get());
}
} // namespace rb
