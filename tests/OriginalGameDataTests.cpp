#include "rb/OriginalGameData.hpp"
#include <algorithm>
#include <iostream>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
namespace {
using namespace rb;
using Data = OriginalGameData;
using Kind = Data::Kind;
void check(bool ok, int line) {
    if (!ok)
        throw std::logic_error("Original game data assertion at " + std::to_string(line));
}
#define CHECK(x) check(bool(x), __LINE__)
template <class F> void rejects(F fn) {
    try {
        fn();
    } catch (const Error &) {
        return;
    }
    CHECK(false);
}
std::unique_ptr<uint8_t[]> alloc(size_t n) {
    auto p = std::make_unique<uint8_t[]>(n);
    std::fill_n(p.get(), n, 0xab);
    return p;
}
uint32_t field(const Data &d, Kind k, size_t offset) {
    auto view = d.block(d.owner(k));
    CHECK(offset + 4 <= view.size);
    uint32_t n;
    std::memcpy(&n, view.bytes + offset, 4);
    return n;
}
void emit(uint32_t n) {
    std::cout.write(reinterpret_cast<const char *>(&n), 4);
}
// Piped directly to the paired test. Nothing from the module is serialized
// to an output asset, fixture directory, report or repository file.
void snapshot(const Data &data) {
    const auto state = data.progress();
    emit(state.allocations);
    emit(state.initialized);
    for (size_t i = 0; i < Data::count; ++i)
        emit(uint32_t(data.owner(Kind(i))));
    for (auto n : data.playfield())
        emit(uint32_t(n));
    for (size_t i = 0; i < state.allocations; ++i) {
        auto block = data.block(i);
        emit(block.size);
        emit(uint32_t(block.links.size()));
        for (auto &ref : block.links) {
            emit(ref.field);
            emit(ref.target);
            emit(ref.offset);
        }
        std::cout.write(reinterpret_cast<const char *>(block.bytes), block.size);
    }
}
void compare(const char *module, uint32_t region, uint64_t start) {
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    auto tables = OriginalGameTables::read(readFile(module));
    CHECK(tables.values.size() == 54662 && tables.charts.size() == 2155 &&
          tables.aliases.size() == 633);
    Data data(alloc);
    uint64_t samples = 0;
    const auto clock = [&] { return start + 1003 * samples++; };
    data.construct(tables, region, clock);
    CHECK(samples == 6);
    snapshot(data);
    data.initialize(tables, clock, [] { return std::nullopt; });
    CHECK(samples == 12);
    snapshot(data);
    CHECK(data.progress().itemCount == 3040 && data.progress().bytes == 7689512);
    emit(data.progress().availableCharts);
}
OriginalGameTables inputs() {
    OriginalGameTables t;
    t.itemCounts.fill(2);
    t.names = {"a", "b", "c", "d", "e"};
    t.catalog[42] = {42, 3, {1, 0, 15, 8}, false};
    t.catalog[43] = {43, 3, {0xff, 1, 16, 9}, true};
    t.catalog[44] = {44, 2, {2, 2, 2, 2}, true};
    t.values = {{945, 1, 0, 1, 0},
                {0, 1, 4, 1, 0},
                {0, 1, 0, 60, 0},
                {944, 79, 3, 59, 1},
                {944, 80, 3, 59, 7}};
    t.aliases = {{944, 945}, {945, 8}, {944, 8}};
    t.charts = {{945, 0, {}, {}}, {0, 4, {}, {}}, {944, 3, {-3, 1, 2}, {'X'}}};
    return t;
}
void test(uint32_t region) {
    auto t = inputs();
    Data d(alloc);
    unsigned ticks = 0;
    const auto clock = [&] { return 900ull + 1000 * ticks++; };
    rejects([&] { d.owner(Kind::common); });
    rejects([&] { d.initialize(t, clock, [] { return std::nullopt; }); });
    d.construct(t, region, clock);
    CHECK(d.progress().owners == 33 && d.progress().allocations == 50 && ticks == 6);
    rejects([&] { d.construct(t, region, clock); });
    rejects([&] { d.chartState(0, 0); });
    CHECK(field(d, Kind::cabinet, 56) == (region ? 0 : 32400));
    CHECK(field(d, Kind::cabinet, 28) == (region == 2 ? 4 : 3));
    CHECK(field(d, Kind::stageResult, 4 + 24) == 0);
    CHECK(d.block(d.owner(Kind::stageResult)).bytes[4 + 820 + 114] == (region < 2 ? 'c' : 'd'));
    CHECK(field(d, Kind::musicRecord, 4 + 3779 * 148 + 136) == UINT32_MAX);
    CHECK(field(d, Kind::generalEvent, 4 + 9999 * 24) == UINT32_MAX);
    CHECK(field(d, Kind::ghost, 0x2d1bc - 4) == 2);
    const auto tree = d.block(d.owner(Kind::playerParam));
    CHECK(tree.links.size() == 2);
    auto head = d.block(tree.links[1].target);
    CHECK(head.links.size() == 3 && head.bytes[2081] == 1);
    unsigned calls = 0, queries = 0;
    d.initialize(
        t, clock,
        [&]() -> std::optional<std::string> {
            ++queries;
            return std::nullopt;
        },
        [&](auto kind) {
            CHECK(size_t(kind) == calls && d.progress().initialized == calls);
            ++calls;
        });
    auto result = d.progress();
    CHECK(calls == 11 && queries == 1 && result.initialized == 10 && !result.locationRead);
    CHECK(result.allocations == 80 && result.itemCount == 30 && ticks == 12);
    CHECK(field(d, Kind::stageResult, 4 + 24) == 6 &&
          field(d, Kind::stageResult, 4 + 5 * 1780 + 1776) == 5);
    CHECK(field(d, Kind::common, 8) == 852 && field(d, Kind::phase, 16) == INT32_MAX);
    CHECK(field(d, Kind::playerConfig, 152) == 100 &&
          field(d, Kind::playerInfo, 308 + 27 * 128) == 27);
    CHECK(field(d, Kind::musicInfo, 0x1baf84 - 4) == 7 &&
          field(d, Kind::musicInfo, 0x1bbe48 - 4) == 8);
    CHECK(field(d, Kind::musicInfo, 0x1ebe18 - 52) == uint32_t(-3));
    CHECK(d.chartState(42, 0) == 2 && !d.chartState(42, 3) && !d.chartState(43, 2) &&
          d.chartState(43, 3) == 2);
    CHECK(!d.chartState(44, 0) && result.availableCharts == 4 && d.playfield()[15] == 651);
    rejects([&] { d.chartState(945, 0); });
    rejects([&] { d.chartState(0, 4); });
    rejects([&] { d.initialize(t, clock, [] { return std::nullopt; }); });
}
void tableBounds() {
    // Synthetic, file-backed PE32 section. Use a nonzero RVA/raw delta.
    constexpr uint32_t delta = 0x100000, base = 0x1b0000, limit = 0x364400;
    Bytes bytes(limit - delta);
    auto set = [&](size_t off, uint32_t n) { std::memcpy(bytes.data() + off, &n, 4); };
    set(0x3c, 0x80);
    set(0x80, 0x4550);
    set(0x84, 0x1014c);
    set(0x94, 0xe0);
    set(0x98, 0x10b);
    set(0xb4, 0x10000000);
    set(0x180, limit - base);
    set(0x184, base);
    set(0x188, limit - base);
    set(0x18c, base - delta);
    bytes[0x2af7b0 - delta] = 0x80;
    bytes[0x34fa08 - delta + 1] = 0x80;
    bytes[0x363a10 - delta + 1] = 0x80;
    set(0x1b4198 - delta + 556, 17);
    set(0x293870 - delta + 56, 19);
    auto tables = OriginalGameTables::read(bytes);
    CHECK(tables.values.empty() && tables.aliases.empty() && tables.charts.empty());
    CHECK(tables.catalog[1].id == 17 && tables.itemCounts[14] == 19);
    for (size_t index : {0x2af7b0, 0x34fa09, 0x363a11}) {
        bytes[index - delta] = 0;
        rejects([&] { OriginalGameTables::read(bytes); });
        bytes[index - delta] = 0x80;
    }
    set(0x18c, UINT32_MAX);
    rejects([&] { OriginalGameTables::read(bytes); });
    set(0x18c, base - delta);
    set(0x180, 0x100);
    rejects([&] { OriginalGameTables::read(bytes); });
    set(0x180, limit - base);
    bytes.resize(0x3643f7 - delta);
    rejects([&] { OriginalGameTables::read(bytes); });
}
void faults() {
    auto t = inputs();
    const auto clock = [] { return 0; };
    const auto location = [] { return std::nullopt; };
    for (unsigned limit = 0; limit < 80; ++limit) {
        unsigned calls = 0;
        Data d([&](size_t n) { return calls++ == limit ? nullptr : alloc(n); });
        rejects([&] {
            d.construct(t, 0, clock);
            d.initialize(t, clock, location);
        });
        CHECK(d.progress().allocations == limit && d.progress().initialized <= 5 &&
              calls == limit + 1);
    }
    for (unsigned stop = 0; stop <= 10; ++stop) {
        Data d(alloc);
        d.construct(t, 0, clock);
        rejects([&] {
            d.initialize(t, clock, location, [&](Kind k) {
                if (unsigned(k) == stop)
                    throw Error("cancelled");
            });
        });
        CHECK(d.progress().initialized == stop);
    }
    rejects([&] { OriginalGameTables::read(Bytes(256, 0)); });
    t.itemCounts.back() = 946;
    Data d(alloc);
    d.construct(t, 0, clock);
    rejects([&] { d.initialize(t, clock, location); });
    CHECK(d.progress().initialized == 4);
}
} // namespace
int main(int argc, char **argv) {
    try {
        if (argc == 5 && std::string(argv[1]) == "--compare") {
            compare(argv[2], uint32_t(std::stoul(argv[3])), std::stoull(argv[4]));
            return 0;
        }
        for (uint32_t i = 0; i < 4; ++i)
            test(i);
        tableBounds();
        faults();
        std::cout << "PASS 33 original game data owners, 10 reset callbacks, 80 allocation "
                     "failures, chart and cabinet defaults\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
