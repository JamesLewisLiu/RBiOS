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
