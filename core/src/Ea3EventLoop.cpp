#include "rb/Ea3EventLoop.hpp"
#include "rb/AvsThreadLocal.hpp"
#include "rb/Ea3TrackerEvents.hpp"
#include "rb/Ea3MessageEvents.hpp"
#include "rb/Ea3MessageBuffer.hpp"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <utility>

namespace rb {
std::string Ea3EventLoop::State::trackerSummary() const {
    if (!trackerSubmissionUnavailable) {
        auto result=cabinetSummary;
        if (!messageSummary.empty()) result+=" "+messageSummary;
        if (facilityUnavailable) result+=" facility.get not submitted.";
        return result;
    }
    if (!trackerAdmission)
        return cabinetSummary.empty() ? "pcbtracker endpoint resolved. No test session authorized." : cabinetSummary;
    switch (*trackerAdmission) {
    case -7:
        return trackerAdvertised ? "No resolved pcbtracker endpoint in the EA3 table."
                                 : "The service list omitted pcbtracker.";
    case -8: case -9: return "Invalid pcbtracker service path.";
    case -5: return "The EA3 client halted external submissions.";
    case -4: return "The pcbtracker.alive method is missing.";
    case -3: return "The EA3 service option is off.";
    case -2: return "The XRPC worker is unavailable.";
    case -1: return "Not enough EA3 request memory.";
    default: return "Tracker admission failed.";
    }
}

void Ea3EventLoop::Timers::arm(Kind kind, uint64_t deadline, uint32_t events, Slot slot) {
    if (size_t(kind) > size_t(Kind::aps) || !events ||
        (slot != Slot::primary && !(kind == Kind::tracker && slot == Slot::trackerTimeout)))
        throw Error("Invalid EA3 timer");
    cancel(kind,slot);
    size_t i = count_++;
    while (i && nodes_[i - 1].deadline >= deadline) {
        nodes_[i] = nodes_[i - 1];
        --i;
    }
    nodes_[i] = {kind, deadline, events, slot};
}
bool Ea3EventLoop::Timers::cancel(Kind kind, Slot slot) {
    for (size_t i = 0; i < count_; ++i)
        if (nodes_[i].kind == kind && nodes_[i].slot == slot) {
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
    cancel(next.kind,next.slot);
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
    Ea3TrackerEvents tracker;
    Ea3MessageEvents messages;
    using Session = Ea3CabinetSession;
    struct Exchange {
        std::optional<Session::Reply> reply;
        uint64_t received = 0;
    };
    // 1000E920 calls the operation callback before signaling the event. The
    // native callback hands its result to the event owner under mutex.
    Exchange alive, inbox;
    std::mutex mutex;
    std::condition_variable changed;
    State state;
    bool bound = false, abandoned = false;
    bool settled = false, refreshStarted = false, listPending = false, groupFinished = false;
    std::atomic_bool closing{false};
    std::shared_ptr<Ea3Discovery> discovery;
    std::atomic_bool requested{false};
    Impl(AvsTasks &tasks, Ea3PrimaryClient &client, Ea3Xrpc &registry, Ea3ServiceList &services,
         const Routes &table, Flags flags, Ea3PrimaryClient::Clock clock)
        : tasks(tasks), client(client), registry(registry), services(services), table(table),
          flags(flags), clock(std::move(clock)), tracker(client.trackerEvents()), messages(client.messageEvents()) {}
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
                lock, std::chrono::seconds(discovery && discovery->cabinet ? 24 : discovery ? 10 : 5),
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
                if (next && next->kind == Kind::tracker)
                    tracker.expired(next->events);
                if (next && next->kind == Kind::message)
                    messages.expired(next->events);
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
                    if (index == 29 && requested.exchange(false)) {
                        // A manual refresh goes through the same machine and
                        // reply event as startup. Never publish a detached list
                        // while leaving a previous failure notice in force.
                        const auto view = client.notices();
                        const auto status = view.machines[size_t(Kind::services)].status;
                        if (listPending) {
                            // The pending result will pass through bit 15.
                            refreshStarted=true;
                        } else if (status == 3) {
                            if (!client.signalEvents(1u<<14))
                                throw Error("Cannot request a service refresh");
                        } else if (status != 2) {
                            client.resumeServices();
                        }
                    } else if (index == 28 || index == 30)
                        group();
                } else {
                    client.dispatch(lookup(route->ownerOffset), route->index,
                                    [&](Kind kind, char key) { return action(kind, key); });
                    if (index == 15 && discovery) {
                        listPending=false;
                        const auto view = client.notices();
                        if (view.machines[size_t(Kind::services)].status == 3 &&
                            (view.machines[size_t(Kind::tracker)].status == 1 ||
                             view.machines[size_t(Kind::message)].status == 1 ||
                             view.machines[size_t(Kind::facility)].status == 1))
                            client.resumeServices();
                    }
                }
                std::unique_lock<std::mutex> guard(mutex);
                if (state.dispatches < state.firstEvents.size())
                    state.firstEvents[state.dispatches] = 1u << index;
                ++state.dispatches;
                const bool renewalRefused = index == 14 && state.admission && *state.admission < 0;
                if (renewalRefused || (index == 30 && state.attempts && groupFinished)) {
                    settled = true;
                    if (state.refreshing && !requested.load() && refreshStarted && !listPending) {
                        if (discovery && discovery->onRefresh) {
                            const auto snapshot = state;
                            guard.unlock();
                            try {
                                discovery->onRefresh(snapshot.discoverySummary,snapshot.trackerSummary(),
                                                     snapshot.trackerSubmissionUnavailable);
                            } catch (...) {
                                // Diagnostics never control the EA3 worker.
                            }
                            guard.lock();
                        }
                        state.refreshing = refreshStarted = false;
                    }
                }
                changed.notify_all();
            }
        }
    }
    void complete(bool ok,uint32_t events) {
        if (closing.load()) return;
        if (ok && client.signalEvents(events)) return;
        std::lock_guard<std::mutex> lock(mutex);
        state.failed=true;
        changed.notify_all();
    }
    void fetchList() {
        auto result = discovery->fetch();
        if (result.success) {
            try {
                services.publish(result.items,result.directPeerIPv4);
            } catch (const std::exception &) {
                result.success = false;
                result.summary = "Service list publication failed.";
            }
        }
        std::lock_guard<std::mutex> guard(mutex);
        state.discoverySummary = result.httpStatus ?
            "HTTP " + std::to_string(result.httpStatus) + " / " + result.summary : std::move(result.summary);
        state.discovered = result.success;
        if (!result.success || !discovery->cabinet) {
            state.cabinetSummary.clear();
            state.messageSummary.clear();
            state.facilityUnavailable=false;
        }
        state.trackerAdmission.reset();
        state.trackerSubmissionUnavailable = false;
        state.trackerAdvertised = result.success &&
            std::any_of(result.items.begin(),result.items.end(),[](const auto &item) {
                return item.first == "pcbtracker";
            });
    }
    void group() {
        const auto view=client.notices();
        const auto decision = decide(view, flags, state.group);
        client.updateGroup(decision.group, decision.schedule, decision.bits);
        std::lock_guard<std::mutex> guard(mutex);
        state.group = decision.group;
        // A pending machine can inherit the previous failed group number.
        // Wait for the new notice, even if bits 28 and 30 arrive together.
        const auto finish=[](const auto &item) { return item.present && item.status==1; };
        groupFinished=!decision.schedule && (decision.group==3 ||
            std::any_of(view.machines.begin(),view.machines.end(),finish));
    }
    int32_t submitCabinet(Kind kind) {
        const bool tracking=kind==Kind::tracker;
        const auto method=tracking ? Session::Method::tracker : Session::Method::message;
        const auto endpoint=services.lookup(Session::name(method));
        const auto url=endpoint ? Session::target(discovery->endpoint,*endpoint,method) : std::nullopt;
        Ea3PrimaryClient::Work job;
        if (discovery->cabinet && url && discovery->cancelled && !discovery->cancelled->load() &&
            (tracking || flags.messages)) {
            Session::Call request{method,*url,std::string(client.software()),std::string(registry.tag()),
                tracking && tracker.agreement(),tracking && tracker.eacoin(),
                std::chrono::steady_clock::now()+std::chrono::seconds(6)};
            job.perform=[this,tracking,request=std::move(request)] {
                auto reply=Session::exchange(discovery->cabinet,request,discovery->decodeCabinet,
                                             *discovery->cancelled);
                const auto received=clock();
                std::lock_guard<std::mutex> guard(mutex);
                auto &slot=tracking ? alive : inbox;
                slot.received=received;
                slot.reply=std::move(reply);
            };
            job.complete=[this,tracking](bool ok) {
                complete(ok,tracking ? Ea3TrackerEvents::responseBit : Ea3MessageEvents::responseBit);
            };
        }
        const auto admission=client.submitMethod(registry,services,kind,flags.service,std::move(job));
        const bool accepted=admission && *admission==0;
        std::lock_guard<std::mutex> guard(mutex);
        if (tracking) {
            ++state.trackerAttempts;
            state.trackerAdmission=admission;
            state.trackerSubmissionUnavailable=!accepted;
            state.cabinetSummary.clear();
            if (accepted) ++state.trackerSubmissions;
            else if (!admission && discovery->cabinet)
                state.cabinetSummary=url ? "Cabinet test session stopped." :
                                           "The tracker route is outside the approved server or invalid.";
        } else if (accepted) ++state.messageSubmissions;
        else state.messageSummary="No eligible message.get route.";
        return admission.value_or(-1);
    }

    Exchange takeReply(Exchange &slot) {
        std::lock_guard<std::mutex> guard(mutex);
        if (!slot.reply) throw Error("Missing XRPC completion");
        return std::exchange(slot,Exchange{});
    }

    void describeReply(bool tracking,const Session::Reply &reply,bool readerRejected) {
        std::string label=tracking ? "pcbtracker.alive" : "message.get";
        if (reply.httpStatus) label+=" HTTP "+std::to_string(reply.httpStatus);
        if (reply.fields.result==-18) label+=" status "+std::to_string(reply.fields.status);
        else if (reply.fields.result==-17) label+=" fault "+std::to_string(reply.fields.auxiliary);
        else if (reply.fields.result) label+=" error "+std::to_string(reply.fields.result);
        else label+=readerRejected ? " response rejected" : " response accepted";
        std::lock_guard<std::mutex> guard(mutex);
        if (tracking) state.cabinetSummary=label+".";
        else state.messageSummary=label+".";
    }

    Ea3StateMachine::ActionResult action(Kind kind, char key) {
        if (discovery && kind == Kind::services && key == 'R') {
            // A rejected renewal preserves the current list. The previous
            // successful notice will not signal a new group evaluation.
            return {0};
        }
        if (discovery && kind == Kind::services && (key == 'c' || key == 'g')) {
            std::lock_guard<std::mutex> guard(mutex);
            return {state.discovered ? 0 : -1};
        }
        if (discovery && kind==Kind::tracker) {
            const auto submission=(key=='a' || key=='j') ? submitCabinet(kind) : -1;
            if (key=='d' || key=='k') {
                auto completion=takeReply(alive);
                const auto &reply=*completion.reply;
                const auto &r=reply.fields;
                tracker.receiveReply({r.result,r.transport,r.status,r.auxiliary,r.lifetime},
                                     &reply.document.root);
                describeReply(true,reply,false);
            }
            return {tracker.action(key,submission,flags.trackerOption,clock(),timers)};
        }
        if (discovery && kind==Kind::message) {
            const auto submission=(key=='a' || key=='f') ? submitCabinet(kind) : -1;
            if (key=='c' || key=='G') {
                auto completion=takeReply(inbox);
                const auto &reply=*completion.reply;
                messages.receiveReply(reply.fields,&reply.document.root,flags.messages,completion.received);
                const auto result=messages.action(key,submission,clock(),timers);
                describeReply(false,reply,messages.readerRejected());
                const auto wake=messages.takeTrackerWake(client.machineStorage(Kind::tracker));
                if (wake && !client.signalEvents(wake)) throw Error("Cannot signal tracker window");
                return {result};
            }
            return {messages.action(key,submission,clock(),timers)};
        }
        if (discovery && kind==Kind::facility && (key=='a' || key=='f')) {
            // Only tracker and message calls are in the current session grant.
            const auto admission=client.submitMethod(registry,services,kind,flags.service,{});
            std::lock_guard<std::mutex> guard(mutex);
            state.facilityUnavailable=true;
            return {admission.value_or(-1)};
        }
        if (kind != Kind::services || (key != 'a' && key != 'f'))
            throw BoundaryReached{Boundary::activeMethod};
        // 10016200 returns -1 for a rejected submission. The engine must
        // execute B/R itself; neither the notice nor its detail is invented.
        Ea3PrimaryClient::Work job;
        if (discovery) {
            job.perform=[this] { fetchList(); };
            job.complete=[this](bool ok) { complete(ok,1u<<15); };
        }
        const auto admission=client.submitServices(registry,services,flags.service,std::move(job));
        listPending=admission && *admission==0;
        {
            std::lock_guard<std::mutex> guard(mutex);
            ++state.attempts;
            state.admission = admission;
            if (state.refreshing && !requested.load()) {
                refreshStarted = true;
                if (admission && *admission < 0) {
                    state.discoverySummary = "Service request declined locally (" +
                        std::to_string(*admission) + ").";
                    state.trackerAdmission.reset();
                    state.trackerSubmissionUnavailable = state.trackerAdvertised = false;
                }
            }
        }
        if (!admission)
            throw BoundaryReached{Boundary::serviceRequest};
        return {*admission < 0 ? -1 : 0};
    }
    ~Impl() {
        if (!state.task)
            return;
        closing.store(true);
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
        if (bound) {
            // No more producers. Callbacks borrowing this object have to
            // finish before the primary or the service table can retire.
            client.drainRequests();
            client.bindEventTask(0);
        }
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
    if (!s.discovery || !s.flags.service || !s.discovery->transport || !s.discovery->cancelled ||
        s.discovery->cancelled->load()) return false;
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
bool Ea3EventLoop::waitForRefresh(uint32_t ms) const {
    std::unique_lock<std::mutex> lock(impl_->mutex);
    return impl_->changed.wait_for(lock, std::chrono::milliseconds(ms), [&] {
        return !impl_->state.refreshing || impl_->state.failed ||
               impl_->state.boundary != Boundary::none;
    }) && !impl_->state.refreshing && !impl_->state.failed && impl_->state.boundary == Boundary::none;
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
