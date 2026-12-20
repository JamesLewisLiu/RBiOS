#pragma once
#include <cstddef>
#include <cstdint>

namespace rb {
// libavs-win32 export 260. The argument and return value are both complemented,
// so the result can be passed directly to the next span of a split record.
inline uint16_t avsCrc16(uint16_t initial, const uint8_t *bytes, size_t length) {
    uint16_t crc = uint16_t(~initial);
    for (size_t i = 0; i < length; ++i) {
        crc ^= bytes[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = uint16_t((crc >> 1) ^ ((crc & 1) ? 0x8408 : 0));
    }
    return uint16_t(~crc);
}
} // namespace rb
