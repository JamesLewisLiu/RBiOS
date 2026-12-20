#pragma once
#include "rb/AvsBootClock.hpp"
#include "rb/AvsMountRegistry.hpp"
#include "rb/Property.hpp"
#include "rb/AvsNetworkBootstrap.hpp"
#include "rb/AvsTasks.hpp"
#include <functional>
#include <optional>
#include <string_view>

namespace rb {
struct AvsSntpSettings {
    bool eaOn = true, adjust = true;
    uint64_t receive = 1000, retry1 = 180000, retry2 = 5000, interval = 3600000;
    uint32_t attempts = 0;
    std::vector<uint32_t> servers;
    using Resolver = std::function<std::optional<uint32_t>(std::string_view)>;
    // An empty resolver is the application offline policy. No implicit DNS.
    static AvsSntpSettings read(const Property *sntp, const Resolver &resolver = {});
};

struct AvsSntpTimeline {
    uint64_t baseTick = 0, target = 0, adjusted = 0;
    uint64_t sample(uint64_t tick, bool smooth) const;
};

// The offline service implements the no-resolved-servers path. It never reports
// an external time adjustment. Dependencies must outlive the service and task.
class AvsSntp {
public:
    struct State {
        uint32_t socket = 0, mutex = 0, writeMutex = 0, task = 0;
        bool restored = false, waiting = false, timeoutsApplied = false;
        AvsSntpSettings config;
        AvsSntpTimeline timeline;
        int64_t adjustedDifference = 0, networkDifference = 0;
        uint32_t serviceAddress = 0;
        uint16_t servicePort = 0;
    };
    AvsSntp(const Property *, AvsDescriptors &, AvsMutexes &, AvsBlockHeap &,
            AvsPrivateNetwork &, AvsNetworkBootstrap &, AvsMountRegistry &, AvsBootClock &, AvsTasks &);
    ~AvsSntp();
    AvsSntp(const AvsSntp &) = delete;
    AvsSntp &operator=(const AvsSntp &) = delete;
    State state() const;
    void publishService(uint32_t address, uint16_t port);
    // Export 059 waits for the initial scan, not for an adjustment to succeed.
    bool waitForInitialScan() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rb
