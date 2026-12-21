#pragma once
#include "rb/AvsBlockHeap.hpp"
#include "rb/AvsEvent.hpp"
#include "rb/AvsTasks.hpp"
#include <array>
#include <functional>
#include <optional>
#include <string_view>

namespace rb {
// Local request phasing (EA3 10016070). Inputs are milliseconds from AVS
// clock 1. The record itself stores unsigned, truncated whole seconds.
class Ea3Balancer {
  public:
    Ea3Balancer(AvsBlockHeap &, uint16_t localTag, std::string_view name, int32_t cycle,
                bool strict, bool immediate, uint64_t nowMs);
    ~Ea3Balancer();
    Ea3Balancer(const Ea3Balancer &) = delete;
    Ea3Balancer &operator=(const Ea3Balancer &) = delete;
    bool active() const {
        return bool(record_);
    }
    void setCycle(int32_t seconds, uint64_t nowMs);
    void mark(uint64_t nowMs);
    bool due(uint64_t nowMs) const;
    uint64_t remaining(uint64_t nowMs) const;
    std::array<uint8_t, 20> image() const;

  private:
    void refresh(uint32_t now);
    AvsBlockHeap::Lease record_;
};

class Ea3Packages {
  public:
    enum class Part { buffers, machine, listTask, downloadTask, fix };
    using BeforePart = std::function<void(Part)>;
    using Record = std::array<uint8_t, 604>;
    struct Input {
        uint16_t files, open, entries, localTag;
        uint32_t period;
        bool autoDownload;
        std::function<uint64_t()> clock;
        std::function<bool()> available;
        // Decoded boundaries only. A missing provider is never an empty
        // successful list, nor an acknowledgement of reported progress.
        std::function<std::optional<std::vector<Record>>(uint16_t)> request;
        std::function<bool(uint32_t)> progress;
    };
    struct State {
        uint32_t listPool = 0, filePool = 0, descriptorMutex = 0, swapMutex = 0, event = 0,
                 listTask = 0, downloadTask = 0;
        uint32_t serviceChecks = 0, listCalls = 0, rejectedLists = 0, downloadPasses = 0,
                 checks = 0;
        uint32_t missingLists = 0, progressCalls = 0, rejectedProgress = 0,
                 progressPercent = 0;
        int32_t count = -1;
        uint32_t generation = 0, unavailableWorkers = 0;
        bool waiting = false, listReady = false, downloadReady = false, failed = false;
    };
    Ea3Packages(AvsDescriptors &, AvsMutexes &, AvsBlockHeap &, AvsResourcePool &events, AvsTasks &,
                Input, const BeforePart & = {});
    ~Ea3Packages();
    Ea3Packages(const Ea3Packages &) = delete;
    Ea3Packages &operator=(const Ea3Packages &) = delete;
    State state() const;
    bool waitFor(uint32_t serviceChecks, uint32_t listCalls, uint32_t downloadPasses,
                 uint32_t timeoutMs) const;
    void updatePolicy(uint32_t period, bool autoDownload);
    bool wakeList();
    uint32_t openList();
    int32_t next(uint32_t token, Record &record);
    bool closeList(uint32_t token);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rb
