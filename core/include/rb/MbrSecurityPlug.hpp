#pragma once
#include "BuildIdentity.hpp"
#include "Property.hpp"
#include <array>
#include <string_view>

namespace rb {
// Native, stateless model of spice2x's device_*_secplug calls for MBR.
// These are device results, not EA3 readiness or game startup results.
struct MbrSecurityPlug {
    static constexpr int32_t check(int32_t slot) noexcept {
        // The source checks only the upper bound of the signed argument.
        return slot > 1 ? 0 : 0x100 + slot;
    }
    // device_update_secplug has no state changes. Sample both slots together.
    static constexpr std::array<int32_t, 2> update() noexcept {
        return {check(0), check(1)};
    }
    static constexpr int32_t forceCheck(int32_t, int32_t) noexcept {
        return 0;
    }
    static constexpr int32_t error(int32_t) noexcept {
        return 0;
    }
    static constexpr int32_t history(int32_t, int32_t, uint8_t &firstByte) noexcept {
        firstByte = 0;
        return 0;
    }
    // Neither operation writes an ID or a payload into the caller's buffers.
    static constexpr int32_t get(int32_t, uint8_t *, uint8_t *) noexcept {
        return 1;
    }
    static constexpr int32_t read(int32_t slot, uint8_t *id, uint8_t *data) noexcept {
        return get(slot, id, data);
    }
};

struct MbrSecurityPlugProfile {
    Property profile; // The plug-related /env/profile fields, not cabinet/account IDs.
    std::array<uint8_t, 16> initCode; // Input to OriginalEntryIdentity::apply.
};
MbrSecurityPlugProfile mbrSecurityPlugProfile(std::string_view build = sourceBuild);
} // namespace rb
