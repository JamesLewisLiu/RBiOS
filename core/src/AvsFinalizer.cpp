#include "rb/AvsFinalizer.hpp"
#include <cstring>
#include <stdexcept>

namespace rb {
namespace {
void put(uint8_t *out, uint32_t value) {
    for (size_t i = 0; i < 4; ++i)
        out[i] = uint8_t(value >> (8 * i));
}
} // namespace
AvsFinalizer::AvsFinalizer(AvsArenaSpan arena, uint32_t capacity) : capacity_(capacity) {
    const auto pad = (-reinterpret_cast<uintptr_t>(arena.data)) & 3u;
    const auto required = 12ull + 8ull * capacity;
    if (!arena.data || required > UINT32_MAX || pad + required > arena.size)
        throw std::invalid_argument("AVS finalizer arena is too small");
    entries_.reserve(capacity);
    storage_ = arena.data + pad;
    header(State::collecting);
}
AvsFinalizer::~AvsFinalizer() {
    unwind();
}
void AvsFinalizer::header(State state) noexcept {
    // Relative next-entry offset instead of the x86 cursor address.
    put(storage_, uint32_t(12 + entries_.size() * 8));
    put(storage_ + 4, capacity_);
    put(storage_ + 8, uint32_t(state));
}
bool AvsFinalizer::push(Callback callback, void *context) {
    if (!callback || state_ != State::collecting || entries_.size() == capacity_)
        return false;
    auto *record = storage_ + 12 + entries_.size() * 8;
    entries_.push_back({callback, context});
    const auto binding = uint32_t(entries_.size());
    put(record, binding);
    put(record + 4, context ? binding : 0);
    header(state_);
    return true;
}
void AvsFinalizer::seal() noexcept {
    if (state_ == State::collecting)
        header(state_ = State::sealed);
}
bool AvsFinalizer::fix(AvsBlockHeap &heap) {
    if (state_ == State::fixed)
        return true;
    if (state_ != State::collecting)
        return false;
    const auto bytes = 12 + 8 * entries_.size();
    if (bytes > INT32_MAX)
        return false;
    auto *copy = static_cast<uint8_t *>(heap.allocatePrivate(int32_t(bytes)));
    if (!copy)
        return false;
    fixed_ = AvsBlockHeap::Lease(copy, AvsBlockHeap::Free{&heap});
    std::memcpy(copy, storage_, bytes);
    header(State::retired);
    storage_ = copy;
    header(state_ = State::fixed);
    return true;
}
void AvsFinalizer::unwind() noexcept {
    if (state_ == State::retired)
        return;
    state_ = State::retired;
    for (auto it = entries_.rbegin(); it != entries_.rend(); ++it)
        it->callback(it->context);
    header(state_);
    entries_.clear();
    fixed_.reset();
}
} // namespace rb
