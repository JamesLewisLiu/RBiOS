#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>

namespace rb {
struct AvsArenaSpan {
    uint8_t *data = nullptr;
    size_t size = 0;
};

// The two launcher heaps travel with the runtime owner. Original byte offsets
// live in these buffers; pointers to native objects never occupy x86 slots.
class AvsArena {
public:
    explicit AvsArena(uint64_t bytes) {
        if (bytes > INT32_MAX || bytes > SIZE_MAX - 63)
            throw std::length_error("AVS heap exceeds the signed original size domain");
        size_ = size_t(bytes);
        storage_.reset(new uint8_t[size_ + 63]);
    }
    uint8_t *base() const {
        return storage_.get() + ((-reinterpret_cast<uintptr_t>(storage_.get())) & 63);
    }
    size_t used() const { return cursor_; }
    size_t remaining() const { return size_ - cursor_; }
    AvsArenaSpan take(uint64_t bytes) {
        if (bytes > remaining()) throw std::runtime_error("AVS original arena exceeds supplied heap");
        auto *start = base() + cursor_;
        cursor_ += size_t(bytes);
        return {start, size_t(bytes)};
    }
    void align16() { take((-cursor_) & 15); }
    AvsArenaSpan tail() const { return {base() + cursor_, remaining()}; }
private:
    std::unique_ptr<uint8_t[]> storage_;
    size_t size_ = 0, cursor_ = 0;
};
} // namespace rb
