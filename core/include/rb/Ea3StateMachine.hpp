#pragma once
#include "rb/AvsArena.hpp"
#include <array>
#include <functional>
#include <optional>
#include <string_view>

namespace rb {
// Common three-row state engine in the six primary EA3 machine records. Its
// caller owns the record and executes typed callbacks, never a Windows address.
class Ea3StateMachine {
  public:
    enum class Kind : uint8_t { services, tracker, events, message, facility, aps };
    struct Layout {
        uint32_t recordBytes, readyMask;
        uint8_t width, actionCount;
    };
    struct ActionResult {
        int32_t code;
        int32_t detail = -1;
    };
    using Handler = std::function<ActionResult(Kind, char)>;
    struct Transition {
        uint32_t before, after;
        char action;
        // An engaged -1 is a state change notification, not an absent one.
        std::optional<int16_t> notify;
    };
    static Layout layout(Kind);
    static uint32_t pack(uint32_t current, int32_t state, int32_t substate, int32_t detail,
                         uint32_t setFlags, uint32_t clearFlags);
    Ea3StateMachine(Kind, AvsArenaSpan);
    Ea3StateMachine(const Ea3StateMachine &) = delete;
    Ea3StateMachine &operator=(const Ea3StateMachine &) = delete;
    uint32_t state() const;
    uint32_t previous() const;
    uint8_t actionIndex(unsigned char key) const;
    std::string_view program(unsigned state, unsigned column) const;
    void update(int32_t state, int32_t substate, int32_t detail, uint32_t setFlags,
                uint32_t clearFlags);
    Transition dispatch(unsigned column, const Handler &);

  private:
    Kind kind_;
    uint8_t *bytes_;
};
} // namespace rb
