#include "rb/AvsConfigImport.hpp"
#include "rb/AvsThreadLocal.hpp"
#include "rb/Ea3Diagnostics.hpp"
#include "rb/Ea3Keepalive.hpp"
#include <algorithm>
#include <iostream>
#include <sstream>

namespace {
using namespace rb;
using Diagnostics = Ea3Diagnostics;
using Status = Ea3ServiceStatus;
using Kind = Ea3PrimaryClient::Kind;
void check(bool v, int line) {
    if (!v)
        throw std::logic_error("EA3 diagnostics assertion failed at line " + std::to_string(line));
}
#define CHECK(v) check(bool(v), __LINE__)
struct Owner {
    AvsDescriptors d{160};
    AvsMutexes m{d, 24};
    Owner() {
        auto id = reinterpret_cast<uintptr_t>(this);
        AvsThreadLocal::bind(id);
        m.registerCurrentThread(id);
    }
    ~Owner() {
        m.unregisterCurrentThread();
        AvsThreadLocal::unbind(reinterpret_cast<uintptr_t>(this));
    }
};
struct Fixture : Owner {
    AvsBootConfigImage image = [] {
        auto c = importAvsBootConfig();
        c[88] = 2;
        return c;
    }();
    AvsThreadBootstrapPlan plan = planAvsThreadBootstrap(image, 3);
    AvsNativeWorkerPool workers{plan, m};
    AvsTasks tasks{d, workers, plan};
    AvsSynchronizationPools sync{d, image};
    AvsArena arena{0x100000};
    AvsBlockHeap heap{d, m, arena.tail(), AvsBlockHeap::Kind::privateHeap};
    void clean() {
        CHECK(m.available() == 23 && !heap.usage().usedBytes &&
              heap.usage().allocations == heap.usage().releases);
        CHECK(tasks.freeCount() == plan.threadCount && !sync.conditionState().statistics().active &&
              !sync.event().statistics().active);
    }
};
uint64_t clockMs() {
    return 1700000000123ull;
}
std::string diagnostics(Fixture &r, bool raw, unsigned count, int cancel = -1) {
    auto cfg = r.image;
    cfg[1997] = raw;
    cfg[1990] = uint8_t(count);
    cfg[1991] = 0;
    AvsArena storage(65536);
    AvsPrivateNetwork net(r.d, r.m, cfg, storage);
    AvsNetworkBootstrap protocols(r.d, r.sync, net, r.plan.semaphoreLimit);
    const auto before = r.m.available();
    int stage = 0;
    bool admitted = false;
    uint32_t icmp = 0, udp = 0, task = 0;
    try {
        Diagnostics owner(
            r.d, r.m, r.heap, net, protocols, r.tasks, 0, clockMs, [] { return false; },
            [&](auto part) {
                stage = int(part) + 1;
                if (cancel == int(part))
                    throw Error("cancel");
            });
        auto s = owner.state();
        CHECK(s.entered && !s.failed && !s.servicePresent && s.polls >= 1);
        CHECK(s.icmp && s.udp && s.icmp != s.udp && s.task && s.mutex);
        CHECK(((s.icmp >> 17) & 63) == 15 && ((s.udp >> 17) & 63) == 15);
        CHECK(net.sockets() && net.sockets()->statistics().active == 2);
        CHECK(r.heap.usage().usedBytes == 3 * 64 && r.m.available() + 1 == before);
        CHECK(owner.waitForPoll(2, 3000));
        icmp = s.icmp;
        udp = s.udp;
        task = s.task;
        admitted = true;
    } catch (const Error &err) {
        if (cancel >= 0)
            CHECK(std::string(err.what()) == "cancel");
        else if (raw && count >= 2)
            throw;
    }
    CHECK(!net.sockets() || !net.sockets()->statistics().active);
    CHECK(!r.heap.usage().usedBytes && r.m.available() == before);
    if (admitted)
        CHECK(!r.d.lookup(icmp) && !r.d.lookup(udp) && !r.d.lookup(task));
    return std::to_string(admitted) + " " + std::to_string(stage);
}
void client(Fixture &r) {
    Ea3ClientSetup::Arguments args{};
    args.text[0] = "00";
    args.text[10] = "ascii";
    args.words[5] = 32;
    Ea3PrimaryClient primary(r.d, r.m, r.sync.event(), r.tasks, r.heap, args, true, clockMs);
    Ea3Keepalive peers(r.d, r.m, r.sync.event(), r.heap, false, clockMs, {});
    uint32_t server = 0;
    for (auto &peer : peers.state().peers)
        if (peer.name == "server")
            server = peer.token;
    CHECK(server && r.d.lookup(server));
    bool missing = false;
    try {
        Status s(r.d, r.m, r.tasks, primary, 0, {true, true, true});
    } catch (const Error &) {
        missing = true;
    }
    CHECK(missing);
    {
        Status owner(r.d, r.m, r.tasks, primary, server, {true, true, true});
        auto state = owner.state();
        CHECK(state.entered && !state.failed && state.server == server && state.task &&
              state.mutex);
        CHECK(state.pending == 0 && !state.boot.phase);
        auto success = [](Kind, char) { return Ea3StateMachine::ActionResult{0}; };
        auto initial = primary.dispatch(Kind::services, 0, success);
        CHECK(initial.notify && *initial.notify == -1 && !primary.notices().machines[0].status);
        auto ready = primary.dispatch(Kind::services, 3, success);
        CHECK(ready.notify && *ready.notify == 3 && primary.notices().machines[0].status == 3);
        CHECK(owner.waitForPoll(state.polls + 1, 3000));
        CHECK(owner.state().pending == 1 && !owner.state().boot.phase);
    }
    auto fail = [](Kind, char) { return Ea3StateMachine::ActionResult{-1}; };
    auto tracked = primary.dispatch(Kind::tracker, 0, fail);
    CHECK(tracked.notify && *tracked.notify == 1);
    {
        Status owner(r.d, r.m, r.tasks, primary, server, {false, true, true});
        auto state = owner.state();
        CHECK(state.phase == Status::Phase::suspended && state.boot.code == 2003 &&
              state.boot.phase == 1);
    }
    primary.resumeServices();
    auto view = primary.notices();
    CHECK(!view.machines[1].status && view.machines[0].status == 3 && !view.halted);
    primary.haltServices();
    CHECK(primary.notices().halted);
}
void transitions() {
    Status::Snapshot view;
    Status::State state{};
    CHECK(Status::gameStatus(state,view) == -1);
    view.machines[size_t(Kind::events)].present = true;
    CHECK(Status::gameStatus(state,view) == 0);
    state.boot = {1,2002,0};
    CHECK(Status::gameStatus(state,view) == 2);
    for (unsigned code : {2015,2017}) {
        state.boot = {2,code,0};
        CHECK(Status::gameStatus(state,view) == 1);
    }
    state.boot = {2,0,0};
    CHECK(Status::gameStatus(state,view) == 3);
    view.machines[size_t(Kind::aps)].present = true;
    CHECK(Status::gameStatus(state,view) == 0);
    state.live.phase = 2;
    CHECK(Status::gameStatus(state,view) == 2);
    state.live.phase = 3;
    CHECK(Status::gameStatus(state,view) == 3);
    view.eventFlag344 = true;
    CHECK(Status::gameStatus(state,view) == 2);
    view.eventFlag344 = false;
    view.eventFlag345 = true;
    CHECK(Status::gameStatus(state,view) == 2);
    view.eventFlag345 = false;
    for (auto &machine : view.machines)
        machine = {3, 0, true};
    Status::Control flow;
    using Effect = Status::Control::Effect;
    const Status::Options all{true, true, true};
    CHECK(flow.step(view, all) == Effect::none && flow.phase == Status::Phase::monitoring &&
          flow.boot.phase == 2);
    CHECK(flow.step(view, all) == Effect::none && flow.live.phase == 3);
    view.machines[5].detail = 139;
    CHECK(flow.step(view, all) == Effect::none && flow.live.phase == 2 && flow.live.code == 2018);
    view.machines[5].detail = 134;
    CHECK(flow.step(view, all) == Effect::halt && flow.boot.code == 2017 &&
          flow.phase == Status::Phase::terminal);
    flow = {};
    view.machines[5].detail = 0;
    view.machines[1] = {1, 127, true};
    CHECK(flow.step(view, all) == Effect::none && flow.phase == Status::Phase::trackerWait);
    CHECK(flow.step(view, all) == Effect::none);
    view.trackerReady = true;
    CHECK(flow.step(view, all) == Effect::resume);
    view.machines[1] = {1, 999, true};
    CHECK(flow.step(view, all) == Effect::none && flow.remaining == 360);
    for (unsigned i = 0; i < 359; ++i)
        CHECK(flow.step(view, all) == Effect::none);
    CHECK(flow.step(view, all) == Effect::resume && !flow.remaining);
    flow.step(view, all);
    CHECK(flow.step(view, all, true) == Effect::resume);
    view.machines[1] = {0, 0, true};
    flow.step(view, all);
    CHECK(flow.pending == 1);
    view.machines[0] = {1, 100, true};
    view.machines[1] = {3, 0, true};
    flow.step(view, all);
    CHECK(flow.phase == Status::Phase::monitoring);
}
void batch(Fixture &r) {
    char op;
    while (std::cin >> op) {
        if (op == 'D') {
            bool enabled;
            unsigned count;
            CHECK(std::cin >> enabled >> count);
            std::cout << diagnostics(r, enabled, count) << '\n';
            r.clean();
        } else if (op == 'S') {
            Status::Snapshot data;
            Status::Options opts{};
            CHECK(std::cin >> opts.service >> opts.events >> opts.aps);
            for (auto &s : data.machines)
                CHECK(std::cin >> s.present >> s.status >> s.detail);
            auto result = Status::evaluate(data, opts);
            std::cout << result.pending << ' ' << result.code << ' ' << result.detail << '\n';
        } else if (op == 'W') {
            Status::Snapshot data;
            Status::Options opts{};
            CHECK(std::cin >> opts.service >> opts.events >> opts.aps);
            for (auto &s : data.machines)
                CHECK(std::cin >> s.present >> s.status >> s.detail);
            Status::Control control;
            auto effect = control.step(data, opts);
            CHECK(control.pending < 0);
            std::cout << control.boot.phase << ' ' << control.boot.code << ' '
                      << control.boot.detail << ' ' << (effect == Status::Control::Effect::halt)
                      << '\n';
        } else
            throw Error("Invalid diagnostics case");
    }
}
} // namespace
int main(int argc, char **argv) {
    try {
        Fixture r;
        if (argc == 2 && std::string(argv[1]) == "--batch") {
            batch(r);
            return 0;
        }
        CHECK(diagnostics(r, false, 4) == "0 1");
        r.clean();
        CHECK(diagnostics(r, true, 0) == "0 1");
        r.clean();
        CHECK(diagnostics(r, true, 1) == "0 2");
        r.clean();
        CHECK(diagnostics(r, true, 2) == "1 3");
        r.clean();
        for (int i = 0; i < 3; ++i) {
            CHECK(diagnostics(r, true, 4, i) == "0 " + std::to_string(i + 1));
            r.clean();
        }
        transitions();
        Status::State status{};
        Status::NoticeLog notices;
        CHECK(Status::gamePoll(12,status,1).phase==0);
        status.boot={1,2003,19};
        status.phase=Status::Phase::retry;
        CHECK(Status::gamePoll(11,status,0).code==2003);
        CHECK(Status::gamePoll(12,status,1).phase==1 && !Status::gamePoll(12,status,1).code);
        CHECK(notices.update(false,5,status).empty());
        const auto line=notices.update(true,5,status);
        CHECK(line.find("2003")!=line.npos && line.find("inactive")!=line.npos &&
              line.find("retry scheduled")!=line.npos);
        for (int i=0;i<3600;++i) {
            ++status.polls;
            CHECK(notices.update(true,5,status).empty());
        }
        ++status.resumes;
        CHECK(!notices.update(true,5,status).empty());
        status.boot={2,2014,31};
        CHECK(!notices.update(true,5,status).empty());
        CHECK(Status::gamePoll(12,status,0).detail==31 && Status::gamePoll(12,status,0).phase==2);
        CHECK(notices.update(false,5,status).empty());
        CHECK(!notices.update(true,5,status).empty());
        status.boot={2,0,0};
        CHECK(Status::gamePoll(12,status,0).phase==1 && Status::gamePoll(12,status,1).phase==3);
        client(r);
        r.clean();
        std::cout << "PASS EA3 diagnostic resources, unavailable services, boot codes, notices, "
                     "retry and cleanup\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
