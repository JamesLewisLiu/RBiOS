#include "rb/Ea3TrackerEvents.hpp"
#include "PropertyWire.hpp"
#include <cstring>
#include <iostream>

namespace {
using namespace rb;
using Kind = Ea3StateMachine::Kind;
using Timers = Ea3EventLoop::Timers;
using Tracker = Ea3TrackerEvents;
#define CHECK(x) do { if (!(x)) throw Error("Tracker test " + std::to_string(__LINE__)); } while (false)
template <class T> void store(uint8_t *p,T n) { std::memcpy(p,&n,sizeof(T)); }
template <class T=uint32_t> T load(const uint8_t *p) {
    T n;
    std::memcpy(&n,p,sizeof(T));
    return n;
}
struct Rig {
    std::array<uint8_t,156> primary{};
    std::array<uint8_t,344> record{};
    Ea3StateMachine engine{Kind::tracker,{record.data(),record.size()}};
    Tracker tracker{{primary.data(),primary.size()},{record.data(),record.size()}};
    Timers timers;
    void seed(unsigned row,uint32_t mask,uint64_t now,uint64_t expiry,uint32_t armed,uint32_t ready) {
        CHECK(row<=2);
        engine.update(row,0,0,row==2 ? 0 : 32,63);
        store(primary.data()+112,mask);
        store(record.data()+36,2u);
        store(record.data()+176,expiry);
        store(record.data()+312,ready);
        if (armed & Tracker::retryBit) {
            store(record.data()+248,now+300000);
            store(record.data()+264,Tracker::retryBit);
            timers.arm(Kind::tracker,now+300000,Tracker::retryBit);
        }
        if (armed & Tracker::timeoutBit) {
            store(record.data()+272,now+180000);
            store(record.data()+288,Tracker::timeoutBit);
            timers.arm(Kind::tracker,now+180000,Tracker::timeoutBit,Timers::Slot::trackerTimeout);
        }
    }
    uint32_t at(size_t offset) const { return load(record.data()+offset); }
    uint32_t mask() const { return load(primary.data()+112); }
    void verifyTimers() const {
        auto q = timers;
        uint32_t live = 0;
        while (const auto timer = q.first()) {
            CHECK(!(live & timer->events));
            live |= timer->events;
            const auto offset = timer->slot == Timers::Slot::primary ? 248 : 272;
            CHECK(timer->deadline == load<uint64_t>(record.data()+offset));
            CHECK(timer->events == at(offset+16));
            q.expire(UINT32_MAX);
        }
        CHECK(live == (at(264) | at(288)));
    }
};
constexpr const char *names[] = {"time","limit","ecenable","eclimit"};
using Attributes = std::vector<std::pair<std::string,Bytes>>;
PropertyDocument response(const Attributes &attrs) {
    AvsXmlPropertyBuilder xml(0x80,false);
    xml.begin("response",{});
    xml.begin("pcbtracker",attrs);
    xml.end("pcbtracker");
    xml.end("response");
    return xml.finish();
}
Bytes number(uint32_t value) {
    const auto text = std::to_string(value);
    return Bytes(text.begin(),text.end());
}
void batch() {
    char op;
    while (std::cin >> op) {
        Rig s;
        if (op == 'E') {
            unsigned row,bit;
            uint32_t mask,option,armed,ready;
            int32_t submission;
            uint64_t now,expiry;
            Tracker::Reply f{};
            CHECK(std::cin >> row >> bit >> mask >> submission >> option >> now >> expiry >>
                  armed >> ready >> f.result >> f.transport >> f.status);
            s.seed(row,mask,now,expiry,armed,ready);
            if (bit == 9) {
                CHECK(s.tracker.admit(0)==0);
                CHECK(s.tracker.receiveReply(f)==Tracker::responseBit);
            }
            std::array<int32_t,2> calls{};
            unsigned count=0;
            const auto step = s.engine.dispatch(bit-6,[&](Kind kind,char key) {
                CHECK(kind == Kind::tracker && count < calls.size());
                const auto code=s.tracker.action(key,submission,option,now,s.timers);
                calls[count++]=code;
                return Ea3StateMachine::ActionResult{code};
            });
            const bool notify=step.notify && *step.notify>0;
            if (notify) store(s.record.data()+36,uint32_t(*step.notify));
            s.verifyTimers();
            std::cout << calls[0] << ' ' << calls[1] << ' ' << step.action << ' ' << s.engine.state()
                      << ' ' << s.at(36) << ' ' << s.at(40) << ' ' << s.mask() << ' '
                      << (notify ? 0x40000000u : 0) << ' ' << s.at(312) << ' '
                      << unsigned(s.record[308]) << ' ' << s.at(264) << ' ' << s.at(288) << ' '
                      << (s.at(264) ? load<uint64_t>(s.record.data()+248) : 0) << '\n';
        } else if (op=='P') {
            Attributes attrs;
            for (auto name : names) {
                std::string token;
                CHECK(std::cin >> token);
                if (token!="-") attrs.emplace_back(name,token=="_" ? Bytes{} : property_wire::unhex(token));
            }
            const auto xml=response(attrs);
            const auto binary=PropertyDocument::decode(xml.encode());
            Rig b;
            const auto accept=[](Rig &rig,const Property &root) {
                CHECK(!rig.tracker.admit(0));
                CHECK(rig.tracker.receiveReply({},&root)==Tracker::responseBit);
            };
            accept(s,xml.root);
            accept(b,binary.root);
            for (size_t i=208; i<=220; i+=4) {
                CHECK(s.at(i)==b.at(i));
                std::cout << s.at(i) << (i==220 ? '\n' : ' ');
            }
        } else if (op=='S' || op=='W') {
            uint32_t row=2,armed;
            uint64_t now;
            if (op=='S') CHECK(std::cin >> row);
            CHECK(std::cin >> now >> armed);
            s.seed(row,0xfc0,now,0,armed,1);
            s.record[308]=1;
            Tracker::Reply reply{};
            if (op=='S') CHECK(std::cin >> reply.lifetime);
            if (op=='S') {
                Attributes attrs;
                for (auto name : names) {
                    uint32_t word;
                    CHECK(std::cin >> word);
                    attrs.emplace_back(name,number(word));
                }
                const auto document=response(attrs);
                CHECK(s.tracker.admit(0)==0);
                CHECK(s.tracker.receiveReply(reply,&document.root)==Tracker::responseBit);
            } else {
                for (size_t i=328; i<=336; i+=4) {
                    uint32_t word;
                    CHECK(std::cin >> word);
                    store(s.record.data()+i,word);
                }
            }
            const auto step = s.engine.dispatch(op=='S' ? 3 : 5,[&](Kind kind,char key) {
                CHECK(kind==Kind::tracker);
                return Ea3StateMachine::ActionResult{s.tracker.action(key,-1,0,now,s.timers)};
            });
            const bool notify=step.notify && *step.notify>0;
            if (notify) store(s.record.data()+36,uint32_t(*step.notify));
            s.verifyTimers();
            const auto first=s.timers.first();
            std::cout << step.action << ' ' << step.after << ' ' << s.at(36) << ' ' << s.mask()
                      << ' ' << (notify ? 0x40000000u : 0) << ' ' << load<uint64_t>(s.record.data()+176)
                      << ' ' << s.at(264) << ' ' << load<uint64_t>(s.record.data()+248)
                      << ' ' << s.at(288) << ' ' << load<uint64_t>(s.record.data()+272)
                      << ' ' << (first ? first->events : 0) << ' ' << s.at(300) << ' ' << s.at(304)
                      << ' ' << unsigned(s.record[308]) << ' ' << s.at(312) << ' ' << s.at(320)
                      << ' ' << s.at(324) << ' ' << s.at(328) << '\n';
        } else if (op=='C') {
            Tracker::Reply f{};
            CHECK(std::cin >> f.result >> f.transport >> f.status >> f.auxiliary >> f.lifetime);
            CHECK(s.tracker.admit(0)==0);
            const auto signal=s.tracker.receiveReply(f);
            std::cout << int32_t(s.at(224)) << ' ' << s.at(228) << ' ' << s.at(232) << ' '
                      << s.at(236) << ' ' << s.at(240) << ' ' << signal << '\n';
        } else {
            uint32_t mask,bits;
            CHECK(op=='M');
            CHECK(std::cin >> mask >> bits);
            s.timers.arm(Kind::tracker,1000,bits);
            const auto due=s.timers.expire(mask);
            std::cout << due.ready << ' ' << due.deferred << '\n';
        }
    }
}
void clockSequence() {
    Rig s;
    s.seed(0,0xfc0,1999,0,0,1);
    const auto rejects=[](auto operation) {
        try { operation(); } catch (const Error &) { return true; }
        return false;
    };
    uint64_t now=1999;
    const auto dispatch=[&](unsigned column) {
        return s.engine.dispatch(column,[&](Kind kind,char key) {
            CHECK(kind==Kind::tracker);
            return Ea3StateMachine::ActionResult{s.tracker.action(key,0,1,now,s.timers)};
        });
    };
    const auto document=response({{"limit",number(180)}});
    const auto complete=[&] { return s.tracker.receiveReply({},&document.root); };
    CHECK(rejects(complete));
    CHECK(dispatch(0).action=='a' && s.mask()==0x240);
    CHECK(s.tracker.admit(0)<0);
    CHECK(rejects([&] { dispatch(3); }));
    CHECK(rejects([&] { s.tracker.receiveReply({1,0,0,0,0}); }));
    CHECK(!s.timers.first() && s.at(312)==1);
    CHECK(rejects([&] { s.tracker.receiveReply({}); }));
    const auto malformed=[&](Property root) {
        CHECK(rejects([&] { s.tracker.receiveReply({},&root); }));
        CHECK(!s.at(208) && !s.at(212) && !s.at(216) && !s.at(220));
    };
    auto invalid=document.root;
    invalid.name="call";
    malformed(invalid);
    invalid=document.root;
    invalid.children[0].name="services";
    malformed(invalid);
    invalid=document.root;
    invalid.children.push_back(document.root.children[0]);
    malformed(invalid);
    invalid=document.root;
    invalid.attributes["status"]={'1',0};
    malformed(invalid);
    malformed(response({{"status",number(128)}}).root);
    malformed(response({{"fault",number(23)}}).root);
    invalid=document.root;
    invalid.attributes["fault"]={'1',0};
    malformed(invalid);
    invalid=response({{"time",number(1)}}).root;
    invalid.children[0].attributes["eclimit"]={'1',0,'2',0};
    malformed(invalid);
    CHECK(complete()==Tracker::responseBit && rejects(complete));
    auto accepted=dispatch(3);
    CHECK(accepted.action=='d' && accepted.notify==3 && s.mask()==0xfc0);
    CHECK(!s.at(312) && s.at(328)==1 && s.at(304)==181);
    CHECK(load<uint64_t>(s.record.data()+176)==now+259200000);
    CHECK(load<uint64_t>(s.record.data()+248)==now+129600000);
    CHECK(s.timers.first()->events==Tracker::timeoutBit && s.timers.first()->deadline==181000);
    CHECK(rejects([&] { dispatch(3); }));
    s.verifyTimers();

    now=10000;
    CHECK(dispatch(2).action=='j' && s.mask()==0x240);
    CHECK(!s.at(212));
    const auto renewed=response({});
    CHECK(s.tracker.receiveReply({0,0,0,0,361},&renewed.root)==Tracker::responseBit);
    CHECK(dispatch(3).action=='k' && s.at(304)==0);
    CHECK(s.timers.first()->deadline==181000 && load<uint64_t>(s.record.data()+248)==190500);
    s.verifyTimers();
    now=181000;
    const auto due=s.timers.expire(s.mask());
    CHECK(due.ready==Tracker::timeoutBit);
    s.tracker.expired(due.ready);
    CHECK(dispatch(4).action=='L' && s.at(40)==6000);
    CHECK(!s.timers.first() && rejects(complete));
    s.verifyTimers();

    Rig w;
    w.seed(2,0xfc0,0,0,0,1);
    store(w.record.data()+328,100u);
    store(w.record.data()+332,160u);
    store(w.record.data()+336,2161u);
    CHECK(!w.tracker.action('M',0,1,130000,w.timers));
    CHECK(!w.timers.first());
    store(w.record.data()+332,161u);
    CHECK(!w.tracker.action('M',0,1,130000,w.timers));
    CHECK(w.timers.first()->deadline==291000);
    CHECK(load<uint64_t>(w.record.data()+176)==1291000);
    w.verifyTimers();
}
void test() {
    clockSequence();
    Rig s;
    s.seed(0,0xffffffffu,500,900000,0,1);
    CHECK(s.tracker.admit(-7)==-1 && s.mask()==0xffffffffu);
    CHECK(!s.tracker.admit(0) && s.mask()==0xfffff27fu);
    CHECK(s.tracker.receiveReply({-11,503,0,0,0})==0x200);
    CHECK(s.tracker.processReply(true,1000,s.timers)==-1);
    CHECK(s.mask()==0xffffffffu && s.at(40)==503);
    bool failed=false;
    try { s.tracker.receiveReply({0,0,0,0,0}); }
    catch (const Error &) { failed=true; }
    CHECK(failed && int32_t(s.at(224))==-11);
    for (uint32_t status : {100,101,121,127,133,134,135,136,137}) {
        Rig r;
        r.seed(2,0x240,1000,901000,0x500,1);
        CHECK(!r.tracker.admit(0));
        r.tracker.receiveReply({-18,0,status,0,0});
        CHECK(r.tracker.processReply(false,1000,r.timers)==-1);
        CHECK(r.at(40)==status && !r.at(312) && !r.at(264) && r.at(288)==0x400);
        r.verifyTimers();
    }
    Rig t;
    t.seed(2,0x240,1000,901000,0x500,1);
    CHECK(!t.tracker.admit(0));
    t.tracker.receiveReply({-18,0,128,0,0});
    CHECK(t.tracker.processReply(false,1000,t.timers)==0);
    CHECK(t.at(312)==1 && t.record[308]==1 && t.mask()==0xfc0);
    t.verifyTimers();
    CHECK(t.timers.first()->deadline==181000 && t.timers.first()->events==Tracker::retryBit);
    auto due=t.timers.expire(0x240);
    CHECK(!due.ready && due.deferred==Tracker::retryBit);
    t.tracker.expired(due.deferred);
    t.verifyTimers();
    t.tracker.timeout(t.timers);
    t.verifyTimers();
    CHECK(!t.timers.first() && t.at(40)==6000);
    Rig u;
    u.seed(2,0x240,1000,901000,0x500,1);
    CHECK(!u.tracker.admit(0));
    u.tracker.receiveReply({-11,503,0,0,0});
    CHECK(!u.tracker.processReply(false,1000,u.timers));
    CHECK(load<uint64_t>(u.record.data()+248)==451000);
    u.verifyTimers();
    CHECK(!u.tracker.admit(0));
    u.tracker.receiveReply({-11,503,0,0,0});
    CHECK(u.tracker.processReply(false,901000,u.timers)==-1 && u.at(40)==5000);
    u.verifyTimers();
}
} // namespace

int main(int argc,char **argv) {
    try {
        if (argc==2 && std::string(argv[1])=="--batch") { batch(); return 0; }
        CHECK(argc==1);
        test();
        std::cout << "PASS EA3 tracker masks, callback clocks, retries, cancellation and independent expiry\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
