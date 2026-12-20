#pragma once
#include "rb/AvsNetworkBootstrap.hpp"
#include "rb/AvsTasks.hpp"
#include <atomic>
#include <functional>
#include <memory>
#include <string_view>

namespace rb {
struct Ea3ShareConfig;
// The file-sharing socket belongs to the original client. The offline adapter
// can neither expose a LAN service nor read or serve a peer's data.
class Ea3CacheListener {
  public:
    static constexpr int32_t timeout = int32_t(0x80081000u);
    struct Driver {
        virtual ~Driver() = default;
        virtual int32_t open() = 0;
        virtual bool option(unsigned option, uint32_t value) = 0;
        virtual bool bind(uint16_t port) = 0;
        virtual bool listen(unsigned backlog) = 0;
        virtual uint16_t port() const = 0;
        // A positive return owns an accepted child until releasePeer().
        virtual int32_t accept(uint32_t &address, const std::atomic<bool> &stop) = 0;
        virtual void releasePeer() = 0;
    };
    using Retry = std::function<bool()>; // interruptible one-second delay, false on cancellation
    using PeerGate = std::function<bool(uint32_t)>;
    struct State {
        uint32_t socket = 0, task = 0, bindCalls = 0, warnings = 0, optionFailures = 0;
        uint32_t timeouts = 0, errors = 0, refused = 0;
        uint16_t port = 0;
        bool entered = false, listening = false, failed = false;
    };
    static std::unique_ptr<Driver> loopback(AvsDescriptors &, AvsPrivateNetwork &,
                                            AvsNetworkBootstrap &, AvsBlockHeap &);
    Ea3CacheListener(AvsTasks &, std::unique_ptr<Driver>, uint16_t port, Retry, PeerGate);
    ~Ea3CacheListener();
    Ea3CacheListener(const Ea3CacheListener &) = delete;
    Ea3CacheListener &operator=(const Ea3CacheListener &) = delete;
    State state() const;
    bool waitForRefusal(uint32_t count, uint32_t milliseconds) const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// 1002DD30, 1002E638. All words are native values for the original packed
// tag and filter; the model and version are not host strings in these records.
struct Ea3CircleFilter {
    using Tag = std::array<uint32_t, 4>;
    std::array<uint32_t, 20> words{};
    static std::optional<Tag> parseTag(std::string_view);
    static std::optional<Ea3CircleFilter> parse(std::string_view);
    bool matches(const Tag &) const;
};

class Ea3ShareCircle {
  public:
    enum class Stage { configuration, interfaceQuery };
    using BeforeStage = std::function<void(Stage)>;
    enum class Failure {
        none,
        badTag,
        badFilter,
        badMask,
        memory,
        condition,
        interfaceUnavailable,
        adapterDown,
        loopback,
        tooManyModels
    };
    struct State {
        uint32_t allowMutex = 0, commMutex = 0, workBytes = 0;
        uint16_t nodes = 0, slots = 0;
        uint8_t interfaceIndex = 0;
        Failure failure = Failure::none;
        bool parsed = false;
        std::array<uint8_t, 4> localAddress{};
        uint32_t localId = 0;
    };
    // Selector 7 returns a byte count or a negative status. No host adapter
    // discovery is attempted by the default offline profile.
    using Interfaces = std::function<int32_t(std::array<uint8_t, 224> &)>;
    Ea3ShareCircle();
    ~Ea3ShareCircle();
    Ea3ShareCircle(const Ea3ShareCircle &) = delete;
    Ea3ShareCircle &operator=(const Ea3ShareCircle &) = delete;
    void start(AvsDescriptors &, AvsMutexes &, AvsBlockHeap &, AvsResourcePool &conditionStates,
               uint32_t semaphoreLimit, const Ea3ShareConfig &, std::string_view software,
               const Interfaces & = {}, const BeforeStage & = {});
    void stop() noexcept;
    State state() const;
    bool permits(uint32_t address, uint32_t now) const;
    static std::string configuration(const Ea3ShareConfig &);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rb
