#pragma once
#include "rb/AvsEvent.hpp"
#include "rb/AvsTasks.hpp"
#include "rb/Ea3ClientSetup.hpp"
#include "rb/Ea3StateMachine.hpp"
#include <functional>

namespace rb {
class Ea3TrackerEvents;
class Ea3MessageEvents;
class Ea3EventLoop;
class Ea3ServiceList;
class Ea3Xrpc;
// Primary (no parent) branch of 1000BE98. Registered machine state and a
// waiting XRPC worker do not constitute an active EA3 connection.
class Ea3PrimaryClient {
  public:
    enum class Part { xrpc, core };
    using BeforePart = std::function<void(Part)>;
    using Clock = std::function<uint64_t()>;
    using Kind = Ea3StateMachine::Kind;
    struct Notice {
        uint32_t status = 0, detail = 0;
        bool present = false;
    };
    struct Notices {
        std::array<Notice, 6> machines{};
        bool trackerReady = false, halted = false;
        bool eventFlag344 = false, eventFlag345 = false;
    };
    struct Work {
        std::function<void()> perform;
        std::function<void(bool)> complete;
    };
    struct State {
        uint32_t event, worker, wake, completion, rpcMutex, coreMutex, eventMutex;
        uint32_t bufferCapacity, format, timeout, operationMask, machineCount;
        bool workerEntered;
    };
    // The source string storage belongs to the enclosing startup owner and
    // must outlive this object. No string values are exposed in State.
    Ea3PrimaryClient(AvsDescriptors &, AvsMutexes &, AvsResourcePool &events, AvsTasks &,
                     AvsBlockHeap &, const Ea3ClientSetup::Arguments &, bool pcbEvent,
                     const Clock &, const BeforePart & = {});
    ~Ea3PrimaryClient();
    Ea3PrimaryClient(const Ea3PrimaryClient &) = delete;
    Ea3PrimaryClient &operator=(const Ea3PrimaryClient &) = delete;
    State state() const;
    Notices notices() const;
    void resumeServices();
    void haltServices();
    // Registration does not submit an event. Names are retained until the
    // PCB event machine is retired, independently of the POS option tree.
    bool registerEventName(std::string_view);
    // Startup flag in the tracker record, not the PCB event queue capacity.
    void requestEacoinTracking();
    bool eacoinTrackingRequested() const;
    size_t eventNameCount() const;
    std::string_view eventName(size_t) const;
    const Ea3StateMachine *machine(Kind) const;
    Ea3StateMachine::Transition dispatch(Kind, unsigned column, const Ea3StateMachine::Handler &);
    static uint32_t format(std::string_view encoding);

  private:
    friend class Ea3EventLoop;
    void bindEventTask(uint32_t task);
    uint32_t waitEvents(uint64_t timeout, bool &expired);
    bool signalEvents(uint32_t mask);
    void updateGroup(uint32_t group,std::optional<Kind> owner,uint32_t mask);
    std::optional<int32_t> submitServices(Ea3Xrpc &,Ea3ServiceList &,bool enabled,Work);
    void drainRequests();
    std::optional<int32_t> submitMethod(Ea3Xrpc &,Ea3ServiceList &,Kind,bool enabled,Work);
    std::string_view software() const;
    AvsArenaSpan machineStorage(Kind);
    Ea3MessageEvents messageEvents();
    Ea3TrackerEvents trackerEvents();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
// EA3 ordinal 2 creates a standalone XRPC transport owner. It has no
// primary service machines, identifiers or implicit request.
class Ea3StandaloneClient {
  public:
    Ea3StandaloneClient(AvsDescriptors &,AvsMutexes &,AvsResourcePool &,AvsTasks &,
                        AvsBlockHeap &,uint32_t capacity,std::string_view encoding);
    ~Ea3StandaloneClient();
    Ea3PrimaryClient::State state() const;
  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rb
