#include "rb/AvsNetworkBootstrap.hpp"
#include <algorithm>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <stdexcept>
#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#endif

namespace rb {
namespace {
int32_t references(const uint8_t *entry) {
    int32_t count;
    std::memcpy(&count, entry + 24, sizeof(count));
    return count;
}
void setReferences(uint8_t *entry, int32_t count) {
    std::memcpy(entry + 24, &count, sizeof(count));
}
} // namespace

int32_t AvsInterfaceTable::read(unsigned selector, AvsArenaSpan out) const {
    // 1003AB50 -> 1003ACC0 projects a single field from every cached
    // 28-byte interface. The destination is not partially filled on overflow.
    struct Slice {size_t offset, width;};
    static constexpr Slice slices[]={{8,4},{2,6},{12,4},{16,4},{20,4},{24,4},{1,1},{0,28}};
    constexpr int32_t invalid = -2146959338;
    if (selector>=std::size(slices) || !out.data || count>records.size()) return invalid;
    const auto field=slices[selector];
    if (out.size<field.width*count) return invalid;
    for(size_t i=0; i<count; ++i)
        std::memcpy(out.data+i*field.width,records[i].data()+field.offset,field.width);
    return int32_t(count*field.width);
}

struct AvsNetworkBootstrap::Cache {
    AvsConditionState condition;
    CacheSettings settings{};
    // The original contains sixteen 84-byte cache records. +16 is the
    // one-based identity, +18 the free link. No host address is synthesized.
    std::array<std::array<uint8_t,84>,16> records{};
    uint8_t freeHead = 0;

    Cache(AvsDescriptors &d, AvsResourcePool &p, const std::array<uint8_t,14> &config, uint32_t limit)
        : condition(d, p, limit) {
        // 10058CF0 reads a byte despite the u16 configuration field. Expiry
        // is expressed in ceiling units of 1024 ms, with a minimum of one.
        const auto seconds = uint32_t(config[4]) | (uint32_t(config[5]) << 8);
        settings.expiryUnits = uint16_t(std::max(1u, (1000 * seconds + 1023) >> 10));
        settings.capacity = std::min<uint8_t>(config[6], 16);
        settings.logging = config[8] != 0;
        freeHead = settings.capacity ? 1 : 0;
        for (uint8_t i = 0; i < settings.capacity; ++i) {
            records[i][16] = i + 1;
            records[i][18] = i + 1 == settings.capacity ? 0 : i + 2;
        }
    }

};

struct AvsNetworkBootstrap::Platform {
#ifdef _WIN32
    Platform() {
        WSADATA data{};
        if (WSAStartup(2, &data)) throw std::runtime_error("AVS Winsock initialization failed");
    }
    ~Platform() { WSACleanup(); }
#endif
    // BSD sockets on iPadOS do not require a process-wide startup call.
};

std::optional<size_t> AvsNetworkBootstrap::slot(uint32_t id) {
    const auto index = id & 255;
    if ((id >> 8) == 0 && index < 8) return index;
    if ((id >> 8) == 1 && index < 14) return 8 + index;
    if ((id >> 8) == 2 && index < 10) return 22 + index;
    return std::nullopt;
}
void AvsNetworkBootstrap::add(Protocol protocol) {
    const auto index = slot(protocol.id);
    if (!index) throw std::invalid_argument("AVS protocol ID is outside the system table");
    auto *entry = network_.table().data + 28 * *index;
    std::lock_guard<AvsServiceMutex> lock(network_.tableGuard());
    if (references(entry) != -1) throw std::runtime_error("AVS protocol slot already registered");
    setReferences(entry, -2);
    // The built-ins have zero protocol-work bytes. Their init routines are
    // either 100514E0 or report the socket work size. Do not put raw x86
    // callbacks in the table. The native record retains the source identity.
    std::memcpy(entry + 8, &protocol.id, 4);
    std::memcpy(entry + 16, &protocol.socketBytes, 4);
    entries_[*index] = protocol;
    protocols_.push_back(protocol); // capacity reserved before changing slots
    setReferences(entry, 0);
}
std::optional<AvsNetworkBootstrap::Protocol> AvsNetworkBootstrap::retain(uint32_t id) const {
    const auto index = slot(id);
    if (!index) return std::nullopt;
    auto *entry = network_.table().data + 28 * *index;
    std::lock_guard<AvsServiceMutex> lock(network_.tableGuard());
    const auto count = references(entry);
    if (count < 0 || count == INT32_MAX || !entries_[*index]) return std::nullopt;
    setReferences(entry, count + 1);
    return entries_[*index];
}
void AvsNetworkBootstrap::release(uint32_t id) const {
    const auto index = slot(id);
    if (!index) return;
    auto *entry = network_.table().data + 28 * *index;
    std::lock_guard<AvsServiceMutex> lock(network_.tableGuard());
    const auto count = references(entry);
    if (entries_[*index] && count > 0) setReferences(entry, count - 1);
}
std::optional<AvsNetworkBootstrap::Protocol> AvsNetworkBootstrap::lookup(uint32_t id) const {
    auto protocol = retain(id);
    if (protocol) release(id);
    return protocol;
}
AvsNetworkBootstrap::AvsNetworkBootstrap(AvsDescriptors &d, AvsSynchronizationPools &sync,
                                         AvsPrivateNetwork &network, uint32_t limit)
    : network_(network), cache_(std::make_unique<Cache>(d, sync.conditionState(), network.config(), limit)),
      platform_(std::make_unique<Platform>()) {
    protocols_.reserve(7);
    const auto &config = network.config();
    try {
        // 10026435, then 1003AEC0. nr_protocol does not resize this table.
        add({0, 0, 12});
        add({1, 1, 12});
        if (config[9]) add({2, 2, 12});
        if (config[10]) add({0x100, 0x100, 8204});
        if (config[11]) add({0x101, 0x101, 220});
        if (config[12]) add({0x103, 0x103, 52});
        auto base = lookup(0);
        if (!base) throw std::runtime_error("Missing AVS base protocol");
        add({0x102, base->sourceID, base->socketBytes});
    } catch (...) { clear(); throw; }
}
void AvsNetworkBootstrap::installLauncherTls(AvsBlockHeap &heap, const AvsTlsFactory &factory) {
    if (!factory) throw std::invalid_argument("AVS launcher requires a native TLS provider");
    const auto index = *slot(tlsProtocolId);
    auto *entry = network_.table().data + 28 * index;
    // Never leave the TCP alias available as a fallback after a failed install.
    // Export 00F refuses a positive reference count before retirement (-3).
    {
        std::lock_guard<AvsServiceMutex> lock(network_.tableGuard());
        if (tls_ || !entries_[index] || entries_[index]->sourceID != 0)
            throw std::logic_error("Initial AVS TLS alias unavailable");
        if (references(entry) != 0) throw std::runtime_error("AVS TLS alias is busy");
        setReferences(entry, -3);
        const auto found = std::find_if(protocols_.begin(), protocols_.end(), [](const auto &p) {
            return p.id == tlsProtocolId;
        });
        protocols_.erase(found);
        entries_[index].reset();
        std::memset(entry, 0, 24);
        setReferences(entry, -1);
    }
    // x86 launcher work records: 68 bytes per protocol, 184 per socket.
    // Native retained handles live outside those byte extents.
    auto work = heap.reservePrivate(68);
    auto provider = factory();
    if (!provider) throw std::runtime_error("Native TLS initialization failed");
    std::lock_guard<AvsServiceMutex> lock(network_.tableGuard());
    if (references(entry) != -1) throw std::runtime_error("AVS TLS slot changed during initialization");
    constexpr uint32_t protocolBytes = 68;
    std::memcpy(entry + 12, &protocolBytes, 4);
    tlsWork_ = std::move(work);
    tls_ = std::move(provider);
    add({tlsProtocolId,tlsProtocolId,184});
}
void AvsNetworkBootstrap::clear() {
    if (protocols_.empty()) return;
    std::lock_guard<AvsServiceMutex> lock(network_.tableGuard());
    for (const auto &p : protocols_) {
        const auto i = *slot(p.id);
        auto *entry = network_.table().data + i * 28;
        entries_[i].reset();
        std::memset(entry, 0, 24);
        setReferences(entry, -1);
    }
    protocols_.clear();
}
AvsNetworkBootstrap::~AvsNetworkBootstrap() { clear(); }
uint32_t AvsNetworkBootstrap::conditionToken() const { return cache_->condition.token(); }
AvsNetworkBootstrap::CacheSettings AvsNetworkBootstrap::cacheSettings() const { return cache_->settings; }
std::vector<uint8_t> AvsNetworkBootstrap::freeCacheEntries() const {
    if (!cache_->condition.token()) throw std::logic_error("AVS address cache has been released");
    std::lock_guard<std::recursive_mutex> lock(cache_->condition.mutex);
    std::vector<uint8_t> result;
    for (auto index = cache_->freeHead; index; index = cache_->records[index-1][18])
        result.push_back(cache_->records[index-1][16]);
    return result;
}
} // namespace rb
