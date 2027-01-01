#include "rb/OriginalTestNetworkCheck.hpp"
#include "rb/Assets.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace rb {
namespace {
constexpr uint32_t watch = 0x100d4cb0, retire = 0x100d4990;
constexpr uint32_t white = 0xffffffff, red = 0xffff0000, green = 0xff00ff00;
constexpr size_t fieldBytes = 32;
uint32_t word(const uint8_t *p) {
    uint32_t n;
    std::memcpy(&n,p,sizeof(n));
    return n;
}
void put(uint8_t *p,uint32_t n) { std::memcpy(p,&n,4); }
void copy(char *field, const std::string &s) {
    const size_t n = std::min(fieldBytes-1,s.size());
    std::memcpy(field,s.data(),n);
    field[n] = 0;
}
} // namespace

OriginalTestNetworkCheckContent OriginalTestNetworkCheck::read(const Bytes &module) {
    OriginalTestNetworkCheckContent out;
    auto text = [&](uint32_t va) {
        if (va < 0x10000000) throw Error("Invalid NETWORK CHECK text address");
        return cstring(module,gameTableOffset(module,va-0x10000000,64),64);
    };
    out.title = text(0x102549a0);
    out.subtitle = text(0x102549b0);
    out.participation = text(0x102549c0);
    out.states = {text(0x10254a00),text(0x102549dc),text(0x102549e4),text(0x102549f4)};
    out.links = {text(0x10254968),text(0x10254970),text(0x1025497c)};
    out.noMac = text(0x10254954);
    out.noNtp = text(0x10254930);
    for (unsigned i=0; i<4; ++i) out.headings[i] = text(0x10254a10+8*i);
    Reader help(module,gameTableOffset(module,0x367168,12));
    for (auto &line : out.help) line = text(help.u32());
    if (help.u32() || out.title.empty() || out.subtitle.empty() || out.participation.empty())
        throw Error("Invalid NETWORK CHECK labels");
    Reader entries(module,gameTableOffset(module,0x367188,4*out.rows.size()));
    for (auto &line : out.rows) line = text(entries.u32());
    return out;
}

OriginalTestNetworkCheck::OriginalTestNetworkCheck(const OriginalTestNetworkCheckContent &text,
                                                   Services &services)
    : content_(text), services_(services) {}

void OriginalTestNetworkCheck::initialize(uint8_t *scene, uint8_t *callback) {
    if (!scene || !callback || scene_) throw Error("Invalid NETWORK CHECK owner");
    scene_ = scene;
    callback_ = callback;
    // 100D49A0 and 100D5530. The two links are owned by the dispatcher.
    std::memset(scene_+128,0,544-128);
    put(scene_+52,0);
    put(scene_+72,0x102549a0);
    put(scene_+76,0x102549b0);
    put(scene_+84,0x10367168);
    std::memset(callback_+8,0,60);
    put(callback_+8,watch);
    callback_[49] = 1;
    contact_.reset();
    totals_ = {};
    animated_ = arrow_ = 0;
    sampled_ = services_.seconds ? services_.seconds() : 0;
    previous_ = services_.peers ? services_.peers() : Peers{};
    if (services_.refresh) services_.refresh();
}

void OriginalTestNetworkCheck::samplePeers() {
    // 100A0C80 / 100A0B80 require all three handles, in router, center,
    // server order. A changed second consumes one snapshot, even on a jump.
    for (const auto &peer : previous_) if (!peer) return;
    const auto now = services_.seconds ? services_.seconds() : 0;
    if (animated_ != now) {
        animated_ = now;
        arrow_ = (arrow_+1)%3;
    }
    if (sampled_ == now) return;
    sampled_ = now;
    const auto peers = services_.peers();
    for (unsigned i=0; i<peers.size(); ++i) {
        if (!peers[i]) {
            previous_ = {};
            totals_ = {};
            return;
        }
        auto &total = totals_[i];
        total.status = peers[i]->status;
        total.sent += peers[i]->sent - previous_[i]->sent;
        total.received += peers[i]->received - previous_[i]->received;
    }
    previous_ = peers;
}

void OriginalTestNetworkCheck::updateFields() {
    const auto adapter = services_.adapter ? services_.adapter() : Adapter{};
    const auto field = [&](size_t offset) { return reinterpret_cast<char *>(scene_+offset); };
    constexpr unsigned offsets[] = {128,160,192,320,256,288};
    for (unsigned i=0; i<adapter.addresses.size(); ++i) {
        const auto ip = adapter.addresses[i];
        std::snprintf(field(offsets[i]),fieldBytes,"%u.%u.%u.%u",ip&255,(ip>>8)&255,
                      (ip>>16)&255,ip>>24);
    }
    copy(field(224),adapter.domain);
    copy(field(384),content_.noNtp);
    if (adapter.mac) {
        const auto &m = *adapter.mac;
        std::snprintf(field(352),fieldBytes,"%02X:%02X:%02X:%02X:%02X:%02X",
                      unsigned(m[0]),unsigned(m[1]),unsigned(m[2]),unsigned(m[3]),
                      unsigned(m[4]),unsigned(m[5]));
    } else copy(field(352),content_.noMac);
    samplePeers();
    const bool traffic = std::any_of(totals_.begin(),totals_.end(),
                                     [](const Peer &p){return p.sent != 0;});
    copy(field(416),content_.links[!traffic ? 0 : totals_[2].status == 3 ? 1 : 2]);
    for (unsigned i=0; i<totals_.size(); ++i) {
        const auto &p = totals_[i];
        // 100A0A60 wraps the product to 32 bits. 100D4F90 sign-extends
        // the low percentage byte when passing it to the formatter.
        const int rate = p.sent ? int(int8_t((100u*p.received)/p.sent)) : 0;
        std::snprintf(field(448+fieldBytes*i),fieldBytes,"%d/%d(%d percent)",
                      int32_t(p.received),int32_t(p.sent),rate);
    }
}

OriginalTestDecision OriginalTestNetworkCheck::update(const OriginalCabinetInput::Frame &frame) {
    if (!scene_) throw Error("Inactive NETWORK CHECK update");
    put(scene_+52,word(scene_+52)+1);
    updateFields();
    // The terminating callback takes effect on the following tick, and
    // that tick still updates the fields and emits the final draw.
    const bool leave = word(callback_+32) == retire;
    if (leave) {
        put(callback_+16,watch);
        put(callback_+8,retire);
        put(callback_+32,0);
        put(callback_+52,0);
        put(callback_+56,0);
        callback_[48] = 0;
    } else {
        const bool service = (frame.testKeys(0).pressed & 0x20) != 0;
        if (!service) contact_ = frame.firstPanelPress();
        if (service || contact_) {
            put(callback_+32,retire);
            put(callback_+44,0);
            callback_[48] = 1;
        }
    }
    put(callback_+52,word(callback_+52)+1);
    put(callback_+56,word(callback_+56)+1);
    if (leave) return {OriginalTestAction::exit};
    return {};
}

void OriginalTestNetworkCheck::draw(OriginalProcesses::Draw &out) const {
    if (!scene_) throw Error("Inactive NETWORK CHECK draw");
    const auto label = [&](int x,int y,const std::string &text,uint32_t color=white,
                           bool centered=false,uint8_t style=2) {
        out.labels.push_back({x,y,color,text,centered,style});
    };
    label(384,16,content_.title,white,true);
    label(384,34,content_.subtitle,white,true);
    for (unsigned i=0;i<2;++i) label(384,1218+18*i,content_.help[i],white,true);
    for (unsigned i=0;i<4;++i) label(271+71*i,72,content_.headings[i],white,true,7);
    for (unsigned i=0;i<3;++i) {
        std::string bar = "---";
        const bool connected = totals_[i].status == 3;
        if (connected) bar[arrow_] = '>';
        label(306+71*i,72,bar,connected ? green : red,true,7);
    }
    // 100D5320 iterates seventeen rows including all four blank separators.
    constexpr unsigned offsets[] = {0,0,416,448,480,512,0,128,160,192,224,256,288,0,320,384,352};
    for (unsigned i=0;i<content_.rows.size();++i) {
        const auto y = 70+18*i;
        label(70,y,content_.rows[i]);
        if (offsets[i]) label(460,y,reinterpret_cast<const char *>(scene_+offsets[i]));
    }
    if (services_.regionSetting != 3) {
        const auto value = services_.participation ? services_.participation() : -1;
        const auto index = value>=1 && value<=3 ? value : 0;
        label(70,376,content_.participation);
        label(460,376,content_.states[index],index == 3 ? green : red);
    }
}

void OriginalTestNetworkCheck::exit() {
    scene_ = callback_ = nullptr;
    previous_ = {};
    totals_ = {};
    contact_.reset();
}
} // namespace rb
