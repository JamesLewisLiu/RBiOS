#include "PropertyWire.hpp"
#include "rb/AvsThreadLocal.hpp"
#include "rb/Ea3Bootstrap.hpp"
#include <algorithm>
#include <iostream>
#include <future>
#include <thread>
#include <sstream>

namespace {
using namespace rb;
using Loop = Ea3EventLoop;
using Kind = Ea3PrimaryClient::Kind;
void check(bool ok, int line) {
    if (!ok)
        throw std::logic_error("EA3 event assertion failed at line " + std::to_string(line));
}
#define CHECK(x) check(bool(x), __LINE__)
struct Owner {
    AvsDescriptors d{160};
    AvsMutexes m{d, 32};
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
    AvsBootConfigImage cfg = [] {
        auto image = importAvsBootConfig();
        image[88] = 2;
        return image;
    }();
    AvsThreadBootstrapPlan plan = planAvsThreadBootstrap(cfg, 3);
    AvsNativeWorkerPool workers{plan, m};
    AvsTasks tasks{d, workers, plan};
    AvsSynchronizationPools sync{d, cfg};
    AvsAlarms alarms{d, 16, plan.semaphoreLimit};
    AvsArena storage{0x100000};
    AvsBlockHeap heap{d, m, storage.tail(), AvsBlockHeap::Kind::privateHeap};
    void clean() {
        CHECK(!heap.usage().usedBytes && heap.usage().allocations == heap.usage().releases);
        CHECK(tasks.freeCount() == plan.threadCount && m.available() == 31 &&
              !sync.event().statistics().active);
    }
};
Property node(std::string name, std::vector<Property> children = {}) {
    Property n;
    n.name = std::move(name);
    n.children = std::move(children);
    return n;
}
Property text(std::string name, std::string value) {
    auto t = node(name);
    t.type = 11;
    t.value.assign(value.begin(), value.end());
    t.value.push_back(0);
    return t;
}
struct ServiceServer final : NetworkTransport {
    unsigned calls = 0;
    uint32_t worker = 0;
    std::function<void(const std::atomic_bool &)> hold;
    bool respond = true;
    enum class Case { none, denied, transport, fault, rejectedMessage, ready, foreign };
    Case cabinet = Case::none;
    std::vector<Ea3CabinetSession::Method> operations;
    std::string trackerURL;
    std::string endpoint = "http://10.9.0.19:18083/custom/";
    uint32_t peer = 0;
    NetworkResponse send(const NetworkRequest &request, const std::atomic_bool &cancelled) override {
        ++calls;
        CHECK(worker && worker==AvsThreadLocal::currentDescriptor());
        CHECK(request.endpoint == endpoint);
        if (hold) hold(cancelled);
        const std::string body(request.body.begin(),request.body.end());
        CHECK(body.find("services method=\"get\"") != body.npos && body.find("srcid") == body.npos);
        if (!respond) return {503,{}};
        Property entry = node("item");
        entry.attributes["name"] = text("","local2").value;
        entry.attributes["url"] = text("","http://10.9.0.19:18083/game/").value;
        PropertyDocument doc;
        doc.root = node("response",{node("services",{entry})});
        if (!trackerURL.empty()) {
            auto &item = doc.root.children.front().children.emplace_back(node("item"));
            item.attributes["name"] = text("","pcbtracker").value;
            item.attributes["url"] = text("",trackerURL).value;
        }
        if (cabinet!=Case::none) {
            auto &item=doc.root.children.front().children.emplace_back(node("item"));
            item.attributes["name"]=text("","message").value;
            item.attributes["url"]=text("","http://192.0.2.7:18083/ea3/+").value;
        }
        return {200,doc.encode(),peer};
    }
};
std::string run(Fixture &r, bool pcb, bool on, bool methods, bool resolved = false,
                bool cancel = false, std::shared_ptr<ServiceServer> server = {},
                uint32_t trackerOption = 1) {
    auto cfg =
        node("ea3", {node("soft", {text("model", "MBR"), text("dest", "J"), text("spec", "A"),
                                   text("rev", "A"), text("ext", "2019121100")}),
                     node("id", {text("pcbid", "00"), text("hardid", "fixture"),
                                 text("accountid", "fixture")})});
    auto clock = [] { return uint64_t(1000); };
    AvsBootEnvironment env(r.heap, false);
    Ea3Bootstrap boot(r.heap);
    boot.configure(cfg, env);
    boot.loadDebugLists(cfg);
    boot.publishProfile(env);
    boot.prepareServiceUrl();
    auto &x = boot.startXrpc(r.d, r.m, clock);
    x.registerProtocol();
    if (methods)
        x.registerModules();
    Ea3Xrpc::ServiceListInput input{
        2048, resolved ? "http://192.0.2.1/" : "http://fixture.invalid/services/", 8, 1};
    std::shared_ptr<Ea3Discovery> discovery;
    std::vector<std::pair<std::string,std::string>> refreshes;
    if (server) {
        discovery = std::make_shared<Ea3Discovery>();
        discovery->transport = server;
        discovery->cancelled = std::make_shared<std::atomic_bool>(false);
        discovery->endpoint = input.url = server->endpoint;
        discovery->onRefresh = [&](const std::string &list,const std::string &tracker,bool unavailable) {
            if (server->cabinet==ServiceServer::Case::none) CHECK(unavailable==!tracker.empty());
            refreshes.emplace_back(list,tracker);
            if (refreshes.size()==1) throw Error("Diagnostic sink unavailable");
        };
    }
    Ea3ServiceList list(r.d, r.m, r.sync, r.heap, r.tasks, r.alarms, input);
    Ea3ClientSetup::Arguments args{};
    args.text[0] = "00";
    args.text[10] = "ascii";
    args.words[5] = 256;
    args.words[12] = 102400;
    Ea3PrimaryClient client(r.d, r.m, r.sync.event(), r.tasks, r.heap, args, pcb, clock);
    using Case=ServiceServer::Case;
    using Session=Ea3CabinetSession;
    const auto scenario=server ? server->cabinet : Case::none;
    std::unique_ptr<Ea3MessageBuffer> inbox;
    if (server) server->worker=client.state().worker;
    if (scenario!=Case::none) {
        // Enter the receiver at the typed sender boundary without identifiers or sockets.
        client.requestEacoinTracking();
        inbox=Ea3MessageBuffer::create(r.d,r.m,r.heap);
        server->trackerURL=scenario==Case::foreign ? "http://192.0.2.99:18083/ea3/+" :
                                                   "http://192.0.2.7:18083/ea3/+";
        discovery->cabinet=[&](const Session::Call &call,const std::atomic_bool &) -> NetworkResponse {
            server->operations.push_back(call.method);
            CHECK(AvsThreadLocal::currentDescriptor()==server->worker);
            const bool tracker=call.method==Session::Method::tracker;
            CHECK(!call.agree && call.ecflag==tracker);
            CHECK(call.url==std::string("http://192.0.2.7:18083/ea3/")+Session::name(call.method));
            PropertyDocument reply;
            reply.root=node("response",{node(Session::name(call.method))});
            auto &method=reply.root.children.front();
            if (scenario==Case::transport) return {503,{}};
            if (scenario==Case::denied) method.attributes["status"]=text("","121").value;
            if (scenario==Case::fault) reply.root.attributes["fault"]=text("","7").value;
            if (!tracker) {
                auto &item=method.children.emplace_back(node("item"));
                item.attributes["name"]=text("","notice").value;
                item.attributes["start"]=text("","1").value;
                if (scenario!=Case::rejectedMessage) item.attributes["end"]=text("","59").value;
                item.attributes["data"]=text("","offline reader").value;
            }
            return {200,reply.encode()};
        };
    }
    const auto count = r.tasks.freeCount();
    const auto bytes = r.heap.usage().usedBytes;
    std::ostringstream row;
    uint32_t task = 0;
    {
        Loop loop(r.tasks, client, x, list, Loop::routes(), {on, pcb, true, trackerOption,inbox.get()}, clock, [&] {
            if (cancel)
                throw Error("cancelled");
        },discovery);
        const auto s = loop.state();
        task = s.task;
        CHECK(!s.failed && s.entered && s.task && r.d.lookup(s.task));
        CHECK(r.tasks.freeCount() + 1 == count && r.heap.usage().usedBytes == bytes);
        if (scenario!=Case::none) {
            const auto notices=client.notices();
            const auto &tracker=notices.machines[size_t(Kind::tracker)];
            const auto &message=notices.machines[size_t(Kind::message)];
            CHECK(s.group==4 && s.discovered && s.boundary==Loop::Boundary::none);
            CHECK(server->calls==1 && s.trackerAttempts==1);
            CHECK(s.trackerSummary().find("192.0.2.")==std::string::npos);
            if (scenario==Case::foreign) {
                CHECK(s.trackerSubmissionUnavailable && !s.trackerSubmissions && server->operations.empty());
                CHECK(s.trackerSummary().find("approved server")!=std::string::npos);
            } else {
                CHECK(!s.trackerSubmissionUnavailable && s.trackerSubmissions==1);
                CHECK(!server->operations.empty() && server->operations.front()==Session::Method::tracker);
                if (scenario==Case::ready || scenario==Case::rejectedMessage) {
                    CHECK(tracker.status==3 && s.messageSubmissions==1);
                    CHECK(server->operations.size()==2 && server->operations.back()==Session::Method::message);
                    const auto contents=inbox->snapshot();
                    if (scenario==Case::ready) {
                        CHECK(message.status==3 && contents.size()==1 && contents[0].start==2);
                        CHECK(contents[0].end==60 && contents[0].data=="offline reader");
                        CHECK(notices.machines[size_t(Kind::facility)].status==1);
                        CHECK(s.trackerSummary().find("facility.get not submitted")!=std::string::npos);
                        CHECK(loop.refreshDiscovery() && loop.waitForRefresh(3000));
                        CHECK(loop.state().trackerSummary()==s.trackerSummary());
                        CHECK(server->calls==2 && server->operations.size()==2);
                    } else {
                        CHECK(message.status==1 && message.detail==910 && contents.empty());
                    }
                } else {
                    CHECK(server->operations.size()==1 && tracker.status==1 && message.status==0);
                    const unsigned expected=scenario==Case::transport ? 2503 : scenario==Case::fault ? 917 : 121;
                    CHECK(tracker.detail==expected);
                    server->trackerURL="http://192.0.2.99:18083/blocked/";
                    CHECK(loop.refreshDiscovery() && loop.waitForRefresh(3000));
                    CHECK(server->operations.size()==1 && loop.state().trackerSubmissionUnavailable);
                    CHECK(loop.state().trackerSummary().find("approved server")!=std::string::npos);
                }
            }
        } else if (server) {
            CHECK(s.boundary == Loop::Boundary::none && s.attempts == 1 && s.admission == 0);
            CHECK(server->calls == 1 && s.discovered == server->respond);
            CHECK(s.trackerSubmissionUnavailable == server->respond);
            CHECK(s.trackerAttempts == unsigned(server->respond) && !s.trackerAdvertised);
            if (server->respond) CHECK(s.trackerAdmission == -7);
            const auto notices = client.notices();
            CHECK(notices.machines[0].status == (server->respond ? 3u : 1u));
            if (server->respond) {
                CHECK(list.lookup("local2") && list.lookup("local2")->path == "/game/");
                CHECK(notices.machines[size_t(Kind::tracker)].status == 1);
            } else {
                CHECK(!list.lookup("local2") && s.discoverySummary.find("503") != std::string::npos);
            }
            CHECK(loop.refreshDiscovery());
            CHECK(loop.waitForRefresh(3000));
            CHECK(!loop.state().refreshing && server->calls==2);
            CHECK(loop.state().attempts == 2 && loop.state().trackerAttempts == 2 * unsigned(server->respond));
            server->respond = !server->respond;
            CHECK(loop.refreshDiscovery() && loop.waitForRefresh(3000));
            CHECK(loop.state().discovered == server->respond && server->calls == 3);
            CHECK(client.notices().machines[0].status == (server->respond ? 3u : 1u));
            CHECK(loop.state().trackerSubmissionUnavailable == server->respond);
            server->respond = true;
            CHECK(loop.refreshDiscovery() && loop.waitForRefresh(3000));
            CHECK(server->calls == 4 && loop.state().attempts == 4 && loop.state().discovered);
            CHECK(loop.state().trackerAdmission == -7);
            CHECK(refreshes.size()==3 && refreshes.back().second.find("omitted")!=std::string::npos);
            server->trackerURL = "https://unresolved.invalid/endpoint/";
            CHECK(loop.refreshDiscovery() && loop.waitForRefresh(3000));
            CHECK(server->calls==5 && loop.state().trackerAdvertised && loop.state().trackerAdmission==-7);
            CHECK(refreshes.size()==4 && refreshes.back().second.find("No resolved")!=std::string::npos);
            if (trackerOption) {
                server->trackerURL = "http://192.0.2.21:1234/test/";
            } else {
                server->trackerURL = "https://unresolved.invalid/endpoint/";
                server->peer = 0x150200c0;
            }
            CHECK(loop.refreshDiscovery() && loop.waitForRefresh(3000));
            const auto ready = loop.state();
            CHECK(server->calls==6 && ready.trackerAdvertised && !ready.trackerAdmission);
            CHECK(ready.trackerSubmissionUnavailable && ready.trackerAttempts > 2);
            CHECK(list.lookup("pcbtracker") && list.lookup("pcbtracker")->address==0x150200c0);
            CHECK(refreshes.size()==5 && refreshes.back().second.find("endpoint resolved")!=std::string::npos);
            CHECK(refreshes.back().second.find("192.0.2.21")==std::string::npos);
            CHECK(client.notices().machines[size_t(Kind::tracker)].status==1);
            CHECK(bool(client.machine(Kind::tracker)->state() & 0x80000000u)==bool(trackerOption));
            server->trackerURL.clear();
            CHECK(loop.refreshDiscovery() && loop.waitForRefresh(3000));
            CHECK(server->calls==7 && !list.lookup("pcbtracker"));
            CHECK(loop.state().trackerAdmission == -7 && !loop.state().trackerAdvertised);
            CHECK(refreshes.size()==6 && refreshes.back().second.find("omitted")!=std::string::npos);
            server->respond = false;
            CHECK(loop.refreshDiscovery() && loop.waitForRefresh(3000));
            CHECK(server->calls==8 && !loop.state().discovered && !loop.state().trackerAdmission);
            CHECK(refreshes.size()==7 && refreshes.back().second.empty());
            CHECK(s.task!=server->worker);
            std::promise<void> entered;
            auto inFlight=entered.get_future();
            server->hold=[&](const std::atomic_bool &cancelled) {
                entered.set_value();
                const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(2);
                while (!cancelled.load() && std::chrono::steady_clock::now()<until)
                    std::this_thread::yield();
            };
            CHECK(loop.refreshDiscovery());
            CHECK(inFlight.wait_for(std::chrono::seconds(2))==std::future_status::ready);
            CHECK(r.heap.usage().usedBytes>bytes && loop.state().refreshing);
            CHECK(loop.refreshDiscovery() && !loop.waitForRefresh(1));
            discovery->cancelled->store(true);
            CHECK(loop.waitForRefresh(3000));
            CHECK(!loop.refreshDiscovery() && server->calls==9);
            CHECK(!loop.state().discovered && loop.state().discoverySummary.find("cancelled")!=std::string::npos);
            server->hold={};
        } else if (resolved) {
            CHECK(!s.admission && s.boundary == Loop::Boundary::serviceRequest &&
                  client.notices().machines[0].status == 2);
        } else {
            CHECK(s.boundary == Loop::Boundary::none && s.admission && s.attempts == 1 &&
                  s.dispatches == 3 && s.group == 1);
            const auto state = client.notices().machines[0];
            const auto *machine = client.machine(Kind::services);
            row << *s.admission << ' ' << s.group << ' ' << machine->state() << ' '
                << machine->previous() << ' ' << state.status << ' ' << state.detail;
            for (auto value : s.firstEvents)
                row << ' ' << value;
            bool refused = false;
            try {
                Loop duplicate(r.tasks, client, x, list, Loop::routes(), {on, pcb, true}, clock);
            } catch (const Error &e) {
                refused = std::string(e.what()) == "EA3 primary task already registered";
            }
            CHECK(refused && r.tasks.freeCount() + 1 == count);
            client.resumeServices();
            CHECK(loop.waitForDispatches(6, 3000) && loop.state().attempts == 2);
        }
    }
    CHECK(!r.d.lookup(task) && r.tasks.freeCount() == count && r.heap.usage().usedBytes == bytes);
    return row.str();
}
std::string timers(std::istream &in) {
    Loop::Timers queue;
    unsigned count;
    CHECK(in >> count);
    std::ostringstream out;
    for (unsigned i = 0; i < count; ++i) {
        unsigned kind, mask;
        uint64_t time;
        CHECK(in >> kind >> time >> mask);
        if (kind < 6)
            queue.arm(Kind(kind), time, mask);
        else if (kind < 12)
            queue.cancel(Kind(kind - 6));
        else if (queue.first()) {
            auto due = queue.expire(mask);
            out << due.ready << ':' << due.deferred << '/';
        }
        const auto first = queue.first();
        out << (first ? int(first->kind) : -1) << ',';
    }
    return out.str();
}
void batch(Fixture &r) {
    char op;
    while (std::cin >> op) {
        if (op == 'A') {
            bool pcb, on, methods;
            CHECK(std::cin >> pcb >> on >> methods);
            std::cout << run(r, pcb, on, methods) << '\n';
            r.clean();
        } else if (op == 'G') {
            Ea3PrimaryClient::Notices s;
            Loop::Flags flags{};
            uint32_t group;
            CHECK(std::cin >> group >> flags.events >> flags.aps);
            for (auto &entry : s.machines)
                CHECK(std::cin >> entry.present >> entry.status);
            auto step = Loop::decide(s, flags, group);
            std::cout << step.group << ' ' << step.bits;
            if (step.schedule)
                s.machines[size_t(*step.schedule)].status = 2;
            for (auto &entry : s.machines)
                std::cout << ' ' << entry.status;
            std::cout << '\n';
        } else if (op == 'T')
            std::cout << timers(std::cin) << '\n';
        else if (op == 'P') {
            bool product;
            std::string path;
            CHECK(std::cin >> product >> path);
            const auto bytes = property_wire::unhex(path);
            Ea3ShareConfig cfg;
            cfg.image[203] = 1;
            uint32_t generation = 0, refused = 0;
            const auto ok = cfg.applyService(std::string(bytes.begin(), bytes.end()), product,
                                             generation, [&] { ++refused; });
            std::cout << ok << ' ' << generation << ' ' << refused << ' '
                      << property_wire::hex(
                             {reinterpret_cast<const char *>(cfg.image.data()), cfg.image.size()})
                      << '\n';
        } else
            throw Error("Unexpected event case");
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
        CHECK(run(r, true, true, true) ==
              "-7 1 2147483648 2147483648 1 0 268435456 4096 1073741824");
        r.clean();
        CHECK(run(r, true, false, true).find("-3 ") == 0);
        r.clean();
        CHECK(run(r, false, true, false).find("-4 ") == 0);
        r.clean();
        for (bool ok : {true,false}) {
            auto server = std::make_shared<ServiceServer>();
            server->respond = ok;
            if (!ok) server->endpoint = "https://unresolved.invalid/custom/";
            run(r,true,true,true,false,false,server,ok ? 1u : 0u);
            r.clean();
        }
        using Case=ServiceServer::Case;
        for (auto scenario : {Case::denied,Case::transport,Case::fault,Case::ready,
                              Case::rejectedMessage,Case::foreign}) {
            auto server=std::make_shared<ServiceServer>();
            server->endpoint="http://192.0.2.7:18083/";
            server->cabinet=scenario;
            run(r,true,true,true,false,false,server);
            r.clean();
        }
        run(r, true, true, true, true);
        r.clean();
        bool cancelled = false;
        try {
            run(r, true, true, true, false, true);
        } catch (const Error &e) {
            cancelled = std::string(e.what()) == "cancelled";
        }
        CHECK(cancelled);
        r.clean();
        Loop::Timers queue;
        queue.arm(Kind::services, 100, 5);
        queue.arm(Kind::events, 100, 10);
        CHECK(queue.first()->kind == Kind::events);
        auto due = queue.expire(8);
        CHECK(due.ready == 8 && due.deferred == 2);
        CHECK(queue.first()->kind == Kind::services && queue.cancel(Kind::services) &&
              !queue.first());
        Ea3ShareConfig share;
        uint32_t generation = 0, refused = 0;
        CHECK(share.applyService("/?period=60&discard_cache=2&discard_cache=2&auto_download=1",
                                 false, generation, [&] { ++refused; }));
        CHECK(share.image[87] && generation == 2 && refused == 1 && share.dword(168) == 60);
        CHECK(!share.applyService("/?min_force=5&period=bad", false, generation, {}));
        CHECK(share.dword(172) == 5 && share.dword(168) == 60);
        std::cout << "PASS primary task admission, service error dispatch, mask timers, notifier "
                     "overrides and unwind\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
