#include "rb/AvsBootClock.hpp"
#include <algorithm>
#include <chrono>
#include <stdexcept>

namespace rb {
namespace {
int32_t signedField(const AvsBootConfigImage &image, size_t offset) {
    uint32_t value = 0;
    for (unsigned i = 0; i < 4; ++i) value |= uint32_t(image[offset + i]) << (8 * i);
    return int32_t(value);
}
} // namespace
struct AvsBootClock::State {
    Sources sources;
    uint64_t origin, previous, elapsed = 0, correction = 0;
    AvsServiceMutex mutex;
    State(AvsDescriptors &d, AvsMutexes &m, Sources source)
        : sources(std::move(source)), origin(sources.wall()), previous(sources.monotonic()),
          mutex(d, m, "clock") {}
    void adjust() {
        std::lock_guard<AvsServiceMutex> guard(mutex);
        const auto now = sources.monotonic();
        const auto delta = sources.wall() - origin;
        elapsed += now - previous;
        previous = now;
        // 10040FD0 uses unsigned deltas and never reduces an existing correction.
        if (delta > elapsed) correction = std::max(correction, delta - elapsed);
    }
    uint64_t corrected() {
        std::lock_guard<AvsServiceMutex> guard(mutex);
        return origin + elapsed + (sources.monotonic() - previous) + correction;
    }
};
AvsBootClock::Sources AvsBootClock::nativeSources(int32_t offset) {
    using namespace std::chrono;
    return {[] { return uint64_t(duration_cast<std::chrono::milliseconds>(system_clock::now().time_since_epoch()).count()); },
            [] { return uint64_t(duration_cast<std::chrono::milliseconds>(steady_clock::now().time_since_epoch()).count()); },
            offset};
}
AvsBootClock::AvsBootClock(AvsDescriptors &d, AvsMutexes &m, AvsAlarms &alarms,
                           const AvsBootConfigImage &image, Sources sources) : alarms_(alarms) {
    auto first = image.begin() + 2272;
    const auto end = std::find(first, first + 256, 0);
    if (end == first + 256) throw std::invalid_argument("AVS clock path is not terminated");
    settings_.configFile.assign(first, end);
    settings_.platformOffset = sources.standardUtcOffset;
    current_.gmt = settings_.platformOffset;
    state_ = std::make_shared<State>(d, m, std::move(sources));
    // A retiring alarm may already be in the dispatcher's due list. Never
    // capture the clock owner or touch released state from that callback.
    const int32_t token = alarms_.create([weak = std::weak_ptr<State>(state_)](uint64_t) {
        auto state = weak.lock();
        if (!state) return false;
        state->adjust();
        return true;
    });
    if (token <= 0) throw std::runtime_error("AVS time service cannot allocate alarm");
    alarm_ = uint32_t(token);
    try {
        state_->adjust();
        if (alarms_.set(alarm_, 60000) < 0) throw std::runtime_error("AVS clock alarm scheduling failed");
    } catch (...) { alarms_.destroy(alarm_); throw; }
    const auto offset = signedField(image, 2260);
    settings_.gmtOffset = offset < -86399 || offset > 86399 ? settings_.platformOffset : offset;
    settings_.localOffset = signedField(image, 2264);
    settings_.debugMilliseconds = int64_t(signedField(image, 2268)) * 1000;
}
void AvsBootClock::setOffsets(Offsets values) {
    // 10019720 and 10019550 command 8 both retain the previous GMT value
    // outside the valid range, but always replace the local offset.
    if (values.gmt >= -86399 && values.gmt <= 86399) current_.gmt = values.gmt;
    current_.local = values.local;
}
AvsBootClock::~AvsBootClock() { alarms_.destroy(alarm_); }
uint32_t AvsBootClock::mutexToken() const { return state_->mutex.token(); }
uint64_t AvsBootClock::rawMilliseconds(unsigned index) const {
    if (index >= 7) throw std::out_of_range("AVS clock index");
    if (index == 4) return state_->sources.wall();
    if (index == 2 || index == 6) return state_->sources.monotonic();
    return state_->corrected();
}
void AvsBootClock::installNetworkTime(NetworkTime read) {
    std::lock_guard<std::mutex> lock(bindingMutex_);
    if (!read || networkTime_) throw std::logic_error("AVS clock binding is missing or already installed");
    networkTime_ = std::move(read);
}
void AvsBootClock::removeNetworkTime() {
    std::lock_guard<std::mutex> lock(bindingMutex_);
    networkTime_ = {};
}
uint64_t AvsBootClock::milliseconds(unsigned index) const {
    // Export 155: source clocks 5 and 6 must not accumulate a debug offset.
    if (index > 6) return 0;
    if (index >= 5) return rawMilliseconds(index);
    if (index == 1 || index == 3) {
        std::lock_guard<std::mutex> lock(bindingMutex_);
        if (networkTime_) return networkTime_(index) + uint64_t(settings_.debugMilliseconds);
    }
    return rawMilliseconds(index) + uint64_t(settings_.debugMilliseconds);
}
} // namespace rb
