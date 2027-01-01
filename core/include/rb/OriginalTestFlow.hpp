#pragma once
#include "rb/OriginalProcessMail.hpp"
#include "rb/OriginalTestMain.hpp"
#include "rb/OriginalTestSound.hpp"
#include "rb/OriginalTestNetwork.hpp"
#include "rb/OriginalTestNetworkCheck.hpp"
#include "rb/OriginalTestShopName.hpp"
#include "rb/OriginalTestBookkeeping.hpp"
#include "rb/OriginalTestClock.hpp"
#include "rb/OriginalTestGame.hpp"
#include "rb/OriginalTestSystemInfo.hpp"

namespace rb {
// Service bindings are owned by CApp. Creating a binding is passive: only
// virtual +52 of an admitted process 3 may start a new TEST session.
struct OriginalTestBindings {
    OriginalTestMain::Factory main;
    std::function<void()> resetData, resetNetwork;
    std::function<uint32_t()> ticks;
    std::function<OriginalTestMain::Gates()> gates;
    std::function<bool()> transferActive;
    AvsArenaSpan render;
    const OriginalTestContent *content = nullptr;
    OriginalTestDisplay::Layers checkLayers = {};
    OriginalTestSound::Services sound{};
    OriginalTestNetwork::Services network{};
    OriginalTestClock::Services clock{};
    OriginalTestGame::Services game{};
    OriginalTestSystemInfo::Services systemInfo{};
    OriginalTestNetworkCheck::Services networkCheck{};
    OriginalTestBookkeeping::Services bookkeeping{};
};

class OriginalTestFlow {
  public:
    static constexpr uint32_t id = 3;
    explicit OriginalTestFlow(OriginalTestBindings);
    void enter(uint8_t *scene);
    void step(uint8_t *scene, uint8_t *sequence, OriginalProcessMail &, uint32_t result);
    void leave();
    std::unique_ptr<OriginalTestMain> createMain() const;
    std::unique_ptr<OriginalTestSound> createSound(const OriginalTestMain &);
    std::unique_ptr<OriginalTestDisplay> createDisplay(uint32_t) const;
    OriginalTestBindings &bindings() { return bindings_; }
    OriginalTestMain::Gates gates() const {
        return bindings_.gates();
    }
    bool transferring() const {
        return bindings_.transferActive();
    }
    struct Display {
        uint32_t clearColor = UINT32_MAX, mode = 0, started = 0, previous = 0;
        double speed = 1.0;
        bool active = false, enabled = false;
    };
    const Display &display() const {
        return display_;
    }

  private:
    OriginalTestBindings bindings_;
    Display display_;
};
} // namespace rb
