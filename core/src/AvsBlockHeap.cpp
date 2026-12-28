#include "rb/AvsBlockHeap.hpp"
#include <algorithm>
#include <cstring>

namespace rb {
AvsBlockHeap::Layout AvsBlockHeap::layout(AvsArenaSpan span, Kind kind) {
    return layout(span,kind==Kind::privateHeap?64u:16u);
}
AvsBlockHeap::Layout AvsBlockHeap::layout(AvsArenaSpan span, uint32_t block) {
    if (block<16 || block>0x10000 || (block&(block-1))) throw std::invalid_argument("Invalid AVS heap block size");
    // 1001D660 rounds the end down, but aligns the first payload up after
    // the 60-byte control area and the 8-byte record for every block.
    const auto start = reinterpret_cast<uintptr_t>(span.data);
    const auto mask = uintptr_t(block - 1);
    if (!start || (start & 15) || span.size > UINTPTR_MAX - start)
        throw std::invalid_argument("AVS heap requires an aligned non-wrapping span");
    const auto end = (start + span.size) & ~mask;
    if (end < start || end - start < 60 + block + 8)
        throw std::length_error("AVS heap cannot hold a block");
    const auto count = (end - start - 60) / (block + 8);
    if (count >= 0x200000) throw std::length_error("AVS heap exceeds 21-bit block count");
    const auto payload = (start + 60 + count * 8 + mask) & ~mask;
    return {block, uint32_t(count), uint32_t(payload - start), uint32_t(count * block)};
}
AvsBlockHeap::AvsBlockHeap(AvsDescriptors &descriptors, AvsMutexes &mutexes, AvsArenaSpan span, Kind kind, Observer *observer)
    : mutex_(descriptors, mutexes, kind == Kind::privateHeap ? "private heap" : "standard heap"),
      layout_(layout(span, kind)), records_(span.data + 60), payload_(span.data + layout_.payloadOffset),
      observer_(observer) {
    static_assert(sizeof(Run) == 8, "One native extent record per original slot");
    std::memset(span.data, 0, layout_.payloadOffset);
    write(0, {layout_.blocks, 0});
}
AvsBlockHeap::Run AvsBlockHeap::read(uint32_t i) const {
    Run run;
    std::memcpy(&run, records_ + i * sizeof(Run), sizeof(run));
    return run;
}
void AvsBlockHeap::write(uint32_t i, Run run) {
    std::memcpy(records_ + i * sizeof(Run), &run, sizeof(run));
}
void AvsBlockHeap::linkNext(uint32_t i, uint32_t blocks) {
    const auto next = i + blocks;
    if (next < layout_.blocks) write(next, {read(next).length, blocks});
}
void *AvsBlockHeap::allocatePrivate(int32_t bytes, End end) {
    if (layout_.blockSize != 64) throw std::logic_error("Private allocation requires the AVS private heap");
    return reserveBlocks(bytes,end);
}
AvsBlockHeap::Lease AvsBlockHeap::reserveStandard(int32_t bytes) {
    if (layout_.blockSize != 16) throw std::logic_error("Standard allocation requires the AVS standard heap");
    if (bytes <= 0) throw std::length_error("Invalid AVS standard allocation size");
    auto *p = static_cast<uint8_t *>(reserveBlocks(bytes,End::low));
    if (!p) throw std::runtime_error("AVS standard heap allocation failed");
    return Lease(p,Free{this});
}
void *AvsBlockHeap::reserveBlocks(int32_t bytes, End end) {
    if (bytes < 0) return nullptr;
    const uint32_t request = uint32_t(std::max(bytes, 1));
    const auto stride = layout_.blockSize;
    const uint32_t blocks = (request + stride - 1) / stride;
    std::lock_guard<AvsServiceMutex> lock(mutex_);
    uint32_t index = layout_.blocks;
    for (uint32_t i = 0; i < layout_.blocks;) {
        const auto run = read(i);
        const auto count = run.length & ~busy;
        if (!(run.length & busy) && count >= blocks) {
            index = i;
            if (end == End::low) break;
        }
        i += count;
    }
    if (index == layout_.blocks) return nullptr;
    const auto run = read(index);
    const auto remaining = run.length - blocks;
    auto previous = run.previous;
    if (remaining && end == End::high) {
        write(index, {remaining, previous});
        index += remaining;
        previous = remaining;
        linkNext(index, blocks);
    } else if (remaining) {
        write(index + blocks, {remaining, blocks});
        linkNext(index + blocks, remaining);
    }
    write(index, {blocks | busy, previous});
    ++usage_.allocations;
    usage_.usedBytes += blocks * stride;
    usage_.peakBytes = std::max(usage_.peakBytes, usage_.usedBytes);
    usage_.largestRequest = std::max(usage_.largestRequest, request);
    if (observer_) observer_->allocated(index, uint32_t(bytes));
    return std::memset(payload_ + index * stride, 0, blocks * stride);
}
AvsBlockHeap::Lease AvsBlockHeap::reservePrivate(int32_t bytes, End end) {
    auto *data = static_cast<uint8_t *>(allocatePrivate(bytes, end));
    if (!data) throw std::runtime_error("AVS private heap allocation failed");
    return Lease(data, Free{this});
}
int32_t AvsBlockHeap::release(void *ptr) {
    if (!ptr) return 0;
    const auto address = reinterpret_cast<uintptr_t>(ptr);
    const auto offset = address - reinterpret_cast<uintptr_t>(payload_);
    if (address % layout_.blockSize) return int32_t(0x800b2484u);
    if (offset >= layout_.payloadBytes) return int32_t(0x800b2485u);
    std::lock_guard<AvsServiceMutex> lock(mutex_);
    auto index = uint32_t(offset / layout_.blockSize);
    auto run = read(index);
    if (!(run.length & busy)) return int32_t(0x800b2486u);
    run.length &= ~busy;
    usage_.usedBytes -= run.length * layout_.blockSize;
    ++usage_.releases;
    if (observer_) observer_->released(index);
    if (index && !(read(index - run.previous).length & busy)) {
        write(index, {});
        index -= run.previous;
        run.length += run.previous;
        run.previous = read(index).previous;
    }
    const auto next = index + run.length;
    if (next < layout_.blocks && !(read(next).length & busy)) {
        run.length += read(next).length;
        write(next, {});
    }
    write(index, run);
    linkNext(index, run.length);
    return 0;
}
AvsBlockHeap::Usage AvsBlockHeap::usage() const {
    std::lock_guard<AvsServiceMutex> lock(mutex_);
    return usage_;
}
} // namespace rb
