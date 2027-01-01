#include "rb/OriginalTestNetworkCheck.hpp"
#include "rb/Assets.hpp"
#include <iostream>
#include <cstring>

namespace {
using namespace rb;
using Page = OriginalTestNetworkCheck;
#define CHECK(x) do { if (!(x)) throw Error("NETWORK CHECK at " + std::to_string(__LINE__)); } while (false)
uint32_t word(const uint8_t *p) {
    uint32_t n;
    std::memcpy(&n,p,4);
    return n;
}
struct Rig {
    Page::Services services;
    OriginalTestNetworkCheckContent content;
    std::array<uint8_t,Page::sceneSize> scene{};
    std::array<uint8_t,Page::callbackSize> callback{};
    Page page{content,services};
    unsigned present = 0, now = 0, refreshes = 0, reads = 0;
    int participation = -1;
    Page::Adapter adapter;
    std::array<Page::Peer,3> input{};
    Rig() {
        services.adapter = [&] { return adapter; };
        services.participation = [&] { return participation; };
        services.seconds = [&] { return now; };
        services.refresh = [&] { ++refreshes; };
        services.peers = [&] {
            Page::Peers out;
            ++reads;
            for (unsigned i=0;i<3;++i) if (present & (1u<<i)) out[i]=input[i];
            return out;
        };
    }
    void reset() {
        page.exit();
        scene.fill(0); callback.fill(0);
        page.initialize(scene.data(),callback.data());
    }
    bool step(unsigned service=0,unsigned touch=0) {
        OriginalCabinetInput::Frame frame{};
        if (service) frame.cabinet.pressed = 0x8000;
        if (touch) frame.contacts[14]={14,true,touch!=2,touch==3};
        return page.update(frame).action == OriginalTestAction::exit;
    }
    OriginalProcesses::Draw draw() {
        OriginalProcesses::Draw out;
        page.draw(out);
        CHECK(out.sprites.empty());
        return out;
    }
    void emit(bool pop) {
        std::cout << pop << ' ' << word(callback.data()+8) << ' ' << word(callback.data()+32)
                  << ' ' << word(scene.data()+52) << ' ' << word(callback.data()+52)
                  << ' ' << word(callback.data()+56) << ' ';
        const auto byte = [](uint8_t b) {
            const char *hex="0123456789abcdef";
            std::cout << hex[b>>4] << hex[b&15];
        };
        const auto number = [&](uint32_t n) { for (int i=0; i<4; ++i) byte(uint8_t(n>>(8*i))); };
        for (const auto &l : draw().labels) {
            number(l.x); number(l.y); number(l.color); number(l.centered); number(l.style);
            for (auto c : l.text) byte(uint8_t(c));
            byte(0);
        }
        std::cout << '\n';
    }
    void peers() {
        for (auto &p : input) CHECK(std::cin >> p.status >> p.sent >> p.received);
    }
};
void batch(const Bytes &module) {
    Rig r;
    r.content = Page::read(module);
    std::string op;
    while (std::cin >> op) {
        if (op == "reset") {
            CHECK(std::cin >> r.services.regionSetting >> r.now >> r.present);
            r.peers();
            r.reset();
        } else {
            unsigned service,touch;
            CHECK(op=="step" && std::cin >> r.now >> r.participation >> service >> touch);
            r.peers();
            for (auto &address : r.adapter.addresses) CHECK(std::cin >> address);
            std::string mac,domain;
            CHECK(std::cin >> mac >> domain);
            r.adapter.mac.reset();
            if (mac!="-") {
                CHECK(mac.size()==12);
                auto &bytes = r.adapter.mac.emplace();
                for (unsigned i=0;i<6;++i)
                    bytes[i] = uint8_t(std::stoul(mac.substr(2*i,2),nullptr,16));
            }
            r.adapter.domain = domain == "-" ? "" : domain;
            r.emit(r.step(service,touch));
        }
    }
}
void check() {
    Rig r;
    r.content.links = {"unknown","up","down"};
    r.content.states = {"-","disabled","unavailable","available"};
    r.content.noMac = "hidden";
    r.present = 7;
    r.input.fill({3,100,50});
    r.reset();
    CHECK(r.reads==1 && r.refreshes==1 && !r.step());
    auto frame = r.draw();
    CHECK(frame.labels.size()==43 && frame.labels[14].text=="unknown");
    CHECK(frame.labels.back().text=="-" && frame.labels[40].text=="hidden");
    r.participation=2;
    r.now=10;
    r.input[2]={3,104,53};
    CHECK(!r.step());
    frame=r.draw();
    CHECK(frame.labels[14].text=="up" && frame.labels[20].text=="3/4(75 percent)");
    CHECK(frame.labels.back().text=="unavailable" && r.reads==2);
    r.input[2].status=1;
    CHECK(!r.step(0,3) && !r.step(0,2) && r.reads==2 && !r.page.exitContact());
    ++r.now;
    CHECK(!r.step(0,1) && r.page.exitContact()==14u && r.draw().labels[14].text=="down");
    CHECK(r.step());
    r.present=6;
    r.services.regionSetting=3;
    r.participation=3;
    r.reset();
    CHECK(!r.step(1,1) && !r.page.exitContact() && r.draw().labels.size()==41);
    CHECK(r.step() && r.refreshes==2);
    r.page.exit();
}
} // namespace
int main(int argc,char **argv) {
    try {
        if (argc==3 && std::string(argv[1])=="--batch") {
            batch(rb::readFile(argv[2]));
            return 0;
        }
        CHECK(argc==1);
        check();
        std::cout << "PASS NETWORK CHECK counters, participation, contact and deferred return\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
