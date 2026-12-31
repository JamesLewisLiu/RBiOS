#pragma once
#include "rb/Ea3Bookkeeping.hpp"
#include <array>
#include <functional>
#include <optional>

namespace rb {
// MBR game-data callbacks 10 and 11. All offsets below refer to the local
// little-endian payload; no Windows address or cabinet identity is persisted.
class OriginalCabinet {
  public:
    enum class Record { game, clock, coin, vcoin, tax, sound, net, eco, book, playLog };
    enum class OptionPart { document, enable, start, normal, player };
    using Calendar = std::array<int16_t, 64>;
    using Command = Ea3BookkeepingData::Command;
    // A TEST scene borrows these from the live game-data owner. There is no
    // second settings file, play history or private copy of the machine state.
    struct TestAccess {
        AvsArenaSpan record;
        uint32_t &timer;
        bool &logWriteDeclined;
    };
    using BookRecord = std::array<uint8_t, 4>;
    static Bytes encodeBook(const BookRecord &);
    // GAME OPTIONS edits 48 bytes at cabinet +4 but saves only bytes 20 through 51.
    using GameRecord = std::array<uint8_t, 32>;
    static Bytes encodeGame(const GameRecord &);
    // Cabinet +200, three little-endian 32-bit levels for attract, main and woofer.
    using SoundRecord = std::array<uint8_t, 12>;
    static Bytes encodeSound(const SoundRecord &);
    // Raw TEST settings at cabinet +52 and +248, including reserved bytes.
    using ClockRecord = std::array<uint8_t, 8>;
    using NetworkRecord = std::array<uint8_t, 32>;
    static Bytes encodeClock(const ClockRecord &);
    static Bytes encodeNetwork(const NetworkRecord &);
    struct Prices {
        uint16_t start = 0, normal = 0;
        Bytes xml() const;
    };
    struct Services {
        std::function<std::optional<PropertyDocument>(Record)> read;
        std::function<void(Command, uint32_t, uint32_t)> book;
        std::function<uint64_t()> clock;
        int32_t gmtOffset = 0;
        std::function<std::optional<Calendar>()> calendar;
        std::function<bool(Prices)> writeOptions;
        std::function<int32_t()> reloadOptions;
        // Optional failure injection before the five original property calls.
        std::function<bool(OptionPart)> admit;
    };
    struct State {
        uint32_t loaded = 0, invalid = 0, firstSeconds = 0, scheduleSeconds = 0;
        uint32_t schedule = 0, limit = 0;
        bool active = false, writeAttempted = false, written = false;
        bool playLogLoaded = false, playLogWriteDeclined = false;
        std::optional<int32_t> reloadResult;
        Prices prices;
    };
    static constexpr size_t size = 340, logSize = 2812;
    static const char *key(Record);
    static void defaults(AvsArenaSpan, uint32_t region);
    static State initialize(AvsArenaSpan, uint32_t region, const Services &);
    static void refreshOptions(AvsArenaSpan,uint32_t seconds,const Services &,State &);
    static void readPlayLog(AvsArenaSpan, const Services &, State &);
};
} // namespace rb
