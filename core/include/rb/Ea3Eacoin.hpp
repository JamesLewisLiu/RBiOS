#pragma once
#include "rb/Ea3PrimaryClient.hpp"
#include "rb/Ea3Xrpc.hpp"
#include "rb/OriginalTestReadiness.hpp"
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace rb {
// 10006930 owns cabinet options and virtual slot resources. No registration,
// worker admission or availability flag is an approved payment or login.
class Ea3Eacoin final : public OriginalTestReadinessSource {
  public:
    using Loader = std::function<std::optional<PropertyDocument>(AvsArenaSpan)>;
    using Available = std::function<bool()>;
    enum class Part { module, configuration, slots, options, rules, task };
    using BeforePart = std::function<void(Part)>;
    // Ordinals 98/99 and 81 operate on different fields. A rejected begin
    // does not erase an earlier request or make the following poll fail.
    struct TestControl {
        static constexpr uint32_t slotBytes = 556;
        enum class Operation { initialize, resetPending, finishAbort };
        enum class Poll { idle, busy, completed };
        bool pending = false;
        std::optional<int32_t> lastAdmission;
        uint32_t completions = 0;
        int32_t begin(bool service, bool enabled, bool workerReady, bool fatal);
        Poll poll(bool commandInFlight);
        static void apply(AvsArenaSpan slot, Operation);
    };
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
        std::array<int32_t, 4> commandStatus;
    };
    struct State {
        uint32_t mutex = 0, event = 0, task = 0, configurationBytes = 0, slotCount = 0;
        uint32_t serviceChecks = 0, registrationFailures = 0;
        bool enabled = false, optionsLoaded = false, control = false, waiting = false,
             ready = false, failed = false;
        TestControl test;
    };
    Ea3Eacoin(AvsDescriptors &, AvsMutexes &, AvsResourcePool &events, AvsTasks &, AvsBlockHeap &,
              Ea3PrimaryClient &, Ea3Xrpc &, const Property &, const Loader &, Available,
              bool servicesEnabled, const BeforePart & = {});
    ~Ea3Eacoin() override;
    Ea3Eacoin(const Ea3Eacoin &) = delete;
    Ea3Eacoin &operator=(const Ea3Eacoin &) = delete;
    State state() const;
    const std::array<uint8_t, 80> &configuration() const;
    std::vector<Rule> rules() const;
    int32_t price(const std::string &path) const;
    int32_t playerSlotState(const std::string &path) const;
    int32_t reloadOptions(Ea3PrimaryClient &, const Loader &);
    int32_t resetPending();
    void beginTestWait() override;
    int32_t readTestWaitStatus() override;
    Slot slot(uint32_t index) const;
    bool waitForServiceCheck(uint32_t minimum, uint32_t milliseconds) const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rb
