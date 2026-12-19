#pragma once
#include "rb/AvsBlockHeap.hpp"
#include "rb/AvsEvent.hpp"
#include "rb/AvsTasks.hpp"
#include "rb/Property.hpp"
#include <array>
#include <functional>
#include <optional>

namespace rb {
// The two cabinet activity banks and the machine time bank. These are not
// player sessions, a result history, or a queue for online submissions.
class Ea3BookkeepingData {
  public:
    enum class Command : uint32_t {
        calendar,
        offsetSeconds,
        enable,
        enabled,
        reset,
        roll,
        series,
        add,
        summary,
        time,
        duration,
        variableSum,
        setVariable
    };
    struct Reply {
        uint32_t value = 0, signals = 0;
        std::vector<uint32_t> words;
    };
    struct Tick {
        uint32_t signals;
        uint64_t waitMs;
    };
    // Import is transactional per file. An invalid bank leaves defaults intact.
    bool import(unsigned bank, const PropertyDocument &);
    PropertyDocument document(unsigned bank) const;
    void begin(uint64_t now);
    Tick tick(uint64_t now, uint32_t signals, bool timedOut);
    Reply command(Command, uint32_t a, uint32_t b, uint64_t now);
    uint32_t rollover(uint64_t now);

  private:
    struct Bucket {
        uint32_t timestamp = 0, count = UINT32_MAX;
    };
    struct Income {
        std::array<Bucket, 8> days{};
        std::array<Bucket, 53> weeks{};
        std::array<uint32_t, 7> weekdays;
        std::array<uint32_t, 24> hours;
        uint8_t enabled = 0;
        Income();
        bool add(uint32_t hour, uint32_t amount);
        std::vector<uint32_t> read(uint32_t hour, uint32_t period) const;
    };
    struct Time {
        std::array<uint32_t, 4> counters{};
        std::array<uint32_t, 32> variables{};
        uint32_t sum(uint32_t mask) const;
    };
    static constexpr uint64_t defaultOffset = 0x1faff735400ull;
    uint32_t hour(uint64_t now) const;
    std::array<Income, 2> income_;
    Time time_;
    uint64_t offset_ = defaultOffset, started_ = 0;
    uint32_t initial_ = 0, previous_ = 0;
    bool calendar_ = false;
};

class Ea3Bookkeeping {
  public:
    using Clock = std::function<uint64_t()>;
    struct IO {
        std::function<std::optional<Bytes>(unsigned)> read;
        // The app supplies no writer for accounting data. An unavailable
        // writer is a failed request, never a successful in-memory save.
        std::function<bool(unsigned, const Bytes &)> write;
        std::function<void(unsigned)> writeError;
    };
    struct State {
        uint32_t mutex, event, task, loadedMask, invalidMask;
        uint32_t attempts, failures;
        uint64_t passes;
        bool entered, failed;
    };
    Ea3Bookkeeping(AvsDescriptors &, AvsMutexes &, AvsResourcePool &, AvsBlockHeap &, AvsTasks &,
                   Clock, IO);
    ~Ea3Bookkeeping();
    Ea3Bookkeeping(const Ea3Bookkeeping &) = delete;
    Ea3Bookkeeping &operator=(const Ea3Bookkeeping &) = delete;
    State state() const;
    Ea3BookkeepingData::Reply command(Ea3BookkeepingData::Command, uint32_t a = 0, uint32_t b = 0);
    bool waitForPass(uint64_t minimum, uint32_t timeoutMs) const;
    void stop() noexcept;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rb
