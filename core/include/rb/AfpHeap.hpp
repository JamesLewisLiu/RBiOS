#pragma once
#include "rb/AvsBlockHeap.hpp"
#include <array>
#include <map>

namespace rb {
// AVS 182, 184 (low-address search), 186 and statistics, as used by the
// animation library owners. Offsets are relative to the aligned heap base.
class AfpHeap {
  public:
    struct Stats {
        uint32_t extent = 0, blockSize = 0, blocks = 0, payload = 0, capacity = 0;
        uint32_t freeRuns = 0, available = 0, largest = 0, lowWater = 0, allocations = 0,
                 releases = 0;
        uint32_t largestRequest = 0, peakUsed = 0, used = 0;
    };
    enum class Fill { afp, utilities };
    AfpHeap(uint32_t bytes, Fill);
    AfpHeap(const AfpHeap &) = delete;
    AfpHeap &operator=(const AfpHeap &) = delete;
    uint32_t allocate(uint32_t bytes);
    void release(uint32_t offset);
    AvsArenaSpan view(uint32_t offset);
    Stats stats() const {
        return info_;
    }
    const uint8_t *base() const {
        return base_;
    }

  private:
    void update();
    void extent(uint32_t index, uint32_t length, bool used, uint32_t previous, uint32_t next);
    AvsArena arena_;
    uint8_t *base_;
    Stats info_;
    std::map<uint32_t, uint32_t> free_, live_;
};
} // namespace rb
