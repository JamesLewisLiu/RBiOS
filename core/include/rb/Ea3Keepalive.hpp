#pragma once
#include "rb/AvsBlockHeap.hpp"
#include "rb/AvsEvent.hpp"
#include "rb/Property.hpp"
#include <array>
#include <functional>
#include <optional>
#include <string_view>

namespace rb {
// Offline EA3 ownership for the original raw-transport-unavailable branch.
class Ea3Keepalive {
  public:
    using Clock = std::function<uint64_t()>;
    using Backup = std::function<std::optional<PropertyDocument>(AvsArenaSpan)>;
    struct Peer {
        uint32_t token = 0, slot = 0;
        std::string name;
        uint32_t address = 0, shortInterval = 0, longInterval = 0;
        uint64_t started = 0;
        // Ordinal 29 snapshot. Without a probe transport these remain zero.
        uint32_t status = 0, sent = 0, received = 0;
    };
    struct State {
        uint32_t mutex, event;
        uint16_t process;
        uint64_t started;
        bool restored;
        std::vector<Peer> peers;
    };
    Ea3Keepalive(AvsDescriptors &, AvsMutexes &, AvsResourcePool &events, AvsBlockHeap &,
                 bool product, Clock, const Backup &);
    ~Ea3Keepalive();
    Ea3Keepalive(const Ea3Keepalive &) = delete;
    Ea3Keepalive &operator=(const Ea3Keepalive &) = delete;
    uint32_t add(std::string_view name, uint32_t address, uint32_t shortInterval,
                 uint32_t longInterval);
    bool remove(uint32_t token);
    State state() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rb
