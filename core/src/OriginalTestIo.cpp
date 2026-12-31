#include "rb/OriginalTestIo.hpp"
#include <cstring>

namespace rb {
namespace {
uint32_t word(const uint8_t *p) {
    uint32_t value;
    std::memcpy(&value, p, 4);
    return value;
}
void put(uint8_t *p, uint32_t value) {
    std::memcpy(p, &value, 4);
}
// 1005B230 and 1005AF60 terminate at an unavailable physical output.
// Preserve every desired group, pole mask and scaled RGB value in order.
using Rgb = std::array<uint8_t, 3>;
void request(OriginalProcesses::State &s, uint32_t group, uint32_t poles, Rgb rgb) {
    if (s.lampRequestCount >= s.lampRequests.size())
        throw Error("Lamp request overflow");
    s.lampRequests[s.lampRequestCount++] = {group, poles, rgb};
    s.physicalIoUnavailable = true;
}
void all(OriginalProcesses::State &s, Rgb rgb) {
    request(s, 0, 0x3ffff, rgb);
    for (uint32_t i = 1; i <= 4; ++i)
        request(s, i, 0, rgb);
}
struct Lamps {
    const OriginalTestContent::Io::Lamps &data;
    uint8_t *p;
    OriginalProcesses::State &s;
    void single(uint32_t index, uint32_t poles = 0x3ffff) {
        const auto group = data.groups.at(index);
        Rgb rgb{};
        rgb[index % 3] = 127;
        request(s, group, group ? 0 : poles, rgb);
        std::memset(p + 144, 0, 15);
        p[144 + index] = 1;
    }
    void white() {
        all(s, {127, 127, 127});
        std::memset(p + 144, 1, 15);
    }
    void select(uint32_t mode) {
        put(p + 132, mode);
        if (mode == 0) {
            white();
            return;
        }
        if (mode <= 2) {
            if (mode == 2)
                put(p + 128, 0);
            put(p + 136, 0);
            put(p + 140, 0);
        }
        all(s, {});
        // 100D6930 submits pole zero before the regular scroll update.
        // Both writes target the same single bit on the entry tick.
        single(mode <= 2 ? 0 : mode - 3, mode == 2 ? 1u : 0x3ffffu);
    }
    void advance(uint32_t repeat) {
        uint32_t mode = word(p + 132);
        if (repeat & 0x43) {
            mode = (mode + ((repeat & 0x42) ? 1 : 17)) % 18;
            select(mode);
        }
        if (mode != 1 && mode != 2)
            return;
        const auto elapsed = word(p + 136);
        put(p + 136, elapsed + 1);
        uint32_t index = word(p + 140);
        if (mode == 1) {
            // 100D69E0 tests the previous tick. The sixteenth phase is white.
            if (int32_t(elapsed) <= 48)
                return;
            index = (index + 1) % 16;
            put(p + 136, 0);
            put(p + 140, index);
            if (index == 15)
                white();
            else {
                all(s, {});
                single(index);
            }
        } else {
            // 100D67A0 resubmits even on ticks without a position change.
            auto position = word(p + 128);
            if (int32_t(elapsed) > 20) {
                put(p + 136, 0);
                if (++position == 18) {
                    position = 0;
                    index = (index + 1) % 3;
                    put(p + 140, index);
                }
                put(p + 128, position);
            }
            single(index, 1u << position);
        }
    }
};
} // namespace
uint8_t OriginalTestIo::mask(uint32_t id) const {
    if (id == menu)
        return content_.menuMask;
    if (id == lamp)
        return content_.lamps.mask;
    return id == output ? content_.outputMask : 0;
}
const OriginalTestIo::Factory *OriginalTestIo::lookup(uint32_t id) {
    static constexpr Factory records[] = {{menu, 0x100022f0, 136, 0x10291104},
                                          {input, 0x10002380, 140, 0x10290f84},
                                          {lamp, 0x10002410, 160, 0x10291004},
                                          {output, 0x100024f0, 128, 0x10291084}};
    for (const auto &row : records)
        if (id == row.id)
            return &row;
    return nullptr;
}
void OriginalTestIo::initialize(uint32_t id, uint8_t *p, OriginalProcesses::State &s) {
    s.ioPage = id;
    if (id == menu) {
        // 1016E5B0 includes the exit sentinel in the selectable count.
        put(p + 128, uint32_t(content_.entries.size()));
        put(p + 132, 0);
        resumed_ = false;
    } else if (id == lamp) {
        s.ioKeys.pressed = 0; // 100DD7C0 leaves the previous repeat mask intact.
        Lamps{content_.lamps, p, s}.select(0);
    } else {
        // 1016ECB0 / 1016E820 write the watch byte even when 12479034 is null.
        s.ioWatch = true;
        s.physicalIoUnavailable = true;
        if (id == input)
            put(p + 128, 0);
    }
}
OriginalTestDecision OriginalTestIo::update(uint32_t id, uint8_t *p,
                                            const OriginalCabinetInput::Frame &frame, bool resume,
                                            OriginalProcesses::State &s) {
    const auto previous = s.ioKeys;
    auto &keys = s.ioKeys;
    if (resume) buttons_ = {};
    keys = buttons_.update(frame, controls_, mask(id));
    put(p + 52, word(p + 52) + 1);
    constexpr OriginalTestDecision leave{OriginalTestAction::exit, 0, false};
    if (id == lamp) {
        // 100D6C40 handles the prior switch state before calling 100DCF60.
        Lamps{content_.lamps, p, s}.advance(previous.repeated);
        return previous.pressed & 0x30 ? leave : OriginalTestDecision{};
    }
    if (id == menu) {
        if (resume) {
            keys.pressed = 0;
            resumed_ = true;
            s.ioPage = menu;
        }
        auto selected = word(p + 132);
        const auto n = word(p + 128);
        if (n != content_.entries.size() || selected >= n)
            throw Error("Invalid I/O selection");
        if (keys.pressed & 0x30) {
            const auto child = content_.entries[selected].scene;
            if (child == INT32_MAX)
                return leave;
            return {OriginalTestAction::enterScene, child, false};
        }
        const auto delta = keys.repeated & 0x42 ? 1u : keys.repeated & 1 ? n - 1 : 0u;
        if (!delta)
            return {};
        for (uint32_t i = 0; i < n; ++i) {
            selected = (selected + delta) % n;
            if (content_.entries[selected].scene != INT32_MIN) {
                put(p + 132, selected);
                return {};
            }
        }
        throw Error("No selectable I/O entry");
    }
    const bool leaveChord = (keys.held & 0x40) && (keys.pressed & 0x20);
    if (id == input) {
        // 1016E950: the reverse chord counts TEST edges, not held ticks.
        if ((keys.held & 0x20) && (keys.pressed & 0x40)) {
            const auto edges = word(p + 132) + 1;
            put(p + 132, edges);
            if (int32_t(edges) >= 5)
                p[136] = 1;
        }
        if (leaveChord)
            return leave;
        if (auto touch = frame.firstPanelPress()) {
            s.lastContact = *touch;
            return leave;
        }
    } else {
        if (leaveChord || (keys.pressed & 16))
            return leave;
        // 1016E660: without a driver the write is not performed. Count
        // requests for diagnostics, but do not latch a virtual blocker.
        if (keys.repeated & 0x2c)
            ++s.unavailableOutputRequests;
    }
    return {};
}
void OriginalTestIo::draw(uint32_t id, const uint8_t *p, OriginalProcesses::Draw &out) const {
    auto label = [&](int x, int y, const std::string &text, bool centered = false,
                     uint32_t color = UINT32_MAX) {
        out.labels.push_back({x, y, color, text, centered});
    };
    auto help = [&](const auto &lines) {
        int y = 1218;
        for (const auto &line : lines) {
            label(384, y, line, true);
            y += 18;
        }
    };
    const auto enabled = mask(id);
    if (id == menu) {
        label(384, 16, resumed_ ? content_.resumed : content_.title, true);
        help(content_.help);
        for (size_t i = 0; i < content_.entries.size(); ++i)
            label(70, 70 + 18 * int(i), content_.entries[i].label, false,
                  i == word(p + 132) ? 0xffff0000u : UINT32_MAX);
    } else if (id == lamp) {
        const auto &l = content_.lamps;
        label(384, 16, l.title, true);
        label(384, 34, l.subtitle, true);
        help(l.help);
        const auto mode = word(p + 132);
        for (unsigned i = 0; i < l.rows.size(); ++i) {
            const bool red = i < 4 ? i == mode : mode >= 3 && (mode - 3) / 3 + 4 == i;
            label(70, 70 + 18 * i, l.rows[i], false, red ? 0xffff0000u : UINT32_MAX);
        }
        for (unsigned i = 0; i < 3; ++i)
            label(460 + 45 * i, 124, l.channels[i], true);
        for (unsigned i = 0; i < 15; ++i) {
            const bool on = p[144 + i] != 0;
            label(460 + 45 * (i % 3), 142 + 18 * (i / 3), on ? l.on : l.off, true,
                  on ? 0xffff0000u : UINT32_MAX);
        }
    } else {
        label(384, 16, content_.base, true);
        label(384, 34, id == input ? content_.input : content_.output, true);
        if (id == input) {
            help(content_.inputHelp);
            for (unsigned i = 0; i < (p[136] ? 7u : 3u); ++i) {
                const int y = 70 + 18 * int(i + (i >= 3));
                label(70, y, content_.inputs[i]);
                label(460, y, content_.inputOff);
            }
        } else {
            help(content_.outputHelp);
            label(70, 88, content_.blocker);
            label(460, 88, content_.outputOff);
        }
    }
    for (size_t i = 0; i < controls_.buttons.size(); ++i)
        if (enabled & (1u << i)) {
            const auto &b = controls_.buttons[i];
            out.sprites.push_back({b.sprite, b.x, b.y, 17});
        }
}
void OriginalTestIo::exit(uint32_t id, OriginalProcesses::State &s) {
    if (id == lamp)
        all(s, {});
    if (id != menu)
        s.ioWatch = false;
    s.ioPage = 0;
}
} // namespace rb
