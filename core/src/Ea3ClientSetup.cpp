#include "rb/Ea3ClientSetup.hpp"
#include "rb/Assets.hpp"
#include "rb/AvsPropertyPath.hpp"
#include <algorithm>
#include <cstring>
#include <mutex>

namespace rb {
namespace {
bool nameByte(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}
} // namespace
void Ea3ClientSetup::configure(const Ea3ConfigImage &image) {
    // 1000AE9D..1000AF42 calls 1000B278 for each of nine option words.
    const uint32_t events = image[425] != 0;
    options_ = {uint32_t(image[424] != 0),
                events,
                0,
                uint32_t(image[426] != 0),
                events,
                1,
                events,
                uint32_t(image[427] != 0),
                uint32_t(image[428] != 0)};
    // 100161E0 stores a local compatibility tag, not a credential. Keep it
    // private to the owner; never include it in the launch report.
    const auto pcb = ea3String(image, "id/pcbid");
    const auto digest = legacyMd5Bytes(Bytes(pcb.begin(), pcb.end()));
    localTag_ = 0;
    for (size_t i = 0; i < digest.size(); i += 2)
        localTag_ ^= uint16_t(digest[i] | (uint16_t(digest[i + 1]) << 8));
}
void Ea3ClientSetup::startServices(AvsDescriptors &d, AvsMutexes &m,
                                   const AvsBootEnvironment &env) {
    serviceLock_ = std::make_unique<AvsServiceMutex>(d, m, "EA3 services");
    info_.clear();
    std::string version = "2.15.8 ";
    const auto *revision = referAvsProperty(env.root(), "/env/avs2/revision").node;
    if (revision && revision->type == 11 && revision->value.size() <= 32 - version.size())
        version += revision->string();
    addInfo("AVS2", version);
}
bool Ea3ClientSetup::addInfo(std::string_view name, std::string_view value) {
    if (!serviceLock_)
        throw Error("EA3 service metadata is not initialized");
    // Oversize fields only cause a diagnostic at 10016978. Invalid bytes and
    // insufficient string space reject the complete pair.
    if (!std::all_of(name.begin(), name.end(), nameByte) ||
        !std::all_of(value.begin(), value.end(), [](char c) {
            return nameByte(c) || std::string_view(" ./:@").find(c) != std::string_view::npos;
        }))
        return false;
    std::lock_guard<AvsServiceMutex> lock(*serviceLock_);
    const auto prior = info_.count();
    if (info_.append(name) < 0 || info_.append(value) < 0) {
        info_.rewind(prior);
        return false;
    }
    return true;
}
void Ea3ClientSetup::startFacility(AvsDescriptors &d, AvsMutexes &m, const Ea3ConfigImage &image) {
    facilityLock_ = std::make_unique<AvsServiceMutex>(d, m, "EA3 facility");
    encoding_ = ea3String(image, "encoding").substr(0, 15);
}
Ea3ClientSetup::Arguments Ea3ClientSetup::arguments(const Ea3ConfigImage &image) {
    if (!facilityLock_ || !serviceLock_)
        throw Error("EA3 client dependencies missing");
    const auto str = [&](const char *path) { return ea3String(image, path); };
    software_.clear();
    for (auto key : {"soft/model", "soft/dest", "soft/spec", "soft/rev", "soft/ext"}) {
        auto value = str(key);
        if (value.empty())
            continue;
        if (!software_.empty())
            software_ += ':';
        software_ += value;
    }
    Arguments args{{str("id/pcbid"), str("id/hardid"), str("id/softid"), str("id/accountid"),
                    software_, str("soft/model"), str("soft/dest"), str("soft/spec"),
                    str("soft/rev"), str("soft/ext"), str("encoding")},
                   {}};
    // Normalized 100-byte x86 argument block: eleven views followed by the
    // 14 values at +44..+96. No original pointer survives the call boundary.
    const auto word = [&](size_t off) {
        uint32_t value;
        std::memcpy(&value, image.data() + off, 4);
        return value;
    };
    args.words = {word(432), word(436), word(440), word(444), word(448), word(456), word(460),
                  word(464), word(468), 86400,     21600,     0,         word(336), word(332)};
    return args;
}
void Ea3ClientSetup::publishFacility(Property root, std::optional<Calendar> calendar) {
    if (!facilityLock_)
        throw Error("EA3 facility is not initialized");
    std::lock_guard<AvsServiceMutex> lock(*facilityLock_);
    facility_ = std::move(root);
    calendar_ = std::move(calendar);
}
std::optional<Ea3ClientSetup::Calendar> Ea3ClientSetup::facilityCalendar() const {
    // Selector 10 returns the separate 128-byte record only after publication.
    if (!facilityLock_)
        return std::nullopt;
    std::lock_guard<AvsServiceMutex> lock(*facilityLock_);
    return calendar_;
}
std::optional<std::string> Ea3ClientSetup::facilityString(const std::string &path,
                                                          size_t capacity) const {
    if (!facilityLock_ || !capacity)
        return std::nullopt;
    std::lock_guard<AvsServiceMutex> lock(*facilityLock_);
    if (!facility_)
        return std::nullopt;
    const auto ref = referAvsProperty(*facility_, path);
    if (!ref.node || ref.attribute || ref.node->type != 11 || ref.node->array)
        return std::nullopt;
    auto value = ref.node->string();
    if (value.size() >= capacity || value.find('\0') != std::string::npos)
        return std::nullopt;
    return value;
}
std::optional<uint32_t> Ea3ClientSetup::facilityNumber(unsigned selector,
                                                       const std::string &path) const {
    if (!facilityLock_ || (selector != 6 && selector != 9))
        return std::nullopt;
    std::lock_guard<AvsServiceMutex> lock(*facilityLock_);
    if (!facility_)
        return std::nullopt;
    const auto ref = referAvsProperty(*facility_, path);
    if (!ref.node || ref.attribute || ref.node->array)
        return std::nullopt;
    const auto &v = ref.node->value;
    if (selector == 6 && ref.node->type == 5 && v.size() == 2)
        return uint32_t(v[0]) << 8 | v[1];
    if (selector == 9 && ref.node->type == 12 && v.size() == 4) {
        uint32_t word;
        std::memcpy(&word, v.data(), 4);
        return word;
    }
    return std::nullopt;
}
void Ea3ClientSetup::releaseFacility() noexcept {
    facility_.reset();
    calendar_.reset();
    facilityLock_.reset();
    encoding_.clear();
    software_.clear();
}
void Ea3ClientSetup::releaseServices() noexcept {
    serviceLock_.reset();
    info_.clear();
}
} // namespace rb
