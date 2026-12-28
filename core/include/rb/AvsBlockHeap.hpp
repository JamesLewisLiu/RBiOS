#pragma once
#include "rb/AvsArena.hpp"
#include "rb/AvsMutexes.hpp"

namespace rb {
// Finite AVS private and standard heaps (exports 168 and 191).
// Uses the supplied heap for both extent records and payload, never x86 pointers.
class AvsBlockHeap {
public:
    enum class Kind { privateHeap, standardHeap };
    struct Layout { uint32_t blockSize, blocks, payloadOffset, payloadBytes; };
    struct Usage { uint32_t allocations, releases, usedBytes, peakBytes, largestRequest; };
    static Layout layout(AvsArenaSpan, Kind);
    static Layout layout(AvsArenaSpan, uint32_t blockBytes);
    // Optional passive allocation trace. The observer outlives this heap and
    // must not reenter it. No native address or payload leaves the allocator.
    struct Observer {
        virtual void allocated(uint32_t block, uint32_t bytes) noexcept = 0;
        virtual void released(uint32_t block) noexcept = 0;
    protected:
        ~Observer() = default;
    };
    AvsBlockHeap(AvsDescriptors &, AvsMutexes &, AvsArenaSpan, Kind, Observer * = nullptr);
    // Private allocations allow both directions. Standard requests in
    // export 191 pass flag one and always use the low-end search.
    enum class End { low, high }; // export 168 uses low; export 167 with flag 0 uses high
    void *allocatePrivate(int32_t bytes, End end = End::low);
    int32_t release(void *);
    struct Free {
        AvsBlockHeap *heap;
        void operator()(uint8_t *p) const { heap->release(p); }
    };
    using Lease = std::unique_ptr<uint8_t, Free>;
    Lease reservePrivate(int32_t bytes, End end = End::low);
    // Export 191 uses flag 1 on the standard 16-byte heap.
    Lease reserveStandard(int32_t bytes);
    Usage usage() const;
    const Layout &geometry() const { return layout_; }
    uint32_t mutexToken() const { return mutex_.token(); }
private:
    void *reserveBlocks(int32_t bytes,End);
    struct Run { uint32_t length, previous; };
    static constexpr uint32_t busy = 1u << 31;
    Run read(uint32_t index) const;
    void write(uint32_t index, Run run);
    void linkNext(uint32_t index, uint32_t blocks);
    mutable AvsServiceMutex mutex_;
    Layout layout_;
    uint8_t *records_, *payload_;
    Usage usage_{};
    Observer *observer_;
};
} // namespace rb
