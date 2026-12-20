#pragma once
#include "rb/Ea3PrimaryClient.hpp"
#include "rb/Ea3Xrpc.hpp"
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace rb {
// 10006930 owns cabinet options and virtual slot resources. No registration,
// worker admission or availability flag is an approved payment or login.
class Ea3Eacoin {
  public:
    using Loader = std::function<std::optional<PropertyDocument>(AvsArenaSpan)>;
    using Available = std::function<bool()>;
    enum class Part { module, configuration, slots, options, rules, task };
    using BeforePart = std::function<void(Part)>;
    struct Rule {
        std::string path, event;
        uint8_t player;
        uint16_t price;
    };
    struct Slot {
        uint32_t index, state;
        std::array<int16_t, 10> commands;
        uint32_t pending;
        int32_t result;
    };
    struct State {
        uint32_t mutex = 0, event = 0, task = 0, configurationBytes = 0, slotCount = 0;
        uint32_t serviceChecks = 0, registrationFailures = 0;
        bool enabled = false, optionsLoaded = false, control = false, waiting = false,
             ready = false, failed = false;
    };
    Ea3Eacoin(AvsDescriptors &, AvsMutexes &, AvsResourcePool &events, AvsTasks &, AvsBlockHeap &,
              Ea3PrimaryClient &, Ea3Xrpc &, const Property &, const Loader &, Available,
              const BeforePart & = {});
    ~Ea3Eacoin();
    Ea3Eacoin(const Ea3Eacoin &) = delete;
    Ea3Eacoin &operator=(const Ea3Eacoin &) = delete;
    State state() const;
    const std::array<uint8_t, 80> &configuration() const;
    std::vector<Rule> rules() const;
    int32_t reloadOptions(Ea3PrimaryClient &, const Loader &);
    Slot slot(uint32_t index) const;
    bool waitForServiceCheck(uint32_t minimum, uint32_t milliseconds) const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rb
