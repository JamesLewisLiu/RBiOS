#include "rb/OriginalGameData.hpp"
#include <algorithm>
#include <cstring>
#include <cmath>

namespace rb {
namespace {
using Row = OriginalGameTables::Rank;
// 100302D0: both original comparisons answer "before" rather than returning
// zero on an exact tie. Preserve the partition/short-sort tie order instead
// of passing a non-strict comparator to std::sort. Recurse on the smaller run.
template <class Entries,class Greater,class Equal>
void order(Entries &a, int low, int high, const Greater &after,const Equal &equal) {
    while (high - low >= 8) {
        int pivot = low + (high - low + 1) / 2;
        if (after(a[low], a[pivot]))
            std::swap(a[low], a[pivot]);
        if (after(a[low], a[high]))
            std::swap(a[low], a[high]);
        if (after(a[pivot], a[high]))
            std::swap(a[pivot], a[high]);
        int left = low, right = high;
        for (;;) {
            do {
                ++left;
            } while (left <= high && (left == pivot || !after(a[left], a[pivot])));
            do {
                --right;
            } while (right > pivot && after(a[right], a[pivot]));
            if (left > right)
                break;
            std::swap(a[left], a[right]);
            if (right == pivot)
                pivot = left;
        }
        // 1003044D skips the run equal to the pivot. The hit-chart
        // comparators never report equality, but 1008CF80 does.
        while (right > low && (right == pivot || equal(a[right],a[pivot]))) --right;
        if (right - low < high - left) {
            order(a, low, right, after,equal);
            low = left;
        } else {
            order(a, left, high, after,equal);
            high = right;
        }
    }
    for (; low < high; --high) {
        int largest = low;
        for (int i = low + 1; i <= high; ++i)
            if (after(a[i], a[largest]))
                largest = i;
        if (largest != high)
            std::swap(a[largest], a[high]);
    }
}
template <class Greater>
void order(OriginalGameData::Rankings &a,int low,int high,const Greater &after) {
    order(a,low,high,after,[](const Row &,const Row &){ return false; });
}
uint32_t word(const uint8_t *p) {
    uint32_t v;
    std::memcpy(&v,p,4);
    return v;
}
void put(uint8_t *p, uint32_t n) {
    std::memcpy(p, &n, 4);
}
} // namespace
void OriginalGameData::assignSessionLevels(uint8_t *music,const uint8_t *records,
                                            int32_t grade,const OriginalGameTables &tables) {
    // 1008D5E0 builds 16-byte rows at 124FD448. Preserve the game's
    // partition order because equal scores can straddle a boundary.
    struct Chart { unsigned song,difficulty,level,score; };
    std::vector<Chart> rows;
    constexpr unsigned songs = OriginalGameTables::songs;
    rows.reserve(4*songs);
    std::array<unsigned,15> counts{};
    const auto estimate = [&](unsigned song,unsigned difficulty,unsigned level) {
        // 100ADB50 tries the upper grades down to 47 before interpolation.
        for (int slot = std::clamp(grade,0,59);; --slot) {
            const auto *v = music+4+8*(slot+60*(difficulty+4*song));
            if (int32_t(word(v+4)) >= (slot <= 47 ? 10 : 5)) return word(v)&0xffffu;
            if (slot <= 47) break;
        }
        constexpr int limits[][2] = {
            {7500,9750},{7500,9700},{7250,9700},{7000,9650},{6750,9650},
            {6000,9600},{5500,9600},{5000,9550},{4500,9550},{4000,9500},
            {3000,9300},{3000,9300},{3000,9300}
        };
        const auto &range = limits[std::min(level,12u)];
        const double low = float(std::sqrt(2.0));
        const double position = float(std::sqrt(double(std::clamp(grade,0,47)+2)));
        const float ratio = float((position-low)/(7.0-low));
        return unsigned(range[0]+double(ratio)*(range[1]-range[0]));
    };
    for (unsigned i = 0; i < songs; ++i) {
        const auto &song = tables.catalog[i];
        const auto *rule = music+0x1ebe18+144*(song.id < songs ? song.id : 0);
        const auto category = word(rule+24);
        if (!(category == 5 ? song.category : category)) continue;
        for (unsigned j = 0; j < 4; ++j) {
            if (song.levels[j] >= 128) continue;
            const auto overrideLevel = word(rule+28+4*j);
            const auto level = overrideLevel == UINT32_MAX ? unsigned(song.levels[j])-1 : overrideLevel;
            if (level >= counts.size()) continue;
            const auto *r = records+4+148*(i+songs*j);
            int32_t plays = int32_t(word(r+8)+word(r+52));
            if (!word(r+12) && !word(r+116) && int32_t(word(r+124)) <= 3) plays = 0;
            const auto best = std::max(int32_t(word(r+12)),int32_t(word(r+56)));
            const auto prior = estimate(i,j,level);
            unsigned score = prior;
            if (plays > 0 && best != 1) {
                const auto actual = std::max(word(r+20)&65535u,word(r+64)&65535u);
                const double weight = std::min(1.f,float(plays)*0.35f);
                score = unsigned(prior*(1.0-weight)+actual*weight);
            }
            rows.push_back({i,j,level,std::min(score,10000u)});
            ++counts[level];
        }
    }
    order(rows,0,int(rows.size())-1,[](const Chart &a,const Chart &b) {
        return a.level != b.level ? a.level > b.level : a.score < b.score;
    },[](const Chart &a,const Chart &b) {
        return a.level == b.level && a.score == b.score;
    });
    std::array<unsigned,37> cuts{};
    unsigned offset = 0, index = 0;
    for (unsigned level = 0; level < counts.size(); ++level) {
        const unsigned divisions = level < 2 ? 1 : level < 6 ? 2 : 3;
        for (unsigned i = 0; i < divisions; ++i)
            cuts[index++] = offset+i*(counts[level]/divisions);
        offset += counts[level];
    }
    unsigned bucket = 0;
    for (unsigned i = 0; i < rows.size(); ++i) {
        while (bucket+1 < cuts.size() && cuts[bucket+1] <= i) ++bucket;
        const auto &row = rows[i];
        put(music+0x1ebe20+144*row.song+4*row.difficulty,bucket);
    }
}
uint32_t OriginalGameData::populateHitChart(AvsArenaSpan record, Rankings &work,
                                            const OriginalGameTables &tables,
                                            OriginalRandom &stream) {
    constexpr int songs = int(OriginalGameTables::songs), groups = 7, periods = 3, limit = 60;
    constexpr size_t stride = 12u * (limit + 1);
    if (record.size != 0x3c78 || !record.data)
        throw Error("Invalid hit chart record");
    static_assert(sizeof(Row) == 16 && 4 + groups * periods * stride == 15376);
    // 1008EB60: preserve the three vector proxies at the end of the record.
    std::memset(record.data + 0x3c70, 0, 5);
    uint32_t inserted = 0;
    auto draw = [&] { return (stream.next() & 0x7fffffffu) % 500000u + 1; };
    auto key = [&](const Row &r) { return tables.catalog[r.song].sortKey; };
    for (int period = 0; period < periods; ++period) {
        std::array<uint32_t, groups> counts{};
        auto entries = [&](int group) {
            return record.data + 4 + stride * (period + periods * group);
        };
        for (int group = 0; group < groups; ++group) {
            auto *p = entries(group);
            std::memset(p, 0, 12);
            std::memset(p + 12, 0xff, limit * 12);
        }
        for (uint32_t i = 0; i < work.size(); ++i)
            work[i] = {i, draw(), draw(), songs};
        // 1008ECF0: assign the previous position independently in each group.
        order(work, 0, songs - 1, [&](const Row &a, const Row &b) {
            return a.previous != b.previous ? a.previous < b.previous : key(a) > key(b);
        });
        for (auto &row : work) {
            for (int group = 0; group < groups; ++group)
                if (tables.catalog[row.song].groups & (1u << group))
                    row.priorPosition = counts[group]++;
        }
        // 1008EC60: the second pass uses the first pass's order on a tie.
        order(work, 0, songs - 1, [&](const Row &a, const Row &b) {
            if (a.current != b.current)
                return a.current < b.current;
            if (a.priorPosition != b.priorPosition)
                return a.priorPosition > b.priorPosition;
            return key(a) > key(b);
        });
        counts.fill(0);
        for (const auto &row : work) {
            for (int group = 0; group < groups; ++group) {
                if (!(tables.catalog[row.song].groups & (1u << group)) || counts[group] >= limit)
                    continue;
                const auto position = counts[group]++;
                auto *p = entries(group) + 12 + 12 * position;
                put(p, row.song);
                put(p + 4, position);
                put(p + 8, row.priorPosition);
                ++inserted;
            }
        }
        for (int group = 0; group < groups; ++group)
            put(entries(group) + 8, counts[group]);
    }
    return inserted;
}
} // namespace rb
