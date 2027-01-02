#pragma once
#include "rb/AvsAlarms.hpp"
#include "rb/AvsSynchronizationPools.hpp"
#include "rb/AvsTasks.hpp"
#include "rb/Ea3Xrpc.hpp"
#include <functional>
#include <optional>
#include <utility>

namespace rb {
// A local table and its refresh task. No resolver means numeric parsing only;
// a present endpoint is not evidence of discovery, reachability or login.
class Ea3ServiceList {
  public:
    using Resolver = std::function<std::optional<uint32_t>(std::string_view)>;
    using Item = std::pair<std::string, std::string>;
    struct Endpoint {
        std::string protocol, path, options;
        uint32_t address;
        uint16_t port;
        std::string host = {};
    };
    enum class UrlCheck { canonical, badUrl, otherHost, otherPath };
    struct Record {
        std::string name, protocol, host, path;
        uint32_t address;
        uint16_t port;
    };
    struct State {
        uint32_t mutex, event, task, alarm, notifyPool;
        uint32_t remaining, watchers, retries, retryMilliseconds;
        uint64_t scans, expirations;
        uint8_t revision;
        UrlCheck check;
        bool warnOnUnknown;
        std::vector<Record> records;
    };
    using Callback = bool (*)(const Endpoint &, void *);
    Ea3ServiceList(AvsDescriptors &, AvsMutexes &, AvsSynchronizationPools &, AvsBlockHeap &,
                   AvsTasks &, AvsAlarms &, const Ea3Xrpc::ServiceListInput &, Resolver = {});
    ~Ea3ServiceList();
    Ea3ServiceList(const Ea3ServiceList &) = delete;
    Ea3ServiceList &operator=(const Ea3ServiceList &) = delete;
    State state() const;
    // Rebuild the inactive table with the bootstrap URL and decoded service
    // items. The response envelope and service mode are separate consumers.
    // A direct peer is evidence only for this publication and bootstrap origin.
    void publish(const std::vector<Item> &items, uint32_t directPeerIPv4 = 0);
    std::optional<Endpoint> lookup(std::string_view name) const;
    bool watch(std::string_view name, Callback, void *);
    void unwatch(std::string_view name, Callback, void *);
    bool waitForScan(uint64_t minimum, uint32_t timeoutMilliseconds) const;
    static uint32_t retryDelay(uint32_t failures);
    static std::optional<uint32_t> resolve(std::string_view host, const Resolver & = {});

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rb
