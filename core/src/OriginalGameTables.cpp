#include "rb/Assets.hpp"
#include "rb/OriginalGameData.hpp"
#include <algorithm>

namespace rb {
OriginalSoundTable OriginalSoundTable::read(const Bytes &pe) {
    OriginalSoundTable table;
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
    const uint32_t names[] = {0x10240704, 0x10240714, 0x10240724, 0x1024073c, 0x1024075c};
    const size_t capacities[] = {17, 25, 33, 33, 33};
    for (size_t i = 0; i < tables.names.size(); ++i)
        tables.names[i] = cstring(pe, table(names[i], capacities[i]), capacities[i]);
    Reader sizes(pe, table(0x10293870, 60));
    for (auto &n : tables.itemCounts)
        n = sizes.u32();
    // 100B0BF0 reads a byte at +20 from each of 66 24-byte records.
    Reader initial(pe, table(0x1024f778, 66 * 24));
    for (unsigned i = 0; i < 66; ++i) {
        const auto group = initial.u32(), index = initial.u32();
        initial.skip(12);
        if (initial.u8() && group < tables.itemCounts.size() && index < tables.itemCounts[group])
            tables.sessionItems.emplace_back(group, index);
        initial.skip(3);
    }
    Reader catalog(pe, table(0x101b4198, 556 * songs));
    for (auto &row : tables.catalog) {
        row.id = catalog.u32();
        catalog.skip(4);
        const auto excluded = catalog.u32();
        row.groups = catalog.u8();
        catalog.skip(435);
        row.sortKey = catalog.i32();
        catalog.skip(8);
        for (auto &level : row.levels)
            level = catalog.u8();
        catalog.skip(16);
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
