#include "rb/OriginalTestShopName.hpp"
#include "rb/Assets.hpp"
#include <algorithm>
#include <cstring>

namespace rb {
namespace {
constexpr uint32_t titleAddress = 0x102540a8, subtitleAddress = 0x102540b8,
                   helpAddress = 0x103670c8;
constexpr uint32_t menu = 0x100d3400, picker = 0x100d3650, warning = 0x100d3370;
constexpr unsigned cursor = 128, column = 132, row = 136, cellX = 140, cellY = 144, scroll = 148;
constexpr unsigned pageData = 152, pageBytes = 840, columns = 25, visibleRows = 17;

uint32_t word(const uint8_t *p) {
    uint32_t value;
    std::memcpy(&value, p, sizeof(value));
    return value;
}
void put(uint8_t *p, uint32_t value) {
    std::memcpy(p, &value, sizeof(value));
}
bool trail(uint8_t b) {
    return b >= 0x40 && b <= 0xfc && b != 0x7f;
}
bool validPairs(const std::string &text) {
    if (text.empty() || text.size() % 2)
        return false;
    for (size_t i = 0; i < text.size(); i += 2) {
        const auto lead = uint8_t(text[i]);
        if (!((lead >= 0x81 && lead <= 0x9f) || (lead >= 0xe0 && lead <= 0xfc)) ||
            !trail(uint8_t(text[i + 1])))
            return false;
    }
    return true;
}
unsigned pageLength(const uint8_t *scene) {
    const auto *first = scene + pageData;
    const auto *end = std::find(first, first + pageBytes + 1, 0);
    if (end == first + pageBytes + 1 || (end - first) % 2)
        throw Error("Invalid SHOP NAME character page");
    return unsigned(end - first) / 2;
}
} // namespace

OriginalTestShopNameContent OriginalTestShopName::read(const Bytes &module) {
    const auto text = [&](uint32_t va, size_t limit = 128) {
        if (va < 0x10000000)
            throw Error("Invalid SHOP NAME text address");
        return cstring(module, gameTableOffset(module, va - 0x10000000, limit), limit);
    };
    OriginalTestShopNameContent out;
    out.title = text(titleAddress);
    out.subtitle = text(subtitleAddress);
    out.invalidName = text(0x102540cc);
    out.underline = text(0x102540ec, 3);
    out.down = text(0x10254518, 3);
    out.up = text(0x1025451c, 3);
    if (out.title.empty() || out.subtitle.empty() || !validPairs(out.invalidName) ||
        !validPairs(out.underline) || !validPairs(out.down) || !validPairs(out.up))
        throw Error("Invalid SHOP NAME labels");

    Reader controls(module, gameTableOffset(module, 0x3670c0, 24));
    for (unsigned i = 0; i < 5; ++i) {
        const auto flag = controls.u8();
        if (flag > 1)
            throw Error("Invalid SHOP NAME button flag");
        out.mask |= flag << i;
    }
    controls.skip(3);
    for (auto &line : out.help) {
        line = text(controls.u32());
        if (line.empty())
            throw Error("Missing SHOP NAME instruction");
    }
    if (controls.u32() || out.mask != 31)
        throw Error("Invalid SHOP NAME controls");
    Reader rows(module, gameTableOffset(module, 0x3670d8, 15 * 4));
    for (unsigned i = 0; i < out.rows.size(); ++i) {
        out.rows[i] = text(rows.u32());
        if (i < 10 ? out.rows[i].size() != 10 : !validPairs(out.rows[i]))
            throw Error("Invalid SHOP NAME row");
    }

    // 100D2CA0 starts each page with kana variants. Walking backwards keeps
    // the next nonblank kanji boundary across the two gaps in the Y row.
    const auto kana = gameTableOffset(module, 0x375d08, 50 * 4);
    const auto kanji = gameTableOffset(module, 0x375dd0, 50 * 4);
    unsigned stop = 0x9873;
    for (unsigned i = 50; i-- > 0;) {
        auto &page = out.pages[i];
        page = text(Reader(module, kana + 4 * i).u32());
        const auto start = text(Reader(module, kanji + 4 * i).u32(), 3);
        const auto key = out.rows[i / 5].substr(2 * (i % 5), 2);
        const bool gap = i == 38 || i == 39;
        if (gap && (key != "  " || !page.empty()))
            throw Error("Invalid SHOP NAME kana gap");
        if (!gap && (!validPairs(page) || page.compare(0, 2, key)))
            throw Error("Invalid SHOP NAME kana");
        if (gap || i > 45) {
            if (start != "  ")
                throw Error("Invalid SHOP NAME kanji gap");
            continue;
        }
        if (!validPairs(start))
            throw Error("Invalid SHOP NAME kanji boundary");
        const unsigned first = (unsigned(uint8_t(start[0])) << 8) | uint8_t(start[1]);
        if (first < 0x889f || first >= stop || (!i && first != 0x889f))
            throw Error("Invalid SHOP NAME kanji range");
        for (unsigned code = first; code < stop; ++code) {
            if (trail(uint8_t(code))) {
                page.push_back(char(code >> 8));
                page.push_back(char(code & 0xff));
            }
        }
        if (page.size() > pageBytes)
            throw Error("Oversized SHOP NAME page");
        stop = first;
    }
    // 100D2C50 and 100D2C00 copy these two lists verbatim.
    out.pages[50] = text(0x102543c0, 125);
    out.pages[51] = text(0x10254440, 215);
    if (out.pages[50].size() != 124 || out.pages[51].size() != 214 || !validPairs(out.pages[50]) ||
        !validPairs(out.pages[51]))
        throw Error("Invalid SHOP NAME character lists");
    return out;
}

OriginalTestShopName::OriginalTestShopName(const OriginalTestShopNameContent &content,
                                           const OriginalControlTable &controls,
                                           std::array<char, 25> &name)
    : content_(content), controls_(controls), name_(name) {
    if (content.title.empty() || content.subtitle.empty() || content.mask != 31)
        throw Error("Missing SHOP NAME binding");
}

void OriginalTestShopName::initialize(uint8_t *scene, uint8_t *callback) {
    if (scene_ || !scene || !callback)
        throw Error("Invalid SHOP NAME owner");
    const auto end = std::find(name_.begin(), name_.end(), '\0');
    if (end == name_.end())
        throw Error("Unterminated SHOP NAME buffer");
    scene_ = scene;
    callback_ = callback;
    buttons_ = {};
    put(scene_ + 52, 0);
    put(scene_ + 72, titleAddress);
    put(scene_ + 76, subtitleAddress);
    put(scene_ + 80, 0);
    put(scene_ + 84, helpAddress);
    put(scene_ + 88, 0);
    put(scene_ + 92, 0);
    put(scene_ + 96, 0);
    put(scene_ + 100, 2);
    put(scene_ + 104, 1);
    // 100D3A10 / 100D3A70. Scene 48 already copied the name into its child buffer.
    std::memset(scene_ + cursor, 0, pageData + pageBytes + 1 - cursor);
    put(scene_ + cursor, std::min(11u, unsigned(end - name_.begin()) / 2));
    std::memset(callback_ + 8, 0, 60);
    put(callback_ + 8, menu);
    callback_[49] = 1;
    loadPage();
}

void OriginalTestShopName::exit() {
    scene_ = callback_ = nullptr;
}

void OriginalTestShopName::loadPage() {
    const auto y = word(scene_ + row);
    if (y >= 12) {
        scene_[pageData] = 0;
        return;
    }
    const auto index = y < 10 ? 5 * y + word(scene_ + column) : 50 + (y - 10);
    const auto &page = content_.pages.at(index);
    if (page.empty() || page.size() > pageBytes || page.size() % 2)
        throw Error("Invalid SHOP NAME page size");
    std::memcpy(scene_ + pageData, page.c_str(), page.size() + 1);
}

void OriginalTestShopName::queue(uint32_t handler) {
    put(callback_ + 32, handler);
    put(callback_ + 36, 0);
    put(callback_ + 44, 0);
    callback_[48] = 1;
}

// 100D2E40 / 100D2F00 keep the cursor on slot 11 when the name is full.
void OriginalTestShopName::insert(const char *pair) {
    const auto i = word(scene_ + cursor);
    if (i >= 12)
        return;
    name_[2 * i] = pair[0];
    name_[2 * i + 1] = pair[1];
    name_[2 * i + 2] = 0;
    if (i < 11)
        put(scene_ + cursor, i + 1);
}

void OriginalTestShopName::erase() {
    auto i = word(scene_ + cursor);
    if (i >= 12)
        throw Error("Invalid SHOP NAME cursor");
    // 100D2E00 backs up only if both bytes of the current slot are clear.
    if (i && !name_[2 * i] && !name_[2 * i + 1])
        put(scene_ + cursor, --i);
    name_[2 * i] = name_[2 * i + 1] = 0;
}

bool OriginalTestShopName::select(OriginalCabinetInput::Masks keys) {
    // 100D3400 moves vertically, then horizontally, then handles a fresh press.
    const auto oldX = word(scene_ + column), oldY = word(scene_ + row);
    auto x = oldX, y = oldY;
    const auto blank = [&] { return y < 10 && content_.rows[y].compare(2 * x, 2, "  ") == 0; };
    if (keys.repeated & 3) {
        do {
            y = (y + (keys.repeated & 1 ? 14 : 1)) % 15;
        } while (blank());
    }
    if (y < 10 && (keys.repeated & 12)) {
        do {
            x = (x + (keys.repeated & 4 ? 4 : 1)) % 5;
        } while (blank() && x != oldX);
    }
    if (x != oldX || y != oldY) {
        put(scene_ + column, x);
        put(scene_ + row, y);
        loadPage();
    }
    if (!(keys.pressed & 0x30))
        return false;
    if (y < 12)
        queue(picker);
    else if (y == 12)
        insert("\x81\x40");
    else if (y == 13)
        erase();
    else if (name_[0])
        return true;
    else
        queue(warning);
    return false;
}

void OriginalTestShopName::pick(OriginalCabinetInput::Masks keys) {
    // 100D3650 clamps vertical movement at the current column. Horizontal
    // movement wraps within the occupied cells of the current row.
    const unsigned count = pageLength(scene_);
    auto x = word(scene_ + cellX), y = word(scene_ + cellY), top = word(scene_ + scroll);
    if (x >= columns || y > count / columns || y * columns + x >= count || top > y)
        throw Error("Invalid SHOP NAME character selection");
    if (keys.repeated & 1) {
        if (y)
            --y;
        if (y < top)
            --top;
    } else if (keys.repeated & 2) {
        if ((y + 1) * columns + x < count)
            ++y;
        if (y - top >= visibleRows)
            ++top;
    }
    const auto width = std::min(columns, count - y * columns);
    if (keys.repeated & 4)
        x = (x + width - 1) % width;
    else if (keys.repeated & 8)
        x = (x + 1) % width;
    if (keys.pressed & 0x30) {
        insert(reinterpret_cast<const char *>(scene_ + pageData + 2 * (y * columns + x)));
        queue(menu);
        x = y = top = 0;
    }
    put(scene_ + cellX, x);
    put(scene_ + cellY, y);
    put(scene_ + scroll, top);
}

OriginalTestDecision OriginalTestShopName::update(const OriginalCabinetInput::Frame &frame,
                                                  bool /*resume*/) {
    if (!scene_)
        throw Error("Inactive SHOP NAME update");
    // 100D3620 always runs the base input pass, including during the warning.
    const auto keys = buttons_.update(frame, controls_, content_.mask);
    put(scene_ + 52, word(scene_ + 52) + 1);
    auto *c = callback_;
    // 1000DEC0 installs the queued member function and step before dispatch.
    if (word(c + 32)) {
        put(c + 16, word(c + 8));
        put(c + 20, word(c + 12));
        put(c + 8, word(c + 32));
        put(c + 12, word(c + 36));
        put(c + 32, 0);
        put(c + 36, 0);
        put(c + 52, 0);
        put(c + 60, 0);
    }
    if (c[48]) {
        put(c + 40, word(c + 44));
        c[48] = 0;
        put(c + 56, 0);
        put(c + 64, 0);
    }
    const auto handler = word(c + 8);
    if (!handler || !c[49])
        return {};
    bool leave = false;
    if (handler == menu)
        leave = select(keys);
    else if (handler == picker)
        pick(keys);
    else if (handler == warning) {
        // 100D3370 still prints the warning on tick 60, before queuing the menu.
        if (int32_t(word(c + 56)) >= 60)
            queue(menu);
    } else {
        throw Error("Unknown SHOP NAME callback");
    }
    put(c + 52, word(c + 52) + 1);
    put(c + 56, word(c + 56) + 1);
    return leave ? OriginalTestDecision{OriginalTestAction::exit} : OriginalTestDecision{};
}

void OriginalTestShopName::draw(OriginalProcesses::Draw &out) const {
    if (!scene_)
        throw Error("Inactive SHOP NAME draw");
    constexpr uint32_t white = UINT32_MAX, red = 0xffff0000u;
    const auto label = [&](int x, int y, uint32_t color, const std::string &text,
                           bool center = false) {
        out.labels.push_back({x, y, color, text, center});
    };
    const auto handler = word(callback_ + 8);
    if (handler == warning)
        label(384, 1190, white, content_.invalidName, true);
    label(384, 16, white, content_.title, true);
    label(384, 34, white, content_.subtitle, true);
    for (unsigned i = 0; i < content_.help.size(); ++i)
        label(384, 1218 + 18 * i, white, content_.help[i], true);
    for (unsigned i = 0; i < controls_.buttons.size(); ++i) {
        if (content_.mask & (1u << i)) {
            const auto &b = controls_.buttons[i];
            out.sprites.push_back({b.sprite, b.x, b.y, 17});
        }
    }

    // 100D3140 keeps the selected category red even while picking a character.
    const auto x = word(scene_ + column), y = word(scene_ + row);
    for (unsigned i = 0; i < 10; ++i)
        for (unsigned j = 0; j < 5; ++j)
            label(21 + 16 * j, 142 + 16 * i, i == y && j == x ? red : white,
                  content_.rows[i].substr(2 * j, 2));
    for (unsigned i = 10; i < 14; ++i)
        label(21, 318 + 16 * (i - 10), i == y ? red : white, content_.rows[i]);
    label(21, 398, y == 14 ? red : white, content_.rows[14]);

    // 100D37C0 tests the installed callback, not a pending transition.
    if (y < 12) {
        const auto count = pageLength(scene_), top = word(scene_ + scroll);
        const auto selected = word(scene_ + cellY) * columns + word(scene_ + cellX);
        const bool active = handler == picker && !word(callback_ + 12);
        const auto *page = reinterpret_cast<const char *>(scene_ + pageData);
        for (unsigned i = 0; i < visibleRows * columns; ++i) {
            const unsigned index = top * columns + i;
            if (index >= count)
                break;
            label(177 + 18 * (i % columns), 130 + 18 * (i / columns),
                  active && index == selected ? red : white, std::string(page + index * 2, 2));
        }
        if (word(callback_ + 56) / 30 % 2 == 0) {
            if ((top + visibleRows) * columns < count)
                label(377, 446, white, content_.down);
            if (top)
                label(377, 112, white, content_.up);
        }
    }

    // 100D3000 prints a two-byte C string and then the underline at the same position.
    for (unsigned i = 0; i < 12; ++i) {
        const auto color = word(scene_ + cursor) == i ? red : white;
        const auto *pair = name_.data() + 2 * i;
        label(177 + 18 * i, 472, color, std::string(pair, std::find(pair, pair + 2, '\0')));
        label(177 + 18 * i, 472, color, content_.underline);
    }
}
} // namespace rb
