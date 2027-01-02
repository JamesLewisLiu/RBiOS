#pragma once
#include "rb/Binary.hpp"
#include <array>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string_view>

namespace rb {
// One producer port per application binding. Only this object can hold a
// manually supplied card. A frame, a runtime report or a log cannot contain it.
class CabinetControls {
  public:
    enum class Key : uint8_t { test, service, coin, up, down, left, right, enter, count };
    using Uid = std::array<uint8_t, 8>;
    struct Contact {
        uint32_t id = 0;
        bool active = false, pressed = false, claimed = false;
        int32_t x = 0, y = 0;
        bool transient = false;
        // 100611A0 produces sensor coordinates. Direct scene contacts
        // and the output of 10061BB0 already use the logical surface.
        bool sensorCoordinates = false;
    };
    using Contacts = std::array<Contact, 15>;
    struct Sample {
        uint8_t keys = 0;
        bool cardRequested = false, cardChanged = false;
        Contacts contacts{};
    };
    CabinetControls() = default;
    ~CabinetControls();
    CabinetControls(const CabinetControls &) = delete;
    CabinetControls &operator=(const CabinetControls &) = delete;
    bool set(Key, bool down);
    bool pressPanel(uint32_t id);
    bool beginContact(uint32_t id, int32_t x, int32_t y);
    bool moveContact(uint32_t id, int32_t x, int32_t y);
    bool endContact(uint32_t id);
    bool cancelContact(uint32_t id);
    void releaseAll();
    bool insert(std::string_view hex);
    bool eject();
    bool cardRequested() const;
    // Input for a future original reader poll only, never an authorization.
    bool requestedUid(Uid &) const;
    Sample sample();
    void retire();
    bool active() const;
    // A native application adapter is distinct from a physical board.
    void enableNativeInput();
    void bindPanelDevices();
    void setSurfaceActive(bool available);
    struct NativeState {
        bool enabled = false, attached = false;
        uint32_t samples = 0;
        uint8_t held = 0;
        unsigned contacts = 0;
        uint32_t lastPressSample = 0;
        uint8_t lastPressed = 0;
        // Session input and on-screen preview capabilities only.
        bool cardInputBound = false, lampPreviewBound = false;
    };
    NativeState nativeState() const;
    // Requested RGB intensities (0..127), pole bits 0..17 followed by groups 1..4.
    static constexpr size_t poleCount = 18, lampGroupCount = 4;
    using LampColor = std::array<uint8_t, 3>;
    using LampPreview = std::array<LampColor, poleCount + lampGroupCount>;
    void previewLamp(uint32_t group, uint32_t poleMask, const LampColor &rgb);
    void clearLampPreview();
    LampPreview lampPreview() const;

  private:
    bool finishContact(uint32_t id, bool keepTap);
    bool panelActiveLocked() const;
    mutable std::mutex mutex_;
    std::array<uint8_t, size_t(Key::count)> changes_{};
    uint8_t desired_ = 0, held_ = 0;
    bool active_ = true, neutral_ = false, inserted_ = false, changed_ = false;
    Uid uid_{};
    Contacts contacts_{};
    NativeState native_{};
    bool panelDevicesBound_ = false;
    LampPreview lampPreview_{};
};

// 10367614: five signed offsets and image keys. Position is in the game's
// 768 x 1360 surface, independent of the platform control panel's layout.
struct OriginalControlTable {
    struct Button {
        std::string sprite;
        int32_t x = 0, y = 0;
        bool contains(int32_t px, int32_t py) const;
    };
    std::array<Button, 5> buttons;
    uint8_t mainMenuEnabled = 0;
    struct Actions {
        uint32_t test = 0, service = 0;
    };
    std::array<Actions, 30> errors{};
    enum class Route { none, test, service };
    Route errorRoute(uint32_t code, uint32_t region, uint32_t pressed) const;
    static OriginalControlTable read(const Bytes &module);
};

class OriginalCabinetInput {
  public:
    struct Calibration {
        std::array<float,4> coefficients{};
        static Calibration fromCabinet(const std::array<int32_t,8> &);
        void apply(CabinetControls::Contact &) const;
    };
    struct Driver {
        // CUSBIODeviceDriver +4..+24, not a physical device handle. Stock is
        // an input delta accumulator, not a credit balance or a payment.
        uint32_t stock = 0, held = 0, pressed = 0, released = 0, repeated = 0, countdown = 0;
        void update(uint8_t first, uint8_t second, uint16_t firstStock = 0);
    };
    struct Masks {
        uint32_t pressed = 0, held = 0, repeated = 0;
    };
    struct Button {
        bool held = false, pressed = false, repeated = false, released = false;
        uint32_t age = 0;
        void update(bool down);
        static bool repeatAt(uint32_t age);
    };
    struct Frame {
        uint32_t ticks = 0;
        uint8_t panelHeld = 0;
        bool coinPulse = false, cardRequested = false, cardChanged = false;
        Driver driver;
        Masks cabinet, touch;
        CabinetControls::Contacts contacts{};
        std::optional<uint32_t> firstPanelPress() const;
        Masks testKeys(uint8_t enabled) const;
    };
    // One CUISpriteButton bank per TEST page. Contact identifiers may be zero.
    class TestButtons {
      public:
        Masks update(const Frame &, const OriginalControlTable &, uint8_t enabled);
      private:
        struct Control {
            Button button;
            std::optional<uint32_t> contact;
        };
        std::array<Control, 5> controls_{};
    };
    static uint32_t translate(uint32_t raw, bool includeFourth = false);
    static Masks project(const Driver &);
    static Masks merge(Masks cabinet, Masks touch);
    const Frame &advance(CabinetControls::Sample);
    const Frame &state() const {
        return frame_;
    }

  private:
    Frame frame_;
    std::array<Button, 5> touch_{};
};
} // namespace rb
