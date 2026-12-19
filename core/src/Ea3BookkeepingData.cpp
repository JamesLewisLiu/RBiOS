#include "rb/Ea3Bookkeeping.hpp"
#include <algorithm>
#include <utility>

namespace rb {
namespace {
constexpr uint64_t hourMs = 3600000;
// 10053420 and 100534A0 contain required fields in this exact order.
Property group(const char *name, std::vector<Property> children) {
    Property node;
    node.name = name;
    node.children = std::move(children);
    return node;
}
void append(Bytes &data, uint32_t word) {
    for (int i = 3; i >= 0; --i)
        data.push_back(uint8_t(word >> (i * 8)));
}
Property scalar(const char *name, uint32_t word) {
    Property node;
    node.name = name;
    node.type = 7;
    append(node.value, word);
    return node;
}
template <class T, class Get>
Property array(const char *name, uint8_t type, const T &items, Get get) {
    Property node;
    node.name = name;
    node.type = type;
    node.array = true;
    node.value.reserve(4 * items.size());
    for (const auto &item : items)
        append(node.value, get(item));
    return node;
}
const Property &required(const Property &node, const char *key) {
    auto *p = node.child(key);
    if (!p)
        throw Error("Missing cabinet bookkeeping field");
    return *p;
}
uint32_t wordAt(const Property &node, size_t i) {
    const auto *v = node.value.data() + 4 * i;
    return uint32_t(v[0]) << 24 | uint32_t(v[1]) << 16 | uint32_t(v[2]) << 8 | uint32_t(v[3]);
}
template <class T, class Set>
void readArray(const Property &node, const char *key, uint8_t type, T &items, Set set) {
    const auto &field = required(node, key);
    if (field.type != type || field.value.size() > 4 * items.size() || field.value.size() % 4)
        throw Error("Invalid cabinet bookkeeping array");
    for (size_t i = 0; i < items.size(); ++i)
        set(items[i], i < field.value.size() / 4 ? wordAt(field, i) : 0u);
}
constexpr const char *timeFields[] = {"total_active", "total_play", "shortest_play",
                                      "longest_play"};
} // namespace
Ea3BookkeepingData::Income::Income() {
    weekdays.fill(UINT32_MAX);
    hours.fill(UINT32_MAX);
}
PropertyDocument Ea3BookkeepingData::document(unsigned bank) const {
    PropertyDocument doc;
    doc.encoding = 0;
    const auto value = [](uint32_t v) { return v; };
    if (bank == 2) {
        auto times = group("time", {});
        for (size_t i = 0; i < 4; ++i)
            times.children.push_back(scalar(timeFields[i], time_.counters[i]));
        doc.root = group("bk", {std::move(times), array("variable", 7, time_.variables, value)});
    } else {
        const auto &activity = income_.at(bank);
        Property enable;
        enable.name = "enable";
        enable.type = 52;
        enable.value = {activity.enabled};
        const auto history = [](const char *name, const auto &items) {
            return group(name,
                         {array("timestamp", 7, items, [](const Bucket &b) { return b.timestamp; }),
                          array("coin", 6, items, [](const Bucket &b) { return b.count; })});
        };
        doc.root = group(
            "bk",
            {group("testmode_opt", {group("book_keeping", {enable})}),
             group("income_data",
                   {history("last_7days", activity.days), history("last_52weeks", activity.weeks),
                    group("each_days", {array("coin", 6, activity.weekdays, value)}),
                    group("each_hour", {array("coin", 6, activity.hours, value)})})});
    }
    return doc;
}
bool Ea3BookkeepingData::import(unsigned bank, const PropertyDocument &doc) {
    if (bank > 2 || doc.root.name != "bk")
        return false;
    try {
        const auto assign = [](uint32_t &v, uint32_t word) { v = word; };
        if (bank == 2) {
            Time next;
            const auto &times = required(doc.root, "time");
            for (size_t i = 0; i < 4; ++i) {
                const auto &field = required(times, timeFields[i]);
                if (field.type != 7 || field.value.size() != 4)
                    return false;
                next.counters[i] = wordAt(field, 0);
            }
            readArray(doc.root, "variable", 7, next.variables, assign);
            time_ = next;
        } else {
            Income next;
            const auto &enabled =
                required(required(required(doc.root, "testmode_opt"), "book_keeping"), "enable");
            if (enabled.type != 52 || enabled.value.size() != 1)
                return false;
            next.enabled = enabled.value[0];
            const auto &income = required(doc.root, "income_data");
            auto history = [&](const char *key, auto &items) {
                const auto &parent = required(income, key);
                readArray(parent, "timestamp", 7, items,
                          [](Bucket &b, uint32_t v) { b.timestamp = v; });
                readArray(parent, "coin", 6, items, [](Bucket &b, uint32_t v) { b.count = v; });
            };
            history("last_7days", next.days);
            history("last_52weeks", next.weeks);
            readArray(required(income, "each_days"), "coin", 6, next.weekdays, assign);
            readArray(required(income, "each_hour"), "coin", 6, next.hours, assign);
            income_[bank] = next;
        }
        return true;
    } catch (const Error &) {
        return false;
    }
}
bool Ea3BookkeepingData::Income::add(uint32_t h, uint32_t amount) {
    if (!enabled)
        return false;
    bool changed = false;
    const auto update = [&](auto &slots, uint32_t n) {
        auto &slot = slots[n % slots.size()];
        const auto stamp = uint32_t(n / slots.size());
        if (slot.timestamp != stamp) {
            slot = {stamp, amount};
            changed = true;
        } else if (amount) {
            slot.count += amount;
            changed = true;
        }
    };
    update(days, h / 24);
    update(weeks, h / 168);
    const auto accumulate = [&](uint32_t &slot) {
        if (slot & 0x80000000u) {
            slot = amount;
            changed = true;
        } else if (amount) {
            slot += amount;
            changed = true;
        }
    };
    accumulate(weekdays[h / 24 % 7]);
    accumulate(hours[h % 24]);
    return changed;
}
std::vector<uint32_t> Ea3BookkeepingData::Income::read(uint32_t h, uint32_t period) const {
    const auto history = [](const auto &items, uint32_t ordinal) {
        std::vector<uint32_t> out;
        out.reserve(items.size());
        auto stamp = uint32_t(ordinal / items.size());
        size_t index = ordinal % items.size();
        for (size_t i = 0; i < items.size(); ++i) {
            const auto &item = items[index];
            out.push_back(item.timestamp == stamp ? item.count : UINT32_MAX);
            if (!index) {
                index = items.size();
                --stamp;
            }
            --index;
        }
        return out;
    };
    switch (period) {
    case 0:
        return history(days, h / 24);
    case 1:
        return history(weeks, h / 168);
    case 2:
        return {weekdays.begin(), weekdays.end()};
    case 3:
        return {hours.begin(), hours.end()};
    default:
        throw Error("Invalid cabinet bookkeeping period");
    }
}
uint32_t Ea3BookkeepingData::Time::sum(uint32_t mask) const {
    uint32_t result = 0;
    for (size_t index = 0; mask; ++index, mask >>= 1)
        if (mask & 1)
            result += variables[index];
    return result;
}
uint32_t Ea3BookkeepingData::hour(uint64_t now) const {
    return uint32_t((now + offset_) / hourMs);
}
uint32_t Ea3BookkeepingData::rollover(uint64_t now) {
    if (!calendar_)
        return 0;
    const auto h = hour(now);
    uint32_t flags = 0;
    for (unsigned i = 0; i < 2; ++i)
        if (income_[i].add(h, 0))
            flags |= 1u << i;
    return flags;
}
Ea3BookkeepingData::Reply Ea3BookkeepingData::command(Command cmd, uint32_t a, uint32_t b,
                                                      uint64_t now) {
    Reply answer;
    const unsigned index = uint8_t(a) != 0;
    switch (cmd) {
    case Command::calendar:
        calendar_ = uint8_t(a) != 0;
        break;
    case Command::offsetSeconds:
        offset_ = defaultOffset + uint64_t(int64_t(int32_t(a)) * 1000);
        answer.signals = rollover(now);
        break;
    case Command::enable:
        if (calendar_ || uint8_t(b)) {
            for (auto &item : income_)
                item.enabled = uint8_t(a) != 0;
            answer.signals = 3;
        }
        break;
    case Command::enabled:
        answer.value = income_[0].enabled != 0;
        break;
    case Command::reset:
        for (auto &item : income_) {
            const auto enabled = item.enabled;
            item = Income{};
            item.enabled = enabled;
        }
        time_ = Time{};
        answer.signals = 7;
        break;
    case Command::roll:
        answer.signals = rollover(now);
        break;
    case Command::series:
        answer.words = income_[index].read(hour(now), b);
        break;
    case Command::add:
        if (calendar_ && income_[index].add(hour(now), b))
            answer.signals = 1u << index;
        break;
    case Command::summary: {
        const auto entries = income_[index].read(hour(now), b);
        uint32_t sum = 0, count = 0;
        for (auto v : entries)
            if (!(v & 0x80000000u)) {
                sum += v;
                ++count;
            }
        if (count)
            answer.words = {sum, uint32_t(int32_t(sum) / int32_t(count))};
        else
            answer.words = {UINT32_MAX, UINT32_MAX};
        break;
    }
    case Command::time:
        if (a < 4)
            answer.value = time_.counters[a];
        else if (a == 4) {
            const auto total = time_.sum(b);
            answer.value = total ? time_.counters[1] / total : 0;
        } else
            throw Error("Invalid cabinet time field");
        break;
    case Command::duration: {
        auto &values = time_.counters;
        values[1] += a;
        if (a <= values[2] - 1)
            values[2] = a;
        values[3] = std::max(values[3], a);
        answer.signals = 4;
        break;
    }
    case Command::variableSum:
        answer.value = time_.sum(a);
        break;
    case Command::setVariable:
        if (a >= 32)
            throw Error("Invalid cabinet variable index");
        time_.variables[a] = b;
        answer.signals = 4;
        break;
    default:
        answer.value = UINT32_MAX;
        break;
    }
    return answer;
}
void Ea3BookkeepingData::begin(uint64_t now) {
    started_ = now;
    previous_ = time_.counters[0];
    initial_ = 1000u * previous_;
}
Ea3BookkeepingData::Tick Ea3BookkeepingData::tick(uint64_t now, uint32_t signals, bool timedOut) {
    // 1001A6C2 and 1001A765 use the low word of the initial product, then
    // add elapsed whole seconds. Preserve unsigned wrap and the fixed epoch.
    const auto active = initial_ + uint32_t((now - started_) / 1000);
    if (active != previous_) {
        time_.counters[0] = previous_ = active;
        signals |= 4;
    }
    if (timedOut)
        signals |= rollover(now);
    const auto deadline = ((now + hourMs - 1) / hourMs) * hourMs;
    return {signals, deadline == now ? hourMs : deadline - now};
}
} // namespace rb
