#pragma once
#include "rb/AvsPropertyStat.hpp"
#include "rb/Ea3PrimaryClient.hpp"
#include <array>
#include <optional>

namespace rb {
// Cabinet-side configuration, not payment execution or a saved player profile.
class Ea3Pos {
  public:
    enum class Part { configuration, options, rules };
    using BeforePart = std::function<void(Part)>;
    using Loader = std::function<std::optional<PropertyDocument>(AvsArenaSpan)>;
    struct Slot {
        uint8_t player, fromCoins, toCredits;
    };
    struct Rule {
        enum class Kind { consume, coin, service };
        Kind kind;
        std::string path, event;
        uint8_t player = 0, credits = 0;
        std::array<uint8_t, 4> slots{};
        uint8_t slotCount = 0;
    };
    Ea3Pos(AvsDescriptors &, AvsMutexes &, AvsBlockHeap &, Ea3PrimaryClient &, const Property &,
           uint32_t slotCount, uint32_t optionCapacity, const Loader &, const BeforePart & = {});
    uint32_t mutexToken() const {
        return mutex_.token();
    }
    uint8_t slotCapacity() const {
        return capacity_;
    }
    uint8_t freeplaySetting() const {
        return freeplay_;
    }
    uint32_t unregisteredNames() const {
        return nameFailures_;
    }
    Slot slot(size_t id) const;
    // Volatile cabinet slots only. No bookkeeping or payment transport.
    std::optional<bool> canConsume(std::string_view path);
    bool postLocal(std::string_view path);
    uint32_t credits(unsigned player);
    struct Balance { uint32_t credits, coins; };
    std::optional<Balance> balance(std::string_view path);
    const AvsPropertyStat &configStat() const {
        return stat_;
    }
    const std::vector<Rule> &rules() const {
        return rules_;
    }

  private:
    uint32_t creditsLocked(unsigned player) const;
    void visit(const Property &, const std::string &path);
    struct Binding {
        uint8_t id;
        Slot settings;
    };
    Binding resolveSlot(const Property &) const;
    void registerRule(Rule &, const std::array<Binding, 4> &);
    AvsServiceMutex mutex_;
    Ea3PrimaryClient &client_;
    uint8_t capacity_, freeplay_ = 0;
    uint32_t nameFailures_ = 0;
    AvsPropertyStat stat_{};
    AvsBlockHeap::Lease slots_, configuration_, optionWork_;
    Property configRoot_, optionsRoot_;
    std::vector<Rule> rules_;
};
} // namespace rb
