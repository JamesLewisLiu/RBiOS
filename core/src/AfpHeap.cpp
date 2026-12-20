#include "rb/AfpHeap.hpp"
#include "rb/Binary.hpp"
#include <algorithm>
#include <cstring>
#include <iterator>

namespace rb {
namespace {
void put(uint8_t *p, uint32_t v) {
    std::memcpy(p, &v, 4);
}
} // namespace
AfpHeap::AfpHeap(uint32_t n, Fill fill) : arena_(n), base_(arena_.base()) {
    // 10020230 / 10011880 double the block size for each power of two
    // above 64 MiB. Our arena already satisfies both required alignments.
    uint32_t block = 32, shift = 5;
    for (uint64_t limit = 0x4000000; limit < n; limit *= 2) {
        block *= 2;
        ++shift;
    }
    if (reinterpret_cast<uintptr_t>(base_) % block)
        throw Error("Misaligned animation workspace");
    const auto layout = AvsBlockHeap::layout(arena_.tail(), block);
    info_.extent = n;
    info_.blockSize = block;
    info_.blocks = layout.blocks;
    info_.payload = layout.payloadOffset;
    info_.capacity = info_.available = info_.lowWater = layout.payloadBytes;
    if (uint64_t(info_.payload) + info_.capacity > n)
        throw Error("Animation heap extent overflow");
    std::memset(base_, fill == Fill::afp ? 0xff : 0, n);
    // The original +0 is a diagnostic callback supplied by AVS. Native
    // errors use exceptions and do not embed a host pointer in the header.
    put(base_, 0);
    put(base_ + 4, info_.capacity);
    put(base_ + 40, info_.payload);
    put(base_ + 56, shift | ((layout.blocks >> 16) << 8) | (layout.blocks << 16));
    free_.emplace(0, layout.blocks);
    update();
}
void AfpHeap::extent(uint32_t index, uint32_t length, bool used, uint32_t previous, uint32_t next) {
    auto *p = base_ + 60 + 8 * index;
    put(p, (previous << 11) | (used ? 0x400u : 0u) | (length >> 11));
    put(p + 4, (next << 11) | (length & 0x7ffu));
}
void AfpHeap::update() {
    info_.freeRuns = uint32_t(free_.size());
    info_.largest = 0;
    uint32_t head = 0, largest = 0;
    for (auto it = free_.begin(); it != free_.end(); ++it) {
        const auto [index, n] = *it;
        const auto prior = it == free_.begin() ? free_.rbegin()->first : std::prev(it)->first;
        const auto next =
            std::next(it) == free_.end() ? free_.begin()->first : std::next(it)->first;
        extent(index, n, false, prior, next);
        if (!head)
            head = index + 1;
        if (n * info_.blockSize > info_.largest) {
            info_.largest = n * info_.blockSize;
            largest = index + 1;
        }
    }
    info_.lowWater = std::min(info_.lowWater, info_.largest);
    info_.used = info_.capacity - info_.available;
    info_.peakUsed = std::max(info_.peakUsed, info_.used);
    put(base_ + 8, info_.freeRuns);
    put(base_ + 12, info_.available);
    put(base_ + 16, info_.largest);
    put(base_ + 20, info_.lowWater);
    put(base_ + 24, info_.allocations);
    put(base_ + 28, info_.releases);
    put(base_ + 32, info_.largestRequest);
    put(base_ + 36, info_.peakUsed);
    put(base_ + 44, head);
    put(base_ + 48, largest);
    put(base_ + 52, info_.used / info_.blockSize);
}
uint32_t AfpHeap::allocate(uint32_t n) {
    if (n > info_.capacity)
        throw Error("Animation workspace request exceeds capacity");
    n = std::max(n, 1u);
    const auto units = (n - 1) / info_.blockSize + 1;
    auto it = std::find_if(free_.begin(), free_.end(), [&](auto &v) { return v.second >= units; });
    if (it == free_.end())
        throw Error("Animation workspace exhausted");
    const auto [index, length] = *it;
    const auto previous = it == free_.begin() ? free_.rbegin()->first : std::prev(it)->first;
    const auto next = std::next(it) == free_.end() ? free_.begin()->first : std::next(it)->first;
    const auto offset = info_.payload + index * info_.blockSize;
    live_.emplace(offset, n);
    if (length != units) {
        auto rest = free_.extract(it);
        rest.key() += units;
        rest.mapped() -= units;
        free_.insert(std::move(rest));
    } else
        free_.erase(it);
    extent(index, units, true, previous, next);
    info_.available -= units * info_.blockSize;
    info_.largestRequest = std::max(info_.largestRequest, n);
    ++info_.allocations;
    update();
    return offset;
}
void AfpHeap::release(uint32_t offset) {
    if (!offset)
        return;
    const auto live = live_.find(offset);
    if (live == live_.end())
        throw Error("Unknown animation allocation");
    const auto index = (offset - info_.payload) / info_.blockSize;
    const auto units = (live->second - 1) / info_.blockSize + 1;
    auto it = free_.emplace(index, units).first;
    live_.erase(live);
    if (it != free_.begin()) {
        auto prior = std::prev(it);
        if (prior->first + prior->second == index) {
            prior->second += units;
            free_.erase(it);
            it = prior;
        }
    }
    auto next = std::next(it);
    if (next != free_.end() && it->first + it->second == next->first) {
        it->second += next->second;
        free_.erase(next);
    }
    ++info_.releases;
    info_.available += units * info_.blockSize;
    update();
}
AvsArenaSpan AfpHeap::view(uint32_t offset) {
    const auto it = live_.find(offset);
    if (it == live_.end())
        throw Error("Animation allocation not live");
    return {base_ + offset, it->second};
}
} // namespace rb
