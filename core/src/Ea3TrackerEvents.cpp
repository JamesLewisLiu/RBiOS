#include "rb/Ea3TrackerEvents.hpp"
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
} // namespace

Ea3TrackerEvents::Ea3TrackerEvents(AvsArenaSpan primary,AvsArenaSpan tracker) {
    if (!primary.data || primary.size<156 || !tracker.data ||
        tracker.size<Ea3StateMachine::layout(kind).recordBytes)
        throw Error("Missing primary tracker storage");
    mask_ = primary.data+112;
    tracker_ = tracker.data;
}

int32_t Ea3TrackerEvents::admit(int32_t submission) {
    // 1002A990 disables the other tracker events only after actual admission.
    if (submission < 0) return -1;
    put(mask_,value<uint32_t>(mask_) & ~pendingMask);
    return 0;
}

uint32_t Ea3TrackerEvents::receiveFailure(const Failure &reply) {
    // 1002B050 copies five callback words relative to the +184 request block.
    // The caller signals the completion bit after the entire snapshot is stored.
    if (reply.result >= 0) throw Error("Expected a tracker failure callback");
    put(tracker_+224,reply.result);
    put(tracker_+228,reply.transport);
    put(tracker_+232,reply.status);
    put(tracker_+236,reply.auxiliary);
    put(tracker_+240,reply.lifetime);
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
    removeRetry(timers);
    removeTimeout(timers);
    put(tracker_+40,6000u);
}

int32_t Ea3TrackerEvents::processFailure(bool initial,uint64_t now,Ea3EventLoop::Timers &timers) {
    // 1002AA00 and 1002AE40 call 1002AA20 with distinct initial/renewal modes.
    const auto result = value<int32_t>(tracker_+224);
    if (result >= 0) throw Error("Tracker reply processing requires a verified result");
    removeRetry(timers);
    const auto status = value<uint32_t>(tracker_+232);
    const bool service = result == -18;
    if (service && status != 128) put(tracker_+312,0u);
    const auto reject = [&](uint32_t detail) {
        put(tracker_+40,detail);
        put(mask_,value<uint32_t>(mask_) | pendingMask);
        return -1;
    };
    if (initial) {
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
    if (expires <= now) return reject(5000);
    constexpr uint64_t minimum = 180000;
    const auto delay = service && status == 128 ? minimum : std::max(minimum,(expires-now)/2);
    const auto retryAt = now+delay;
    put(tracker_+248,retryAt);
    put(tracker_+264,retryBit);
    timers.arm(kind,retryAt,retryBit);
    put(mask_,value<uint32_t>(mask_) | pendingMask);
    return 0;
}

int32_t Ea3TrackerEvents::action(char key,int32_t submission,uint32_t option3,uint64_t now,
                                 Ea3EventLoop::Timers &timers) {
    switch (key) {
    case 'a': case 'j': return admit(submission);
    case 'b': case 'e': case 'h': return int32_t(option3); // 1002A9F0 -> 100098C4
    case 'd': case 'k': return processFailure(key=='d',now,timers);
    case 'g': removeRetry(timers); return 0;
    case 'L': timeout(timers); return 0;
    default: throw Error("Unsupported tracker action");
    }
}
} // namespace rb
