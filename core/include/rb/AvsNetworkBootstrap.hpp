#pragma once
#include "rb/AvsBootServices.hpp"
#include "rb/AvsTls.hpp"
#include "rb/AvsSynchronizationPools.hpp"
#include <array>
#include <optional>
#include <vector>

namespace rb {
// AVS ordinal 98, selectors 0..7. Only cabinet-supplied adapter records
// belong here. An offline boot has no physical interface to publish.
struct AvsInterfaceTable {
    using Record = std::array<uint8_t,28>;
    std::array<Record,4> records{};
    uint32_t count=0;
    int32_t read(unsigned selector, AvsArenaSpan out) const;
};
// Local startup of the fixed system protocol set. No resolver or remote
// transport is activated by registration, including for raw protocol ID 2.
class AvsNetworkBootstrap {
public:
    struct CacheSettings {
        uint16_t expiryUnits;
        uint8_t capacity;
        bool logging;
    };
    struct Protocol {
        uint32_t id, sourceID, socketBytes;
    };
    AvsNetworkBootstrap(AvsDescriptors &, AvsSynchronizationPools &, AvsPrivateNetwork &,
                        uint32_t semaphoreLimit);
    ~AvsNetworkBootstrap();
    AvsNetworkBootstrap(const AvsNetworkBootstrap &) = delete;
    AvsNetworkBootstrap &operator=(const AvsNetworkBootstrap &) = delete;
    static std::optional<size_t> slot(uint32_t id);
    // A socket holds its source protocol until finalization, unlike lookup().
    std::optional<Protocol> retain(uint32_t id) const;
    void release(uint32_t id) const;
    static constexpr uint32_t tlsProtocolId = 0x102;
    // This replaces the initial TCP alias only after the core boot marker.
    void installLauncherTls(AvsBlockHeap &, const AvsTlsFactory &);
    const AvsTlsProvider *tlsProvider() const { return tls_.get(); }
    uint32_t conditionToken() const;
    CacheSettings cacheSettings() const;
    std::vector<uint8_t> freeCacheEntries() const;
    const std::vector<Protocol> &protocols() const { return protocols_; }
    // Copy a registered protocol under an original search/release pair.
    std::optional<Protocol> lookup(uint32_t id) const;
private:
    struct Cache;
    struct Platform;
    void add(Protocol);
    void clear();
    AvsPrivateNetwork &network_;
    std::unique_ptr<Cache> cache_;
    std::unique_ptr<Platform> platform_;
    std::array<std::optional<Protocol>, 32> entries_{};
    std::vector<Protocol> protocols_;
    AvsBlockHeap::Lease tlsWork_;
    std::unique_ptr<AvsTlsProvider> tls_;
};
} // namespace rb
