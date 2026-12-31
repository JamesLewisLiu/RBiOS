#include "rb/OriginalTestSystemInfo.hpp"
#include "rb/Assets.hpp"
#include <algorithm>
#include <cstring>

namespace rb {
namespace {
constexpr uint32_t imageBase = 0x10000000, titleAddress = 0x10253c88, helpAddress = 0x10367050;
constexpr uint32_t rowAddresses[] = {0x10253c9c, 0x10253cac, 0x10253cb8, 0x10253cc0,
                                     0x10253ccc, 0x10253cd8, 0x10253ce4};
void put(uint8_t *p, uint32_t value) {
    std::memcpy(p, &value, sizeof(value));
}
} // namespace

OriginalTestSystemInfoContent OriginalTestSystemInfo::read(const Bytes &module) {
    const auto text = [&](uint32_t va) {
        if (va < imageBase)
            throw Error("Invalid SYSTEM INFORMATION text address");
        const auto offset = gameTableOffset(module, va - imageBase, 32);
        auto value = cstring(module, offset, 32);
        if (value.empty())
            throw Error("Empty SYSTEM INFORMATION text");
        return value;
    };
    OriginalTestSystemInfoContent result;
    result.title = text(titleAddress);
    Reader help(module, gameTableOffset(module, helpAddress - imageBase, 12));
    for (auto &line : result.help)
        line = text(help.u32());
    if (help.u32())
        throw Error("Unterminated SYSTEM INFORMATION instructions");
    for (size_t i = 0; i < result.rows.size(); ++i)
        result.rows[i] = text(rowAddresses[i]);
    return result;
}

OriginalTestSystemInfo::OriginalTestSystemInfo(const OriginalTestSystemInfoContent &content,
                                               const OriginalControlTable &controls, AvsArenaSpan,
                                               Services &services)
    : content_(content), controls_(controls), services_(services) {
    if (content_.title.empty())
        throw Error("Missing SYSTEM INFORMATION binding");
}

void OriginalTestSystemInfo::initialize(uint8_t *scene, uint8_t *callback) {
    if (scene_ || !scene || callback)
        throw Error("Invalid SYSTEM INFORMATION owner");
    scene_ = scene;
    // 100DD750 / 1016CE90. Only the original 32-bit text addresses belong
    // in the scene. The native button bank lives with this page.
    put(scene_ + 52, 0);
    put(scene_ + 72, titleAddress);
    put(scene_ + 84, helpAddress);
    put(scene_ + 100, 2);
    put(scene_ + 104, 1);
}

OriginalTestDecision OriginalTestSystemInfo::update(const OriginalCabinetInput::Frame &frame,
                                                    bool resume) {
    if (!scene_)
        throw Error("Inactive SYSTEM INFORMATION update");
    if (resume)
        buttons_ = {};
    // 12477DCC is a zero-filled five-byte button mask. 100DCF60 advances
    // the scene counter before 1016CC10 tests this frame's SERVICE edge.
    const auto keys = buttons_.update(frame, controls_, 0);
    uint32_t ticks;
    std::memcpy(&ticks, scene_ + 52, sizeof(ticks));
    put(scene_ + 52, ticks + 1);
    exitContact_.reset();
    if (!(keys.pressed & 0x20)) {
        exitContact_ = frame.firstPanelPress();
        if (!exitContact_)
            return {};
    }
    return {OriginalTestAction::exit, 0, false};
}

void OriginalTestSystemInfo::draw(OriginalProcesses::Draw &out) const {
    if (!scene_)
        throw Error("Inactive SYSTEM INFORMATION draw");
    out.labels.push_back({384, 16, UINT32_MAX, content_.title, true});
    int y = 1218;
    for (const auto &line : content_.help) {
        out.labels.push_back({384, y, UINT32_MAX, line, true});
        y += 18;
    }
    // 1016CCD0 leaves one blank line after AVS2. Only the first three
    // 32-byte startup strings are public. Never source the four private rows.
    const std::array versions{&services_.softIdCode, &services_.bootstrapVersion,
                              &services_.avs2Version};
    y = 70;
    for (size_t i = 0; i < content_.rows.size(); ++i) {
        if (i == versions.size())
            y += 18;
        out.labels.push_back({70, y, UINT32_MAX, content_.rows[i]});
        const auto *value = i < versions.size() ? versions[i] : nullptr;
        if (value && !value->empty() && value->size() < 32 &&
            std::all_of(value->begin(), value->end(), [](char c) { return c >= 32 && c <= 126; }))
            out.labels.push_back({460, y, UINT32_MAX, *value});
        else
            out.labels.push_back({460, y, UINT32_MAX, "UNAVAILABLE"});
        y += 18;
    }
}

void OriginalTestSystemInfo::exit() {
    buttons_ = {};
    exitContact_.reset();
    scene_ = nullptr;
}
} // namespace rb
