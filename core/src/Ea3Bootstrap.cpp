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
} // namespace rb
