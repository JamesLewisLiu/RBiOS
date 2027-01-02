#pragma once
#include "rb/Ea3PrimaryClient.hpp"
#include "rb/Ea3ServiceList.hpp"
#include "rb/Ea3Discovery.hpp"
#include <optional>

namespace rb {
class Ea3MessageBuffer;
// Primary EA3 event owner. A local XRPC admission error is a machine input,
// not a failed AVS boot or a successful connection.
class Ea3EventLoop {
  public:
    using Kind = Ea3StateMachine::Kind;
    struct Route {
        uint8_t ownerOffset, index;
        bool special;
    };
    using Routes = std::array<std::optional<Route>, 32>;
    struct Flags {
        bool service, events, aps;
        uint32_t trackerOption = 1;
        Ea3MessageBuffer *messages = nullptr;
    };
    // 100297A0/10029760 use embedded nodes. The tracker has two. A newly
    // inserted deadline precedes earlier nodes with equal timestamps.
    class Timers {
      public:
        enum class Slot { primary, trackerTimeout };
        struct Node {
            Kind kind;
            uint64_t deadline;
            uint32_t events;
            Slot slot;
        };
        struct Due {
            uint32_t ready, deferred;
        };
        void arm(Kind, uint64_t deadline, uint32_t events, Slot = Slot::primary);
        bool cancel(Kind, Slot = Slot::primary);
        std::optional<Node> first() const;
        Due expire(uint32_t mask);

      private:
        std::array<Node, 7> nodes_{};
        size_t count_ = 0;
    };
    struct Decision {
        uint32_t group;
        std::optional<Kind> schedule;
        uint32_t bits;
    };
    enum class Boundary { none, serviceRequest, activeMethod };
    struct State {
        uint32_t task = 0, group = 0, dispatches = 0, attempts = 0;
        std::array<uint32_t, 3> firstEvents{};
        std::optional<int32_t> admission;
        Boundary boundary = Boundary::none;
        bool entered = false, failed = false;
        bool discovered = false, refreshing = false;
        bool trackerSubmissionUnavailable = false;
        uint32_t trackerAttempts = 0;
        std::optional<int32_t> trackerAdmission;
        bool trackerAdvertised = false;
        std::string discoverySummary, cabinetSummary, messageSummary;
        bool facilityUnavailable = false;
        uint32_t trackerSubmissions = 0, messageSubmissions = 0;
        std::string trackerSummary() const;
    };
    using BeforeRegister = std::function<void()>;
    Ea3EventLoop(AvsTasks &, Ea3PrimaryClient &, Ea3Xrpc &, Ea3ServiceList &, const Routes &, Flags,
                 Ea3PrimaryClient::Clock, const BeforeRegister & = {}, std::shared_ptr<Ea3Discovery> = {});
    ~Ea3EventLoop();
    Ea3EventLoop(const Ea3EventLoop &) = delete;
    Ea3EventLoop &operator=(const Ea3EventLoop &) = delete;
    static Routes routes();
    static Decision decide(const Ea3PrimaryClient::Notices &, Flags, uint32_t group);
    State state() const;
    bool refreshDiscovery();
    bool waitForRefresh(uint32_t milliseconds) const;
    bool waitForDispatches(uint32_t minimum, uint32_t milliseconds) const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rb
