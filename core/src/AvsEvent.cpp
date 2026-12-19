#include "rb/AvsEvent.hpp"
#include "rb/AvsThreadLocal.hpp"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <stdexcept>

namespace rb {
AvsEvent::AvsEvent(AvsDescriptors &descriptors, AvsResourcePool &pool)
    : descriptors_(descriptors), pool_(pool) {
    if (pool.elementSize() != 24)
        throw std::invalid_argument("Invalid AVS event pool");
    slot_ = static_cast<uint8_t *>(pool_.allocate());
    if (!slot_)
        throw std::runtime_error("AVS event pool exhausted");
    token_ = descriptors_.allocate(6, dispose, reinterpret_cast<uintptr_t>(this));
    if (!token_) {
        pool_.release(slot_);
        throw std::runtime_error("AVS event descriptor exhausted");
    }
}
AvsEvent::~AvsEvent() {
    if (token_)
        descriptors_.release(token_);
}
int32_t AvsEvent::dispose(uintptr_t payload) {
    auto &owner = *reinterpret_cast<AvsEvent *>(payload);
    std::lock_guard<std::mutex> lock(owner.mutex_);
    owner.descriptors_.replace(owner.token_, nullptr, 0);
    owner.pool_.release(owner.slot_);
    owner.slot_ = nullptr;
    owner.token_ = 0;
    owner.changed_.notify_all();
    return 0;
}
uint32_t AvsEvent::consume(uint32_t &pending, uint32_t mask, uint8_t flags) {
    // 1003F7F0 checks pending before the mask, including a zero all-of mask.
    if (!pending)
        return 0;
    const auto matched = pending & mask;
    if ((flags & any) ? matched == 0 : matched != mask)
        return 0;
    pending = (flags & clearAll) ? 0 : pending & ~matched;
    return matched;
}
bool AvsEvent::signal(uint32_t bits) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!slot_)
        return false;
    uint32_t pending;
    std::memcpy(&pending, slot_ + 20, 4);
    pending |= bits;
    std::memcpy(slot_ + 20, &pending, 4);
    changed_.notify_all();
    return true;
}
int32_t AvsEvent::wait(uint32_t mask, uint8_t flags, uint32_t *received, uint64_t milliseconds) {
    std::unique_lock<std::mutex> lock(mutex_);
    if (!slot_)
        return invalid;
    if (!AvsThreadLocal::currentIdentity())
        return unbound;
    uint32_t result = 0;
    const auto ready = [&] {
        if (!slot_)
            return true;
        uint32_t pending;
        std::memcpy(&pending, slot_ + 20, 4);
        result = consume(pending, mask, flags);
        std::memcpy(slot_ + 20, &pending, 4);
        return result != 0;
    };
    if (!milliseconds)
        changed_.wait(lock, ready);
    else {
        // Chunk very large waits rather than overflowing a signed native deadline.
        while (milliseconds) {
            const auto slice = std::min<uint64_t>(milliseconds, INT32_MAX);
            if (changed_.wait_for(lock, std::chrono::milliseconds(slice), ready))
                break;
            milliseconds -= slice;
        }
    }
    if (!slot_)
        return invalid;
    if (received)
        *received = result;
    return result ? 0 : timeout;
}
} // namespace rb
