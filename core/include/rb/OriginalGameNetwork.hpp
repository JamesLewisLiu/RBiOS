#pragma once
#include "rb/AvsNetworkBootstrap.hpp"
#include "rb/Binary.hpp"
#include <functional>
#include <memory>

namespace rb {
struct OriginalRandom;
class OriginalGameXrpc;
// Local startup of the game's own network system, distinct from the EA3
// service client. The offline driver has no transfer or peer-accept API.
class OriginalGameNetwork {
  public:
    enum class Kind : uint32_t { stream, datagram };
    enum class Part {
        construct,
        reset,
        receive,
        datagram,
        stream,
        address,
        streamTable,
        datagramTable,
        publish,
        endpoint,
        forwarding
    };
    enum class Failure {
        none,
        udpOpen,
        udpBind,
        udpOption,
        tcpOpen,
        tcpOption,
        tcpBind,
        tcpListen,
        localAddress,
        subnetMask
    };
    struct Driver {
        virtual ~Driver() = default;
        virtual int32_t open(Kind) = 0;
        virtual int32_t bind(int32_t socket, uint16_t port) = 0;
        virtual int32_t enable(int32_t socket, unsigned option) = 0;
        virtual int32_t listen(int32_t socket, unsigned backlog) = 0;
        virtual void close(int32_t socket) noexcept = 0;
    };
    static std::unique_ptr<Driver> loopback(AvsDescriptors &, AvsPrivateNetwork &,
                                            AvsNetworkBootstrap &, AvsBlockHeap &);
    using Query = std::function<int32_t(unsigned, AvsArenaSpan)>;
    using Facility = std::function<std::optional<uint32_t>(unsigned, const char *)>;
    using Clock = std::function<uint32_t()>;
    using Before = std::function<void(Part)>;
    struct ServiceReply {
        uint32_t phase = 0, code = 0, detail = 0;
    };
    struct ServicePoll {
        bool started = false; // 1249841C, set by the cabinet service initializer
        std::function<ServiceReply(unsigned ordinal)> read = {};
    };
    struct ServiceInit {
        // The original boot poll waits one millisecond between pending observations.
        std::function<void()> wait;
        std::function<bool()> bindRequests;
    };
    static void pollService(AvsArenaSpan publication, const ServicePoll &);
    static bool initializeService(AvsArenaSpan, bool enabled, const Query &, ServicePoll &,
                                  const ServiceInit &);
    struct Inputs {
        std::unique_ptr<Driver> driver;
        Query interfaces;
        Facility facility;
        Clock ticks;
        ServicePoll service = {};
        std::function<std::unique_ptr<OriginalGameXrpc>()> createRpc = {};
    };
    struct MusicSearch {
        uint32_t state = 0, elapsed = 0, attempts = 0;
        uint8_t grade = 0, option = 0;
        unsigned friends = 0;
    };
    struct State {
        uint32_t allocations = 0, bytes = 0, receiveLists = 0, connectionSlots = 0;
        uint32_t streamBindings = 0, datagramBindings = 0;
        int32_t udp = 0, tcp = 0;
        Failure pairFailure = Failure::none;
        bool pairReady = false, endpointAllocated = false, forwardingReady = false;
        // Return from 1007DC80; not evidence of any connection or login.
        bool attempted = false, initialized = false;
        uint32_t offlineTicks = 0, heartbeatAttempts = 0, serviceState = 0;
        uint32_t serviceReason = 0, serviceCode = 0, serviceDetail = 0;
        uint32_t rpcTask = 0, rpcCapacity = 0, rpcFormat = 0;
        unsigned rpcModules = 0, rpcMethods = 0, rpcPublished = 0;
        MusicSearch musicSearch{};
        int32_t heartbeatResult = 0;
        bool heartbeatWithheld = false;
        std::array<uint8_t, 10> heartbeat{};
    };
    static constexpr uint16_t port = 5700;
    OriginalGameNetwork();
    ~OriginalGameNetwork();
    OriginalGameNetwork(const OriginalGameNetwork &) = delete;
    OriginalGameNetwork &operator=(const OriginalGameNetwork &) = delete;
    bool start(Inputs, const Before & = {});
    bool startService(Inputs &, bool enabled, const ServiceInit &);
    void pollOffline(const Inputs &);
    // 12477E7C keeps two idle callbacks and three independent lists.
    // The native lists replace the x86 sentinel addresses at +208, +236, +264.
    struct Auxiliary {
        std::array<uint8_t,188> image{};
        std::array<std::vector<Bytes>,3> pending;
        void reset();
    };
    void resetAuxiliary();
    const Auxiliary &auxiliary() const;
    bool beginGuest();
    int32_t guestStatus() const;
    uint32_t guestResult() const;
    void resetSession();
    void leaveResult();
    void beginMusicSession(unsigned mode,unsigned side,OriginalRandom &);
    bool pollMusicSession(bool cancel,const uint8_t *account,size_t accountSize,
                          const uint8_t *profile,size_t profileSize);
    void stop() noexcept;
    State state() const;
    bool modeFlag() const;
    bool matchingAvailable() const;
    void submitLocalSelection();
    bool finishLocalSelection();
    uint32_t battleSide() const;
    void resetSceneCompletion();
    bool beginModeChoice();
    void submitModeChoice(unsigned mode);
    std::optional<unsigned> takeModeChoice();
    bool tutorialCompletion(bool request);
    uint32_t binding(Kind, uint32_t key) const;
    std::vector<uint32_t> allocationSizes() const;
    const Bytes &record() const;
    const Bytes &publication() const;
    const Bytes &endpoint() const;
    const std::array<uint8_t, 1064> &connection(size_t) const;
    std::array<uint8_t, 4> subnetMask() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rb
