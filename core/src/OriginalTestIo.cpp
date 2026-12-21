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
} // namespace
const OriginalTestIo::Factory *OriginalTestIo::lookup(uint32_t id) {
    static constexpr Factory records[] = {{menu, 0x100022f0, 136, 0x10291104},
                                          {input, 0x10002380, 140, 0x10290f84},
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
    const uint8_t mask = id == menu ? content_.menuMask : id == output ? content_.outputMask : 0;
    auto keys = frame.testKeys(mask);
    put(p + 52, word(p + 52) + 1);
    constexpr OriginalTestDecision leave{OriginalTestAction::exit, 0, false};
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
    const auto mask = id == menu ? content_.menuMask : id == output ? content_.outputMask : 0;
    if (id == menu) {
        label(384, 16, resumed_ ? content_.resumed : content_.title, true);
        help(content_.help);
        for (size_t i = 0; i < content_.entries.size(); ++i)
            label(70, 70 + 18 * int(i), content_.entries[i].label, false,
                  i == word(p + 132) ? 0xffff0000u : UINT32_MAX);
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
        if (mask & (1u << i)) {
            const auto &b = controls_.buttons[i];
            out.sprites.push_back({b.sprite, b.x, b.y, 17});
        }
}
void OriginalTestIo::exit(uint32_t id, OriginalProcesses::State &s) {
    if (id != menu)
        s.ioWatch = false;
    s.ioPage = 0;
}
} // namespace rb
