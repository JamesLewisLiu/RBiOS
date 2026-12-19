#pragma once
#include "rb/AvsBlockHeap.hpp"
#include <vector>

namespace rb {
// AVS finalizers retain native callback/context pairs. The original arena has
// 12 bytes of bookkeeping and 8 per entry, never native addresses on ARM64.
class AvsFinalizer {
  public:
    enum class State : uint32_t { collecting = 0, fixed = 1, retired = 2, sealed = 3 };
    using Callback = void (*)(void *) noexcept;
    AvsFinalizer(AvsArenaSpan, uint32_t capacity);
    ~AvsFinalizer();
    AvsFinalizer(const AvsFinalizer &) = delete;
    AvsFinalizer &operator=(const AvsFinalizer &) = delete;
    bool push(Callback, void *context);
    void seal() noexcept;
    bool fix(AvsBlockHeap &heap);
    void unwind() noexcept;
    size_t size() const {
        return entries_.size();
    }
    State state() const {
        return state_;
    }

  private:
    struct Entry {
        Callback callback;
        void *context;
    };
    void header(State) noexcept;
    uint8_t *storage_;
    uint32_t capacity_;
    State state_ = State::collecting;
    std::vector<Entry> entries_;
    AvsBlockHeap::Lease fixed_;
};
} // namespace rb
