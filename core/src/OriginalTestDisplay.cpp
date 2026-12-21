#include "rb/OriginalTestDisplay.hpp"
#include "rb/OriginalProcesses.hpp"
#include <utility>

namespace rb {
namespace {
TestGeometry::Vertex vertex(int x, int y, uint32_t color) {
    return {float(x), float(y), 0, 1, color};
}
void rectangle(TestGeometry &g, int x, int y, int w, int h, uint32_t color) {
    // 10029460 -> 100293A0 -> 100291A0: two triangles with a shared diagonal.
    const auto a = vertex(x, y, color), b = vertex(x + w, y, color), c = vertex(x, y + h, color);
    g.triangles.insert(g.triangles.end(), {a, b, c, c, b, vertex(x + w, y + h, color)});
}
} // namespace
OriginalTestDisplay::OriginalTestDisplay(uint32_t id, const OriginalTestContent &content,
                                         Layers layers)
    : id_(id), content_(content), layers_(std::move(layers)) {
    if ((id != touchPanel && id != screen && id != color) || !layers_)
        throw Error("Invalid TEST display owner");
}
OriginalTestDisplay::~OriginalTestDisplay() {
    if (active_) {
        try {
            exit();
        } catch (...) {
        }
    }
}
void OriginalTestDisplay::initialize() {
    if (active_)
        throw Error("Duplicate TEST display initialization");
    tracked_ = UINT32_MAX;
    layers_(id_);
    active_ = true;
}
void OriginalTestDisplay::exit() {
    if (active_) {
        layers_(0);
        active_ = false;
    }
    tracked_ = UINT32_MAX;
}
bool OriginalTestDisplay::update(const OriginalCabinetInput::Frame &frame, uint32_t &lastContact) {
    if (!active_)
        throw Error("Inactive TEST display");
    // 1016CED0 / 1016F570. Both five-button enable arrays are zero.
    // SERVICE short-circuits the touch lookup and leaves 12479018 alone.
    if (id_ == touchPanel) {
        if (tracked_ == UINT32_MAX) {
            if (auto contact = frame.firstPanelPress()) tracked_ = lastContact = *contact;
        } else {
            bool active = false;
            for (const auto &c : frame.contacts) active |= c.active && c.id == tracked_;
            if (!active) tracked_ = UINT32_MAX;
        }
        const auto keys = frame.testKeys(0);
        if (keys.held & 0x40) return false;
        return (keys.pressed & 0x20) != 0;
    }
    if (frame.testKeys(0).pressed & 0x20)
        return true;
    const auto contact = frame.firstPanelPress();
    if (!contact)
        return false;
    lastContact = *contact;
    return true;
}
void OriginalTestDisplay::draw(std::vector<BootLabel> &labels, std::vector<BootPanel> &sprites,
                               TestGeometry &g) const {
    draw(OriginalCabinetInput::Frame{}, labels, sprites, g);
}
void OriginalTestDisplay::draw(const OriginalCabinetInput::Frame &frame,
                               std::vector<BootLabel> &labels, std::vector<BootPanel> &sprites,
                               TestGeometry &g) const {
    if (!active_)
        throw Error("Inactive TEST display");
    if (id_ == touchPanel) {
        labels.push_back({384, 680, UINT32_MAX, "TOUCH THE PANEL TO CHECK.", true});
        // 10028FF0 emits four edges per cell, including shared boundaries.
        auto outline = [&](int x, int y, int w, int h) {
            constexpr auto grey = 0x7f7f7f7fu;
            auto a = vertex(x,y,grey), b = vertex(x+w,y,grey);
            auto c = vertex(x+w,y+h,grey), d = vertex(x,y+h,grey);
            g.lines.insert(g.lines.end(), {a,b,b,c,c,d,d,a});
        };
        g.lines.reserve(992);
        for (int x = 0; x < 768; x += 16) outline(x, 0, 16, 1360);
        for (int y = 0; y < 1360; y += 18) outline(0, y, 768, 18);
        for (const auto &c : frame.contacts)
            if (c.active && c.id == tracked_ && tracked_ != UINT32_MAX && c.x && c.y) sprites.push_back({"t_white", c.x, c.y, 17});
        return;
    }
    const auto &page = id_ == screen ? content_.screen : content_.color;
    labels.push_back({384, 16, UINT32_MAX, page.title, true});
    for (int j = 0; j < 2; ++j)
        labels.push_back({384, 1218 + j * 18, UINT32_MAX, page.help[j], true});
    if (id_ == screen) {
        // 1016CF10: sprite level 18, opaque level 17 panels, then the text.
        sprites.push_back({content_.screenSprite, 0, 0, 18});
        rectangle(g, 284, 12, 200, 22, 0xff000000u);
        rectangle(g, 234, 1214, 300, 40, 0xff000000u);
        return;
    }
    // 1016F5B0 uses i / 32.0, not i / 31.0. 10024740 truncates each channel.
    g.triangles.reserve(225 * 6);
    for (unsigned column = 0; column < 32; ++column) {
        const uint32_t v = column * 255 / 32;
        int y = 85;
        for (const auto &channel : content_.channels) {
            const auto &c = channel.rgb;
            const uint32_t argb = 0xff000000u | ((v * c[0]) << 16) | ((v * c[1]) << 8) | (v * c[2]);
            rectangle(g, 177 + 12 * int(column), y, 12, 22, argb);
            y += 22;
        }
    }
    rectangle(g, 177, 239, 384, 4, UINT32_MAX);
    for (int x = 178; x < 214; x += 12) {
        const auto a = vertex(x + 5, 242, UINT32_MAX), b = vertex(x, 253, UINT32_MAX),
                   c = vertex(x + 10, 253, UINT32_MAX);
        g.lines.insert(g.lines.end(), {a, b, b, c, c, a});
    }
    int y = 85;
    for (const auto &channel : content_.channels) {
        labels.push_back({92, y, UINT32_MAX, channel.label});
        y += 22;
    }
    labels.push_back({195, 299, UINT32_MAX, content_.colorless, true});
}
} // namespace rb
