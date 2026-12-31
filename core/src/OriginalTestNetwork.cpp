#include "rb/OriginalTestNetwork.hpp"
#include "rb/Assets.hpp"
#include <algorithm>
#include <cstring>

namespace rb {
namespace {
constexpr uint32_t menuHandler = 0x100d3da0, saveHandler = 0x100d4730, exitHandler = 0x100d4410;
constexpr unsigned original = 128, edit = 160, selected = 196, nameSize = 25;
constexpr int32_t destinations[] = {INT32_MIN, 50,        INT32_MIN, 49,
                                    INT32_MIN, INT32_MIN, INT32_MIN, INT32_MIN};
uint32_t word(const uint8_t *p) {
    uint32_t value;
    std::memcpy(&value, p, sizeof(value));
    return value;
}
void put(uint8_t *p, uint32_t value) {
    std::memcpy(p, &value, sizeof(value));
}
} // namespace

OriginalTestNetworkContent OriginalTestNetwork::read(const Bytes &module) {
    const auto text = [&](uint32_t va) {
        if (va < 0x10000000)
            throw Error("Invalid NETWORK OPTIONS text address");
        return cstring(module, gameTableOffset(module, va - 0x10000000, 128), 128);
    };
    const auto instructions = [&](uint32_t rva, auto &lines) {
        Reader r(module, gameTableOffset(module, rva, 28));
        uint8_t mask = 0;
        for (unsigned i = 0; i < 5; ++i) {
            const auto flag = r.u8();
            if (flag > 1)
                throw Error("Invalid NETWORK OPTIONS button flag");
            mask |= flag << i;
        }
        r.skip(3);
        for (auto &line : lines) {
            line = text(r.u32());
            if (line.empty())
                throw Error("Missing NETWORK OPTIONS instruction");
        }
        if (r.u32())
            throw Error("Unterminated NETWORK OPTIONS instructions");
        return mask;
    };
    OriginalTestNetworkContent out;
    out.title = text(0x102547b4);
    out.resumed = text(0x102547c4);
    out.reboot = text(0x102547d4);
    out.unset = text(0x10254828);
    out.question = text(0x1025606c);
    out.saving = text(0x10256098);
    out.unchanged = text(0x102560a4);
    out.slash = text(0x10256134);
    out.yes = text(0x10256148);
    out.no = text(0x1025614c);
    out.mask = instructions(0x36714c, out.help);
    out.promptMask = instructions(0x367664, out.promptHelp);
    if (out.mask != 19 || out.promptMask != 28 || out.title.empty() || out.resumed.empty())
        throw Error("Invalid NETWORK OPTIONS controls or title");
    Reader values(module, gameTableOffset(module, 0x376f90, 8));
    for (auto &value : out.values)
        value = text(values.u32());
    Reader areas(module, gameTableOffset(module, 0x246fbc, 16 * out.areas.size()));
    for (auto &area : out.areas) {
        area = text(areas.u32());
        areas.skip(12);
    }
    // CRT initializer 101866D0 supplies the four member functions at +8.
    // The file already contains the label, scene, action kind and row flags.
    constexpr uint32_t kinds[] = {0, 2, 3, 2, 3, 0, 1, 1};
    constexpr uint32_t states[] = {0, 0, 2, 0, 4, 0, 0, 0};
    Reader rows(module, gameTableOffset(module, 0x372438, 32 * out.rows.size()));
    for (size_t i = 0; i < out.rows.size(); ++i) {
        auto &row = out.rows[i];
        row.label = text(rows.u32());
        rows.skip(12);
        row.scene = rows.i32();
        const auto kind = rows.u32();
        row.flags = rows.u32();
        rows.skip(4);
        if (row.scene != destinations[i] || kind != kinds[i] || row.flags != states[i] ||
            row.label.empty() != (i == 4))
            throw Error("Invalid NETWORK OPTIONS row");
    }
    return out;
}

OriginalTestNetwork::OriginalTestNetwork(const OriginalTestNetworkContent &content,
                                         const OriginalControlTable &controls, AvsArenaSpan cabinet,
                                         Services &services)
    : content_(content), controls_(controls), services_(services) {
    if (!cabinet.data || cabinet.size != OriginalCabinet::size || content.title.empty() ||
        content.mask != 19 || content.promptMask != 28)
        throw Error("Missing NETWORK OPTIONS binding");
    cabinet_ = cabinet.data + 248;
}

void OriginalTestNetwork::initialize(uint8_t *scene, uint8_t *callback) {
    if (scene_ || !scene || !callback)
        throw Error("Invalid NETWORK OPTIONS owner");
    scene_ = scene;
    callback_ = callback;
    buttons_ = {};
    notice_ = Notice::none;
    resumed_ = prompt_ = saveFailed_ = refreshFailed_ = false;
    // 100D4150. Preserve the dispatcher's links at scene +192 and callback +0.
    put(scene_ + 52, 0);
    put(scene_ + 92, 0);
    put(scene_ + 96, 0);
    put(scene_ + 100, 2);
    put(scene_ + 104, 1);
    std::memcpy(scene_ + original, cabinet_, sizeof(Record));
    std::memcpy(scene_ + edit, cabinet_, sizeof(Record));
    put(scene_ + selected, 0);
    std::memset(callback_ + 8, 0, 68 - 8); // Handler, queued step and timers through +64.
    put(callback_ + 8, menuHandler);
    callback_[49] = 1;
    if (services_.regionSetting != 3)
        navigate(1);
}

void OriginalTestNetwork::exit() {
    scene_ = callback_ = nullptr;
}

uint32_t OriginalTestNetwork::flags(unsigned row) const {
    if (!row && services_.regionSetting != 3)
        return 2;
    auto state = content_.rows[row].flags;
    if ((row == 1 || row == 2) && services_.regionSetting == 3 && word(scene_ + edit) != 1)
        state |= 1;
    return state;
}

void OriginalTestNetwork::navigate(uint32_t delta) {
    auto row = word(scene_ + selected);
    for (unsigned i = 0; i < content_.rows.size(); ++i) {
        row = (row + delta) % content_.rows.size();
        if (!(flags(row) & 7)) {
            put(scene_ + selected, row);
            notice_ = Notice::none;
            return;
        }
    }
    throw Error("No selectable NETWORK OPTIONS row");
}

void OriginalTestNetwork::advance(uint32_t step) {
    put(callback_ + 44, step);
    callback_[48] = 1;
}

OriginalTestDecision OriginalTestNetwork::menu(Masks keys) {
    // 100D3DA0 moves first, then executes the newly selected row on the same pass.
    if (keys.repeated & 0x42)
        navigate(1);
    else if (keys.repeated & 1)
        navigate(7);
    if (!(keys.pressed & 0x30))
        return {};
    const auto row = word(scene_ + selected);
    notice_ = Notice::none;
    switch (row) {
    case 0: { // 100D3CB0
        const auto next = word(scene_ + edit) + 1;
        if (services_.regionSetting == 3)
            put(scene_ + edit, int32_t(next) >= 2 ? 0 : next);
        break;
    }
    case 1: {
        // 100D2EC0 copies the current name to a separate child buffer.
        const auto *name = scene_ + edit + 4;
        const auto *end = std::find(name, name + nameSize, 0);
        if (!services_.shopName || end == name + nameSize) {
            notice_ = Notice::shop;
            break;
        }
        services_.shopName->fill(0);
        std::memcpy(services_.shopName->data(), name, size_t(end - name));
        return {OriginalTestAction::enterScene, content_.rows[row].scene};
    }
    case 3:
        if (services_.networkCheck)
            return {OriginalTestAction::enterScene, content_.rows[row].scene};
        notice_ = Notice::check;
        refreshFailed_ = false;
        try {
            if (services_.refresh)
                services_.refresh();
        } catch (const std::exception &) {
            refreshFailed_ = true;
        }
        break;
    case 5: // 100D3C40 leaves the three trailing bytes of the record intact.
        put(scene_ + edit, 1);
        std::memset(scene_ + edit + 4, 0, nameSize);
        break;
    case 6:
    case 7:
        put(callback_ + 32, row == 6 ? saveHandler : exitHandler);
        advance(0);
        break;
    default:
        throw Error("Invalid NETWORK OPTIONS selection");
    }
    return {};
}

void OriginalTestNetwork::save() {
    Record record;
    std::memcpy(record.data(), scene_ + edit, record.size());
    try {
        saveFailed_ = !services_.save || !services_.save(record);
    } catch (const std::exception &) {
        saveFailed_ = true;
    }
    if (!saveFailed_)
        std::memcpy(cabinet_, record.data(), record.size());
}

OriginalTestDecision OriginalTestNetwork::finish(bool direct, Masks keys) {
    // 100D4730 and 100D4410 have separate step tables. A queued step takes
    // effect next frame, including the transition to the final pop request.
    const auto step = word(callback_ + 40), ticks = word(callback_ + 56);
    const unsigned write = direct ? 1 : 2, leave = direct ? 5 : 7;
    notice_ = Notice::none;
    if (!step && !direct) {
        if (!std::memcmp(scene_ + original, scene_ + edit, sizeof(Record))) {
            advance(leave);
        } else {
            prompt_ = true;
            put(scene_ + 92, 1);
            put(scene_ + 96, 1);
            advance(1);
        }
    } else if (step < write) {
        if (!word(scene_ + 92)) {
            if (!direct && word(scene_ + 96))
                advance(6);
            else {
                notice_ = Notice::saving;
                advance(write);
            }
        }
    } else if (step == write) {
        notice_ = Notice::saving;
        save();
        // Only the offline branch of 100DCAE0 is available here.
        advance(write + 3);
    } else if (step == write + 3) {
        notice_ = Notice::saving;
        if (ticks >= 120) {
            const bool reboot = !saveFailed_ && services_.regionSetting == 3 &&
                                word(scene_ + original) != word(scene_ + edit);
            advance(leave + reboot);
        }
    } else if (!direct && step == 6) {
        notice_ = Notice::unchanged;
        if (ticks >= 120)
            advance(leave);
    } else if (step == leave) {
        return {OriginalTestAction::exit};
    } else if (step == leave + 1) {
        // The board waits for power off. Keep its notice and allow a fresh
        // acknowledgement to return to TEST without restarting the host.
        notice_ = Notice::reboot;
        if (ticks && (keys.pressed & 0x70))
            return {OriginalTestAction::exit};
    } else {
        throw Error("Unexpected NETWORK OPTIONS step");
    }
    return {};
}

OriginalTestDecision OriginalTestNetwork::update(const OriginalCabinetInput::Frame &frame,
                                                 bool resume) {
    if (!scene_)
        throw Error("Inactive NETWORK OPTIONS update");
    if (resume)
        buttons_ = {};
    const auto keys =
        buttons_.update(frame, controls_, prompt_ ? content_.promptMask : content_.mask);
    if (word(scene_ + 92)) {
        if (keys.repeated & 0x4c)
            put(scene_ + 96, !word(scene_ + 96));
        else if (keys.pressed & 0x30)
            put(scene_ + 92, 0);
    }
    put(scene_ + 52, word(scene_ + 52) + 1);
    if (resume) {
        resumed_ = true;
        prompt_ = false;
        notice_ = Notice::none;
        if (word(scene_ + selected) == 1 && services_.shopName) {
            const auto &name = *services_.shopName;
            const auto end = std::find(name.begin(), name.end(), '\0');
            if (end != name.end())
                std::memcpy(scene_ + edit + 4, name.data(), size_t(end - name.begin()) + 1);
            else
                notice_ = Notice::shop;
        }
    }
    // 1000DEC0 installs the pending handler before applying the step.
    auto *c = callback_;
    if (word(c + 32)) {
        put(c + 16, word(c + 8));
        put(c + 8, word(c + 32));
        put(c + 32, 0);
        put(c + 52, 0);
        put(c + 60, 0);
    }
    if (c[48]) {
        put(c + 40, word(c + 44));
        c[48] = 0;
        put(c + 56, 0);
        put(c + 64, 0);
    }
    OriginalTestDecision decision;
    const auto handler = word(c + 8);
    if (handler == menuHandler)
        decision = menu(keys);
    else if (handler == saveHandler || handler == exitHandler)
        decision = finish(handler == saveHandler, keys);
    else
        throw Error("Unknown NETWORK OPTIONS callback");
    put(c + 52, word(c + 52) + 1);
    put(c + 56, word(c + 56) + 1);
    return decision;
}

void OriginalTestNetwork::draw(OriginalProcesses::Draw &out) const {
    if (!scene_)
        throw Error("Inactive NETWORK OPTIONS draw");
    constexpr auto white = UINT32_MAX, red = 0xffff0000u, green = 0xff00ff00u, grey = 0xff7f7f7fu;
    const auto label = [&](int x, int y, uint32_t color, const std::string &text,
                           bool center = false) {
        out.labels.push_back({x, y, color, text, center});
    };
    if (notice_ == Notice::saving) {
        label(384, 1190, red,
              saveFailed_ ? "Cannot save rb_net.xml. Settings unchanged." : content_.saving, true);
    } else if (notice_ == Notice::unchanged) {
        label(384, 1190, white, content_.unchanged, true);
    } else if (notice_ == Notice::reboot) {
        label(384, 1190, red, content_.reboot, true);
        label(384, 1172, white, "ENTER, TEST OR SERVICE = RETURN", true);
    } else if (notice_ == Notice::shop) {
        label(384, 1190, red, "SHOP NAME SETTING unavailable.", true);
    } else if (notice_ == Notice::check) {
        label(384, 1190, red, "NETWORK CHECK unavailable.", true);
        std::string summary;
        try {
            if (services_.discovery)
                summary = services_.discovery();
        } catch (const std::exception &) {
            summary.clear();
        }
        if (refreshFailed_)
            label(70, 242, red, "Service discovery refresh unavailable.");
        label(70, 224, white, summary.empty() ? "Service discovery unavailable." : summary);
    }

    label(384, 16, white, resumed_ ? content_.resumed : content_.title, true);
    int y = 1218;
    for (const auto &line : prompt_ ? content_.promptHelp : content_.help) {
        label(384, y, white, line, true);
        y += 18;
    }
    if (word(scene_ + 92)) {
        const bool no = word(scene_ + 96) != 0;
        label(384, 1176, white, content_.question, true);
        label(386, 1194, white, content_.slash);
        label(355, 1194, no ? white : red, content_.yes);
        label(400, 1194, no ? red : white, content_.no);
    }
    const auto mask = prompt_ ? content_.promptMask : content_.mask;
    for (unsigned i = 0; i < controls_.buttons.size(); ++i) {
        if (mask & (1u << i)) {
            const auto &b = controls_.buttons[i];
            out.sprites.push_back({b.sprite, b.x, b.y, 17});
        }
    }
    // 100D4310 keeps the original line spacing, even across hidden rows.
    for (unsigned i = 0; i < content_.rows.size(); ++i) {
        if (!(flags(i) & 1))
            label(70, 70 + int(i) * 18, word(scene_ + selected) == i ? red : white,
                  content_.rows[i].label);
    }
    const bool forced = services_.regionSetting != 3;
    const auto value = int32_t(word(scene_ + edit));
    label(460, 70, forced ? grey : value == 1 ? green : red, content_.values[forced || value > 0]);
    if (!(flags(1) & 1)) {
        const auto *name = reinterpret_cast<const char *>(scene_ + edit + 4);
        const auto *end = std::find(name, name + nameSize, '\0');
        if (end == name)
            label(460, 90, green, content_.unset);
        else
            label(460, 90, red, std::string(name, end));
    }
    if (!(flags(2) & 1)) {
        uint32_t area = 0;
        try {
            if (services_.area)
                area = services_.area();
        } catch (const std::exception &) {
            area = 0;
        }
        label(460, 108, white, content_.areas[area < content_.areas.size() ? area : 0]);
    }
}
} // namespace rb
