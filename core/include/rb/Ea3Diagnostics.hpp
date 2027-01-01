#pragma once
#include "rb/AvsOfflineDatagram.hpp"
#include "rb/Ea3Packages.hpp"
#include "rb/Ea3PrimaryClient.hpp"
#include <array>
#include <optional>
#include <string>

namespace rb {
// Offline ownership of the two diagnostic endpoints and service wait only.
// No packet or destination API is exposed by this module.
class Ea3Diagnostics {
  public:
    enum class Part { icmp, udp, task };
    using BeforePart = std::function<void(Part)>;
    using Lookup = std::function<bool()>;
    struct State {
        uint32_t icmp = 0, udp = 0, mutex = 0, task = 0, polls = 0;
        bool entered = false, servicePresent = false, failed = false;
    };
    Ea3Diagnostics(AvsDescriptors &, AvsMutexes &, AvsBlockHeap &, AvsPrivateNetwork &,
                   AvsNetworkBootstrap &, AvsTasks &, uint16_t localTag,
                   const std::function<uint64_t()> &clock, Lookup, const BeforePart & = {});
    ~Ea3Diagnostics();
    Ea3Diagnostics(const Ea3Diagnostics &) = delete;
    Ea3Diagnostics &operator=(const Ea3Diagnostics &) = delete;
    State state() const;
    bool waitForPoll(uint32_t count, uint32_t milliseconds) const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// 10009900 observes machine notices, not the packed transition word.
class Ea3ServiceStatus {
  public:
    using Snapshot = Ea3PrimaryClient::Notices;
    struct Options {
        bool service, events, aps;
    };
    struct Result {
        uint32_t code = 0, detail = 0;
        int pending = -1;
    };
    struct Published {
        uint32_t phase = 0, code = 0, detail = 0;
    };
    enum class Phase { checking, trackerWait, retry, suspended, monitoring, terminal };
    struct State {
        uint32_t server = 0, mutex = 0, task = 0, polls = 0, resumes = 0;
        Published boot, live;
        Phase phase = Phase::checking;
        int pending = -1;
        bool entered = false, failed = false;
    };
    static int32_t gameStatus(const State &,const Snapshot &);
    // Ordinals 11 and 12 on the primary path without a maintenance window.
    static Published gamePoll(unsigned ordinal,const State &,uint32_t keepalive);
    class NoticeLog {
      public:
        std::string update(bool waiting,uint32_t gameState,const State &);
      private:
        std::optional<std::array<uint32_t,6>> previous_;
    };
    static Result evaluate(const Snapshot &, Options, int from = 0);
    // Pure worker decisions can be compared with the original instruction
    // stream independently of host scheduling. Each tick is 500 ms.
    struct Control {
        Published boot, live;
        Phase phase = Phase::checking;
        uint32_t remaining = 0;
        int pending = -1;
        enum class Effect { none, resume, halt };
        Effect step(const Snapshot &, Options, bool expedited = false);
    };
    Ea3ServiceStatus(AvsDescriptors &, AvsMutexes &, AvsTasks &, Ea3PrimaryClient &,
                     uint32_t server, Options);
    ~Ea3ServiceStatus();
    Ea3ServiceStatus(const Ea3ServiceStatus &) = delete;
    Ea3ServiceStatus &operator=(const Ea3ServiceStatus &) = delete;
    State state() const;
    bool waitForPoll(uint32_t count, uint32_t milliseconds) const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rb
