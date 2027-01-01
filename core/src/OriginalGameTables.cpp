#include "rb/Assets.hpp"
#include "rb/OriginalTestNetwork.hpp"
#include "rb/OriginalTestNetworkCheck.hpp"
#include "rb/OriginalTestShopName.hpp"
#include "rb/OriginalTestBookkeeping.hpp"
#include "rb/OriginalTestClock.hpp"
#include "rb/OriginalTestSystemInfo.hpp"
#include "rb/OriginalGameData.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace rb {
OriginalSoundTable OriginalSoundTable::read(const Bytes &pe) {
    OriginalSoundTable table;
    auto gains = [&](auto &values,uint32_t rva) {
        const auto bytes = values.size()*sizeof(double);
        std::memcpy(values.data(),pe.data()+gameTableOffset(pe,rva,bytes),bytes);
        for (double v : values)
            if (!std::isfinite(v) || v < 0. || v > 1.) throw Error("Invalid cabinet gain table");
    };
    gains(table.attract,0x1a3120);
    gains(table.front,0x1a3178);
    gains(table.rear,0x1a3270);
    constexpr size_t stride = 81;
    Reader source(pe, gameTableOffset(pe, 0x1907fc, (effects * stride - 1) * 4));
    Reader flags(pe, gameTableOffset(pe, 0x1a3020, effects));
    for (uint32_t slot = 0; slot < effects; ++slot) {
        table.large[slot] = flags.u8();
        for (uint32_t v = 0; v < variations; ++v) {
            const auto ptr = source.u32();
            if (ptr < 0x10000000) throw Error("Invalid system sound name pointer");
            auto name = cstring(pe, gameTableOffset(pe, ptr - 0x10000000, 64), 64);
            if (name.empty() && v) continue;
            if (name.empty() || name == "." || name == ".." || name.find_first_of("/:\\") != std::string::npos)
                throw Error("Invalid system sound name");
            table.names.emplace(slot * variations + v, std::move(name));
        }
        if (slot + 1 < effects) source.skip(4);
    }
    return table;
}
OriginalGameTables OriginalGameTables::read(const Bytes &pe) {
    OriginalGameTables tables;
    // The caller checks the exact module digest. Section bounds and every
    // terminator are still checked here before decoding any variable list.
    const auto table = [&](uint32_t va, size_t n) {
        return gameTableOffset(pe, va - 0x10000000, n);
    };
    auto keys = [&](uint32_t address,auto &out) {
        Reader names(pe,table(address,4*out.size()));
        for (auto &key : out) {
            const auto ptr = names.u32();
            if (!ptr) continue; // The reduced boot fixture has no menu resources.
            if (ptr < 0x10000000) throw Error("Invalid menu texture pointer");
            key = cstring(pe,table(ptr,64),64);
        }
    };
    keys(0x1036c3e4,tables.menuTitles);
    keys(0x1036c414,tables.menuRounds);
    Reader menus(pe,table(0x10286508,24*tables.menuRows.size()));
    for (auto &row : tables.menuRows) {
        row = {menus.u32(),menus.u32(),menus.u32(),menus.u32(),menus.u32(),menus.u32()};
        if (row.title >= tables.menuTitles.size() || row.round > 1 || row.seconds > 99 ||
            row.level > 99 || row.warning > 1) throw Error("Invalid menu control row");
    }
    Reader styles(pe, table(0x1024d4d0,40));
    for (auto &row : tables.cardFonts.styles)
        for (auto &value : row) value = styles.u32();
    const auto readTexts = [&](uint32_t address, auto &texts) {
        Reader initialText(pe, table(address,16));
        for (auto &text : texts) {
            initialText.skip(4);
            Reader source(pe, table(initialText.u32(), 2));
            while (const auto ch = source.u16()) {
                if (text.size() >= 511) throw Error("Card font text exceeds field");
                text.push_back(char16_t(ch));
            }
        }
    };
    readTexts(0x1024cf50,tables.cardFonts.initial);
    readTexts(0x1024cf60,tables.cardFonts.cardError);
    readTexts(0x1024cf80,tables.cardFonts.intro[0]);
    readTexts(0x1024cf90,tables.cardFonts.intro[1]);
    readTexts(0x1024cfa0,tables.cardFonts.intro[2]);
    for (const auto id : OriginalProcesses::CardFonts::menuIds) {
        auto &entry = tables.cardFonts.menu[id];
        const auto address = 0x1024cf40u + 16*id;
        Reader descriptor(pe, table(address,16));
        entry.pool = descriptor.u32();
        if (entry.pool > 1) throw Error("Unsupported new card text pool");
        readTexts(address,entry.text);
    }
    // 100B2B50 walks all 103 rows for each requested resident group.
    Reader files(pe, table(0x103647f0, 103 * 16));
    for (size_t i = 0; i < 103; ++i) {
        const auto pointer = files.u32();
        if (pointer < 0x10000000) throw Error("Invalid resident name pointer");
        auto name = cstring(pe, table(pointer, 256), 256);
        if (name.empty() || name == "." || name == ".." || name.find_first_of("/:\\") != std::string::npos)
            throw Error("Invalid resident file name");
        tables.residents.push_back({std::move(name), files.u32(), files.u32(), files.u32()});
    }
    tables.sounds = OriginalSoundTable::read(pe);
    tables.wordRemovals = OriginalWordFilter::readRemovals(pe);
    tables.fonts = OriginalFontTables::read(pe);
    tables.processes = OriginalProcessTable::read(pe);
    tables.bootText = OriginalBootText::read(pe);
    tables.controls = OriginalControlTable::read(pe);
    tables.test = OriginalTestContent::read(pe);
    // Reduced launcher fixtures omit these factories. Read a page only
    // when the module actually registers its matching scene callback.
    for (const auto &row : tables.processes.rows) {
        if (row.id == OriginalTestNetwork::id && row.factory == OriginalTestNetwork::factory)
            tables.test.network = std::make_shared<OriginalTestNetworkContent>(OriginalTestNetwork::read(pe));
        if (row.id == OriginalTestNetworkCheck::id && row.factory == OriginalTestNetworkCheck::factory)
            tables.test.networkCheck = std::make_shared<OriginalTestNetworkCheckContent>(
                OriginalTestNetworkCheck::read(pe));
        if (row.id == OriginalTestShopName::id && row.factory == OriginalTestShopName::factory)
            tables.test.shopName = std::make_shared<OriginalTestShopNameContent>(
                OriginalTestShopName::read(pe));
        if (row.id == OriginalTestBookkeeping::id && row.factory == OriginalTestBookkeeping::factory)
            tables.test.bookkeeping = std::make_shared<OriginalTestBookkeepingContent>(
                OriginalTestBookkeeping::read(pe));
        if (row.id == OriginalTestClock::id && row.factory == OriginalTestClock::factory)
            tables.test.clock = std::make_shared<OriginalTestClockContent>(OriginalTestClock::read(pe));
        if (row.id == OriginalTestSystemInfo::id && row.factory == OriginalTestSystemInfo::factory)
            tables.test.systemInfo = std::make_shared<OriginalTestSystemInfoContent>(OriginalTestSystemInfo::read(pe));
    }
    const uint32_t names[] = {0x10240704, 0x10240714, 0x10240724, 0x1024073c, 0x1024075c};
    const size_t capacities[] = {17, 25, 33, 33, 33};
    for (size_t i = 0; i < tables.names.size(); ++i)
        tables.names[i] = cstring(pe, table(names[i], capacities[i]), capacities[i]);
    auto &panel = tables.playerPanel;
    panel.guest = cstring(pe,table(0x10247494,13),13);
    tables.friendPlayerName = cstring(pe,table(0x10240704,16),16);
    for (unsigned i = 0; i < panel.titles.size(); ++i) {
        const auto address = Reader(pe,table(0x101b06e4+28*i,4)).u32();
        if (address < 0x10000000) throw Error("Invalid player title address");
        panel.titles[i] = cstring(pe,table(address,64),64);
        tables.titleSides[i] = Reader(pe,table(0x101b06ec+28*i,4)).u32();
    }
    // 100AA3D0 counts rows tagged 1, not the size of the title label table.
    for (unsigned i = 0; i < 348; ++i)
        if (Reader(pe,table(0x10365078+20*i,4)).u32() == 1) ++tables.modeTitleCount;
    Reader levels(pe,table(0x10241bd8,99*12));
    for (unsigned i = 0; i < 99; ++i) {
        panel.experience[i] = levels.i32();
        panel.stats[i] = {levels.i32(),levels.i32()};
    }
    Reader equipment(pe,table(0x10240f18,136*24));
    for (unsigned i = 0; i < 136; ++i) {
        const auto group = equipment.u32(), slot = equipment.u32();
        equipment.skip(4);
        const auto hit = equipment.i32(), hp = equipment.i32();
        equipment.skip(4);
        if (group >= 9 && group <= 12 && slot < 34) panel.equipment[group-9][slot] = {hp,hit};
    }
    for (unsigned i = 0; i < 10; ++i) {
        panel.bonuses[i] = {Reader(pe,table(0x10242234+4*i,4)).i32(),
                            Reader(pe,table(0x1024225c+4*i,4)).i32()};
    }
    for (unsigned i = 0; i < 86; ++i) {
        Reader character(pe,table(0x101ae91c+36*i,8));
        const auto name = character.u32();
        if (name < 0x10000000) throw Error("Invalid unlock character name");
        tables.unlockCharacters[i] = cstring(pe,table(name,64),64);
        panel.properties[i] = character.u32();
    }
    tables.unlockTitleFormats = {cstring(pe,table(0x10279d78,184),184),
                                 cstring(pe,table(0x10279e30,116),116)};
    // 100ACC50 builds the seventeen skill colors from single-precision constants.
    constexpr unsigned palette[][3] = {
        {0x94,0x98,0x9c},{0x8c,0x90,0},{0x80,0x84,0x88},{0x78,0x7c,0},
        {0x78,0x74,0},{0,0x78,0x70},{0,0x6c,0x78},{0,0x68,0x78},
        {0,0x64,0x78},{0x60,0,0x78},{0x78,0x5c,0},
        {0x58,0x60,0},{0x50,0,0x54},{0x44,0x48,0x4c},
        {0x38,0x3c,0x40},{0x34,0x3c,0x38},{0x28,0x2c,0x30}
    };
    for (unsigned i = 0; i < std::size(palette); ++i) {
        panel.colors[i][3] = 1;
        for (unsigned j = 0; j < 3; ++j)
            if (palette[i][j]) panel.colors[i][j] = Reader(pe,table(0x10297100+palette[i][j],4)).f32();
    }
    // 100AE6B0 skips account-only records on the guest path.
    Reader unlocks(pe,table(0x102462e8,16*24));
    for (unsigned i = 0; i < 16; ++i) {
        const GuestUnlock entry{unlocks.u32(),unlocks.u32(),unlocks.u32(),unlocks.u32()};
        const auto flags = unlocks.u32();
        const auto group = unlocks.u32();
        if ((flags & 0xff00) || entry.phase >= 9 || entry.song >= songs) continue;
        if (entry.minimum >= Reader(pe,table(0x10234fe4+entry.phase*12,4)).u32()) continue;
        if (group != UINT32_MAX) throw Error("Unsupported grouped guest unlock");
        tables.guestUnlocks.push_back(entry);
    }
    for (unsigned i = 0; i < tables.modeInfoNames.size(); ++i) {
        const auto small = Reader(pe,table(0x1027c3b8+36*i,4)).u32();
        if (small < 0x10000000) throw Error("Invalid small mode texture pointer");
        tables.modeSmallNames[i] = cstring(pe,table(small,64),64);
        const auto ptr = Reader(pe,table(0x1027c3bc+i*36,4)).u32();
        if (ptr < 0x10000000) throw Error("Invalid mode info texture pointer");
        tables.modeInfoNames[i] = cstring(pe,table(ptr,64),64);
    }
    for (unsigned i = 0; i < tables.portraitCenters.size(); ++i) {
        Reader center(pe,table(0x101ae930+36*i,8));
        tables.portraitCenters[i] = {center.i32(),center.i32()};
    }
    for (unsigned i = 0; i < tables.areaLabels.size(); ++i) {
        const auto address = Reader(pe,table(0x10246fbc+16*i,4)).u32();
        if (address < 0x10000000) throw Error("Invalid area label pointer");
        tables.areaLabels[i] = cstring(pe,table(address,64),64);
    }
    tables.tutorialLabels = {cstring(pe,table(0x10282768,16),16),cstring(pe,table(0x10282778,12),12)};
    tables.tutorialSongTitle = cstring(pe,table(0x101b4198+435*556+56,128),128);
    // 10080AE0 reads one of 22 original opponent descriptors. The
    // tutorial uses entry 18, while 1015D4C0 chooses rows 0 through 15.
    for (unsigned i = 0; i < tables.opponents.size(); ++i) {
        Reader row(pe,table(0x10284fd0+24*i,24));
        if (row.u32() != i) throw Error("Invalid opponent descriptor");
        auto &opponent = tables.opponents[i];
        for (auto &label : opponent.text) {
            const auto ptr = row.u32();
            if (ptr < 0x10000000) throw Error("Invalid opponent label");
            label = cstring(pe,table(ptr,33),33);
        }
        opponent.character = row.u32();
        tables.cpuLevels[i] = row.u32();
    }
    tables.tutorialText = tables.opponents[18].text;
    tables.tutorialCharacter = tables.opponents[18].character;
    tables.tutorialTiming = Reader(pe,table(0x101b4198+556*435+464,4)).i32();
    Reader sizes(pe, table(0x10293870, 60));
    for (auto &n : tables.itemCounts)
        n = sizes.u32();
    // 100B0BF0 reads a byte at +20 from each of 66 24-byte records.
    Reader initial(pe, table(0x1024f778, 66 * 24));
    for (unsigned i = 0; i < 66; ++i) {
        const auto group = initial.u32(), index = initial.u32();
        initial.skip(8);
        const auto icon = initial.u32();
        if (group < tables.itemCounts.size() && index < tables.itemCounts[group] && icon) {
            if (icon < 0x10000000) throw Error("Invalid item icon address");
            auto &names = tables.unlockIcons[group];
            names.resize(tables.itemCounts[group]);
            names[index] = cstring(pe,table(icon,64),64);
        }
        if (initial.u8() && group < tables.itemCounts.size() && index < tables.itemCounts[group])
            tables.sessionItems.emplace_back(group, index);
        initial.skip(3);
    }
    // The jacket resolver uses the catalog index, including rows whose ID differs.
    tables.unlockSongs.resize(songs);
    auto readAwards = [&](uint32_t address,auto &rules) {
        Reader input(pe,table(address,16*rules.size()));
        for (auto &rule : rules)
            for (auto &field : rule) field = input.u32();
    };
    readAwards(0x101b3088,tables.groupAwards);
    readAwards(0x101b30d8,tables.collectionAwards);
    readAwards(0x101b3118,tables.characterAwards);
    for (unsigned i = 0; i < songs; ++i) {
        const auto address = 0x101b4198+556*i;
        auto &entry = tables.unlockSongs[i];
        entry.name = cstring(pe,table(address+56,128),128);
        entry.artist = cstring(pe,table(address+184,128),128);
        // 1008DA90 uses this field even for a song outside the license list.
        entry.previewStem = cstring(pe,table(address+517,32),32);
        entry.chartStem = cstring(pe,table(address+485,32),32);
        entry.timing = Reader(pe,table(address+464,4)).i32();
        for (unsigned j = 0; j < 4; ++j) entry.audioSuffix[j] = pe.at(table(address+549+j,1));
        for (unsigned j = 0; j < 4; ++j)
            entry.jacket[j] = cstring(pe,table(address+320+32*j,32),32);
    }
    Reader limits(pe,table(0x102924e0,84));
    for (auto &tier : tables.selectionLimits)
        for (auto &limit : tier) limit = limits.i32();
    // 101054F0 consumes twelve entries and then nine before the sentinel.
    for (unsigned i = 0; i < tables.composerSongs.size(); ++i) {
        tables.composerSongs[i] = Reader(pe,table(0x10275448+i*4,4)).u32();
        tables.composerDifficulties[i] = Reader(pe,table(0x102754a8+i*4,4)).u32();
    }
    Reader selection(pe,table(0x10365074,20*tables.selectionRules.size()));
    for (auto &rule : tables.selectionRules) {
        rule.month = selection.i32();
        rule.type = selection.u32();
        selection.skip(12);
    }
    Reader catalog(pe, table(0x101b4198, 556 * songs));
    Reader skills(pe,table(0x102427c0,16*songs));
    for (auto &row : tables.catalog) {
        for (auto &rate : row.skillRates) rate = skills.i32();
        row.id = catalog.u32();
        row.series = catalog.u32();
        const auto excluded = catalog.u32();
        row.availability = excluded;
        row.groups = catalog.u8();
        catalog.skip(299);
        row.titleImage = catalog.i32();
        row.artistImage = catalog.i32();
        catalog.skip(128);
        row.sortKey = catalog.i32();
        row.artistSortKey = catalog.i32();
        row.minimumBpm = catalog.i16();
        row.maximumBpm = catalog.i16();
        for (auto &level : row.levels)
            level = catalog.u8();
        catalog.skip(4);
        row.countsForScore = catalog.u8() != 0;
        catalog.skip(3);
        row.releasedAt = catalog.u32();
        catalog.skip(4);
        row.category = catalog.u32();
        row.fourth = catalog.u8() != 0;
        catalog.skip(32);
        const auto stem = catalog.take(39);
        if (!excluded) {
            const auto end = std::find(stem.begin(),stem.end(),0);
            if (end == stem.end()) throw Error("Unterminated song license stem");
            row.licenseStem.assign(stem.begin(),end);
        }
    }
    // 1008EA40 binds the record at 102349C4. Keep its pointed-to text as
    // owned bytes; the source pointer must never become a native pointer.
    Reader shop(pe, table(0x102349c4, 40));
    for (auto &n : tables.shop.fields)
        n = shop.u32();
    const auto label = shop.u32();
    if (label != 0x102349b0)
        throw Error("Unexpected item shop label binding");
    tables.shop.label = cstring(pe, table(label, 20), 20);
    // The three delimited tables have different signed sentinel fields.
    const auto list = [&](uint32_t first, uint32_t end, size_t stride, auto decode) {
        Reader in(pe, table(first, end - first));
        for (size_t i = 0; i < (end - first) / stride; ++i) {
            const auto start = in.position();
            if (!decode(in))
                return;
            if (in.position() != start + stride)
                throw Error("Invalid music table entry size");
        }
        throw Error("Unterminated music table");
    };
    list(0x102af7b0, 0x1034fa04, 12, [&](Reader &r) {
        auto slot = r.u8();
        if (slot >= 128)
            return false;
        r.skip(1);
        auto song = r.u16();
        auto mode = r.u8();
        r.skip(1);
        tables.values.push_back({song, r.u16(), mode, slot, r.u32()});
        return true;
    });
    list(0x10363a10, 0x103643f8, 4, [&](Reader &r) {
        auto song = r.i16();
        if (song < 0)
            return false;
        tables.aliases.emplace_back(uint16_t(song), r.u16());
        return true;
    });
    list(0x1034fa08, 0x10363a10, 38, [&](Reader &r) {
        auto song = r.i16();
        if (song < 0)
            return false;
        Chart c{};
        c.song = uint16_t(song);
        c.mode = r.u8();
        r.skip(1);
        for (auto &n : c.numbers)
            n = r.i16();
        for (auto &b : c.label)
            b = r.u8();
        tables.charts.push_back(c);
        return true;
    });
    return tables;
}
} // namespace rb
