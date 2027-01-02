#include "rb/Ea3Xrpc.hpp"
#include "rb/OriginalGameXrpc.hpp"
#include "rb/Assets.hpp"
#include "rb/Ea3Bootstrap.hpp"
#include <algorithm>
#include <cstring>
#include <iterator>
#include <mutex>
#include <stdexcept>

namespace rb {
namespace {
using Method = Ea3Xrpc::Method;
using Binding = Ea3Xrpc::Binding;
// 10053F40..10054147: six single-method tables and five session methods.
constexpr Method methods[] = {{"get", Binding::servicesGet},
                              {"alive", Binding::pcbtrackerAlive},
                              {"put", Binding::pcbeventPut},
                              {"get", Binding::messageGet},
                              {"get", Binding::facilityGet},
                              {"getstat", Binding::apsmanagerGetstat, 0},
                              {"create", Binding::sidmgrCreate, 1, 1, 1},
                              {"open", Binding::sidmgrOpen, 1, 1, 1},
                              {"touch", Binding::sidmgrTouch, 1, 1, 1},
                              {"branch", Binding::sidmgrBranch, 1, 1, 1},
                              {"close", Binding::sidmgrClose, 1, 1, 1}};
constexpr Ea3Xrpc::Module modules[] = {
    {"services", true, methods, 1, true}, {"pcbtracker", false, methods + 1, 1},
    {"pcbevent", false, methods + 2, 1},  {"message", false, methods + 3, 1},
    {"facility", false, methods + 4, 1},  {"apsmanager", false, methods + 5, 1},
    {"sidmgr", false, methods + 6, 5}};
// Table registration at 1000AFFF is independent of invoking a method.
constexpr Method cardMethods[] = {{"inquire", Binding::cardInquire},
                                  {"getrefid", Binding::cardGetRefId},
                                  {"authpass", Binding::cardAuthPass},
                                  {"bindmodel", Binding::cardBindModel},
                                  {"bindcard", Binding::cardBindCard},
                                  {"getkeepspan", Binding::cardGetKeepSpan},
                                  {"getkeepremain", Binding::cardGetKeepRemain},
                                  {"getdatalist", Binding::cardGetDataList}};
constexpr Method packageMethods[] = {{"list", Binding::packageList, 0},
                                     {"intend", Binding::packageIntend, 0}};
constexpr Method dataMethods[] = {{"read", Binding::userdataRead, 0},
                                  {"write", Binding::userdataWrite, 0}};
constexpr Method userMethods[] = {{"ctou", Binding::useridCtou},
                                  {"adduser", Binding::useridAddUser},
                                  {"addcard", Binding::useridAddCard}};
constexpr Ea3Xrpc::Module optionalModules[] = {
    {"cardmng", false, cardMethods, std::size(cardMethods)},
    {"package", true, packageMethods, std::size(packageMethods)},
    {"userdata", false, dataMethods, std::size(dataMethods)},
    {"userid", false, userMethods, std::size(userMethods)}};
std::string makeTag(AvsBlockHeap &heap, const Ea3Xrpc::Clock &readClock,
                    const std::vector<Ea3Xrpc::Interface> &interfaces,
                    std::string_view configured) {
    if (!readClock || interfaces.size() > 4)
        throw Error("Invalid XRPC local sources");
    // AVS operator zero owns 88 private bytes. The native one-shot reader
    // consumes at most 8 + 16 + 24 bytes, in selector order, not interleaved.
    auto context = heap.reservePrivate(88);
    const auto now = readClock();
    Bytes data;
    data.reserve(48);
    for (size_t i = 0; i < 8; ++i)
        data.push_back(uint8_t(now >> (8 * i)));
    for (const auto &iface : interfaces)
        data.insert(data.end(), iface.ipv4.begin(), iface.ipv4.end());
    for (const auto &iface : interfaces)
        data.insert(data.end(), iface.hardware.begin(), iface.hardware.end());
    const auto digest = legacyMd5Bytes(data);
    context.reset();
    if (!configured.empty())
        return std::string(configured.substr(0, 8));
    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    for (size_t i = 4; i--;) {
        const uint8_t b = digest[i] ^ digest[i + 4] ^ digest[i + 8] ^ digest[i + 12];
        result += hex[b >> 4];
        result += hex[b & 15];
    }
    return result;
}
} // namespace
Ea3Xrpc::Ea3Xrpc(AvsDescriptors &descriptors, AvsMutexes &mutexes, AvsBlockHeap &heap,
                 const Ea3Bootstrap &owner, const Clock &clock,
                 const std::vector<Interface> &interfaces)
    : heap_(heap), owner_(owner),
      mutex_(std::make_unique<AvsServiceMutex>(descriptors, mutexes, "XRPC")) {
    const auto &input = owner.xrpcInput();
    host_ = input.endpoint.host;
    urlSlash_ = input.urlSlash;
    ssl_ = input.ssl;
    http11_ = input.http11;
    tag_ = makeTag(heap, clock, interfaces, input.tag);
}
Ea3Xrpc::~Ea3Xrpc() {
    // 10010F60 closes the mutex first, then walks the module list forwards.
    mutex_.reset();
    for (auto &entry : modules_) {
        std::memset(entry.work.get(), 0, 28);
        entry.work.reset();
    }
}
void Ea3Xrpc::registerProtocol() {
    // 1000DA80 / 10052F60: retain the five operation roles as typed bindings.
    // No method or wire operation is called by registration.
    static constexpr Protocol builtin{1,
                                      {Operation::allocate, Operation::release,
                                       Operation::createHeader, Operation::parseHeader,
                                       Operation::transform}};
    std::lock_guard<AvsServiceMutex> guard(*mutex_);
    if (protocol_)
        throw Error("Duplicate XRPC protocol registration");
    protocol_ = &builtin;
}
bool Ea3Xrpc::validName(std::string_view name) {
    return !name.empty() && std::all_of(name.begin(), name.end(), [](unsigned char c) {
        return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
               c == '_';
    });
}
bool Ea3Xrpc::match(size_t list, std::string_view value) const {
    for (size_t i = 0; i < owner_.filterCount(list); ++i)
        if (owner_.filter(list, i) == value)
            return true;
    return false;
}
void Ea3Xrpc::addModule(const Module &spec,bool reuse) {
    std::lock_guard<AvsServiceMutex> guard(*mutex_);
    addModuleLocked(spec,reuse);
}
void Ea3Xrpc::addModuleLocked(const Module &spec,bool reuse) {
    if (reuse && std::any_of(modules_.begin(),modules_.end(),
                              [&](const auto &entry) { return entry.module == &spec; })) return;
    if (!protocol_ || !validName(spec.name) || !validName(spec.serviceName()) || !spec.methods || spec.count >= 64 ||
        std::any_of(modules_.begin(), modules_.end(),
                    [&](const auto &v) { return v.module->name == spec.name; }))
        throw Error("Invalid or duplicate XRPC module");
    for (size_t i = 0; i < spec.count; ++i) {
        const auto &method = spec.methods[i];
        if (!validName(method.name) || method.type != 1)
            throw Error("Unsupported XRPC method definition");
    }
    // Metadata pointers are native. Only internal flags and method filter
    // triples occupy their original positions in the bounded work lease.
    auto work = heap_.reservePrivate(int32_t(28 + 3 * spec.count), AvsBlockHeap::End::high);
    work.get()[20] = spec.internal;
    work.get()[21] = spec.secondInternal;
    for (size_t i = 0; i < spec.count; ++i) {
        const auto full = std::string(spec.name) + "." + std::string(spec.methods[i].name);
        if (full.size() >= 64)
            continue;
        for (size_t j = 0; j < 3; ++j)
            work.get()[28 + 3 * i + j] = match(j, spec.name) || match(j, full);
    }
    modules_.push_back({&spec, std::move(work)});
}
void Ea3Xrpc::registerModules() {
    for (const auto &m : modules)
        addModule(m);
    const auto &image = owner_.image();
    const auto service = ea3String(image, "network/services");
    std::string url(service);
    if (service.find('/') == service.npos) {
        url = "http://" + url + "/";
        if (url.size() >= 128)
            throw Error("EA3 services URL too long");
    }
    serviceInput_ = {2048, std::move(url), image[476], image[424]};
}
void Ea3Xrpc::registerOptionalModules() {
    if (!serviceInput_.bufferSize)
        throw Error("Missing initial XRPC modules");
    for (size_t i = 0; i < std::size(optionalModules); ++i)
        if (owner_.image()[472 + i])
            addModule(optionalModules[i]);
}
void Ea3Xrpc::registerDownloadStatus() {
    // 100196A0 registers 100533A0 unconditionally, even if the optional
    // package service module was not selected by the primary client.
    static constexpr Method download[] = {{"done", Binding::downloadDone, 0},
                                          {"progress", Binding::downloadProgress, 0}};
    static constexpr Module dlstatus{"dlstatus", false, download, std::size(download)};
    addModule(dlstatus);
}
void Ea3Xrpc::registerEacoin() {
    // 10020A40 -> 100535E0: registration only, never a payment operation.
    static constexpr Method coin[] = {
        {"checkin", Binding::coinCheckin, 0},
        {"checkout", Binding::coinCheckout, 0},
        {"consume", Binding::coinConsume, 0},
        {"getbalance", Binding::coinGetBalance, 0},
        {"getecstatus", Binding::coinGetStatus, 0},
        {"touch", Binding::coinTouch, 0},
        {"opchpass", Binding::coinOperatorChange, 0},
        {"opcheckin", Binding::coinOperatorCheckin, 0},
        {"opcheckout", Binding::coinOperatorCheckout, 0},
        {"getlog", Binding::coinGetLog, 0}};
    static constexpr Module eacoin{"eacoin", false, coin, std::size(coin)};
    addModule(eacoin);
}
void Ea3Xrpc::registerDiagnostics() {
    // 1001FF70 -> 100535A0: metadata only; the offline owner cannot send.
    static constexpr Method method{"send", Binding::diagnosticsSend, 0, 1, 1};
    static constexpr Module module{"traceroute", false, &method, 1};
    addModule(module);
}
void Ea3Xrpc::registerUploader() {
    // 10053FD0 -> ordinal 17. Table 103780F0 is terminated by a null name.
    static constexpr Method methods[] = {
        {"declareUpload",Binding::declareUpload,0},
        {"commitUpload",Binding::commitUpload,0}
    };
    static constexpr Module uploader{"uploader",false,methods,std::size(methods)};
    // A later application lifetime can reuse the same EA3 registry.
    addModule(uploader,true);
}
void Ea3Xrpc::registerGameModules() {
    // Game method tables live for the process lifetime. Publish them in
    // original order without exposing half a batch to another AVS worker.
    std::lock_guard<AvsServiceMutex> guard(*mutex_);
    const auto previous=modules_.size();
    try {
        for (const auto &table : OriginalGameXrpc::tables())
            if (table.route.count) addModuleLocked(table.route,true);
    } catch (...) {
        while (modules_.size()>previous) modules_.pop_back();
        throw;
    }
}
size_t Ea3Xrpc::moduleCount() const {
    std::lock_guard<AvsServiceMutex> guard(*mutex_);
    return modules_.size();
}
const Ea3Xrpc::ServiceListInput &Ea3Xrpc::serviceListInput() const {
    if (!serviceInput_.bufferSize)
        throw Error("EA3 service arguments are not available");
    return serviceInput_;
}
const Ea3Xrpc::Module &Ea3Xrpc::module(size_t index) const {
    std::lock_guard<AvsServiceMutex> guard(*mutex_);
    return *modules_.at(index).module;
}
Ea3Xrpc::Filters Ea3Xrpc::filters(size_t index, size_t method) const {
    std::lock_guard<AvsServiceMutex> guard(*mutex_);
    const auto &entry = modules_.at(index);
    if (method >= entry.module->count)
        throw std::out_of_range("XRPC method index");
    const auto *v = entry.work.get() + 28 + 3 * method;
    return {bool(v[0]), bool(v[1]), bool(v[2])};
}
const Ea3Xrpc::Method *Ea3Xrpc::lookup(std::string_view name, std::string_view method) const {
    std::lock_guard<AvsServiceMutex> guard(*mutex_);
    for (const auto &entry : modules_) {
        const auto &m = *entry.module;
        if (name != m.name)
            continue;
        for (size_t i = 0; i < m.count; ++i)
            if (method == m.methods[i].name)
                return &m.methods[i];
        break;
    }
    return nullptr;
}
} // namespace rb
