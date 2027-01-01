#include "rb/AvsThreadLocal.hpp"
#include "rb/Binary.hpp"
#include "rb/Ea3Diagnostics.hpp"
#include <chrono>
#include <condition_variable>
#include <mutex>

namespace rb {
namespace {
using Kind = Ea3PrimaryClient::Kind;
uint32_t trackerError(uint32_t detail) {
    switch (detail) {
    case 100:
    case 101:
        return 2005;
    case 117:
    case 121:
        return 2006;
    case 127:
        return 2012;
    case 133:
        return 2014;
    case 134:
    case 135:
    case 136:
    case 137:
        return 2015;
    default:
        return 2003;
    }
}
uint32_t apsError(uint32_t detail) {
    switch (detail) {
    case 134:
    case 136:
        return 2017;
    case 139:
        return 2018;
    case 128:
        return 2020;
    default:
        return 2016;
    }
}
bool advisory(uint32_t code) {
    return code == 2016 || code == 2018 || code == 2020;
}
bool terminal(uint32_t code) {
    return code == 2004 || code == 2005 || code == 2006 || code == 2014 || code == 2015 ||
           code == 2017;
}
} // namespace
Ea3ServiceStatus::Result Ea3ServiceStatus::evaluate(const Snapshot &s, Options options, int from) {
    // 10009900 calls six polling wrappers. A pending operation repeats only
    // that selector, not the earlier completed checks. Selector 2 is absent.
    constexpr struct Step {
        int selector;
        Kind kind;
    } steps[] = {{0, Kind::services}, {1, Kind::tracker}, {3, Kind::message},
                 {4, Kind::facility}, {5, Kind::events},  {6, Kind::aps}};
    for (const auto step : steps) {
        if (step.selector < from)
            continue;
        const auto &item = s.machines[size_t(step.kind)];
        if ((step.kind == Kind::events && (!item.present || !options.events)) ||
            (step.kind == Kind::aps && (!item.present || !options.aps)))
            continue;
        if (!item.present)
            throw Error("Missing required EA3 service machine");
        if (item.status != 1 && item.status != 3)
            return {0, 0, step.selector};
        if (item.status == 3 && (step.kind != Kind::aps || !item.detail))
            continue;
        const auto detail = item.detail;
        switch (step.kind) {
        case Kind::services:
            return {detail == 100 || detail == 101 ? 2004u : 2002u, detail};
        case Kind::tracker:
            return {trackerError(detail), detail};
        case Kind::message:
            return {2007, detail};
        case Kind::facility:
            return {2009, detail};
        case Kind::events:
            return {2008, detail};
        case Kind::aps:
            return {apsError(detail), detail};
        }
    }
    return {};
}
Ea3ServiceStatus::Control::Effect Ea3ServiceStatus::Control::step(const Snapshot &s,
                                                                  Options options, bool expedited) {
    if (phase == Phase::terminal || phase == Phase::suspended)
        return Effect::none;
    if (phase == Phase::trackerWait || phase == Phase::retry) {
        if (phase == Phase::trackerWait && !s.trackerReady)
            return Effect::none;
        if (phase == Phase::retry && !expedited && remaining && --remaining)
            return Effect::none;
        remaining = 0;
        if (!options.service) {
            phase = Phase::suspended;
            return Effect::none;
        }
        phase = Phase::checking;
        return Effect::resume;
    }
    const auto result = Ea3ServiceStatus::evaluate(s, options, pending);
    pending = result.pending;
    if (pending >= 0)
        return Effect::none;
    const auto code = result.code;
    const Published event{2, code, result.detail};
    if (phase == Phase::monitoring) {
        if (!code || advisory(code)) {
            live = code ? event : Published{3, 0, 0};
            return Effect::none;
        }
        boot = event;
        phase = Phase::terminal;
        return Effect::halt;
    }
    if (!code) {
        boot = event;
        phase = Phase::monitoring;
        return Effect::none;
    }
    if (terminal(code)) {
        boot = event;
        phase = Phase::terminal;
        return Effect::halt;
    }
    boot = {1, code, result.detail};
    if (code == 2012)
        phase = Phase::trackerWait;
    else if (!options.service)
        phase = Phase::suspended;
    else {
        phase = Phase::retry;
        remaining = 360;
    }
    return Effect::none;
}
struct Ea3ServiceStatus::Impl {
    Ea3PrimaryClient &client;
    AvsTasks &tasks;
    const Options options;
    AvsServiceMutex mutex;
    State info;
    std::condition_variable_any wake;
    bool stop = false;
    Impl(AvsDescriptors &d, AvsMutexes &m, AvsTasks &tasks, Ea3PrimaryClient &client,
         uint32_t server, Options options)
        : client(client), tasks(tasks), options(options), mutex(d, m, "EA3 service status") {
        info.mutex = mutex.token();
        info.server = server;
    }
    void start() {
        const auto id = tasks.create(worker, reinterpret_cast<uintptr_t>(this), 4096, 2);
        if (id <= 0)
            throw Error("EA3 service status task creation failed");
        std::unique_lock<AvsServiceMutex> lock(mutex);
        info.task = uint32_t(id);
        if (!wake.wait_for(lock, std::chrono::seconds(5),
                           [&] { return info.entered || info.failed; }) ||
            info.failed)
            throw Error("EA3 service status task failed to enter");
    }
    static int32_t worker(uintptr_t arg) {
        auto &s = *reinterpret_cast<Impl *>(arg);
        try {
            if (!AvsThreadLocal::currentDescriptor())
                throw Error("Missing EA3 status TLS");
            Control controller;
            for (;;) {
                const auto effect = controller.step(s.client.notices(), s.options);
                if (effect == Control::Effect::resume)
                    s.client.resumeServices();
                if (effect == Control::Effect::halt)
                    s.client.haltServices();
                std::unique_lock<AvsServiceMutex> guard(s.mutex);
                ++s.info.polls;
                if (effect == Control::Effect::resume)
                    ++s.info.resumes;
                s.info.phase = controller.phase;
                s.info.boot = controller.boot;
                s.info.live = controller.live;
                s.info.pending = controller.pending;
                s.info.entered = true;
                s.wake.notify_all();
                if (s.stop)
                    return 0;
                if (effect == Control::Effect::resume)
                    continue;
                // Original status checks run at half-second intervals. A
                // cancellation must also interrupt a pending service check.
                if (s.wake.wait_for(guard, std::chrono::milliseconds(500), [&] { return s.stop; }))
                    return 0;
            }
        } catch (...) {
            std::lock_guard<AvsServiceMutex> guard(s.mutex);
            s.info.failed = true;
            s.wake.notify_all();
            return -1;
        }
    }
    ~Impl() {
        if (!info.task)
            return;
        {
            std::lock_guard<AvsServiceMutex> guard(mutex);
            stop = true;
            wake.notify_all();
        }
        try {
            tasks.wait(info.task);
        } catch (...) { /* Release completed task ownership. */
        }
        try {
            tasks.destroy(info.task);
        } catch (...) { /* Unwind the remaining services. */
        }
    }
};
Ea3ServiceStatus::Ea3ServiceStatus(AvsDescriptors &d, AvsMutexes &m, AvsTasks &tasks,
                                   Ea3PrimaryClient &client, uint32_t server, Options options) {
    if (!server || ((server >> 17) & 63) != 16 || !d.lookup(server))
        throw Error("EA3 status requires a server keepalive record");
    impl_ = std::make_unique<Impl>(d, m, tasks, client, server, options);
    impl_->start();
}
Ea3ServiceStatus::~Ea3ServiceStatus() = default;
int32_t Ea3ServiceStatus::gameStatus(const State &s,const Snapshot &machines) {
    // Ordinal 15, 1000A8C0 -> 1000A8D8. The primary owner stores the
    // event machine at +0x8c and the APS machine at +0x98.
    if (!machines.machines[size_t(Kind::events)].present) return -1;
    if (!s.boot.phase) return 0;
    if (s.boot.code) return s.boot.code == 2015 || s.boot.code == 2017 ? 1 : 2;
    if (machines.machines[size_t(Kind::aps)].present && s.live.phase != 3)
        return int32_t(s.live.phase);
    return machines.eventFlag344 || machines.eventFlag345 ? 2 : 3;
}
Ea3ServiceStatus::Published Ea3ServiceStatus::gamePoll(unsigned ordinal,const State &s,
                                                        uint32_t keepalive) {
    // 1000AC10 returns the boot triple. 1000AA40 reads that same triple
    // again and only consults the server peer after a successful boot.
    if (ordinal==11) return s.boot;
    if (ordinal!=12) throw Error("Unknown EA3 publication selector");
    if (s.boot.phase<=1) return {s.boot.phase,0,0};
    if (s.boot.code) return {2,s.boot.code,s.boot.detail};
    return {keepalive ? 3u : 1u,0,0};
}

std::string Ea3ServiceStatus::NoticeLog::update(bool waiting,uint32_t gameState,const State &s) {
    if (!waiting) {
        previous_.reset();
        return {};
    }
    const std::array<uint32_t,6> key{gameState,s.boot.phase,s.boot.code,s.boot.detail,
                                     s.resumes,uint32_t(s.phase)};
    if (previous_ && *previous_==key) return {};
    previous_=key;
    const char *phase="checking";
    switch (s.phase) {
    case Phase::checking: break;
    case Phase::trackerWait: phase="waiting for tracker"; break;
    case Phase::retry: phase="retry scheduled"; break;
    case Phase::suspended: phase="suspended"; break;
    case Phase::monitoring: phase="monitoring"; break;
    case Phase::terminal: phase="stopped"; break;
    }
    return "Network notice (scene 20). Game service state " + std::to_string(gameState) +
           (gameState==5 ? " (inactive)" : "") + ". EA3 boot phase " +
           std::to_string(s.boot.phase) + ", code " + std::to_string(s.boot.code) +
           ", detail " + std::to_string(s.boot.detail) + ", " + phase +
           ", resumes " + std::to_string(s.resumes) + ".";
}

Ea3ServiceStatus::State Ea3ServiceStatus::state() const {
    std::lock_guard<AvsServiceMutex> guard(impl_->mutex);
    return impl_->info;
}
bool Ea3ServiceStatus::waitForPoll(uint32_t count, uint32_t ms) const {
    std::unique_lock<AvsServiceMutex> guard(impl_->mutex);
    return impl_->wake.wait_for(guard, std::chrono::milliseconds(ms), [&] {
        return impl_->info.failed || impl_->info.polls >= count;
    }) && !impl_->info.failed;
}
} // namespace rb
