#include "rb/OriginalGameData.hpp"
#include "rb/MusicSheet.hpp"
#include <algorithm>
#include <filesystem>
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
OriginalCabinet::Services offline() {
    OriginalCabinet::Services s;
    s.read = [](auto) { return std::nullopt; };
    s.book = [](auto, uint32_t, uint32_t) {};
    s.clock = [] { return 0; };
    s.calendar = [] { return std::nullopt; };
    s.writeOptions = [](auto) { return false; };
    s.reloadOptions = [] { return -15; };
    return s;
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
    auto services = offline();
    services.clock = clock;
    data.initialize(
        tables, clock, [] { return std::nullopt; },
        [&](Kind k) {
            if (k == Kind::cabinet) {
                CHECK(samples == 12 && data.progress().bytes == 7689512);
                snapshot(data);
                emit(data.progress().availableCharts);
            }
        },
        &services);
    // A separate zero-state fixture forces exact ties through both original sorts.
    auto stream = start ? OriginalRandom::seeded(uint32_t(start) + region) : OriginalRandom{};
    for (auto n : stream.words)
        emit(n);
    data.finish(tables, stream);
    CHECK(samples == 14);
    const auto repair = data.repairCharts(tables);
    CHECK(repair.eligible == 2155 && !repair.repaired && repair.uncovered.empty());
    snapshot(data);
    for (unsigned i = 0; i < 4; ++i)
        emit(uint32_t(data.auxiliary(Data::Auxiliary(i))));
    for (auto n : stream.words)
        emit(n);
    for (const auto &row : data.rankings()) {
        emit(row.song);
        emit(row.current);
        emit(row.previous);
        emit(row.priorPosition);
    }
    for (auto n : data.shop().fields)
        emit(n);
    emit(uint32_t(data.shop().label.size()));
    std::cout << data.shop().label;
    CHECK(data.progress().itemCount == 3040 && data.progress().bytes == 7689676);
    emit(data.progress().hitChartRows);
    for (unsigned i = 0; i < 2; ++i) {
        const auto begin = samples;
        data.resetSession(
            tables, clock, [] { return std::nullopt; }, [](auto kind) { emit(uint32_t(kind)); });
        emit(uint32_t(samples - begin));
        snapshot(data);
    }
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
void chartRepair() {
    SheetCounts counts;
    counts.total = {207,221};
    counts.longTicks = {7,20};
    counts.extra = {55,77};
    counts.speedAverage = 230;
    counts.speedMinimum = 194;
    counts.speedMaximum = 243;
    CHECK(Data::chartStatistics(counts) ==
          (std::array<int32_t,9>{207,221,7,20,10,8,230,194,243}));
    counts.total = {407,421};
    const auto boundary = Data::chartStatistics(counts);
    CHECK(boundary[4] == 16 && boundary[5] == 12);
    counts.afterJustReflec = {3,450};
    const auto reduced = Data::chartStatistics(counts);
    CHECK(reduced[4] == 15 && reduced[5] == -1);

    auto t = inputs();
    t.catalog[42] = {42,2,{1,0xff,15,8},false};
    t.catalog[43] = {43,0,{1,0,16,9},true};
    t.catalog[45] = {70,1,{1,2,0,0},false};
    t.catalog[944] = {944,1,{0,0,0,1},false};
    t.charts = {{42,0,{-3,1},{}}, {42,2,{17,0},{}}, {42,3,{0,18},{}},
                {70,0,{1,1},{}}, {45,1,{2,2},{}}};
    std::vector<uint8_t *> blocks;
    Data data([&](size_t n) {
        auto block = alloc(n);
        blocks.push_back(block.get());
        return block;
    });
    auto clock = [] { return 0ull; };
    data.construct(t,0,clock);
    rejects([&] { (void)data.repairCharts(t); });
    data.initialize(t,clock,[] { return std::nullopt; });
    const auto view = data.block(data.owner(Kind::musicInfo));
    auto *music = blocks.at(data.owner(Kind::musicInfo));
    auto store = [](uint8_t *p,unsigned song,unsigned offset,uint32_t value) {
        std::memcpy(p+0x1ebe18+144*song+offset,&value,4);
    };
    store(music,42,28+4,7); // Signed negative catalog level still disqualifies.
    store(music,42,44+8,0);
    store(music,43,24,2);
    store(music,43,44,99); // One override covers both missing sides.
    store(music,43,28+4,14);
    store(music,43,28+12,15);
    store(music,44,24,0);
    Bytes expected(view.bytes,view.bytes+view.size);
    const auto scan = data.repairCharts(t);
    CHECK(scan.eligible == 8 && !scan.repaired && scan.uncovered.size() == 5);
    CHECK(std::equal(expected.begin(),expected.end(),view.bytes));

    unsigned calls = 0;
    const auto result = data.repairCharts(t,[&](unsigned song,unsigned diff) -> std::optional<SheetCounts> {
        constexpr unsigned order[][2] = {{42,2},{42,3},{43,1},{45,1},{944,3}};
        CHECK(calls < 5 && song == order[calls][0] && diff == order[calls][1]);
        ++calls;
        if (song == 43) return std::nullopt;
        return counts;
    });
    CHECK(calls == 5 && result.eligible == 8 && result.repaired == 4);
    CHECK(result.uncovered.size() == 1 && result.uncovered[0].song == 43 &&
          result.uncovered[0].difficulty == 1);
    // Check the entire owner, including the untouched chart rows and ID 70.
    constexpr unsigned repaired[][2] = {{42,2},{42,3},{45,1},{944,3}};
    for (const auto &slot : repaired) {
        unsigned offset = 44+4*slot[1];
        for (unsigned value : {407u,15u,7u,230u,194u,243u}) {
            store(expected.data(),slot[0],offset,value);
            offset += 16;
        }
    }
    CHECK(std::equal(expected.begin(),expected.end(),view.bytes));
    t.catalog[46] = {UINT32_MAX,1,{1,0,0,0},false};
    const auto again = data.repairCharts(t,[](unsigned song,unsigned) {
        CHECK(song != 46);
        return SheetCounts{};
    });
    CHECK(!again.repaired && again.uncovered.size() == 3 && again.uncovered[0].song == 43 &&
          again.uncovered[1].song == 45 && again.uncovered[2].song == 46);
    CHECK(std::equal(expected.begin(),expected.end(),view.bytes));
}
void regionDefaults(uint32_t region) {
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
    constexpr uint32_t delta = 0x100000, base = 0x190000, limit = 0x376600;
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
    set(0x2349c4 - delta + 36, 0x102349b0);
    for (size_t index = 0; index < 103; ++index)
        set(0x3647f0 - delta + 16 * index, 0x101b0010);
    bytes[0x1b0010 - delta] = 'a';
    for (size_t index = 0; index < 234; ++index)
        for (size_t variation = 0; variation < 80; ++variation)
            set(0x1907fc - delta + 4 * (81 * index + variation), variation ? 0x101b0020 : 0x101b0010);
    bytes[0x1a3020 - delta + 189] = 1;
    for (size_t i = 0; i < 29; ++i) set(0x3737f8 - delta + 4 * i, 0x101b0040);
    bytes[0x1b0040 - delta] = 0x81;
    bytes[0x1b0041 - delta] = 0x40;
    set(0x364e58 - delta, 2);
    for (uint32_t i = 0; i < 74; ++i) {
        const auto row = 0x36c438 - delta + 12*i;
        set(row,i); set(row+4,4); set(row+8,OriginalProcessTable::bootFactory);
    }
    set(0x36c438-delta+74*12,OriginalProcessTable::end);
    std::memcpy(bytes.data()+0x26fa7c-delta,"%s demo",8);
    std::memcpy(bytes.data()+0x1a9498-delta,"%s:%s:%s:%s:%s",15);
    bytes[0x26fa6c-delta]='A'; bytes[0x26fab0-delta]=':';
    for(unsigned i=0;i<15;++i)set(0x3764bc-delta+i*4,0x101b0010);
    for(unsigned i=0;i<6;++i)set(0x3758d4-delta+i*4,0x101b0010);
    for(unsigned i=0;i<5;++i)set(0x272d88-delta+i*4,0x101b0010);
    std::memcpy(bytes.data()+0x1b0080-delta,"A%04d",6);
    set(0x272d90-delta,0x101b0080);
    std::memcpy(bytes.data()+0x272d5c-delta,"tile",5);
    set(0x27312c-delta,6);
    for(unsigned choice=0;choice<2;++choice){
        const size_t begin=(choice?0x3672d8:0x3671e8)-delta;
        const unsigned n=choice?16:18;
        for(unsigned i=0;i<n;++i){
            set(begin+12*i,i==n-2?uint32_t(-4):i==n-1?uint32_t(-5):i+39);
            set(begin+12*i+4,0x101b0010);
        }
        set(begin+n*12,uint32_t(-8));
    }
    for(unsigned i=0;i<4;++i)set(0x367174+4*i-delta,0x101b0010);
    for (unsigned start : {0x3673c8, 0x367420, 0x367450, 0x375b48}) {
        unsigned count = start == 0x367450 ? 2 : start == 0x375b48 ? 7 : 4;
        for (unsigned i = 0; i < count; ++i)
            set(start + 4 * i - delta, 0x101b0010);
    }
    for (unsigned i = 0; i < 6; ++i) {
        set(0x3673e8 + 8 * i - delta, i == 4 ? 0x80000000u : i == 5 ? 0x7fffffffu : 40 + i);
        set(0x3673ec + 8 * i - delta, 0x101b0010);
    }
    for (unsigned i = 0; i < 4; ++i)
        set(0x36743c + 4 * i - delta, 0x101b0010);
    for (unsigned i = 0; i < 3; ++i)
        set(0x375b8c + 4 * i - delta, 0x101b0010);
    for (unsigned start : {0x367114, 0x3674ec})
        for (unsigned i = 0; i < 2; ++i)
            set(start + 4 * i - delta, 0x101b0010);
    for (unsigned i = 0; i < 7; ++i)
        set(0x255700 + 8 * i - delta, 0x101b0010);
    for (unsigned rva : {0x254564, 0x254574, 0x255768, 0x255774})
        bytes[rva - delta] = 'A';
    for(unsigned rva:{0x254d30,0x254d3c,0x256234,0x256238})bytes[rva-delta]='A';
    for(unsigned i=0;i<5;++i){
        set(0x367614+12*i-delta,0x101b0010);
        set(0x367618+12*i-delta,8*i);
        bytes[0x3671dc+i-delta]=i<2 || i==4;
    }
    // The synthetic PE supplies bounded analogues for all font pointers.
    std::memcpy(bytes.data()+0x1b00c0-delta,"/data/test.ttf",15);
    for(size_t i=0;i<4;++i) set(0x2aee8c+4*i-delta,0x101b00c0);
    for(size_t i=0;i<20;++i){
        const auto row=0x1ab028+20*i-delta;
        set(row,uint32_t(i));set(row+4,0x101b0010);set(row+8,16);set(row+16,UINT32_MAX);
    }
    set(0x2ad07c-delta,0x101b0010);
    for(size_t i=0;i<55;++i)set(0x246fbc+16*i-delta,0x101b0010);
    for(size_t i=0;i<86;++i)set(0x1ae91c+36*i-delta,0x101b0010);
    for (unsigned index = 0; index < 22; ++index) {
        const auto offset = 0x284fd0+index*24-delta;
        set(offset,index);
        for (size_t i = 1; i <= 3; ++i) set(offset+4*i,0x101b0010);
    }
    for(size_t i=0;i<83;++i)set(0x27c3b8+36*i-delta,0x101b0010);
    for(size_t i=0;i<83;++i)set(0x27c3bc+36*i-delta,0x101b0010);
    for(size_t i=0;i<112;++i)set(0x1b06e4+28*i-delta,0x101b0010);
    for(size_t i=0;i<178;++i)set(0x24cf44+8*i-delta,0x101b0010);
    auto tables = OriginalGameTables::read(bytes);
    CHECK(tables.areaLabels[54] == "a");
    set(0x246fbc+54*16-delta,0);
    rejects([&] { OriginalGameTables::read(bytes); });
    set(0x246fbc+54*16-delta,0x101b0010);
    CHECK(tables.test.menus[0].size()==18 && tables.test.menus[1].size()==16 && tables.test.help[1]=="a");
    set(0x3672d8-delta+12*16,0);
    rejects([&] { OriginalGameTables::read(bytes); });
    set(0x3672d8-delta+12*16,uint32_t(-8));
    set(0x367174-delta,UINT32_MAX);
    rejects([&] { OriginalGameTables::read(bytes); });
    set(0x367174-delta,0x101b0010);
    set(0x3673e8 - delta, 43);
    rejects([&] { OriginalGameTables::read(bytes); });
    set(0x3673e8 - delta, 40);
    set(0x3703e0 - delta, 5);
    rejects([&] { OriginalGameTables::read(bytes); });
    set(0x3703e0 - delta, 0);
    bytes[0x367418 - delta] = 2;
    rejects([&] { OriginalGameTables::read(bytes); });
    bytes[0x367418 - delta] = 0;
    CHECK(tables.controls.mainMenuEnabled==19 && tables.controls.buttons[4].x==572);
    set(0x367614-delta,0);
    rejects([&] { OriginalGameTables::read(bytes); });
    set(0x367614-delta,0x101b0010);
    set(0x367618-delta,INT32_MAX);
    rejects([&] { OriginalGameTables::read(bytes); });
    set(0x367618-delta,0);
    CHECK(tables.processes.rows.size()==74 && tables.processes.valid());
    CHECK(tables.bootText.title=="A demo" && tables.bootText.separator==":" && tables.bootText.captions[6]=="a");
    CHECK(tables.bootText.usb.number=="A0000" && tables.bootText.usb.sprite=="tile" && tables.bootText.usb.offsets[0][1]==6);
    set(0x272d90-delta,0x101b0010);
    rejects([&] { OriginalGameTables::read(bytes); });
    set(0x272d90-delta,0x101b0080);
    set(0x27312c-delta,65536);
    rejects([&] { OriginalGameTables::read(bytes); });
    set(0x27312c-delta,6);
    set(0x3764bc-delta,UINT32_MAX);
    rejects([&] { OriginalGameTables::read(bytes); });
    set(0x3764bc-delta,0x101b0010);
    bytes[0x26fa7c-delta+3]='%';
    rejects([&] { OriginalGameTables::read(bytes); });
    bytes[0x26fa7c-delta+3]='d';
    set(0x36c438-delta+74*12,0);
    rejects([&] { OriginalGameTables::read(bytes); });
    set(0x36c438-delta+74*12,OriginalProcessTable::end);
    CHECK(tables.fonts.phrases.size()==267 && tables.fonts.initial==u"a");
    set(0x2aee8c-delta,0x101b0010);
    rejects([&] { OriginalGameTables::read(bytes); });
    set(0x2aee8c-delta,0x101b00c0);
    CHECK(tables.wordRemovals.back().size() == 2);
    set(0x373868 - delta, 0x101b0010);
    rejects([&] { OriginalGameTables::read(bytes); });
    set(0x373868 - delta, 0x101b0040);
    CHECK(tables.sounds.names.size() == 234 && tables.sounds.large[189] == 1);
    set(0x1907fc - delta, UINT32_MAX);
    rejects([&] { OriginalGameTables::read(bytes); });
    set(0x1907fc - delta, 0x101b0010);
    CHECK(tables.residents.size() == 103 && tables.residents.back().group == 2);
    set(0x3647f0 - delta, UINT32_MAX);
    rejects([&] { OriginalGameTables::read(bytes); });
    set(0x3647f0 - delta, 0x101b0010);
    bytes[0x1b0010 - delta] = '/';
    rejects([&] { OriginalGameTables::read(bytes); });
    bytes[0x1b0010 - delta] = 'a';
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
void musicFolders(const char *path = nullptr,bool restore = false) {
    auto tables = inputs();
    if (path) {
        const auto original = OriginalGameTables::read(readFile(path));
        tables.catalog = original.catalog;
        tables.selectionLimits = original.selectionLimits;
    } else {
        for (auto &tier : tables.selectionLimits) tier = {9,10,15};
        for (unsigned i = 0; i < 945; ++i) {
            auto &song = tables.catalog[i];
            song.id = i;
            song.category = 1;
            song.groups = uint8_t(1u<<(i%7));
            song.levels = {1,4,10,15};
            song.series = i%6;
        }
    }
    tables.itemCounts[0] = tables.itemCounts[13] = 945;
    auto services = offline();
    std::vector<uint8_t *> blocks;
    Data data([&](size_t n) {
        auto block = alloc(n);
        blocks.push_back(block.get());
        return block;
    });
    auto clock = [] { return uint64_t(1483228800000ull); };
    data.construct(tables,0,clock);
    data.initialize(tables,clock,[] { return std::nullopt; },{},&services);
    auto rng = OriginalRandom::seeded(41);
    data.finish(tables,rng);
    auto get = [&](Kind kind) { return blocks.at(data.owner(kind)); };
    auto store = [](uint8_t *p,uint32_t v) { std::memcpy(p,&v,4); };
    auto load = [](const uint8_t *p) { uint32_t v; std::memcpy(&v,p,4); return v; };
    auto *records = get(Kind::musicRecord), *music = get(Kind::musicInfo);
    auto *cabinet = get(Kind::cabinet), *config = get(Kind::playerConfig);
    store(cabinet+20,2);
    store(cabinet+4,0);
    for (unsigned i = 0; i < 30; ++i) {
        uint16_t id = uint16_t((i*31)%945);
        std::memcpy(get(Kind::myList)+6+i*2,&id,2);
    }
#ifdef _WIN32
    if (path) _setmode(_fileno(stdout),_O_BINARY);
#endif
    struct Case { unsigned mode, sort, category, song, difficulty, plays, stage, favorites; };
    std::vector<Case> cases;
    if (!restore) {
        for (unsigned mode = 0; mode < 4; ++mode) cases.push_back({mode,7,34,0,0,2,0,30});
    } else if (path) {
        Case c{};
        while (std::cin >> c.mode >> c.sort >> c.category >> c.song >> c.difficulty
                        >> c.plays >> c.stage >> c.favorites) cases.push_back(c);
    } else {
        for (unsigned sort = 0; sort < 8; ++sort) cases.push_back({1,sort,35,44,1,2,1,30});
        cases.push_back({0,0,36,44,1,1,0,1});
        cases.push_back({1,4,14,44,1,3,0,10});
    }
    for (const auto &trial : cases) {
        const unsigned mode = trial.mode;
        store(config+80,mode);
        store(config+96,trial.sort);
        store(config+100,trial.category);
        store(config+72,trial.song);
        store(config+76,trial.difficulty);
        store(get(Kind::account)+32,trial.plays);
        store(get(Kind::stageResult)+0x29bc,trial.stage);
        if (restore) {
            std::memset(get(Kind::myList)+6,0xff,60);
            CHECK(trial.favorites <= 30);
            for (unsigned i = 0; i < trial.favorites; ++i) {
                const auto id = uint16_t(i ? i*31 : trial.song);
                std::memcpy(get(Kind::myList)+6+2*i,&id,2);
            }
        }
        data.beginBattle(tables,false);
        for (unsigned i = 0; i < 945; ++i) {
            store(music+0x1baf84+4*i,(i*17)%53);
            auto *rule = music+0x1ebe18+144*i;
            store(rule+24,5);
            for (unsigned j = 0; j < 4; ++j) {
                const auto k = i+945*j;
                store(rule+28+4*j,(i+j)%11 == 0 ? 3u : UINT32_MAX);
                auto *r = records+4+148*k;
                store(r+140,mode == 3 ? 0 : (k+j)%3);
                for (unsigned side = 0; side < 2; ++side) {
                    const auto seed = k+13*side;
                    store(r+(side ? 52 : 8),seed%15);
                    store(r+(side ? 56 : 12),seed%5);
                    store(r+(side ? 64 : 20),(seed*711)%10001);
                    store(r+(side ? 68 : 24),(seed*23)%13000);
                    store(r+(side ? 72 : 32),seed%7 ? seed%31 : UINT32_MAX);
                    store(r+(side ? 76 : 36),seed%4);
                }
                store(r+128,k%6);
                if (restore) store(r+144,(k*23+7)%119);
            }
        }
        data.prepareMusicSelect();
        data.finishMusicSelect(tables,true);
        std::vector<uint8_t> c(0x2f3f4), f(0x99c24);
        store(f.data()+12,7);
        store(f.data()+36,mode);
        store(f.data()+629728,328);
        store(f.data()+629720,3);
        store(f.data()+629716,5);
        store(f.data()+629724,768);
        store(f.data()+629748,0x3f800000);
        for (unsigned i = 0; i < 3780; ++i) store(f.data()+477792+i*4,9072+124*i);
        data.buildMusicFolder(tables,clock,{c.data(),c.size()},{f.data(),f.size()});
        CHECK(load(c.data()+192800) == 43);
        const auto count = load(f.data()+28);
        CHECK((count == 0) == (mode == 3));
        CHECK(count == load(c.data()+192804+16*34+12));
        CHECK(load(f.data()+7684) == (count+2)/3);
        for (unsigned i = 0; i < count; ++i) {
            const auto offset = load(f.data()+477792+i*4);
            CHECK(offset == load(f.data()+492912+i*4));
            CHECK(load(f.data()+offset+32) == i);
        }
        if (restore) {
            auto selected = data.restoreMusicFolder(tables,clock,{c.data(),c.size()},{f.data(),f.size()});
            CHECK(selected.sort == trial.sort && selected.song == trial.song && selected.difficulty == trial.difficulty);
            CHECK(selected.columns == load(f.data()+7684) && selected.index == int32_t(load(f.data()+32)));
            CHECK(selected.category == load(f.data()+629712));
            CHECK(!std::memcmp(&selected.scroll,f.data()+40,4));
            CHECK(selected.extent >= 0 && selected.scroll >= 0 && selected.scroll <= selected.extent);
            if ((trial.plays < 2 && !trial.stage) || !load(c.data()+192804+16*trial.category+12))
                CHECK(selected.category == 34);
            if (!path) {
                rejects([&] { data.restoreMusicFolder(tables,clock,{c.data(),c.size()},{f.data(),f.size()-1}); });
                CHECK(selected.columns > 0);
            }
        }
        if (path) {
            std::cout.write(reinterpret_cast<const char *>(c.data()),c.size());
            std::cout.write(reinterpret_cast<const char *>(f.data()),f.size());
        }
    }
}
void stageAwards(const char *path,bool packages = false,bool skill = false,bool characterTest = false,bool scoreTest = false) {
    const auto tables = OriginalGameTables::read(readFile(path));
    auto services = offline();
    std::vector<uint8_t *> blocks;
    Data data([&](size_t n) {
        auto block = alloc(n);
        blocks.push_back(block.get());
        return block;
    });
    auto clock = [] { return uint64_t(1672531200000ull); };
    data.construct(tables,0,clock);
    data.initialize(tables,clock,[] { return std::nullopt; },{},&services);
    auto rng = OriginalRandom::seeded(41);
    data.finish(tables,rng);
    data.beginBattle(tables,false);
    auto get = [&](Kind kind) { return blocks.at(data.owner(kind)); };
    auto put = [](uint8_t *p,uint32_t v) { std::memcpy(p,&v,4); };
    auto item = [&](unsigned group) {
        return blocks.at(data.block(data.owner(Kind::item)).links.at(group).target);
    };
    auto *records = get(Kind::musicRecord), *stages = get(Kind::stageResult);
    auto *music = get(Kind::musicInfo), *cards = get(Kind::charaCard);
    if (scoreTest) {
        put(stages+10684,0);
        auto *row = stages+4;
        auto *rule = music+0x1ebe18+144*42;
        auto *chart = music+0x1bbe48+52*(4*42);
        unsigned side,grade,color,tint,serial;
        while (std::cin >> side >> grade >> color >> tint >> serial) {
            CHECK(side <= 1 && color <= 1 && grade <= 10000);
            std::memset(row,0,1780);
            put(row+8,42);
            put(row+20,color);
            put(row+872+320*side,tint);
            put(row+1140,737);
            auto *p = row+1460+84*side;
            put(p,210);
            put(p+4,7);
            put(p+8,900+serial);
            put(p+16,serial%12);
            for (unsigned i = 0; i < 5; ++i) put(p+20+4*i,serial+i);
            put(p+44,80+serial);
            put(p+48,grade);
            put(p+68,serial%3);
            put(row+1536,31);
            put(row+1540,29);
            put(row+1656,12);
            put(row+1660,14);
            put(records+4+148*42+144,123);
            put(get(Kind::playerInfo)+292,3184);
            put(rule+44,0);
            put(rule+76,0);
            for (unsigned i = 0; i < 2; ++i) {
                put(chart+4*i,210+2*i);
                put(chart+8+4*i,10+i);
            }
            const auto panel = data.resultPlayer(tables,side,true);
            std::cout << panel.grade << ' ' << panel.index << ' ' << panel.color << ' ' << panel.opponent;
            for (float v : panel.tint) {
                uint32_t bits;
                std::memcpy(&bits,&v,4);
                std::cout << ' ' << bits;
            }
            for (auto goal : panel.goals) std::cout << ' ' << goal;
            std::cout << '\n';
        }
        return;
    }
    if (characterTest) {
#ifdef _WIN32
        _setmode(_fileno(stdout),_O_BINARY);
#endif
        unsigned id,level,xp,score,diff,layout;
        put(stages+10684,0);
        put(stages+4+288,UINT32_MAX);
        while (std::cin >> id >> level >> xp >> score >> diff >> layout) {
            std::array<uint8_t,400> scene{};
            put(stages+4+840,id);
            put(stages+4+1468,score);
            put(stages+4+12,diff);
            for (unsigned i = 0; i < 86; ++i) {
                auto *p = cards+4+16*i;
                std::memset(p,0,16);
                put(p,layout == 2 ? 55 : UINT32_MAX);
                if ((layout == 1 && i == 85) || (layout == 3 && (i == 4 || i == 55))) {
                    put(p,id);
                    put(p+4,level);
                    put(p+8,xp+i);
                    put(p+12,0x12345600);
                }
            }
            data.prepareResultSkill(tables,{scene.data(),scene.size()});
            std::cout.write(reinterpret_cast<const char *>(cards+4),86*16);
            std::cout.put(char(scene[393]));
        }
        return;
    }
    if (skill) {
#ifdef _WIN32
        _setmode(_fileno(stdout),_O_BINARY);
#endif
        std::array<uint8_t,400> scene{};
        put(stages+10684,0);
        put(stages+4+840,31);
        put(stages+4+288,UINT32_MAX);
        put(stages+4+1512,2);
        for (unsigned n : {0,1,24,48,120}) {
            std::memset(records,0,0x88bac);
            for (unsigned i = 0; i < 945; ++i) {
                auto *rule = music+0x1ebe18+144*tables.catalog[i].id;
                put(rule+24,2);
                for (unsigned j = 0; j < 4; ++j) {
                    put(rule+140,i%3 == 0 ? UINT32_MAX : i%3 == 1);
                    put(rule+28+4*j,1+j);
                    put(rule+44+4*j,210+100*j);
                    put(rule+76+4*j,10);
                    put(rule+60+4*j,0);
                    put(music+0x1bbe48+52*(4*tables.catalog[i].id+j)+16,0);
                    if (i >= n/2 && !(i >= 856 && i < 856+(n+1)/2)) continue;
                    auto *r = records+4+148*(i+945*j);
                    put(r,i);
                    put(r+4,j);
                    put(r+8,1);
                    put(r+12,3);
                    put(r+24,300+i%11);
                    put(r+28,100+i%15);
                    put(r+140,2);
                }
            }
            auto *player = get(Kind::playerInfo);
            for (unsigned j = 0; j < 5; ++j) put(player+228+4*j,11+j);
            const auto sum = data.prepareResultSkill(tables,{scene.data(),scene.size()});
            CHECK(scene[360] == 2 && scene[372] == 31 && scene[388] && !scene[389]);
            std::cout.write(reinterpret_cast<const char *>(records),0x88bac);
            std::cout.write(reinterpret_cast<const char *>(&sum),4);
            for (unsigned offset : {116,124,128,132,136,292,300})
                std::cout.write(reinterpret_cast<const char *>(player+offset),4);
        }
        return;
    }
    if (packages) {
        unsigned type,phase,fail;
        put(stages+10684,0);
        while (std::cin >> type >> phase >> fail) {
            put(stages+4,type);
            put(get(Kind::phase)+52,phase);
            unsigned calls = 0;
            data.loadStageResultPackages([&](unsigned id) {
                std::cout << id << ' ';
                return ++calls != fail;
            });
            std::cout << '\n';
        }
        return;
    }
    unsigned song,diff,type,round,phase,prior,clear,hits,available,character,uses,played;
    while (std::cin >> song >> diff >> type >> round >> phase >> prior >> clear >> hits >>
           available >> character >> uses >> played) {
        CHECK(song < 945 && diff < 4 && type < 2);
        for (unsigned group : {0,6,9,10,11,12}) {
            auto *p = item(group);
            for (unsigned i = 0; i < tables.itemCounts[group]; ++i)
                std::memset(p+24*i+8,0,16);
        }
        std::memset(records+4,0,148*945*4);
        for (unsigned i = 0; i < 945 && played; ++i) {
            if (!(tables.catalog[i].groups&64)) continue;
            for (unsigned j : {0,1}) put(records+16+148*(i+945*j),3);
            --played;
        }
        CHECK(!played);
        const auto index = unsigned(prior < 945);
        put(stages+10684,index);
        put(stages+12,prior);
        auto *row = stages+4+1780*index;
        std::memset(row,0,1752);
        put(row,type);
        put(row+4,round);
        put(row+8,song);
        put(row+12,diff);
        put(row+16,diff);
        put(row+840,character);
        put(row+1516,clear);
        put(row+1536,90);
        put(row+1540,hits);
        put(get(Kind::phase)+20,phase);
        put(cards+4,character);
        put(cards+8,uses);
        put(records+144+148*(song+945*diff),available ? 2 : 0);
        const auto id = tables.catalog[song].id;
        CHECK(id < 945);
        auto *rule = music+0x1ebe18+144*id;
        put(rule+24,1);
        put(rule+28+4*diff,2);
        put(rule+44+4*diff,100);
        put(rule+76+4*diff,10);
        data.collectStageUnlocks(tables,clock);
        const auto &batch = data.battle().awards[index];
        const auto notices = data.resultAwards(tables);
        std::vector<std::pair<unsigned,unsigned>> unique;
        for (const auto &award : batch) {
            const auto key = std::make_pair(award.group,award.id);
            if (std::find(unique.begin(),unique.end(),key) == unique.end()) unique.push_back(key);
        }
        CHECK(notices.size() == unique.size());
        for (size_t i = 0; i < notices.size(); ++i) {
            CHECK(notices[i].group == unique[i].first && notices[i].id == unique[i].second);
            CHECK(!notices[i].flags);
        }
        CHECK(tables.itemCounts[3] >= 6);
        for (unsigned grade : {0,11,12,23,24,35,36,47,48,59,60,63}) {
            put(get(Kind::playerInfo)+24,grade);
            for (unsigned j = 1; j <= 5; ++j) {
                auto *p = item(3)+24*j;
                put(p+12,0);
                p[20] = 0;
                p[21] = j == 3;
            }
            data.resultGradeItems(tables,clock);
            for (unsigned j = 1; j <= 5; ++j) {
                const auto *p = item(3)+24*j;
                const bool eligible = j != 3 && j <= (grade < 60 ? grade/12+1 : 1);
                CHECK(p[12] == (eligible ? 2 : 0) && p[20] == eligible);
            }
        }
        std::cout << data.chartState(song,diff) << ' ' << batch.size();
        for (const auto &award : batch) {
            CHECK(award.id < tables.itemCounts[award.group]);
            const auto *slot = item(award.group)+24*award.id;
            if (award.group) CHECK(slot[12] == 2 && slot[20]);
            std::cout << ' ' << award.group << ' ' << award.id << ' ' << award.parameter;
        }
        std::cout << '\n';
    }
}
void battleData(const char *path = nullptr,bool dumpChoice = false,bool dumpStages = false,
                bool dumpInputs = false,bool dumpResults = false,bool dumpRecords = false,
                bool dumpCounters = false) {
    auto tables = inputs();
    tables.itemCounts[0] = tables.itemCounts[13] = 945;
    tables.itemCounts[6] = 86;
    tables.itemCounts[7] = 112;
    tables.modeTitleCount = 16;
    for (auto &tier : tables.selectionLimits) tier = {9,10,15};
    for (unsigned i = 0; i < tables.selectionRules.size(); ++i)
        tables.selectionRules[i] = {int(i%12+1),i%3};
    auto services = offline();
    std::vector<uint8_t *> blocks;
    Data data([&](size_t n) {
        auto block = alloc(n);
        blocks.push_back(block.get());
        return block;
    });
    auto clock = [] { return uint64_t(1672531200000ull); };
    rejects([&] { data.beginBattle(tables,false); });
    data.construct(tables,0,clock);
    data.initialize(tables,clock,[] { return std::nullopt; },{},&services);
    auto rng = OriginalRandom::seeded(41);
    data.finish(tables,rng);
    auto get = [&](Kind kind) { return blocks.at(data.owner(kind)); };
    auto store = [](uint8_t *p,uint32_t v) { std::memcpy(p,&v,4); };
    auto *account = get(Kind::account), *config = get(Kind::playerConfig);
    auto *records = get(Kind::musicRecord), *stages = get(Kind::stageResult);
    auto *music = get(Kind::musicInfo), *cabinet = get(Kind::cabinet);
    auto *common = get(Kind::common);
    auto *profile = get(Kind::playerInfo);
    auto *phase = get(Kind::phase);
    auto output = [&](const auto &bytes) {
        if (!path) return;
        constexpr char hex[] = "0123456789abcdef";
        for (const auto v : bytes) std::cout << hex[v>>4] << hex[v&15];
        std::cout << '\n';
    };
    CHECK(!data.battle().active);
    rejects([&] { data.prepareMusicSelect(); });
    store(account+32,5);
    store(account+8,0x11223344);
    data.collectModeUnlocks(tables,clock);
    CHECK(data.modeTitleLimit() == 8);
    if (path) tables = OriginalGameTables::read(readFile(path));
    if (dumpCounters) {
#ifdef _WIN32
        _setmode(_fileno(stdout),_O_BINARY);
#endif
        data.beginBattle(tables,false);
        store(stages+10684,0);
        auto *row = stages+4;
        auto send = [](const void *p,size_t length) {
            std::cout.write(static_cast<const char *>(p),std::streamsize(length));
        };
        for (unsigned i = 0; i < 224; ++i) {
            std::memset(row,0,1780);
            constexpr uint32_t cuts[] = {0,5500,6500,8000,9000,9500,9800};
            const unsigned song = i%3 == 0 ? 42 : 860, diff = (i/2)%4;
            const auto level = (i/4)%2 ? 13u : 12u;
            const auto now = 1479938400u-32400u+uint32_t(int(i%6)-1)*2592000u;
            store(row,i%2);
            store(row+8,song);
            store(row+12,diff);
            store(row+16,diff);
            store(row+1016,i%3);
            store(row+1028,(i/4)%3);
            store(row+1076,(i/5)%5);
            store(row+1508,cuts[i%7]);
            store(row+1512,(i/2)%3);
            store(music+0x1ebe18+144*song+28+4*diff,level);
            OriginalStageController stage;
            stage.song = song;
            stage.difficulty = diff;
            auto &actor = stage.players[0];
            actor.totalEvents = 10;
            actor.counts = {9,1,0,0,0};
            if (i%4 < 2) actor.counts = {10,0,0,0,0};
            actor.totalJustReflec = 2;
            actor.usedJustReflec = int(i%3);
            actor.fullCombo = (i%8) != 1;
            const auto &counters = data.updateGuestStageCounters(tables,stage,[now] { return uint64_t(now)*1000; });
            send(row,1780);
            send(&level,4);
            send(&now,4);
            send(counters.data(),4*counters.size());
        }
        return;
    }
    if (dumpRecords) {
#ifdef _WIN32
        _setmode(_fileno(stdout),_O_BINARY);
#endif
        data.beginBattle(tables,false);
        store(stages+10684,0);
        auto *row = stages+4;
        std::memset(row,0,1780);
        store(row+8,42);
        store(row+12,1);
        store(row+16,1);
        std::memcpy(row+892,"GUEST",6);
        const auto group = 4*42+1;
        const auto base = 4+1044*group;
        auto *board = get(Kind::shopScores)+base;
        auto *record = records+4+148*(42+945);
        store(record+56,3);
        store(record+64,8100);
        store(record+68,7000);
        store(record+72,20);
        auto send = [](const auto *p,size_t n) {
            std::cout.write(reinterpret_cast<const char *>(p),std::streamsize(n));
        };
        send(record,148);
        OriginalStageController stage;
        stage.song = 42;
        stage.difficulty = 1;
        auto &player = stage.players[0];
        player.totalEvents = 144;
        player.extraEvents = 44;
        for (unsigned i = 0; i < 128; ++i) {
            const auto side = i%2;
            store(row+20,side);
            store(row+52,100+i/6);
            store(row+820,i%31);
            store(row+840,i%86);
            store(row+1468,((i*7)%83)*100);
            store(row+1496,43-i%44);
            store(row+1504,i%97);
            store(row+1508,5000+(271*i)%5001);
            store(row+1516,i%5);
            store(row+1520,1u<<(i%5));
            store(row+1536+4*side,i%101);
            send(row,1780);
            data.updateStageRecord(stage,[i] { return uint64_t(1000000+1000*i); });
            send(record,148);
            send(board,960);
            const auto &links = data.block(data.owner(Kind::shopScores)).links;
            const auto count = field(data,Kind::shopScores,base+1040);
            CHECK(count == std::min(20u,i+1));
            send(&count,4);
            for (unsigned j = 0; j < count; ++j) {
                const auto offset = links.at(1+20*group+j).offset-base;
                send(&offset,4);
            }
        }
        return;
    }
    if (dumpResults) {
#ifdef _WIN32
        _setmode(_fileno(stdout),_O_BINARY);
#endif
        data.beginBattle(tables,false);
        account[24] = 0;
        store(stages+10684,0);
        auto *row = stages+4;
        auto send = [](const void *bytes,size_t n) {
            std::cout.write(static_cast<const char *>(bytes),std::streamsize(n));
        };
        tables.unlockSongs.resize(945);
        tables.unlockSongs[42].audioSuffix.fill(' ');
        for (unsigned trial = 0; trial < 256; ++trial) {
            const unsigned side = trial%2, diff = (trial/2)%4;
            std::memset(row,0,1780);
            store(row+4,(trial/3)%5);
            store(row+8,42);
            store(row+12,diff);
            store(row+16,diff);
            store(row+20,side);
            store(row+1076,trial%5);
            store(music+0x1ebe18+144*42+44+4*diff,6);
            auto header = data.stageRequest(tables,clock).recording;
            Bytes entries(24);
            for (unsigned i = 0; i < 6; ++i) store(entries.data()+4*i,0x06007fff);
            OriginalProcesses::PostCaution::StageRecording recording{
                {header.data(),header.size()},{entries.data(),entries.size()}};
            for (int i = 0; i < 7; ++i)
                recording.append(int16_t(40+i/2),int8_t(i%2),int((trial+i)%5),i%2 ? 4 : 3);
            recording.markJust(40);
            CHECK(header[68] == 6 && header[70] == 6 && !header[71]);
            OriginalStageController stage;
            stage.song = 42;
            stage.difficulty = diff;
            for (unsigned i = 0; i < 2; ++i) {
                auto &p = stage.players[i];
                p.totalEvents = 100;
                p.extraEvents = 10;
                p.totalJustReflec = 2;
                p.usedJustReflec = int((trial+i)%4);
                p.streak = int(trial+500*i);
                p.maxCombo = trial%9 == 3 ? 12000 : 70;
                p.retired = trial%11 == i;
                p.fullCombo = trial%4 == i;
                const unsigned hits = trial%4 == i ? 90 : (trial*7+13*i)%90;
                p.counts = {int(hits),0,0,10,90-int(hits)};
                p.overrideRate = trial%13 == i;
                p.overriddenRate = .75f;
                stage.battle.parameters[i] = int(11+trial+i);
                stage.battle.score[i] = int(trial%3 == 0 ? 777 : (trial*(i+4)*97)%12000)-5;
            }
            for (unsigned i = 0; i < 5; ++i)
                stage.battle.gauge[i] = float(int((trial+i)%7)-3)*.75f;
            send(row,1780);
            send(header.data(),header.size());
            data.writeStageResult(stage,{0,3},recording,clock);
            send(row,1780);
            send(header.data(),header.size());
            send(entries.data(),entries.size());
        }
        return;
    }
    if (dumpInputs) {
        // Exercise the stage service with real mounted sheets, varying only
        // synthetic RAM records. Keep both sides and all file names in the pipe.
        const auto root = std::filesystem::path(path).parent_path().parent_path();
        data.beginBattle(tables,false);
        auto *row = stages+4;
        store(stages+10684,0);
        unsigned song,diff,side,serial = 0;
        while (std::cin >> song >> diff >> side) {
            CHECK(song < 945 && diff < 4 && side < 2);
            const auto id = tables.catalog[song].id;
            CHECK(id < 945);
            const unsigned timing = (serial/2+side)%3;
            store(row+4,1);
            store(row+8,song);
            store(row+12,diff);
            store(row+16,diff);
            store(row+20,side);
            store(row+24,serial+1);
            store(row+40,timing);
            store(row+1060,serial%21);
            store(row+1652,serial%91);
            config[224] = (serial/3)%2;
            for (unsigned i = 0; i < 2; ++i) {
                store(row+856+i*320,(serial+i)%16);
                row[860+i*320] = uint8_t(i);
            }
            const unsigned offsets[] = {44,76,60};
            for (unsigned j = 0; j < 3; ++j) {
                const unsigned value = 100+serial%93+20*j;
                const unsigned choice = (serial+j)%3;
                store(music+0x1ebe18+144*id+offsets[j]+4*diff,
                      choice == 0 ? value : choice == 1 ? 0 : UINT32_MAX);
                for (unsigned i = 0; i < 2; ++i)
                    store(music+0x1bbe48+52*(4*id+diff)+8*j+4*i,value+10+i);
            }
            const auto request = data.stageRequest(tables,clock);
            CHECK(request.stamp == serial+1 && request.side == side && request.song == song &&
                  request.difficulty == diff && request.scoreOption == timing);
            auto chart = Chart::parse(readFile((root/request.chartPath.substr(1)).string()));
            // Include special charts in the actor probe, independent of
            // whether a mode admits unequal event counts at stage load.
            auto sheet = MusicSheet::load(std::move(chart),{int(side),int(diff),request.stamp,true});
            auto stage = data.startBattleController(tables,sheet,rng);
            stage->setupStage(77);
            CHECK(stage->stageStamp == request.stamp && stage->goodOff == request.goodOff);
            const auto field = request.geometry();
            std::cout << request.chartPath << ' ' << request.audioPath << ' ' << request.timing
                      << ' ' << field.bottomOffset << ' ' << field.topOffset << ' ' << field.laneOffset;
            for (const auto &p : stage->players)
                std::cout << ' ' << p.streak << ' ' << p.initialStreak << ' ' << p.side
                          << ' ' << p.chartSide << ' ' << p.totalEvents << ' ' << p.extraEvents
                          << ' ' << p.totalJustReflec;
            for (auto w : stage->normalWindow) std::cout << ' ' << w;
            for (auto w : stage->alternateWindow) std::cout << ' ' << w;
            std::cout << ' ' << unsigned(stage->goodOff) << '\n';
            ++serial;
        }
        return;
    }
    if (dumpStages) {
        // Synthetic current-session owners only. The instruction oracle
        // receives the live input spans and compares memory in the pipe.
#ifdef _WIN32
        _setmode(_fileno(stdout),_O_BINARY);
#endif
        auto send = [](const void *bytes,size_t n) {
            std::cout.write(static_cast<const char *>(bytes),std::streamsize(n));
        };
        for (unsigned i = 0; i < 5; ++i) {
            store(profile+228+i*4,35+i);
            store(profile+248+i*4,i == 2 ? 0 : 6-i);
        }
        std::memcpy(profile+4,"TEST",5);
        std::memcpy(cabinet+252,"TEST SHOP",10);
        for (unsigned i = 9; i <= 12; ++i) {
            auto *gear = blocks.at(data.block(data.owner(Kind::item)).links.at(i).target);
            store(gear+24+12,i&1 ? 2 : 1);
            gear[24+21] = i == 10;
            tables.itemCounts[i] = 2;
            send(gear,48);
        }
        unsigned serial,grade,song,diff,stage,mode,primary,other,score0,score1,seed;
        while (std::cin >> serial >> grade >> song >> diff >> stage >> mode >> primary >> other >> score0 >> score1 >> seed) {
            CHECK(song < 945 && diff < 4 && mode < 4);
            const auto side = (serial/2)%2;
            store(profile+24,grade);
            store(stages+10684,stage);
            store(cabinet+20,1+serial%4);
            store(cabinet+24,1+(serial/4)%3);
            store(config+8,serial%100);
            store(config+12,serial%115);
            store(config+16,(serial*7)%115);
            store(config+80,mode);
            for (unsigned i = 0; i < 92; ++i) config[136+i] = uint8_t(i*11+serial);
            data.beginBattle(tables,serial%2);
            data.prepareMusicSelect();
            data.confirmMusic(song,diff,1+serial%6);
            auto *record = records+4+148*(song+945*diff);
            for (unsigned i = 0; i < 148; ++i) record[i] = uint8_t(i*7+serial);
            store(record+8,3);
            store(record+52,4);
            store(record+12,primary);
            store(record+56,other);
            store(record+20,score0);
            store(record+64,score1);
            store(record+24,813);
            store(record+68,serial%2 ? 799 : 1345);
            store(record+32,serial%3 ? 12 : UINT32_MAX);
            store(record+72,serial%5 ? 4 : UINT32_MAX);
            store(record+100,UINT32_MAX-serial);
            const auto previous = stage ? stage-1 : 0;
            if (stage) store(stages+4+1780*(previous < 6 ? previous : 0)+1500,serial+100);
            auto *row = stages+4+1780*(stage < 6 ? stage : 0);
            std::memset(row,0,1780);
            store(row+1776,stage < 6 ? stage : 0);
            OriginalProcesses::PostCaution::StageChoice choice{song,diff,
                serial%2 ? 2u : UINT32_MAX,serial%2 ? serial+25 : UINT32_MAX,{}};
            for (unsigned i = 0; i < choice.groups.size(); ++i)
                choice.groups[i] = uint8_t(((serial+1)*31+i*7)%11 < 6);
            rng = OriginalRandom::seeded(seed);
            send(account,168);
            send(profile,3892);
            send(config,232);
            send(cabinet,340);
            send(record,148);
            send(data.battle().setup.data(),280);
            send(choice.groups.data(),31);
            send(rng.words.data(),16);
            data.prepareBattleStage(tables,clock,rng,choice,side,13);
            send(row,1780);
            send(config,232);
            send(data.battle().setup.data(),280);
            send(rng.words.data(),16);
        }
        return;
    }
    if (dumpChoice) {
        store(cabinet+4,1);
        data.beginBattle(tables,false);
        for (unsigned i = 0; i < 945; ++i) {
            auto *rule = music+0x1ebe18+144*i;
            store(rule+24,i == 44 ? 1 : 5);
            for (unsigned j = 0; j < 4; ++j) {
                store(rule+28+4*j,UINT32_MAX);
                store(records+0x90+148*(i+945*j),0);
            }
        }
        store(music+0x1ebe34+144*44+8,2);
        store(records+0x90+148*(44+945*2),2);
        constexpr unsigned cases[][5] = {
            {44,2,44,0,0},{44,0,44,0,0},{946,3,44,0,0},
            {946,0,946,1,0},{946,4,946,0,0},{111,0,946,0,2}
        };
        for (const auto &row : cases) {
            store(config+72,row[0]);
            store(config+76,row[1]);
            store(common+8,row[2]);
            store(records+0x90+148*852,row[3]);
            store(records+0x90+148*111,row[4]);
            data.prepareMusicSelect();
            data.finishMusicSelect(tables,true);
            const auto selected = data.initialMusicChoice(tables);
            std::cout << selected.song << ' ' << selected.difficulty << ' ' << data.chartState(111,0) << '\n';
        }
        return;
    }
    for (unsigned i = 0; i < 220; ++i) config[8+i] = uint8_t(17*i+3);
    store(config+0x48,44);
    store(config+0x4c,2);
    store(cabinet+4,0);
    store(cabinet+20,2);
    store(cabinet+24,1);
    store(phase+52,1);
    for (unsigned variant = 0; variant < 3; ++variant) {
        const bool local = variant == 1;
        common[4] = variant == 2;
        account[23] = 0;
        account[24] = local;
        store(stages+0x29bc,variant);
        for (unsigned i = 0; i < 945; ++i) {
            auto *rule = music+0x1ebe18+144*i;
            store(rule+24,5);
            for (unsigned j = 0; j < 4; ++j) {
                store(rule+28+4*j,UINT32_MAX);
                store(records+0x90+148*(i+945*j),(i+j)%3);
            }
        }
        data.beginBattle(tables,local);
        const auto &state = data.battle();
        CHECK(state.active && !state.opponentCount && !state.round);
        CHECK(field(data,Kind::stageResult,0x29c0) == local);
        output(state.setup);
        for (unsigned i = 0; i < 945; ++i) {
            auto *rule = music+0x1ebe18+144*i;
            for (unsigned j = 0; j < 4; ++j) store(rule+28+4*j,(i+j)%7 ? UINT32_MAX : 3);
        }
        data.beforeBattleScene(tables,25);
        auto entry = data.enterMusicSelect(tables,[&] { return clock()+uint64_t(variant)*40*86400000; });
        CHECK(entry.firstTimer == !variant && entry.online != local && !entry.parameter);
        output(state.selectionFlags);
        CHECK(!data.prepareMusicSelect());
        output(state.setup);
        CHECK(data.finishMusicSelect(tables,true) == local);
        CHECK(!data.finishMusicSelect(tables,false));
        if (!path) {
            std::vector<uint8_t> catalog(0x2f3f4,0xab);
            rejects([&] { data.musicPanelRecords(catalog.data(),catalog.size()-1); });
            records[4+148*(42+945*3)+48] = 1;
            records[4+148*(944+945*3)+49] = 7;
            data.musicPanelRecords(catalog.data(),catalog.size());
            CHECK(catalog[162549+42*4+3] && catalog[162549+944*4+3]);
            CHECK(!catalog[162549+42*4] && !catalog[162549+3780]);
            CHECK(!catalog[48373*4]);
        }
        output(state.songs);
        if (path) for (const auto &row : state.charts) output(row);
        if (!path && variant == 2) {
            CHECK(data.chartState(44,0) == 0);
            CHECK(data.chartState(43,0) == 1);
        }
        CHECK(data.nextBattleScene(25) == 35 && data.nextBattleScene(35) == 37);
        CHECK(data.nextBattleScene(37) == 26);
    }
    common[4] = account[24] = 0;
    profile[0xd4] = 0;
    data.beginBattle(tables,false);
    if (!path) {
        auto setSelection = [&](unsigned song,unsigned diff) {
            store(config+72,song);
            store(config+76,diff);
            data.prepareMusicSelect();
        };
        store(cabinet+4,1);
        for (unsigned j = 0; j < 4; ++j)
            for (unsigned i = 0; i < 945; ++i)
                store(records+0x90+148*(i+945*j),0);
        store(music+0x1ebe18+144*44+24,5);
        store(music+0x1ebe18+144*44+28+8,2);
        store(records+0x90+148*(44+945*2),2);
        store(records+4+148*(44+945*2)+24,799);
        store(records+4+148*(44+945*2)+100,123);
        data.finishMusicSelect(tables,true);
        setSelection(44,0);
        auto choice = data.initialMusicChoice(tables);
        CHECK(choice.song == 44 && choice.difficulty == 2 && choice.score == 799 && choice.stamp == 123);
        store(common+8,44);
        setSelection(946,3);
        CHECK(data.initialMusicChoice(tables).song == 44);
        store(common+8,946);
        tables.catalog[852] = {852,1,{1,2,3,4},true};
        store(music+0x1ebe18+144*852+24,5);
        store(music+0x1ebe18+144*852+28,0);
        store(records+0x90+148*852,1);
        data.finishMusicSelect(tables,true);
        setSelection(946,0);
        CHECK(data.initialMusicChoice(tables).song == 852);
        store(records+0x90+148*852,0);
        store(music+0x1ebe18+144*111+24,5);
        store(music+0x1ebe18+144*111+28,UINT32_MAX);
        data.finishMusicSelect(tables,true);
        setSelection(946,4);
        choice = data.initialMusicChoice(tables);
        CHECK(choice.song == 111 && !choice.difficulty && data.chartState(111,0) == 1);
        store(records+0x90+148*111,2);
        data.initialMusicChoice(tables);
        CHECK(data.chartState(111,0) == 2);
        tables.unlockSongs.resize(945);
        tables.unlockSongs[44].jacket[0] = "fixture";
        tables.composerSongs.fill(44);
        tables.composerDifficulties.fill(2);
        for (auto phaseNumber : {18u,19u,21u,22u}) {
            store(phase+20,phaseNumber);
            CHECK(!data.musicMemory(tables,false).event);
            const auto state = data.musicMemory(tables,true);
            CHECK(state.enabled && state.event == (phaseNumber == 19 || phaseNumber == 21));
            if (state.event) CHECK(state.cards[20].jacket == "fixtures" && state.cards[20].difficulty == 2);
        }
        store(phase+20,0);
        data.setMusicLevelDisplay(false);
        CHECK(data.battle().setup[0x78] == 1);
        data.setMusicLevelDisplay(true);
        CHECK(!data.battle().setup[0x78]);
    }
    if (!path) {
        tables.friendPlayerName = "PLAYER";
        store(config+8,86);
        profile[4] = 0;
        auto self = data.musicFriends(tables,clock);
        CHECK(self.size() == 1 && self.front().name == tables.friendPlayerName);
        CHECK(self.front().character == 0 && self.front().stamp == 1672531200u);
        for (unsigned i = 0; i < 12; ++i) {
            auto *row = profile+308+i*128;
            store(row+4,i != 0);
            row[89] = i != 1;
            store(row+28,i+7);
            store(row+64,50+i);
            store(row+76,1000+i);
            store(row+92,2000+i);
        }
        const auto friends = data.musicFriends(tables,clock);
        CHECK(friends.size() == 8 && friends[1].source == 3 && friends.back().source == 9);
        CHECK(friends[1].character == 9 && friends[1].rank == 52 && friends[1].points == 1002);
        CHECK(friends[1].stamp == 2002);
        const auto empty = data.friendRecommendations();
        CHECK(empty[0].empty() && empty[1].empty());
        auto *pick = get(Kind::pickUpFriend);
        store(pick+4+36,1);
        store(pick+4+36+24,86);
        store(pick+4+36+28,10700);
        store(pick+4+36*8,2);
        store(pick+4+36*8+24,85);
        store(pick+4+36*8+32,14);
        auto groups = data.friendRecommendations();
        CHECK(groups[0].size() == 1 && groups[1].size() == 1);
        CHECK(groups[0][0].source == 40 && groups[0][0].linked && groups[0][0].character == 0);
        CHECK(groups[0][0].grade == -1 && groups[0][0].skill == 10700);
        CHECK(groups[1][0].source == 292 && !groups[1][0].linked && groups[1][0].character == 85);
        CHECK(groups[1][0].grade == 14);
        std::memset(pick+8+36,'x',20);
        rejects([&] { data.friendRecommendations(); });
        std::memset(pick+8+36,0,20);
        std::memset(profile+4,'x',17);
        rejects([&] { data.musicFriends(tables,clock); });
        std::memset(profile+4,0,17);
    }
    for (unsigned i = 0; i < 7; ++i) {
        const auto current = i%6;
        store(stages+0x29bc,current);
        auto *row = stages+4+current*1780;
        store(row+1140,100+i);
        store(row+0x5e8,i == 0 ? 1 : 2);
        data.beforeBattleScene(tables,26);
        CHECK(data.battle().opponentCount == std::min(6u,i+1));
        CHECK(data.battle().opponents[std::min(i,5u)] == 100+i);
        if (!i) CHECK(data.nextBattleScene(26) == OriginalProcessTable::end);
        row[297] = 1;
        CHECK(data.nextBattleScene(26) == 25);
        CHECK(field(data,Kind::stageResult,0x29bc) == (current+1)%6);
        CHECK(data.battle().round == (i+1)%5);
    }
    data.beginBattle(tables,true);
    CHECK(!data.battle().opponentCount && !data.battle().round);
    store(stages+0x29bc,0);
    data.beforeBattleScene(tables,26);
    CHECK(stages[301] == 1 && data.nextBattleScene(26) == 25);
    data.beforeBattleScene(tables,26);
    CHECK(data.nextBattleScene(26) == OriginalProcessTable::end);
    if (!path) {
        // Guest collection buffers are memory-only. Repeated charts clone
        // both owners while different charts get new sentinel entries.
        account[24] = 0;
        store(stages+10684,0);
        auto *row = stages+4;
        store(row+8,42);
        store(row+12,1);
        store(row+20,0);
        store(row+284,0);
        store(row+1004,5);
        store(row+1008,1);
        store(row+1012,2);
        store(row+1328,7);
        store(music+0x1ebe18+144*42+48,17);
        store(row+16,1);
        tables.unlockSongs.resize(945);
        std::memcpy(row+298,"/bank.2dx",10);
        std::memcpy(row+558,"/test.ply",10);
        const auto request = data.stageRequest(tables,clock);
        CHECK(request.audioPath == "/bank.2dx" && request.chartPath == "/test.ply");
        std::memset(row+298,'a',260);
        rejects([&] { data.stageRequest(tables,clock); });
        std::memset(row+298,0,520);
        row[28] = 1;
        rejects([&] { data.stageRequest(tables,clock); });
        row[28] = 0;
        store(row+16,0);
        rejects([&] { data.stageRequest(tables,clock); });
        data.prepareStageNotes(clock);
        for (unsigned side = 0; side < 2; ++side) {
            const auto &notes = data.battle().notes[0][side];
            CHECK(notes.size() == 68 && notes[0] == 255 && notes[1] == 127 && notes[3] == 6);
            CHECK(field(data,Kind::stageResult,4+60+76*side) == (42u<<16 | 10001u));
            CHECK(field(data,Kind::stageResult,4+64+76*side) == (side<<16 | 1u));
        }
        const auto assets = data.stagePackages();
        CHECK(assets[0] == 97 && assets[1] == 100 && assets[2] == 102 && assets[3] == 101);
        OriginalProcesses::PostCaution::VersusFrame options{};
        options.speed = 20;
        options.color = 2;
        options.just = 1;
        options.goodOff = true;
        store(config+200,0);
        const auto saved = rng.words;
        data.finishVersus(options,rng);
        CHECK(rng.words == saved && config[224] && field(data,Kind::stageResult,24) == 1);
        CHECK(field(data,Kind::playerConfig,196) == 20 && field(data,Kind::playerConfig,204) == 1);
        options.speed = 21;
        rejects([&] { data.finishVersus(options,rng); });
        options.speed = 4;
        options.color = 0;
        auto expected = rng;
        const auto redBlue = unsigned(expected.range(0.f,100.f) >= 50.f);
        data.finishVersus(options,rng);
        CHECK(rng.words == expected.words && field(data,Kind::stageResult,24) == redBlue);
        store(stages+10684,1);
        store(row+1780+8,42);
        store(row+1780+12,1);
        data.prepareStageNotes(clock);
        for (unsigned side = 0; side < 2; ++side) {
            const auto &notes = data.battle().notes;
            CHECK(notes[1][side] == notes[0][side] && notes[1][side].data() != notes[0][side].data());
            CHECK(field(data,Kind::stageResult,1780+124+76*side) == 3+side);
        }
        store(row+1780+12,2);
        store(music+0x1ebe18+144*42+52,0);
        store(music+0x1bbe48+52*(4*42+2),23);
        data.prepareStageNotes(clock);
        CHECK(data.battle().notes[1][0].size() == 92);
        store(music+0x1bbe48+52*(4*42+2),32768);
        rejects([&] { data.prepareStageNotes(clock); });
        account[24] = 1;
        rejects([&] { data.prepareStageNotes(clock); });

        // Start a new guest row, then replay it without replacing the
        // previous chart's side-specific collection.
        account[24] = 0;
        store(stages+10684,0);
        std::memset(row,0,1780);
        store(row+8,42);
        store(row+1656+4,9);
        store(music+0x1ebe18+144*42+44,4);
        tables.unlockSongs[42].audioSuffix.fill(' ');
        data.prepareStageNotes(clock);
        auto header = data.stageRequest(tables,clock).recording;
        Bytes cells(16);
        OriginalProcesses::PostCaution::StageRecording record{
            {header.data(),header.size()},{cells.data(),cells.size()}};
        auto resetRecording = [&] {
            store(header.data()+68,4);
            for (unsigned i = 0; i < 4; ++i) store(cells.data()+4*i,0x06007fff);
        };
        OriginalStageController stage;
        stage.song = 42;
        stage.battle.score = {99999,-2};
        stage.players[0].totalEvents = 4;
        stage.players[0].counts = {4,0,0,0,0};
        resetRecording();
        record.append(7,-1,0,3);
        record.append(2,1,4,4);
        record.append(2,0,0,3);
        record.markJust(7);
        row[296] = 1;
        data.writeStageResult(stage,{0,3},record,clock);
        const auto &merged = data.battle().notes[0][0];
        const auto *ghost = get(Kind::ghost)+4;
        CHECK(merged == cells && merged[0] == 2 && merged[3] == 1 && merged[7] == 5 && merged[11] == 0);
        CHECK(field(data,Kind::stageResult,4+1536) == 2 && field(data,Kind::stageResult,4+1540) == 9);
        CHECK(field(data,Kind::stageResult,4+1468) == 9999 && !field(data,Kind::stageResult,4+1552));
        CHECK(field(data,Kind::stageResult,4+52) == uint32_t(clock()/1000));
        CHECK(!std::memcmp(ghost+76,cells.data(),16));
        auto *summary = records+4+148*42;
        auto *scores = get(Kind::shopScores)+4+1044*(4*42);
        std::memset(summary,0,148);
        store(summary+32,UINT32_MAX);
        store(summary+72,UINT32_MAX);
        data.updateStageRecord(stage,clock);
        CHECK(field(data,Kind::musicRecord,4+148*42+8) == 1);
        CHECK(field(data,Kind::musicRecord,4+148*42+40) == 5000);
        CHECK(field(data,Kind::musicRecord,4+148*42+20) == 10000);
        CHECK(scores[1040] == 1 && !scores[24] && scores[28] == 255);
        const auto &params = data.updateGuestStageCounters(tables,stage,clock);
        CHECK(params[0] == 1 && params[13] == 1 && params[25] == 1 && params[31] == 1);
        row[28] = 1;
        rejects([&] { data.updateGuestStageCounters(tables,stage,clock); });
        row[28] = 0;
        std::vector<unsigned> loads;
        store(phase+52,1);
        data.loadStageResultPackages([&](unsigned id) {
            loads.push_back(id);
            return id != 38 && id != 13;
        });
        CHECK(loads == std::vector<unsigned>({40,41,38,66,9,13,78,79}));
        loads.clear();
        store(phase+52,2);
        data.loadStageResultPackages([&](unsigned id) {
            loads.push_back(id);
            return id != 66 && id != 80;
        });
        CHECK(loads == std::vector<unsigned>({40,41,38,39,10,75,59,60,61,66,9,13,14,10,62,80}));
        store(row+1468,10);
        store(row+1496,1);
        store(row+1508,9000);
        data.updateStageRecord(stage,clock);
        CHECK(field(data,Kind::musicRecord,4+148*42+8) == 2);
        CHECK(field(data,Kind::musicRecord,4+148*42+24) == 9999 && !summary[32]);
        CHECK(scores[1040] == 1 && !scores[28]);
        const auto prior = cells;
        row[296] = 0;
        resetRecording();
        record.append(2,1,0,4);
        record.append(7,0,4,3);
        record.append(8,0,0,3);
        data.writeStageResult(stage,{0,3},record,clock);
        CHECK(merged[7] == 1 && merged[11] == 0 && merged[12] == 8 && merged[15] == 1);
        CHECK(!std::memcmp(ghost+76,prior.data(),16));
        resetRecording();
        record.append(9,0,4,3);
        data.writeStageResult(stage,{0,3},record,clock);
        CHECK(merged == cells && merged[0] == 9 && merged[3] == 6);
        record.notes.size = 12;
        rejects([&] { record.markJust(9); });
        rejects([&] { data.writeStageResult(stage,{0,3},record,clock); });
        record.notes.size = 16;
        header[6] = 43;
        rejects([&] { data.writeStageResult(stage,{0,3},record,clock); });
    }
}
void modeUnlocks(bool dump = false) {
    auto tables = inputs();
    tables.itemCounts[0] = tables.itemCounts[13] = 945;
    tables.itemCounts[6] = 90;
    tables.itemCounts[7] = 112;
    tables.titleSides[3] = 1;
    tables.modeTitleCount = dump ? 140 : 14;
    auto services = offline();
    std::vector<uint8_t *> blocks;
    Data data([&](size_t n) {
        auto b = alloc(n);
        blocks.push_back(b.get());
        return b;
    });
    auto clock = [] { return uint64_t(67000); };
    data.construct(tables,0,clock);
    data.initialize(tables,clock,[] { return std::nullopt; },{},&services);
    auto rng = OriginalRandom::seeded(41);
    data.finish(tables,rng);
    auto group = [&](Kind kind,unsigned n) { return blocks.at(data.block(data.owner(kind)).links.at(n).target); };
    auto *account = blocks.at(data.owner(Kind::account));
    auto *records = blocks.at(data.owner(Kind::musicRecord));
    auto *config = blocks.at(data.owner(Kind::playerConfig));
    if (!dump) {
        constexpr unsigned offsets[] = {0x88,0x54,0x8c,0x90,0x94};
        for (unsigned g = 1; g <= 5; ++g) {
            data.equipModeItem(tables,g,1);
            data.equipModeItem(tables,g,2);
            CHECK(config[offsets[g-1]] == 1);
            data.equipModeItem(tables,g,0);
            CHECK(!config[offsets[g-1]]);
        }
        data.equipModeItem(tables,0,1);
        data.equipModeItem(tables,6,1);
    }
    std::memset(account+32,0,4);
    account[32] = 4;
    for (unsigned i = 0; i < 4; ++i) records[0x90+148*(44+i*945)] = 0;
    auto notice = [&](unsigned g,unsigned id,unsigned param) {
        auto *row = group(Kind::announcement,g)+16*id;
        row[8] = param;
        row[12] = 1;
    };
    notice(0,44,3);
    notice(6,2,4);
    notice(6,3,1);
    notice(6,86,7);
    notice(7,3,0);
    notice(13,44,5);
    group(Kind::item,6)[3*24+21] = 1;
    auto collect = [&] {
        auto rows = data.collectModeUnlocks(tables,clock);
        if (!dump) return rows;
        std::cout << rows.size();
        for (const auto &r : rows)
            std::cout << ' ' << r.group << ' ' << r.id << ' ' << r.parameter << ' ' << r.extra << ' ' << r.flags;
        for (const auto &[g,id] : std::array<std::pair<unsigned,unsigned>,9>{{
            {0,44},{6,2},{6,3},{6,86},{7,3},{13,44},{6,4},{6,5},{14,1}}}) {
            auto *item = group(Kind::item,g)+24*id;
            auto *entry = group(Kind::announcement,g)+16*id;
            for (unsigned off : {8,12,16}) {
                uint32_t value;
                std::memcpy(&value,item+off,4);
                std::cout << ' ' << value;
            }
            std::cout << ' ' << unsigned(item[20]) << ' ' << unsigned(entry[12]) << ' ' << unsigned(entry[13]);
        }
        for (unsigned j = 0; j < 4; ++j) std::cout << ' ' << data.chartState(44,j);
        std::cout << ' ' << field(data,Kind::playerConfig,16) << ' ' << field(data,Kind::playerConfig,72)
                  << ' ' << data.modeTitleLimit() << '\n';
        return rows;
    };
    auto batch = collect();
    CHECK(batch.size() == 4 && batch[0].group == 0 && batch[0].id == 44 && batch[0].parameter == 3);
    CHECK(batch[1].group == 6 && batch[1].id == 2 && batch[2].group == 7 && batch[3].group == 13);
    CHECK(!data.modeTitleLimit() && data.chartState(44,0) == 2 && data.chartState(44,1) == 2);
    CHECK(!data.chartState(44,3) && config[0x48] == 44 && config[16] == 3);
    CHECK(group(Kind::item,6)[86*24+12] == 2 && group(Kind::announcement,6)[3*16+12] == 1);
    CHECK(group(Kind::announcement,6)[2*16+13] && !group(Kind::announcement,6)[2*16+12]);
    CHECK(group(Kind::item,6)[2*24+8] == 4 && group(Kind::item,6)[2*24+20]);
    CHECK(field(data,Kind::playerConfig,16) == 3);
    account[32] = 5;
    notice(13,44,2);
    notice(6,2,2);
    collect();
    CHECK(group(Kind::item,13)[44*24+8] == 5 && group(Kind::item,6)[2*24+8] == 6);
    CHECK(data.modeTitleLimit() == 8);
    auto grant = [](unsigned type,unsigned id,unsigned parameter,bool cardOnly) {
        Property row; row.name = "data";
        auto number = [&](const char *name,unsigned n) {
            Property field; field.name = name; field.type = 6;
            field.value = {0,0,0,uint8_t(n)};
            row.children.push_back(field);
        };
        number("item_type",type);
        number("item_id",id);
        number("item_param",parameter);
        number("notice",1);
        number("card_only",cardOnly);
        return row;
    };
    Property list; list.name = "item_ctrl";
    list.children = {grant(0,44,8,false),grant(6,4,7,false),grant(6,5,7,true),
                     grant(6,5,1,true),grant(4,1,0,false),grant(13,44,8,false),grant(14,1,2,false)};
    data.loadItemControl(list);
    account[32] = 10;
    CHECK(collect().empty());
    CHECK(data.modeTitleLimit() == (dump ? 16u : 14u) && data.chartState(44,3) == 2);
    CHECK(group(Kind::item,6)[4*24+12] == 2 && !group(Kind::item,6)[4*24+8]);
    CHECK(!group(Kind::item,6)[5*24+12] && group(Kind::item,14)[24+8] == 2);
    CHECK(!group(Kind::item,4)[24+12] && group(Kind::item,13)[44*24+8] == 5);
    account[24] = 1;
    batch = collect();
    CHECK(batch.size() == 1 && batch[0].group == 6 && batch[0].id == 5);
    CHECK(collect().empty());
}
void cardSummary(bool dump = false,bool tutorial = false) {
    auto tables = inputs();
    tables.itemCounts[6] = 3;
    tables.itemCounts[0] = 945;
    tables.catalog[44].fourth = false;
    tables.guestUnlocks.push_back({1,21,44,7});
    auto &panel = tables.playerPanel;
    panel.guest = "Guest";
    panel.titles[0] = "A";
    panel.titles[1] = "B";
    panel.experience.fill(10000);
    panel.experience[0] = 0;
    panel.experience[1] = 38;
    panel.stats[0] = {100,20};
    panel.bonuses[0] = {10,5};
    panel.equipment[0][0] = {5,9};
    panel.equipment[0][1] = {12,2};
    auto services = offline();
    const auto clock = [] { return 42; };
    std::vector<uint8_t *> blocks;
    Data data([&](size_t n) {
        auto block = alloc(n);
        blocks.push_back(block.get());
        return block;
    });
    rejects([&] { data.prepareCardSummary(); });
    data.construct(tables,0,clock);
    data.initialize(tables,clock,[] { return std::nullopt; },{},&services);
    auto rng = OriginalRandom::seeded(123);
    data.finish(tables,rng);
    auto *records = blocks.at(data.owner(Kind::musicRecord));
    auto *player = blocks.at(data.owner(Kind::playerInfo));
    auto *items = blocks.at(data.block(data.owner(Kind::item)).links.at(6).target);
    auto *config = blocks.at(data.owner(Kind::playerConfig));
    player[0xcc] = 19;
    for (unsigned i = 0; i < 50; ++i) {
        const float value = 20;
        std::memcpy(records+0x8895c+12*i,&value,4);
    }
    for (unsigned i : {0u,1u,2u}) {
        config[8] = 0;
        items[24*i+12] = 2;
        data.prepareCardSummary();
        CHECK(field(data,Kind::playerConfig,8) == i);
        items[24*i+12] = 0;
    }
    CHECK(field(data,Kind::playerInfo,0x124) == 10000);
    CHECK(field(data,Kind::playerInfo,0x128) == 10000);
    CHECK(field(data,Kind::playerInfo,0x12c) == 1);
    CHECK(field(data,Kind::playerInfo,0x130) == 19);
    const float high = 5010.125f;
    std::memcpy(records+0x8895c+49*12,&high,4);
    items[12] = 2;
    data.prepareCardSummary();
    CHECK(field(data,Kind::playerInfo,0x124) == 59901);
    CHECK(field(data,Kind::playerInfo,0x12c) == 10);
    CHECK(field(data,Kind::playerConfig,8) == 2);
    auto *head = blocks.at(data.block(data.owner(Kind::item)).links.at(9).target);
    head[24+12] = 1;
    records[4+42*148+56] = 4;
    records[4+42*148+76] = 1;
    records[4+(44+945)*148+12] = 3;
    auto decode = [](std::string_view s) { return std::u16string(s.begin(),s.end()); };
    const auto show = [dump](const OriginalProcesses::CardSummary &s) {
        if (!dump) return;
        for (const auto &group : {s.charts,s.cleared,s.fullCombo})
            for (auto value : group) std::cout << value << ' ';
        std::cout << s.hp << ' ' << s.hit << ' ' << s.level << ' ' << s.gauge << '\n';
    };
    const auto guest = data.cardSummary(tables,false,decode);
    show(guest);
    CHECK(guest.labels[0] == u"a" && guest.labels[1] == u"AB" && guest.labels[2] == u"Guest");
    CHECK(guest.level == 0 && guest.gauge == 65 && guest.skill == 59901);
    CHECK(guest.hp == 122 && guest.hit == 34);
    CHECK(guest.charts == (std::array<uint32_t,4>{2,2,2,1}));
    CHECK(guest.cleared[0] == 1 && !guest.cleared[1] && guest.fullCombo[0] == 1);
    head[24+21] = 1;
    auto member = data.cardSummary(tables,true,decode);
    show(member);
    CHECK(member.charts == (std::array<uint32_t,4>{3,3,3,1}));
    CHECK(member.cleared[1] == 1 && member.hp == 115 && member.hit == 34);
    CHECK(!member.missingCharacter);
    items[12] = 0;
    auto *songs = blocks.at(data.block(data.owner(Kind::item)).links.at(0).target);
    songs[44*24+12] = 2;
    songs[44*24+8] = 8;
    member = data.cardSummary(tables,true,decode);
    show(member);
    CHECK(member.missingCharacter && member.charts[3] == 2);
    CHECK(data.chartState(44,3) == 0);
    auto *phase = blocks.at(data.owner(Kind::phase));
    phase[20] = 20;
    data.beginGuestSession(tables,1,0,false,clock);
    CHECK(!data.chartState(44,0));
    phase[20] = 21;
    data.beginGuestSession(tables,1,0,false,clock);
    CHECK(data.chartState(44,0) == 2 && data.chartState(44,1) == 2 && !data.chartState(44,3));
    CHECK(field(data,Kind::playerConfig,0x48) == 44 && songs[44*24+8] == 15);
    for (unsigned j=0;j<3;++j) records[0x90+148*(44+945*j)] = 0;
    songs[44*24+8] = 8;
    data.prepareGuestStart(tables,45);
    CHECK(field(data,Kind::account,12) == 45);
    CHECK(data.chartState(44,3) == 2 && !data.chartState(44,0));
    songs[44*24+8] = 7;
    tables.catalog[44].levels = {0,0xff,16,2};
    data.prepareGuestStart(tables,0);
    CHECK(!field(data,Kind::account,12));
    CHECK(!data.chartState(44,0) && !data.chartState(44,1) && !data.chartState(44,2));
    CHECK(data.chartState(44,3) == 2);
    data.chooseOpeningCharacter(tables,1);
    CHECK(field(data,Kind::playerConfig,8) == 1 && items[24+12] == 2 && items[24+20]);
    rejects([&]{data.chooseOpeningCharacter(tables,3);});
    CHECK(!data.modeInfoSeen(2) && !data.modeInfoSeen(82));
    for (unsigned id : {2u,31u,32u,63u,64u,82u,83u}) {
        data.markModeInfo(id);
        data.markModeInfo(id);
        CHECK(data.modeInfoSeen(id) == (id < 83));
    }
    CHECK(!data.modeInfoSeen(3) && !data.modeInfoSeen(65));
    items[12] = 1;
    data.prepareMode(tables);
    CHECK(!items[12] && items[36] == 2);
    items[12] = 2;
    data.prepareMode(tables);
    CHECK(items[12] == 2);
    tables.tutorialText = {"CPU","Title","Variant"};
    tables.tutorialCharacter = 8;
    if (tutorial) {
        // Supply only the synthetic inputs consumed by 10080790 / 10080AE0.
        for (unsigned i = 0; i < 5; ++i) {
            player[0xe4+4*i] = uint8_t(90+i);
            constexpr uint8_t ranks[] = {0,6,1,1,8};
            player[0xf8+4*i] = ranks[i];
        }
        for (unsigned group = 9; group <= 12; ++group) {
            auto *gear = blocks.at(data.block(data.owner(Kind::item)).links.at(group).target);
            gear[24+12] = 1;
            gear[24+21] = group == 10;
        }
        rng = OriginalRandom::seeded(156);
        const auto dumpBytes = [](const uint8_t *bytes,size_t n) {
            constexpr char digits[] = "0123456789abcdef";
            for (size_t i = 0; i < n; ++i) std::cout << digits[bytes[i]>>4] << digits[bytes[i]&15];
            std::cout << '\n';
        };
        auto dumpRandom = [&] { dumpBytes(reinterpret_cast<const uint8_t *>(rng.words.data()),16); };
        for (const auto kind : {Kind::account,Kind::playerInfo,Kind::playerConfig,Kind::cabinet}) {
            const auto block = data.block(data.owner(kind));
            dumpBytes(block.bytes,block.size);
        }
        for (unsigned i = 9; i <= 12; ++i)
            dumpBytes(data.block(data.block(data.owner(Kind::item)).links.at(i).target).bytes,48);
        dumpRandom();
        data.prepareTutorialStage(tables,[] { return 41000; },rng,13);
        dumpBytes(data.block(data.owner(Kind::stageResult)).bytes+4+0x334,640);
        dumpRandom();
        return;
    }
    auto expected = rng;
    for (unsigned i=0;i<4;++i) expected.next();
    data.prepareTutorialStage(tables,[] { return 41000; },rng,13);
    CHECK(rng.words == expected.words);
    CHECK(field(data,Kind::stageResult,4+0x344)==13);
    CHECK(field(data,Kind::stageResult,4+0x348)==1);
    CHECK(field(data,Kind::stageResult,4+0x474+20)==8);
    CHECK(field(data,Kind::stageResult,4+0x474+36)==18);
    CHECK(field(data,Kind::stageResult,8) == 6 && field(data,Kind::stageResult,12) == 435);
    CHECK(field(data,Kind::stageResult,28) == 41);
    tables.cpuLevels[21] = 18;
    tables.cpuLevels[18] = 16;
    MusicSheet sheet;
    sheet.counts.total = {93,93};
    sheet.counts.longTicks = {58,57};
    sheet.counts.extra = {0,2};
    sheet.counts.objects = {35,34};
    CPUState a,b;
    a.initialize(35,18,expected);
    b.initialize(34,16,expected);
    const auto ctl = data.startTutorialController(tables,sheet,rng);
    CHECK(rng.words == expected.words && ctl->rate == 0.9f);
    ctl->stageStamp = 0;
    ctl->setupStage(0);
    CHECK(ctl->routeState[0] == 77 && ctl->routeState[2] == 5929);
    ctl->setupStage(1000);
    CHECK(ctl->routeState[2] == 12 && ctl->routeState[4] == UINT32_MAX);
    CHECK(!ctl->enabled[0] && ctl->enabled[1] && ctl->initialEnabled == ctl->enabled);
    CHECK(ctl->cpus[0].difficulty == 18 && ctl->cpus[1].difficulty == 16);
    CHECK(ctl->cpus[0].entries.size() == 35 && ctl->cpus[1].entries.size() == 34);
    CHECK(ctl->players[1].chartSide == 1 && ctl->players[1].extraEvents == 58);
    CHECK(ctl->players[0].totalEvents == 93 && ctl->players[0].fullCombo);
    CHECK(ctl->battle.baseCount[1] == 36 && ctl->battle.maxGauge[0] == 10000);
    CHECK(ctl->battle.scale[0] == 1 && ctl->battle.lifeFloor == 100);
    sheet.objects.resize(4);
    for (unsigned i = 0; i < 4; ++i) {
        sheet.objects[i].start = 10+int(i);
        sheet.objects[i].routeDestination = 9+int(i);
    }
    sheet.objects[0].attributes[3] = 1;
    sheet.objects[0].duration = 3;
    const auto lines = OriginalProcesses::PostCaution::comboLines(sheet);
    CHECK(lines[0].x == 384 && lines[1].x == 480 && lines[2].x == 672);
    CHECK(lines[3].x == -100 && lines[5].x == -100);
    ctl->players[0].combo = 17;
    ctl->enabled[1] = 0;
    ctl->battle.score[1] = 500;
    ctl->battle.displayedGauge[1] = 300;
    ctl->battle.life[0] = 42;
    a.initialize(35,18,expected);
    b.initialize(34,16,expected);
    ctl->resetScore(rng);
    CHECK(rng.words == expected.words && ctl->enabled[1] && !ctl->players[0].combo);
    CHECK(!ctl->battle.score[1] && ctl->battle.gauge[1] == 300 && ctl->battle.life[0] == 42);
}
void guestSession(bool dump) {
    auto tables = inputs();
    for (auto &song : tables.catalog) song = {};
    for (unsigned i=0;i<180;++i) {
        const auto level = uint8_t(i%15+1);
        tables.catalog[i] = {i,3,{level,level,255,0},false};
    }
    std::vector<uint8_t *> blocks;
    Data data([&](size_t n) {
        auto block = alloc(n);
        blocks.push_back(block.get());
        return block;
    });
    auto services = offline();
    auto rng = OriginalRandom::seeded(123);
    const auto clock = [] { return 42; };
    rejects([&] { data.cancelCardSession(); });
    rejects([&] { data.beginGuestSession(tables,1,2,false,clock); });
    data.construct(tables,0,clock);
    data.initialize(tables,clock,[] { return std::nullopt; },{},&services);
    data.finish(tables,rng);
    auto *records = blocks.at(data.owner(Kind::musicRecord));
    auto *player = blocks.at(data.owner(Kind::playerInfo));
    auto *account = blocks.at(data.owner(Kind::account));
    auto *music = blocks.at(data.owner(Kind::musicInfo));
    auto set = [](uint8_t *p,uint32_t value){ std::memcpy(p,&value,4); };
    for (unsigned i=0;i<180;i+=7) {
        auto *r = records+4+148*i;
        set(r+8,2);
        set(r+12,3);
        set(r+20,8500);
    }
    unsigned calls = 0;
    for (unsigned grade : {0,23,47,59}) {
        set(player+24,grade);
        std::memset(account+0x16,1,6);
        std::memset(music+4,0,180*4*60*8);
        for (unsigned i=0;i<180;i+=3) {
            auto *v = music+4+8*(grade+240*i);
            set(v,6500+i%6*100);
            set(v+4,10);
        }
        data.beginGuestSession(tables,0x1234,0xabcd,grade==59,[&] {
            ++calls;
            return 0x123456789ull;
        });
        CHECK(calls==1 && field(data,Kind::account,0x88)==0x23456789 && field(data,Kind::account,0x8c)==1);
        CHECK(field(data,Kind::account,0x38)==0xabcd1234);
        CHECK(std::all_of(account+0x16,account+0x1c,[](uint8_t v){return v==0;}));
        CHECK(field(data,Kind::playerInfo,0xe0)==(grade==59 ? 5u : 3u));
        for (unsigned i=0;i<180;++i) {
            for (unsigned j=0;j<2;++j) {
                const auto bucket = field(data,Kind::musicInfo,0x1ebe20+144*i+4*j);
                CHECK(bucket < 37);
                if (dump) std::cout << bucket << ' ';
            }
            CHECK(field(data,Kind::musicInfo,0x1ebe28+144*i)==UINT32_MAX);
        }
        if (dump) std::cout << '\n';
    }
    CHECK(Data::guestRegion(0,"","")==0 && Data::guestRegion(2,"","")==49);
    CHECK(Data::guestRegion(0,"JP","JP-13")==13 && Data::guestRegion(1,"JP","")==53);
    CHECK(Data::guestRegion(0,"HK","")==48 && Data::guestRegion(0,"TW","")==50);
    CHECK(Data::guestRegion(0,"US","")==51 && Data::guestRegion(0,"GB","")==52);
    data.recordGuestRegion(0);
    data.recordGuestRegion(13);
    data.recordGuestRegion(13);
    CHECK(field(data,Kind::episode,8)==5 && field(data,Kind::episode,12)==13);
    CHECK(field(data,Kind::episode,64)==UINT32_MAX);
    data.completeGuestSession(true);
    CHECK(field(data,Kind::playerInfo,0x70)==1);
    rejects([&] { data.guestDuration(); });
    const uint64_t start = 0x123456789ull;
    for (uint64_t seconds : {0ull, 61ull, 0x7fffffffull, 0x80000000ull, 0x100000003ull}) {
        data.finishGuestPlay([&] { return start + seconds*1000 + 999; });
        CHECK(data.guestDuration() == (seconds == 0x80000000ull ? 600u : uint32_t(seconds)));
    }
    account[24] = 1;
    rejects([&] { data.guestDuration(); });
    account[24] = 0;
    auto *continuation = blocks.at(data.owner(Kind::continuation));
    auto *cabinet = blocks.at(data.owner(Kind::cabinet));
    std::memset(continuation+4,0xa5,40);
    set(cabinet+48,73);
    data.cancelCardSession();
    CHECK(field(data,Kind::cabinet,16)==73);
    for (unsigned i=4;i<44;++i) CHECK(continuation[i]==(i==39 ? 0xa5 : 0));
}
void rankings() {
    auto tables = inputs();
    for (size_t i = 0; i < tables.catalog.size(); ++i) {
        tables.catalog[i].groups = i < 100 ? 1 : 2;
        tables.catalog[i].sortKey = int32_t(i % 11);
    }
    tables.shop.label = "fixture";
    auto services = offline();
    const auto clock = [] { return 42; };
    const auto initialize = [&](Data &d) {
        d.construct(tables, 0, clock);
        d.initialize(tables, clock, [] { return std::nullopt; }, {}, &services);
    };
    Data d(alloc);
    auto rng = OriginalRandom::seeded(123);
    auto expected = rng;
    rejects([&] { d.finish(tables, rng); });
    rejects([&] { d.rankings(); });
    rejects([&] { d.shop(); });
    rejects([&] { d.resetSession(tables, clock, [] { return std::nullopt; }); });
    initialize(d);
    d.finish(
        tables, rng, [&](auto k) { CHECK(d.progress().initialized == unsigned(k)); },
        [&](auto k) { CHECK(d.progress().auxiliaries == unsigned(k)); });
    for (size_t i = 0; i < 5670; ++i)
        expected.next();
    CHECK(rng.words == expected.words && d.progress().initialized == 33 &&
          d.progress().hitChartRows == 360);
    CHECK(d.progress().auxiliaries == 4 && d.progress().allocations == 89 &&
          d.progress().bytes == 7569276);
    CHECK(d.shop().label == "fixture" && d.progress().shopBound);
    CHECK(field(d, Kind::hitChart, 12) == 60 && field(d, Kind::hitChart, 12 + 6 * 732) == 0);
    CHECK(d.block(d.owner(Kind::shopScores)).links.size() == 75601 &&
          d.block(d.owner(Kind::shopDaily)).links.size() == 42);
    CHECK(field(d, Kind::classCheck, 64 + 14 * 36) == 14 && field(d, Kind::classCheck, 656) == 1);
    CHECK(field(d, Kind::topRanker, 28 + 3779 * 36) == UINT32_MAX &&
          field(d, Kind::loginBonus, 20) == INT32_MAX);
    const auto items = d.block(d.owner(Kind::item));
    const auto initialCharts = d.progress().availableCharts;
    tables.sessionItems = {{0, 0}, {0, 0}, {9, 0}, {100, 0}};
    for (unsigned pass = 1; pass <= 2; ++pass) {
        unsigned count = 0;
        d.resetSession(
            tables, [=] { return pass * 1000ull; }, [] { return std::nullopt; },
            [&](Kind k) {
                CHECK(k != Kind::cabinet && k != Kind::playLog && k != Kind::hitChart);
                ++count;
            });
        CHECK(count == 25 && d.progress().allocations == 89 && d.progress().initialized == 33);
        CHECK(d.progress().availableCharts == initialCharts &&
              field(d, Kind::stageResult, 28) == pass);
        CHECK(d.block(d.owner(Kind::item)).bytes == items.bytes);
        const auto regular = d.block(items.links.at(0).target);
        const auto equipped = d.block(items.links.at(9).target);
        CHECK(regular.bytes[12] == 1 && !regular.bytes[20]);
        CHECK(equipped.bytes[8] == 1 && equipped.bytes[12] == 2 && equipped.bytes[20] == 1);
        CHECK(Reader(Bytes(equipped.bytes + 16, equipped.bytes + 20)).u32() == 32400 + pass);
    }
    for (unsigned i = 0; i < 4; ++i) {
        auto v = d.block(d.auxiliary(Data::Auxiliary(i)));
        CHECK(v.size == (i == 1 ? 32 : 24));
    }
    rejects([&] { d.finish(tables, rng); });
    for (size_t stop = 12; stop < 37; ++stop) {
        Data attempt(alloc);
        initialize(attempt);
        rejects([&] {
            attempt.finish(
                tables, rng,
                [&](Kind k) {
                    if (size_t(k) == stop)
                        throw Error("cancelled");
                },
                [&](auto k) {
                    if (33 + size_t(k) == stop)
                        throw Error("cancelled");
                });
        });
        CHECK(attempt.progress().initialized + attempt.progress().auxiliaries == stop);
    }
    for (unsigned fail = 80; fail < 89; ++fail) {
        unsigned n = 0;
        Data attempt([&](auto len) { return n++ == fail ? nullptr : alloc(len); });
        initialize(attempt);
        rejects([&] { attempt.finish(tables, rng); });
        CHECK(n == fail + 1 && attempt.progress().allocations == fail);
    }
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
        if (argc == 3 && std::string(argv[1]) == "--restore-folders") {
            musicFolders(argv[2],true);
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--music-folders") {
            musicFolders(argv[2]);
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--music-choice") {
            battleData(argv[2],true);
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--score-panels") {
            stageAwards(argv[2],false,false,false,true);
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--result-character") {
            stageAwards(argv[2],false,false,true);
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--result-skill") {
            stageAwards(argv[2],false,true);
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--result-packages") {
            stageAwards(argv[2],true);
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--stage-awards") {
            stageAwards(argv[2]);
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--stage-counters") {
            battleData(argv[2],false,false,false,false,false,true);
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--stage-records") {
            battleData(nullptr,false,false,false,false,true);
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--stage-results") {
            battleData(nullptr,false,false,false,true);
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--stage-inputs") {
            battleData(argv[2],false,false,true);
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--battle-stages") {
            battleData(argv[2],false,true);
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--battle-data") {
            battleData(argv[2]);
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--mode-unlocks") {
            modeUnlocks(true);
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--tutorial-players") {
            cardSummary(false,true);
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--guest-session") {
            guestSession(true);
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--summary") {
            cardSummary(true);
            return 0;
        }
        if (argc == 5 && std::string(argv[1]) == "--compare") {
            compare(argv[2], uint32_t(std::stoul(argv[3])), std::stoull(argv[4]));
            return 0;
        }
        for (uint32_t i = 0; i < 4; ++i)
            regionDefaults(i);
        chartRepair();
        tableBounds();
        guestSession(false);
        modeUnlocks();
        battleData();
        musicFolders();
        musicFolders(nullptr,true);
        cardSummary();
        rankings();
        faults();
        std::cout << "PASS 33 original game data owners, 33 initializers, 89 allocation "
                     "failures, chart and cabinet defaults\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
