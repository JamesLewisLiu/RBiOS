#pragma once
#include "rb/Ea3Config.hpp"
#include "rb/Ea3PrimaryClient.hpp"
#include <functional>

namespace rb {
// 10015D40 prepares capacity, not attached players or active EA3 sessions.
class Ea3SecondaryClients {
  public:
    enum class Part { pos, packages };
    using BeforePart = std::function<void(Part)>;
    struct Work {
        uint32_t configurationBytes, optionBytes, mutex;
        uint8_t slots;
        uint16_t packageEntries;
    };
    Ea3SecondaryClients(AvsDescriptors &, AvsMutexes &, AvsBlockHeap &, Ea3PrimaryClient &,
                        const Ea3ConfigImage &, uint16_t packageEntries, const BeforePart & = {});
    ~Ea3SecondaryClients();
    Ea3SecondaryClients(const Ea3SecondaryClients &) = delete;
    Ea3SecondaryClients &operator=(const Ea3SecondaryClients &) = delete;
    Ea3PrimaryClient &primary() const;
    uint8_t count() const;
    Work work(unsigned id) const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rb
