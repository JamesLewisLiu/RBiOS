#include "rb/Ea3StateMachine.hpp"
#include <cstring>
#include <iterator>
#include <stdexcept>

namespace rb {
namespace {
using Kind = Ea3StateMachine::Kind;
using Layout = Ea3StateMachine::Layout;
// 10025F77 selects the comparison against a signed callback result. The
// unbound entries commit directly, without calling an action function.
enum class Gate {
    equal,
    different,
    positive,
    nonnegative,
    negative,
    nonpositive,
    always,
    skip,
    direct
};
struct Action {
    char key;
    int8_t next;
    uint8_t set, clear;
    Gate gate;
    int16_t notice;
};
struct Definition {
    Layout layout;
    std::array<std::string_view, 18> cells;
    std::array<Action, 13> actions;
};
constexpr Action start{'a', 1, 0, 0, Gate::nonnegative, -1};
constexpr Action resetB{'B', 0, 32, 0, Gate::direct, 1};
constexpr Action advance{'c', 2, 0, 32, Gate::nonnegative, 3};
constexpr Action resetD{'D', 0, 32, 0, Gate::direct, 1};
constexpr Action resetE{'E', 0, 32, 0, Gate::always, 1};
constexpr Action retry{'f', -1, 0, 0, Gate::nonnegative, -1};
constexpr Action resume{'g', 2, 0, 32, Gate::nonnegative, 3};
constexpr Action idle{'R', -1, 0, 0, Gate::always, -1};
constexpr auto sharedActions = std::array<Action, 13>{
    {start, resetB, advance, resetD, resetE, retry, {'G', 2, 0, 32, Gate::always, 3}, idle}};
constexpr auto sharedCells =
    std::array<std::string_view, 18>{{"aB", "", "", "", "", "", "", "cD", "", "E", "fR", "G"}};
// 1005334C / 10054180 / 10053740 / 10054240 / 100539A0 / 100542D4.
// The row stride is the per-machine event width, not the number of states.
constexpr Definition definitions[] = {
    {{256, 0x1f000, 5, 9},
     {"aB", "", "", "", "", "", "", "", "cD", "", "", "E", "fR", "gD", "H"},
     {{start,
       resetB,
       advance,
       resetD,
       resetE,
       retry,
       resume,
       {'H', -1, 0, 0, Gate::always, -1},
       idle}}},
    {{344, 0xfc0, 6, 13},
     {"abC", "", "", "", "", "", "", "", "", "deF", "", "", "", "ghI", "jbC", "keF", "L", "M"},
     {{start,
       {'b', 0, 32, 0, Gate::different, 1},
       {'C', 0, 0, 32, Gate::direct, 1},
       {'d', 2, 0, 32, Gate::nonnegative, 3},
       {'e', 0, 32, 0, Gate::different, 1},
       {'F', 2, 0, 32, Gate::direct, 3},
       {'g', -1, 0, 0, Gate::skip, -1},
       {'h', 0, 32, 0, Gate::different, 1},
       {'I', 0, 0, 32, Gate::direct, 1},
       {'j', -1, 0, 0, Gate::nonnegative, -1},
       {'k', 2, 0, 32, Gate::nonnegative, 3},
       {'L', 0, 0, 32, Gate::always, 1},
       {'M', -1, 0, 0, Gate::always, -1}}}},
    {{352, 0x3b, 6, 9},
     {"aB", "", "", "", "", "", "", "", "", "", "cD", "", "", "E", "H", "fB", "gD", "I"},
     {{start,
       resetB,
       advance,
       resetD,
       resetE,
       retry,
       {'g', 2, 0, 32, Gate::always, 3},
       {'H', -1, 0, 0, Gate::always, -1},
       {'I', -1, 0, 0, Gate::always, -1}}}},
    {{248, 0x1e0000, 4, 8}, sharedCells, sharedActions},
    {{248, 0x1e00000, 4, 8}, sharedCells, sharedActions},
    {{240, 0xe000000, 3, 7},
     {"aB", "", "", "", "", "cD", "", "fR", "gD"},
     {{start, resetB, advance, resetD, retry, resume, idle}}}};
const Definition &definition(Kind kind) {
    if (size_t(kind) >= std::size(definitions))
        throw std::out_of_range("Invalid EA3 machine kind");
    return definitions[size_t(kind)];
}
bool matches(Gate gate, int32_t code) {
    switch (gate) {
    case Gate::equal:
        return code == 0;
    case Gate::different:
        return code != 0;
    case Gate::positive:
        return code > 0;
    case Gate::nonnegative:
        return code >= 0;
    case Gate::negative:
        return code < 0;
    case Gate::nonpositive:
        return code <= 0;
    case Gate::always:
    case Gate::direct:
        return true;
    case Gate::skip:
        return false;
    }
    throw std::logic_error("Invalid EA3 action condition");
}
uint32_t load(const uint8_t *p) {
    uint32_t word;
    std::memcpy(&word, p, 4);
    return word;
}
void store(uint8_t *p, uint32_t value) {
    std::memcpy(p, &value, 4);
}
} // namespace
Ea3StateMachine::Layout Ea3StateMachine::layout(Kind kind) {
    return definition(kind).layout;
}
uint32_t Ea3StateMachine::pack(uint32_t word, int32_t state, int32_t substate, int32_t detail,
                               uint32_t setFlags, uint32_t clearFlags) {
    // 10026000 ignores detail unless the second state was supplied as well.
    if (state >= 0)
        word = (word & ~63u) | (uint32_t(state) & 63);
    if (substate >= 0) {
        word = (word & ~0xfc0u) | ((uint32_t(substate) & 63) << 6);
        if (detail >= 0)
            word = (word & ~0x3fff000u) | ((uint32_t(detail) & 0x3fff) << 12);
    }
    return (word & ~(clearFlags << 26)) | (setFlags << 26);
}
Ea3StateMachine::Ea3StateMachine(Kind kind, AvsArenaSpan record)
    : kind_(kind), bytes_(record.data) {
    const auto &def = definition(kind);
    if (!bytes_ || record.size < def.layout.recordBytes)
        throw std::invalid_argument("Short EA3 machine record");
    std::memset(bytes_, 0, 176);
    store(bytes_ + 12, def.layout.width);
    store(bytes_ + 16, 3);
    store(bytes_ + 24, def.layout.actionCount);
    for (unsigned i = 0; i < def.layout.actionCount; ++i) {
        auto &slot = bytes_[48 + (def.actions[i].key & 127)];
        if (slot)
            throw std::logic_error("Duplicate EA3 action index");
        slot = uint8_t(i);
    }
    update(0, 0, 0, 32, 63);
}
uint32_t Ea3StateMachine::state() const {
    return load(bytes_);
}
uint32_t Ea3StateMachine::previous() const {
    return load(bytes_ + 4);
}
uint8_t Ea3StateMachine::actionIndex(unsigned char key) const {
    return bytes_[48 + (key & 127)];
}
std::string_view Ea3StateMachine::program(unsigned row, unsigned column) const {
    const auto &def = definition(kind_);
    if (row >= 3 || column >= def.layout.width)
        throw std::out_of_range("EA3 state-machine cell");
    return def.cells[row * def.layout.width + column];
}
void Ea3StateMachine::update(int32_t row, int32_t substate, int32_t detail, uint32_t setFlags,
                             uint32_t clearFlags) {
    store(bytes_, pack(state(), row, substate, detail, setFlags, clearFlags));
}
Ea3StateMachine::Transition Ea3StateMachine::dispatch(unsigned column, const Handler &invoke) {
    const auto &def = definition(kind_);
    for (char key : program(state() & 63, column)) {
        const auto &action = def.actions[actionIndex(key)];
        if (action.key != key)
            throw std::logic_error("EA3 action not indexed");
        store(bytes_ + 44, UINT32_MAX);
        if (action.gate != Gate::direct) {
            if (!invoke)
                throw std::logic_error("EA3 operation handler is unavailable");
            const auto result = invoke(kind_, key);
            store(bytes_ + 44, uint32_t(result.detail));
            if (!matches(action.gate, result.code))
                continue;
        }
        const auto prior = state();
        store(bytes_ + 4, prior);
        update(action.next, -1, -1, action.set, action.clear);
        Transition out{prior, state(), key, std::nullopt};
        if (action.notice >= 0 || ((prior ^ out.after) & 0xfc00003fu))
            out.notify = action.notice;
        return out;
    }
    return {state(), state(), 0, std::nullopt};
}
} // namespace rb
