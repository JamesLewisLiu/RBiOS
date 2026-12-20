#pragma once
#include "rb/AvsNetworkBootstrap.hpp"

namespace rb {
// Type-15 ownership for offline services. There is deliberately no transmission
// API on this adapter. A live handle is not a successful connectivity check.
class AvsOfflineDatagram {
  public:
    enum class Kind : uint32_t { udp = 1, icmp = 2 };
    AvsOfflineDatagram(AvsDescriptors &, AvsPrivateNetwork &, AvsNetworkBootstrap &);
    ~AvsOfflineDatagram();
    AvsOfflineDatagram(const AvsOfflineDatagram &) = delete;
    AvsOfflineDatagram &operator=(const AvsOfflineDatagram &) = delete;
    uint32_t open(AvsBlockHeap &, Kind);
    bool bindClock(uint32_t milliseconds);
    bool bindLoopback(uint16_t port);
    bool enableOption(unsigned option);
    uint32_t token() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rb
