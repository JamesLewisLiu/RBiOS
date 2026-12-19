#pragma once
#include "rb/AvsAlarms.hpp"
#include "rb/AvsBootConfig.hpp"
#include "rb/AvsMutexes.hpp"
#include <string>

namespace rb {
class AvsBootClock {
public:
    using Milliseconds = std::function<uint64_t()>;
    struct Sources {
        Milliseconds wall, monotonic;
        int32_t standardUtcOffset;
    };
    struct Settings {
        std::string configFile;
        int32_t gmtOffset, localOffset, platformOffset;
        int64_t debugMilliseconds;
    };
    static Sources nativeSources(int32_t standardUtcOffset);
    AvsBootClock(AvsDescriptors &, AvsMutexes &, AvsAlarms &, const AvsBootConfigImage &, Sources);
    ~AvsBootClock();
    AvsBootClock(const AvsBootClock &) = delete;
    AvsBootClock &operator=(const AvsBootClock &) = delete;
    // 10019900 raw clock dispatch, before higher-level local/debug adjustments.
    uint64_t rawMilliseconds(unsigned index) const;
    uint64_t milliseconds(unsigned index) const;
    using NetworkTime = std::function<uint64_t(unsigned)>;
    void installNetworkTime(NetworkTime);
    void removeNetworkTime();
    const Settings &settings() const { return settings_; }
    struct Offsets { int32_t gmt, local; };
    Offsets current() const { return current_; }
    void setOffsets(Offsets values);
    uint32_t alarmToken() const { return alarm_; }
    uint32_t mutexToken() const;
private:
    struct State;
    Settings settings_{};
    Offsets current_{};
    AvsAlarms &alarms_;
    std::shared_ptr<State> state_;
    uint32_t alarm_ = 0;
    mutable std::mutex bindingMutex_;
    NetworkTime networkTime_;
};
} // namespace rb
