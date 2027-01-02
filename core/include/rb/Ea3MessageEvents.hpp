#pragma once
#include "rb/Ea3EventLoop.hpp"
#include "rb/Ea3Response.hpp"
#include <optional>

namespace rb {
class Ea3MessageBuffer;

// The primary event owner serializes access to both borrowed records.
class Ea3MessageEvents {
  public:
    static constexpr uint32_t responseBit = 0x100000, retryBit = 0x80000;
    static constexpr uint32_t pendingMask = 0xc0000, trackerWakeBit = 0x800;

    Ea3MessageEvents(AvsArenaSpan primary, AvsArenaSpan machine);
    Ea3MessageEvents(const Ea3MessageEvents &) = delete;
    Ea3MessageEvents &operator=(const Ea3MessageEvents &) = delete;
    int32_t action(char key, int32_t submission, uint64_t now, Ea3EventLoop::Timers &timers);
    // The response is copied on success. The buffer must outlive the immediately
    // following c or G action, which publishes using the receipt clock.
    uint32_t receiveReply(ea3response::Result fields, const Property *response,
                          Ea3MessageBuffer *buffer, uint64_t now);
    void expired(uint32_t bits);
    bool readerRejected() const { return rejected_; }
    // After c/G, apply any new callback window and return the event to signal.
    uint32_t takeTrackerWake(AvsArenaSpan tracker);

  private:
    struct Reply {
        Ea3MessageBuffer *buffer;
        uint64_t receivedAt;
        Property method;
    };
    struct TrackerWindow {
        uint32_t start, end, value;
    };
    uint8_t *mask_, *machine_;
    char expected_ = 0;
    bool rejected_ = false;
    std::optional<Reply> reply_;
    std::optional<TrackerWindow> window_;
    void removeRetry(Ea3EventLoop::Timers &timers);
    void scheduleRetry(uint64_t deadline, Ea3EventLoop::Timers &timers);
    void readTrackerWindow(const Ea3MessageBuffer &buffer, uint32_t seconds);
};
} // namespace rb
