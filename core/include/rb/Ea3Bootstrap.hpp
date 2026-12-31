#pragma once
#include "rb/AvsFinalizer.hpp"
#include "rb/AvsSntp.hpp"
#include "rb/Ea3EventLoop.hpp"
#include "rb/Ea3Bookkeeping.hpp"
#include "rb/Ea3ClientSetup.hpp"
#include "rb/Ea3Config.hpp"
#include "rb/Ea3Eacoin.hpp"
#include "rb/Ea3Diagnostics.hpp"
#include "rb/Ea3Keepalive.hpp"
#include "rb/Ea3MessageBuffer.hpp"
#include "rb/Ea3Pos.hpp"
#include "rb/Ea3PrimaryClient.hpp"
#include "rb/Ea3ServiceList.hpp"
#include "rb/Ea3SecondaryClients.hpp"
#include "rb/Ea3Session.hpp"
#include "rb/Ea3Share.hpp"
#include "rb/Ea3Xrpc.hpp"
#include <array>
#include <string_view>

namespace rb {
// Service startup for the supplied 2.15.8 EA3. The application owner keeps
// this object alive until it has unwound the services, before releasing AVS.
class Ea3Bootstrap {
  public:
    explicit Ea3Bootstrap(AvsBlockHeap &);
    Ea3Bootstrap(const Ea3Bootstrap &) = delete;
    Ea3Bootstrap &operator=(const Ea3Bootstrap &) = delete;
    void configure(Property &ea3, const AvsBootEnvironment &);
    void loadDebugLists(const Property &ea3);
    void publishProfile(AvsBootEnvironment &);
    // 1000CD4E: three filter owners followed by the URL flags and tag.
    struct XrpcInput {
        Ea3ServiceUrl endpoint;
        bool urlSlash = false, ssl = false, http11 = false;
        std::string tag;
    };
    void prepareServiceUrl();
    bool productMode() const {
        return image_[0] != 0;
    }
    bool pcbEvents() const {
        return image_[425] != 0;
    }
    size_t finalizerCount() const {
        return finalizers_.size();
    }
    size_t filterCount(size_t list) const;
    std::string_view filter(size_t list, size_t index) const;
    const XrpcInput &xrpcInput() const;
    Ea3Xrpc &startXrpc(AvsDescriptors &, AvsMutexes &, const Ea3Xrpc::Clock &,
                       const std::vector<Ea3Xrpc::Interface> &interfaces = {});
    Ea3ServiceList &startServiceList(AvsDescriptors &, AvsMutexes &, AvsSynchronizationPools &,
                                     AvsTasks &, AvsAlarms &, std::shared_ptr<Ea3Discovery> = {});
    Ea3MessageBuffer *startMessages(AvsDescriptors &, AvsMutexes &);
    using Route = Ea3EventLoop::Route;
    void prepareRoutes();
    const std::array<std::optional<Route>, 32> &routes() const {
        return routes_;
    }
    Ea3Keepalive &startKeepalive(AvsDescriptors &, AvsMutexes &, AvsResourcePool &,
                                 Ea3Keepalive::Clock, const Ea3Keepalive::Backup &);
    Ea3Session &startSession(const Property &, AvsDescriptors &, AvsMutexes &, AvsResourcePool &,
                             AvsTasks &);
    void configureOptions();
    void startServices(AvsDescriptors &, AvsMutexes &, const AvsBootEnvironment &);
    void startFacility(AvsDescriptors &, AvsMutexes &);
    const Ea3ClientSetup::Arguments &prepareClient();
    Ea3PrimaryClient &startPrimary(AvsDescriptors &, AvsMutexes &, AvsResourcePool &, AvsTasks &,
                                   const Ea3PrimaryClient::Clock &,
                                   const Ea3PrimaryClient::BeforePart & = {});
    void registerOptionalModules();
    Ea3Pos &preparePos(AvsDescriptors &, AvsMutexes &, const Property &, const Ea3Pos::Loader &,
                       const Ea3Pos::BeforePart & = {});
    Ea3Bookkeeping &startBookkeeping(AvsDescriptors &, AvsMutexes &, AvsResourcePool &, AvsTasks &,
                                     Ea3Bookkeeping::Clock, Ea3Bookkeeping::IO);
    Ea3Share &startShare(AvsDescriptors &, AvsMutexes &, AvsResourcePool &, AvsTasks &, AvsAlarms &,
                         AvsMountRegistry &, const Property &, const AvsBootEnvironment &,
                         Ea3ShareConfig::Loader, Ea3ShareSchedule::Clock, std::function<void(uint32_t)>,
                         const Ea3Share::BeforePart & = {});
    Ea3Packages &finishShare(AvsResourcePool &, std::function<uint64_t()>,
                             const Ea3Packages::BeforePart & = {});
    Ea3Eacoin &startEacoin(AvsDescriptors &, AvsMutexes &, AvsResourcePool &, AvsTasks &,
                           const Property &, const Ea3Eacoin::Loader &, const Ea3Eacoin::BeforePart & = {});
    Ea3Diagnostics &startDiagnostics(AvsDescriptors &, AvsMutexes &, AvsPrivateNetwork &,
                                     AvsNetworkBootstrap &, AvsTasks &, const std::function<uint64_t()> &,
                                     const Ea3Diagnostics::BeforePart & = {});
    Ea3ServiceStatus &startStatus(AvsDescriptors &, AvsMutexes &, AvsTasks &);
    Ea3SecondaryClients &startClients(AvsDescriptors &, AvsMutexes &,
                                      const Ea3SecondaryClients::BeforePart & = {});
    Ea3EventLoop &startDispatch(AvsTasks &, Ea3PrimaryClient::Clock, const Ea3EventLoop::BeforeRegister & = {});
    void registerWatchers(AvsSntp &);
    void finishBoot();
    bool bootReturned() const;
    Ea3ServiceStatus::State statusSnapshot() const;
    int32_t gameStatus() const;
    void clearGameDeadline(unsigned command);
    const Ea3ClientSetup &clientSetup() const {
        return setup_;
    }
    const Ea3ConfigImage &image() const {
        return image_;
    }
    void shutdown() noexcept {
        finalizers_.unwind();
    }

  private:
    struct FilterList {
        AvsBlockHeap::Lease text, offsets;
        size_t count = 0;
    };
    enum class Phase {
        created,
        configured,
        filters,
        profile,
        endpoint,
        xrpc,
        services,
        messages,
        routes,
        keepalive,
        session,
        options,
        metadata,
        facility,
        arguments,
        primary,
        optionalModules,
        pos,
        bookkeeping,
        sharePrefix,
        share,
        eacoin,
        diagnostics,
        status,
        clients,
        dispatching,
        observing,
        booted,
        stopped
    };
    void require(Phase) const;
    static void releaseConfiguration(void *) noexcept;
    static void releaseFilters(void *) noexcept;
    static void releaseXrpc(void *) noexcept;
    static void releaseServiceList(void *) noexcept;
    static void releaseMessages(void *) noexcept;
    static bool ntpPublished(const Ea3ServiceList::Endpoint &, void *);
    static bool sharePublished(const Ea3ServiceList::Endpoint &, void *);
    static void releaseWatchers(void *) noexcept;
    AvsBlockHeap &heap_;
    Ea3ConfigImage image_{};
    std::array<FilterList, 3> lists_;
    XrpcInput xrpc_;
    std::unique_ptr<Ea3Xrpc> registry_;
    std::unique_ptr<Ea3ServiceList> services_;
    std::unique_ptr<Ea3MessageBuffer> messages_;
    std::array<std::optional<Route>, 32> routes_{};
    std::unique_ptr<Ea3Keepalive> keepalive_;
    std::unique_ptr<Ea3Session> session_;
    Ea3ClientSetup setup_;
    Ea3ClientSetup::Arguments clientInput_{};
    std::unique_ptr<Ea3PrimaryClient> primary_;
    std::unique_ptr<Ea3Pos> pos_;
    std::unique_ptr<Ea3Bookkeeping> bookkeeping_;
    std::unique_ptr<Ea3Share> share_;
    std::unique_ptr<Ea3Eacoin> eacoin_;
    std::unique_ptr<Ea3Diagnostics> diagnostics_;
    std::unique_ptr<Ea3ServiceStatus> status_;
    std::unique_ptr<Ea3SecondaryClients> clients_;
    std::shared_ptr<Ea3Discovery> discovery_;
    std::unique_ptr<Ea3EventLoop> dispatch_;
    std::array<uint64_t, 2> gameDeadlines_{};
    AvsSntp *ntp_ = nullptr;
    Phase phase_ = Phase::created;
    alignas(4) std::array<uint8_t, 272> records_{};
    // Destroyed first: callbacks still have all their records and owners.
    AvsFinalizer finalizers_;
};
} // namespace rb
