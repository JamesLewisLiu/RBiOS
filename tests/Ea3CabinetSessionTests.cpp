#include "rb/Ea3CabinetSession.hpp"
#include <iostream>

namespace {
using namespace rb;
using Session = Ea3CabinetSession;
using Method = Session::Method;
#define CHECK(condition) do { if (!(condition)) throw Error("Cabinet session check "+std::to_string(__LINE__)); } while (false)

void routes() {
    const std::string base="https://host.invalid:8443/start/";
    Ea3ServiceList::Endpoint ep{"https","/ea3/+","",123u,8443,"HOST.invalid"};
    CHECK(Session::target(base,ep,Method::tracker)=="https://host.invalid:8443/ea3/pcbtracker");
    CHECK(Session::target(base,ep,Method::message)=="https://host.invalid:8443/ea3/message");
    ep.path="/one/?a=1&b=2";
    CHECK(Session::target(base,ep,Method::tracker)=="https://host.invalid:8443/one/?a=1&b=2");
    for (const auto &path:{"","not-an-absolute-path","//foreign.invalid","/../other","/a/./b",
                          "/x#abc","/x\\b","/x%2f","/a b","/bad\r\nHeader"}) {
        ep.path=path;
        CHECK(!Session::target(base,ep,Method::tracker));
    }
    ep.path="/"+std::string(165,'a')+"+";
    CHECK(!Session::target(base,ep,Method::tracker));
    ep.path="/core/";
    ep.port=80;
    CHECK(!Session::target(base,ep,Method::tracker));
    ep.port=8443;
    ep.protocol="http";
    CHECK(!Session::target(base,ep,Method::tracker));
    ep.protocol="https";
    ep.host="host.invalid.example";
    CHECK(!Session::target(base,ep,Method::message));
    ep.host="host.invalid";
    ep.address=0;
    CHECK(!Session::target(base,ep,Method::message));
}

struct NoPost final : NetworkTransport {
    int calls=0;
    NetworkResponse send(const NetworkRequest &,const std::atomic_bool &) override {
        ++calls;
        throw Error("Unexpected submission");
    }
};
void responses() {
    auto transport=std::make_shared<NoPost>();
    bool rejected=false;
    try { Session::authorize("https://host.invalid/",{},transport); }
    catch (const Error &) { rejected=true; }
    CHECK(rejected && !transport->calls);
    using Clock=std::chrono::steady_clock;
    Session::Call call{Method::tracker,"https://host.invalid/",{}, {},false,false,
                       Clock::now()+std::chrono::seconds(1)};
    std::atomic_bool cancelled{false};
    NetworkResponse response;
    unsigned calls=0;
    const Session::Sender fixture=[&](const Session::Call &,const std::atomic_bool &) {
        ++calls;
        return response;
    };
    const auto fetch=[&] { return Session::exchange(fixture,call,{},cancelled); };
    CHECK(!Session::exchange({},call,{},cancelled).attempted);
    cancelled=true;
    CHECK(!fetch().attempted && !calls);
    cancelled=false;
    for (auto code : {201,301,401,403,500,503}) {
        response.status=code;
        const auto r=fetch();
        CHECK(r.fields.result==-11 && r.fields.transport==2000u+unsigned(code));
    }
    response.status=200;
    CHECK(fetch().fields.result==-16);
    response.body.resize(262145,0xa0);
    CHECK(fetch().fields.result==-16);
    PropertyDocument doc;
    doc.root.name="response";
    auto &entry=doc.root.children.emplace_back();
    entry.name="pcbtracker";
    entry.attributes["status"]={'1','2','8',0};
    response.body=doc.encode();
    const auto denied=fetch();
    CHECK(denied.fields.result==-18 && denied.fields.status==128);
    entry.attributes.clear();
    entry.attributes["expire"]={'4','2',0};
    response.body=doc.encode();
    auto reply=fetch();
    CHECK(reply.fields.result==0 && reply.fields.lifetime==42);
    call.method=Method::message;
    CHECK(fetch().fields.result==-10);
    call.deadline=Clock::now();
    CHECK(!fetch().attempted);
}
} // namespace
int main() {
    try {
        routes();
        responses();
        std::cout<<"PASS cabinet origin checks, expired requests, HTTP and EA3 replies\n";
    } catch (const std::exception &e) {
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}
