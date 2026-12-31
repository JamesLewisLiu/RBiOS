#include "rb/OriginalCabinet.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsPropertyStat.hpp"
#include <algorithm>
#include <cstring>
#include <exception>

namespace rb {
namespace {
using Cabinet = OriginalCabinet;
using Record = Cabinet::Record;
using Part = Cabinet::OptionPart;
using Services = Cabinet::Services;
using State = Cabinet::State;
struct Entry {
    const char *name;
    uint16_t offset, length;
};
constexpr Entry entries[] = {{"game", 20, 32},   {"clock", 52, 8}, {"coin", 60, 16},
                             {"vcoin", 76, 116}, {"tax", 192, 8},  {"sound", 200, 12},
                             {"net", 248, 32},   {"eco", 280, 60}, {"book", 244, 4}};
static_assert(std::size(entries) == size_t(Record::playLog));
uint32_t word(const uint8_t *p) {
    uint32_t n;
    std::memcpy(&n, p, 4);
    return n;
}
int32_t signedWord(uint32_t n) {
    int32_t v;
    std::memcpy(&v, &n, 4);
    return v;
}
int32_t value(const uint8_t *p) {
    return signedWord(word(p));
}
void put(uint8_t *p, uint32_t n) {
    std::memcpy(p, &n, 4);
}
void fields(uint8_t *p, std::initializer_list<uint32_t> values) {
    for (auto n : values) {
        put(p, n);
        p += 4;
    }
}
void require(AvsArenaSpan area, size_t n) {
    if (!area.data || area.size != n)
        throw Error("Cabinet record has wrong extent");
}
void validate(uint8_t *p, uint32_t region) {
    // 10093DB0 / 10065140: only K also accepts selection two.
    if (region != 2 || word(p + 36) != 2)
        put(p + 36, 0);
    for (size_t off : {20, 24})
        put(p + off, uint32_t(std::clamp(value(p + off), 0, 2)));
    put(p + 16, word(p + 48));
}
void readSettings(uint8_t *p, const Services &s, State &state) {
    for (size_t i = 0; i < std::size(entries); ++i) {
        const auto &request = entries[i];
        const auto mask = 1u << i;
        try {
            const auto doc = s.read(Record(i));
            if (doc) {
                const auto *field =
                    doc->root.name == "cabinet" ? doc->root.child(request.name) : nullptr;
                // AVS 100340CC accepts shorter binary fields (including an
                // empty one) and leaves the remainder of the default intact.
                if (field && field->type == 10 && field->value.size() <= request.length &&
                    packedPropertyStat(doc->root).minimumBytes <= 10240) {
                    std::copy(field->value.begin(), field->value.end(), p + request.offset);
                    state.loaded |= mask;
                } else
                    state.invalid |= mask;
            }
        } catch (const Error &) {
            state.invalid |= mask;
        }
        if (i == size_t(Record::clock)) {
            // The two commands precede the missing-clock fallback. On this
            // first pass those fields still hold their constructor defaults.
            s.book(Cabinet::Command::calendar, p[52], 0);
            s.book(Cabinet::Command::offsetSeconds, word(p + 56), 0);
        }
        if (i == size_t(Record::book) && !(state.loaded & mask)) {
            s.book(Cabinet::Command::enable, 0, 1);
            s.book(Cabinet::Command::reset, 0, 0);
        }
    }
}
// AVS 257 uses clock-control selector 0, not the host timezone or the
// configured bookkeeping offset. The original time-of-day wraps at 32 bits.
uint32_t minute(uint32_t seconds, int32_t offset) {
    return ((seconds + uint32_t(offset)) % 86400) / 60;
}
bool holiday(uint32_t seconds, const Services &s) {
    const auto data = s.calendar();
    if (!data || !(*data)[0] || (*data)[1] <= 0)
        return false;
    const auto n = size_t((*data)[1]);
    if (n > data->size() - 2)
        throw Error("EA3 facility calendar exceeds its 128-byte record");
    // 10092AD0 -> AVS 258 (10019930): Jan 1 in the original four-year calendar.
    const uint32_t year = uint16_t((*data)[0] - 1900);
    const auto days = ((1461u * (year - 70) + 1) >> 2);
    const uint32_t start = days * 86400 - uint32_t(s.gmtOffset);
    if (seconds < start)
        return false;
    const int day = int((seconds - start) / 86400);
    for (size_t i = 0; i < n; ++i)
        if (day <= (*data)[2 + i])
            return day == (*data)[2 + i];
    return false;
}
uint32_t scheduleIndex(const uint8_t *p, uint32_t now, const Services &s) {
    if (minute(now, s.gmtOffset) < 300)
        now -= 86400;
    const auto weekday = ((now + uint32_t(s.gmtOffset)) / 86400 + 4) % 7;
    const auto index = word(p + 76 + 84 + 4 * (holiday(now, s) ? 7 : weekday));
    if (index >= 3)
        throw Error("Cabinet schedule index outside three profiles");
    return index;
}
bool activeWindow(const uint8_t *p, const State &state, const Services &s) {
    if (!state.limit)
        return false;
    const auto *schedule = p + 76 + 28 * scheduleIndex(p, state.scheduleSeconds, s);
    if (word(schedule + 8) != 1)
        return false;
    const int from = value(schedule + 20), to = value(schedule + 24);
    const int current = int(minute(state.scheduleSeconds, s.gmtOffset));
    if (from < to)
        return from <= current && current <= to;
    return current >= from || current <= std::min(300, to);
}
int coinPrice(const uint8_t *p, bool start) {
    // 100930E0: first form the cabinet coin price, then apply the ratio.
    const auto index = word(p + 68);
    const int base = start ? 240 : 100 * (index <= 9 ? int(index) + 1 : 2);
    switch (word(p + 64)) {
    case 0:
        return base;
    case 1:
        return base / 2;
    case 2:
        return base / 3;
    case 3:
        return 2 * base;
    case 4:
        return 2 * base / 3;
    case 5:
    case 6:
    case 7:
    case 8:
    case 9:
    case 10:
    case 11:
    case 12:
        return (value(p + 64) - 2) * base;
    default:
        return 0;
    }
}
uint16_t price(const uint8_t *p, const uint8_t *profile, bool start, bool active) {
    const auto raw = coinPrice(p, start);
    const auto coin = std::clamp(raw, 10, 1000);
    const auto scaled =
        std::clamp(signedWord(word(profile) * (start ? 240u : 200u)) / 100, 10, 1000);
    int selected = 0;
    if (raw) {
        switch (word(profile + 4)) {
        case 0:
            selected = scaled;
            break;
        case 1:
            selected = start ? scaled : std::min(coin, scaled);
            break;
        case 2:
            selected = start ? scaled : coin;
            break;
        case 3:
            selected = coin;
            break;
        }
    }
    if (active)
        selected =
            std::max({10, selected / 2, signedWord(uint32_t(selected) - word(profile + 12))});
    // 10092310: preserve the two integer roundings and final clamp. The
    // unknown mode calls the original fatal logger; do not invent a price.
    const auto tax = word(p + 196);
    if (tax > 1)
        throw Error("Unsupported cabinet tax setting");
    if (tax)
        selected =
            signedWord(uint32_t(signedWord(100u * uint32_t(selected) + 104) / 105) * 108u) / 100;
    return uint16_t(std::clamp(selected, 10, 1000));
}
void options(const uint8_t *p, const Services &s, State &state) {
    const auto admit = [&](Part part) { return !s.admit || s.admit(part); };
    const bool document = admit(Part::document);
    const auto *profile = p + 76 + 28 * scheduleIndex(p, state.scheduleSeconds, s);
    if (!document || !admit(Part::enable))
        return;
    state.active = activeWindow(p, state, s);
    state.prices.start = price(p, profile, true, state.active);
    if (!admit(Part::start))
        return;
    state.prices.normal = price(p, profile, false, state.active);
    if (!admit(Part::normal) || !admit(Part::player))
        return;
    state.writeAttempted = true;
    state.written = s.writeOptions(state.prices);
}
void resetLog(uint8_t *p) {
    for (size_t i = 0; i < 50; ++i) {
        auto *record = p + 4 + 32 * i;
        fields(record, {UINT32_MAX, UINT32_MAX, UINT32_MAX});
        record[12] = 0;
    }
    std::memset(p + 1604, 0xff, 1200);
    fields(p + 2804, {0, 0});
}
void importLog(uint8_t *p, const Property &root) {
    if (root.name != "cabinet")
        return;
    for (const auto &index : {AvsConfigField{6, 2804, 4, "/pindex", 0, nullptr},
                              AvsConfigField{6, 2808, 4, "/mindex", 0, nullptr}}) {
        const auto *node = root.child(index.path + 1);
        if (node && node->type == 6 && node->value.size() <= 4)
            std::reverse_copy(node->value.begin(), node->value.end(), p + index.offset);
    }
    // 10372CB8 / 10364488. AVS traversal 7 visits same-name siblings.
    for (bool player : {true, false}) {
        const auto limit = player ? 50u : 100u, stride = player ? 32u : 12u;
        unsigned i = 0;
        for (const auto &entry : root.children) {
            if (entry.name != (player ? "player" : "music"))
                continue;
            // The original tests the bound after incrementing. Its extra row
            // resolves to slot zero rather than writing past the fixed array.
            auto *dest = p + (player ? 4 : 1604) + (i < limit ? i : 0) * stride;
            for (const auto &f :
                 {AvsConfigField{6, 0, 4, "/playid", UINT32_MAX, nullptr},
                  AvsConfigField{6, 4, 4, player ? "/userid" : "/stageno", UINT32_MAX, nullptr},
                  AvsConfigField{6, 8, 4, player ? "/iconid" : "/musicid", UINT32_MAX, nullptr}})
                importAvsConfigField(&entry, f, dest, stride);
            if (player)
                importAvsConfigField(&entry, {10, 12, 17, "/name", 0, ""}, dest, stride);
            if (++i > limit)
                break;
        }
    }
}
template <Record kind, size_t N> Bytes encodeTestSetting(const std::array<uint8_t, N> &record) {
    static_assert(kind == Record::book || kind == Record::sound || kind == Record::clock ||
                  kind == Record::net || kind == Record::game);
    static_assert(N == entries[size_t(kind)].length);
    // 10064760 supplies a binary field, not a decimal XML string. AVS
    // selector 8 / 2056 writes the packed names and encoding byte zero.
    PropertyDocument doc;
    doc.encoding = 0;
    doc.root.name = "cabinet";
    auto &field = doc.root.children.emplace_back();
    field.name = Cabinet::key(kind);
    field.type = 10;
    field.value.assign(record.begin(), record.end());
    return doc.encode();
}
} // namespace
const char *OriginalCabinet::key(Record k) {
    if (k == Record::playLog)
        return "clog";
    if (size_t(k) >= std::size(entries))
        throw Error("Invalid cabinet record");
    return entries[size_t(k)].name;
}
Bytes OriginalCabinet::encodeBook(const BookRecord &record) {
    return encodeTestSetting<Record::book>(record);
}
Bytes OriginalCabinet::encodeGame(const GameRecord &record) {
    // 100D8170 and 100D7DF0 pass the entire slice verbatim, including inactive fields.
    return encodeTestSetting<Record::game>(record);
}
Bytes OriginalCabinet::encodeSound(const SoundRecord &record) {
    // Only publish levels selectable by 100D2290, 100D1EA0 and 100D1D70.
    const auto *p = record.data();
    if (word(p) > 10 || word(p + 4) > 30 || word(p + 8) > 30)
        throw Error("Invalid cabinet sound levels");
    return encodeTestSetting<Record::sound>(record);
}
Bytes OriginalCabinet::encodeClock(const ClockRecord &record) {
    return encodeTestSetting<Record::clock>(record);
}
Bytes OriginalCabinet::encodeNetwork(const NetworkRecord &record) {
    return encodeTestSetting<Record::net>(record);
}
Bytes OriginalCabinet::Prices::xml() const {
    if (start < 10 || start > 1000 || normal < 10 || normal > 1000)
        throw Error("Invalid cabinet price");
    // Exactly the four typed leaves emitted by the 1,024-byte flags-23 tree.
    // There are no free-form strings, resource names or user inputs here.
    const std::string out =
        "<?xml version=\"1.0\"?><opt><eacoin><enable __type=\"u8\">1</enable>"
        "<game><start __type=\"u16\">" +
        std::to_string(start) + "</start><nstart __type=\"u16\">" + std::to_string(normal) +
        "</nstart></game><slot1><player __type=\"u8\">1</player></slot1></eacoin></opt>";
    return {out.begin(), out.end()};
}
void OriginalCabinet::defaults(AvsArenaSpan area, uint32_t region) {
    require(area, size);
    if (region > 3)
        throw Error("Invalid cabinet region");
    auto *p = area.data;
    std::memset(p + 4, 0, size - 4);
    const uint32_t stages = region == 2 ? 4 : 3;
    fields(p + 4, {0, 0, uint32_t(region == 1 || region == 2), 3, 2, 2, stages, stages,
                   region == 2 ? 2u : 0u, 0, 1380, 3});
    put(p + 56, region == 0 ? 32400 : 0);
    fields(p + 68, {1, 3});
    for (size_t i = 0; i < 3; ++i)
        fields(p + 76 + 28 * i, {100, 1, 0, 10, 10, 420, 660});
    fields(p + 192, {2, 1, 10, 20, 20, 0, 0, 768, 1360, 38, 0, 730, 1360, 0, 1});
    for (size_t i = 0; i < 4; ++i)
        put(p + 284 + 8 * i, 1440);
}
OriginalCabinet::State OriginalCabinet::initialize(AvsArenaSpan area, uint32_t region,
                                                   const Services &s) {
    if (!s.read || !s.clock || !s.calendar || !s.book || !s.writeOptions || !s.reloadOptions)
        throw Error("Missing cabinet service");
    State state;
    defaults(area, region);
    validate(area.data, region);
    readSettings(area.data, s, state);
    state.firstSeconds = uint32_t(s.clock() / 1000);
    state.scheduleSeconds = uint32_t(s.clock() / 1000);
    state.schedule = scheduleIndex(area.data, state.scheduleSeconds, s);
    state.limit = uint32_t(std::clamp(value(area.data + 76 + 28 * state.schedule + 16), 0, 100));
    refreshOptions(area,state.scheduleSeconds,s,state);
    validate(area.data,region);
    return state;
}
void OriginalCabinet::refreshOptions(AvsArenaSpan area,uint32_t seconds,const Services &s,State &state) {
    require(area,size);
    if (!s.calendar || !s.writeOptions || !s.reloadOptions) throw Error("Missing coin option service");
    state.scheduleSeconds = seconds;
    state.writeAttempted = state.written = state.active = false;
    state.prices = {};
    state.reloadResult.reset();
    // 10094E82 always asks EA3 to reopen the mounted options, even on write
    // failure. Do not let that reload conceal a backup/replacement error.
    std::exception_ptr failure;
    try {
        options(area.data, s, state);
    } catch (const std::exception &) {
        failure = std::current_exception();
    }
    state.reloadResult = s.reloadOptions();
    if (failure)
        std::rethrow_exception(failure);
}
void OriginalCabinet::readPlayLog(AvsArenaSpan area, const Services &s, State &state) {
    require(area, logSize);
    if (!s.read)
        throw Error("No cabinet play log reader");
    resetLog(area.data);
    try {
        auto doc = s.read(Record::playLog);
        if (doc && packedPropertyStat(doc->root).minimumBytes <= 0x20000) {
            importLog(area.data, doc->root);
            state.playLogLoaded = true;
            return;
        }
    } catch (const Error &) { /* 10095B50 resets the record after a failed load. */
    }
    resetLog(area.data);
    // 100959B0 would replace the cabinet play log. Player history is not
    // writable here. The caller ignores that return, but the report must not.
    state.playLogWriteDeclined = true;
}
} // namespace rb
