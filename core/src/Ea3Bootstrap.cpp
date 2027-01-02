#include "rb/Ea3Bootstrap.hpp"
#include "rb/AvsPropertyPath.hpp"
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace rb {
namespace {
bool tokenByte(uint8_t c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '.' ||
           c == '_';
}
} // namespace
Ea3Bootstrap::Ea3Bootstrap(AvsBlockHeap &heap)
    : heap_(heap), finalizers_({records_.data(), records_.size()}, 32) {}
void Ea3Bootstrap::require(Phase expected) const {
    if (phase_ != expected || finalizers_.state() != AvsFinalizer::State::collecting)
        throw Error("EA3 service initialization out of order");
}
void Ea3Bootstrap::configure(Property &ea3, const AvsBootEnvironment &env) {
    require(Phase::created);
    image_ = importEa3Fields(ea3);
    validateEa3Config(image_, ea3, env);
    if (!finalizers_.push(releaseConfiguration, this))
        throw Error("EA3 finalizer full at configuration");
    phase_ = Phase::configured;
}
void Ea3Bootstrap::releaseConfiguration(void *context) noexcept {
    auto &owner = *static_cast<Ea3Bootstrap *>(context);
    // The active-service shutdown branch at 1000C180 is gated by the later
    // 10056259 start flag. Pre-start cleanup must not report that branch ran.
    owner.xrpc_ = {};
    owner.image_.fill(0);
    owner.phase_ = Phase::stopped;
}
void Ea3Bootstrap::loadDebugLists(const Property &ea3) {
    require(Phase::configured);
    constexpr const char *paths[] = {"debug/verbose", "debug/text_xml", "debug/plain"};
    std::array<FilterList, 3> pending;
    for (size_t i = 0; i < pending.size(); ++i) {
        const auto *node = referAvsProperty(ea3, paths[i]).node;
        if (!node || node->value.empty())
            continue;
        if (node->type != 11 || node->value.size() > INT32_MAX || node->value.back())
            throw Error("EA3 debug filter must be a terminated string");
        auto &list = pending[i];
        list.text = heap_.reservePrivate(int32_t(node->value.size()), AvsBlockHeap::End::high);
        std::copy(node->value.begin(), node->value.end(), list.text.get());
        // 1000B910 terminates individual tokens in the copied work area. The
        // native offset vector replaces the temporary x86 reallocating array.
        std::vector<uint32_t> offsets;
        auto *p = list.text.get();
        for (uint32_t pos = 0; p[pos];) {
            if (!tokenByte(p[pos])) {
                ++pos;
                continue;
            }
            offsets.push_back(pos);
            while (tokenByte(p[pos]))
                ++pos;
            if (p[pos])
                p[pos++] = 0;
        }
        if (offsets.size() >= INT32_MAX / 4)
            throw Error("EA3 filter list too large");
        list.count = offsets.size();
        list.offsets = heap_.reservePrivate(int32_t(4 * (list.count + 1)), AvsBlockHeap::End::high);
        if (list.count)
            std::memcpy(list.offsets.get(), offsets.data(), 4 * list.count);
    }
    if (!finalizers_.push(releaseFilters, this))
        throw Error("EA3 finalizer full at filters");
    lists_ = std::move(pending);
    phase_ = Phase::filters;
}
size_t Ea3Bootstrap::filterCount(size_t list) const {
    return lists_.at(list).count;
}
std::string_view Ea3Bootstrap::filter(size_t list, size_t index) const {
    const auto &record = lists_.at(list);
    if (index >= record.count)
        throw std::out_of_range("EA3 filter index");
    uint32_t offset;
    std::memcpy(&offset, record.offsets.get() + index * 4, 4);
    return reinterpret_cast<const char *>(record.text.get() + offset);
}
void Ea3Bootstrap::releaseFilters(void *context) noexcept {
    auto &owner = *static_cast<Ea3Bootstrap *>(context);
    for (auto &list : owner.lists_) {
        list.offsets.reset();
        list.text.reset();
        list.count = 0;
    }
}
void Ea3Bootstrap::publishProfile(AvsBootEnvironment &env) {
    require(Phase::filters);
    publishEa3Profile(image_, env);
    phase_ = Phase::profile;
}
void Ea3Bootstrap::prepareServiceUrl() {
    require(Phase::profile);
    const auto service = ea3String(image_, "network/services");
    if (service.find('/') == service.npos) {
        // 1000CCD0 passes a bare host through to the XRPC owner. The HTTP
        // service list later receives the separately formatted URL.
        xrpc_.endpoint = {"http", std::string(service), "/", 0};
    } else {
        xrpc_.endpoint = parseEa3ServiceUrl(service);
    }
    xrpc_.urlSlash = image_[340] != 0;
    xrpc_.ssl = image_[341] != 0;
    xrpc_.http11 = image_[342] != 0;
    xrpc_.tag = ea3String(image_, "network/tag");
    phase_ = Phase::endpoint;
}
const Ea3Bootstrap::XrpcInput &Ea3Bootstrap::xrpcInput() const {
    require(Phase::endpoint);
    return xrpc_;
}
Ea3Xrpc &Ea3Bootstrap::startXrpc(AvsDescriptors &descriptors, AvsMutexes &mutexes,
                                 const Ea3Xrpc::Clock &clock,
                                 const std::vector<Ea3Xrpc::Interface> &interfaces) {
    require(Phase::endpoint);
    auto registry =
        std::make_unique<Ea3Xrpc>(descriptors, mutexes, heap_, *this, clock, interfaces);
    if (!finalizers_.push(releaseXrpc, this))
        throw Error("EA3 finalizer full at XRPC");
    registry_ = std::move(registry);
    phase_ = Phase::xrpc;
    return *registry_;
}
void Ea3Bootstrap::releaseXrpc(void *context) noexcept {
    static_cast<Ea3Bootstrap *>(context)->registry_.reset();
}
Ea3ServiceList &Ea3Bootstrap::startServiceList(AvsDescriptors &d, AvsMutexes &m,
                                               AvsSynchronizationPools &sync, AvsTasks &tasks,
                                               AvsAlarms &alarms, std::shared_ptr<Ea3Discovery> discovery) {
    require(Phase::xrpc);
    auto input = registry_->serviceListInput();
    if (discovery) input.url = discovery->endpoint;
    auto services = std::make_unique<Ea3ServiceList>(d, m, sync, heap_, tasks, alarms,input);
    discovery_ = std::move(discovery);
    if (!finalizers_.push(releaseServiceList, this))
        throw Error("EA3 finalizer full at service list");
    services_ = std::move(services);
    phase_ = Phase::services;
    return *services_;
}
void Ea3Bootstrap::releaseServiceList(void *context) noexcept {
    static_cast<Ea3Bootstrap *>(context)->services_.reset();
}
Ea3MessageBuffer *Ea3Bootstrap::startMessages(AvsDescriptors &d, AvsMutexes &m) {
    require(Phase::services);
    // 1000CE63 does not test the return of 10027070. Retain the failure for
    // diagnostics, and register cleanup even if the double buffer is absent.
    auto messages = Ea3MessageBuffer::create(d, m, heap_);
    if (!finalizers_.push(releaseMessages, this))
        throw Error("EA3 finalizer full at message buffer");
    messages_ = std::move(messages);
    phase_ = Phase::messages;
    return messages_.get();
}
void Ea3Bootstrap::releaseMessages(void *context) noexcept {
    auto &owner = *static_cast<Ea3Bootstrap *>(context);
    owner.routes_.fill(std::nullopt);
    owner.messages_.reset();
}
void Ea3Bootstrap::prepareRoutes() {
    require(Phase::messages);
    routes_ = Ea3EventLoop::routes();
    phase_ = Phase::routes;
}
Ea3Keepalive &Ea3Bootstrap::startKeepalive(AvsDescriptors &d, AvsMutexes &m,
                                           AvsResourcePool &events, Ea3Keepalive::Clock clock,
                                           const Ea3Keepalive::Backup &backup) {
    require(Phase::routes);
    auto service = std::make_unique<Ea3Keepalive>(d, m, events, heap_, productMode(),
                                                  std::move(clock), backup);
    if (!finalizers_.push(
            [](void *p) noexcept { static_cast<Ea3Bootstrap *>(p)->keepalive_.reset(); }, this))
        throw Error("EA3 finalizer full at keepalive");
    keepalive_ = std::move(service);
    phase_ = Phase::keepalive;
    return *keepalive_;
}
Ea3Session &Ea3Bootstrap::startSession(const Property &root, AvsDescriptors &d, AvsMutexes &m,
                                       AvsResourcePool &events, AvsTasks &tasks) {
    require(Phase::keepalive);
    auto session = std::make_unique<Ea3Session>(root, d, m, events, tasks);
    if (!finalizers_.push(
            [](void *p) noexcept { static_cast<Ea3Bootstrap *>(p)->session_.reset(); }, this))
        throw Error("EA3 finalizer full at session");
    session_ = std::move(session);
    phase_ = Phase::session;
    return *session_;
}
void Ea3Bootstrap::configureOptions() {
    require(Phase::session);
    setup_.configure(image_);
    // The two original 10016640 callbacks return immediately. The native
    // owner uses those lifetime slots to clear its tag and metadata lock.
    if (!finalizers_.push(
            [](void *p) noexcept { static_cast<Ea3ClientSetup *>(p)->clearLocalTag(); }, &setup_))
        throw Error("EA3 finalizer full at options");
    phase_ = Phase::options;
}
void Ea3Bootstrap::startServices(AvsDescriptors &d, AvsMutexes &m, const AvsBootEnvironment &env) {
    require(Phase::options);
    setup_.startServices(d, m, env);
    if (!finalizers_.push(
            [](void *p) noexcept { static_cast<Ea3ClientSetup *>(p)->releaseServices(); }, &setup_))
        throw Error("EA3 finalizer full at service metadata");
    phase_ = Phase::metadata;
}
void Ea3Bootstrap::startFacility(AvsDescriptors &d, AvsMutexes &m) {
    require(Phase::metadata);
    setup_.startFacility(d, m, image_);
    if (!finalizers_.push(
            [](void *p) noexcept {
                auto &owner = *static_cast<Ea3Bootstrap *>(p);
                owner.clientInput_ = {};
                owner.setup_.releaseFacility();
            },
            this))
        throw Error("EA3 finalizer full at facility");
    phase_ = Phase::facility;
}
const Ea3ClientSetup::Arguments &Ea3Bootstrap::prepareClient() {
    require(Phase::facility);
    clientInput_ = setup_.arguments(image_);
    phase_ = Phase::arguments;
    return clientInput_;
}
Ea3PrimaryClient &Ea3Bootstrap::startPrimary(AvsDescriptors &d, AvsMutexes &m,
                                             AvsResourcePool &events, AvsTasks &tasks,
                                             const Ea3PrimaryClient::Clock &clock,
                                             const Ea3PrimaryClient::BeforePart &before) {
    require(Phase::arguments);
    auto owner = std::make_unique<Ea3PrimaryClient>(d, m, events, tasks, heap_, clientInput_,
                                                    setup_.options()[4] != 0, clock, before);
    if (!finalizers_.push(
            [](void *p) noexcept {
                auto &owner = *static_cast<Ea3Bootstrap *>(p);
                // Before bookkeeping starts there is no 100252C0 callback.
                // Cancel partial POS ownership before its primary dependency.
                owner.pos_.reset();
                // 1000C364 joins the event task before the XRPC owner.
                owner.dispatch_.reset();
                owner.primary_.reset();
            },
            this))
        throw Error("EA3 finalizer full at primary client");
    primary_ = std::move(owner);
    phase_ = Phase::primary;
    return *primary_;
}
void Ea3Bootstrap::registerOptionalModules() {
    require(Phase::primary);
    registry_->registerOptionalModules();
    phase_ = Phase::optionalModules;
}
Ea3Pos &Ea3Bootstrap::preparePos(AvsDescriptors &d, AvsMutexes &m, const Property &root,
                                 const Ea3Pos::Loader &load, const Ea3Pos::BeforePart &before) {
    require(Phase::optionalModules);
    uint32_t optionBytes;
    std::memcpy(&optionBytes, image_.data() + 452, 4);
    pos_ = std::make_unique<Ea3Pos>(d, m, heap_, *primary_, root, clientInput_.words[0],
                                    optionBytes, load, before);
    phase_ = Phase::pos;
    return *pos_;
}
Ea3Bookkeeping &Ea3Bootstrap::startBookkeeping(AvsDescriptors &d, AvsMutexes &m,
                                               AvsResourcePool &events, AvsTasks &tasks,
                                               Ea3Bookkeeping::Clock clock,
                                               Ea3Bookkeeping::IO access) {
    require(Phase::pos);
    auto service = std::make_unique<Ea3Bookkeeping>(d, m, events, heap_, tasks, std::move(clock),
                                                    std::move(access));
    // 1000B077 registers 100252C0 only after the bookkeeping task was admitted.
    if (!finalizers_.push(
            [](void *p) noexcept {
                auto &owner = *static_cast<Ea3Bootstrap *>(p);
                // Partial share ownership precedes the real 10028B10 registration.
                owner.share_.reset();
                owner.bookkeeping_.reset();
                owner.pos_.reset();
            },
            this))
        throw Error("EA3 finalizer full at POS");
    bookkeeping_ = std::move(service);
    phase_ = Phase::bookkeeping;
    return *bookkeeping_;
}
Ea3Share &Ea3Bootstrap::startShare(AvsDescriptors &d, AvsMutexes &m, AvsResourcePool &events,
                                    AvsTasks &tasks, AvsAlarms &alarms, AvsMountRegistry &mounts,
                                    const Property &root, const AvsBootEnvironment &env,
                                    Ea3ShareConfig::Loader load, Ea3ShareSchedule::Clock clock,
                                    std::function<void(uint32_t)> denied, const Ea3Share::BeforePart &before) {
    require(Phase::bookkeeping);
    const Ea3Share::Input input{env, referAvsProperty(root, "debug/fscache").node,
                                ea3String(image_, "share/config_file"), productMode(),
                                std::move(load), std::move(clock), std::move(denied)};
    share_ = std::make_unique<Ea3Share>(d, m, events, tasks, alarms, heap_, mounts, input, before);
    phase_ = Phase::sharePrefix;
    return *share_;
}
Ea3Packages &Ea3Bootstrap::finishShare(AvsResourcePool &events, std::function<uint64_t()> clock,
                                       const Ea3Packages::BeforePart &before) {
    require(Phase::sharePrefix);
    registry_->registerDownloadStatus();
    const auto &cfg = share_->config();
    // Service availability is independent of method registration. Until
    // transport is enabled we provide neither package nor progress replies.
    Ea3Packages::Input input{cfg.word(8), cfg.word(10), cfg.word(178), setup_.localTag(),
        cfg.dword(168), cfg.image[87] != 0, std::move(clock),
        [this]{ return services_->lookup("package").has_value(); }, {}, {}};
    auto &packages = share_->finish(events, std::move(input), before);
    if (!finalizers_.push([](void *p) noexcept {static_cast<Ea3Bootstrap *>(p)->share_.reset();},this))
        throw Error("EA3 finalizer full at share");
    phase_ = Phase::share;
    return packages;
}
Ea3Eacoin &Ea3Bootstrap::startEacoin(AvsDescriptors &d, AvsMutexes &m, AvsResourcePool &events,
                                      AvsTasks &tasks, const Property &root,
                                      const Ea3Eacoin::Loader &load, const Ea3Eacoin::BeforePart &before) {
    require(Phase::share);
    auto coin = std::make_unique<Ea3Eacoin>(
        d, m, events, tasks, heap_, *primary_, *registry_, root, load,
        [this] { return services_->lookup("eacoin").has_value(); }, setup_.options()[0] != 0,
        before);
    // The disabled branch also installs 10006840, which returns immediately.
    if (!finalizers_.push([](void *p) noexcept { static_cast<Ea3Bootstrap *>(p)->eacoin_.reset(); }, this))
        throw Error("EA3 finalizer full at eacoin");
    eacoin_ = std::move(coin);
    phase_ = Phase::eacoin;
    return *eacoin_;
}
Ea3Diagnostics &Ea3Bootstrap::startDiagnostics(AvsDescriptors &d, AvsMutexes &m, AvsPrivateNetwork &network,
                                              AvsNetworkBootstrap &protocols, AvsTasks &tasks,
                                              const std::function<uint64_t()> &clock,
                                              const Ea3Diagnostics::BeforePart &before) {
    require(Phase::eacoin);
    registry_->registerDiagnostics();
    auto service = std::make_unique<Ea3Diagnostics>(d, m, heap_, network, protocols, tasks, setup_.localTag(),
        clock, [this] {return services_->lookup("traceroute").has_value();}, before);
    if (!finalizers_.push([](void *p) noexcept {static_cast<Ea3Bootstrap *>(p)->diagnostics_.reset();},this))
        throw Error("EA3 finalizer full at diagnostics");
    diagnostics_ = std::move(service);
    phase_ = Phase::diagnostics;
    return *diagnostics_;
}
Ea3ServiceStatus &Ea3Bootstrap::startStatus(AvsDescriptors &d, AvsMutexes &m, AvsTasks &tasks) {
    require(Phase::diagnostics);
    uint32_t server = 0;
    for (const auto &peer : keepalive_->state().peers)
        if (peer.name == "server") server = peer.token;
    const auto &options = setup_.options();
    const Ea3ServiceStatus::Options flags{options[0]!=0, options[6]!=0, options[8]!=0};
    auto status = std::make_unique<Ea3ServiceStatus>(d, m, tasks, *primary_, server, flags);
    if (!finalizers_.push([](void *p) noexcept {static_cast<Ea3Bootstrap *>(p)->status_.reset();},this))
        throw Error("EA3 finalizer full at service status");
    status_ = std::move(status);
    phase_ = Phase::status;
    return *status_;
}
Ea3SecondaryClients &Ea3Bootstrap::startClients(AvsDescriptors &d, AvsMutexes &m,
                                                const Ea3SecondaryClients::BeforePart &before) {
    require(Phase::status);
    auto clients = std::make_unique<Ea3SecondaryClients>(d, m, heap_, *primary_, image_,
                                                          share_->config().word(178), before);
    if (!finalizers_.push([](void *p) noexcept { static_cast<Ea3Bootstrap *>(p)->clients_.reset(); }, this))
        throw Error("EA3 finalizer full at secondary clients");
    clients_ = std::move(clients);
    phase_ = Phase::clients;
    return *clients_;
}
Ea3EventLoop &Ea3Bootstrap::startDispatch(AvsTasks &tasks, Ea3PrimaryClient::Clock clock,
                                            const Ea3EventLoop::BeforeRegister &before) {
    require(Phase::clients);
    const auto &options=setup_.options();
    const Ea3EventLoop::Flags flags{options[0]!=0,options[6]!=0,options[8]!=0,options[3],messages_.get()};
    dispatch_=std::make_unique<Ea3EventLoop>(tasks,clients_->primary(),*registry_,*services_,
                                              routes_,flags,std::move(clock),before,discovery_);
    phase_=Phase::dispatching;
    return *dispatch_;
}
bool Ea3Bootstrap::ntpPublished(const Ea3ServiceList::Endpoint &endpoint, void *context) {
    auto &owner=*static_cast<Ea3Bootstrap *>(context);
    owner.ntp_->publishService(endpoint.address,endpoint.port);
    return true;
}
bool Ea3Bootstrap::sharePublished(const Ea3ServiceList::Endpoint &endpoint, void *context) {
    // 10029480 retains the notifier even on a malformed update.
    auto &owner=*static_cast<Ea3Bootstrap *>(context);
    owner.share_->applyService(endpoint.path);
    return true;
}
void Ea3Bootstrap::releaseWatchers(void *context) noexcept {
    auto &owner=*static_cast<Ea3Bootstrap *>(context);
    owner.services_->unwatch("avs_share",sharePublished,context);
    owner.services_->unwatch("ntp",ntpPublished,context);
    owner.ntp_=nullptr;
}
void Ea3Bootstrap::registerWatchers(AvsSntp &ntp) {
    require(Phase::dispatching);
    const auto state=dispatch_->state();
    if (state.failed || state.boundary!=Ea3EventLoop::Boundary::none)
        throw Error("EA3 event processing stopped before notifier registration");
    ntp_=&ntp;
    try {
        // 10011660 logs notifier pool exhaustion without aborting the caller.
        services_->watch("ntp",ntpPublished,this);
        services_->watch("avs_share",sharePublished,this);
        if (!finalizers_.push(releaseWatchers,this)) throw Error("EA3 notifier finalizer full");
    } catch (...) {
        releaseWatchers(this);
        throw;
    }
    phase_=Phase::observing;
}
void Ea3Bootstrap::finishBoot() {
    require(Phase::observing);
    if (!finalizers_.fix(heap_)) throw Error("EA3 boot finalizer fixation failed");
    phase_=Phase::booted;
}
bool Ea3Bootstrap::bootReturned() const {
    return phase_==Phase::booted && finalizers_.state()==AvsFinalizer::State::fixed;
}
void Ea3Bootstrap::clearGameDeadline(unsigned command) {
    if (!bootReturned())
        throw Error("EA3 deadline command before boot");
    // 1001FF90 -> 100201D0 / 10020180. Not an accounting operation.
    if (command != 3 && command != 4)
        throw Error("Unknown EA3 deadline command");
    gameDeadlines_[command - 3] = 0;
}
int32_t Ea3Bootstrap::gameStatus() const {
    if (!primary_ || !status_) return -1;
    const auto snapshot = status_->state();
    return Ea3ServiceStatus::gameStatus(snapshot,primary_->notices());
}
Ea3ServiceStatus::State Ea3Bootstrap::statusSnapshot() const {
    if (!status_) throw Error("EA3 status owner unavailable");
    return status_->state();
}
} // namespace rb
