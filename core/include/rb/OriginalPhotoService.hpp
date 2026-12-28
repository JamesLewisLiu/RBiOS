#pragma once
#include "rb/AvsArena.hpp"
#include "rb/Property.hpp"
#include <array>
#include <functional>
#include <memory>
#include <optional>

namespace rb {
class AvsDescriptors;
class AvsMutexes;
class AvsResourcePool;
class AvsTasks;
class AvsBlockHeap;

// The service borrows the enclosing AVS and EA3 owners. It never reads the
// user's photo library or submits a network transaction on the idle path.
class OriginalPhotoService {
  public:
    struct Context {
        AvsDescriptors &descriptors;
        AvsMutexes &mutexes;
        AvsResourcePool &events;
        AvsTasks &tasks;
        AvsBlockHeap &privateHeap, &standardHeap;
        std::function<std::optional<PropertyDocument>()> load;
        std::function<void()> registerModule;
        std::function<bool()> available;
    };
    using Config = std::array<uint8_t,24>;
    struct State {
        Config config{};
        std::array<uint32_t,6> requests{};
        uint32_t rpcTask = 0, worker = 0, event = 0, mutex = 0, statusMutex = 0;
        uint32_t capacity = 0, format = 0, polls = 0;
        bool enabled = false, waiting = false, idle = false, failed = false;
    };
    static Config import(const Property &);
    explicit OriginalPhotoService(const Context &);
    ~OriginalPhotoService();
    OriginalPhotoService(const OriginalPhotoService &) = delete;
    OriginalPhotoService &operator=(const OriginalPhotoService &) = delete;
    State state() const;
    void stop() noexcept;
  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rb
