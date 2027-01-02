#pragma once
#include "rb/Ea3EventLoop.hpp"

namespace rb {
// A non-owning view over the primary client and its 344-byte tracker machine.
// The event owner serializes mutation. No address or identity lives in a report.
class Ea3TrackerEvents {
  public:
    static constexpr uint32_t responseBit = 0x200, retryBit = 0x100, timeoutBit = 0x400;
    static constexpr uint32_t pendingMask = 0xd80;
    struct Reply {
        int32_t result;
        uint32_t transport, status, auxiliary, lifetime;
    };
    Ea3TrackerEvents(AvsArenaSpan primary, AvsArenaSpan tracker);
    Ea3TrackerEvents(const Ea3TrackerEvents &) = delete;
    Ea3TrackerEvents &operator=(const Ea3TrackerEvents &) = delete;
    bool agreement() const;
    bool eacoin() const;
    int32_t admit(int32_t submission);
    uint32_t receiveReply(const Reply &, const Property *response = nullptr);
    int32_t processReply(bool initial, uint64_t now, Ea3EventLoop::Timers &);
    void timeout(Ea3EventLoop::Timers &);
    void expired(uint32_t bits);
    int32_t action(char key, int32_t submission, uint32_t option3, uint64_t now,
                   Ea3EventLoop::Timers &);

  private:
    uint8_t *mask_, *tracker_;
    enum class Phase { idle, submitted, received };
    Phase phase_ = Phase::idle;
    void scheduleRetry(uint64_t deadline, Ea3EventLoop::Timers &);
    void rescheduleWindow(uint64_t now, Ea3EventLoop::Timers &);
    void updateClocks(uint64_t now, Ea3EventLoop::Timers &);
    void removeRetry(Ea3EventLoop::Timers &);
    void removeTimeout(Ea3EventLoop::Timers &);
};
} // namespace rb
