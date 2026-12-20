#pragma once
#include "rb/AvsStringBuffer.hpp"
#include "rb/Ea3Config.hpp"
#include <array>
#include <optional>

namespace rb {
// Volatile local input to ea3_new. No player data or transport handles are
// included. Views refer to the validated configuration owned by Ea3Bootstrap.
class Ea3ClientSetup {
  public:
    Ea3ClientSetup() = default;
    Ea3ClientSetup(const Ea3ClientSetup &) = delete;
    Ea3ClientSetup &operator=(const Ea3ClientSetup &) = delete;
    struct Arguments {
        std::array<std::string_view, 11> text;
        std::array<uint32_t, 14> words;
    };
    void configure(const Ea3ConfigImage &);
    void startServices(AvsDescriptors &, AvsMutexes &, const AvsBootEnvironment &);
    void startFacility(AvsDescriptors &, AvsMutexes &, const Ea3ConfigImage &);
    Arguments arguments(const Ea3ConfigImage &);
    // EA3 ordinal 32, selector 4. There is no location until an actual reply.
    using Calendar = std::array<int16_t, 64>;
    void publishFacility(Property, std::optional<Calendar> = {});
    std::optional<Calendar> facilityCalendar() const;
    std::optional<std::string> facilityString(const std::string &path, size_t capacity) const;
    // Selectors 6 (u16) and 9 (ip4); preserve the four address bytes verbatim.
    std::optional<uint32_t> facilityNumber(unsigned selector, const std::string &path) const;
    void releaseFacility() noexcept;
    void releaseServices() noexcept;
    void clearLocalTag() noexcept {
        localTag_ = 0;
    }
    const std::array<uint32_t, 9> &options() const {
        return options_;
    }
    uint16_t localTag() const {
        return localTag_;
    }
    uint32_t servicesMutex() const {
        return serviceLock_ ? serviceLock_->token() : 0;
    }
    uint32_t facilityMutex() const {
        return facilityLock_ ? facilityLock_->token() : 0;
    }
    bool addInfo(std::string_view name, std::string_view value);
    const AvsStringBuffer &info() const {
        return info_;
    }
    std::string_view encoding() const {
        return encoding_;
    }

  private:
    std::array<uint32_t, 9> options_{};
    uint16_t localTag_ = 0;
    std::unique_ptr<AvsServiceMutex> serviceLock_, facilityLock_;
    std::array<uint8_t, 1976> storage_{};
    AvsStringBuffer info_{{storage_.data(), storage_.size()}};
    std::optional<Property> facility_;
    std::optional<Calendar> calendar_;
    std::string encoding_, software_;
};
} // namespace rb
