#pragma once
#include "rb/Ea3PrimaryClient.hpp"
#include "rb/Ea3Xrpc.hpp"
#include "rb/Protocol.hpp"
#include <array>
#include <initializer_list>
#include <memory>
#include <vector>

namespace rb {
// The seven game-side module owners share one standalone EA3 client.
// Registration creates no request and never indicates session readiness.
class OriginalGameXrpc {
  public:
    static constexpr size_t moduleCount = 7, moduleBytes = 0x23c;
    static constexpr uint32_t capacity = 0x400000;
    struct Definition {
        std::string_view name;
        uint32_t bytes;
        bool excluded = false;
        // 1009EBC0 and 1009ED00 return the same first three fields.
        uint32_t field16 = 0;
        uint8_t field21 = 1, field22 = 1;
    };
    struct Table {
        std::vector<Definition> methods;
        std::vector<Ea3Xrpc::Method> entries;
        Ea3Xrpc::Module route;
        Table(std::string_view module, std::string_view service, std::initializer_list<Definition>);
        Table(const Table &) = delete;
        Table &operator=(const Table &) = delete;
    };
    using Tables = std::array<Table,moduleCount>;
    static const Tables &tables();

    struct Context {
        AvsDescriptors &descriptors;
        AvsMutexes &mutexes;
        AvsResourcePool &events;
        AvsTasks &tasks;
        AvsBlockHeap &heap;
        Ea3Xrpc &registry;
    };
    struct State {
        uint32_t task = 0, bufferCapacity = 0, format = 0;
        unsigned modules = 0, methods = 0, published = 0;
    };
    explicit OriginalGameXrpc(const Context &);
    OriginalGameXrpc(const OriginalGameXrpc &) = delete;
    OriginalGameXrpc &operator=(const OriginalGameXrpc &) = delete;
    const State &state() const { return state_; }
    XrpcCallbackState &playerStart();

  private:
    struct MethodOwner {
        Bytes record;
        XrpcCallbackState callback;
    };
    struct ModuleOwner {
        std::array<uint8_t,moduleBytes> record{};
        std::vector<MethodOwner> methods;
    };
    // Destroy method storage before joining the idle client, as in 1009F300.
    Ea3StandaloneClient client_;
    std::array<ModuleOwner,moduleCount> modules_{};
    State state_{};
};
} // namespace rb
