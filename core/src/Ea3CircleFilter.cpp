#include "rb/Ea3CachePeers.hpp"
#include <algorithm>

namespace rb {
namespace {
// 100544E0: decimal values begin at 1, upper-case letters at 11. Filter
// dates are eight packed nibbles, not decimal timestamps.
unsigned symbol(char c) {
    if (c >= '0' && c <= '9')
        return unsigned(c - '0') + 1;
    if (c >= 'A' && c <= 'Z')
        return unsigned(c - 'A') + 11;
    return c == '_' ? 37 : c == '.' ? 38 : 0;
}
struct Fields {
    std::string_view rest;
    char head() const {
        return rest.empty() ? 0 : rest.front();
    }
    bool take(char c) {
        if (head() != c)
            return false;
        rest.remove_prefix(1);
        return true;
    }
    bool read(uint32_t &value, unsigned count, unsigned low, unsigned high, unsigned shift = 6) {
        value = 0;
        for (unsigned i = 0; i < count; ++i) {
            const unsigned n = symbol(head());
            if (n < low || n > high)
                return false;
            value = (value << shift) | n;
            rest.remove_prefix(1);
        }
        return true;
    }
    bool date(uint32_t &v) {
        return read(v, 8, 1, 10, 4);
    }
    unsigned group(uint64_t &value) {
        value = 0;
        unsigned count = 0;
        while (count < 8 && symbol(head())) {
            value = (value << 6) | symbol(head());
            rest.remove_prefix(1);
            ++count;
        }
        value <<= (8 - count) * 6;
        return count;
    }
};
constexpr uint64_t allLetters = 0x1ffffff800ull;
uint64_t pair(const uint32_t *w) {
    return w[0] | (uint64_t(w[1]) << 32);
}
void store(uint32_t *w, uint64_t value) {
    w[0] = uint32_t(value);
    w[1] = uint32_t(value >> 32);
}
} // namespace
std::optional<Ea3CircleFilter::Tag> Ea3CircleFilter::parseTag(std::string_view text) {
    Fields f{text};
    uint32_t model, dest, spec, rev, date, build = 0;
    if (!f.read(model, 3, 1, 36) || !f.take(':') || !f.read(dest, 1, 11, 36) || !f.take(':') ||
        !f.read(spec, 1, 11, 36) || !f.take(':') || !f.read(rev, 1, 11, 36) || !f.take(':') ||
        !f.date(date))
        return {};
    if (f.head() >= '0' && f.head() <= '9' && !f.read(build, 2, 1, 10, 4))
        return {};
    const auto extended = f.take('X');
    uint64_t group;
    if (!f.take(':') || !f.group(group) || !f.rest.empty())
        return {};
    return Tag{uint32_t(group >> 16),
               uint32_t(group << 16) | (uint32_t(extended) << 12) | (spec << 6) | rev, date,
               (model << 14) | (dest << 8) | build};
}
std::optional<Ea3CircleFilter> Ea3CircleFilter::parse(std::string_view text) {
    Ea3CircleFilter filter;
    auto &w = filter.words;
    for (unsigned i = 0; i < 6; i += 2)
        store(&w[i], allLetters);
    w[18] = 0x11111111u;
    w[19] = 0xaaaaaaaau;
    Fields f{text};
    // A terminal '-' keeps defaults for the remaining fields. A '*' applies
    // only to this field. Lists of models occupy eight 32-bit slots.
    for (unsigned field = 0; field < 6; ++field) {
        if (field && !f.take(':'))
            return {};
        if (f.take('-'))
            break;
        if (field < 4) {
            if (f.take('*'))
                continue;
            const bool list = f.take('{');
            uint64_t mask = 0;
            unsigned models = 0;
            do {
                uint32_t value;
                if (!field) {
                    if (models == 8 || !f.read(value, 3, 1, 36))
                        return {};
                    w[10 + models++] = value;
                } else {
                    if (!f.read(value, 1, 11, 36))
                        return {};
                    mask |= uint64_t(1) << value;
                }
            } while (list && f.take(','));
            if (list && !f.take('}'))
                return {};
            if (field)
                store(&w[2 * (field - 1)], mask);
        } else if (field == 4) {
            if (f.take('*'))
                continue;
            if (f.take('[')) {
                if (!f.date(w[18]) || !f.take(',') || !f.date(w[19]) || !f.take(']'))
                    return {};
            } else if (f.take('<')) {
                const bool inclusive = f.take('=');
                if (!f.date(w[19]))
                    return {};
                w[19] -= !inclusive;
            } else if (f.take('>')) {
                const bool inclusive = f.take('=');
                if (!f.date(w[18]))
                    return {};
                w[18] += !inclusive;
            } else {
                f.take('=');
                if (!f.date(w[18]))
                    return {};
                w[19] = w[18];
            }
        } else {
            uint64_t group;
            const auto n = f.group(group);
            const bool prefix = f.take('*');
            if (!n && !prefix)
                return {};
            constexpr auto full = 0xffffffffffffull;
            store(&w[6], prefix ? (full << ((8 - n) * 6)) & full : full);
            store(&w[8], group);
        }
    }
    if (!f.rest.empty())
        return {};
    if (!w[10] && !pair(&w[6]) && pair(&w[0]) == allLetters && pair(&w[2]) == allLetters &&
        pair(&w[4]) == allLetters)
        w[18] = 0;
    return filter;
}
bool Ea3CircleFilter::matches(const Tag &tag) const {
    if (!words[18])
        return true;
    if (tag[2] < words[18] || tag[2] > words[19])
        return false;
    if (words[10] &&
        std::find(words.begin() + 10, words.begin() + 18, tag[3] >> 14) == words.begin() + 18)
        return false;
    const uint32_t letters[] = {(tag[3] >> 8) & 63, (tag[1] >> 6) & 63, tag[1] & 63};
    for (unsigned i = 0; i < 3; ++i)
        if (!(pair(&words[2 * i]) & (uint64_t(1) << letters[i])))
            return false;
    const uint64_t group = (uint64_t(tag[0]) << 16) | (tag[1] >> 16);
    return (group & pair(&words[6])) == pair(&words[8]);
}
} // namespace rb
