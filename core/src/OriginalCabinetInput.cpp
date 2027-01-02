#include "rb/OriginalCabinetInput.hpp"
#include "rb/Assets.hpp"
#include <algorithm>
#include <cmath>

namespace rb {
namespace {
void clearUid(CabinetControls::Uid &uid) {
    volatile uint8_t *bytes = uid.data();
    for (size_t i = 0; i < uid.size(); ++i)
        bytes[i] = 0;
}
int digit(char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}
uint8_t bit(CabinetControls::Key key) {
    return uint8_t(1u << unsigned(key));
}
} // namespace
void CabinetControls::enableNativeInput() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (active_) native_.enabled = true;
}
void CabinetControls::bindPanelDevices() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (active_) panelDevicesBound_ = true;
}
bool CabinetControls::panelActiveLocked() const {
    return active_ && native_.enabled && native_.attached && panelDevicesBound_;
}
void CabinetControls::setSurfaceActive(bool available) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!active_ || !native_.enabled || native_.attached == available) return;
    native_.attached = available;
    lampPreview_ = {};
    native_.samples = native_.held = native_.contacts = 0;
    native_.lastPressSample = native_.lastPressed = 0;
    changes_.fill(0);
    contacts_ = {};
    // A suspended owner may not poll until the same key has been pressed
    // again. Preserve one all-up sample across detach/attach in that case.
    neutral_ = neutral_ || held_ != 0;
    desired_ = held_ = 0;
}
CabinetControls::NativeState CabinetControls::nativeState() const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto state = native_;
    state.cardInputBound = state.lampPreviewBound = panelActiveLocked();
    return state;
}
void CabinetControls::previewLamp(uint32_t group, uint32_t poleMask, const LampColor &rgb) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!panelActiveLocked() || group > lampGroupCount) return;
    auto color = rgb;
    for (auto &channel : color)
        channel = std::min<uint8_t>(channel, 127);
    if (group == 0) {
        // 1005B230 replaces one mask and color. A moving pole leaves no trail.
        for (size_t i = 0; i < poleCount; ++i)
            lampPreview_[i] = (poleMask & (1u << i)) ? color : LampColor{};
    } else {
        lampPreview_[poleCount + group - 1] = color;
    }
}
void CabinetControls::clearLampPreview() {
    std::lock_guard<std::mutex> lock(mutex_);
    lampPreview_ = {};
}
CabinetControls::LampPreview CabinetControls::lampPreview() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return lampPreview_;
}
CabinetControls::~CabinetControls() {
    retire();
}
bool CabinetControls::set(Key key, bool down) {
    if (key >= Key::count)
        return false;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!active_ || (native_.enabled && !native_.attached))
        return false;
    const auto mask = bit(key);
    if (bool(desired_ & mask) == down)
        return true;
    desired_ ^= mask;
    // Preserve down/up pairs between ticks. Alternating transitions need
    // only a count per key. If saturated, coalesce a pair, never a release.
    auto &n = changes_[size_t(key)];
    if (n == 8)
        n -= 2;
    ++n;
    return true;
}
bool CabinetControls::pressPanel(uint32_t id) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!active_ || (native_.enabled && !native_.attached))
        return false;
    for (auto &contact : contacts_) {
        if (!contact.active) {
            contact = {id, true, true, false, 0, 0, true};
            return true;
        }
    }
    return false;
}
bool CabinetControls::beginContact(uint32_t id, int32_t x, int32_t y) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!active_ || (native_.enabled && !native_.attached) || !id)
        return false;
    for (auto &contact : contacts_) {
        if (contact.active && contact.id == id)
            return false;
    }
    for (auto &contact : contacts_) {
        if (!contact.active) {
            contact = {id, true, true, false, std::clamp(x, 0, 767),
                       std::clamp(y, 0, 1359), false};
            return true;
        }
    }
    return false;
}
bool CabinetControls::moveContact(uint32_t id, int32_t x, int32_t y) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!active_ || (native_.enabled && !native_.attached))
        return false;
    for (auto &contact : contacts_) {
        if (contact.active && contact.id == id && !contact.transient) {
            contact.x = std::clamp(x, 0, 767);
            contact.y = std::clamp(y, 0, 1359);
            if (!native_.enabled) contact.pressed = false;
            return true;
        }
    }
    return false;
}
bool CabinetControls::endContact(uint32_t id) {
    return finishContact(id,true);
}
bool CabinetControls::cancelContact(uint32_t id) {
    return finishContact(id,false);
}
bool CabinetControls::finishContact(uint32_t id, bool keepTap) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!active_ || (native_.enabled && !native_.attached))
        return false;
    for (auto &contact : contacts_) {
        if (contact.active && contact.id == id && !contact.transient) {
            // Deliver a short UIKit tap once even if both edges arrived
            // before the next 60 Hz poll.
            if (keepTap && native_.enabled && contact.pressed) contact.transient = true;
            else contact = {};
            return true;
        }
    }
    return false;
}
void CabinetControls::releaseAll() {
    std::lock_guard<std::mutex> lock(mutex_);
    contacts_ = {};
    changes_.fill(0);
    desired_ = 0;
    neutral_ = neutral_ || held_ != 0;
}
bool CabinetControls::insert(std::string_view hex) {
    if (hex.size() != 16)
        return false;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!active_ || (native_.enabled && !native_.attached) || inserted_)
        return false;
    // 1005D4D1 reads eight bytes. 1005D518 rejects the all-zero value.
    // Validate before copying so an invalid entry leaves no partial UID.
    bool any = false;
    for (const auto c : hex) {
        if (digit(c) < 0)
            return false;
        any |= c != '0';
    }
    if (!any)
        return false;
    for (size_t i = 0; i < uid_.size(); ++i)
        uid_[i] = uint8_t((digit(hex[2 * i]) << 4) | digit(hex[2 * i + 1]));
    changed_ = inserted_ = true;
    return true;
}
bool CabinetControls::eject() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!active_ || !inserted_)
        return false;
    clearUid(uid_);
    inserted_ = false;
    changed_ = true;
    return true;
}
bool CabinetControls::cardRequested() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return inserted_;
}
bool CabinetControls::requestedUid(Uid &out) const {
    std::lock_guard<std::mutex> lock(mutex_);
    out = uid_;
    return inserted_;
}
CabinetControls::Sample CabinetControls::sample() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!active_ || (native_.enabled && !native_.attached))
        return {};
    if (neutral_) {
        held_ = 0;
        neutral_ = false;
    } else
        for (size_t i = 0; i < changes_.size(); ++i)
            if (changes_[i]) {
                held_ ^= uint8_t(1u << i);
                --changes_[i];
            }
    Sample s{held_, inserted_, changed_, contacts_};
    if (native_.enabled) {
        // Spice MBR touch.cpp / touch_packet.h. The 3x3 sensor footprint
        // is separable. Decode each finger independently to retain its ID
        // and avoid Cartesian products when fingers share an axis.
        for (auto &c : s.contacts) {
            if (!c.active) continue;
            const int x = int((c.x-384.)*48./54.+384.+c.x/144.);
            auto center = [](int point,int extent,int sensors) {
                const int radius = extent/sensors/3;
                const int lo = std::clamp((point-radius)*sensors/extent,0,sensors-1);
                const int hi = std::clamp((point+radius)*sensors/extent,0,sensors-1);
                return 5*(lo+hi+1);
            };
            c.x = center(x,768,48)*768/480;
            c.y = 1360-(760-center(c.y,1360,76))*1360/760;
            c.sensorCoordinates = true;
        }
    }
    if (native_.enabled) {
        if (native_.samples != UINT32_MAX) ++native_.samples;
        if (const auto pressed = uint8_t(held_ & ~native_.held)) {
            native_.lastPressSample = native_.samples;
            native_.lastPressed = pressed;
        }
        native_.held = held_;
        native_.contacts = 0;
        for (const auto &c : contacts_) native_.contacts += c.active;
    }
    for (auto &contact : contacts_) {
        if (contact.transient)
            contact = {};
        else
            contact.pressed = false;
    }
    changed_ = false;
    return s;
}
void CabinetControls::retire() {
    std::lock_guard<std::mutex> lock(mutex_);
    active_ = neutral_ = inserted_ = changed_ = false;
    native_ = {};
    panelDevicesBound_ = false;
    lampPreview_ = {};
    contacts_ = {};
    desired_ = held_ = 0;
    changes_.fill(0);
    clearUid(uid_);
}
bool CabinetControls::active() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return active_;
}

bool OriginalControlTable::Button::contains(int32_t px, int32_t py) const {
    // 1005EDB0 / 10061CB0 exclude all four edges.
    return x < px && int64_t(px) < int64_t(x) + 64 && y < py && int64_t(py) < int64_t(y) + 64;
}
OriginalControlTable OriginalControlTable::read(const Bytes &module) {
    OriginalControlTable table;
    Reader buttons(module, gameTableOffset(module, 0x367614, 5 * 12));
    Reader enabled(module, gameTableOffset(module, 0x3671dc, 5));
    for (unsigned i = 0; i < table.buttons.size(); ++i) {
        auto &b = table.buttons[i];
        const auto name = buttons.u32();
        if (name < 0x10000000)
            throw Error("Invalid TEST button name");
        b.sprite = cstring(module, gameTableOffset(module, name - 0x10000000, 64), 64);
        const int64_t x = 540ll + int32_t(buttons.u32()), y = 817ll + int32_t(buttons.u32());
        if (b.sprite.empty() || b.sprite.find_first_of("/\\:") != std::string::npos || x < 0 ||
            x > 704 || y < 0 || y > 1296)
            throw Error("Invalid TEST button layout");
        b.x = int32_t(x);
        b.y = int32_t(y);
        if (enabled.u8())
            table.mainMenuEnabled |= uint8_t(1u << i);
    }
    for (uint32_t i = 0; i < table.errors.size(); ++i) {
        Reader row(module, gameTableOffset(module, 0x272d80 + 32 * i, 8));
        table.errors[i] = {row.u32(), row.u32()};
    }
    return table;
}
OriginalControlTable::Route OriginalControlTable::errorRoute(uint32_t code, uint32_t region,
                                                             uint32_t pressed) const {
    // 100EACB9: use fresh edges, not held/repeat. The original first row
    // permits neither action. A panel request does not override the table.
    if (code >= errors.size())
        return Route::none;
    const auto flags = errors[code];
    if (flags.test == 1 && (pressed & 0x4000))
        return Route::test;
    if (region == 3 && (flags.service == 2 || flags.service == 3) && (pressed & 0x8000))
        return Route::service;
    return Route::none;
}
void OriginalCabinetInput::Driver::update(uint8_t first, uint8_t second, uint16_t firstStock) {
    // 1005AE80 -> 1005AC60. Only the first stock channel is accumulated.
    stock += firstStock;
    const uint32_t next = ((first & 2) >> 1) | ((first & 8) >> 2) | ((first & 16) >> 2) |
                          ((first & 4) << 1) | (first & 32) | ((second & 4) << 2) |
                          ((second & 32) << 1);
    const auto common = next & held;
    pressed = next - common;
    released = held - common;
    if (next != held) {
        countdown = 18;
        repeated = pressed;
    } else if (int32_t(--countdown) <= 0) {
        countdown = 12;
        repeated = next;
    } else
        repeated = 0;
    held = next;
}
uint32_t OriginalCabinetInput::translate(uint32_t raw, bool includeFourth) {
    // 1005C310 includes 0x10000. The button owner at 1005C0D0 does not.
    return ((raw & 3) << 14) | ((raw & 4) << 22) | (includeFourth ? ((raw & 8) << 13) : 0u);
}
OriginalCabinetInput::Masks OriginalCabinetInput::project(const Driver &d) {
    return {translate(d.pressed), translate(d.held), translate(d.repeated)};
}
bool OriginalCabinetInput::Button::repeatAt(uint32_t ticks) {
    // 10066170: touch repeat accelerates independently of the driver.
    if (int32_t(ticks) < 18)
        return false;
    return ticks >= 120 ? !(ticks & 1) : ticks % 12 == 0;
}
void OriginalCabinetInput::Button::update(bool down) {
    // 1005EE10 +92..+96 for one captured normal button contact.
    pressed = down && !held;
    released = held && !down;
    if (down != held)
        age = 0;
    else if (down)
        ++age;
    repeated = pressed || (down && repeatAt(age));
    held = down;
}
OriginalCabinetInput::Masks OriginalCabinetInput::merge(Masks cabinet, Masks touch) {
    const auto first = [](uint32_t keys) -> uint32_t {
        for (uint32_t key : {1u, 2u, 8u, 4u, 16u})
            if (keys & key)
                return key;
        return 0;
    };
    const auto both = [](uint32_t keys) {
        return ((keys & 0x4000) >> 8) | ((keys & 0x8000) >> 10);
    };
    // 100DCD80: press uses a single priority chain. The other two
    // channels independently OR both switch bits after the first UI key.
    auto pressed = first(touch.pressed);
    if (!pressed)
        pressed = cabinet.pressed & 0x8000 ? 0x20u : cabinet.pressed & 0x4000 ? 0x40u : 0;
    return {pressed, first(touch.held) | both(cabinet.held),
            first(touch.repeated) | both(cabinet.repeated)};
}
OriginalCabinetInput::Masks OriginalCabinetInput::TestButtons::update(
        const Frame &frame, const OriginalControlTable &table, uint8_t enabled) {
    auto touch = frame.touch;
    for (size_t i = 0; i < controls_.size(); ++i) {
        const auto bit = 1u << i;
        auto &control = controls_[i];
        if (!(enabled & bit)) {
            control = {};
            continue;
        }
        const auto &area = table.buttons[i];
        // 1005EE10 -> 10061E20 -> 10061CB0. The device owner has already
        // calibrated logical coordinates. Strictly nearer wins, ties keep
        // the first slot. Dragging back inside requires another down edge.
        std::optional<uint32_t> next;
        int best = 2 * 32 * 32;
        for (const auto &point : frame.contacts) {
            if (!point.active || point.claimed || point.sensorCoordinates ||
                !area.contains(point.x,point.y))
                continue;
            if (!point.pressed) {
                if (control.contact == point.id) {
                    next = point.id;
                    break;
                }
                continue;
            }
            const auto dx = point.x - area.x - 32, dy = point.y - area.y - 32;
            const int distance = dx*dx + dy*dy;
            if (distance < best) {
                next = point.id;
                best = distance;
            }
        }
        if (control.contact != next)
            control.button = {};
        control.contact = next;
        control.button.update(next.has_value());
        if (control.button.pressed) touch.pressed |= bit;
        if (control.button.held) touch.held |= bit;
        if (control.button.repeated) touch.repeated |= bit;
    }
    return merge(frame.cabinet, {touch.pressed & enabled, touch.held & enabled,
                                 touch.repeated & enabled});
}
OriginalCabinetInput::Masks OriginalCabinetInput::Frame::testKeys(uint8_t enabled) const {
    return merge(cabinet,
                 {touch.pressed & enabled, touch.held & enabled, touch.repeated & enabled});
}
std::optional<uint32_t> OriginalCabinetInput::Frame::firstPanelPress() const {
    // 100616B0: active slot, fresh edge at +32, not consumed at +56.
    for (const auto &c : contacts)
        if (c.active && c.pressed && !c.claimed)
            return c.id;
    return std::nullopt;
}
OriginalCabinetInput::Calibration OriginalCabinetInput::Calibration::fromCabinet(
        const std::array<int32_t,8> &v) {
    Calibration result;
    // 10062670 stores the slope as a float before computing the intercept.
    for (unsigned axis = 0; axis < 2; ++axis) {
        const auto numerator = int32_t(uint32_t(v[axis])-uint32_t(v[axis+2]));
        const auto denominator = int32_t(uint32_t(v[axis+4])-uint32_t(v[axis+6]));
        const auto scale = float(double(numerator)/double(denominator));
        result.coefficients[2*axis] = scale;
        result.coefficients[2*axis+1] = float(double(v[axis])-double(scale)*v[axis+4]);
    }
    return result;
}
void OriginalCabinetInput::Calibration::apply(CabinetControls::Contact &contact) const {
    if (!contact.active || !contact.sensorCoordinates) return;
    // 10061BB0 truncates only after both operations on the x87 stack.
    auto project = [&](int32_t raw,unsigned i) {
        const double point = double(raw)*coefficients[i]+coefficients[i+1];
        if (!std::isfinite(point) || point < INT32_MIN || point > INT32_MAX)
            throw Error("Invalid cabinet touch calibration");
        return int32_t(point);
    };
    const auto x = project(contact.x,0), y = project(contact.y,2);
    contact.x = x;
    contact.y = y;
    contact.sensorCoordinates = false;
}
const OriginalCabinetInput::Frame &OriginalCabinetInput::advance(CabinetControls::Sample sample) {
    using Key = CabinetControls::Key;
    ++frame_.ticks;
    frame_.coinPulse = bool(sample.keys & bit(Key::coin) & ~frame_.panelHeld);
    frame_.panelHeld = sample.keys;
    frame_.contacts = sample.contacts;
    frame_.cardRequested = sample.cardRequested;
    frame_.cardChanged = sample.cardChanged;
    const auto raw =
        uint8_t((sample.keys & bit(Key::test) ? 2 : 0) | (sample.keys & bit(Key::service) ? 8 : 0));
    frame_.driver.update(raw, 0, uint16_t(frame_.coinPulse));
    frame_.cabinet = project(frame_.driver);
    frame_.touch = {};
    for (unsigned i = 0; i < touch_.size(); ++i) {
        auto &button = touch_[i];
        button.update((sample.keys & (1u << (i + unsigned(Key::up)))) != 0);
        if (button.pressed)
            frame_.touch.pressed |= 1u << i;
        if (button.held)
            frame_.touch.held |= 1u << i;
        if (button.repeated)
            frame_.touch.repeated |= 1u << i;
    }
    return frame_;
}
} // namespace rb
