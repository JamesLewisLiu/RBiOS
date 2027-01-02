#include "rb/Ea3TrackerEvents.hpp"
#include "rb/Ea3Response.hpp"
#include <algorithm>
#include <cstring>

namespace rb {
namespace {
template <class T> T value(const uint8_t *p) {
    T n;
    std::memcpy(&n,p,sizeof(T));
    return n;
}
template <class T> void put(uint8_t *p,T n) { std::memcpy(p,&n,sizeof(T)); }
constexpr auto kind = Ea3StateMachine::Kind::tracker;

// 10029A00 uses a 16-byte AVS attribute buffer and ordinal 233 with base 10.
// The x86 accumulator wraps at 32 bits and stops at the first non-digit.
uint32_t trackerWord(const Property &method,const char *name) {
    const auto it = method.attributes.find(name);
    if (it==method.attributes.end()) return 0;
    auto text = ea3response::attribute(it->second);
    if (text.find('\0')!=text.npos) throw Error("Invalid tracker attribute");
    if (text.size()>=16) return 0;
    while (!text.empty() && (text.front()==' ' || (text.front()>='\t' && text.front()<='\r')))
        text.remove_prefix(1);
    const bool negative = !text.empty() && text.front()=='-';
    if (negative || (!text.empty() && text.front()=='+')) text.remove_prefix(1);
    uint32_t number = 0;
    for (const char c : text) {
        if (c<'0' || c>'9') break;
        number = number*10u+uint32_t(c-'0');
    }
    return negative ? 0u-number : number;
}
} // namespace

Ea3TrackerEvents::Ea3TrackerEvents(AvsArenaSpan primary,AvsArenaSpan tracker) {
    if (!primary.data || primary.size<156 || !tracker.data ||
        tracker.size<Ea3StateMachine::layout(kind).recordBytes)
        throw Error("Missing primary tracker storage");
    mask_ = primary.data+112;
    tracker_ = tracker.data;
}

bool Ea3TrackerEvents::agreement() const { return value<uint32_t>(tracker_+312)==1; }
bool Ea3TrackerEvents::eacoin() const { return value<uint32_t>(tracker_+316)!=0; }

int32_t Ea3TrackerEvents::admit(int32_t submission) {
    // 1002A990 disables the other tracker events only after actual admission.
    if (submission < 0 || phase_ != Phase::idle) return -1;
    // 10029C10 clears the four response words on every submission.
    std::memset(tracker_+208,0,16);
    phase_ = Phase::submitted;
    put(mask_,value<uint32_t>(mask_) & ~pendingMask);
    return 0;
}

uint32_t Ea3TrackerEvents::receiveReply(const Reply &reply,const Property *response) {
    // 1002B050 copies five callback words relative to the +184 request block.
    // The caller signals the completion bit after the entire snapshot is stored.
    if (phase_ != Phase::submitted || reply.result > 0)
        throw Error("Unexpected tracker callback");
    if (reply.result==0) {
        const auto *method = response ? ea3response::method(*response,"pcbtracker") : nullptr;
        if (!method || ea3response::inspect(*response,"pcbtracker").result!=0)
            throw Error("Missing or rejected tracker response");
        const uint32_t words[] = {trackerWord(*method,"time"), trackerWord(*method,"limit"),
                                  trackerWord(*method,"ecenable"), trackerWord(*method,"eclimit")};
        std::memcpy(tracker_+208,words,sizeof(words));
    }
    put(tracker_+224,reply.result);
    put(tracker_+228,reply.transport);
    put(tracker_+232,reply.status);
    put(tracker_+236,reply.auxiliary);
    put(tracker_+240,reply.lifetime);
    phase_ = Phase::received;
    return responseBit;
}

void Ea3TrackerEvents::removeRetry(Ea3EventLoop::Timers &timers) {
    if (!value<uint32_t>(tracker_+264)) return;
    put(tracker_+264,0u);
    timers.cancel(kind);
}
void Ea3TrackerEvents::removeTimeout(Ea3EventLoop::Timers &timers) {
    if (!value<uint32_t>(tracker_+288)) return;
    put(tracker_+288,0u);
    timers.cancel(kind,Ea3EventLoop::Timers::Slot::trackerTimeout);
}
void Ea3TrackerEvents::expired(uint32_t bits) {
    if (bits & retryBit) put(tracker_+264,0u);
    if (bits & timeoutBit) put(tracker_+288,0u);
}
void Ea3TrackerEvents::timeout(Ea3EventLoop::Timers &timers) {
    // 1002AE60 retires both embedded nodes without changing the event mask.
    phase_ = Phase::idle;
    removeRetry(timers);
    removeTimeout(timers);
    put(tracker_+40,6000u);
}

void Ea3TrackerEvents::scheduleRetry(uint64_t deadline,Ea3EventLoop::Timers &timers) {
    put(tracker_+248,deadline);
    put(tracker_+264,retryBit);
    timers.arm(kind,deadline,retryBit);
}

void Ea3TrackerEvents::rescheduleWindow(uint64_t now,Ea3EventLoop::Timers &timers) {
    // 1002AE90 uses wrapping seconds for the window, then widens to milliseconds.
    const auto last = value<uint32_t>(tracker_+328);
    const auto start = value<uint32_t>(tracker_+332);
    if (last+60u >= start) return;
    const auto seconds = uint32_t(now/1000);
    uint32_t interval = 900, next = seconds;
    if (seconds < start) {
        const auto end = value<uint32_t>(tracker_+336);
        interval = std::max(900u,(end-start)/2);
        next = start+seconds%interval;
    }
    put(tracker_+176,uint64_t(next+interval)*1000);
    removeRetry(timers);
    scheduleRetry(uint64_t(next)*1000,timers);
}

void Ea3TrackerEvents::updateClocks(uint64_t now,Ea3EventLoop::Timers &timers) {
    // 1002ABC7 sign-extends the lifetime before multiplying it by 1000.
    const auto lifetime = value<int32_t>(tracker_+240);
    const auto duration = int64_t(lifetime ? lifetime : 259200)*1000;
    put(tracker_+176,now+uint64_t(duration));
    put(tracker_+312,0u);
    const auto seconds = uint32_t(now/1000);
    const auto timeoutSeconds = value<uint32_t>(tracker_+212);
    put(tracker_+300,value<uint32_t>(tracker_+208));
    put(tracker_+304,timeoutSeconds ? seconds+timeoutSeconds : 0u);
    // A zero duration clears +304 but does not unlink an earlier timeout.
    if (timeoutSeconds) {
        removeTimeout(timers);
        const auto deadline = uint64_t(seconds+timeoutSeconds)*1000;
        put(tracker_+272,deadline);
        put(tracker_+288,timeoutBit);
        timers.arm(kind,deadline,timeoutBit,Ea3EventLoop::Timers::Slot::trackerTimeout);
    }
    const auto secondary = value<uint32_t>(tracker_+220);
    put(tracker_+320,value<uint32_t>(tracker_+216));
    put(tracker_+324,secondary ? seconds+secondary : 0u);
    tracker_[308] = 0;
    put(tracker_+328,seconds);
}

int32_t Ea3TrackerEvents::processReply(bool initial,uint64_t now,Ea3EventLoop::Timers &timers) {
    // 1002AA00 and 1002AE40 call 1002AA20 with distinct initial/renewal modes.
    // A zero-filled machine, a late completion or a duplicate event cannot
    // count as a successful response.
    if (phase_ != Phase::received) throw Error("Missing tracker callback");
    phase_ = Phase::idle;
    const auto result = value<int32_t>(tracker_+224);
    removeRetry(timers);
    const auto status = value<uint32_t>(tracker_+232);
    const bool service = result == -18;
    if (service && status != 128) put(tracker_+312,0u);
    const auto reject = [&](uint32_t detail) {
        put(tracker_+40,detail);
        put(mask_,value<uint32_t>(mask_) | pendingMask);
        return -1;
    };
    if (result == 0) {
        updateClocks(now,timers);
    } else if (initial) {
        if (service) return reject(status);
        if (result == -11) return reject(value<uint32_t>(tracker_+228));
        return reject(900u-uint32_t(result));
    }
    if (service) {
        switch (status) {
        case 100: case 101: case 121: case 127:
        case 133: case 134: case 135: case 136: case 137:
            return reject(status);
        case 128: tracker_[308]=1; break;
        }
    }
    const auto expires = value<uint64_t>(tracker_+176);
    if (result != 0 && expires <= now) return reject(5000);
    constexpr uint64_t minimum = 180000;
    const auto remaining = expires > now ? expires-now : 0;
    const auto delay = service && status == 128 ? minimum : std::max(minimum,remaining/2);
    scheduleRetry(now+delay,timers);
    put(mask_,value<uint32_t>(mask_) | pendingMask);
    return 0;
}

int32_t Ea3TrackerEvents::action(char key,int32_t submission,uint32_t option3,uint64_t now,
                                 Ea3EventLoop::Timers &timers) {
    switch (key) {
    case 'a': case 'j': return admit(submission);
    case 'b': case 'e': case 'h': return int32_t(option3); // 1002A9F0 -> 100098C4
    case 'd': case 'k': return processReply(key=='d',now,timers);
    case 'g': removeRetry(timers); return 0;
    case 'L': timeout(timers); return 0;
    case 'M': rescheduleWindow(now,timers); return 0;
    default: throw Error("Unsupported tracker action");
    }
}
} // namespace rb
