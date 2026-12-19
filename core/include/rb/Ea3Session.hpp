#pragma once
#include "rb/AvsEvent.hpp"
#include "rb/AvsTasks.hpp"
#include "rb/Property.hpp"
#include <atomic>
#include <condition_variable>

namespace rb {
// Idle XRPC session manager, before any player/card is present. The card
// group comes from the software configuration, not a user's card number.
class Ea3Session {
  public:
    struct Handles {
        uint32_t mutex, wake, completion, task;
    };
    static std::string cardGroup(const Property &);
    Ea3Session(const Property &, AvsDescriptors &, AvsMutexes &, AvsResourcePool &events,
               AvsTasks &);
    ~Ea3Session();
    Ea3Session(const Ea3Session &) = delete;
    Ea3Session &operator=(const Ea3Session &) = delete;
    Handles handles() const;
    const std::string &group() const {
        return group_;
    }
    bool wakeAndWait(uint32_t milliseconds);

  private:
    static int32_t worker(uintptr_t);
    void stop();
    std::string group_;
    AvsTasks &tasks_;
    std::unique_ptr<AvsServiceMutex> mutex_;
    std::unique_ptr<AvsEvent> wake_, completion_;
    uint32_t task_ = 0;
    std::atomic<bool> stopping_{false};
    std::mutex lifecycle_;
    std::condition_variable progress_;
    uint64_t passes_ = 0;
    bool entered_ = false, failed_ = false;
};
} // namespace rb
