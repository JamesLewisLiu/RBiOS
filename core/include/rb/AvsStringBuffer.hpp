#pragma once
#include "rb/AvsArena.hpp"
#include <cstdint>
#include <string_view>

namespace rb {
// AVS 10021090/10021010. String bytes grow down and a terminated vector of
// four-byte relative references grows up. The caller owns the backing arena.
class AvsStringBuffer {
  public:
    explicit AvsStringBuffer(AvsArenaSpan);
    void clear();
    int32_t append(std::string_view);
    std::string_view at(uint32_t index) const;
    uint32_t count() const {
        return read(8);
    }
    uint32_t remaining() const {
        return read(4);
    }
    void rewind(uint32_t count);

  private:
    uint32_t read(uint32_t) const;
    void write(uint32_t, uint32_t);
    AvsArenaSpan storage_;
};
} // namespace rb
