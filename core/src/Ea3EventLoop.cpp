#include "rb/Ea3EventLoop.hpp"
#include "rb/AvsThreadLocal.hpp"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <mutex>

namespace rb {
void Ea3EventLoop::Timers::arm(Kind kind, uint64_t deadline, uint32_t events) {
    if (size_t(kind) >= nodes_.size() || !events)
        throw Error("Invalid EA3 timer");
    cancel(kind);
    size_t i = count_++;
    while (i && nodes_[i - 1].deadline >= deadline) {
        nodes_[i] = nodes_[i - 1];
        --i;
    }
    nodes_[i] = {kind, deadline, events};
}
bool Ea3EventLoop::Timers::cancel(Kind kind) {
    for (size_t i = 0; i < count_; ++i)
        if (nodes_[i].kind == kind) {
            for (size_t j = i + 1; j < count_; ++j)
                nodes_[j - 1] = nodes_[j];
            --count_;
            return true;
        }
    return false;
}
std::optional<Ea3EventLoop::Timers::Node> Ea3EventLoop::Timers::first() const {
    if (!count_)
        return {};
    return nodes_.front();
}
Ea3EventLoop::Timers::Due Ea3EventLoop::Timers::expire(uint32_t mask) {
    if (!count_)
        throw Error("EA3 timer wait ended without a timer");
    const auto next = nodes_.front();
    cancel(next.kind);
    return {next.events & mask, next.events & ~mask};
}
namespace {
using Kind = Ea3EventLoop::Kind;
struct Range {
    uint8_t first, limit, owner;
    Kind kind;
};
// 100469A0: timer/event routes 28..30 retain the global index.
constexpr Range ranges[] = {{0, 6, 0x8c, Kind::events},     {6, 12, 0x88, Kind::tracker},
                            {12, 17, 0x84, Kind::services}, {17, 21, 0x90, Kind::message},
                            {21, 25, 0x94, Kind::facility}, {25, 28, 0x98, Kind::aps}};
Kind lookup(uint8_t offset) {
    for (const auto &row : ranges)
        if (offset == row.owner)
            return row.kind;
    throw Error("Invalid EA3 dispatch owner");
}
struct BoundaryReached {
    Ea3EventLoop::Boundary value;
};
} // namespace
Ea3EventLoop::Routes Ea3EventLoop::routes() {
    Routes table{};
    for (const auto &r : ranges)
        for (uint8_t i = r.first; i < r.limit; ++i)
            table[i] = Route{r.owner, uint8_t(i - r.first), false};
    for (uint8_t i = 28; i < 31; ++i)
        table[i] = Route{0, i, true};
    return table;
}
Ea3EventLoop::Decision Ea3EventLoop::decide(const Ea3PrimaryClient::Notices &view, Flags flags,
                                            uint32_t group) {
    // 100257B4: one registered primary client. Reserved secondary workspaces
    // are not linked clients and must not change the completion count.
    for (const auto kind :
         {Kind::services, Kind::tracker, Kind::message, Kind::facility, Kind::events, Kind::aps}) {
        const auto &n = view.machines[size_t(kind)];
        if (kind == Kind::events && (!flags.events || !n.present))
            continue;
        if (kind == Kind::aps && (!flags.aps || !n.present))
            continue;
        if (!n.present && (kind == Kind::message || kind == Kind::facility))
            continue;
        if (!n.present)
            throw Error("Missing EA3 group dependency");
        if (n.status == 1)
            return {kind == Kind::services ? 1u : 4u, {}, 0};
        if (n.status == 0) {
            for (const auto &r : ranges)
                if (r.kind == kind)
                    return {kind == Kind::services ? 2u : group, kind, 1u << r.first};
        }
        if (n.status != 3)
            return {group, {}, 0};
    }
    return {3, {}, 0};
}
struct Ea3EventLoop::Impl {
    AvsTasks &tasks;
    Ea3PrimaryClient &client;
    Ea3Xrpc &registry;
    Ea3ServiceList &services;
    const Routes table;
    const Flags flags;
    Ea3PrimaryClient::Clock clock;
    Timers timers;
    std::mutex mutex;
    std::condition_variable changed;
    State state;
    bool bound = false, abandoned = false;
    bool settled = false, queued = false;
    std::shared_ptr<Ea3Discovery> discovery;
    std::atomic_bool requested{false};
    Impl(AvsTasks &tasks, Ea3PrimaryClient &client, Ea3Xrpc &registry, Ea3ServiceList &services,
         const Routes &table, Flags flags, Ea3PrimaryClient::Clock clock)
        : tasks(tasks), client(client), registry(registry), services(services), table(table),
          flags(flags), clock(std::move(clock)) {}
    void start(const BeforeRegister &before) {
        if (!clock)
            throw Error("Missing primary event clock");
        auto token = tasks.create(worker, reinterpret_cast<uintptr_t>(this), 8192, 2);
        if (token <= 0)
            throw Error("EA3 primary event task creation failed");
        state.task = uint32_t(token);
        client.bindEventTask(state.task);
        {
            std::lock_guard<std::mutex> guard(mutex);
            bound = true;
            changed.notify_all();
        }
        if (before)
            before();
        // The initial wake is sent only after successful task admission.
        client.resumeServices();
        std::unique_lock<std::mutex> lock(mutex);
        if (!changed.wait_for(
                lock, std::chrono::seconds(discovery ? 10 : 5),
                [&] { return state.failed || state.boundary != Boundary::none || settled; }) ||
            state.failed)
            throw Error("EA3 primary event worker did not complete its initial dispatch");
    }
    static int32_t worker(uintptr_t arg) {
        auto &s = *reinterpret_cast<Impl *>(arg);
        try {
            if (!AvsThreadLocal::currentDescriptor())
                throw Error("Missing EA3 primary worker TLS");
            {
                // A duplicate admission must not compete with an existing
                // task for the same primary event, including the stop bit.
                std::unique_lock<std::mutex> guard(s.mutex);
                s.changed.wait(guard, [&] { return s.bound || s.abandoned; });
                if (s.abandoned)
                    return 0;
                s.state.entered = true;
            }
            s.run();
            return 0;
        } catch (const BoundaryReached &stop) {
            std::lock_guard<std::mutex> guard(s.mutex);
            s.state.boundary = stop.value;
            s.changed.notify_all();
            return 0;
        } catch (...) {
            std::lock_guard<std::mutex> guard(s.mutex);
            s.state.failed = true;
            s.changed.notify_all();
            return -1;
        }
    }
    void run() {
        for (;;) {
            const auto now = clock();
            const auto next = timers.first();
            bool expired = next && next->deadline <= now;
            uint32_t bits = 0;
            if (!expired)
                bits = client.waitEvents(next ? next->deadline - now : 0, expired);
            if (expired) {
                const auto due = timers.expire(client.state().operationMask);
                bits = due.ready;
                if (due.deferred)
                    client.signalEvents(due.deferred);
            }
            if (bits & 0x80000000u)
                return;
            for (unsigned index = 0; bits; ++index, bits >>= 1) {
                if (!(bits & 1))
                    continue;
                const auto &route = table.at(index);
                if (!route)
                    throw Error("Unbound EA3 event bit");
                if (route->special) {
                    if (index == 29 && requested.exchange(false))
                        fetchList();
                    else if (index == 28 || index == 30)
                        group();
                } else {
                    client.dispatch(lookup(route->ownerOffset), route->index,
                                    [&](Kind kind, char key) { return action(kind, key); });
                    // Dispatch holds the primary core mutex. Perform I/O only
                    // after leaving it. Event 15 is the services cD result.
                    if (queued) {
                        queued = false;
                        fetchList();
                        if (!client.signalEvents(1u<<15))
                            throw Error("Cannot signal service discovery completion");
                    }
                }
                const bool trackerStopped = index == 30 && discovery &&
                    client.notices().machines[size_t(Kind::tracker)].status == 1;
                std::lock_guard<std::mutex> guard(mutex);
                if (state.dispatches < state.firstEvents.size())
                    state.firstEvents[state.dispatches] = 1u << index;
                ++state.dispatches;
                if (route->special && state.attempts && (state.group == 1 || trackerStopped))
                    settled = true;
                changed.notify_all();
            }
        }
    }
    void fetchList() {
        auto result = discovery->fetch();
        if (result.success) {
            try {
                services.publish(result.items);
            } catch (const std::exception &) {
                result.success = false;
                result.summary = "Service list publication failed.";
            }
        }
        std::lock_guard<std::mutex> guard(mutex);
        state.discoverySummary = result.httpStatus ?
            "HTTP " + std::to_string(result.httpStatus) + " / " + result.summary : std::move(result.summary);
        state.discovered = result.success;
        state.refreshing = false;
    }
    void group() {
        const auto decision = decide(client.notices(), flags, state.group);
        client.updateGroup(decision.group, decision.schedule, decision.bits);
        std::lock_guard<std::mutex> guard(mutex);
        state.group = decision.group;
    }
    Ea3StateMachine::ActionResult action(Kind kind, char key) {
        if (discovery && kind == Kind::services && key == 'c') {
            std::lock_guard<std::mutex> guard(mutex);
            return {state.discovered ? 0 : -1};
        }
        // Discovery alone cannot register a cabinet. Refuse the unbound
        // tracker submission locally and let its failure program run.
        if (discovery && kind == Kind::tracker && (key == 'a' || key == 'b')) {
            std::lock_guard<std::mutex> guard(mutex);
            state.trackerSubmissionUnavailable = true;
            return {key == 'a' ? -1 : 0};
        }
        if (kind != Kind::services || (key != 'a' && key != 'f'))
            throw BoundaryReached{Boundary::activeMethod};
        // 10016200 returns -1 for a rejected submission. The engine must
        // execute B/R itself; neither the notice nor its detail is invented.
        auto admission = client.submitServices(registry, services, flags.service, bool(discovery));
        if (!admission && discovery) {
            queued = true;
            admission = 0;
        }
        {
            std::lock_guard<std::mutex> guard(mutex);
            ++state.attempts;
            state.admission = admission;
        }
        if (!admission)
            throw BoundaryReached{Boundary::serviceRequest};
        return {*admission < 0 ? -1 : 0};
    }
    ~Impl() {
        if (!state.task)
            return;
        if (bound)
            client.signalEvents(0x80000000u);
        else {
            std::lock_guard<std::mutex> guard(mutex);
            abandoned = true;
            changed.notify_all();
        }
        try {
            tasks.wait(state.task);
        } catch (...) { /* Still release the completed task. */
        }
        try {
            tasks.destroy(state.task);
        } catch (...) { /* Continue unwinding the primary. */
        }
        if (bound)
            client.bindEventTask(0);
    }
};
Ea3EventLoop::Ea3EventLoop(AvsTasks &tasks, Ea3PrimaryClient &client, Ea3Xrpc &registry,
                           Ea3ServiceList &services, const Routes &table, Flags flags,
                           Ea3PrimaryClient::Clock clock, const BeforeRegister &before, std::shared_ptr<Ea3Discovery> discovery)
    : impl_(std::make_unique<Impl>(tasks, client, registry, services, table, flags,
                                   std::move(clock))) {
    impl_->discovery = std::move(discovery);
    impl_->start(before);
}
Ea3EventLoop::~Ea3EventLoop() = default;
Ea3EventLoop::State Ea3EventLoop::state() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->state;
}
bool Ea3EventLoop::refreshDiscovery() {
    auto &s = *impl_;
    if (!s.discovery) return false;
    {
        std::lock_guard<std::mutex> guard(s.mutex);
        if (s.state.refreshing) return true;
        if (s.state.failed || s.state.boundary != Boundary::none) return false;
        s.state.refreshing = true;
    }
    s.requested.store(true);
    if (s.client.signalEvents(1u<<29)) return true;
    s.requested.store(false);
    std::lock_guard<std::mutex> guard(s.mutex);
    s.state.refreshing = false;
    return false;
}
bool Ea3EventLoop::waitForDispatches(uint32_t count, uint32_t ms) const {
    std::unique_lock<std::mutex> lock(impl_->mutex);
    return impl_->changed.wait_for(lock, std::chrono::milliseconds(ms),
                                   [&] {
                                       return impl_->state.failed ||
                                              impl_->state.boundary != Boundary::none ||
                                              impl_->state.dispatches >= count;
                                   }) &&
           !impl_->state.failed && impl_->state.dispatches >= count;
}
} // namespace rb
