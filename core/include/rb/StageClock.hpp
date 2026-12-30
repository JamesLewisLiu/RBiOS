#pragma once
#include <cstdint>
#include <cstring>
#include <utility>

namespace rb {
struct StageClockCorrection {
    // CStageMain offsets +128, +156, +168, +172 and +216.
    int32_t lastDrift = 0, delay = 0, positive = 0, negative = 0, hold = 0;

    // 10148C10 runs after presentation. Each tick-to-ms conversion
    // truncates separately, then the original 32-bit arithmetic wraps.
    static int32_t measure(int32_t tick, int32_t timing, uint32_t streamMs, int32_t &counter) {
        if (tick <= 0) return 0;
        uint32_t value;
        if (counter > 0) {
            value = 16u*uint32_t(counter)+10u;
            --counter;
        } else {
            const auto ms = [](int32_t t) { return uint32_t(int64_t(t)*1000/60); };
            value = streamMs+ms(timing)-ms(tick);
        }
        int32_t drift;
        std::memcpy(&drift,&value,sizeof(drift));
        return drift;
    }

    // 10160510 checks slow first, then fast. Both can fire on the same update.
    std::pair<bool, bool> decide(int32_t phase, int32_t pending, int32_t tick, int32_t timing,
                                 uint32_t streamMs, int32_t drift) {
        if (phase != 2 || pending != -1)
            return {false, false};

        auto adjust = [](int32_t &count, bool immediate, bool accumulating) {
            if (immediate || count > 20) {
                count = 0;
                return true;
            }
            if (accumulating) {
                ++count;
            } else {
                // DEC followed by TEST clamps the wrapped result at zero.
                const uint32_t reduced = uint32_t(count) - 1u;
                count = reduced <= INT32_MAX ? int32_t(reduced) : 0;
            }
            return false;
        };

        // 1015EFD0 skips only the slow check when the stream cursor is zero.
        bool slow = false;
        if (streamMs != 0) {
            lastDrift = drift;
            slow = adjust(negative, drift < -50, drift < -10);
            if (slow)
                hold = 1;
        }

        // 1015F040 tests the sign of the 32-bit difference after SUB and TEST.
        const uint32_t lead = uint32_t(timing) - uint32_t(tick);
        if (delay > 0 && lead != 0 && lead <= INT32_MAX) {
            --delay;
            return {slow, true};
        }
        lastDrift = drift;
        return {slow, adjust(positive, drift > 50, drift > 10)};
    }

    // 1015FC60 consumes a hold once per play callback, including the extra one.
    bool advanceClock() {
        if (hold <= 0)
            return true;
        --hold;
        return false;
    }
};
} // namespace rb
