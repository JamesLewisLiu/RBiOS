#include "rb/OriginalGameData.hpp"
#include "rb/StageScoreInitialization.hpp"
#include "rb/Judgment.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <cstring>
#include <deque>
#include <utility>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#else
#include <iconv.h>
#endif

namespace rb {
namespace {
using Kind = OriginalGameData::Kind;
using Tables = OriginalGameTables;
using Byte = uint8_t;
constexpr uint32_t sizes[] = {
    0x14,  0x4d8,  0x29dc,   0xa8,  0x40,   0x40,    0xf34, 0xe8,   0x20d1a8, 0x88bac, 0x154,
    0xafc, 0x3c78, 0x3c3774, 0x730, 0xc,    0x294,   0x24,  0x3804, 0x2c,     0x21398, 0x16280,
    0x288, 0x44,   0x1c,     0x1c,  0x2c50, 0x2d044, 0x564, 0x1a44, 0x16c,    0x2d1bc, 0x3a984};
static_assert(std::size(sizes) == OriginalGameData::count, "Game data allocation table");
constexpr size_t songCount = Tables::songs, stageStride = 1780, recordStride = 148;
constexpr size_t aliasBase = 0x1baf84, chartBase = 0x1bbe48, ruleBase = 0x1ebe18;
static_assert(chartBase + songCount * 4 * 52 == ruleBase);
static_assert(ruleBase + songCount * 144 == sizes[size_t(Kind::musicInfo)]);
// The supported ARM64 and comparison hosts are little endian. Some original
// fields are deliberately unaligned; never alias the byte arrays as structs.
void put(Byte *p, uint32_t n) {
    std::memcpy(p, &n, 4);
}
uint32_t word(const Byte *p) {
    uint32_t n;
    std::memcpy(&n, p, 4);
    return n;
}
void fields(Byte *p, std::initializer_list<uint32_t> values) {
    for (auto v : values) {
        put(p, v);
        p += 4;
    }
}
void text(Byte *p, size_t capacity, const std::string &s) {
    if (s.size() >= capacity)
        throw Error("Game data string exceeds original field");
    std::memcpy(p, s.c_str(), s.size() + 1);
}
void clearRecord(Byte *p) {
    // 1008BE30: the four historical values are signed sentinels, not scores.
    std::memset(p, 0, recordStride);
    for (size_t offset : {16, 32, 60, 72, 124, 128, 132, 136})
        put(p + offset, UINT32_MAX);
}
void playerRow(Byte *p, uint32_t number) {
    put(p, number);
    put(p + 72, 1);
    put(p + 80, UINT32_MAX);
    p[124] = 1;
}
} // namespace
struct OriginalGameData::Impl {
    struct Block {
        std::unique_ptr<Byte[]> memory;
        uint32_t size;
        std::vector<Reference> links;
    };
    Allocate allocate;
    Progress info;
    std::deque<Block> storage;
    std::array<uint32_t, count> registry{};
    std::array<int32_t, 16> bounds{};
    std::array<uint32_t, size_t(Auxiliary::count)> secondary{};
    Rankings work{};
    std::optional<Tables::Shop> itemShop;
    bool finishing = false;
    uint32_t region = 0;
    uint32_t testSeconds = 0;
    std::array<uint32_t,256> guestVisits{};
    struct Grant {
        uint32_t group, id, parameter;
        bool notice, cardOnly;
    };
    std::vector<Grant> itemControl;
    std::array<uint32_t,256> guestParameters{};
    Battle battle{};
    bool started = false, dispatching = false;
    explicit Impl(Allocate alloc) : allocate(std::move(alloc)) {
        if (!allocate)
            throw Error("No game data allocator");
    }
    uint32_t create(uint32_t size) {
        auto block = allocate(size);
        if (!block)
            throw Error("Game data allocation failed");
        std::memset(block.get(), 0, size);
        storage.push_back({std::move(block), size, {}});
        info.bytes += size;
        return info.allocations++;
    }
    void link(uint32_t from, uint32_t at, uint32_t target, uint32_t offset = 0) {
        if (at + 4 > storage.at(from).size || offset >= storage.at(target).size)
            throw Error("Invalid game data reference");
        storage[from].links.push_back({at, target, offset});
    }
    // The original empty containers also allocate an iterator owner. Keep
    // the two-way association without embedding host pointers in 32-bit slots.
    void proxy(uint32_t id, uint32_t offset) {
        auto node = create(4);
        link(id, offset, node);
        link(node, 0, id, offset);
    }
    uint32_t index(Kind k) const {
        if (size_t(k) >= info.owners)
            throw Error("Game data owner not constructed");
        return registry[size_t(k)];
    }
    Byte *bytes(Kind k) {
        return storage[index(k)].memory.get();
    }
    void stage(Byte *p, const Tables &tables, const Clock &clock) {
        // 1007FFD0 runs once at construction and again for the initial reset.
        // The empty vector at +1752 stays alive across both calls.
        std::memset(p, 0, 1752);
        put(p + 8, 852);
        put(p + 24, uint32_t(clock() / 1000));
        fields(p + 288, {UINT32_MAX, UINT32_MAX});
        for (size_t i = 0; i < 2; ++i) {
            auto *player = p + 820 + 320 * i;
            fields(player + 32, {UINT32_MAX, 3});
            text(player + 72, 17, tables.names[0]);
            text(player + 89, 25, tables.names[1]);
            text(player + 114, 33, tables.names[region <= 1 ? 2 : 3]);
            text(player + 147, 33, tables.names[4]);
            fields(player + 196, {100, 100, 3});
            put(p + 1460 + 84 * i + 56, UINT32_MAX);
        }
        fields(p + 1632, {UINT32_MAX, 9999});
        fields(p + 1672, {9999, 0x3f800000, 0x3f800000, 0x3f800000, 0x3f800000, 10000, 10000});
        fields(p + 1712, {10000, 10000});
    }
    void constructOne(Kind kind, const Tables &t, const Clock &clock) {
        const auto id = create(sizes[size_t(kind)]);
        auto *p = storage[id].memory.get();
        // The first word is reserved for virtual dispatch. The C++ registry
        // selects methods by kind, including the nested Ghost/Class records.
        switch (kind) {
        case Kind::stageResult:
            for (uint32_t i = 0; i < 6; ++i) {
                auto start = uint32_t(4 + stageStride * i);
                proxy(id, start + 1752);
                stage(p + start, t, clock);
            }
            proxy(id, 10692);
            break;
        case Kind::playerInfo:
            for (size_t i = 0; i < 28; ++i)
                playerRow(p + 308 + i * 128, 0);
            break;
        case Kind::musicRecord:
            for (size_t i = 0; i < songCount * 4; ++i)
                clearRecord(p + 4 + i * recordStride);
            break;
        case Kind::cabinet:
            OriginalCabinet::defaults({p, sizes[size_t(kind)]}, region);
            break;
        case Kind::hitChart:
            for (uint32_t i = 0; i < 3; ++i)
                proxy(id, 15384 + i * 32);
            break;
        case Kind::shopScores:
            proxy(id, 0x3c375c);
            break;
        case Kind::shopDaily:
            for (uint32_t i = 0; i < 2; ++i)
                proxy(id, 1784 + i * 32);
            break;
        case Kind::playerParam: {
            proxy(id, 4);
            const auto head = create(2084);
            link(id, 28, head);
            for (uint32_t field : {0, 4, 8})
                link(head, field, head);
            storage[head].memory[2080] = storage[head].memory[2081] = 1;
            break;
        }
        case Kind::episode:
            for (size_t i = 0; i < 256; ++i)
                put(p + 8 + i * 56, UINT32_MAX);
            break;
        case Kind::rivalScore:
            for (size_t i = 0; i < 3; ++i)
                put(p + 8 + i * 30248, UINT32_MAX);
            break;
        case Kind::myList:
            std::memset(p + 4, 0xff, 62);
            break;
        case Kind::shareBox:
        case Kind::rivalRanking:
            proxy(id, 4);
            break;
        case Kind::justCollection:
            for (size_t i = 0; i < 7; ++i)
                put(p + 4 + 20488 * i, UINT32_MAX);
            break;
        case Kind::charaCard:
            for (size_t i = 0; i < 86; ++i)
                put(p + 4 + 16 * i, UINT32_MAX);
            break;
        case Kind::quest:
            for (size_t i = 0; i < 336; ++i)
                fields(p + 4 + 20 * i, {UINT32_MAX, UINT32_MAX});
            break;
        case Kind::pickUpFriend:
            for (size_t i = 0; i < 10; ++i)
                put(p + 36 + 36 * i, UINT32_MAX);
            break;
        case Kind::ghost:
            for (size_t i = 0; i < 7; ++i) {
                put(p + 4 + 20500 * i, UINT32_MAX);
                fields(p + 143504 + 20 * i, {UINT32_MAX, UINT32_MAX});
            }
            for (size_t i = 0; i < 2; ++i)
                fields(p + 143644 + 20560 * i + 20552, {1, 2});
            break;
        case Kind::generalEvent:
            for (size_t i = 0; i < 10000; ++i)
                put(p + 4 + 24 * i, UINT32_MAX);
            break;
        default:
            break; // Only a class binding or zero-initialized fields.
        }
        registry[size_t(kind)] = id;
        ++info.owners;
    }
    void items(Kind kind, const Tables &t) {
        const bool item = kind == Kind::item;
        const uint32_t stride = item ? 24 : 16;
        for (uint32_t group = 0; group < t.itemCounts.size(); ++group) {
            const auto n = t.itemCounts[group];
            if (!n || n > songCount)
                throw Error("Unsupported game item count");
            const auto id = create(n * stride);
            link(index(kind), 4 + group * 4, id);
            for (uint32_t i = 0; i < n; ++i)
                fields(storage[id].memory.get() + i * stride, {group, i});
            if (item)
                info.itemCount += n;
        }
    }
    void musicInfo(const Tables &t) {
        auto *p = bytes(Kind::musicInfo);
        for (size_t i = 0; i < songCount; ++i) {
            auto *row = p + ruleBase + 144 * i;
            std::memset(row, 0xff, 144);
            put(row + 4, 0);
            put(row + 24, 5);
            put(p + aliasBase + 4 * i, UINT32_MAX);
        }
        for (const auto &entry : t.values) {
            if (entry.song >= songCount || entry.mode >= 4 || entry.slot >= 60)
                continue;
            auto *v = p + 4 + 8 * (entry.slot + 60 * (entry.mode + 4 * entry.song));
            std::memcpy(v, &entry.key, 2);
            put(v + 4, entry.value);
        }
        for (auto [song, alias] : t.aliases)
            if (song < songCount && alias < songCount)
                put(p + aliasBase + 4 * song, alias);
        for (const auto &entry : t.charts) {
            if (entry.song >= songCount || entry.mode >= 4)
                continue;
            auto *v = p + chartBase + 52 * (entry.mode + 4 * entry.song);
            for (size_t i = 0; i < entry.numbers.size(); ++i)
                put(v + i * 4, uint32_t(entry.numbers[i]));
            std::memcpy(v + 36, entry.label.data(), 16);
        }
    }
    void musicRecord(const Tables &t) {
        auto *p = bytes(Kind::musicRecord);
        info.availableCharts = 0;
        for (size_t song = 0; song < songCount; ++song) {
            const auto &row = t.catalog[song];
            const auto *rule =
                bytes(Kind::musicInfo) + ruleBase + 144 * (row.id < songCount ? row.id : 0);
            auto category = word(rule + 24);
            if (category == 5)
                category = row.category;
            for (size_t diff = 0; diff < 4; ++diff) {
                auto *v = p + 4 + recordStride * (song + songCount * diff);
                clearRecord(v);
                fields(v, {uint32_t(song), uint32_t(diff)});
                // The freshly initialized common flag selects 1008CD60. The
                // other branch is not the startup default. No profile unlocks.
                const auto level = word(rule + 28 + 4 * diff);
                const auto adjusted = level == UINT32_MAX ? uint32_t(row.levels[diff]) - 1 : level;
                if (category == 3 && (diff < 3 || row.fourth) && row.levels[diff] < 128 &&
                    adjusted < 15) {
                    put(v + 140, 2);
                    ++info.availableCharts;
                }
            }
        }
        for (size_t i = 0; i < 50; ++i)
            fields(p + 559444 + 12 * i, {UINT32_MAX, UINT32_MAX, 0});
    }
    void shopRanking(Kind k) {
        const auto id = index(k);
        const bool daily = k == Kind::shopDaily;
        const uint32_t groups = daily ? 2 : 4 * songCount;
        const uint32_t width = daily ? 40 : 48, stride = 20 * width + 84;
        auto &storageBlock = storage[id];
        storageBlock.links.reserve(storageBlock.links.size() + groups * 20);
        auto *p = bytes(k);
        // 10080E80 and 10081730 write twenty native bindings per group.
        // Keep the entry ordering separate from the original pointer slots.
        for (uint32_t group = 0; group < groups; ++group) {
            const uint32_t start = 4 + stride * group;
            std::memset(p + start, 0, stride);
            for (uint32_t i = 0; i < 20; ++i) {
                const uint32_t row = start + width * i;
                std::memset(p + row + 24, 0xff, daily ? 4 : 12);
                link(id, start + 20 * width + 4 * i, id, row);
            }
        }
        put(p + 4 + stride * groups, 0);
    }
    void resetRemaining(Kind k, const Tables &t, OriginalRandom *stream) {
        auto *p = bytes(k);
        const auto size = sizes[size_t(k)];
        switch (k) {
        case Kind::hitChart:
            if (!stream)
                throw Error("Missing hit chart random stream");
            info.hitChartRows = populateHitChart({p, size}, work, t, *stream);
            break;
        case Kind::shopScores:
        case Kind::shopDaily:
            shopRanking(k);
            break;
        case Kind::itemShop:
            itemShop = t.shop;
            p[8] = 0;
            info.shopBound = true;
            break;
        case Kind::classCheck:
            std::memset(p + 4, 0, size - 4);
            put(p + 4, UINT32_MAX);
            put(p + 56, UINT32_MAX);
            for (uint32_t i = 0; i < 15; ++i) {
                put(p + 64 + 36 * i, i);
                put(p + 600 + 4 * i, 1);
            }
            break;
        case Kind::playerParam: {
            guestVisits.fill(0);
            guestParameters.fill(0);
            // The constructed map is empty. Preserve its three sentinel
            // links and the iterator proxy; only the size is reset.
            auto &head = storage.at(storage[index(k)].links.at(1).target);
            if (!head.memory[2081] || head.links.size() != 3)
                throw Error("Invalid parameter sentinel");
            put(p + 32, 0);
            break;
        }
        case Kind::episode:
            std::memset(p + 4, 0, size - 4);
            for (size_t i = 0; i < 256; ++i)
                put(p + 8 + i * 56, UINT32_MAX);
            break;
        case Kind::continuation:
            std::memset(p + 4, 0, size - 4);
            break;
        case Kind::topRanker:
            std::memset(p + 4, 0, size - 4);
            for (size_t i = 0; i < songCount * 4; ++i)
                put(p + 28 + 36 * i, UINT32_MAX);
            break;
        case Kind::rivalScore:
            std::memset(p + 4, 0, size - 4);
            for (size_t i = 0; i < 3; ++i)
                put(p + 8 + i * 30248, UINT32_MAX);
            break;
        case Kind::loginBonus:
            for (size_t i = 0; i < 32; ++i)
                fields(p + 4 + 20 * i, {UINT32_MAX, 0, 0, 0, INT32_MAX});
            put(p + 644, 0);
            break;
        case Kind::myList:
            std::memset(p + 4, 0xff, 62);
            p[66] = p[67] = 0;
            break;
        case Kind::shareBox:
        case Kind::rivalRanking:
            // 10007BB0 / 100170F0 erase the initial empty range, leaving
            // the collection proxy bound. Later online data is not present.
            if (word(p + 16) != word(p + 20))
                throw Error("Unexpected populated ranking at startup");
            break;
        case Kind::rankPoints:
            std::memset(p + 4, 0, size - 4);
            break;
        case Kind::justCollection:
            std::memset(p + 4, 0, size - 4);
            for (size_t i = 0; i < 7; ++i)
                put(p + 4 + 20488 * i, UINT32_MAX);
            break;
        case Kind::charaCard:
            std::memset(p + 4, 0, size - 4);
            for (size_t i = 0; i < 86; ++i)
                put(p + 4 + 16 * i, UINT32_MAX);
            break;
        case Kind::quest:
            std::memset(p + 4, 0, size - 4);
            for (size_t i = 0; i < 336; ++i)
                fields(p + 4 + 20 * i, {UINT32_MAX, UINT32_MAX});
            break;
        case Kind::pickUpFriend:
            std::memset(p + 4, 0, size - 4);
            for (size_t i = 0; i < 10; ++i)
                put(p + 36 + 36 * i, UINT32_MAX);
            break;
        case Kind::ghost:
            for (size_t i = 0; i < 7; ++i) {
                auto *v = p + 4 + 20500 * i;
                std::memset(v, 0, 20500);
                put(v, UINT32_MAX);
            }
            for (size_t i = 0; i < 2; ++i) {
                auto *v = p + 143644 + 20560 * i;
                std::memset(v, 0, 20560);
                fields(v + 20552, {1, 2});
            }
            break;
        case Kind::generalEvent:
            std::memset(p + 4, 0, size - 4);
            for (size_t i = 0; i < 10000; ++i)
                put(p + 4 + 24 * i, UINT32_MAX);
            break;
        default:
            throw Error("Unexpected late game data owner");
        }
    }
    void extra(Auxiliary kind) {
        const bool tree = kind == Auxiliary::tree;
        const auto id = create(tree ? 32 : 24);
        proxy(id, 0);
        if (tree) {
            auto head = create(44);
            link(id, 24, head);
            for (uint32_t field : {0, 4, 8})
                link(head, field, head);
            storage[head].memory[40] = storage[head].memory[41] = 1;
        }
        secondary[size_t(kind)] = id;
        ++info.auxiliaries;
    }
    void resetOne(Kind k, const Tables &t, const Clock &clock, const Location &location) {
        auto *p = bytes(k);
        switch (k) {
        case Kind::common:
            p[6] = 1;
            fields(p + 8, {852, 1, 50});
            break;
        case Kind::phase:
            for (size_t i = 0; i < 9; ++i)
                put(p + 16 + 16 * i, INT32_MAX);
            for (size_t i = 0; i < 91; ++i) {
                p[148 + 12 * i] = (i < 4 || i == 6);
                put(p + 156 + 12 * i, INT32_MAX);
            }
            break;
        case Kind::stageResult:
            for (uint32_t i = 0; i < 6; ++i) {
                auto *v = p + 4 + stageStride * i;
                stage(v, t, clock);
                put(v + 1776, i);
            }
            fields(p + 10684, {0, 0});
            // 100A4C90: stage bounds, followed by the three derived values.
            bounds = {0, 768, 80, 1222, 204, 1098, 128, 640, 431, 871, 0, 0, 0, 0, 0, 0};
            bounds[13] = bounds[5] - bounds[4];
            bounds[14] = bounds[3] - bounds[5];
            bounds[15] = (bounds[4] + bounds[5]) / 2;
            break;
        case Kind::account:
            std::memset(p + 8, 0, 22);
            std::memset(p + 32, 0, 79);
            std::memset(p + 112, 0, 13);
            std::memset(p + 128, 0, 40);
            info.locationRead = false;
            for (size_t i = 0; i < 5; ++i)
                put(p + 32 + i * 4, 1);
            if (const auto id = location()) {
                text(p + 116, 9, *id);
                info.locationRead = true;
            }
            break;
        case Kind::item:
        case Kind::announcement:
            items(k, t);
            break;
        case Kind::playerInfo:
            text(p + 4, 17, t.names[0]);
            std::memset(p + 4 + 68, 0xff, 40);
            put(p + 4 + 176, UINT32_MAX);
            put(p + 4 + 212, UINT32_MAX);
            std::memset(p + 308, 0, 28 * 128);
            for (uint32_t i = 0; i < 28; ++i)
                playerRow(p + 308 + i * 128, i);
            break;
        case Kind::playerConfig:
            // 10089100 -> 10089930. All item flags are clear on this first
            // pass so the validated defaults remain selected.
            put(p + 16, 1);
            p[20] = p[21] = 1;
            std::memset(p + 24, 0xff, 40);
            fields(p + 64, {852, 0, 852, 0, 2});
            fields(p + 96, {7, 34, 0, 0, UINT32_MAX, UINT32_MAX});
            fields(p + 152, {100, 100, 3});
            break;
        case Kind::musicInfo:
            musicInfo(t);
            break;
        case Kind::musicRecord:
            musicRecord(t);
            break;
        default:
            throw Error("Unrecovered game data initializer");
        }
    }
    // The two cold item owners allocate the arrays. Their +40 methods
    // clear fields in place, keeping the category, serial and native links.
    Byte *itemArray(Kind k, uint32_t group, const Tables &t) {
        const auto &ref = storage[index(k)].links.at(group);
        auto &array = storage.at(ref.target);
        const auto stride = k == Kind::item ? 24u : 16u;
        if (ref.field != 4 + group * 4 || array.size / stride != t.itemCounts.at(group))
            throw Error("Changed game item category");
        return array.memory.get();
    }
    bool canGrant(const Tables &t,unsigned group,unsigned id) {
        if (group >= t.itemCounts.size() || id >= t.itemCounts[group]) return false;
        if (group) return !itemArray(Kind::item,group,t)[24*id+21];
        const auto &song = t.catalog.at(id);
        const auto index = song.id < songCount ? song.id : 0;
        const auto category = word(bytes(Kind::musicInfo)+ruleBase+144*index+24);
        return (category == 5 ? song.category : category) != 0;
    }
    void grant(const Tables &t,const Clock &clock,const OriginalProcesses::PostCaution::Unlock &u) {
        auto *config = bytes(Kind::playerConfig);
        auto *records = bytes(Kind::musicRecord);
        auto rule = [&](uint32_t song) {
            const auto id = t.catalog[song].id;
            return bytes(Kind::musicInfo)+ruleBase+144*(id < songCount ? id : 0);
        };
        auto assign = [&](unsigned group,unsigned id,uint32_t mask) {
            if (id >= t.itemCounts[group]) return;
            auto *item = itemArray(Kind::item,group,t)+24*id;
            if (word(item+12) <= 1) {
                put(item+12,2);
                item[20] = 1;
            }
            const auto old = word(item+8);
            const auto value = group == 13 ? uint32_t(std::max(int32_t(old),int32_t(mask))) : old|mask;
            if (value != old) {
                put(item+8,value);
                item[20] = 1;
                put(item+16,uint32_t(clock()/1000)+32400);
            }
        };
        const bool linked = u.group == 13 && int32_t(u.parameter) >= 8;
        if (!u.group || linked) {
            const auto mask = linked ? u.extra : u.parameter;
            const auto &song = t.catalog[u.id];
            const auto *info = rule(u.id);
            const auto category = word(info+24);
            if (category == 5 ? song.category : category) {
                for (unsigned j = 0; j < 4; ++j) {
                    if (!(mask & (1u<<j)) || song.levels[j] >= 128) continue;
                    const auto level = word(info+28+4*j);
                    if ((level == UINT32_MAX ? unsigned(song.levels[j])-1 : level) <= 14)
                        put(records+0x90+recordStride*(u.id+songCount*j),2);
                }
            }
            put(config+0x48,u.id);
            put(config+0x4c,0);
            if (linked) assign(0,u.id,mask);
        }
        assign(u.group,u.id,u.parameter);
    }
    void resetItems(Kind k, const Tables &t) {
        const auto stride = k == Kind::item ? 24u : 16u;
        for (uint32_t group = 0; group < t.itemCounts.size(); ++group) {
            auto *p = itemArray(k, group, t);
            for (uint32_t i = 0; i < t.itemCounts[group]; ++i)
                std::memset(p + stride * i + 8, 0, stride - 10);
        }
    }
    void initialItems(const Tables &t, const Clock &clock) {
        // 100A7320 -> 100B0BF0 -> 10085F70. Do not combine the clock
        // samples: a newly equipped item writes its time twice.
        auto assign = [&](uint32_t group, uint32_t serial, bool equip) {
            if (group >= t.itemCounts.size() || serial >= t.itemCounts[group])
                return;
            auto *p = itemArray(Kind::item, group, t) + 24 * serial;
            if (!p[21] && !word(p + 12)) {
                put(p + 12, 1);
                put(p + 16, uint32_t(clock() / 1000) + 32400u);
            }
            if (equip) {
                put(p + 8, word(p + 8) | 1);
                put(p + 12, 2);
                p[20] = 1;
                put(p + 16, uint32_t(clock() / 1000) + 32400u);
            }
        };
        assign(6, 0, false);
        assign(7, 0, false);
        assign(7, 1, false);
        for (uint32_t group = 9; group <= 12; ++group)
            assign(group, 0, true);
        for (auto [group, serial] : t.sessionItems)
            assign(group, serial, false);
    }
};
OriginalGameData::OriginalGameData(Allocate alloc)
    : impl_(std::make_unique<Impl>(std::move(alloc))) {}
OriginalGameData::~OriginalGameData() = default;
void OriginalGameData::construct(const Tables &t, uint32_t region, const Clock &clock) {
    auto &d = *impl_;
    if (d.started || !clock || region > 3)
        throw Error("Invalid game data construction");
    d.started = true;
    d.region = region;
    for (size_t i = 0; i < count; ++i)
        d.constructOne(Kind(i), t, clock);
}
void OriginalGameData::initialize(const Tables &t, const Clock &clock, const Location &location,
                                  const Before &before, const OriginalCabinet::Services *cabinet) {
    auto &d = *impl_;
    if (d.info.owners != count || d.dispatching || !clock || !location)
        throw Error("Invalid game data dispatch");
    d.dispatching = true;
    for (size_t i = 0; i < size_t(Kind::hitChart); ++i) {
        const auto k = Kind(i);
        if (before)
            before(k);
        if (k < Kind::cabinet) {
            d.resetOne(k, t, clock, location);
            ++d.info.initialized;
            continue;
        }
        if (!cabinet)
            break;
        AvsArenaSpan area{d.bytes(k), sizes[i]};
        if (k == Kind::cabinet)
            d.info.cabinet = OriginalCabinet::initialize(area, d.region, *cabinet);
        else if (k == Kind::playLog)
            OriginalCabinet::readPlayLog(area, *cabinet, d.info.cabinet);
        else
            throw Error("Unrecovered game data dispatch");
        ++d.info.initialized;
    }
}
void OriginalGameData::finish(const Tables &t, OriginalRandom &stream, const Before &before,
                              const BeforeAuxiliary &beforeAux) {
    auto &d = *impl_;
    if (d.finishing || d.info.initialized != size_t(Kind::hitChart))
        throw Error("Game data is not ready for rankings");
    d.finishing = true;
    for (size_t i = size_t(Kind::hitChart); i < count; ++i) {
        if (before)
            before(Kind(i));
        d.resetRemaining(Kind(i), t, &stream);
        ++d.info.initialized;
    }
    // The selected cold start has none of the four preexisting owner flags.
    for (size_t i = 0; i < size_t(Auxiliary::count); ++i) {
        if (beforeAux)
            beforeAux(Auxiliary(i));
        d.extra(Auxiliary(i));
    }
}
void OriginalGameData::resetSession(const Tables &t, const Clock &clock, const Location &location,
                                    const Before &before) {
    auto &d = *impl_;
    if (!clock || !location || d.info.initialized != count ||
        d.info.auxiliaries != size_t(Auxiliary::count))
        throw Error("Session reset requires initialized game data");
    if (d.bytes(Kind::account)[24] || d.bytes(Kind::common)[4])
        throw Error("Active account or alternate music state is not bound for TEST");
    d.battle = {};
    // 10090650 intentionally excludes cabinet, play log, rankings and
    // continuation. The music record reset reads the previous music rules.
    constexpr Kind order[] = {
        Kind::stageResult,  Kind::account,      Kind::musicRecord,  Kind::item,
        Kind::announcement, Kind::playerInfo,   Kind::playerConfig, Kind::playerParam,
        Kind::episode,      Kind::common,       Kind::phase,        Kind::musicInfo,
        Kind::itemShop,     Kind::classCheck,   Kind::rivalScore,   Kind::myList,
        Kind::shareBox,     Kind::rivalRanking, Kind::rankPoints,   Kind::justCollection,
        Kind::charaCard,    Kind::quest,        Kind::pickUpFriend, Kind::ghost,
        Kind::generalEvent};
    for (const auto k : order) {
        if (before)
            before(k);
        switch (k) {
        case Kind::item:
        case Kind::announcement:
            d.resetItems(k, t);
            break;
        case Kind::common:
            put(d.bytes(k) + 12, 1);
            break;
        case Kind::phase:
            break; // 10090E70 is empty.
        case Kind::musicInfo:
            for (size_t i = 0; i < songCount; ++i)
                fields(d.bytes(k) + ruleBase + 144 * i, {UINT32_MAX, 0});
            break;
        default:
            if (k < Kind::cabinet)
                d.resetOne(k, t, clock, location);
            else
                d.resetRemaining(k, t, nullptr);
        }
    }
    d.initialItems(t, clock);
}
void OriginalGameData::cancelCardSession() {
    auto &d = *impl_;
    if (d.info.initialized != count) throw Error("Card exit requires initialized game data");
    auto *cabinet = d.bytes(Kind::cabinet);
    put(cabinet+16,word(cabinet+48));
    resetContinuation();
}
void OriginalGameData::setAlternateMode(bool enabled) {
    auto &d = *impl_;
    if (d.info.initialized != count) throw Error("Missing common mode record");
    d.bytes(Kind::common)[4] = uint8_t(enabled);
}
void OriginalGameData::refreshCoinOptions(uint32_t seconds,const OriginalCabinet::Services &services) {
    auto &d = *impl_;
    if (d.info.initialized != count) throw Error("Missing card-entry cabinet");
    OriginalCabinet::refreshOptions({d.bytes(Kind::cabinet),OriginalCabinet::size},
                                    seconds,services,d.info.cabinet);
}
void OriginalGameData::resetContinuation() {
    auto &d = *impl_;
    if (d.info.initialized != count) throw Error("Continuation reset without game data");
    // 10091180 forwards to 100911D0. The padding byte at +39 survives.
    auto *continuation = d.bytes(Kind::continuation);
    std::memset(continuation+4,0,35);
    put(continuation+40,0);
}
void OriginalGameData::beginGuestSession(const Tables &t,uint16_t start,uint16_t extra,
                                         bool premium,const Clock &clock) {
    auto &d = *impl_;
    if (d.info.initialized != count || !clock) throw Error("Guest session data unavailable");
    auto *account = d.bytes(Kind::account);
    auto *player = d.bytes(Kind::playerInfo);
    // 10091280 has no writes. 100BEF70 takes the guest branch at 100BF0D4.
    std::memset(account+0x16,0,6);
    std::memcpy(account+0x38,&start,sizeof(start));
    std::memcpy(account+0x3a,&extra,sizeof(extra));
    if (!word(account+0x88) && !word(account+0x8c)) {
        const auto stamp = clock();
        std::memcpy(account+0x88,&stamp,sizeof(stamp));
    }
    put(player+0xe0,premium ? 5 : 3);
    auto *music = d.bytes(Kind::musicInfo);
    auto *records = d.bytes(Kind::musicRecord);
    assignSessionLevels(music,records,int32_t(word(player+24)),t);
    if (d.bytes(Kind::common)[4]) return;
    // 100AE6B0: skip any song with a previously available chart.
    // 100AE570 requires account +24 and has no guest writes.
    for (const auto &entry : t.guestUnlocks) {
        if (entry.phase >= 9 || entry.song >= songCount || entry.song >= t.itemCounts[0])
            throw Error("Invalid guest phase rule");
        const auto phase = word(d.bytes(Kind::phase)+4+16*entry.phase);
        if (int32_t(phase) < int32_t(entry.minimum)) continue;
        bool available = false;
        for (unsigned j = 0; j < 4; ++j)
            if (word(records+0x90+recordStride*(entry.song+songCount*j)) == 2) available = true;
        if (available) continue;
        const auto &song = t.catalog[entry.song];
        const auto *rule = music+ruleBase+144*(song.id < songCount ? song.id : 0);
        const auto category = word(rule+24);
        if (!(category == 5 ? song.category : category)) continue;
        for (unsigned j = 0; j < 4; ++j) {
            if (!(entry.mask & (1u<<j)) || song.levels[j] >= 128) continue;
            const auto overrideLevel = word(rule+28+4*j);
            const auto level = overrideLevel == UINT32_MAX ? unsigned(song.levels[j])-1 : overrideLevel;
            if (level <= 14) put(records+0x90+recordStride*(entry.song+songCount*j),2);
        }
        auto *config = d.bytes(Kind::playerConfig);
        put(config+0x48,entry.song);
        put(config+0x4c,0);
        auto *item = d.itemArray(Kind::item,0,t)+24*entry.song;
        if (word(item+12) <= 1) {
            put(item+12,2);
            item[20] = 1;
        }
        if ((word(item+8) | entry.mask) != word(item+8)) {
            put(item+8,word(item+8) | entry.mask);
            item[20] = 1;
            put(item+16,uint32_t(clock()/1000)+32400);
        }
    }
}
uint32_t OriginalGameData::guestRegion(unsigned region,std::string_view country,std::string_view area) {
    const unsigned fallback = region == 0 ? 0 : region == 2 ? 49 : 53;
    if (country.empty()) return fallback;
    if (country == "JP") {
        if (area.empty()) return fallback;
        if (area.size() < 3) throw Error("Invalid facility region");
        unsigned value = 0;
        for (char c : area.substr(3,2)) {
            if (c < '0' || c > '9') break;
            value = value*10+unsigned(c-'0');
        }
        return value;
    }
    if (country == "HK") return 48;
    if (country == "KR") return 49;
    if (country == "TW") return 50;
    if (country == "US") return 51;
    if (country == "GB" || country == "IT" || country == "ES" || country == "FR" || country == "PT") return 52;
    return 53;
}
void OriginalGameData::recordGuestRegion(uint32_t code) {
    auto &d = *impl_;
    if (d.info.initialized != count) throw Error("Guest region requires initialized game data");
    if (!code || code >= d.guestVisits.size() || ++d.guestVisits[code] != 1) return;
    // 100AAA70 -> 10088B60. The type-5 episode is volatile.
    auto *account = d.bytes(Kind::account);
    const uint64_t time = word(account+0x88) | (uint64_t(word(account+0x8c))<<32);
    auto *episode = d.bytes(Kind::episode);
    for (unsigned i = 0; i < 256; ++i) {
        auto *row = episode+4+56*i;
        if (word(row+4) != UINT32_MAX) continue;
        std::memset(row,0,56);
        fields(row,{word(account+8),5,code});
        put(row+48,uint32_t(time/1000)+1);
        break;
    }
}
void OriginalGameData::completeGuestSession(bool tutorialOrPartner) {
    if (impl_->info.initialized != count) throw Error("Guest session not initialized");
    impl_->bytes(Kind::playerInfo)[0x70] = tutorialOrPartner;
}
void OriginalGameData::prepareGuestStart(const Tables &t, uint32_t result) {
    // 100BEBB0 -> 1008C790. Only session memory is updated.
    auto &d = *impl_;
    if (d.info.initialized != count) throw Error("Guest start requires initialized game data");
    const auto &links = d.storage.at(d.index(Kind::item)).links;
    const auto songs = std::find_if(links.begin(),links.end(),[](const auto &r){ return r.field == 4; });
    if (songs == links.end()) throw Error("Missing song item table");
    const auto &items = d.storage.at(songs->target);
    if (songs->offset || items.size != songCount*24) throw Error("Invalid song item capacity");
    put(d.bytes(Kind::account)+12,result);
    const auto *rules = d.bytes(Kind::musicInfo)+ruleBase;
    auto *records = d.bytes(Kind::musicRecord);
    for (unsigned i = 0; i < songCount; ++i) {
        const auto *item = items.memory.get()+24*i;
        if (word(item+12) != 2) continue;
        const auto &song = t.catalog[i];
        const auto *rule = rules+144*(song.id < songCount ? song.id : 0);
        const unsigned category = word(rule+24);
        if (!(category == 5 ? song.category : category)) continue;
        for (unsigned j = 0; j < 4; ++j) {
            if (!(word(item+8) & (1u<<j)) || song.levels[j] >= 128) continue;
            const unsigned level = word(rule+28+4*j);
            const auto adjusted = level == UINT32_MAX ? unsigned(song.levels[j])-1 : level;
            if (adjusted <= 14) put(records+0x90+recordStride*(i+songCount*j),2);
        }
    }
}
void OriginalGameData::equipModeItem(const Tables &tables,unsigned group,unsigned id) {
    // 1012DC60 calls 100891E0 only for item groups 1..5.
    constexpr unsigned offsets[] = {0x88,0x54,0x8c,0x90,0x94};
    if (impl_->info.initialized != count) throw Error("Mode equipment owner unavailable");
    if (group < 1 || group > 5 || id >= tables.itemCounts[group]) return;
    put(impl_->bytes(Kind::playerConfig)+offsets[group-1],id);
}
namespace {
float recordTotal(const Byte *records) {
    // 100AD0E0 rounds the accumulator to float after each of 50 additions.
    float total = 0;
    for (unsigned i = 0; i < 50; ++i) {
        float value;
        std::memcpy(&value,records+0x8895c+12*i,4);
        total += value;
    }
    return total;
}
unsigned battleStageType(unsigned allowance,unsigned round) {
    // 100AF850 uses the configured count minus one. The premium flag
    // raises it by one before the original switch.
    switch (round) {
    case 0: return allowance ? 0 : 3;
    case 1: return allowance == 1 ? 3 : allowance ? 1 : 4;
    case 2: return allowance == 2 ? 3 : allowance == 1 ? 4 : 2;
    case 3: return 3+(allowance == 2);
    case 4: return 3+(allowance == 3);
    case 5: return 4;
    default: return 3;
    }
}
int selectionLevelLimit(const Tables &tables,const Byte *records,const Byte *account,
                        const Byte *stages,const Byte *cabinet) {
    const auto round = word(stages+0x29bc), mode = word(stages+0x29c0);
    const auto allowance = mode < 2 ? word(cabinet+20+mode*4)+unsigned(account[23] != 0) : 2u;
    const auto type = battleStageType(allowance,round);
    const bool unrestricted = word(cabinet+4) == 1 || mode == 2 || type == 3 || type == 4;
    unsigned tier = 0;
    if (!unrestricted && account[24]) {
        const float total = recordTotal(records);
        for (float cutoff : {1000.f,2500.f,4000.f,5500.f,7000.f,8500.f})
            tier += total >= cutoff;
    }
    return unrestricted ? 15 : tables.selectionLimits[tier][std::clamp(int32_t(round),0,2)];
}
int battleLevel(const Byte *music,const Tables::SongRule &song,unsigned difficulty) {
    if (difficulty >= 4 || song.levels[difficulty] >= 128) return -1;
    const auto *rule = music+ruleBase+144*(song.id < songCount ? song.id : 0);
    auto level = word(rule+28+4*difficulty);
    if (level == UINT32_MAX) level = unsigned(song.levels[difficulty])-1;
    return level <= 14 ? int(level) : -1;
}
void setSongFilters(Byte *dst,uint32_t low,uint32_t high) {
    // 10079570 and 10079660 unpack three independent 16-bit groups.
    const uint64_t mask = uint64_t(low) | uint64_t(high)<<32;
    unsigned next = 1;
    constexpr unsigned counts[] = {15,8,7};
    for (unsigned group = 0; group < 3; ++group)
        for (unsigned i = 0; i < counts[group]; ++i)
            dst[next++] = uint8_t((mask>>(16*group+i))&1);
}
} // namespace

std::array<int32_t,9> OriginalGameData::chartStatistics(const SheetCounts &c) {
    // 100B31C0 uses sheet +120 (long ticks) and +112 (events after the
    // last Just Reflec). Keep the low 32 bits before signed division.
    std::array<int32_t,9> values{};
    for (unsigned side = 0; side < 2; ++side) {
        values[side] = c.total[side];
        values[2+side] = c.longTicks[side];
        const auto base = int32_t(uint32_t(c.total[side]) - uint32_t(c.longTicks[side]));
        const auto rate = base <= 200 ? 5u : base <= 400 ? 4u : 3u; // 10292674, stride 20
        const auto events = uint32_t(base) - uint32_t(c.afterJustReflec[side]);
        values[4+side] = int32_t(rate * events) / 100;
    }
    values[6] = c.speedAverage;
    values[7] = c.speedMinimum;
    values[8] = c.speedMaximum;
    return values;
}

OriginalGameData::ChartRepairResult OriginalGameData::repairCharts(
    const Tables &tables, const ChartStats &load) {
    if (impl_->info.initialized <= size_t(Kind::musicInfo))
        throw Error("Chart repair requires initialized music information");
    auto *music = impl_->bytes(Kind::musicInfo);
    ChartRepairResult result;
    for (unsigned i = 0; i < songCount; ++i) {
        const auto &song = tables.catalog[i];
        const auto *rule = music + ruleBase + 144 * (song.id < songCount ? song.id : 0);
        const auto category = word(rule + 24);
        if (!(category == 5 ? song.category : category)) continue;
        for (unsigned diff = 0; diff < 4; ++diff) {
            if (battleLevel(music,song,diff) < 0) continue;
            ++result.eligible;
            // A positive total replaces both sides. Otherwise either zero
            // in the signed chart table triggers a load, even on difficulty 3.
            if (int32_t(word(rule + 44 + 4*diff)) > 0) continue;
            if (song.id >= songCount) {
                result.uncovered.push_back({i,diff});
                continue;
            }
            const auto *chart = music + chartBase + 52 * (4*song.id + diff);
            if (word(chart) && word(chart + 4)) continue;
            const auto counts = load ? load(i,diff) : std::nullopt;
            if (!counts || counts->total[0] <= 0) {
                result.uncovered.push_back({i,diff});
                continue;
            }
            // 100B35F5 passes the catalog index in EBX and pushes difficulty.
            // Only side zero is published to the six shared override banks.
            const auto values = chartStatistics(*counts);
            auto *dst = music + ruleBase + 144*i + 4*diff;
            put(dst + 44, uint32_t(values[0]));
            put(dst + 60, uint32_t(values[4]));
            put(dst + 76, uint32_t(values[2]));
            put(dst + 92, uint32_t(values[6]));
            put(dst + 108, uint32_t(values[7]));
            put(dst + 124, uint32_t(values[8]));
            ++result.repaired;
        }
    }
    return result;
}

const OriginalGameData::Battle &OriginalGameData::battle() const { return impl_->battle; }

unsigned OriginalGameData::menuRound() const {
    auto &d = *impl_;
    if (d.info.initialized != count) throw Error("Missing menu round state");
    const auto *stage = d.bytes(Kind::stageResult);
    const auto mode = word(stage+10688);
    const auto allowance = mode < 2 ? word(d.bytes(Kind::cabinet)+20+4*mode) +
                                       unsigned(d.bytes(Kind::account)[23] != 0) : 2u;
    return battleStageType(allowance,word(stage+10684));
}

void OriginalGameData::finishGuestPlay(const Clock &clock) {
    auto &d = *impl_;
    if (d.info.initialized != count || !clock) throw Error("Missing guest end context");
    auto *account = d.bytes(Kind::account);
    if (account[24]) throw Error("Card-backed play end unavailable");
    // 100BDE37 stores the full AVS millisecond timestamp before the flags.
    const uint64_t now = clock();
    std::memcpy(account+160,&now,sizeof(now));
    account[21] = uint8_t(word(d.bytes(Kind::stageResult)+10688));
    account[20] = 1;
}
uint32_t OriginalGameData::guestDuration() const {
    auto &d = *impl_;
    if (d.info.initialized != count) throw Error("Guest duration without game data");
    const auto *account = d.bytes(Kind::account);
    if (!account[20] || account[24]) throw Error("Missing guest end timestamp");
    uint64_t start, end;
    std::memcpy(&start,account+136,sizeof(start));
    std::memcpy(&end,account+160,sizeof(end));
    // 100BCB40 uses unsigned 64-bit division, then tests the low DWORD.
    const auto seconds = uint32_t((end-start)/1000);
    return seconds & 0x80000000u ? 600u : seconds;
}
void OriginalGameData::beginBattle(const Tables &tables,bool local) {
    auto &d = *impl_;
    if (d.info.initialized != count) throw Error("Battle data unavailable");
    // 10170620 / 10178970 -> 100ED0E0. Re-evaluate the current records
    // even when the entry session already assigned the same levels.
    assignSessionLevels(d.bytes(Kind::musicInfo),d.bytes(Kind::musicRecord),
                        int32_t(word(d.bytes(Kind::playerInfo)+24)),tables);
    d.battle = {};
    auto *p = d.battle.setup.data();
    fields(p,{unsigned(local),0,852,0});
    // 100797B0 embeds the 10089100 defaults at +0x18.
    auto *config = p+0x18;
    put(config+8,1);
    config[12] = config[13] = 1;
    std::memset(config+16,0xff,40);
    fields(config+56,{852,0,852,0,2});
    fields(config+88,{7,34,0,0,UINT32_MAX,UINT32_MAX});
    fields(p+168,{100,100,3});
    setSongFilters(p+0xf8,0,0);
    put(d.bytes(Kind::stageResult)+0x29c0,local);
    d.battle.active = true;
}

void OriginalGameData::beforeBattleScene(const Tables &tables,unsigned scene) {
    auto &d = *impl_;
    auto &battle = d.battle;
    if (!battle.active) throw Error("Missing battle flow");
    const auto *music = d.bytes(Kind::musicInfo);
    auto *records = d.bytes(Kind::musicRecord);
    if (scene == 25) {
        // 100ED4BD -> 1008C740 -> 1008C4C0 clears playable records in
        // the alternate cabinet branch. Other catalog entries are retained.
        if (!d.bytes(Kind::common)[4]) return;
        for (unsigned i = 0; i < songCount; ++i) {
            const auto &song = tables.catalog[i];
            if (song.availability > 1) continue;
            const auto category = word(music+ruleBase+144*(song.id < songCount ? song.id : 0)+24);
            if (!(category == 5 ? song.category : category)) continue;
            for (unsigned j = 0; j < 4; ++j)
                if (battleLevel(music,song,j) >= 0)
                    put(records+0x90+recordStride*(i+songCount*j),0);
        }
        return;
    }
    auto *info = d.bytes(Kind::playerInfo);
    if (scene == 35 && info[0xd4]) throw Error("Special battle preparation 100ED1C9 unavailable");
    if (scene != 26) return;
    // 100ED331 prepares the result scene and writes the continuation flag.
    auto *stages = d.bytes(Kind::stageResult);
    const auto current = word(stages+0x29bc);
    auto *row = stages+4+stageStride*(current < 6 ? current : 0);
    const auto id = word(row+8), difficulty = word(row+12);
    const auto premium = d.bytes(Kind::account)[23] != 0;
    bool owned = false;
    for (unsigned chart = 0; chart < 4; ++chart)
        owned |= word(records+0x90+recordStride*(864+songCount*chart)) == 2;
    if (!owned && (premium || d.region == 2) && !word(row) && word(row+4) == 3 && id < songCount) {
        const auto level = battleLevel(music,tables.catalog[id],difficulty);
        if (int32_t(word(d.bytes(Kind::phase)+20)) < 3) {
            if (difficulty == 3 && level >= 12 && word(row+1460) == word(row+1480)+word(row+1492))
                info[0xd4] = 1;
        } else {
            const auto score = word(row+0x5e4)&0xffff, grade = word(row+1516);
            if (level >= 11 && score >= 9800 && score <= 10000 && word(row+1504) == word(row+1460) &&
                (grade == 3 || grade == 4)) info[0xd4] = 1;
        }
    }
    const bool local = word(battle.setup.data()) == 1;
    const auto allowance = word(d.bytes(Kind::cabinet)+(local ? 24 : 20))+premium;
    const auto type = battleStageType(allowance,battle.round);
    const auto outcome = word(row+0x5e8);
    row[297] = local ? type != 3 && type != 4 :
               type == 3 ? info[0xd4] : type != 4 && (!outcome || outcome == 2);
    if (const auto opponent = word(row+1140)) {
        const auto slot = std::min(5u,battle.opponentCount);
        battle.opponents[slot] = opponent;
        battle.opponentCount = slot+1;
    }
}

unsigned OriginalGameData::nextBattleScene(unsigned previous) {
    auto &d = *impl_;
    if (!d.battle.active) throw Error("Missing battle continuation");
    // 100ECFC0 -> 100ECF40. The five-value round and six-entry stage
    // cursor advance independently and only after a continuing result.
    switch (previous) {
    case 25: return 35;
    case 35: return 37;
    case 37: return 26;
    case 26: {
        auto *stages = d.bytes(Kind::stageResult);
        const auto index = word(stages+0x29bc);
        if (!stages[301+stageStride*(index < 6 ? index : 0)]) break;
        d.battle.round = d.battle.round < 4 ? d.battle.round+1 : 0;
        put(stages+0x29bc,index < 5 ? index+1 : 0);
        return d.bytes(Kind::playerInfo)[0xd4] ? 35 : 25;
    }
    }
    return OriginalProcessTable::end;
}

OriginalProcesses::PostCaution::MusicSelectEntry OriginalGameData::enterMusicSelect(
    const Tables &tables,const Clock &clock) {
    auto &d = *impl_;
    if (!d.battle.active || !clock || word(d.bytes(Kind::playerParam)+32))
        throw Error("Music selection session unavailable");
    const auto *account = d.bytes(Kind::account);
    // 10065110 divides AVS clock 1 by 1000. AVS ordinal 255 returns the
    // zero-based UTC month at byte 12, independently of the host time zone.
    const auto now = std::time_t(uint32_t(clock()/1000));
    std::tm calendar{};
#ifdef _WIN32
    if (gmtime_s(&calendar,&now)) throw Error("Music selection clock unavailable");
#else
    if (!gmtime_r(&now,&calendar)) throw Error("Music selection clock unavailable");
#endif
    auto &flags = d.battle.selectionFlags;
    std::vector<unsigned> randomRows;
    for (unsigned i = 0; i < flags.size(); ++i) {
        const auto &rule = tables.selectionRules[i];
        flags[i] = !rule.type || (rule.type == 2 && rule.month == calendar.tm_mon+1);
        if (rule.type == 1) randomRows.push_back(i);
    }
    auto rng = OriginalRandom::seeded(12345u*word(account+8));
    for (unsigned i = 1; i < randomRows.size(); ++i)
        std::swap(randomRows[i],randomRows[(rng.next()&0x7fffffff)%(i+1)]);
    // Player parameter values begin at +12, so +164 and +176 are 38 and 41.
    for (unsigned i = 0; i < std::min<size_t>(randomRows.size(),d.guestParameters[38]); ++i)
        flags[randomRows[i]] = 1;
    const bool first = !word(d.bytes(Kind::stageResult)+0x29bc) &&
                       (!account[24] || int32_t(word(account+32)) <= 1);
    return {first,!word(d.battle.setup.data()),d.guestParameters[41]};
}

bool OriginalGameData::prepareMusicSelect() {
    auto &d = *impl_;
    if (!d.battle.active) throw Error("Missing music selection context");
    // 100E41E0 snapshots both live configuration blocks before construction.
    auto *p = d.battle.setup.data();
    const auto *config = d.bytes(Kind::playerConfig);
    std::memcpy(p+0x18,config+8,128);
    std::memcpy(p+0x98,config+136,92);
    setSongFilters(p+0xf8,word(p+0x88),word(p+0x8c));
    put(p+0xe4,0);
    fields(p+8,{word(config+0x48),word(config+0x4c)});
    const auto allowance = word(d.bytes(Kind::cabinet)+(word(p) ? 24 : 20))+
                           unsigned(d.bytes(Kind::account)[23] != 0);
    put(p+4,battleStageType(allowance,word(d.bytes(Kind::stageResult)+0x29bc)));
    return !word(p+0x78);
}
bool OriginalGameData::finishMusicSelect(const Tables &tables,bool networkFlag) {
    // 10120390 walks all 945 records, using each catalog ID for the
    // ownership check even when it differs from the loop index.
    auto &d = *impl_;
    if (!d.battle.active) throw Error("No music selection owner");
    auto &state = d.battle;
    const auto *music = d.bytes(Kind::musicInfo);
    const auto *records = d.bytes(Kind::musicRecord);
    const auto *account = d.bytes(Kind::account);
    const auto *stages = d.bytes(Kind::stageResult);
    const auto *cabinet = d.bytes(Kind::cabinet);
    const int limit = selectionLevelLimit(tables,records,account,stages,cabinet);
    state.songs.fill(0);
    for (unsigned i = 0; i < songCount; ++i) {
        const auto &song = tables.catalog[i];
        const auto category = word(music+ruleBase+144*(song.id < songCount ? song.id : 0)+24);
        const bool enabled = (category == 5 ? song.category : category) != 0;
        for (unsigned j = 0; j < 4; ++j) {
            const auto level = battleLevel(music,song,j);
            const auto status = song.id < songCount ? word(records+0x90+recordStride*(song.id+songCount*j)) : 0;
            const bool visible = enabled && level >= 0 && level <= limit && (status == 1 || status == 2);
            state.charts[i][j] = visible;
            state.songs[i] |= visible;
        }
    }
    return account[24] && networkFlag && int32_t(word(d.bytes(Kind::phase)+52)) >= 1;
}
OriginalProcesses::PostCaution::MemoryWindow
OriginalGameData::musicMemory(const Tables &tables,bool enabled) {
    auto &d = *impl_;
    if (!d.battle.active) throw Error("Missing battle memory context");
    OriginalProcesses::PostCaution::MemoryWindow result;
    result.local = word(d.bytes(Kind::stageResult)+0x29c0) == 1;
    result.enabled = enabled;
    const auto phase = int32_t(word(d.bytes(Kind::phase)+20));
    if (!enabled || phase < 19 || phase >= 22) return result;
    // 10105DE0 checks all twelve bits of the first page, then nine on
    // the second. 101054F0 corrects the saved page only on event entry.
    if (word(d.bytes(Kind::playerParam)+32)) throw Error("Missing memory parameter map");
    const auto *flags = d.guestParameters.data()+58;
    if ((flags[0]&0xfff) == 0xfff && (flags[1]&0x1ff) == 0x1ff) return result;
    result.event = true;
    auto &page = d.guestParameters[57];
    if (page >= 2) page = 0;
    result.page = page;
    for (unsigned i = 0; i < result.cards.size(); ++i) {
        auto &card = result.cards[i];
        card.song = tables.composerSongs[i];
        card.difficulty = tables.composerDifficulties[i];
        if (card.song >= songCount || card.difficulty >= 4 || card.song >= tables.unlockSongs.size())
            throw Error("Invalid composer chart");
        const auto level = battleLevel(d.bytes(Kind::musicInfo),tables.catalog[card.song],card.difficulty);
        if (level < 0) throw Error("Unavailable composer difficulty");
        card.level = unsigned(level);
        card.jacket = tables.unlockSongs[card.song].jacket[0]+"s";
        card.cleared = (flags[i/12]&(1u<<(i%12))) != 0;
    }
    return result;
}
void OriginalGameData::setMusicLevelDisplay(bool levels) {
    if (!impl_->battle.active) throw Error("Missing music level owner");
    put(impl_->battle.setup.data()+0x78,!levels);
}
OriginalProcesses::PostCaution::MusicChoice
OriginalGameData::initialMusicChoice(const Tables &tables) {
    auto &d = *impl_;
    if (!d.battle.active) throw Error("No song selection context");
    auto *setup = d.battle.setup.data();
    auto *music = d.bytes(Kind::musicInfo);
    auto *records = d.bytes(Kind::musicRecord);
    const auto &charts = d.battle.charts;
    auto song = word(setup+8), difficulty = word(setup+12);
    // 100E3CD0 preserves a valid preference. On an unavailable song
    // it tests the common default, 852 and 111 in this exact order.
    if (song >= songCount || !d.battle.songs[song]) {
        for (unsigned candidate : {word(d.bytes(Kind::common)+8),852u,111u}) {
            song = candidate;
            if (song < songCount && d.battle.songs[song]) break;
        }
    }
    if (difficulty >= 4 || !charts[song][difficulty]) {
        difficulty = 0;
        while (difficulty < 4 && !charts[song][difficulty]) ++difficulty;
        if (difficulty == 4) {
            song = 111;
            difficulty = 0;
            // The final fallback rechecks the live rule and retains state 2.
            const auto *rule = music+ruleBase+144*song;
            const auto level = word(rule+28);
            auto *status = records+0x90+recordStride*song;
            if (word(rule+24) && (level == UINT32_MAX || level <= 14) && word(status) != 2)
                put(status,1);
        }
    }
    fields(setup+8,{song,difficulty});
    const auto *record = records+4+recordStride*(song+songCount*difficulty);
    if (song >= tables.catalog.size()) throw Error("Invalid music choice");
    return {song,difficulty,word(record+24),word(record+100)};
}
OriginalProcesses::PostCaution::Recommendations OriginalGameData::friendRecommendations() const {
    // 10111800 consumes only rows already present in the two five-record
    // ranges. Names and IDs are never written out by the window.
    if (!impl_->battle.active) throw Error("Missing friend recommendation session");
    const auto *player = impl_->bytes(Kind::playerInfo);
    const auto *pick = impl_->bytes(Kind::pickUpFriend);
    OriginalProcesses::PostCaution::Recommendations groups;
    for (unsigned i = 0; i < 10; ++i) {
        const auto offset = 4+36*i;
        const auto *p = pick+offset;
        const auto id = word(p);
        if (!id) continue;
        const auto *end = std::find(p+4,p+24,0);
        if (end == p+24) throw Error("Unterminated recommendation name");
        bool linked = false;
        if (int32_t(id) > 0) {
            for (unsigned j = 0; j < 28; ++j)
                if (word(player+312+128*j) == id) { linked = true; break; }
        }
        const auto character = word(p+24);
        groups[i/5].push_back({offset,id,character < 86 ? character : 0,word(p+28),int32_t(word(p+32)),
                              linked,std::string(reinterpret_cast<const char *>(p+4),size_t(end-p-4))});
    }
    return groups;
}

std::vector<OriginalProcesses::PostCaution::FriendRow>
OriginalGameData::musicFriends(const Tables &tables,const Clock &clock) const {
    // 10113130 always inserts the current player before eligible friends.
    // The list borrows no network state and never persists names or scores.
    if (!impl_->battle.active || !clock) throw Error("Missing music friend session");
    const auto *player = impl_->bytes(Kind::playerInfo);
    auto name = [](const Byte *p) {
        const auto *end = std::find(p,p+17,0);
        if (end == p+17) throw Error("Unterminated music player name");
        return std::string(reinterpret_cast<const char *>(p),size_t(end-p));
    };
    std::vector<OriginalProcesses::PostCaution::FriendRow> result;
    const auto character = word(impl_->bytes(Kind::playerConfig)+8);
    result.push_back({0,character <= 85 ? character : 0,word(player+292),word(player+116),
                      uint32_t(clock()/1000),player[4] ? name(player+4) : tables.friendPlayerName});
    for (unsigned i = 0; i < 28 && result.size() < 8; ++i) {
        const auto *row = player+308+128*i;
        if (!word(row+4) || !row[89]) continue;
        result.push_back({i+1,word(row+28),word(row+64),word(row+76),word(row+92),name(row+8)});
    }
    return result;
}
void OriginalGameData::musicPanelRecords(uint8_t *owner,size_t length) const {
    // 10120910 and 1011F940. The mask uses song-major indexing, while
    // 10A71074 stores four consecutive difficulty banks of 945 records.
    if (!impl_->battle.active || !owner || length < 0x2f3f4)
        throw Error("Missing music panel record owner");
    const auto *ranking = impl_->bytes(Kind::rivalRanking);
    if (word(ranking+16) != word(ranking+20))
        throw Error("Populated music rival records 10082660 unavailable");
    const auto *records = impl_->bytes(Kind::musicRecord);
    constexpr size_t mask = 162549, charts = 4*songCount;
    std::memset(owner+mask,0,charts*8);
    put(owner+48373*4,0);
    for (unsigned song = 0; song < songCount; ++song) {
        for (unsigned difficulty = 0; difficulty < 4; ++difficulty) {
            const auto *record = records+4+recordStride*(song+songCount*difficulty);
            owner[mask+song*4+difficulty] = record[48] || record[49];
        }
    }
}
namespace {
struct SelectionScore {
    int32_t clear = 0, count = 0, miss = 0;
    uint32_t plays = 0, score = 0, flags = 0;
};
// 1008BD40, 1008C070, 1008C170 and 1011F430 read separate
// score banks. The combined option compares each field independently.
SelectionScore selectionScore(const Byte *record,unsigned mode) {
    if (mode > 2) return {};
    auto read = [&](bool second) {
        SelectionScore result;
        result.clear = int32_t(word(record+(second ? 56 : 12)));
        result.count = int32_t(word(record+(second ? 68 : 24)));
        result.miss = int32_t(word(record+(second ? 72 : 32)));
        result.plays = word(record+(second ? 52 : 8));
        result.score = word(record+(second ? 64 : 20)) & 65535;
        result.flags = word(record+(second ? 76 : 36));
        return result;
    };
    auto value = read(mode == 1);
    if (mode == 2) {
        const auto other = read(true);
        value.clear = std::max(value.clear,other.clear);
        value.count = std::max(value.count,other.count);
        if (value.miss == -1 || (other.miss != -1 && value.miss >= other.miss)) value.miss = other.miss;
        value.plays += other.plays;
        value.score = std::max(value.score,other.score);
        value.flags |= other.flags;
    }
    return value;
}
unsigned selectionGrade(unsigned score) {
    if (score > 10000) return 0;
    return score >= 9800 ? 6 : score >= 9500 ? 5 : score >= 9000 ? 4 :
           score >= 8000 ? 3 : score >= 6500 ? 2 : score >= 5500 ? 1 : 0;
}
bool selectionCategory(unsigned category,const SelectionScore &s) {
    if (category < 22 || category > 33) return true;
    if (category <= 28) return s.clear && selectionGrade(s.score) == 28-category;
    if (category == 29) return s.clear && (s.flags & 1);
    if (category == 30 || category == 31) return s.clear == int(34-category) && !(s.flags & 1);
    if (category == 32) return s.clear == 1 || s.clear == 2;
    return s.clear == 0;
}
unsigned selectionGroup(const Tables::SongRule &song) {
    for (unsigned group = 0; group < 7; ++group)
        if (song.groups & (1u<<group)) return group;
    return 2;
}
unsigned selectionAge(const Tables::SongRule &song,uint32_t seconds,uint32_t region) {
    if (!song.releasedAt) return song.series == 5 ? 4 : 5;
    const auto local = seconds+(region == 1 ? 28800 : 32400);
    const auto days = local < song.releasedAt ? 0 : (local-song.releasedAt)/86400;
    return days >= 90 ? 4 : days >= 30 ? 3 : days >= 14 ? 2 : days >= 7 ? 1 : 0;
}
void populateSelectionRow(Byte *p,const Tables::SongRule &song,unsigned index,unsigned difficulty,
                          int level,const Byte *record,const SelectionScore &s,uint32_t seconds,uint32_t region) {
    // 1011F740 -> 1011F430 -> 1011F620. Store a one-based catalog reference
    // in place of the PE address. The folder owns the 124-byte row itself.
    put(p+20,index+1);
    put(p+24,difficulty);
    fields(p+96,{0,0,0,0,0,4});
    if (s.clear) {
        put(p+96,uint32_t(std::clamp(s.count,0,9999)));
        put(p+100,uint32_t(std::clamp(s.miss,0,9999)));
        put(p+104,std::min(10000u,s.score));
        put(p+108,s.plays);
        put(p+112,word(record+12) ? 2+(word(record+128) == 5) : 1);
        put(p+116,(s.flags&1) ? 0 : s.clear == 4 ? 1 : s.clear == 3 ? 2 : 3);
    }
    auto section = [](int32_t key) { const auto q = unsigned(key/1000); return q <= 8 ? q : 9u; };
    put(p+60,uint32_t(std::clamp(level,0,14)));
    put(p+64,section(song.sortKey));
    put(p+68,section(song.artistSortKey));
    put(p+88,selectionGroup(song));
    put(p+92,selectionAge(song,seconds,region));
    if (int32_t(word(p+108)) <= 0) {
        put(p+72,7);
        put(p+76,4);
        put(p+84,6);
    } else {
        put(p+72,6-selectionGrade(word(p+104)));
        put(p+76,word(p+116));
        const auto miss = word(p+100);
        put(p+84,miss <= 2 ? miss : miss <= 9 ? 3 : miss <= 19 ? 4 : 5);
    }
}
void refreshSelectionRow(Byte *row,const Tables::SongRule &song,unsigned index,unsigned difficulty,
                         const Byte *music,const Byte *records,unsigned mode,int limit,uint32_t seconds,uint32_t region) {
    if (song.id >= songCount || difficulty >= 4) throw Error("Invalid selection row");
    const auto category = word(music+ruleBase+144*song.id+24);
    const bool enabled = (category == 5 ? song.category : category) != 0;
    for (unsigned tries = 0; tries <= 6; ++tries) {
        const auto level = battleLevel(music,song,difficulty);
        const auto *record = records+4+recordStride*(song.id+songCount*difficulty);
        const auto status = word(record+140);
        if (tries == 6 || (enabled && level >= 0 && level <= limit && (status == 1 || status == 2))) {
            populateSelectionRow(row,song,index,difficulty,level,record,selectionScore(record,mode),seconds,region);
            return;
        }
        difficulty = difficulty ? difficulty-1 : 3;
    }
}
} // namespace

void OriginalGameData::buildMusicFolder(const Tables &tables,const Clock &clock,
                                         AvsArenaSpan catalog,AvsArenaSpan folder,unsigned selected,bool refresh) const {
    auto &d = *impl_;
    const auto &state = d.battle;
    if (!state.active || !clock || !catalog.data || catalog.size < 0x2f3f4 ||
        !folder.data || folder.size < 0x99c24)
        throw Error("Missing music folder data");
    auto *c = catalog.data, *f = folder.data;
    const auto *music = d.bytes(Kind::musicInfo), *records = d.bytes(Kind::musicRecord);
    const auto *favorites = d.bytes(Kind::myList);
    const auto mode = word(state.setup.data()+0x60);
    const auto *stages = d.bytes(Kind::stageResult);
    const auto limit = selectionLevelLimit(tables,records,d.bytes(Kind::account),stages,d.bytes(Kind::cabinet));
    auto getRecord = [&](unsigned id,unsigned diff) {
        return records+4+recordStride*(id+songCount*diff);
    };
    auto inSongGroup = [&](const Tables::SongRule &song,unsigned group) {
        if (group >= 15 && group <= 21) return (song.groups & (1u<<(group-15))) != 0;
        if (group == 36) {
            for (unsigned i = 0; i < 30; ++i)
                if ((favorites[6+i*2] | (unsigned(favorites[7+i*2])<<8)) == song.id) return true;
            return false;
        }
        return group < 37 || song.series == group-37;
    };
    // 101200F0 stores category masks by catalog index and tests eligibility
    // by song ID. Rows 15..21, 34 and 36..42 keep one chart per song.
    std::memset(c+9,0,43*songCount*4);
    std::memset(c+192804,0,43*16);
    put(c+192800,43);
    const auto preferred = int32_t(word(f+36));
    const auto sort = word(f+12);
    if (sort > 7 || selected >= 43) throw Error("Invalid music folder selector");
    for (unsigned category = 0; category < 43; ++category) {
        const bool multiple = category < 15 || (category >= 22 && category <= 33) || category == 35;
        auto *mask = c+9+4*songCount*category;
        unsigned matched = 0;
        for (unsigned i = 0; i < songCount; ++i) {
            const auto &song = tables.catalog[i];
            if (song.id >= songCount || !state.songs[song.id] || !inSongGroup(song,category)) continue;
            for (unsigned j = 0; j < 4; ++j) {
                const auto diff = multiple || preferred < int(j) ? j : ((unsigned(preferred)-j)&3);
                if (!state.charts[song.id][diff]) continue;
                if (category < 15 && battleLevel(music,song,diff) != int(category)) continue;
                if (category >= 22 && category <= 33 &&
                    !selectionCategory(category,selectionScore(getRecord(song.id,diff),mode))) continue;
                mask[i*4+diff] = 1;
                ++matched;
                if (!multiple) break;
            }
        }
        fields(c+192804+16*category,{category,0,0,matched});
    }
    auto updateSections = [&] {
        const auto groups = word(f+7688);
        if (groups > 43 || word(f+28) > 3780) throw Error("Invalid section table");
        // 10125180 aggregates the weakest grade and worst miss count per group.
        put(f+8380,groups);
        for (unsigned i = 0; i < groups; ++i) {
            const auto *group = f+7692+16*i;
            const auto start = word(group+4), end = word(group+8);
            if (end > word(f+28) || start > end) throw Error("Invalid section range");
            int grade = 6, misses = 0;
            for (unsigned j = start; j < end; ++j) {
                const auto offset = word(f+477792+4*j);
                if (offset < 9072 || offset >= 477792 || (offset-9072)%124) throw Error("Invalid section row");
                const auto *p = f+offset;
                if (!word(p+108)) { grade = misses = -1; break; }
                grade = std::min(grade,int(selectionGrade(word(p+104))));
                const auto *record = getRecord(tables.catalog.at(word(p+20)-1).id,word(p+24));
                const auto flags = selectionScore(record,word(d.bytes(Kind::playerConfig)+80)).flags;
                misses = std::max(misses,(flags&2) ? -2 : int(word(p+100)));
            }
            fields(f+8384+16*i,{word(group),unsigned(grade+1),misses < 0 ? 0u : 4u-std::min(3u,unsigned(misses)),end-start});
        }
    };
    if (refresh) {
        updateSections();
        return;
    }
    // 10120630 initially requests category 34, without rival or play filters.
    put(f+629712,selected);
    const auto *mask = c+9+4*songCount*selected;
    const auto seconds = uint32_t(clock()/1000);
    std::vector<uint32_t> order;
    order.reserve(songCount);
    for (unsigned i = 0; i < songCount; ++i) {
        const auto &song = tables.catalog[i];
        for (unsigned j = 0; j < 4; ++j) {
            if (!mask[i*4+j]) continue;
            const auto offset = 9072+124*uint32_t(order.size());
            refreshSelectionRow(f+offset,song,i,j,music,records,mode,limit,seconds,d.region);
            put(f+offset+28,j);
            order.push_back(offset);
        }
    }
    put(f+28,uint32_t(order.size()));
    // 10125480 selects one of eight comparators. The ID and alias
    // tie-breaks belong to 10123DC0, not the text-key comparators.
    auto rule = [&](uint32_t offset) -> const Tables::SongRule & {
        return tables.catalog.at(word(f+offset+20)-1);
    };
    auto songId = [&](uint32_t offset) { return rule(offset).id; };
    auto rate = [&](uint32_t offset) {
        return tables.catalog[songId(offset)].skillRates.at(word(f+offset+24));
    };
    auto groupKey = [&](uint32_t offset) -> uint32_t {
        const auto *row = f+offset;
        switch (sort) {
        case 0: return word(row+64);
        case 1: return word(row+68);
        case 2: return word(row+76);
        case 3: return word(row+60);
        case 4: return word(row+72);
        case 5: return 0;
        case 6: return uint32_t(rate(offset)/10);
        default: return word(row+88);
        }
    };
    std::stable_sort(order.begin(),order.end(),[&](uint32_t a,uint32_t b) {
        const auto left = songId(a), right = songId(b);
        const auto da = word(f+a+24), db = word(f+b+24);
        if (sort <= 1) {
            if (sort && rule(a).artistSortKey != rule(b).artistSortKey)
                return rule(a).artistSortKey < rule(b).artistSortKey;
            if (rule(a).sortKey != rule(b).sortKey) return rule(a).sortKey < rule(b).sortKey;
            return da < db;
        }
        if (sort == 5) {
            const auto x = int32_t(word(getRecord(left,da)+144)), y = int32_t(word(getRecord(right,db)+144));
            if (x != y) return x > y;
            return left == right ? da < db : left < right;
        }
        if (sort == 6) {
            if (rate(a) != rate(b)) return rate(a) < rate(b);
        } else {
            const auto g = groupKey(a), h = groupKey(b);
            if (g != h) return g < h;
            if (sort == 4) {
                const auto x = selectionScore(getRecord(left,da),mode).score;
                const auto y = selectionScore(getRecord(right,db),mode).score;
                if (x != y) return x > y;
            }
        }
        const auto x = int32_t(word(music+aliasBase+4*left)), y = int32_t(word(music+aliasBase+4*right));
        if (x != y) return x < y;
        if (left != right) return left > right;
        return da < db;
    });
    unsigned groups = 0;
    const auto columns = unsigned((order.size()+2)/3);
    put(f+7684,columns);
    put(f+4,columns >= 5 ? 0 : columns*word(f+629728) <= 768 ? 2 : 1);
    put(f+32,UINT32_MAX);
    for (unsigned i = 0; i < order.size(); ++i) {
        const auto offset = order[i];
        put(f+477792+4*i,offset);
        put(f+492912+4*i,offset);
        put(f+offset+32,i);
        if (!i || groupKey(offset) != groupKey(order[i-1])) {
            if (groups == 43) throw Error("Music folder group overflow");
            auto *group = f+7692+16*groups;
            if (groups) put(group-8,i);
            fields(group,{groupKey(offset),i,0,(i/3)*word(f+629728)});
            ++groups;
        }
        if (word(f+32) == UINT32_MAX && songId(offset) == word(f+20) &&
            (word(f+24) == UINT32_MAX || word(f+24) == word(f+offset+24))) put(f+32,i);
    }
    put(f+7688,groups);
    if (groups) put(f+7692+16*groups-8,uint32_t(order.size()));
    f[9] = 1;
    updateSections();
}
OriginalProcesses::PostCaution::SelectedMusic OriginalGameData::restoreMusicFolder(
    const Tables &tables,const Clock &clock,AvsArenaSpan catalog,AvsArenaSpan folder) {
    auto &d = *impl_;
    if (!d.battle.active || !clock || !catalog.data || catalog.size < 0x2f3f4 ||
        !folder.data || folder.size < 0x99c24)
        throw Error("Missing saved music folder owner");
    auto *c = catalog.data, *f = folder.data, *setup = d.battle.setup.data();
    OriginalProcesses::PostCaution::SelectedMusic selection{};
    selection.song = word(setup+8);
    selection.difficulty = word(setup+12);
    selection.sort = word(setup+0x70);
    selection.category = word(setup+0x74);
    selection.levels = word(setup+0x78) == 0;
    // 100E3160 overrides the category only for a first visit on stage zero.
    if (int32_t(word(d.bytes(Kind::account)+32)) < 2 && !word(d.bytes(Kind::stageResult)+0x29bc))
        selection.category = 34;
    if (selection.song >= songCount || selection.difficulty > 3 ||
        selection.category >= 43 || selection.sort >= 8)
        throw Error("Invalid saved music folder");
    fields(c+192792,{selection.song,selection.difficulty});
    const auto *music = d.bytes(Kind::musicInfo), *records = d.bytes(Kind::musicRecord);
    const auto limit = selectionLevelLimit(tables,records,d.bytes(Kind::account),
        d.bytes(Kind::stageResult),d.bytes(Kind::cabinet));
    // 101258B0 applies the preference to the outgoing logical records before
    // 10120840 resets the folder. Its +28 input difficulty stays intact.
    if ((selection.category >= 15 && selection.category <= 21) ||
        selection.category == 34 || selection.category >= 36) {
        const auto count = word(f+28);
        if (count > songCount*4) throw Error("Invalid outgoing music folder size");
        const auto seconds = uint32_t(clock()/1000);
        for (unsigned i = 0; i < count; ++i) {
            auto *row = f+9072+124*i;
            const auto index = word(row+20)-1;
            if (index >= songCount) throw Error("Invalid outgoing song");
            refreshSelectionRow(row,tables.catalog[index],index,selection.difficulty,music,records,
                                word(setup+0x60),limit,seconds,d.region);
        }
    }
    // 10125A60 resets list order, section boundaries and scroll state.
    // Component pointers and the 3780 logical chart objects remain alive.
    auto rebuild = [&] {
        put(setup+0x74,selection.category);
        f[9] = 0;
        f[10] = 1;
        put(f+12,selection.sort);
        f[16] = 0;
        fields(f+20,{selection.song,selection.difficulty,0,UINT32_MAX,selection.difficulty});
        fields(f+40,{0,0x3f800000,0,0,10,0,0,0,0});
        f[76] = 0;
        std::memset(f+84,0,3800);
        std::memset(f+3884,0,3800);
        // The first table keeps its unused tail. Only the second table is cleared.
        std::memset(f+7684,0,8);
        std::memset(f+8380,0,9072-8380);
        for (unsigned i = 0; i < 3780; ++i) put(f+477792+4*i,9072+124*i);
        std::memset(f+492912,0,3*0xb220);
        fields(f+629716,{5,3,768});
        fields(f+629744,{0,0x3f800000});
        put(f+629768,0x3f800000);
        buildMusicFolder(tables,clock,catalog,folder,selection.category);
    };
    rebuild();
    if (!word(f+28)) {
        selection.category = 34;
        rebuild();
    }
    selection.index = int32_t(word(f+32));
    selection.columns = word(f+7684);
    const float step = float(int32_t(word(f+629728)));
    const float width = step*float(selection.columns);
    // 101241E0, 10124A70 and 10125790 distinguish circular, bounded
    // and fixed-width lists. Only a found index triggers positioning.
    switch (word(f+4)) {
    case 0: selection.extent = width; break;
    case 1: selection.extent = width-float(word(f+629724))+20.f; break;
    default: break;
    }
    if (selection.index >= 0) {
        selection.scroll = float(selection.index/3)*step;
        if (word(f+4) == 1) selection.scroll = std::min(selection.scroll,selection.extent);
        if (word(f+4) == 2) selection.scroll = 0;
        const auto residual = step ? std::fmod(selection.scroll,step) : 0.f;
        std::memcpy(f+40,&selection.scroll,4);
        std::memcpy(f+44,&residual,4);
    }
    const auto current = describeMusic(tables,selection.song,selection.difficulty,selection.levels);
    selection.available = current.available;
    selection.values = current.values;
    selection.score = current.score;
    selection.stamp = current.stamp;
    return selection;
}
OriginalProcesses::PostCaution::SelectedMusic OriginalGameData::describeMusic(
    const Tables &tables,unsigned selected,unsigned difficulty,bool levels) const {
    auto &d = *impl_;
    if (!d.battle.active || selected >= songCount || difficulty >= 4) throw Error("Invalid selected chart");
    const auto *music = d.bytes(Kind::musicInfo), *records = d.bytes(Kind::musicRecord);
    const auto limit = selectionLevelLimit(tables,records,d.bytes(Kind::account),
        d.bytes(Kind::stageResult),d.bytes(Kind::cabinet));
    OriginalProcesses::PostCaution::SelectedMusic selection{};
    selection.song = selected;
    selection.difficulty = difficulty;
    selection.levels = levels;
    selection.sort = word(d.battle.setup.data()+0x70);
    selection.category = word(d.battle.setup.data()+0x74);
    const auto *record = records+4+recordStride*(selected+songCount*difficulty);
    selection.score = word(record+24);
    selection.stamp = word(record+100);
    const auto &song = tables.catalog[selection.song];
    const auto category = word(music+ruleBase+144*(song.id < songCount ? song.id : 0)+24);
    for (unsigned i = 0; i < 4; ++i) {
        const auto level = battleLevel(music,song,i);
        const auto status = song.id < songCount ? word(records+0x90+recordStride*(song.id+songCount*i)) : 0;
        selection.available[i] = (category == 5 ? song.category : category) && level >= 0 &&
                                 level <= limit && (status == 1 || status == 2);
        selection.values[i] = selection.levels ? level : song.skillRates[i];
    }
    return selection;
}
uint32_t OriginalGameData::confirmMusic(unsigned song,unsigned difficulty,unsigned reason) {
    auto &battle = impl_->battle;
    if (!battle.active || song >= songCount || difficulty >= 4 || reason > 6)
        throw Error("Invalid music confirmation");
    auto *p = battle.setup.data();
    // 100E61F0 records the reason. The scene still owns the live chart
    // until its exit handler transfers the selection to the battle.
    put(p+0xf4,reason);
    if (word(p) == 1) return 0x100e6120;
    if (word(p+0xe8) == 1) put(p+0xe4,1);
    return word(p) == 2 || word(p+0xe8) == 1 ? 0x100e4a10 : 0x100e4e60;
}
void OriginalGameData::setSingleBattleDifficulty(unsigned difficulty) {
    if (!impl_->battle.active || difficulty > 3) throw Error("Invalid single battle difficulty");
    put(impl_->battle.setup.data()+12,difficulty);
}
void OriginalGameData::changeMusicDifficulty(const Tables &tables,const Clock &clock,
    AvsArenaSpan catalog,AvsArenaSpan folder,unsigned difficulty) {
    auto &d = *impl_;
    if (!d.battle.active || !clock || difficulty >= 4 || !catalog.data || catalog.size < 0x2f3f4 ||
        !folder.data || folder.size < 0x99c24) throw Error("Invalid difficulty change");
    auto *f = folder.data;
    const auto category = word(f+629712), count = word(f+28);
    if (category >= 43 || count > 3780) throw Error("Invalid active folder");
    const auto *music = d.bytes(Kind::musicInfo), *records = d.bytes(Kind::musicRecord);
    const auto limit = selectionLevelLimit(tables,records,d.bytes(Kind::account),
        d.bytes(Kind::stageResult),d.bytes(Kind::cabinet));
    const bool multiple = category < 15 || (category >= 22 && category <= 33) || category == 35;
    // 100E65C0 changes only the selected row in a multi-chart category.
    // 101258B0 otherwise refreshes every logical row without retiring its view.
    const auto seconds = uint32_t(clock()/1000);
    for (unsigned i = 0; i < count; ++i) {
        auto *row = f+9072+124*i;
        if (multiple && word(row+32) != word(f+32)) continue;
        const auto index = word(row+20)-1;
        if (index >= songCount) throw Error("Invalid music chart reference");
        refreshSelectionRow(row,tables.catalog[index],index,difficulty,music,records,
                            word(d.battle.setup.data()+0x60),limit,seconds,d.region);
    }
    put(f+36,difficulty);
    buildMusicFolder(tables,clock,catalog,folder,category,true);
}
void OriginalGameData::prepareMode(const Tables &tables) {
    if (impl_->info.initialized != count || tables.itemCounts[6] < 3)
        throw Error("Mode character data unavailable");
    // 100BA82E: remove only the provisional default once another starter is owned.
    auto *characters = impl_->itemArray(Kind::item,6,tables);
    if (word(characters+12) == 1 && (word(characters+36) == 2 || word(characters+60) == 2))
        put(characters+12,0);
}
int OriginalGameData::takeStageHint(const Tables &tables) {
    auto &d = *impl_;
    if (!d.battle.active || word(d.bytes(Kind::playerParam)+32))
        throw Error("Missing guest stage parameters");
    const auto *stages = d.bytes(Kind::stageResult);
    const auto index = word(stages+10684);
    const auto *row = stages+4+stageStride*(index <= 5 ? index : 0);
    const auto song = word(row+8), diff = word(row+12);
    if (song >= songCount || diff > 3) throw Error("Invalid stage hint chart");
    // 10160800 reads the four words starting at parameter 5. Only
    // the low three bits participate in the first-visit prompt.
    if (word(row+4) == 5 || word(row+4) == 6 || row[28]) return -1;
    auto &seen = d.guestParameters[5];
    if (diff && !(seen&4)) { seen |= 4; return 0; }
    if (diff == 3 && !(seen&2)) { seen |= 2; return 1; }
    if (battleLevel(d.bytes(Kind::musicInfo),tables.catalog[song],diff) >= 4 && !(seen&1)) {
        seen |= 1;
        return 2;
    }
    return -1;
}
void OriginalGameData::markModeInfo(unsigned id) {
    // 100AB090 updates one 64-bit parameter. Its guest storage is session-only.
    if (id > 82 || modeInfoSeen(id)) return;
    const unsigned base = id < 64 ? 9 : 68;
    const unsigned bit = id%64;
    impl_->guestParameters[base+bit/32] |= 1u<<(bit%32);
}
bool OriginalGameData::modeInfoSeen(unsigned id) const {
    // 100AB110 reads bits in parameters 9 and 68. A fresh guest has no entries.
    if (id > 82) return false;
    if (impl_->info.initialized != count || word(impl_->bytes(Kind::playerParam)+32))
        throw Error("Mode information parameter map unavailable");
    const unsigned base = id < 64 ? 9 : 68;
    const unsigned bit = id % 64;
    return (impl_->guestParameters[base+bit/32] & (1u << (bit%32))) != 0;
}
void OriginalGameData::loadItemControl(const Property &root) {
    auto &d = *impl_;
    if (d.info.auxiliaries != size_t(Auxiliary::count)) throw Error("Missing item control owner");
    const auto *list = root.name == "item_ctrl" ? &root : root.child("item_ctrl");
    if (!list) return;
    std::vector<Impl::Grant> pending;
    for (const auto &row : list->children) {
        if (row.name != "data") continue;
        auto read = [&](const char *key,uint32_t fallback) {
            const auto *field = row.child(key);
            if (!field) return fallback;
            const auto numbers = field->integers();
            if (numbers.size() != 1) throw Error("Invalid item control field");
            return uint32_t(numbers.front());
        };
        pending.push_back({read("item_type",UINT32_MAX),read("item_id",UINT32_MAX),
                           read("item_param",UINT32_MAX),read("notice",0)!=0,read("card_only",0)!=0});
    }
    if (!pending.empty()) d.itemControl = std::move(pending);
}
uint32_t OriginalGameData::modeTitleLimit() const { return impl_->guestParameters[38]; }

std::vector<OriginalProcesses::PostCaution::Unlock>
OriginalGameData::collectModeUnlocks(const Tables &t,const Clock &clock) {
    auto &d = *impl_;
    if (d.info.initialized != count || !clock) throw Error("Mode unlock data unavailable");
    using Unlock = OriginalProcesses::PostCaution::Unlock;
    std::vector<Unlock> notices, batch;
    auto *config = d.bytes(Kind::playerConfig);
    auto *account = d.bytes(Kind::account);
    auto eligible = [&](unsigned group,unsigned id) { return d.canGrant(t,group,id); };
    auto enqueue = [&](const Unlock &u) {
        // 1012DD40 applies the automatic title side effect before 1012D8E0.
        if ((u.group == 0 && u.id >= songCount) || (u.group == 6 && u.id >= 86) ||
            (u.group == 8 && u.id >= 40) || (u.group == 13 && (u.id >= songCount || u.parameter > 8))) return;
        if (u.group == 7 && u.id < t.titleSides.size()) {
            const auto side = t.titleSides[u.id];
            if (side < 2 && config[20+side]) put(config+12+4*side,u.id);
        }
        for (const auto &prior : notices)
            if (prior.group == u.group && prior.id == u.id) return;
        notices.push_back(u);
    };
    auto apply = [&] {
        for (const auto &u : batch) d.grant(t,clock,u);
        batch.clear();
    };

    // 10086550 -> 100A7700, group-major then serial-major.
    for (unsigned group = 0; group < t.itemCounts.size(); ++group) {
        auto *rows = d.itemArray(Kind::announcement,group,t);
        for (unsigned id = 0; id < t.itemCounts[group]; ++id) {
            auto *entry = rows+16*id;
            if (!entry[12] || !eligible(group,id)) continue;
            entry[12] = 0;
            entry[13] = 1;
            batch.push_back({group,id,word(entry+8),0,0});
            enqueue(batch.back());
        }
    }
    apply();
    // 1008B170 snapshots item_ctrl. The notice bit controls presentation only.
    for (const auto &grant : d.itemControl) {
        const auto group = grant.group, id = grant.id;
        if ((grant.cardOnly && !account[24]) || group == 4 || group == 13 ||
            group >= t.itemCounts.size() || id >= t.itemCounts[group]) continue;
        if (group != 14 && !eligible(group,id)) continue;
        if (group == 0) {
            bool owned = false;
            for (unsigned j = grant.parameter == 8 ? 3 : 0; j < 4; ++j)
                if (chartState(id,j) == 2) owned = true;
            if (owned) continue;
        } else if (word(d.itemArray(Kind::item,group,t)+24*id+12) == 2) continue;
        const uint32_t param = !group || group == 14 ? grant.parameter : 0;
        const Unlock u{group,id,param,0,0};
        if (grant.notice && account[24]) enqueue(u);
        if (eligible(group,id)) batch.push_back(u);
    }
    apply();
    const auto plays = int32_t(word(account+32));
    if (plays == 5 || plays%10 == 0) {
        auto &limit = d.guestParameters[38];
        if (limit < t.modeTitleCount) limit += std::min(8u,t.modeTitleCount-limit);
    }
    return notices;
}
void OriginalGameData::chooseOpeningCharacter(const Tables &tables,unsigned id) {
    if (impl_->info.initialized != count || tables.itemCounts[6] < 3 || id >= 3)
        throw Error("Invalid opening character");
    // 100B4010 calls 10085E90 with an empty item mask.
    auto *item = impl_->itemArray(Kind::item,6,tables)+24*id;
    if (word(item+12) <= 1) {
        put(item+12,2);
        item[20] = 1;
    }
    put(impl_->bytes(Kind::playerConfig)+8,id);
}
std::shared_ptr<TutorialController> OriginalGameData::startTutorialController(
    const Tables &tables,const MusicSheet &sheet,OriginalRandom &random) const {
    return startStageController(tables,sheet,random,true);
}
std::shared_ptr<OriginalStageController> OriginalGameData::startBattleController(
    const Tables &tables,const MusicSheet &sheet,OriginalRandom &random) const {
    return startStageController(tables,sheet,random,false);
}
std::shared_ptr<OriginalStageController> OriginalGameData::startStageController(
    const Tables &tables,const MusicSheet &sheet,OriginalRandom &random,bool tutorial) const {
    if (impl_->info.initialized != count) throw Error("Stage controller data unavailable");
    const auto *stages = impl_->bytes(Kind::stageResult);
    const auto index = word(stages+0x29bc);
    const auto *row = stages+4+stageStride*(index <= 5 ? index : 0);
    const auto selected = word(row+8), difficulty = word(row+12);
    if (tutorial) {
        if (word(row) != 0 || word(row+4) != 6 || selected != 435 ||
            difficulty || word(row+16) || word(row+20) > 1)
            throw Error("Unexpected tutorial stage configuration");
    } else if (!impl_->battle.active || word(row) > 1 || word(row+4) >= 6 || row[28] ||
               selected >= songCount || difficulty >= 4 || word(row+16) != difficulty ||
               word(row+20) > 1 || sheet.options.difficulty != int(difficulty) ||
               sheet.options.localChartSide != int(word(row+20))) {
        throw Error("Unexpected offline stage configuration");
    }
    const auto &song = tables.catalog[selected];
    const auto id = song.id < songCount ? song.id : 0;
    const auto *music = impl_->bytes(Kind::musicInfo);
    const auto *rules = music+ruleBase+144*id;
    auto result = std::make_shared<OriginalStageController>();
    result->mode = word(row+4);
    result->song = selected;
    result->difficulty = difficulty;
    result->speed = word(row+1060);
    result->timingMode = tutorial ? 0 : word(row+40);
    result->goodOff = !tutorial && impl_->bytes(Kind::playerConfig)[224] != 0;
    // 101650E0 interleaves 10164630 and 1015DE90 in player order.
    for (unsigned i = 0; i < 2; ++i) {
        auto &player = result->players[i];
        const auto side = word(row+20)^i;
        player.side = int(i);
        player.chartSide = int(side);
        player.initialStreak = i ? 0 : int32_t(word(row+0x674));
        player.reset();
        // 10164630 reads three independent overrides. Corresponding
        // chart metadata have 52-byte rows and two separate side cells.
        const auto chart = music+chartBase+52*(4*id+difficulty)+4*side;
        auto events = [&](unsigned field,unsigned fallback) {
            const auto override = int32_t(word(rules+field+4*difficulty));
            return override > 0 ? override : int32_t(word(chart+fallback));
        };
        player.totalEvents = tutorial ? 93 : events(44,0);
        player.extraEvents = tutorial ? 58 : events(76,8);
        player.totalJustReflec = events(60,16);
        const auto descriptor = word(row+0x358+320*i);
        const auto level = tables.cpuLevels[descriptor <= 21 ? descriptor : 3];
        result->enabled[i] = result->initialEnabled[i] = row[0x35c+320*i];
        const auto &c = sheet.counts;
        const auto objects = int64_t(c.total[side])-c.extra[side]-c.longTicks[side];
        if (objects < 0 || objects != c.objects[side]) throw Error("Invalid stage object counts");
        result->cpus[i].initialize(uint32_t(objects),level,random);
    }
    // 101554C0 reads the stage settings after both CPU shuffles.
    StageScoreInitialization init;
    init.selectedChartSide = word(row+20);
    init.total = sheet.counts.total;
    init.longTicks = sheet.counts.longTicks;
    init.afterJustReflec = sheet.counts.afterJustReflec;
    init.removeLifeFloor = word(row+0x43c) != 0;
    const auto overrideLevel = int32_t(word(rules+28+4*difficulty));
    const auto level = overrideLevel == -1 ? int32_t(song.levels[difficulty])-1 : overrideLevel;
    init.lifeLevel = song.levels[difficulty] < 128 && uint32_t(level) <= 14 ? level : -1;
    std::memcpy(init.scale.data(),row+1676,16);
    std::memcpy(init.gauge.data(),row+1692,20);
    std::memcpy(init.maximum.data(),row+1712,20);
    result->battle = initializeStageScore(init);
    result->stageStamp = word(row+24);
    result->displayOption = word(row+0x424);
    result->controllerMode = row[0x1c] ? 2 : 0; // 1015EEE0, stage type zero
    result->movieSettings = {word(row+20),uint32_t(!word(row+20)),word(row+0x3f0),word(row+0x530)};
    // 1014C440. Keep the original byte strings with the stage until font layout.
    const auto frame = word(row+0x3ec);
    result->framePackage = 92+(frame < 6 ? frame : 0);
    result->frameOption = word(row+0x434);
    const auto background = word(row+0x3f4);
    result->backgroundPackage = 98+(background <= 2 ? background : 0);
    result->backgroundLevel = word(row+0x3fc);
    result->gaugeOption = word(row+0x404);
    constexpr float scales[] = {.7f,.8f,.9f,1.f,1.1f}; // 102924C8
    const auto scale = word(row+0x400);
    result->objectScale = scale <= 4 ? scales[scale] : 1.f;
    const auto layout = word(row+0x430);
    result->centerTop = word(row+12) >= 2 || layout == 2 || layout == 3;
    result->lifeOption = word(row+0x43c);
    result->stageParameter = word(row+0x11c);
    result->noteOption = word(row+0x408);
    result->noteDisplay = word(row+0x414);
    result->hideOpponentTop = result->noteDisplay == 1;
    result->topAssist = word(row+0x418) == 0;
    if (tutorial) result->frameTitle = tables.tutorialLabels[impl_->region != 0];
    result->songTitle = tutorial ? tables.tutorialSongTitle : tables.unlockSongs.at(selected).name;
    for (unsigned i = 0; i < 2; ++i) {
        auto &player = result->framePlayers[i];
        const auto *record = row+0x334+320*i;
        const auto area = word(record+16), character = word(record+20);
        const auto id = character < 86 || character == 998 || character == 999 ? character : 0;
        player.portrait = "characard_s_"+std::to_string(1000+id).substr(1);
        const auto center = character < 86 ? tables.portraitCenters[character] :
            std::array<int32_t,2>{435,435};
        player.offset = {80-center[0],115-center[1]};
        auto read = [&](unsigned off,unsigned length) {
            const auto *first = record+off;
            const auto *last = std::find(first,first+length,0);
            if (last == first+length) throw Error("Unterminated tutorial player label");
            return std::string(reinterpret_cast<const char *>(first),last-first);
        };
        player.text = {tables.areaLabels[area < 55 ? area : 0],read(72,17),read(89,25),read(147,33)};
    }
    result->rate = 0.9f;
    return result;
}

std::u16string OriginalStageController::decodeLabel(const std::string &bytes) {
    // 100755F0 uses the Japanese Windows code page before copying into +1C.
    if (bytes.empty()) return {};
    if (bytes.size() >= 512) throw Error("Oversized tutorial label");
    std::u16string out(bytes.size(),0);
#if defined(_WIN32)
    wchar_t buffer[512]{};
    const int length = MultiByteToWideChar(932,0,bytes.data(),int(bytes.size()),buffer,512);
    if (!length) throw Error("Invalid Windows tutorial label");
    out.resize(size_t(length));
    std::memcpy(out.data(),buffer,out.size()*2);
#elif defined(__APPLE__)
    const auto value = CFStringCreateWithBytes(kCFAllocatorDefault,
        reinterpret_cast<const UInt8 *>(bytes.data()),CFIndex(bytes.size()),kCFStringEncodingDOSJapanese,false);
    if (!value) throw Error("Invalid Japanese tutorial label");
    const auto length = CFStringGetLength(value);
    UniChar buffer[512]{};
    if (length < 512) CFStringGetCharacters(value,CFRangeMake(0,length),buffer);
    CFRelease(value);
    if (length >= 512) throw Error("Oversized tutorial label");
    out.resize(size_t(length));
    std::memcpy(out.data(),buffer,out.size()*2);
#else
    auto decoder = iconv_open("UTF-16LE","CP932");
    if (decoder == (iconv_t)-1) throw Error("Missing CP932 decoder");
    auto input = bytes;
    char *src = input.data(), *dest = reinterpret_cast<char *>(out.data());
    size_t left = input.size(), room = out.size()*2;
    const auto status = iconv(decoder,&src,&left,&dest,&room);
    iconv_close(decoder);
    if (status == size_t(-1) || left) throw Error("Invalid CP932 tutorial label");
    out.resize(out.size()-room/2);
#endif
    return out;
}

void OriginalStageController::resetScore(OriginalRandom &random) {
    // 10165010 preserves the stage configuration, life and displayed gauges.
    battle.score = {};
    battle.displayedScore = {};
    battle.animateScore = {};
    battle.gauge = battle.displayedGauge;
    battle.stateFlag = false;
    for (unsigned i = 0; i < 2; ++i) {
        players[i].reset();
        auto &cpu = cpus[i];
        cpu.initialize(uint32_t(cpu.entries.size()),cpu.difficulty,random);
        cpu.meter = players[i].justReflec;
        enabled[i] = initialEnabled[i];
    }
}

void OriginalStageController::setupStage(uint32_t fallback) {
    // 100A48C0 at 12498330 followed by the five words at 12498404.
    routeTable = {-3,-1,0,1,3,-4,-3,-2,-1,0,1,2,3,4,1,1,2,2,2,3,3,3,4,4,
                  10,11,11,13,13,14,20,20,19,19,19,18,18,18,17,17,-1,-1,1,1,
                  2,3,-1,19,18,17,17,-1,-1};
    const uint32_t seed = stageStamp ? stageStamp : (fallback ? fallback : 77u);
    routeState = {seed,seed,seed < 1000 ? seed*77 : seed/77,UINT32_MAX,UINT32_MAX};
    normalWindow = timingWindows(timingMode,false);
    alternateWindow = timingWindows(timingMode,true);
    movies = std::make_unique<OriginalAfpMoviePool>();
}

uint32_t OriginalGameData::prepareTutorialStage(const Tables &tables,const Clock &clock,
                                             OriginalRandom &stream,uint32_t area) {
    auto &d = *impl_;
    if (d.info.initialized != count || !clock) throw Error("Tutorial stage data unavailable");
    auto *stages = d.bytes(Kind::stageResult);
    const auto current = word(stages+0x29bc);
    auto *row = stages+4+stageStride*(current <= 5 ? current : 0);
    d.stage(row,tables,clock);
    fields(row+4,{6,435,0,0,0});
    stagePlayers(row,tables,stream,area,18);
    for (unsigned i = 0; i < 2; ++i) {
        auto *side = row+820+320*i;
        std::memset(side+0xb4,0,0x5c);
        fields(side+0xc4,{100,100,3});
    }
    return word(row+24);
}

namespace {
unsigned battleOpponent(int32_t grade,unsigned difficulty,unsigned stageType,
                        const Byte *record,OriginalRandom &stream) {
    // 1015D4C0. Both stored score sets influence the grade and the
    // high-score thresholds. Only a primary clear enables the extra draw.
    int level = (stageType == 3 ? 4 : 3)-int(difficulty == 0);
    for (int threshold : {7,12,24,36,41,45,48})
        if (grade >= threshold) ++level;
    if (grade >= 19 && stream.chance(2.5f)) ++level;
    const auto primary = int32_t(word(record+12));
    const auto cleared = std::max(primary,int32_t(word(record+56))) != 0;
    const auto score = std::max(word(record+20)&65535,word(record+64)&65535);
    const auto rank = selectionGrade(score);
    if (!cleared || rank <= 2) --level;
    else if (rank == 4 || rank == 5) ++level;
    if (cleared && score < 9300) level = std::clamp(level,0,9);
    if (!primary) level = std::min(level,10);
    else if (stream.chance(stageType == 3 ? 100.f : 50.f)) {
        // 100AFAF0 truncates the product of the original float and 10000
        // before comparison. The two lowest cutoffs are below 9550/9650.
        constexpr float cutoffs[] = {.955f,.965f,.975f,.985f,.995f};
        for (unsigned i = 5; i > 0; --i) {
            if (score < unsigned(double(cutoffs[i-1])*10000.)) continue;
            level = 9+int(i)+int(stream.chance(30.f));
            break;
        }
    }
    return unsigned(std::clamp(level,0,15));
}
void copyBattleRecord(Byte *row,const Byte *record,unsigned mode,const Byte *stages,unsigned index) {
    // 1007FD90 stores the best score and minimum non-sentinel miss count
    // separately. Mode two adds the play counts from the two record sets.
    auto best = [&](int a,int b) -> uint32_t {
        return uint32_t(mode == 0 ? a : mode == 1 ? b : mode == 2 ? std::max(a,b) : 0);
    };
    auto left = int32_t(word(record+32)), right = int32_t(word(record+72));
    const auto miss = mode == 0 ? left : mode == 1 ? right :
                      mode != 2 ? 0 : left == -1 || (right != -1 && left >= right) ? right : left;
    const auto previous = index ? word(stages+4+stageStride*(index <= 6 ? index-1 : 0)+1500) : 0;
    fields(row+1628,{best(int32_t(word(record+24)),int32_t(word(record+68))),word(record+100),
                     uint32_t(miss),best(word(record+20)&65535,word(record+64)&65535),
                     best(int32_t(word(record+12)),int32_t(word(record+56))),
                     (mode == 0 || mode == 2 ? word(record+8) : 0)+
                     (mode == 1 || mode == 2 ? word(record+52) : 0),previous,0,0});
}
} // namespace

OriginalProcesses::PostCaution::VersusSetup OriginalGameData::versusSetup(const Tables &tables) const {
    auto &d = *impl_;
    if (!d.battle.active) throw Error("No active VS stage");
    const auto *stages = d.bytes(Kind::stageResult);
    const auto index = word(stages+10684);
    const auto *row = stages+4+stageStride*(index < 6 ? index : 0);
    if (row[28] || word(row+288) != UINT32_MAX) throw Error("Remote or filtered VS owner unavailable");
    OriginalProcesses::PostCaution::VersusSetup result{};
    result.song = word(row+8);
    result.difficulty = word(row+12);
    result.side = word(row+20);
    if (result.song >= songCount || result.difficulty >= 4 || result.side > 1)
        throw Error("Invalid VS chart or side");
    const auto level = battleLevel(d.bytes(Kind::musicInfo),tables.catalog[result.song],result.difficulty);
    if (level < 0 || level > 14) throw Error("VS chart level unavailable");
    result.level = unsigned(level);
    auto value = [](const Byte *src,size_t size) {
        const auto end = std::find(src,src+size,0);
        if (end == src+size) throw Error("Unterminated VS field");
        return std::string(reinterpret_cast<const char *>(src),size_t(end-src));
    };
    // 100F5720 reads the two 320-byte snapshots, including their original
    // title and equipment choices. The rival never borrows the player's gear.
    for (unsigned i = 0; i < 2; ++i) {
        const auto *p = row+820+320*i;
        auto &player = result.players[i];
        player.character = word(p+20);
        if (player.character >= 86 && player.character != 998 && player.character != 999) player.character = 0;
        player.grade = word(p+24);
        player.rank = word(p+32);
        player.color = word(p+52);
        if (word(p+16) < tables.areaLabels.size()) player.area = tables.areaLabels[word(p+16)];
        player.name = value(p+72,17);
        player.shop = value(p+89,25);
        player.title = value(p+147,33);
        for (unsigned j = 0; j < player.wear.size(); ++j) {
            const auto item = word(p+56+4*j);
            player.wear[j] = item < tables.itemCounts[9+j] ? item : 0;
        }
    }
    const auto *items = d.itemArray(Kind::item,8,tables);
    for (unsigned i = 0; i < std::min(40u,tables.itemCounts[8]); ++i) {
        const auto state = word(items+24*i+12);
        if (!items[24*i+21] && (state == 1 || state == 2)) result.stamps.push_back(i);
    }
    const auto *config = d.bytes(Kind::playerConfig);
    // 100B09E0 places the ten explicit preferences before table order.
    auto priority = [&](unsigned id) {
        for (int i = 0; i < 10; ++i) {
            const auto key = word(config+24+4*i);
            if (key == UINT32_MAX) break;
            if (key == id) return i-10;
        }
        return int(id);
    };
    std::stable_sort(result.stamps.begin(),result.stamps.end(),[&](unsigned a,unsigned b) {
        return priority(a) < priority(b);
    });
    return result;
}
void OriginalGameData::prepareStageNotes(const Clock &clock) {
    auto &d = *impl_;
    if (!d.battle.active || !clock) throw Error("Missing stage note service");
    auto *stages = d.bytes(Kind::stageResult);
    const auto index = word(stages+10684) <= 5 ? word(stages+10684) : 0u;
    auto *row = stages+4+index*stageStride;
    const auto song = word(row+8), difficulty = word(row+12);
    if (song >= songCount || difficulty >= 4) throw Error("Invalid stage notes");
    auto &notes = d.battle.notes[index];
    // 100B7950 first searches the completed stages newest first.
    for (unsigned i = index; i > 0; --i) {
        const auto *old = stages+4+(i-1)*stageStride;
        if (word(old+8) != song || word(old+12) != difficulty || !old[128] || !old[204]) continue;
        notes = d.battle.notes[i-1];
        std::memcpy(row+56,old+56,152);
        for (unsigned j = 0; j < 2; ++j) put(row+120+76*j,1+2*index+j);
        return;
    }
    if (d.bytes(Kind::account)[24]) throw Error("VS JustCollection service 1009D830 unavailable");
    const auto *music = d.bytes(Kind::musicInfo);
    int count = int32_t(word(music+ruleBase+144*song+44+4*difficulty));
    if (count <= 0) count = int32_t(word(music+chartBase+52*(4*song+difficulty)));
    if (count < 0 || count > 32767) throw Error("Invalid VS chart object count");
    const auto character = word(d.bytes(Kind::playerConfig)+8);
    // 1008FE30. Use one-based stage/side references in the pointer fields.
    for (unsigned i = 0; i < 2; ++i) {
        auto *target = row+56+76*i;
        std::memset(target+4,0,72);
        fields(target+4,{10001u|(song<<16),difficulty|(i<<16)});
        put(target+16,(character < 86 ? character : 0u)<<16);
        put(target+20,uint32_t(clock()/1000));
        put(target+24,word(d.bytes(Kind::account)+8));
        notes[i].resize(4*size_t(count));
        for (int j = 0; j < count; ++j) put(notes[i].data()+j*4,0x06007fff);
        fields(target+60,{4u*unsigned(count),1+2*index+i,unsigned(count)});
        target[72] = 1;
    }
}
namespace {
using Recording = OriginalProcesses::PostCaution::StageRecording;
uint16_t stageHalf(const Byte *p) {
    uint16_t value;
    std::memcpy(&value,p,2);
    return value;
}
void storeStageHalf(Byte *p,uint16_t value) {
    std::memcpy(p,&value,2);
}
unsigned recordingCount(Recording record) {
    const auto *header = record.header.data;
    if (!header || record.header.size != 76) throw Error("Missing stage recording header");
    const unsigned count = stageHalf(header+68);
    if (count > 32767 || stageHalf(header+70) > count || word(header+60) != count*4 ||
        record.notes.size != count*4 || (count && !record.notes.data))
        throw Error("Invalid stage recording bounds");
    return count;
}
using StageCell = std::array<Byte,4>;
bool beforeCell(const StageCell &a,const StageCell &b) {
    // 1008FC60 sorts the object first, then the sub-event.
    const auto x = stageHalf(a.data()), y = stageHalf(b.data());
    return x != y ? x < y : a[2] < b[2];
}
std::vector<StageCell> sortedCells(AvsArenaSpan span) {
    static_assert(sizeof(StageCell) == 4);
    std::vector<StageCell> cells(span.size/4);
    if (span.size) std::memcpy(cells.data(),span.data,span.size);
    std::stable_sort(cells.begin(),cells.end(),beforeCell);
    return cells;
}
void correctCollection(Byte *header,Bytes &notes) {
    // 1008F820 corrects two pairs on the third chart of song 896.
    if (stageHalf(header+6) != 896 || stageHalf(header+8) != 2) return;
    const unsigned first = stageHalf(header+10) == 1 ? 114 : 112;
    bool swap = false;
    for (size_t i = 0; i < notes.size(); i += 4) {
        const auto number = stageHalf(notes.data()+i);
        if (number > first) break;
        if (number == first && notes[i+2]) swap = true;
    }
    if (!swap) return;
    for (size_t i = 0; i < notes.size(); i += 4) {
        const auto number = stageHalf(notes.data()+i);
        if (number == first || number == first+1 || number == first+86 || number == first+87)
            storeStageHalf(notes.data()+i,uint16_t(number^1));
    }
}
void mergeCollection(Byte *header,Bytes &previous,Recording current) {
    if ((previous.size() & 3) || previous.size() != 4u*stageHalf(header+68))
        throw Error("Invalid previous stage recording");
    correctCollection(header,previous);
    const auto *source = current.header.data;
    // 100900A0 sorts both collections and compares (object, cursor).
    bool replace = std::memcmp(header+6,source+6,6) || word(header+60) != word(source+60);
    if (!replace) {
        const auto a = sortedCells({previous.data(),previous.size()});
        const auto b = sortedCells(current.notes);
        if (!b.empty()) std::memcpy(current.notes.data,b.data(),current.notes.size);
        std::vector<StageCell> merged;
        size_t i = 0, j = 0;
        while (true) {
            const bool left = i < a.size() && stageHalf(a[i].data()) != 32767;
            const bool right = j < b.size() && stageHalf(b[j].data()) != 32767;
            if (!left && !right) break;
            if (left && (!right || beforeCell(a[i],b[j]))) merged.push_back(a[i++]);
            else if (!left || beforeCell(b[j],a[i])) merged.push_back(b[j++]);
            else {
                auto entry = a[i++];
                entry[3] = std::min(entry[3],std::max<Byte>(1,b[j++][3]));
                merged.push_back(entry);
            }
        }
        replace = merged.size() > a.size();
        if (!replace) {
            merged.resize(a.size(),{255,127,0,6});
            if (!merged.empty()) std::memcpy(previous.data(),merged.data(),previous.size());
        }
    }
    if (replace) {
        // 1008FD10 leaves the destination's native link intact.
        std::memcpy(header+4,source+4,60);
        std::memcpy(header+68,source+68,4);
        header[72] = 1;
        previous.resize(current.notes.size);
        if (!previous.empty()) std::memcpy(previous.data(),current.notes.data,previous.size());
    }
}
} // namespace

void OriginalProcesses::PostCaution::StageRecording::append(
    int16_t id,int8_t cursor,int grade,int reason) const {
    // 1015F8C0 -> 1008FAD0. A full owner ignores further entries.
    const auto capacity = recordingCount(*this);
    const unsigned index = stageHalf(header.data+70);
    if (index == capacity) return;
    if (grade < 0 || grade > 4) throw Error("Invalid stage recording judgment");
    auto *cell = notes.data+4*index;
    storeStageHalf(cell,uint16_t(id));
    cell[2] = cursor < 0 ? 0 : uint8_t(cursor);
    cell[3] = uint8_t(grade == 4 ? (reason == 4 ? 5 : 6) : grade+1);
    storeStageHalf(header.data+70,uint16_t(index+1));
}
void OriginalProcesses::PostCaution::StageRecording::markJust(int16_t id) const {
    // 1008FA90 updates the first matching head only.
    recordingCount(*this);
    const unsigned used = stageHalf(header.data+70);
    for (unsigned i = 0; i < used; ++i) {
        auto *cell = notes.data+4*i;
        if (stageHalf(cell) == uint16_t(id) && !cell[2] && cell[3] == 1) {
            cell[3] = 0;
            return;
        }
    }
}

void OriginalGameData::writeStageResult(const OriginalStageController &stage,
    std::array<uint32_t,2> modes,Recording recording,const Clock &clock) {
    auto &d = *impl_;
    if (!d.battle.active || !clock) throw Error("Missing stage result context");
    auto *stages = d.bytes(Kind::stageResult);
    const auto rawIndex = word(stages+10684);
    const auto index = rawIndex <= 5 ? rawIndex : 0u;
    auto *row = stages+4+stageStride*index;
    const auto song = word(row+8), difficulty = word(row+12), side = word(row+20);
    const auto option = word(row+1076);
    if (word(row) > 1 || row[28] || song >= songCount || song != stage.song ||
        difficulty >= 4 || difficulty != stage.difficulty || side > 1)
        throw Error("Invalid offline result owner");
    recordingCount(recording);
    auto *header = recording.header.data;
    if (stageHalf(header+6) != song || stageHalf(header+8) != difficulty ||
        stageHalf(header+10) != side) throw Error("Stage recording identity mismatch");
    const auto &battle = stage.battle;
    std::array<int32_t,5> gauges{};
    for (size_t i = 0; i < gauges.size(); ++i) {
        const double gauge = std::ceil(double(battle.gauge[i]));
        if (!(gauge >= INT32_MIN && gauge <= INT32_MAX)) throw Error("Invalid final gauge");
        gauges[i] = int32_t(gauge);
    }
    const auto cap = [](int32_t n) { return uint32_t(std::clamp(n,0,9999)); };
    // 1015FD60 fills two 84-byte records. Keep untouched fields and
    // use the raw scores for 10164F10 even when their displays saturate.
    for (unsigned i = 0; i < 2; ++i) {
        auto *dst = row+1460+84*i;
        const auto &p = stage.players[i];
        auto raw = p;
        raw.overrideRate = false;
        const auto rate = std::clamp(raw.finalRate(),0.f,1.f);
        if (!std::isfinite(rate)) throw Error("Invalid final achievement");
        storeStageHalf(dst+48,uint16_t(double(rate)*10000.));
        for (unsigned j = 0; j < 5; ++j) put(dst+20+4*j,cap(p.counts[j]));
        put(dst+16,cap(p.usedJustReflec));
        put(dst,p.totalEvents);
        put(dst+4,battle.parameters[i]);
        put(dst+8,cap(battle.score[i]));
        put(dst+40,p.streak);
        put(dst+44,cap(p.maxCombo));
        const auto score = p.performanceScore(difficulty);
        put(dst+64,score);
        put(dst+56,p.clearType(difficulty,int32_t(option)));
        put(dst+60,p.medal(difficulty,int32_t(option)));
        put(dst+72,modes[i]);
        put(dst+68,battle.score[i] == battle.score[1-i] ? 2 : unsigned(battle.score[i] < battle.score[1-i]));
        // 1015F270 uses the threshold for normal play and remaining
        // gauge for life options. Round four has a separate failure code.
        const bool passed = option == 0 ? score >= 7000 : option <= 4 && gauges[option-1] > 0;
        put(dst+52,passed ? 0 : word(row+4) == 4 ? 1 : 2);
    }
    put(row+36,stage.controllerMode);
    put(row+52,uint32_t(clock()/1000));
    for (unsigned j = 0; j < gauges.size(); ++j) put(row+1732+4*j,uint32_t(gauges[j]));
    storeStageHalf(header+12,stageHalf(row+1508));
    storeStageHalf(header+14,stageHalf(row+1468));
    storeStageHalf(header+16,stageHalf(row+1504));

    // 10087B80 and 1008E6D0 copy bounded, session-only data to the
    // existing game owners. No file I/O or network submission occurs.
    const auto slot = uint8_t(rawIndex) < 7 ? uint8_t(rawIndex) : 0;
    auto pack = [&](Byte *dst,Byte *meta,AvsArenaSpan cells,bool ghost) {
        if (cells.size > 0x5000-60) return;
        const auto sorted = sortedCells(cells);
        if (!sorted.empty()) std::memcpy(cells.data,sorted.data(),cells.size);
        put(dst,song);
        dst[4] = uint8_t(difficulty);
        if (ghost) std::memcpy(dst+8,row+840,8);
        auto *payload = dst+(ghost ? 16 : 5);
        std::memset(payload,0,0x5000);
        std::memcpy(payload,meta+4,60);
        if (cells.size) std::memcpy(payload+60,cells.data,cells.size);
        payload[0x5000] = uint8_t(side);
    };
    if (row[296]) pack(d.bytes(Kind::ghost)+4+20500*slot,header,recording.notes,true);
    auto *incoming = row+56+76*side;
    if (!incoming[72] || !header[72]) return;
    auto &notes = d.battle.notes[index][side];
    mergeCollection(incoming,notes,recording);
    unsigned hits = 0;
    for (size_t i = 3; i < notes.size(); i += 4) hits += notes[i] <= 1;
    put(row+1536+4*side,hits);
    put(row+1536+4*!side,word(row+1656+4*!side));
    pack(d.bytes(Kind::justCollection)+4+20488*slot,incoming,{notes.data(),notes.size()},false);
}

void OriginalGameData::updateStageRecord(const OriginalStageController &stage,const Clock &clock) {
    auto &d = *impl_;
    if (!d.battle.active || !clock) throw Error("Missing stage record context");
    const auto *stages = d.bytes(Kind::stageResult);
    const auto index = word(stages+10684);
    const auto *row = stages+4+stageStride*(index <= 5 ? index : 0);
    const auto song = word(row+8), difficulty = word(row+12), side = word(row+20);
    if (song >= songCount || difficulty >= 4 || side > 1 || row[28] || word(row) > 1 ||
        song != stage.song || difficulty != stage.difficulty)
        throw Error("Invalid offline stage record");
    // 1015F3E0 uses two different chart orders. 1008BF80 indexes
    // difficulty first. The shop board below indexes song first.
    auto *record = d.bytes(Kind::musicRecord)+4+recordStride*(song+songCount*difficulty);
    put(record+8,word(record+8)+1);
    const auto now = uint32_t(clock()/1000);
    put(record+116,now);
    auto update = [&](unsigned field,unsigned stamp,unsigned status,int32_t value) {
        if (value <= int32_t(word(record+field))) return;
        put(record+field,uint32_t(value));
        if (value >= int32_t(word(record+field+44))) {
            put(record+stamp,now);
            put(record+status,5);
        }
    };
    const auto score = word(row+1468);
    const auto clear = word(row+1516);
    const auto rate = stageHalf(row+1508);
    update(24,100,124,int32_t(score));
    if (int32_t(word(row+1504)) > int32_t(word(record+28))) put(record+28,word(row+1504));
    if (clear <= 4) update(12,108,132,int32_t(clear));
    put(record+36,word(record+36)|word(row+1520));
    const auto misses = int32_t(word(row+1496));
    const auto previous = int32_t(word(record+32)), other = int32_t(word(record+72));
    if (clear != 1 && misses >= 0 && (previous == -1 || misses < previous)) {
        put(record+32,uint32_t(misses));
        if (other == -1 || misses <= other) {
            put(record+112,now);
            put(record+136,5);
        }
    }
    if (rate <= 10000 && rate > stageHalf(record+20)) {
        storeStageHalf(record+20,rate);
        if (rate >= stageHalf(record+64)) {
            put(record+104,now);
            put(record+128,5);
        }
    }

    // 10081060 maintains a ranked list of references to twenty fixed
    // slots. The guest path has a single local entry even in local mode.
    const auto group = 4*song+difficulty;
    const unsigned base = 4+1044*group;
    auto *board = d.bytes(Kind::shopScores)+base;
    const auto count = word(board+1040);
    if (count > 20) throw Error("Invalid shop score count");
    auto &refs = d.storage[d.index(Kind::shopScores)].links;
    // The first reference is the container proxy from construction.
    const auto first = size_t(1+20*group);
    auto ranked = [&](unsigned i) {
        const auto &ref = refs.at(first+i);
        if (ref.field != base+960+4*i || ref.offset < base || ref.offset >= base+960 ||
            (ref.offset-base)%48) throw Error("Invalid shop score reference");
        return board+(ref.offset-base);
    };
    auto insert = [&] {
        const auto id = word(row+820);
        auto *slot = board;
        unsigned i = 0;
        while (i < count && word(slot+20) != id) {
            ++i;
            slot += 48;
        }
        uint32_t priorRank = UINT32_MAX;
        if (i != count) {
            priorRank = word(slot+24);
            if (int32_t(word(slot+32)) >= int32_t(score)) {
                put(slot+28,priorRank);
                return;
            }
        } else if (count == 20) {
            slot = ranked(19);
            if (int32_t(word(slot+32)) >= int32_t(score)) return;
        } else put(board+1040,count+1);
        std::memcpy(slot,row+892,17);
        fields(slot+20,{id,selectionGrade(rate),priorRank,score,word(row+52),word(row+840),clear});
        std::array<uint32_t,20> order{};
        for (unsigned j = 0; j < order.size(); ++j) order[j] = uint32_t(ranked(j)-board);
        // 10080E30 compares signed scores, unsigned timestamps and signed IDs.
        std::stable_sort(order.begin(),order.end(),[&](uint32_t a,uint32_t b) {
            const auto *x = board+a,*y = board+b;
            if (word(x+32) != word(y+32)) return int32_t(word(x+32)) > int32_t(word(y+32));
            if (word(x+36) != word(y+36)) return word(x+36) < word(y+36);
            return int32_t(word(x+20)) > int32_t(word(y+20));
        });
        for (unsigned j = 0; j < order.size(); ++j) {
            refs[first+j].offset = base+order[j];
            if (j < word(board+1040)) put(board+order[j]+24,j);
        }
    };
    insert();

    // 1008E000 subtracts the extra events on this chart side. Both
    // counts already came from the same rule and chart cells in 10164630.
    const auto &player = stage.players[0];
    const int64_t baseEvents = int64_t(player.totalEvents)-player.extraEvents;
    const int32_t collected = baseEvents > 0 ?
        int32_t(int32_t(10000u*word(row+1536+4*side))/baseEvents) : 0;
    auto *best = record+40+4*side;
    if (int32_t(word(best)) < collected) put(best,uint32_t(collected));
}

const std::array<uint32_t,256> &OriginalGameData::updateGuestStageCounters(
    const Tables &tables,const OriginalStageController &stage,const Clock &clock) {
    auto &d = *impl_;
    if (!d.battle.active || !clock || word(d.bytes(Kind::playerParam)+32))
        throw Error("Missing guest counters");
    const auto *stages = d.bytes(Kind::stageResult);
    const auto index = word(stages+10684);
    const auto *row = stages+4+stageStride*(index <= 5 ? index : 0);
    const auto song = word(row+8), diff = word(row+12), option = word(row+1076);
    if (song >= songCount || diff >= 4 || stage.song != song || stage.difficulty != diff ||
        word(row) > 1 || row[28] || word(row+36) || (row[1184]&1))
        throw Error("Unsupported guest counter context");
    // 101615B0 uses key zero throughout. 100AB290 clamps wrapped
    // or negative input to zero. Keep the guest words in the same
    // session as the stage hint and selection controls.
    auto &params = d.guestParameters;
    auto increment = [&](unsigned key) {
        const uint32_t next = params[key]+1;
        params[key] = int32_t(next) > 0 ? next : 0;
    };
    const auto medal = stage.players[0].medal(diff,int32_t(option));
    if (medal&1) increment(0);
    if (medal&2) increment(15);
    if (medal&16) increment(28);
    if (!word(row+1016)) increment(27);
    if (!word(row) && !word(row+1512)) {
        increment(13);
        if (option == 1) increment(14);
    }
    const auto meter = word(row+1028);
    if (meter == 1 || meter == 2) increment(meter == 1 ? 17 : 16);
    const auto &entry = tables.catalog[song];
    const auto grade = selectionGrade(stageHalf(row+1508));
    increment(19+grade);
    if (grade == 5 && battleLevel(d.bytes(Kind::musicInfo),entry,diff) >= 13) increment(29);
    if (entry.series == 5) {
        // 10064ED0 counts fixed 30-day intervals from catalog +472.
        const auto local = uint32_t(clock()/1000)+(d.region == 1 ? 28800u : 32400u);
        const auto age = local >= entry.releasedAt ? local-entry.releasedAt : 0;
        if (age/2592000 <= 1) increment(30);
    }
    increment(31+diff);
    return params;
}

std::vector<OriginalProcesses::PostCaution::Unlock> OriginalGameData::resultAwards(const Tables &t) {
    auto &d = *impl_;
    if (!d.battle.active || d.bytes(Kind::account)[24])
        throw Error("Result awards require an offline guest");
    const auto index = word(d.bytes(Kind::stageResult)+10684);
    std::vector<OriginalProcesses::PostCaution::Unlock> out;
    // 100C1BA0 -> 1012DD40 -> 1012D8E0. The stage list contains
    // status-two grants. Avoid applying the already committed grants twice.
    for (const auto &entry : d.battle.awards[index <= 5 ? index : 0]) {
        if ((entry.group == 0 && entry.id >= songCount) || (entry.group == 6 && entry.id >= 86) ||
            (entry.group == 8 && entry.id >= 40) ||
            (entry.group == 13 && (entry.id >= songCount || entry.parameter > 8))) continue;
        if (entry.group == 7 && entry.id < t.titleSides.size()) {
            const auto side = t.titleSides[entry.id];
            auto *config = d.bytes(Kind::playerConfig);
            if (side < 2 && config[20+side]) put(config+12+4*side,entry.id);
        }
        if (std::none_of(out.begin(),out.end(),[&](const auto &prior) {
                return prior.group == entry.group && prior.id == entry.id;
            })) out.push_back({entry.group,entry.id,entry.parameter,entry.extra,0});
    }
    return out;
}

void OriginalGameData::resultGradeItems(const Tables &t,const Clock &clock) {
    auto &d = *impl_;
    if (!d.battle.active || !clock) throw Error("Missing grade grant context");
    const auto grade = int32_t(word(d.bytes(Kind::playerInfo)+24));
    const unsigned last = grade < 0 || grade >= 60 ? 1 : unsigned(grade)/12+1;
    for (unsigned id = 1; id <= last; ++id)
        if (d.canGrant(t,3,id)) d.grant(t,clock,{3,id,0,0,0});
}

void OriginalGameData::collectStageUnlocks(const Tables &t,const Clock &clock) {
    auto &d = *impl_;
    if (!d.battle.active || !clock) throw Error("Missing stage award context");
    auto *stages = d.bytes(Kind::stageResult);
    const auto rawIndex = word(stages+10684);
    const auto index = rawIndex <= 5 ? rawIndex : 0;
    auto *row = stages+4+stageStride*index;
    const auto song = word(row+8),diff = word(row+12);
    if (word(row) > 1 || row[28] || song >= songCount || diff >= 4)
        throw Error("Invalid guest award context");
    const auto phase = int32_t(word(d.bytes(Kind::phase)+20));
    const auto *music = d.bytes(Kind::musicInfo);
    auto *records = d.bytes(Kind::musicRecord);
    auto &batch = d.battle.awards[index];
    batch.clear();
    const auto &entry = t.catalog[song];
    const auto id = entry.id < songCount ? entry.id : 0;
    const auto *rules = music+ruleBase+144*id;
    const auto *chart = music+chartBase+52*(4*id+diff);
    const auto category = word(rules+24);
    auto *state = records+144+recordStride*(song+songCount*diff);
    // 10160590 -> 100AE300. Mark a valid chart seen without
    // overwriting the original owned state.
    if (word(state) != 2 && (category == 5 ? entry.category : category) && battleLevel(music,entry,diff) >= 0)
        put(state,1);

    auto owned = [&](unsigned group,unsigned serial,unsigned mask = 0) {
        if (group >= t.itemCounts.size() || serial >= t.itemCounts[group]) return false;
        const auto *item = d.itemArray(Kind::item,group,t)+24*serial;
        return word(item+12) == 2 && (word(item+8)&mask) == mask;
    };
    auto add = [&](unsigned group,unsigned serial,unsigned mask = 0) {
        if (!owned(group,serial,mask)) batch.push_back({group,serial,mask,0,0});
    };
    auto bothSides = [&] {
        // 100802B0 independently resolves both sides through 1008E000.
        for (unsigned i = 0; i < 2; ++i) {
            auto count = [&](unsigned field,unsigned fallback) {
                const auto value = int32_t(word(rules+field+4*diff));
                return value > 0 ? value : int32_t(word(chart+fallback+4*i));
            };
            const auto total = int64_t(count(44,0))-count(76,8);
            if (total <= 0 || int32_t(word(row+1536+4*i)*10000u)/total < 10000) return false;
        }
        return true;
    };
    // 100AEDF0, 100AEC40. The two-song condition reads the previous
    // stage, independently of the current song's clear type.
    if (word(row+4) == 4 && bothSides()) add(0,864,15);
    if (index && phase >= 11 && song == 212) {
        const auto prior = word(row-stageStride+8);
        if (prior == 614 || prior == 834) add(0,901,15);
    }
    // 100AE8A0 constructs these nine entries on its stack.
    if (!word(row) && int32_t(word(row+1516)) >= 3) {
        struct ClearRule { unsigned song, character; int phase; };
        static constexpr ClearRule ruleset[] = {
            {852,54,2},{884,53,-1},{888,55,-1},{891,63,-1},{894,0,-1},
            {895,1,-1},{896,2,-1},{853,64,-1}
        };
        for (const auto &rule : ruleset)
            if (song == rule.song && (rule.phase < 0 || phase >= rule.phase)) add(6,rule.character);
        if (song == 864 && diff == 3 && phase >= 3) add(0,864,15);
    }

    bool available = false;
    for (unsigned j = 0; j < 4; ++j)
        available |= word(records+144+recordStride*(song+songCount*j)) == 2;
    // 100A7AC0 and 100A7990 use the four-word rows at 101B30D8
    // and 101B3118 in their original order.
    if (available) {
        for (const auto &rule : t.collectionAwards)
            if (song == rule[2] && (rule[3] == UINT32_MAX || diff == rule[3]) && bothSides())
                add(rule[0],rule[1]);
        const auto character = word(row+840);
        for (const auto &rule : t.characterAwards) {
            if (rule[2] != character || rule[3] != song) continue;
            const auto *cards = d.bytes(Kind::charaCard)+4;
            uint32_t count = 0;
            for (unsigned i = 0; i < 86; ++i)
                if (word(cards+16*i) == character) count = word(cards+16*i+4);
            if (int32_t(count+1) >= 10) add(rule[0],rule[1]);
        }
    }

    // 100A78D0 -> 100ADC40 counts each played song once, even when
    // multiple difficulties have a clear type.
    for (const auto &rule : t.groupAwards) {
        if (owned(rule[0],rule[1])) continue;
        unsigned played = 0;
        for (unsigned s = 0; s < songCount; ++s) {
            if (rule[2] != UINT32_MAX && (rule[2] >= 8 || !(t.catalog[s].groups & (1u<<rule[2])))) continue;
            for (unsigned j = 0; j < 4; ++j)
                if (word(records+16+recordStride*(s+songCount*j))) { ++played; break; }
        }
        if (played >= rule[3]) add(rule[0],rule[1]);
    }
    // Keep the stage vector for the result scene. The original applies
    // the whole ordered list only after all six selection callbacks.
    for (const auto &u : batch)
        if (d.canGrant(t,u.group,u.id)) d.grant(t,clock,u);
}

OriginalProcesses::PostCaution::ResultMusic OriginalGameData::resultMusic(const Tables &t) const {
    const auto *rows = impl_->bytes(Kind::stageResult);
    const auto index = word(rows+10684);
    const auto *stage = rows+4+stageStride*(index <= 5 ? index : 0);
    const auto song = word(stage+8), diff = word(stage+12);
    if (!impl_->battle.active || song >= songCount || diff >= 4) throw Error("Invalid result chart");
    const auto &entry = t.catalog[song];
    const auto level = battleLevel(impl_->bytes(Kind::musicInfo),entry,diff);
    if (level < 0) throw Error("Missing result chart level");
    const auto *cards = impl_->bytes(Kind::charaCard)+4;
    unsigned rank = 0;
    for (unsigned i = 0; i < 86; ++i)
        if (word(cards+16*i) == word(stage+840)) {
            rank = word(cards+16*i+4);
            break;
        }
    return {entry.minimumBpm != entry.maximumBpm,diff,unsigned(level),t.unlockSongs.at(song).jacket[diff],
            song,rank,entry.minimumBpm,entry.maximumBpm};
}

float OriginalGameData::prepareResultSkill(const Tables &t,AvsArenaSpan scene) {
    auto &d = *impl_;
    if (!d.battle.active || !scene.data || scene.size < 400) throw Error("Invalid result scene");
    const auto *stages = d.bytes(Kind::stageResult);
    const auto index = word(stages+10684);
    const auto *row = stages+4+stageStride*(index <= 5 ? index : 0);
    // 100C3070 copies the stage fields before rebuilding the two skill lists.
    fields(scene.data+360,{word(row+1512),word(row+4),word(row),word(row+840)});
    scene.data[388] = !row[28];
    scene.data[389] = word(row+36) == 1 || word(row+36) == 5;
    auto *records = d.bytes(Kind::musicRecord);
    const auto *music = d.bytes(Kind::musicInfo);
    const auto *items = d.itemArray(Kind::item,0,t);
    if (t.itemCounts[0] < songCount) throw Error("Incomplete result song owner");
    const auto chartIndex = word(row+8)+songCount*word(row+12);
    if (word(row+8) >= songCount || word(row+12) >= 4) throw Error("Invalid result chart");
    const auto *selected = records+4+recordStride*chartIndex;
    const auto priorSkill = int32_t(word(selected+144));
    const auto priorTotal = int32_t(word(d.bytes(Kind::playerInfo)+292));
    auto *slots = records+559444;
    for (unsigned i = 0; i < 50; ++i) fields(slots+12*i,{UINT32_MAX,UINT32_MAX,0});
    // 1008C840 retains the first minimum on ties. Neither list is sorted.
    for (unsigned i = 0; i < songCount; ++i) {
        const auto &song = t.catalog[i];
        const unsigned id = song.id < songCount ? song.id : 0;
        const auto *rules = music+ruleBase+144*id;
        auto category = word(rules+24);
        if (category == 5) category = song.category;
        if (!category || song.skillRates[0] <= 0) continue;
        const auto *item = items+24*i;
        const auto mask = word(item+12) == 2 ? word(item+8) : 0;
        for (unsigned j = 0; j < 4; ++j) {
            auto *record = records+4+recordStride*(i+songCount*j);
            if (!word(record+12) || battleLevel(music,song,j) < 0) continue;
            if (word(record+140) != 2 && !(mask & (1u<<j)) &&
                (category == 1 || (j == 3 && !song.fourth))) continue;
            const auto *chart = music+chartBase+52*(4*id+j);
            auto count = [&](unsigned field,unsigned offset) -> int64_t {
                const auto n = int32_t(word(rules+field+4*j));
                return n > 0 ? n : int32_t(word(chart+offset));
            };
            // 1008DF30 and 1008C5B0 use side zero even for a side-one player.
            const auto total = count(44,0), extra = count(76,8), jr = count(60,16);
            const auto maximum = std::max<int64_t>(1,extra+6*(total-extra)+10*jr+50);
            const double ratio = double(int32_t(word(record+24)))/double(maximum);
            const double combo = double(int32_t(word(record+28)))/double(std::max<int64_t>(1,total));
            const double scaled = (ratio*(2.0*std::max(1,song.skillRates[j]))*combo+.05)*10.;
            if (!(scaled >= INT32_MIN && scaled <= INT32_MAX)) throw Error("Invalid result skill");
            const auto points = int32_t(scaled);
            put(record+144,uint32_t(points));
            const float value = float(double(points)/10.);
            auto *first = slots+(song.series == 5 ? 0 : 240);
            const unsigned capacity = song.series == 5 ? 20 : 30;
            auto *lowest = first;
            auto score = [](const Byte *p) {
                float v;
                std::memcpy(&v,p+8,4);
                return v;
            };
            for (unsigned k = 0; k < capacity; ++k) {
                auto *candidate = first+12*k;
                if (word(candidate) == UINT32_MAX) { lowest = candidate; break; }
                if (score(candidate) < score(lowest)) lowest = candidate;
            }
            if (value > score(lowest)) {
                fields(lowest,{i,j});
                std::memcpy(lowest+8,&value,4);
            }
        }
    }
    const float total = recordTotal(records);
    auto *player = d.bytes(Kind::playerInfo);
    const double scaled = double(total)*10.;
    put(player+292,scaled < 2147483648. ? uint32_t(int32_t(scaled)) : 0x80000000u);
    unsigned tier = 10;
    while (tier && total < float(500+500*tier)) --tier;
    put(player+300,tier);
    d.battle.skillUp = int32_t(word(selected+144)) > priorSkill;
    d.battle.totalUp = int32_t(word(player+292)) > priorTotal;

    // 100AD390 and 100AD270 count eligible records regardless of skill-list membership.
    std::array<uint32_t,5> sums{};
    for (unsigned i = 0; i < songCount; ++i) {
        const auto &song = t.catalog[i];
        const auto *rule = music+ruleBase+144*(song.id < songCount ? song.id : 0);
        const auto category = word(rule+24), flag = word(rule+140);
        if (!(category == 5 ? song.category : category) ||
            !(flag == UINT32_MAX ? song.countsForScore : flag == 1)) continue;
        for (unsigned j = 0; j < 4; ++j)
            if (battleLevel(music,song,j) >= 0)
                sums[j+1] += word(records+28+recordStride*(i+songCount*j));
    }
    for (unsigned j = 1; j <= 4; ++j) sums[0] += sums[j];
    // 10086DE0 preserves the earlier session floor for each value.
    constexpr unsigned offsets[] = {116,124,128,132,136};
    for (unsigned j = 0; j < 5; ++j) {
        const auto floor = word(player+228+4*j);
        put(player+offsets[j],int32_t(sums[j]) < 0 || int32_t(sums[j]) < int32_t(floor) ? floor : sums[j]);
    }
    // 10089B40 searches the entire card owner. 10089AA0 writes to
    // the first match, or the first empty slot for a new character.
    auto *cards = d.bytes(Kind::charaCard)+4;
    const auto character = word(row+840);
    Byte *first = nullptr, *empty = nullptr;
    std::array<Byte,16> card{};
    put(card.data(),character);
    for (unsigned i = 0; i < 86; ++i) {
        auto *slot = cards+16*i;
        if (!empty && word(slot) == UINT32_MAX) empty = slot;
        if (word(slot) != character) continue;
        if (!first) first = slot;
        std::memcpy(card.data(),slot,card.size());
    }
    const auto difficulty = word(row+12);
    const auto level = word(card.data()+4);
    if (level < 9) {
        // 100C3265 uses the ten thresholds at 101AF530. The same
        // score may cross several thresholds in a single result.
        constexpr uint32_t thresholds[] = {0,1000,2000,3000,4500,6000,7500,9000,11000,13000};
        const int divisor = difficulty == 1 ? 2 : difficulty == 2 || difficulty == 3 ? 3 : 1;
        const auto xp = word(card.data()+8)+uint32_t(int32_t(word(row+1468))/divisor);
        unsigned next = level;
        while (next < 9 && int32_t(xp) >= int32_t(thresholds[next+1])) ++next;
        if (next != level) scene.data[393] = 1;
        put(card.data()+4,next);
        put(card.data()+8,xp);
        card[12] = 1;
        auto *destination = first ? first : empty;
        if (character < 86 && destination) std::memcpy(destination,card.data(),card.size());
    }
    // 100C3323. Unfiltered guest results skip the rival record branch.
    scene.data[396] = word(row+288) != UINT32_MAX && word(row+1076) <= 1;
    if (scene.data[396]) throw Error("Filtered result update 100C335A unavailable");
    put(scene.data+384,word(player+208));
    return total;
}

OriginalProcesses::PostCaution::ResultPlayer OriginalGameData::resultPlayer(
    const Tables &tables,unsigned side,bool showOutcome) const {
    auto &d = *impl_;
    if (!d.battle.active || side > 1) throw Error("Missing result panel context");
    const auto *rows = d.bytes(Kind::stageResult);
    const auto idx = word(rows+10684);
    const auto *row = rows+4+stageStride*(idx <= 5 ? idx : 0);
    const auto song = word(row+8), diff = word(row+12);
    if (song >= songCount || diff >= 4 || word(row+20) > 1 || row[28] || word(row)>1)
        throw Error("Unsupported result score owner");
    OriginalProcesses::PostCaution::ResultPlayer result{};
    const auto *p = row+1460+84*side;
    result.index = side;
    result.color = word(row+20)^side;
    result.grade = selectionGrade(stageHalf(p+48));
    result.character = word(row+840+320*side);
    const auto portrait = result.character < 86 || result.character == 998 || result.character == 999 ?
                          result.character : 0;
    result.portrait = "characard_s_"+std::to_string(1000+portrait).substr(1);
    result.badge = std::string(side ? "result_rival_" : "result_you_")+(result.color ? "blue" : "red");
    result.opponent = word(row+1140);
    const auto tint = word(row+872+320*side);
    result.tint = tables.playerPanel.colors[tint <= 16 ? tint : 0];
    result.labelColor = tables.playerPanel.colors[0];
    const auto *snapshot = row+820+320*side;
    auto label = [&](unsigned offset,unsigned size) {
        const auto *start = snapshot+offset;
        const auto *end = std::find(start,start+size,0);
        if (end == start+size) throw Error("Unterminated result player label");
        return std::string(reinterpret_cast<const char *>(start),size_t(end-start));
    };
    const auto area = word(snapshot+16);
    result.labels = {label(72,17),label(89,25),tables.areaLabels[area < 55 ? area : 0],label(147,33)};
    result.outcome = showOutcome && word(p+68) <= 2 ? int(word(p+68)) : -1;
    result.record = !side && int32_t(word(p+8)-word(row+1628)) > 0;
    result.skillUp = d.battle.skillUp;
    result.totalUp = d.battle.totalUp;

    // 100F7AB6 reads the two 84-byte records independently. The skill
    // and collection displays on both panels use the same session owners.
    auto &g = result.goals;
    g[0] = int32_t(word(p+8));
    for (unsigned i = 0; i < 5; ++i) g[1+i] = int32_t(word(p+20+4*i));
    g[7] = int32_t(word(p+4));
    g[6] = std::max(0,std::min(g[7],int32_t(word(p+16))));
    g[8] = int32_t(word(p+44));
    g[9] = int32_t(word(p));
    auto split = [&](unsigned offset,int value) { g[offset] = value/10; g[offset+1] = value%10; };
    split(10,stageHalf(p+48)/10);
    split(12,int32_t(word(d.bytes(Kind::musicRecord)+148+recordStride*(song+songCount*diff))));
    split(14,int32_t(word(d.bytes(Kind::playerInfo)+292)));
    const auto id = tables.catalog[song].id;
    if (id >= songCount) throw Error("Invalid score chart index");
    const auto *music = d.bytes(Kind::musicInfo);
    const auto *rule = music+ruleBase+144*id+4*diff;
    for (unsigned i = 0; i < 2; ++i) {
        const auto *meta = music+chartBase+52*(4*id+diff)+4*i;
        auto count = [&](unsigned field,unsigned fallback) {
            return int32_t(word(rule+field)) > 0 ? word(rule+field) : word(meta+fallback);
        };
        g[18+2*i] = int32_t(word(row+1536+4*i));
        g[19+2*i] = int32_t(count(44,0)-count(76,8));
    }
    g[16] = int32_t(uint32_t(g[18])+uint32_t(g[20]));
    g[17] = int32_t(uint32_t(g[19])+uint32_t(g[21]));
    const auto prior = word(row+1656)+word(row+1660);
    if (int32_t(prior)>0) g[22] = std::max(0,int32_t(uint32_t(g[16])-prior));
    return result;
}

void OriginalGameData::loadStageResultPackages(const std::function<bool(unsigned)> &load) const {
    auto &d = *impl_;
    if (!d.battle.active || !load) throw Error("Missing result package context");
    const auto *stages = d.bytes(Kind::stageResult);
    const auto index = word(stages+10684);
    const auto *row = stages+4+stageStride*(index <= 5 ? index : 0);
    // 100C1B00, 1012FE20 and the tail call to 100FDE60 each stop
    // their own loop on a zero return. Package 10 occurs in both lists.
    for (unsigned id : {40,41,38,39,10,75,59,60,61})
        if (!load(id)) break;
    load(word(row) == 2 ? 67 : 66);
    for (unsigned id : {9,13,14,10,62})
        if (!load(id)) break;
    // 100FDDE0 reads the seven parameter indices at 102746D8.
    const bool alternate = int32_t(word(d.bytes(Kind::phase)+52)) >= 2 &&
        std::any_of(d.guestParameters.begin()+61,d.guestParameters.begin()+68,
                    [](uint32_t n) { return int32_t(n) < 10; });
    const unsigned first = alternate ? 80 : 78;
    if (load(first)) load(first+1);
}

void OriginalGameData::finishVersus(const OriginalProcesses::PostCaution::VersusFrame &frame,
                                    OriginalRandom &stream) {
    auto &d = *impl_;
    if (!d.battle.active || frame.speed > 20 || frame.just > 1 || frame.color > 2)
        throw Error("Invalid VS options");
    auto *stages = d.bytes(Kind::stageResult);
    const auto index = word(stages+10684) <= 5 ? word(stages+10684) : 0u;
    auto *row = stages+4+index*stageStride;
    auto *config = d.bytes(Kind::playerConfig);
    if (!(word(row+284)&4)) put(config+196,frame.speed);
    put(row+1060,frame.speed);
    put(config+204,frame.just);
    put(row+1068,frame.just);
    config[224] = frame.goodOff;
    for (unsigned i = 0; i < 2; ++i) {
        const auto &notes = d.battle.notes[index][i];
        unsigned hits = 0;
        for (size_t j = 3; j < notes.size(); j += 4) hits += notes[j] <= 1;
        put(row+1656+4*i,hits);
    }
    if (word(config+200) != frame.color) {
        const auto side = frame.color ? frame.color-1 : unsigned(stream.range(0.f,100.f) >= 50.f);
        put(config+200,frame.color);
        put(row+1064,frame.color);
        put(row+20,side);
    }
    put(row+288,UINT32_MAX);
}
OriginalProcesses::PostCaution::StageRequest OriginalGameData::stageRequest(
    const Tables &tables,const Clock &clock) const {
    auto &d = *impl_;
    if (!d.battle.active || !clock) throw Error("Missing stage load context");
    const auto *stages = d.bytes(Kind::stageResult);
    OriginalProcesses::PostCaution::StageRequest result{};
    result.index = word(stages+10684);
    if (result.index > 5) result.index = 0;
    const auto *row = stages+4+result.index*stageStride;
    result.type = word(row);
    result.round = word(row+4);
    result.song = word(row+8);
    result.difficulty = word(row+12);
    result.side = word(row+20);
    if (result.type > 1 || row[28]) throw Error("Network stage controller unavailable");
    if (result.song >= songCount || result.difficulty >= 4 || result.side > 1 ||
        result.round >= 6 || word(row+16) != result.difficulty)
        throw Error("Invalid stage chart selection");
    result.stamp = word(row+24);
    result.firstOption = word(row+1044);
    result.secondOption = word(row+1052);
    result.speed = word(row+1060);
    result.scoreOption = word(row+40);
    result.goodOff = d.bytes(Kind::playerConfig)[224] != 0;
    result.localGhost = row[128+76*result.side];
    result.rivalGhost = row[280];

    // 1007FB80 and 1007FC00 prefer the two stage-local AVS names. The
    // fallback path rules are shared with the read-only catalog adapter.
    const auto &meta = tables.unlockSongs.at(result.song);
    Song song{};
    song.chartPrefix = meta.chartStem;
    song.audioPrefix = meta.previewStem;
    song.audioSuffix = meta.audioSuffix;
    result.timing = meta.timing;
    auto path = [&](unsigned offset,bool chart) {
        const auto *begin = row+offset;
        const auto *end = std::find(begin,begin+260,0);
        if (end == begin+260) throw Error("Unterminated stage file name");
        if (begin != end) return std::string(reinterpret_cast<const char *>(begin),size_t(end-begin));
        return "/"+(chart ? song.chartPath(result.difficulty) : song.audioPath(result.difficulty));
    };
    result.audioPath = path(298,false);
    result.chartPath = path(558,true);
    // 1008FE30 resets a separate recording owner even when a previous
    // collection exists. The data owner retains the two incoming buffers.
    auto *record = result.recording.data();
    const auto *music = d.bytes(Kind::musicInfo);
    const auto index = result.song*4+result.difficulty;
    int objects = int32_t(word(music+ruleBase+144*result.song+44+4*result.difficulty));
    if (objects <= 0) objects = int32_t(word(music+chartBase+52*index));
    if (objects < 0 || objects > 32767) throw Error("Invalid stage recording capacity");
    const auto character = word(d.bytes(Kind::playerConfig)+8);
    fields(record,{0x10293810,10001u|(result.song<<16),result.difficulty|(result.side<<16)});
    put(record+16,(character < 86 ? character : 0u)<<16);
    put(record+20,uint32_t(clock()/1000));
    put(record+24,word(d.bytes(Kind::account)+8));
    put(record+60,4u*unsigned(objects));
    put(record+68,unsigned(objects));
    record[72] = 1;
    return result;
}
std::array<unsigned,14> OriginalGameData::stagePackages() const {
    if (!impl_->battle.active) throw Error("Missing stage package owner");
    const auto *stages = impl_->bytes(Kind::stageResult);
    const auto index = word(stages+10684);
    const auto *row = stages+4+stageStride*(index <= 5 ? index : 0);
    auto select = [&](unsigned offset,unsigned count) {
        const auto value = word(row+offset);
        return value < count ? value : 0;
    };
    // 10160F80 repeats the object package when both players use the same skin.
    return {92+select(1004,6),98+select(1012,3),101+select(1008,2),101+select(1328,2),
            34,35,33,10,38,39,11,36,53,54};
}

void OriginalGameData::prepareBattleStage(const Tables &tables,const Clock &clock,OriginalRandom &stream,
        const OriginalProcesses::PostCaution::StageChoice &choice,uint32_t side,uint32_t area) {
    auto &d = *impl_;
    if (!d.battle.active || !clock || choice.song >= songCount || choice.difficulty >= 4 || side > 1)
        throw Error("Invalid music stage handoff");
    auto *setup = d.battle.setup.data();
    // 100793C0 packs three independent bitfields at offsets 0, 16 and 32.
    uint64_t mask = 0;
    unsigned next = 1;
    constexpr unsigned widths[] = {15,8,7};
    for (unsigned g = 0; g < 3; ++g)
        for (unsigned i = 0; i < widths[g]; ++i)
            if (choice.groups[next++]) mask |= uint64_t(1)<<(g*16+i);
    fields(setup+0x80,{uint32_t(mask),uint32_t(mask>>32)});
    // 100E3BD0 writes the two in-memory configuration windows only.
    auto *config = d.bytes(Kind::playerConfig);
    std::memcpy(config+8,setup+0x18,128);
    std::memcpy(config+136,setup+0x98,92);
    const auto *record = d.bytes(Kind::musicRecord)+4+recordStride*(choice.song+songCount*choice.difficulty);
    auto *stages = d.bytes(Kind::stageResult);
    const auto index = word(stages+0x29bc);
    auto *row = stages+4+stageStride*(index <= 5 ? index : 0);
    d.stage(row,tables,clock);
    fields(row,{word(setup),word(setup+4),choice.song,choice.difficulty,choice.difficulty,side});
    put(row+32,word(setup+0xf4));
    fields(row+288,{choice.filter,choice.parameter});
    copyBattleRecord(row,record,word(setup+0x60),stages,index);
    const auto opponent = battleOpponent(int32_t(word(d.bytes(Kind::playerInfo)+24)),choice.difficulty,
                                         word(setup+4),record,stream);
    stagePlayers(row,tables,stream,area,opponent);
    for (unsigned offset : {1000,1320}) std::memcpy(row+offset,setup+0x98,92);
}
void OriginalGameData::stagePlayers(Byte *row,const Tables &tables,OriginalRandom &stream,
                                    uint32_t area,unsigned opponent) {
    auto &d = *impl_;
    const auto *account = d.bytes(Kind::account);
    const auto *info = d.bytes(Kind::playerInfo);
    const auto *config = d.bytes(Kind::playerConfig);
    const auto *shop = d.bytes(Kind::cabinet)+0xfc;
    auto bounded = [](const Byte *src,size_t cap,const std::string &fallback) {
        if (!*src) return fallback;
        const auto *last = std::find(src,src+cap,0);
        if (last == src+cap) throw Error("Unterminated stage text");
        return std::string(reinterpret_cast<const char *>(src),last-src);
    };
    const auto shopName = bounded(shop,25,tables.names[1]);
    const auto &greeting = tables.names[d.region <= 1 ? 2 : 3];
    // 10080790. The two 320-byte players share the original stage index.
    auto *human = row+0x334;
    auto *cpu = human+320;
    const auto stageIndex = word(row+0x6f0);
    std::memset(human+72,0,108);
    std::memset(cpu+72,0,108);
    const auto character = word(config+8);
    fields(human,{word(account+8),word(account+12),stageIndex,0,area,character<86 ? character : 0,
                  word(info+24),word(info+28),word(info+0xb4),21,0,word(info+0x44),
                  word(info+0x124),word(info+0x12c)});
    std::memcpy(human+0x38,info+0xbc,16);
    text(human+72,17,bounded(info+4,17,tables.names[0]));
    text(human+89,25,shopName);
    text(human+114,33,bounded(info+32,33,greeting));
    const auto first = word(config+12), second = word(config+16);
    text(human+147,33,(tables.playerPanel.titles[first<=111 ? first : 0]+
                       tables.playerPanel.titles[second<=111 ? second : 1]).substr(0,32));
    // 100AA830 / 100AA7E0: positive ranks first, then ascending rank and type.
    std::array<unsigned,5> order{0,1,2,3,4};
    auto rank = [&](unsigned i) { return int32_t(word(info+0xf8+4*i)); };
    std::sort(order.begin(),order.end(),[&](unsigned a,unsigned b) {
        if ((rank(a)>0) != (rank(b)>0)) return rank(a)>0;
        return rank(a) != rank(b) ? rank(a)<rank(b) : a<b;
    });
    for (unsigned i = 0; i < 4; ++i) {
        const auto type = order[i];
        fields(human+0x110+12*i,{type+1,word(info+0xe4+4*type),uint32_t(rank(type))});
    }
    // 10080AE0. The tutorial supplies the separately verified row 18.
    const auto &descriptor = tables.opponents.at(opponent);
    const auto &labels = opponent == 18 ? tables.tutorialText : descriptor.text;
    const auto portrait = opponent == 18 ? tables.tutorialCharacter : descriptor.character;
    fields(cpu,{0,0,stageIndex,0,area,portrait,word(info+24),word(info+28),
                UINT32_MAX,opponent,1,0,0,0});
    text(cpu+72,17,labels[0]);
    text(cpu+89,25,shopName);
    text(cpu+114,33,greeting);
    text(cpu+147,33,labels[d.region == 2 ? 2 : 1]);
    for (unsigned i = 0; i < 4; ++i) {
        const auto *items = d.itemArray(Kind::item,9+i,tables);
        std::array<unsigned,34> available{};
        unsigned count = 1;
        for (unsigned j = 1; j < std::min(34u,tables.itemCounts[9+i]); ++j) {
            const auto state = word(items+24*j+12);
            if (!items[24*j+21] && (state == 1 || state == 2)) available[count++] = j;
        }
        put(cpu+0x38+4*i,available[(stream.next()&0x7fffffffu)%count]);
    }
}
void OriginalGameData::prepareCardSummary() {
    auto &d = *impl_;
    if (d.info.initialized != count) throw Error("Card summary requires initialized game data");
    const auto *records = d.bytes(Kind::musicRecord);
    const float total = recordTotal(records);
    const double scaled = double(total)*10;
    const auto score = scaled >= -2147483648. && scaled < 2147483648. ?
                       uint32_t(int32_t(scaled)) : 0x80000000u;
    unsigned tier = 10;
    while (tier && !(total >= float(500+500*tier))) --tier;
    auto *player = d.bytes(Kind::playerInfo);
    put(player+0x128,score);
    put(player+0x124,score);
    put(player+0x12c,tier);
    put(player+0x130,word(player+0xcc));

    auto *config = d.bytes(Kind::playerConfig);
    if (word(config+8)) return;
    const auto &links = d.storage.at(d.index(Kind::item)).links;
    const auto row = std::find_if(links.begin(),links.end(),[](const auto &v){ return v.field == 0x1c; });
    if (row == links.end()) throw Error("Missing card item group");
    const auto &group = d.storage.at(row->target);
    for (unsigned i = 0; i < 3; ++i) {
        const auto offset = row->offset+24*i+12;
        if (offset+4 > group.size) throw Error("Incomplete card item group");
        if (word(group.memory.get()+offset) == 2) {
            put(config+8,i);
            break;
        }
    }
}
OriginalProcesses::CardSummary OriginalGameData::cardSummary(
    const Tables &t,bool signedIn,const std::function<std::u16string(std::string_view)> &decode,
    int32_t rankingIndex,int32_t eventValue) const {
    auto &d = *impl_;
    if (d.info.initialized != count || !decode) throw Error("Card summary inputs unavailable");
    OriginalProcesses::CardSummary out;
    const auto &panel = t.playerPanel;
    const auto *player = d.bytes(Kind::playerInfo);
    const auto *config = d.bytes(Kind::playerConfig);
    const auto *records = d.bytes(Kind::musicRecord);
    const auto *rules = d.bytes(Kind::musicInfo)+ruleBase;
    const auto &links = d.storage.at(d.index(Kind::item)).links;
    auto group = [&](unsigned index) {
        const auto row = std::find_if(links.begin(),links.end(),
                                        [=](const auto &v){ return v.field == 4+4*index; });
        if (row == links.end()) throw Error("Missing summary item group");
        const auto &block = d.storage.at(row->target);
        if (row->offset || block.size/24 != t.itemCounts.at(index))
            throw Error("Invalid summary item capacity");
        return block.memory.get();
    };
    out.grade = word(player+0x18);
    out.playerClass = int32_t(word(player+0xb4));
    out.character = word(config+8);
    if (out.character >= 86) out.character = 0;
    out.property = panel.properties[out.character];
    const auto *cards = d.bytes(Kind::charaCard);
    for (unsigned i = 0; i < 86; ++i)
        if (word(cards+4+16*i) == out.character) out.rank = word(cards+8+16*i);
    const auto *characters = group(6);
    bool owned = false;
    for (unsigned i = 0; i < t.itemCounts[6]; ++i)
        if (word(characters+24*i+12) == 2) owned = true;
    out.missingCharacter = signedIn && !owned;
    constexpr unsigned fields[] = {0x74,0x7c,0x80,0x84,0x88};
    for (unsigned i = 0; i < 5; ++i) {
        out.previous[i] = word(player+0xe4+4*i);
        out.current[i] = word(player+fields[i]);
    }
    if (rankingIndex < -1 || rankingIndex >= 5) throw Error("Invalid ranking selection");
    out.rankingIndex = rankingIndex;
    out.rankingScore = word(player+0x9c+4*rankingIndex);
    out.eventValue = eventValue;
    // 10130C15 visits chart records in song order, with difficulty-major storage.
    const auto *songs = group(0);
    for (unsigned i = 0; i < songCount; ++i) {
        const auto &song = t.catalog[i];
        const auto overrideCategory = word(rules+144*(song.id < songCount ? song.id : 0)+24);
        const auto category = overrideCategory == 5 ? song.category : overrideCategory;
        if (!category) continue;
        const auto *item = i < t.itemCounts[0] ? songs+24*i : nullptr;
        const unsigned mask = item && word(item+12) == 2 ? word(item+8) : 0;
        for (unsigned difficulty = 0; difficulty < 4; ++difficulty) {
            const auto *r = records+4+recordStride*(i+songCount*difficulty);
            const bool standard = difficulty != 3 || song.fourth;
            if (word(r+140) != 2 && !(mask & (1u<<difficulty)) &&
                !(category == 3 && difficulty != 3) && !(signedIn && category == 2 && standard))
                continue;
            ++out.charts[difficulty];
            const auto best = std::max(int32_t(word(r+12)),int32_t(word(r+56)));
            if (best == 3 || best == 4) ++out.cleared[difficulty];
            if ((r[36]|r[76]) & 1) ++out.fullCombo[difficulty];
        }
    }
    const auto *name = reinterpret_cast<const char *>(player+4);
    const auto *end = std::find(name,name+17,'\0');
    if (end == name+17) throw Error("Unterminated player name");
    out.encoded[0] = end == name ? t.names[0] : std::string(name,end);
    const auto left = word(config+12), right = word(config+16);
    out.encoded[1] = panel.titles[left <= 111 ? left : 0]+panel.titles[right <= 111 ? right : 1];
    const uint32_t account = word(d.bytes(Kind::account)+8);
    if (!account) out.encoded[2] = panel.guest;
    else {
        // 100AF910 formats the existing session account for display only.
        const auto suffix = uint32_t((uint64_t(int64_t(int32_t(account)))*0x82d285u)%10000000);
        const auto number = suffix+((2*suffix+6)%7+1)*10000000;
        char label[13];
        std::snprintf(label,sizeof(label),"RB-%04u-%04u",number/10000,number%10000);
        out.encoded[2] = label;
    }
    for (size_t i = 0; i < 3; ++i) out.labels[i] = decode(out.encoded[i]);
    out.skill = word(player+0x124);
    unsigned tier = 10;
    while (tier && int32_t(out.skill) < int32_t(5000+5000*tier)) --tier;
    out.color = panel.colors[tier];
    const auto xp = int32_t(word(player+0x130));
    for (unsigned i = 1; i <= 98; ++i)
        if (panel.experience[i] <= xp) out.level = i;
    if (out.level < 98) {
        const auto base = panel.experience[out.level];
        const auto span = int64_t(panel.experience[out.level+1])-base;
        if (span > 0 && xp >= base) out.gauge = uint32_t(double(float(int64_t(xp)-base)/float(span))*130);
    }
    auto stats = panel.stats[out.level];
    if (out.rank >= panel.bonuses.size()) throw Error("Invalid character rank");
    stats.hp += panel.bonuses[out.rank].hp;
    stats.hit += panel.bonuses[out.rank].hit;
    for (unsigned i = 0; i < 4; ++i) {
        const auto *items = group(9+i);
        const unsigned selected = word(player+0xbc+4*i);
        const auto count = t.itemCounts[9+i];
        out.wear[i] = selected < count ? selected : 0;
        auto bonus = selected < 34 ? panel.equipment[i][selected] : Tables::PlayerPanel::Stats{};
        // 100ABB20 and 100AB810 maximize each component independently.
        for (unsigned j = 0; j < std::min(count,34u); ++j) {
            const auto *item = items+24*j;
            const auto state = word(item+12);
            if (item[21] || (state != 1 && state != 2)) continue;
            bonus.hp = std::max(bonus.hp,panel.equipment[i][j].hp);
            bonus.hit = std::max(bonus.hit,panel.equipment[i][j].hit);
        }
        stats.hp += bonus.hp;
        stats.hit += bonus.hit;
    }
    out.hp = stats.hp;
    out.hit = stats.hit;
    return out;
}
OriginalCabinet::TestAccess OriginalGameData::testCabinet() {
    auto &s = *impl_;
    if (s.info.initialized != count)
        throw Error("TEST requires initialized cabinet data");
    return {{s.bytes(Kind::cabinet), OriginalCabinet::size},
            s.testSeconds,
            s.info.cabinet.playLogWriteDeclined};
}
const OriginalGameData::Rankings &OriginalGameData::rankings() const {
    if (impl_->info.initialized <= size_t(Kind::hitChart))
        throw Error("Hit chart is not ready");
    return impl_->work;
}
const Tables::Shop &OriginalGameData::shop() const {
    if (!impl_->itemShop)
        throw Error("Shop source is not bound");
    return *impl_->itemShop;
}
size_t OriginalGameData::auxiliary(Auxiliary k) const {
    if (size_t(k) >= impl_->info.auxiliaries)
        throw Error("Auxiliary game data is missing");
    return impl_->secondary[size_t(k)];
}
OriginalGameData::Progress OriginalGameData::progress() const {
    return impl_->info;
}
OriginalGameData::View OriginalGameData::block(size_t index) const {
    const auto &b = impl_->storage.at(index);
    return {b.memory.get(), b.size, b.links};
}
size_t OriginalGameData::owner(Kind k) const {
    return impl_->index(k);
}
const std::array<int32_t, 16> &OriginalGameData::playfield() const {
    return impl_->bounds;
}
uint32_t OriginalGameData::chartState(uint32_t song, uint32_t diff) const {
    if (song >= songCount || diff >= 4 || impl_->info.initialized <= size_t(Kind::musicRecord))
        throw Error("Music record not ready or invalid chart");
    return word(impl_->bytes(Kind::musicRecord) + 4 + recordStride * (song + songCount * diff) +
                140);
}
} // namespace rb
