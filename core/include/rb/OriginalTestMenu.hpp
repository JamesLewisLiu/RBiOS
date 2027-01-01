#pragma once
#include "rb/OriginalCabinetInput.hpp"
#include <array>
#include <cstdint>
#include <string>
#include <memory>
#include <vector>
namespace rb {
struct OriginalTestEntry { int32_t scene; std::string label; uint32_t flags = 0; };
struct OriginalTestNetworkContent;
struct OriginalTestNetworkCheckContent;
struct OriginalTestShopNameContent;
struct OriginalTestBookkeepingContent;
struct OriginalTestClockContent;
struct OriginalTestSystemInfoContent;
struct OriginalTestContent {
    std::shared_ptr<const OriginalTestNetworkContent> network = {};
    std::shared_ptr<const OriginalTestNetworkCheckContent> networkCheck = {};
    std::shared_ptr<const OriginalTestShopNameContent> shopName = {};
    std::shared_ptr<const OriginalTestBookkeepingContent> bookkeeping = {};
    std::shared_ptr<const OriginalTestClockContent> clock = {};
    std::shared_ptr<const OriginalTestSystemInfoContent> systemInfo = {};
    struct Io {
        struct Lamps {
            std::string title, subtitle, on, off;
            std::array<std::string, 4> help;
            std::array<std::string, 9> rows;
            std::array<std::string, 3> channels;
            std::array<uint32_t, 15> groups{};
            uint8_t mask = 0;
        } lamps;
        std::array<OriginalTestEntry, 6> entries;
        std::array<std::string, 4> help, outputHelp;
        std::array<std::string, 2> inputHelp;
        std::array<std::string, 7> inputs;
        std::string title, resumed, base, input, output, blocker, inputOff, outputOff;
        uint8_t menuMask = 0, outputMask = 0;
    } io;
    struct DisplayPage {
        std::string title;
        std::array<std::string, 2> help;
    } screen, color;
    struct Sound {
        std::string title, saving, unchanged, question, yes, no;
        std::array<std::string, 9> rows;
        std::array<std::string, 11> percent;
        std::array<std::string, 2> scale, phase;
        // Attract, scale/phase, main/woofer, factory/save/exit, confirmation.
        std::array<std::vector<std::string>, 5> help;
        std::array<uint8_t, 5> masks{};
        std::string slash;
    } sound;
    struct Game {
        std::string title, clockWarning;
        std::array<std::string, 12> rows;
        std::array<std::string, 5> rounds;
        std::array<std::string, 7> continuations;
        std::array<std::string, 2> onOff;
        std::array<std::string, 5> languages;
        // Adjustment, factory/save/exit. Confirmation uses sound.help[4] and sound.masks[4].
        std::array<std::vector<std::string>, 2> help;
        std::array<uint8_t, 2> masks{};
    } game;
    struct Channel {
        std::string label;
        std::array<uint8_t, 3> rgb{};
    };
    std::array<Channel, 7> channels;
    std::string screenSprite, colorless;
    std::array<std::vector<OriginalTestEntry>, 2> menus;
    std::array<std::string, 4> help;
    std::string title, resumedTitle, markerLeft, markerRight;
    static OriginalTestContent read(const Bytes &module);
};
enum class OriginalTestAction { none, enterScene, exit };
struct OriginalTestDecision {
    OriginalTestAction action = OriginalTestAction::none;
    int32_t scene = 0;
    bool requestEventMode = false;
};
// Original 100D5AF0 tables. Region 0 uses 103671E8, regions 1..3 use 103672D8.
std::vector<OriginalTestEntry> originalTestEntries(unsigned region);
// 100D5780 changes bit 1 only; inputs are original external state, not defaults.
void updateOriginalTestExitFlags(std::vector<OriginalTestEntry> &, bool blocked, uint16_t mode);
// Original 100D5600. Caller performs the returned scene/exit dispatch. No side
// effects are faked and a decision does not mean the target scene is migrated.
OriginalTestDecision updateOriginalTestMenu(const std::vector<OriginalTestEntry> &,
    int32_t &selected, uint32_t pressed, uint32_t repeated);
OriginalTestDecision updateOriginalTestMenu(const std::vector<OriginalTestEntry> &,
                                            int32_t &selection, const OriginalControlTable &,
                                            const OriginalCabinetInput::Frame &);
} // namespace rb
