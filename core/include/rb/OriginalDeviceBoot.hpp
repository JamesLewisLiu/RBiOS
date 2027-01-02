#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <memory>

namespace rb {
class AvsNativeFilesystem;
class AvsTasks;
class CabinetControls;

// The game-owned worker, not the earlier InitializeWinIo probe. The public
// snapshot crosses the thread boundary by value; the worker never writes to
// the process table or to a live label.
class OriginalDeviceBoot {
  public:
    enum class Port { interrupt, bulk };
    struct Endpoint {
        virtual ~Endpoint() = default;
    };
    using OpenPort = std::function<std::unique_ptr<Endpoint>(Port)>;
    using SecuritySlots = std::array<int32_t, 2>;
    using ReadSecuritySlots = SecuritySlots (*)() noexcept;
    struct DataResult {
        uint32_t eligible = 0, repaired = 0;
    };
    struct NetworkResult {
        bool ready = false;
        uint32_t state = 0, code = 0;
        int32_t detail = 0;
    };
    // The frame owner alone may mutate BM2D, game data and the network record.
    struct Services {
        std::function<DataResult()> loadData;
        std::function<NetworkResult()> startNetwork;
    };
    struct State {
        uint32_t task = 0, phase = 0, delays = 0, timeout = 0, openAttempts = 0;
        int32_t admission = 0, factoryMount = 0, deviceResult = 0, status = 0, detail = 0;
        bool factoryChecked = false, factoryMarker = false, factoryUnmounted = false;
        bool portProvider = false;
        bool nativeInput = false, nativeReady = false;
        uint32_t settleTicks = 0, inputSamples = 0;
        int32_t securityStatus = 0, securityDetail = 0, securityResult = 0;
        SecuritySlots securitySlots{};
        int32_t backupStatus = 0, backupDetail = 0, gameDataStatus = 0, gameDataDetail = 0;
        int32_t cardStatus = 0, cardDetail = 0, lampStatus = 0, lampDetail = 0;
        int32_t networkStatus = 0, networkDetail = 0;
        uint32_t networkCode = 0, networkState = 0;
        bool cardPanel = false, lampPreview = false, backupResetUnavailable = false;
        DataResult charts{};
        bool running = false, workerError = false, joined = false, failed = false;
    };
    OriginalDeviceBoot(AvsNativeFilesystem &, AvsTasks &, OpenPort = {},
                       std::shared_ptr<CabinetControls> = {}, ReadSecuritySlots = nullptr,
                       Services = {});
    ~OriginalDeviceBoot();
    OriginalDeviceBoot(const OriginalDeviceBoot &) = delete;
    OriginalDeviceBoot &operator=(const OriginalDeviceBoot &) = delete;
    bool start();
    State collect();
    State state() const;
    void stop() noexcept;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rb
