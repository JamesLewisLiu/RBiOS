#include "rb/AvsConfigImport.hpp"
#include "rb/CPU.hpp"
#include "rb/AvsThreadLocal.hpp"
#include "rb/OriginalGameNetwork.hpp"
#include "rb/OriginalGameXrpc.hpp"
#include <algorithm>
#include <cstring>
#include <iostream>
#include <set>
#include <sstream>
namespace {
using namespace rb;
using Net = OriginalGameNetwork;
void check(bool value, int line) {
    if (!value)
        throw std::logic_error("Game network assertion at " + std::to_string(line));
}
#define CHECK(x) check(bool(x), __LINE__)
struct Fixture {
    int fail = 0, calls = 0;
    unsigned ticks = 0, facility = 0, miss = 0;
    AvsInterfaceTable interfaces;
    std::string trace;
    std::set<int32_t> owned;
    Fixture(unsigned count, unsigned mode) {
        interfaces.count = count;
        for (unsigned i = 0; i < count; ++i) {
            const uint8_t address[] = {192, 0, 2, uint8_t(i + 10), 192, 0, 2, 255,
                                       255, 255, 255, 0};
            std::copy_n(address, 12, interfaces.records[i].begin() + 8);
            if ((mode == 1 && !i) || mode == 3)
                std::fill_n(interfaces.records[i].begin() + 8, 4, 0);
            if ((mode == 2 && !i) || (mode == 4 && i)) {
                interfaces.records[i][8] = 169;
                interfaces.records[i][9] = 254;
            }
        }
    }
    struct Socket final : Net::Driver {
        Fixture &f;
        explicit Socket(Fixture &owner) : f(owner) {}
        int32_t event(std::string name) {
            f.trace += " " + name;
            return ++f.calls == f.fail ? -1 : 0;
        }
        int32_t open(Net::Kind k) override {
            if (event("O" + std::to_string(int(k))))
                return -1;
            const auto token = 10 + int(k);
            CHECK(f.owned.insert(token).second);
            return token;
        }
        int32_t bind(int32_t id, uint16_t port) override {
            CHECK(port == 5700 && f.owned.count(id));
            return event("B" + std::to_string(id));
        }
        int32_t enable(int32_t id, unsigned flag) override {
            CHECK(f.owned.count(id));
            return event("P" + std::to_string(id) + ":" + std::to_string(flag));
        }
        int32_t listen(int32_t id, unsigned backlog) override {
            CHECK(id == 10 && f.owned.count(id) && backlog == 16);
            return event("L10");
        }
        void close(int32_t id) noexcept override {
            if (!f.owned.erase(id))
                std::terminate();
            f.trace += " C" + std::to_string(id);
        }
    };
    Net::Inputs inputs() {
        Net::Inputs in;
        in.driver = std::make_unique<Socket>(*this);
        in.interfaces = [this](unsigned selector, AvsArenaSpan target) {
            trace += " A" + std::to_string(selector) + ":" + std::to_string(target.size);
            if (miss == selector + 1)
                return 0;
            return interfaces.read(selector, target);
        };
        in.facility = [this](unsigned cmd, const char *path) -> std::optional<uint32_t> {
            const std::string key = path;
            const unsigned i = key == "portfw/privateport" ? 0 : key == "portfw/globalip" ? 1 : 2;
            CHECK((i != 2 || key == "portfw/globalport") && cmd == (i == 1 ? 9u : 6u));
            trace += " F" + std::to_string(i);
            if (!(facility & (1u << i)))
                return std::nullopt;
            return i == 0 ? 1255u : i == 1 ? 0x630200c0u : 4221u;
        };
        in.ticks = [this] { return 0x1234abcdu + 0x102 * ticks++; };
        return in;
    }
};
template <class Data> void sparse(std::ostringstream &out, const Data &v) {
    out << ' ' << v.size();
    for (size_t j = 0; j < v.size(); ++j)
        if (v[j])
            out << ',' << j << ':' << unsigned(v[j]);
}
void musicPolls(bool dump) {
    struct Trial { unsigned mode, cancel, grade, option; };
    for (auto trial : {Trial{0,740,0,0},Trial{0,23,55,1},Trial{1,740,48,0},Trial{2,740,61,1}}) {
        Fixture fixture(1,0);
        Net net;
        CHECK(net.start(fixture.inputs()));
        auto random = OriginalRandom::seeded(41);
        net.beginMusicSession(trial.mode,1,random);
        const auto calls = fixture.calls;
        const auto bytes = net.state().bytes;
        std::array<uint8_t,24> account{};
        std::array<uint8_t,308+28*128> profile{};
        account[23] = uint8_t(trial.option);
        profile[24] = uint8_t(trial.grade);
        for (unsigned i : {0u,4u,27u}) {
            profile[312+128*i] = 1;
            profile[396+128*i] = i != 4;
        }
        auto read = [&](unsigned off) {
            uint32_t value;
            std::memcpy(&value,net.record().data()+off,4);
            return value;
        };
        bool complete = false;
        for (unsigned frame = 0; frame < 740; ++frame) {
            if (!complete) complete = net.pollMusicSession(frame >= trial.cancel,account.data(),account.size(),
                                                          profile.data(),profile.size());
            const auto search = net.state().musicSearch;
            CHECK(complete == (trial.mode == 2 || frame >= trial.cancel));
            CHECK(!net.record()[12856] && !read(12852));
            if (!trial.mode) {
                CHECK(search.attempts == 1+std::min(frame,trial.cancel-1)/362);
                CHECK(search.grade == (trial.grade == 55 ? 50 : 0) && search.option == trial.option);
                CHECK(search.friends == 2 && read(24) == (complete ? 3u : 0u));
            } else CHECK(!search.attempts);
            if (trial.mode == 1) CHECK(read(32) == frame+1 && !read(12904));
            CHECK(net.state().bytes == bytes && fixture.calls == calls);
            if (dump) {
                std::cout << complete << ' ' << read(4) << ' ' << read(24) << ' ' << read(32)
                          << ' ' << unsigned(net.record()[13368]) << ' ' << search.state << ' ' << search.elapsed
                          << ' ' << search.attempts << ' ' << unsigned(search.grade) << ' ' << unsigned(search.option)
                          << ' ' << search.friends << '\n';
            }
        }
        net.stop();
        CHECK(fixture.owned.empty());
    }
}
void musicSessions(bool dump) {
    for (unsigned mode : {0u,1u,2u})
        for (unsigned side : {0u,1u,2u,3u})
            for (unsigned seed : {1u,41u,713u,0xc013acbdu}) {
                Fixture fixture(1,0);
                fixture.facility = 7;
                Net net;
                CHECK(net.start(fixture.inputs()));
                const auto calls = fixture.calls;
                const auto bytes = net.state().bytes;
                const auto count = net.state().allocations;
                auto random = OriginalRandom::seeded(seed);
                auto read = [&](unsigned field) {
                    uint32_t v;
                    std::memcpy(&v,net.record().data()+field,4);
                    return v;
                };
                for (unsigned pass = 0; pass < 2; ++pass) {
                    CHECK(net.tutorialCompletion(true));
                    net.beginMusicSession(mode,side,random);
                    CHECK(read(0) == mode && read(13280) < 2 && read(13284) < 0x80000000);
                    if (side == 1 || side == 2) CHECK(read(13280) == side-1);
                    CHECK(net.tutorialCompletion(false) == (mode == 1));
                    CHECK(fixture.calls == calls && net.state().bytes == bytes && net.state().allocations == count);
                    if (dump) {
                        std::cout << mode << ' ' << side << ' ' << seed << ' ' << pass;
                        for (unsigned field : {0,4,24,32,12904,13280,13284,13300,13304,13364})
                            std::cout << ' ' << read(field);
                        for (auto value : random.words) std::cout << ' ' << value;
                        std::cout << '\n';
                    }
                }
                net.stop();
                CHECK(fixture.owned.empty());
            }
}
std::string run(unsigned number, unsigned mode, unsigned facility, int fail, unsigned miss) {
    Fixture f(number, mode);
    f.fail = fail;
    f.facility = facility;
    f.miss = miss;
    Net net;
    auto result = net.start(f.inputs(), [&](Net::Part part) {
        if (part == Net::Part::forwarding)
            f.trace += " E";
    });
    auto state = net.state();
    CHECK(state.attempted && state.initialized == result && state.receiveLists == 4);
    CHECK(state.streamBindings == 12 && state.datagramBindings == 8);
    CHECK(state.pairReady == (state.tcp > 0 && state.udp > 0));
    CHECK(f.owned.size() == (state.pairReady ? 2 : 0));
    CHECK(state.endpointAllocated == result && state.forwardingReady == (f.ticks == 4));
    CHECK(!net.start(f.inputs()));
    std::ostringstream out;
    out << result << ' ' << f.ticks << ' ' << state.receiveLists << ' ' << state.connectionSlots
        << ' ' << state.allocations << ' ' << state.bytes;
    for (auto n : net.allocationSizes())
        out << ' ' << n;
    for (unsigned j = 0; j < 20; ++j) {
        auto k = j < 12 ? Net::Kind::stream : Net::Kind::datagram;
        out << ' ' << net.binding(k, 0x0052424du | ((j < 12 ? j : j - 12) << 24));
    }
    CHECK(!net.binding(Net::Kind::stream, 0x0c52424d) &&
          !net.binding(Net::Kind::datagram, 0x0852424d));
    sparse(out, net.record());
    sparse(out, net.publication());
    sparse(out, net.subnetMask());
    for (unsigned i = 0; i < state.connectionSlots; ++i)
        sparse(out, net.connection(i));
    if (state.endpointAllocated)
        sparse(out, net.endpoint());
    net.stop();
    net.stop();
    CHECK(f.owned.empty() && !net.state().attempted && !net.state().allocations);
    return out.str() + f.trace;
}
struct Thread {
    AvsDescriptors descriptors{128};
    AvsMutexes mutexes{descriptors, 16};
    Thread() {
        auto id = reinterpret_cast<uintptr_t>(this);
        AvsThreadLocal::bind(id);
        mutexes.registerCurrentThread(id);
    }
    ~Thread() {
        mutexes.unregisterCurrentThread();
        AvsThreadLocal::unbind(reinterpret_cast<uintptr_t>(this));
    }
};
void local() {
    Thread thread;
    auto image = importAvsBootConfig();
    AvsArena arena(0x80000);
    AvsSynchronizationPools sync(thread.descriptors, image);
    AvsPrivateNetwork network(thread.descriptors, thread.mutexes, image, arena);
    AvsNetworkBootstrap boot(thread.descriptors, sync, network, 3);
    AvsBlockHeap heap(thread.descriptors, thread.mutexes, arena.tail(),
                      AvsBlockHeap::Kind::privateHeap);
    for (unsigned n : {0, 1, 0}) {
        Net net;
        Fixture f(n, 0);
        auto inputs = f.inputs();
        inputs.driver = Net::loopback(thread.descriptors, network, boot, heap);
        CHECK(net.start(std::move(inputs)) == (n == 1));
        const auto state = net.state();
        CHECK(state.pairFailure == (n ? Net::Failure::none : Net::Failure::localAddress));
        CHECK(network.sockets()->statistics().active == 2 * n && !state.forwardingReady);
        if (n) {
            CHECK(thread.descriptors.lookup(state.udp) && thread.descriptors.lookup(state.tcp));
            CHECK(state.pairReady && state.connectionSlots == 16 && state.allocations == 69);
            CHECK((net.subnetMask() == std::array<uint8_t,4>{255,255,255,0}));
            const auto &record = net.record();
            CHECK(record[13294]==192 && record[13296]==2 && record[13297]==255);
            const auto queries = f.inputs();
            for (unsigned j=0; j<120; ++j) net.pollOffline(queries);
            const auto polling = net.state();
            CHECK(polling.pairReady && polling.offlineTicks == 120 && polling.serviceState == 5);
            CHECK(polling.heartbeatWithheld && !polling.heartbeatAttempts && !net.matchingAvailable());
            CHECK(network.sockets()->statistics().active == 2);
        } else
            CHECK(!state.udp && !state.tcp && state.allocations == 67);
        net.stop();
        CHECK(!network.sockets()->statistics().active && !heap.usage().usedBytes);
        if (n)
            CHECK(!thread.descriptors.lookup(state.udp) && !thread.descriptors.lookup(state.tcp));
    }
}
void offline(bool output = false) {
    Fixture f(0, 0);
    Net net;
    CHECK(!net.start(f.inputs()) && !net.state().endpointAllocated && f.owned.empty());
    const auto calls = f.calls;
    auto queries = f.inputs();
    const std::array<uint8_t, 10> packet = {'M', 'B', 'R', 0, 0, 10, 0xd6, 0xef, 0, 'E'};
    net.pollOffline(queries);
    auto s = net.state();
    CHECK(s.allocations == 69 && s.bytes == 21624 && s.endpointAllocated && !s.forwardingReady);
    CHECK(s.heartbeat == packet && s.heartbeatResult == int32_t(0x80080009u) &&
          s.heartbeatAttempts == 1);
    CHECK(s.serviceState == 5 && net.publication()[4] == 5 && !net.endpoint()[4152]);
    const auto publication = net.publication(), endpoint = net.endpoint();
    for (unsigned i = 0; i < 2; ++i) {
        CHECK(!net.beginGuest());
        CHECK(net.guestStatus() == 4 && !net.guestResult());
        CHECK(f.calls == calls && publication == net.publication() && endpoint == net.endpoint());
    }
    if (output) {
        for (unsigned i = 0; i < 6; ++i) {
            if (i)
                net.pollOffline(queries);
            if (i == 3)
                net.resetSession();
            s = net.state();
            std::ostringstream out;
            out << s.allocations << ' ' << s.bytes << ' ' << s.heartbeatResult;
            sparse(out, s.heartbeat);
            sparse(out, net.record());
            sparse(out, net.publication());
            sparse(out, net.endpoint());
            std::cout << out.str() << '\n';
        }
        return;
    }
    for (unsigned i = 1; i < 36000; ++i)
        net.pollOffline(queries);
    CHECK(net.state().heartbeatAttempts == 1 && net.state().offlineTicks == 36000);
    net.pollOffline(queries);
    CHECK(net.state().heartbeatAttempts == 2 && net.state().heartbeat == packet &&
          f.calls == calls);
    CHECK(!net.tutorialCompletion(false));
    CHECK(net.tutorialCompletion(true) && net.tutorialCompletion(false));
    net.resetSceneCompletion();
    CHECK(!net.tutorialCompletion(false));
    CHECK(net.beginModeChoice() && !net.takeModeChoice());
    for (unsigned mode = 0; mode < 4; ++mode) {
        net.submitModeChoice(mode);
        CHECK(net.takeModeChoice() == mode && !net.takeModeChoice());
    }
    CHECK(f.calls == calls);
    const auto prior = net.record();
    net.resetSession();
    CHECK(net.record() == prior && f.calls == calls && net.state().offlineTicks == 36001);
    CHECK(f.owned.empty() && net.state().allocations == 69);
}
void gameModules(bool dump) {
    size_t total=0,registered=0;
    unsigned i=0;
    for (const auto &t:OriginalGameXrpc::tables()) {
        const auto &m=t.route;
        CHECK(t.entries.size()==m.count+1 && m.methods==t.entries.data());
        CHECK(t.entries.back().name.empty() && !t.entries.back().type);
        if (dump) std::cout << "module " << i << " 0 " << m.name << ' ' << m.serviceName()
                            << ' ' << OriginalGameXrpc::moduleBytes << ' ' << t.methods.size()
                            << ' ' << t.entries.size() << ' ' << bool(m.count) << '\n';
        for (size_t j=0;j<t.methods.size();++j) {
            const auto &v=t.methods[j];
            CHECK(v.bytes>=520 && !v.name.empty());
            if (dump) std::cout << "method " << i << ' ' << j << ' ' << v.name << ' ' << v.bytes
                                << ' ' << v.field16 << ' ' << unsigned(v.field21) << ' '
                                << unsigned(v.field22) << ' ' << v.excluded << ' ' << v.excluded << '\n';
        }
        for (size_t j=0;j<t.entries.size();++j) {
            const auto &v=t.entries[j];
            int method=-1;
            if (j<m.count) {
                for (size_t k=0;k<t.methods.size();++k)
                    if (v.name==t.methods[k].name && !t.methods[k].excluded) method=int(k);
                CHECK(method>=0 && v.binding==Ea3Xrpc::Binding::game);
            }
            if (dump) std::cout << "entry " << i << ' ' << j << ' ' << method << ' ' << v.field16
                                << ' ' << unsigned(v.type) << ' ' << unsigned(v.field21) << ' '
                                << unsigned(v.field22) << ' ' << unsigned(v.field23) << '\n';
        }
        total+=t.methods.size();
        registered+=m.count;
        ++i;
    }
    CHECK(i==7 && total==40 && registered==34);
}
void serviceInit(bool batch) {
    const auto run=[](unsigned enabled,uint32_t address,unsigned available,unsigned pending,
                      uint32_t phase,uint32_t code,uint32_t detail,unsigned bound) {
        std::array<uint32_t,692> image{};
        auto *p=reinterpret_cast<uint8_t *>(image.data());
        unsigned polls=0,waits=0,bindings=0;
        Net::ServicePoll poll{};
        poll.read=[&](unsigned ordinal) {
            CHECK(ordinal==11);
            return Net::ServiceReply{polls++<pending ? 0u : phase,code,detail};
        };
        const auto query=[&](unsigned selector,AvsArenaSpan out) -> int32_t {
            if (selector==8) { CHECK(out.size==4); return -1; }
            CHECK(selector==7 && out.size==112);
            if (!available) return -1;
            std::memcpy(out.data+8,&address,4);
            return 28;
        };
        const auto result=Net::initializeService({p,sizeof(image)},enabled,query,poll,
            {[&]{ CHECK(waits<pending); ++waits; },[&]{ ++bindings; return bool(bound); }});
        CHECK(bindings==1);
        std::ostringstream out;
        out << result << ' ' << poll.started << ' ' << unsigned(p[0]) << ' ' << unsigned(p[1])
            << ' ' << unsigned(p[2]) << ' ' << unsigned(p[3]) << ' ' << image[4] << ' ' << image[5]
            << ' ' << image[137] << ' ' << polls << ' ' << waits;
        return out.str();
    };
    if (batch) {
        unsigned enabled,address,available,pending,phase,code,detail,bound;
        while (std::cin>>enabled>>address>>available>>pending>>phase>>code>>detail>>bound)
            std::cout << run(enabled,address,available,pending,phase,code,detail,bound) << '\n';
        return;
    }
    CHECK(run(1,11,1,3,1,2003,2,1)=="0 1 1 1 0 0 2003 2 11 4 3");
    CHECK(run(1,11,0,0,1,2003,2,1)=="0 1 1 1 0 1 2000 0 0 1 0");
    CHECK(run(1,0xfea9,1,0,1,2002,0,1)=="0 1 1 1 0 1 2000 0 65193 1 0");
    CHECK(run(0,0,0,0,1,2003,2,1)=="1 1 1 0 0 0 0 0 0 1 0");
    CHECK(run(1,11,1,0,2,0,0,0)=="0 1 1 1 0 0 0 0 11 1 0");
}
struct PollCase {
    uint32_t enabled=1,blocked=0,started=1,code=0,detail=0,latched=0;
    Net::ServiceReply boot{},live{};
    std::string run() const {
        std::array<uint32_t,168> image{};
        auto *p=reinterpret_cast<uint8_t *>(image.data());
        p[1]=uint8_t(enabled);
        p[3]=uint8_t(blocked);
        image[4]=code;
        image[5]=detail;
        image[167]=latched;
        unsigned bootCalls=0,liveCalls=0;
        Net::pollService({p,sizeof(image)}, {bool(started),[&](unsigned ordinal) {
            if (ordinal==11) {
                CHECK(!bootCalls && !liveCalls);
                ++bootCalls;
                return boot;
            }
            CHECK(ordinal==12 && bootCalls==1 && !liveCalls);
            ++liveCalls;
            return live;
        }});
        std::ostringstream out;
        out << image[1] << ' ' << image[3] << ' ' << image[4] << ' ' << image[5]
            << ' ' << image[167] << ' ' << bootCalls << ' ' << liveCalls;
        return out.str();
    }
};
void servicePolls(bool batch) {
    PollCase row;
    if (batch) {
        while (std::cin>>row.enabled>>row.blocked>>row.started>>row.code>>row.detail>>row.latched>>
                row.boot.phase>>row.boot.code>>row.boot.detail>>row.live.phase>>row.live.code>>row.live.detail)
            std::cout << row.run() << '\n';
        return;
    }
    row.boot={1,2003,11};
    row.live={1,0,0};
    CHECK(row.run()=="2 0 2003 11 0 1 1");
    row.live={2,2005,9};
    CHECK(row.run()=="3 0 2005 9 0 1 1");
    row.boot.code=2012;
    CHECK(row.run()=="6 7 2012 11 0 1 0");
    row.boot.phase=0;
    row.live={3,0,0};
    CHECK(row.run()=="0 0 0 0 1 1 1");
    row.live={0,2012,0};
    CHECK(row.run()=="6 7 0 0 0 1 1");
    row.started=0;
    CHECK(row.run()=="1 0 0 0 0 0 0");
    row.blocked=1;
    CHECK(row.run()=="3 0 0 0 0 0 0");
    row.enabled=0;
    CHECK(row.run()=="5 0 0 0 0 0 0");
}
void controls() {
    AvsInterfaceTable table;
    table.count = 2;
    for (size_t row = 0; row < 2; ++row)
        for (size_t j = 0; j < 28; ++j)
            table.records[row][j] = uint8_t(row * 28 + j);
    const unsigned widths[] = {4, 6, 4, 4, 4, 4, 1, 28};
    const unsigned offsets[] = {8, 2, 12, 16, 20, 24, 1, 0};
    for (unsigned i = 0; i < 8; ++i) {
        std::array<uint8_t, 56> out{};
        out.fill(0xff);
        CHECK(table.read(i, {out.data(), 2 * widths[i] - 1}) < 0 && out[0] == 0xff);
        CHECK(table.read(i, {out.data(), out.size()}) == int32_t(2 * widths[i]));
        for (unsigned j = 0; j < 2 * widths[i]; ++j)
            CHECK(out[j] == offsets[i] + j % widths[i] + 28 * (j / widths[i]));
    }
    CHECK(table.read(0, {}) < 0);
    Fixture f(3, 0);
    Net bad;
    bool rejected = false;
    try {
        bad.start(f.inputs());
    } catch (const Error &) {
        rejected = true;
    }
    CHECK(rejected && f.owned.empty());
    for (unsigned i = 0; i <= unsigned(Net::Part::forwarding); ++i) {
        Fixture test(1, 0);
        Net net;
        bool stopped = false;
        try {
            net.start(test.inputs(), [&](auto part) {
                if (unsigned(part) == i)
                    throw Error("interrupted");
            });
        } catch (const Error &e) {
            stopped = std::string(e.what()) == "interrupted";
        }
        CHECK(stopped && !net.state().allocations && test.owned.empty());
    }
}
} // namespace
int main(int argc, char **argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--rpc-batch") {
            gameModules(true);
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--init-batch") {
            serviceInit(true);
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--poll-batch") {
            servicePolls(true);
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--offline") {
            offline(true);
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--music-polls") {
            musicPolls(true);
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--music-session") {
            musicSessions(true);
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--selectors") {
            unsigned n, selector, cap;
            while (std::cin >> n >> selector >> cap) {
                AvsInterfaceTable table;
                table.count = n;
                for (unsigned i = 0; i < n; ++i)
                    for (unsigned j = 0; j < 28; ++j)
                        table.records.at(i)[j] = uint8_t(28 * i + j + 1);
                Bytes output(112, 0x5a);
                CHECK(cap <= output.size());
                std::ostringstream out;
                out << table.read(selector, {output.data(), cap});
                sparse(out, output);
                std::cout << out.str() << '\n';
            }
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--batch") {
            unsigned n, mode, mask, fail, miss;
            while (std::cin >> n >> mode >> mask >> fail >> miss)
                std::cout << run(n, mode, mask, int(fail), miss) << '\n';
            return 0;
        }
        Net::Auxiliary aux;
        aux.image.fill(0xcd);
        for (auto &queue : aux.pending) queue.emplace_back(3, 0xaa);
        aux.reset();
        for (const auto &queue : aux.pending) CHECK(queue.empty());
        auto expected = aux.image;
        expected.fill(0);
        for (unsigned offset : {98, 99, 125, 139, 186, 187}) expected[offset] = 0xcd;
        expected[0] = expected[48] = expected[29] = expected[77] = 1;
        expected[5] = 0x32;
        expected[52] = 0x60;
        expected[53] = 0x31;
        expected[6] = expected[54] = 0x08;
        expected[7] = expected[55] = 0x10;
        CHECK(aux.image == expected);
        aux.reset();
        CHECK(aux.image == expected);
        musicSessions(false);
        musicPolls(false);
        for (int fail = 0; fail <= 8; ++fail)
            for (unsigned n = 0; n < 3; ++n)
                run(n, 0, 7, fail, 0);
        for (unsigned m = 0; m < 5; ++m)
            for (unsigned flags = 0; flags < 8; ++flags)
                run(2, m, flags, 0, 0);
        gameModules(false);
        serviceInit(false);
        servicePolls(false);
        controls();
        offline();
        local();
        std::cout << "PASS game network: receive queues, dispatch tables, real loopback pair, "
                     "interface rejection and teardown\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
