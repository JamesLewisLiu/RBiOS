#pragma once
#include "rb/AvsResourcePool.hpp"
#include <condition_variable>
#include <mutex>

namespace rb {
// The 24-byte event pool record contains an embedded condition state, not
// a separately allocated type-5 descriptor. Stop and join users before teardown.
class AvsEvent {
  public:
    static constexpr int32_t invalid = int32_t(0x80040009u);
    static constexpr int32_t timeout = int32_t(0x8004006eu);
    static constexpr int32_t unbound = int32_t(0x80040001u);
    static constexpr uint8_t any = 1, clearAll = 0x10;
    AvsEvent(AvsDescriptors &, AvsResourcePool &events);
    ~AvsEvent();
    AvsEvent(const AvsEvent &) = delete;
    AvsEvent &operator=(const AvsEvent &) = delete;
    uint32_t token() const {
        return token_;
    }
    bool signal(uint32_t bits);
    // Timeout zero is an unbounded wait. A timeout writes zero to the result;
    // invalid descriptors and missing TLS leave the caller's output untouched.
    int32_t wait(uint32_t mask, uint8_t flags, uint32_t *received, uint64_t milliseconds = 0);
    static uint32_t consume(uint32_t &pending, uint32_t mask, uint8_t flags);

  private:
    static int32_t dispose(uintptr_t);
    AvsDescriptors &descriptors_;
    AvsResourcePool &pool_;
    uint8_t *slot_ = nullptr;
    uint32_t token_ = 0;
    std::mutex mutex_;
    std::condition_variable changed_;
};
} // namespace rb
