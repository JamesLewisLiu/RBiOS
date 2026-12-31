#include "rb/OriginalTestMenu.hpp"
#include "rb/Assets.hpp"
#include <algorithm>
#include <limits>
#include <stdexcept>
namespace rb {
OriginalTestContent OriginalTestContent::read(const Bytes &module) {
    const auto stringAt = [&](uint32_t va) {
        if (va < 0x10000000)
            throw Error("Invalid TEST text address");
        return cstring(module, gameTableOffset(module, va - 0x10000000, 128), 128);
    };
    OriginalTestContent result;
    auto &io = result.io;
    io.title = stringAt(0x10254f7c);
    io.resumed = stringAt(0x10254f88);
    io.base = stringAt(0x10256150);
    io.input = stringAt(0x10255180);
    io.output = stringAt(0x10255018);
    io.blocker = stringAt(0x10255028);
    io.inputOff = stringAt(0x102551ac);
    io.outputOff = stringAt(0x1025503c);
    const auto mask = [&](uint32_t address) {
        Reader r(module, gameTableOffset(module, address, 5));
        uint8_t bits = 0;
        for (unsigned i = 0; i < 5; ++i) {
            const auto flag = r.u8();
            if (flag > 1)
                throw Error("Invalid TEST button flag");
            bits |= flag << i;
        }
        return bits;
    };
    io.menuMask = mask(0x3673c0);
    io.outputMask = mask(0x367418);
    const auto strings = [&](auto &dest, uint32_t address, bool terminated) {
        Reader r(module, gameTableOffset(module, address, (dest.size() + terminated) * 4));
        for (auto &line : dest)
            line = stringAt(r.u32());
        if (terminated && r.u32())
            throw Error("Unterminated TEST instructions");
    };
    strings(io.help, 0x3673c8, true);
    strings(io.inputHelp, 0x367450, true);
    strings(io.outputHelp, 0x367420, true);
    strings(io.inputs, 0x375b48, false);
    auto &lamps = io.lamps;
    lamps.title = stringAt(0x102550b8);
    lamps.subtitle = stringAt(0x102550c4);
    lamps.on = stringAt(0x1025512c);
    lamps.off = stringAt(0x10255130);
    lamps.mask = mask(0x367434);
    strings(lamps.help, 0x36743c, true);
    strings(lamps.channels, 0x375b8c, false);
    constexpr uint32_t lampNames[] = {0x102550d0, 0x102550d4, 0x102550dc, 0x101a39e1, 0x102550f0,
                                      0x102550f8, 0x10255104, 0x1025510c, 0x10255114};
    for (unsigned i = 0; i < lamps.rows.size(); ++i)
        lamps.rows[i] = stringAt(lampNames[i]);
    // 101861C0 initializes the RGB vectors at runtime. Only the group
    // words are present in the file, and groups 1 and 2 are not in order.
    Reader lampRecords(module, gameTableOffset(module, 0x3703e0, 15 * 20));
    for (auto &group : lamps.groups) {
        group = lampRecords.u32();
        lampRecords.skip(16);
        if (group > 4)
            throw Error("Invalid lamp output group");
    }
    Reader entries(module, gameTableOffset(module, 0x3673e8, 48));
    constexpr int32_t ids[] = {40, 41, 42, 43, INT32_MIN, INT32_MAX};
    for (size_t i = 0; i < io.entries.size(); ++i) {
        const auto id = int32_t(entries.u32());
        if (id != ids[i])
            throw Error("Invalid I/O destination");
        io.entries[i] = {id, stringAt(entries.u32())};
    }
    const auto page = [&](OriginalTestContent::DisplayPage &p, uint32_t title, uint32_t help) {
        p.title = stringAt(title);
        Reader r(module, gameTableOffset(module, help, 12));
        for (auto &line : p.help)
            line = stringAt(r.u32());
        if (r.u32() || p.title.empty() || p.help[0].empty() || p.help[1].empty())
            throw Error("Invalid display check instructions");
    };
    page(result.screen, 0x10254564, 0x367114);
    page(result.color, 0x10255768, 0x3674ec);
    result.screenSprite = stringAt(0x10254574);
    result.colorless = stringAt(0x10255774);
    Reader channels(module, gameTableOffset(module, 0x255700, 7 * 8));
    for (auto &row : result.channels) {
        row.label = stringAt(channels.u32());
        for (auto &v : row.rgb) {
            v = channels.u8();
            if (v > 1)
                throw Error("Invalid display check channel");
        }
        channels.skip(1);
    }
    if (result.screenSprite.empty() || result.colorless.empty())
        throw Error("Missing display check data");
    bool hasSound = false, hasGame = false;
    for (unsigned choice = 0; choice < 2; ++choice) {
        const auto count = choice ? 16u : 18u;
        Reader r(module, gameTableOffset(module, choice ? 0x3672d8 : 0x3671e8, (count + 1) * 12));
        auto &menu = result.menus[choice];
        for (unsigned i = 0; i < count; ++i) {
            auto scene = int32_t(r.u32());
            const auto label = stringAt(r.u32());
            const auto flags = r.u32();
            if (scene == -8 || (label.empty() && scene != INT32_MIN))
                throw Error("Invalid TEST menu entry");
            if (scene == 63)
                hasSound = true;
            if (scene == 64)
                hasGame = true;
            menu.push_back({scene, label, flags});
        }
        if (int32_t(r.u32()) != -8 || menu[count - 2].scene != -4 || menu.back().scene != -5)
            throw Error("Invalid TEST menu terminator");
    }
    Reader help(module, gameTableOffset(module, 0x367174, 20));
    for (auto &line : result.help)
        line = stringAt(help.u32());
    if (help.u32() != 0)
        throw Error("Unterminated TEST instructions");
    result.title = stringAt(0x10254d30);
    result.resumedTitle = stringAt(0x10254d3c);
    result.markerLeft = stringAt(0x10256234);
    result.markerRight = stringAt(0x10256238);

    // Reduced boot fixtures omit the option scenes and their file-backed tables.
    if (!hasSound && !hasGame)
        return result;
    // Only row 0 has a pointer in the on-disk 24-byte records. The remaining
    // pointer RVAs are immediate operands in the respective CRT initializers.
    const auto optionRows = [&](auto &options, const auto &pointers, size_t separator) {
        for (size_t i = 0; i < options.rows.size(); ++i) {
            Reader pointer(module, gameTableOffset(module, pointers[i], 4));
            options.rows[i] = stringAt(pointer.u32());
            if (options.rows[i].empty() != (i == separator))
                throw Error("Invalid " + options.title + " row");
        }
    };
    const auto controls = [&](auto &options, size_t group, uint32_t maskRva, uint32_t helpRva,
                              size_t count = 4) {
        options.masks[group] = mask(maskRva);
        options.help[group].resize(count);
        strings(options.help[group], helpRva, true);
    };
    // 100D26A0 and 100D7DF0 use the same exit prompt, controls and status text.
    auto &sound = result.sound;
    sound.saving = stringAt(0x10256098);
    sound.unchanged = stringAt(0x102560a4);
    sound.question = stringAt(0x1025606c);
    // 100DD750 sets +0x68 to 1, selecting the English branch of 100DD550.
    sound.yes = stringAt(0x10256148);
    sound.no = stringAt(0x1025614c);
    sound.slash = stringAt(0x10256134);
    controls(sound, 4, 0x367664, 0x36766c);
    if (hasSound) {
        sound.title = stringAt(0x10253f44);
        // 101869A0 initializes the SOUND OPTIONS rows.
        constexpr uint32_t rowPointers[] = {
            0x372538, 0x186a5f, 0x186a6f, 0x186a7f, 0x186a8f,
            0x186a9f, 0x186ab9, 0x186ac9, 0x186ad9};
        optionRows(sound, rowPointers, 5);
        strings(sound.percent, 0x376f64, false);
        sound.scale = {stringAt(0x10253f58), stringAt(0x10253f60)};
        sound.phase = {stringAt(0x10253f68), stringAt(0x10253f70)};
        // 100D17F0 selects the first four groups.
        controls(sound, 0, 0x36705c, 0x367074);
        controls(sound, 1, 0x367064, 0x367088, 2);
        controls(sound, 2, 0x36705c, 0x3670a8, 5);
        controls(sound, 3, 0x36706c, 0x367094);
    }
    if (hasGame) {
        auto &game = result.game;
        game.title = stringAt(0x102554a4);
        game.clockWarning = stringAt(0x102554b8);
        // 10185C60 initializes the GAME OPTIONS rows.
        constexpr uint32_t rowPointers[] = {
            0x37231c, 0x185d49, 0x185d63, 0x185d7d, 0x185d93, 0x185dad,
            0x185dc7, 0x185de1, 0x185e05, 0x185e25, 0x185e3f, 0x185e76};
        optionRows(game, rowPointers, 8);
        strings(game.rounds, 0x376eb0, false);
        strings(game.continuations, 0x376ec4, false);
        strings(game.onOff, 0x376ee0, false);
        // 100D7AE7 indexes by the setting at +0xD0. 100651E0 only supplies the default.
        strings(game.languages, 0x377d40, false);
        // 100D7040 selects adjustment for rows 0..7 and execution for rows 9..11.
        controls(game, 0, 0x367478, 0x367488);
        controls(game, 1, 0x367480, 0x36749c);
    }
    return result;
}
// Reference fixture for callers without a module. A real scene consumes
// OriginalTestContent from the verified PE, including mutable flag copies.
std::vector<OriginalTestEntry> originalTestEntries(unsigned region) {
    if (region > 3) throw std::invalid_argument("original TEST region outside table");
    std::vector<OriginalTestEntry> result{{39,"I/O CHECK"},{44,"SCREEN CHECK"},
        {45,"COLOR CHECK"},{46,"ROM CHECK"},{47,"IC CARD CHECK"},{63,"SOUND OPTIONS"},
        {64,"GAME OPTIONS"},{53,"COIN OPTIONS"}};
    if (region == 0) result.push_back({54,"ECOMODE OPTIONS"});
    for (auto entry : {OriginalTestEntry{48,"NETWORK OPTIONS"},{51,"BOOKKEEPING"},{52,"CLOCK"}})
        result.push_back(entry);
    if (region == 0) result.push_back({55,"VIRTUAL COIN"});
    for (auto entry : {OriginalTestEntry{66,"ALL FACTORY SETTINGS"},{65,"SYSTEM INFORMATION"},
        {std::numeric_limits<int32_t>::min(),""},{-4,"EVENT MODE"},{-5,"GAME MODE"}})
        result.push_back(entry);
    return result;
}
void updateOriginalTestExitFlags(std::vector<OriginalTestEntry> &entries, bool blocked, uint16_t mode) {
    auto game = std::find_if(entries.begin(),entries.end(),[](const auto &e){return e.scene == -5;});
    auto event = std::find_if(entries.begin(),entries.end(),[](const auto &e){return e.scene == -4;});
    if (game == entries.end() || event == entries.end()) throw std::invalid_argument("TEST exit entries absent");
    game->flags = blocked ? game->flags | 2u : game->flags & ~2u;
    event->flags = !blocked && mode == 1 ? event->flags & ~2u : event->flags | 2u;
}
OriginalTestDecision updateOriginalTestMenu(const std::vector<OriginalTestEntry> &entries,
    int32_t &selected, uint32_t pressed, uint32_t repeated) {
    if (selected < 0 || size_t(selected) >= entries.size()) throw std::invalid_argument("invalid TEST selection");
    if (pressed & 0x30) {
        const auto scene = entries[size_t(selected)].scene;
        if (scene == -5 || scene == -4) return {OriginalTestAction::exit,0,scene == -4};
        return {OriginalTestAction::enterScene,scene,false};
    }
    const int32_t direction = repeated & 0x42 ? 1 : repeated & 1 ? -1 : 0;
    if (!direction) return {};
    // Original valid tables have selectable rows. Bound malformed inputs instead
    // of reproducing the original infinite scan; never silently choose a row.
    for (size_t i = 0; i < entries.size(); ++i) {
        selected += direction;
        if (selected >= int32_t(entries.size())) selected = 0;
        else if (selected < 0) selected = int32_t(entries.size()) - 1;
        const auto &entry = entries[size_t(selected)];
        if (entry.scene != std::numeric_limits<int32_t>::min() && !(entry.flags & 3)) return {};
    }
    throw std::invalid_argument("TEST table has no selectable row");
}
OriginalTestDecision updateOriginalTestMenu(const std::vector<OriginalTestEntry> &entries,
                                            int32_t &selection, const OriginalControlTable &table,
                                            const OriginalCabinetInput::Frame &frame) {
    const auto masks = frame.testKeys(table.mainMenuEnabled);
    return updateOriginalTestMenu(entries, selection, masks.pressed, masks.repeated);
}
} // namespace rb
