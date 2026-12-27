#include "rb/AvsNativeFilesystem.hpp"
#include "rb/AvsPropertyPath.hpp"
#include "rb/CabinetConfigStore.hpp"
#include <algorithm>
#include <cstring>

namespace rb {
namespace fs = std::filesystem;
namespace {
constexpr int32_t error(uint32_t code) { return int32_t(0x80070000u | code); }
// Closed, version-bound input to 10029080. For the main six immutable definitions
// the magic, name bounds, sizes and 27 non-null source operations are checked
// by the instruction oracle. Do not accept arbitrary addresses as factories.
struct Definition {
    const char *name;
    uint32_t work, mount, file;
    uint16_t flags, extra;
};
constexpr std::array<Definition, 8> definitions{{
    {"fs", 24, 2, 268, 243, 0}, {"nvram", 0, 8, 12, 243, 0},
    {"imagefs", 0, 632, 260, 1, 242}, {"mirrorfs", 0, 932, 408, 243, 0},
    {"cryptfs", 0, 260, 552, 243, 0}, {"nvram2", 0, 1288, 4, 243, 0},
    {"ramfs", 0, 40, 12, 3, 0}, {"netsci", 6, 44, 4, 3, 0}
}};
uint32_t hashName(std::string_view name) {
    uint32_t value = 0;
    for (const auto byte : name) value = value * 31 + int8_t(byte);
    return value;
}
struct VolumeState {
    AvsServiceMutex mutex;
    uint32_t pending = 0;
    std::array<uint32_t, 3> history{};
    VolumeState(AvsDescriptors &d, AvsMutexes &m) : mutex(d, m, "default filesystem") {}
    bool poll() {
        // Read-only file handles never request a physical drive flush. Keep
        // the original retry window without issuing Windows volume controls.
        std::lock_guard<AvsServiceMutex> guard(mutex);
        const auto sample = pending;
        pending &= ~(history[0] & history[1] & history[2]);
        history = {history[1], history[2], sample};
        return pending != 0;
    }
};
} // namespace

struct AvsNativeFilesystem::Registration {
    AvsNativeFilesystem &owner;
    const Definition &definition;
    uint32_t token, hash;
    void *slot = nullptr;
    AvsBlockHeap::Lease work;
    std::shared_ptr<VolumeState> volume;
    uint32_t alarm = 0;
    bool bound = false;
    Registration(AvsNativeFilesystem &o, const Definition &d, uint32_t t)
        : owner(o), definition(d), token(t), hash(hashName(d.name)) {}
    ~Registration() {
        if (bound) owner.registry().detachDefault();
        if (alarm) owner.alarms_.destroy(alarm);
        volume.reset();
        work.reset();
        if (slot) owner.resources_.pool(AvsFilesystemResources::Kind::filesystem).release(slot);
    }
};
AvsNativeFilesystem::AvsNativeFilesystem(AvsFilesystemResources &resources, AvsDescriptors &d,
                                         AvsMutexes &m, AvsAlarms &alarms, AvsBlockHeap &heap, fs::path root)
    : resources_(resources), descriptors_(d), mutexes_(m), alarms_(alarms), heap_(heap) {
    if (!root.is_absolute() || !fs::is_directory(root))
        throw std::invalid_argument("AVS requires an absolute game directory");
    root_ = fs::canonical(root);
}
AvsNativeFilesystem::~AvsNativeFilesystem() {
    // The default registration owns its mounts. Drop all borrowed work before
    // the private heap or main-thread TLS leaves scope, including partial boots.
    for (auto it = registrations_.rbegin(); it != registrations_.rend(); ++it)
        if (*it) descriptors_.release((*it)->token);
}
uintptr_t AvsNativeFilesystem::createFilesystem(const AvsFilesystemType &type) {
    // 10027FF0 is requested by the game after EA3 boot, not by the six
    // initial AVS factories. Its registration procedure has no work buffer.
    if (type.originalFactoryAddress == 0x10027ff0 && type.name == "ramfs")
        return reinterpret_cast<uintptr_t>(&definitions[6]);
    const auto &types = avsFilesystemTypes();
    for (size_t i = 0; i < types.size(); ++i)
        if (type.originalFactoryAddress == types[i].originalFactoryAddress && type.name == types[i].name)
            return reinterpret_cast<uintptr_t>(&definitions[i]);
    return 0;
}
uint32_t AvsNativeFilesystem::descriptor(std::string_view name) const {
    const auto hash = hashName(name);
    std::lock_guard<AvsServiceMutex> lock(resources_.guard());
    for (const auto &entry : registrations_)
        if (entry && entry->hash == hash && name == entry->definition.name) return entry->token;
    return 0;
}
size_t AvsNativeFilesystem::registeredCount() const {
    std::lock_guard<AvsServiceMutex> lock(resources_.guard());
    return std::count_if(registrations_.begin(), registrations_.end(), [](const auto &r) { return bool(r); });
}
int32_t AvsNativeFilesystem::dispose(uintptr_t payload) {
    auto &entry = *reinterpret_cast<Registration *>(payload);
    auto &owner = entry.owner;
    std::lock_guard<AvsServiceMutex> lock(owner.resources_.guard());
    const size_t index = &entry.definition - definitions.data();
    owner.registrations_[index].reset();
    return 0;
}
int32_t AvsNativeFilesystem::addFilesystem(uintptr_t factory) {
    return addBuiltin(factory, nullptr);
}
int32_t AvsNativeFilesystem::registerNetsci(const std::optional<CabinetAddress> &address) {
    return addBuiltin(reinterpret_cast<uintptr_t>(&definitions.back()), address ? &*address : nullptr);
}
int32_t AvsNativeFilesystem::addBuiltin(uintptr_t factory, const CabinetAddress *address) {
    const auto it = std::find_if(definitions.begin(), definitions.end(), [factory](const auto &d) {
        return factory == reinterpret_cast<uintptr_t>(&d);
    });
    if (it == definitions.end()) return error(22);
    const auto index = size_t(it - definitions.begin());
    const auto token = descriptors_.allocate(9, nullptr, 0);
    if (!token) return 0;
    struct Pending {
        AvsDescriptors &descriptors;
        uint32_t token;
        ~Pending() { if (token) descriptors.release(token); }
    } pending{descriptors_, token};
    std::lock_guard<AvsServiceMutex> lock(resources_.guard());
    if (registrations_[index]) return error(17);
    auto entry = std::make_unique<Registration>(*this, *it, token);
    entry->slot = resources_.pool(AvsFilesystemResources::Kind::filesystem).allocate();
    if (!entry->slot) return error(12);
    if (it->work) {
        auto *work = static_cast<uint8_t *>(heap_.allocatePrivate(int32_t(it->work)));
        if (!work) return error(12);
        entry->work = AvsBlockHeap::Lease(work, AvsBlockHeap::Free{&heap_});
    }
    // The optional 1001A160 initializer asks for the first six-byte cabinet
    // interface address. Zero bytes returned maps to AVS error 6, not success.
    if (it == definitions.end() - 1) {
        if (!address) return error(6);
        std::copy(address->begin(), address->end(), entry->work.get());
    }
    // Of the six mandatory definitions, only 1002AB90 has a nontrivial init.
    if (index == 0) {
        try { entry->volume = std::make_shared<VolumeState>(descriptors_, mutexes_); }
        catch (const std::runtime_error &) { return -1; }
        const auto alarm = alarms_.create([weak = std::weak_ptr<VolumeState>(entry->volume)](uint64_t) {
            auto state = weak.lock();
            return state && state->poll();
        });
        if (alarm <= 0) return -1;
        entry->alarm = uint32_t(alarm);
        registry().bindDefault(root_, heap_);
        entry->bound = true;
    }
    if (!descriptors_.replace(token, dispose, reinterpret_cast<uintptr_t>(entry.get()))) return error(9);
    registrations_[index] = std::move(entry);
    pending.token = 0;
    return int32_t(token);
}
int32_t AvsNativeFilesystem::mount(const AvsMountRequest &request) {
    if (request.filesystem.empty()) return error(22);
    if (!descriptor(request.filesystem)) return error(19);
    if (request.filesystem == "imagefs") {
        // The device is an AVS path, never a host filename.
        if (request.device.empty() || request.device.front() != '/' ||
            request.device.find_first_of(":\\") != std::string::npos) return error(13);
        if (!request.options.empty()) return error(95);
        return registry().mount(request, &mutexes_);
    }
    if (request.filesystem != "fs") return error(95);
    auto scoped = request;
    // e:/ is used by the later game startup, not an additional AVS boot mount.
    if (scoped.path == "/e_drive" && scoped.device == "e:/") scoped.device = "./dev/vfs/drive_e";
    if (scoped.path == "/factory" && scoped.device == "g:/") {
        // Optional cabinet media must exist inside the selected root. The
        // original worker ignores a failed mount and continues to USB checks.
        auto cursor = root_;
        for (const char *part : {"dev", "vfs", "drive_g"}) {
            cursor /= part;
            std::error_code ec;
            const auto stat = fs::symlink_status(cursor, ec);
            if (fs::is_symlink(stat))
                return error(13);
            if (ec || !fs::is_directory(stat))
                return error(2);
        }
        scoped.device = "./dev/vfs/drive_g";
    }
    if (scoped.device.empty() || scoped.device.front() == '/' ||
        scoped.device.find_first_of(":\\") != std::string::npos) return error(13);
    for (const auto &part : fs::path(scoped.device)) if (part == "..") return error(13);
    return registry().mount(scoped);
}
int32_t AvsNativeFilesystem::openMountTable(std::string_view) {
    // The supplied cabinet has no optional mount table. Never issue a fake
    // positive handle for unported table property allocation or parsing.
    return error(95);
}
int32_t AvsNativeFilesystem::applyMountTable(int32_t, std::string_view) { return error(95); }

namespace {
int32_t clockValue(const Property &root, const char *path) {
    const auto *node = referAvsProperty(root, path).node;
    if (!node) return 0; // Both records at 10076F40 have the optional/default bit.
    if (node->type != 6 || node->value.size() != 4) throw Error("AVS clock field is not s32");
    return int32_t(node->integers().front());
}
Bytes serializeClock(AvsBootClock::Offsets values) {
    PropertyDocument doc;
    doc.encoding = 0;
    doc.root.name = "opt";
    auto &clock = doc.root.children.emplace_back();
    clock.name = "clock";
    const auto add = [&](const char *name, int32_t value) {
        auto &field = clock.children.emplace_back();
        field.name = name;
        field.type = 6;
        for (int i = 3; i >= 0; --i) field.value.push_back(uint8_t(uint32_t(value) >> (8 * i)));
    };
    add("gmt_offset", values.gmt);
    add("local_offset", values.local);
    return doc.encode();
}
} // namespace
AvsClockFileResult loadAvsClockFile(AvsNativeFilesystem &backend, AvsBootClock &clock,
                                    const fs::path &backupRoot) {
    const auto &settings = clock.settings();
    const auto &path = settings.configFile;
    std::unique_ptr<AvsMountedFile> file;
    auto &registry = backend.registry();
    const int32_t opened = registry.open(path, file, 1, 0644);
    if (opened == 0) {
        Bytes bytes;
        uint8_t buffer[1024];
        for (;;) {
            const auto count = file->read(buffer, sizeof(buffer));
            if (count < 0) throw Error("AVS clock read failed");
            if (!count) break;
            if (bytes.size() + size_t(count) > 1024) throw Error("Unsupported AVS clock document size");
            bytes.insert(bytes.end(), buffer, buffer + count);
        }
        if (file->close() < 0) throw Error("AVS clock close failed");
        // Do not replace an existing file when its encoding or structure is
        // unsupported. This is a deliberate safety boundary on cabinet writes.
        auto doc = PropertyDocument::decode(bytes);
        if (doc.root.name != "opt") throw Error("Unexpected AVS clock root");
        clock.setOffsets({clockValue(doc.root,"clock/gmt_offset"),clockValue(doc.root,"clock/local_offset")});
        return AvsClockFileResult::restored;
    }
    if (opened != error(2)) throw Error("AVS clock open failed: " + std::to_string(opened));
    std::string host;
    const fs::path relative = "dev/nvram/clock.xml";
    if (backupRoot.empty() || path != "/dev/nvram/clock.xml" || registry.convertPath(path,host) < 0 ||
        fs::path(host) != backend.root() / relative)
        throw Error("AVS clock creation requires the original cabinet destination and a backup directory");
    clock.setOffsets({settings.gmtOffset, settings.localOffset});
    CabinetConfigStore store(backend.root(), backupRoot);
    if (!store.createMissing(relative, serializeClock(clock.current())))
        throw Error("dev/nvram/clock.xml appeared during startup. Retry to load it.");
    return AvsClockFileResult::created;
}
} // namespace rb
