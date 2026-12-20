#include "rb/OriginalGameData.hpp"
#include <algorithm>
#include <cstring>

namespace rb {
namespace {
using Entries = OriginalGameData::Rankings;
using Row = OriginalGameTables::Rank;
// 100302D0: both original comparisons answer "before" rather than returning
// zero on an exact tie. Preserve the partition/short-sort tie order instead
// of passing a non-strict comparator to std::sort. Recurse on the smaller run.
template <class Greater> void order(Entries &a, int low, int high, const Greater &after) {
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
        if (right == pivot)
            --right;
        if (right - low < high - left) {
            order(a, low, right, after);
            low = left;
        } else {
            order(a, left, high, after);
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
void put(uint8_t *p, uint32_t n) {
    std::memcpy(p, &n, 4);
}
} // namespace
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
