#pragma once
#include "rb/AvsBlockHeap.hpp"
#include <array>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace rb {
class Ea3Bootstrap;
// Registration-only state. A route is not a successful method invocation.
// Only the recovered type-1 method tables are admitted; no x86 function
// addresses are used as callable native pointers.
class Ea3Xrpc {
  public:
    struct Interface {
        std::array<uint8_t, 4> ipv4;
        std::array<uint8_t, 6> hardware;
    };
    using Clock = std::function<uint64_t()>;
    enum class Binding {
        servicesGet,
        pcbtrackerAlive,
        pcbeventPut,
        messageGet,
        facilityGet,
        apsmanagerGetstat,
        sidmgrCreate,
        sidmgrOpen,
        sidmgrTouch,
        sidmgrBranch,
        sidmgrClose,
        cardInquire,
        cardGetRefId,
        cardAuthPass,
        cardBindModel,
        cardBindCard,
        cardGetKeepSpan,
        cardGetKeepRemain,
        cardGetDataList,
        packageList,
        packageIntend,
        userdataRead,
        userdataWrite,
        useridCtou,
        useridAddUser,
        useridAddCard,
        downloadDone,
        downloadProgress,
        coinCheckin,
        coinCheckout,
        coinConsume,
        coinGetBalance,
        coinGetStatus,
        coinTouch,
        coinOperatorChange,
        coinOperatorCheckin,
        coinOperatorCheckout,
        coinGetLog,
        diagnosticsSend,
        declareUpload,
        commitUpload,
        game
    };
    struct Method {
        std::string_view name;
        Binding binding;
        // Source +16 and +20..23. These are method metadata, not endpoint permissions.
        uint32_t field16 = 1;
        uint8_t type = 1, field21 = 0, field22 = 1, field23 = 0;
    };
    struct Module {
        std::string_view name;
        bool internal;
        const Method *methods;
        size_t count;
        bool secondInternal = false;
        // Ordinal 17 can route a game module through a different service.
        std::string_view service = {};
        std::string_view serviceName() const { return service.empty() ? name : service; }
    };
    struct ServiceListInput {
        uint32_t bufferSize;
        std::string url;
        uint8_t notifiers, service;
    };
    using Filters = std::array<bool, 3>;
    Ea3Xrpc(AvsDescriptors &, AvsMutexes &, AvsBlockHeap &, const Ea3Bootstrap &, const Clock &,
            const std::vector<Interface> &);
    ~Ea3Xrpc();
    Ea3Xrpc(const Ea3Xrpc &) = delete;
    Ea3Xrpc &operator=(const Ea3Xrpc &) = delete;
    void registerProtocol();
    void registerModules();
    void registerOptionalModules();
    void registerDownloadStatus();
    void registerEacoin();
    void registerDiagnostics();
    void registerUploader();
    void registerGameModules();
    uint32_t mutexToken() const {
        return mutex_->token();
    }
    std::string_view host() const {
        return host_;
    }
    std::string_view tag() const {
        return tag_;
    }
    bool urlSlash() const {
        return urlSlash_;
    }
    bool ssl() const {
        return ssl_;
    }
    bool http11() const {
        return http11_;
    }
    size_t moduleCount() const;
    const Module &module(size_t index) const;
    Filters filters(size_t module, size_t method) const;
    const Method *lookup(std::string_view module, std::string_view method) const;
    const ServiceListInput &serviceListInput() const;
    static bool validName(std::string_view);

  private:
    struct Entry {
        const Module *module;
        AvsBlockHeap::Lease work;
    };
    void addModule(const Module &,bool reuse = false);
    void addModuleLocked(const Module &,bool reuse);
    bool match(size_t, std::string_view) const;
    AvsBlockHeap &heap_;
    const Ea3Bootstrap &owner_;
    std::unique_ptr<AvsServiceMutex> mutex_;
    std::string host_, tag_;
    bool urlSlash_, ssl_, http11_;
    enum class Operation { allocate, release, createHeader, parseHeader, transform };
    struct Protocol {
        int id;
        std::array<Operation, 5> operations;
    };
    const Protocol *protocol_ = nullptr;
    std::vector<Entry> modules_;
    ServiceListInput serviceInput_{};
};
} // namespace rb
