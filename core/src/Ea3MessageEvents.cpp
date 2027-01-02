#include "rb/Ea3MessageEvents.hpp"
#include "rb/Ea3MessageBuffer.hpp"
#include <algorithm>
#include <cstring>
#include <string_view>
#include <utility>

namespace rb {
namespace {
constexpr auto kind = Ea3StateMachine::Kind::message;
constexpr uint64_t minimumDelay = 180000;

template <class T> T load(const uint8_t *p) {
    T value;
    std::memcpy(&value, p, sizeof(value));
    return value;
}
template <class T> void store(uint8_t *p, T value) {
    std::memcpy(p, &value, sizeof(value));
}

// 1002B300 uses a 16-byte destination. AVS 216 terminates a truncated
// string, then AVS 233 reads a decimal prefix with 32-bit wraparound.
uint32_t callbackValue(std::string_view text) {
    text = text.substr(0, 15);
    while (!text.empty() && (text.front() == ' ' || (text.front() >= '\t' && text.front() <= '\r')))
        text.remove_prefix(1);
    const bool negative = !text.empty() && text.front() == '-';
    if (negative || (!text.empty() && text.front() == '+'))
        text.remove_prefix(1);
    uint32_t value = 0;
    for (char c : text) {
        if (c < '0' || c > '9')
            break;
        value = value * 10u + uint32_t(c - '0');
    }
    return negative ? 0u - value : value;
}
} // namespace

Ea3MessageEvents::Ea3MessageEvents(AvsArenaSpan primary, AvsArenaSpan machine) {
    if (!primary.data || primary.size < 156 || !machine.data ||
        machine.size < Ea3StateMachine::layout(kind).recordBytes)
        throw Error("Missing primary message storage");
    mask_ = primary.data + 112;
    machine_ = machine.data;
}

uint32_t Ea3MessageEvents::receiveReply(ea3response::Result fields, const Property *response,
                                        Ea3MessageBuffer *buffer, uint64_t now) {
    if (!expected_ || reply_ || fields.result > 0)
        throw Error("Unexpected message callback");
    if (fields.result == 0) {
        const auto *method = response ? ea3response::method(*response, "message") : nullptr;
        if (!buffer || !method || ea3response::inspect(*response, "message").result != 0)
            throw Error("Missing or rejected message response");
        reply_ = Reply{buffer, now, *method};
        store(machine_ + 188, uint32_t(now / 1000)); // 10029E90
    } else {
        reply_ = Reply{nullptr, 0, {}};
    }
    // 1002B5F0 copies five words relative to the request block at +184.
    store(machine_ + 192, fields.result);
    store(machine_ + 196, fields.transport);
    store(machine_ + 200, fields.status);
    store(machine_ + 204, fields.auxiliary);
    store(machine_ + 208, fields.lifetime);
    return responseBit;
}

void Ea3MessageEvents::expired(uint32_t bits) {
    if (bits & retryBit)
        store(machine_ + 232, 0u);
}

void Ea3MessageEvents::removeRetry(Ea3EventLoop::Timers &timers) {
    // 10026380 is also the common unlink step in c, G and R.
    if (load<uint32_t>(machine_ + 232)) {
        store(machine_ + 232, 0u);
        timers.cancel(kind);
    }
}

void Ea3MessageEvents::scheduleRetry(uint64_t deadline, Ea3EventLoop::Timers &timers) {
    store(machine_ + 216, deadline);
    store(machine_ + 232, retryBit);
    timers.arm(kind, deadline, retryBit);
}

int32_t Ea3MessageEvents::action(char key, int32_t submission, uint64_t now,
                                 Ea3EventLoop::Timers &timers) {
    switch (key) {
    case 'a':
    case 'f':
        // 1002B1C0 masks reset and retry only on admission. The native
        // buffer reserves its inactive bank at publication, on the owner.
        if (expected_)
            return -1;
        window_.reset();
        if (submission < 0)
            return -1;
        std::memset(machine_ + 184, 0, 8); // 1002A1B0 / 100273D0
        expected_ = key == 'a' ? 'c' : 'G';
        store(mask_, load<uint32_t>(mask_) & ~pendingMask);
        return 0;
    case 'E':
    case 'R':
        if (expected_)
            throw Error("Message request still pending");
        window_.reset();
        removeRetry(timers);
        if (key == 'R') {
            // 1002B4F0 retries a locally declined renewal after three minutes.
            scheduleRetry(now + minimumDelay, timers);
            store(mask_, load<uint32_t>(mask_) | pendingMask);
        }
        return 0;
    case 'c':
    case 'G':
        break;
    default:
        throw Error("Unsupported message action");
    }

    // 1002B220 and 1002B4D0 select the initial and renewal paths of 1002B240.
    if (expected_ != key || !reply_)
        throw Error("Missing or mismatched message callback");
    const auto reply = std::exchange(reply_, std::nullopt);
    expected_ = 0;
    removeRetry(timers);
    rejected_ = false;
    auto result = load<int32_t>(machine_ + 192);
    if (result == 0) {
        if (reply->buffer && reply->buffer->publishResponse(reply->method, reply->receivedAt)) {
            // 1002B2B6 sign-extends expire before converting to milliseconds.
            const auto lifetime = load<int32_t>(machine_ + 208);
            const int64_t duration = int64_t(lifetime ? lifetime : 1800) * 1000;
            store(machine_ + 176, now + uint64_t(duration));
            readTrackerWindow(*reply->buffer, uint32_t(now / 1000));
        } else {
            // 1000EC28 converts a rejected method reader to a failed callback.
            rejected_ = true;
            result = -10;
            store(machine_ + 192, result);
        }
    }
    store(mask_, load<uint32_t>(mask_) | pendingMask);
    if (result != 0 && key == 'c') {
        const auto detail = result == -18   ? load<uint32_t>(machine_ + 200)
                            : result == -11 ? load<uint32_t>(machine_ + 196)
                                            : 900u - uint32_t(result);
        store(machine_ + 40, detail);
        return -1;
    }
    // A failed renewal retains the previous expiry, even when it has passed.
    // 1002B409 compares unsigned absolute times before taking the half interval.
    const auto expiry = load<uint64_t>(machine_ + 176);
    const auto delay = expiry > now + 2 * minimumDelay ? (expiry - now) / 2 : minimumDelay;
    scheduleRetry(now + delay, timers);
    return 0;
}

void Ea3MessageEvents::readTrackerWindow(const Ea3MessageBuffer &buffer, uint32_t seconds) {
    // 1000AB40 -> 10026C40. Prefer the latest active start, otherwise the
    // earliest start within one hour. Equal starts take the last item's data.
    constexpr std::string_view name = "sys.pcbtracker.alive.callback";
    const auto items = buffer.snapshot();
    const Ea3MessageBuffer::Item *active = nullptr, *future = nullptr;
    uint32_t end = 0;
    for (const auto &item : items) {
        if (item.name != name || item.end <= seconds)
            continue;
        if (item.start <= seconds) {
            if (!active || item.start >= active->start)
                active = &item;
            end = std::max(end, item.end);
        } else if (!future || item.start <= future->start) {
            future = &item;
        }
    }
    if (!active) {
        if (!future || future->start > seconds + 3600u)
            return;
        active = future;
        end = active->end;
        for (const auto &item : items)
            if (item.name == name && item.start <= active->start && active->start <= item.end)
                end = std::max(end, item.end);
    }
    // 1000ABDD clears the relative end for signed intervals over one day.
    if (int32_t(end - seconds) > 86400)
        end = seconds;
    window_ = TrackerWindow{std::max(seconds, active->start), end, callbackValue(active->data)};
}

uint32_t Ea3MessageEvents::takeTrackerWake(AvsArenaSpan tracker) {
    if (!window_)
        return 0;
    if (!tracker.data ||
        tracker.size < Ea3StateMachine::layout(Ea3StateMachine::Kind::tracker).recordBytes)
        throw Error("Missing tracker window storage");
    // 100094D0 suppresses a repeated value even when the window changes.
    const auto window = *window_;
    window_.reset();
    if (load<uint32_t>(tracker.data + 340) == window.value)
        return 0;
    store(tracker.data + 332, window.start);
    store(tracker.data + 336, window.end);
    store(tracker.data + 340, window.value);
    return trackerWakeBit;
}
} // namespace rb
