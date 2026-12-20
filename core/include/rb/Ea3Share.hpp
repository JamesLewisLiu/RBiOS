#pragma once
#include "rb/AvsAlarms.hpp"
#include "rb/AvsEvent.hpp"
#include "rb/AvsFinalizer.hpp"
#include "rb/AvsMountRegistry.hpp"
#include "rb/AvsStandardServices.hpp"
#include "rb/AvsTasks.hpp"
#include "rb/Ea3CachePeers.hpp"
#include "rb/Ea3Packages.hpp"
#include <functional>
#include <optional>

namespace rb {
// Original 10059680 image. Values are little-endian, including on ARM64.
struct Ea3ShareConfig {
    using Loader = std::function<std::optional<PropertyDocument>(std::string_view)>;
    std::array<uint8_t, 216> image{};
    uint32_t workspace = 0;
    bool loaded = false, overlay = false, badDebug = false;
    static Ea3ShareConfig load(AvsBlockHeap &, const Loader &, std::string_view path,
                               std::string_view software, const Property *debug, bool product,
                               std::optional<uint8_t> lineClass = {});
    uint16_t word(size_t at) const;
    uint32_t dword(size_t at) const;
    std::string directory() const;
    bool applyService(std::string_view path, bool product, uint32_t &discardGeneration,
                      const std::function<void()> &declineRemoval);
};

struct Ea3ShareSchedule {
    uint16_t coefficient = 0;
    uint32_t nextAccess = 0;
    using Clock = std::function<uint64_t(unsigned)>;
    static Ea3ShareSchedule initial(const Ea3ShareConfig &, std::string_view systemId, uint32_t now,
                                    const Clock &);
};

struct Ea3ShareFiles {
    uint64_t bytes = 0;
    uint32_t files = 0, partial = 0, checked = 0, refusedRemovals = 0, skipped = 0;
    bool opened = false;
    static Ea3ShareFiles scan(AvsMountRegistry &, AvsBlockHeap &, const Ea3ShareConfig &);
};

class Ea3Share {
  public:
    enum class Part { config, directory, entries, files, control, commands, server };
    enum class PeerPart { listener, selection, configuration, interfaceQuery };
    using BeforePart = std::function<void(Part)>;
    struct State {
        uint32_t mutex, entryMutex, entryPool, alarm, commandMutex, commandPool, event, task;
        uint32_t now, clockOffset, passes, finalizers;
        bool entered, failed;
        Ea3CacheListener::State listener;
        Ea3ShareCircle::State circle;
    };
    struct Input {
        const AvsBootEnvironment &environment;
        const Property *debug;
        std::string_view path;
        bool product;
        Ea3ShareConfig::Loader load;
        Ea3ShareSchedule::Clock clock;
        // Cache maintenance is unavailable on the read-only cabinet mount.
        // The observer receives counts only, never a path or an identifier.
        std::function<void(uint32_t)> denied;
    };
    Ea3Share(AvsDescriptors &, AvsMutexes &, AvsResourcePool &events, AvsTasks &, AvsAlarms &,
             AvsBlockHeap &, AvsMountRegistry &, const Input &, const BeforePart & = {});
    ~Ea3Share();
    Ea3Share(const Ea3Share &) = delete;
    Ea3Share &operator=(const Ea3Share &) = delete;
    void startPeers(AvsPrivateNetwork &, AvsNetworkBootstrap &, AvsSynchronizationPools &,
                    uint32_t semaphoreLimit, const Ea3CacheListener::Retry &,
                    const std::function<void(PeerPart)> & = {});
    Ea3Packages &finish(AvsResourcePool &events, Ea3Packages::Input, const Ea3Packages::BeforePart &);
    const Ea3ShareConfig &config() const;
    const Ea3ShareFiles &files() const;
    State state() const;
    bool applyService(std::string_view path);
    bool wakeCommands();
    bool waitForPass(uint32_t pass, uint32_t milliseconds) const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rb
