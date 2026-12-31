#include "PropertyWire.hpp"
#include "rb/OriginalCabinet.hpp"
#include <algorithm>
#include <array>
#include <iostream>
#include <sstream>

namespace {
using namespace rb;
using C = OriginalCabinet;
using R = C::Record;
void check(bool ok, int n) {
    if (!ok)
        throw std::runtime_error("Original cabinet assertion at " + std::to_string(n));
}
#define CHECK(x) check(bool(x), __LINE__)
template <class F> void rejects(F f) {
    try {
        f();
    } catch (const Error &) {
        return;
    }
    CHECK(false);
}
std::string hex(const uint8_t *p, size_t n) {
    return property_wire::hex({reinterpret_cast<const char *>(p), n});
}
uint32_t word(const uint8_t *p) {
    uint32_t n;
    std::memcpy(&n, p, 4);
    return n;
}
Property group(std::string name, std::vector<Property> children = {}) {
    Property node;
    node.name = std::move(name);
    node.children = std::move(children);
    return node;
}
Property binary(std::string name, Bytes data, uint8_t type = 10) {
    auto p = group(std::move(name));
    p.type = type;
    p.value = std::move(data);
    return p;
}
PropertyDocument doc(std::vector<Property> children) {
    PropertyDocument d;
    d.root = group("cabinet", std::move(children));
    return d;
}
struct Fixture {
    std::array<uint8_t, C::size> memory{};
    std::array<std::optional<PropertyDocument>, 10> source;
    C::Services io;
    uint64_t now = 1700000000999ull;
    int failed = -1;
    int reads = 0, ticks = 0, reloads = 0, writes = 0, calendarQueries = 0;
    bool writable = false;
    std::optional<C::Calendar> calendar;
    std::string xml;
    std::ostringstream sequence;
    Fixture() {
        io.read = [&](R r) {
            ++reads;
            sequence << " R" << int(r);
            return source.at(size_t(r));
        };
        io.clock = [&] {
            sequence << " T";
            return now + ticks++;
        };
        io.calendar = [&] {
            ++calendarQueries;
            return calendar;
        };
        io.book = [&](C::Command command, uint32_t a, uint32_t b) {
            sequence << " B" << int(command) << ':' << a << ':' << b;
        };
        io.admit = [&](C::OptionPart part) {
            sequence << " P" << int(part);
            return int(part) != failed;
        };
        io.writeOptions = [&](C::Prices prices) {
            sequence << " W";
            ++writes;
            auto data = prices.xml();
            xml = hex(data.data(), data.size());
            return writable;
        };
        io.reloadOptions = [&] {
            ++reloads;
            sequence << " L";
            return -15;
        };
    }
    C::State run(uint32_t region = 0) {
        return C::initialize({memory.data(), memory.size()}, region, io);
    }
};
void batch() {
    std::string kind;
    while (std::cin >> kind) {
        Fixture f;
        if (kind == "L") {
            std::string source;
            CHECK(std::cin >> source);
            if (source != "-")
                f.source[9] = PropertyDocument::decode(property_wire::unhex(source));
            std::array<uint8_t, C::logSize> data{};
            C::State state;
            C::readPlayLog({data.data(), data.size()}, f.io, state);
            std::cout << state.playLogLoaded << ' ' << state.playLogWriteDeclined << ' '
                      << hex(data.data() + 4, data.size() - 4) << '\n';
            continue;
        }
        CHECK(kind == "S");
        uint32_t region;
        int year, count;
        CHECK(std::cin >> region >> f.now >> f.io.gmtOffset >> year >> count >> f.failed);
        if (year) {
            C::Calendar table{};
            table[0] = int16_t(year);
            table[1] = int16_t(count);
            for (int i = 0; i < count; ++i)
                CHECK(std::cin >> table.at(size_t(2 + i)));
            f.calendar = table;
        }
        for (size_t i = 0; i < 9; ++i) {
            std::string s;
            CHECK(std::cin >> s);
            if (s != "-")
                f.source[i] = PropertyDocument::decode(property_wire::unhex(s));
        }
        auto result = f.run(region);
        CHECK(f.reads == 9 && f.ticks == 2 && f.reloads == 1 && result.reloadResult == -15 &&
              !result.written);
        std::cout << hex(f.memory.data() + 4, 336) << ' ' << result.firstSeconds << ' '
                  << result.scheduleSeconds << ' ' << result.limit << ' ' << result.active << ' '
                  << f.calendarQueries << ' ' << (f.xml.empty() ? "-" : f.xml) << f.sequence.str()
                  << '\n';
    }
}
void options() {
    for (unsigned region = 0; region < 4; ++region) {
        Fixture f;
        auto result = f.run(region);
        CHECK(!result.loaded && !result.invalid && !result.written && result.writeAttempted);
        CHECK(result.limit == 10 && !result.active && result.prices.start == 247 &&
              result.prices.normal == 206);
        CHECK(word(f.memory.data() + 56) == (region == 0 ? 32400 : 0));
        CHECK(f.sequence.str().find(" R0 R1 B0:0:0 B1:") == 0);
        CHECK(f.sequence.str().find(" R8 B2:0:1 B4:0:0 T T P0 P1 P2 P3 P4 W L") !=
              std::string::npos);
        CHECK(f.writes == 1 && f.reloads == 1 && result.reloadResult == -15);
        const auto snapshot = f.memory;
        const auto reads = f.reads, ticks = f.ticks;
        f.writable = true;
        C::refreshOptions({f.memory.data(),f.memory.size()},12345,f.io,result);
        CHECK(result.scheduleSeconds==12345 && result.written && result.writeAttempted);
        CHECK(f.memory == snapshot && f.reads == reads && f.ticks == ticks);
        CHECK(f.writes == 2 && f.reloads == 2);
        f.failed = 3;
        C::refreshOptions({f.memory.data(),f.memory.size()},12346,f.io,result);
        CHECK(!result.writeAttempted && !result.written && result.reloadResult == -15);
        CHECK(f.writes == 2 && f.reloads == 3);
        f.failed = -1;
        f.io.writeOptions = [](C::Prices) -> bool { throw Error("Backup refused"); };
        rejects([&] { C::refreshOptions({f.memory.data(),f.memory.size()},12347,f.io,result); });
        CHECK(f.reloads == 4 && f.reads == reads && f.memory == snapshot);
    }
    for (int fail = 0; fail <= 4; ++fail) {
        Fixture f;
        f.failed = fail;
        auto result = f.run();
        CHECK(f.reloads == 1 && !f.writes && !result.written && !result.writeAttempted);
    }
    Fixture f;
    f.source[1] = doc({binary("clock", {1})});
    f.source[2] = doc({binary("coin", Bytes(17, 4))});
    f.source[3] = doc({binary("vcoin", Bytes(5, 4), 11)});
    f.source[4] = doc({binary("tax", {1, 0, 0, 0, 0, 0, 0, 0})});
    f.source[5] = doc({binary("wrong", {})});
    f.source[7] = doc({binary("eco", {7}), binary("large", Bytes(10240))});
    f.source[8] = doc({binary("book", {})});
    f.writable = true;
    const auto state = f.run();
    CHECK(state.written && state.loaded == (2 + 16 + 256) && state.invalid == (4 + 8 + 32 + 128));
    CHECK(state.prices.start == 240 && state.prices.normal == 200 &&
          word(f.memory.data() + 56) == 32400);
    CHECK(f.sequence.str().find(" B2:") == std::string::npos &&
          f.sequence.str().find(" B4:") == std::string::npos);
    Fixture bad;
    bad.io.writeOptions = [](auto) -> bool { throw Error("Backup refused"); };
    rejects([&] { bad.run(); });
    CHECK(bad.reloads == 1);
    Fixture invalid;
    invalid.source[4] = doc({binary("tax", {1, 0, 0, 0, 2, 0, 0, 0})});
    rejects([&] { invalid.run(); });
    CHECK(!invalid.writes);
    Fixture malformed;
    malformed.calendar.emplace();
    (*malformed.calendar)[0] = 2025;
    (*malformed.calendar)[1] = 63;
    rejects([&] { malformed.run(); });
    CHECK(!malformed.writes);
    rejects([&] { C::Prices{}.xml(); });
    rejects([&] { C::defaults({f.memory.data(), 339}, 0); });
}
void game() {
    // Preserve out-of-range rounds, hidden premium fields and a disabled closing time on disk.
    const C::GameRecord record{0xff, 0xff, 0xff, 0xff, 3, 0, 0, 0,
                               0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc, 0xde, 0xf0,
                               2, 0, 0, 0, 0, 0, 0, 0,
                               0x43, 0x21, 0xab, 0xcd, 6, 0, 0, 0};
    const auto encoded = C::encodeGame(record);
    CHECK(encoded == property_wire::unhex("a04200ff000000100107a269eeceae400a04b26caafefeff"
                                          "0000002400000020ffffffff03000000123456789abcdef0"
                                          "02000000000000004321abcd06000000"));

    Fixture f;
    CHECK(!f.run().loaded);
    auto expected = f.memory;
    std::copy(record.begin(), record.end(), expected.begin() + 20);
    // Region zero clamps both round counts, resets language and mirrors +48 at +16.
    std::fill_n(expected.begin() + 20, 4, 0);
    expected[24] = 2;
    expected[36] = 0;
    expected[16] = 6;
    f.source.at(size_t(R::game)) = PropertyDocument::decode(encoded);
    const auto saved = f.run();
    CHECK(saved.loaded == (1u << size_t(R::game)) && !saved.invalid && f.memory == expected);
}
void sound() {
    constexpr uint32_t mask = 1u << size_t(R::sound);
    const C::SoundRecord levels{7, 0, 0, 0, 13, 0, 0, 0, 29, 0, 0, 0};
    const auto encoded = C::encodeSound(levels);
    // Packed cabinet/sound names, one binary field, little-endian level words.
    CHECK(encoded == property_wire::unhex("a04200ff000000140107a269eeceae400a05e34eb3a4fefeff000000"
                                          "000000100000000c070000000d0000001d000000"));
    Fixture f;
    CHECK(!f.run().loaded);
    auto expected = f.memory;
    CHECK(word(expected.data() + 200) == 10 && word(expected.data() + 204) == 20 &&
          word(expected.data() + 208) == 20);
    auto &source = f.source.at(size_t(R::sound));
    source = PropertyDocument::decode(encoded);
    std::copy(levels.begin(), levels.end(), expected.begin() + 200);
    const auto saved = f.run();
    CHECK(saved.loaded == mask && !saved.invalid && f.memory == expected);

    // The original reader accepts a short binary field and keeps the default tail.
    source = doc({binary("sound", {3, 0, 0, 0})});
    CHECK(f.run().loaded == mask && word(f.memory.data() + 200) == 3 &&
          word(f.memory.data() + 204) == 20 && word(f.memory.data() + 208) == 20);
    for (const auto &bad : {binary("sound", Bytes(13)), binary("sound", Bytes(12), 11)}) {
        source = doc({bad});
        const auto state = f.run();
        CHECK(state.invalid == mask && !state.loaded && word(f.memory.data() + 200) == 10);
    }
    CHECK(!C::encodeSound({}).empty());
    CHECK(!C::encodeSound({10, 0, 0, 0, 30, 0, 0, 0, 30}).empty());
    for (size_t offset : {0, 4, 8}) {
        auto bad = levels;
        bad[offset] = offset ? 31 : 11;
        rejects([&] { C::encodeSound(bad); });
        bad[offset] = 0;
        bad[offset + 3] = 0x80;
        rejects([&] { C::encodeSound(bad); });
    }
}
void clockAndNetwork() {
    // Keep the clock's reserved bytes and signed -18000 second offset intact.
    const C::ClockRecord clock{1, 0xa5, 0, 0xff, 0xb0, 0xb9, 0xff, 0xff};
    C::NetworkRecord net{};
    for (size_t i = 0; i < net.size(); ++i)
        net[i] = uint8_t(i);
    net.back() = 0xff;
    const auto clockBytes = C::encodeClock(clock), netBytes = C::encodeNetwork(net);
    CHECK(clockBytes ==
          property_wire::unhex("a04200ff000000140107a269eeceae400a05a31d28c0fefeff000000"
                               "0000000c0000000801a500ffb0b9ffff"));
    CHECK(netBytes == property_wire::unhex("a04200ff000000100107a269eeceae400a03ceae40fefeff"
                                           "0000002400000020000102030405060708090a0b0c0d0e0f"
                                           "101112131415161718191a1b1c1d1eff"));

    Fixture f;
    CHECK(!f.run().loaded);
    auto expected = f.memory;
    std::copy(clock.begin(), clock.end(), expected.begin() + 52);
    std::copy(net.begin(), net.end(), expected.begin() + 248);
    f.source.at(size_t(R::clock)) = PropertyDocument::decode(clockBytes);
    f.source.at(size_t(R::net)) = PropertyDocument::decode(netBytes);
    const auto saved = f.run();
    constexpr auto mask = (1u << size_t(R::clock)) | (1u << size_t(R::net));
    CHECK(saved.loaded == mask && !saved.invalid && f.memory == expected);
    const auto commands = " R1 B0:1:0 B1:" + std::to_string(uint32_t(-18000)) + ":0 R2";
    CHECK(f.sequence.str().find(commands) != std::string::npos);
}
void playLog() {
    Fixture f;
    std::array<uint8_t, C::logSize> memory{};
    auto run = [&] {
        C::State state;
        C::readPlayLog({memory.data(), memory.size()}, f.io, state);
        return state;
    };
    auto missing = run();
    CHECK(missing.playLogWriteDeclined && !missing.playLogLoaded && !f.writes);
    CHECK(word(memory.data() + 4) == UINT32_MAX && word(memory.data() + 2800) == UINT32_MAX);
    f.source[9] = doc({binary("pindex", {0, 0, 0, 7}, 6),
                       group("player", {binary("playid", {0, 0, 0, 4}, 6)}),
                       group("music", {binary("musicid", {0, 0, 1, 0}, 6)}),
                       group("player", {binary("iconid", {0, 0, 0, 2}, 6)})});
    auto loaded = run();
    CHECK(loaded.playLogLoaded && !loaded.playLogWriteDeclined);
    CHECK(word(memory.data() + 2804) == 7 && word(memory.data() + 4) == 4 &&
          word(memory.data() + 44) == 2 && word(memory.data() + 1612) == 256);
    f.source[9] = doc({group("player", {binary("name", Bytes(18, 1), 11)})});
    CHECK(run().playLogWriteDeclined && !f.writes);
    CHECK(word(memory.data() + 2804) == 0 && word(memory.data() + 4) == UINT32_MAX &&
          memory[16] == 0);
}
} // namespace
int main(int argc, char **argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--batch") {
            batch();
            return 0;
        }
        options();
        game();
        sound();
        clockAndNetwork();
        playLog();
        std::cout << "PASS game cabinet defaults, NVRAM bounds, game settings, sound, clock, network settings, "
                     "bookkeeping, XML output, failure reload and memory-only log\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
