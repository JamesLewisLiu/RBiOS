#include "rb/AvsMountRegistry.hpp"
#include "rb/AvsImageFilesystem.hpp"
#include "rb/AvsMutexes.hpp"
#include "rb/AvsResourcePool.hpp"
#include "rb/AvsPath.hpp"
#include "rb/AvsDefaultMountOptions.hpp"
#include <algorithm>
#include <array>
#include <list>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
namespace rb {
namespace fs = std::filesystem;
namespace {
constexpr int32_t error(uint32_t code) { return int32_t(0x80070000u | code); }
}
struct AvsMountRegistry::State {
    struct Mount {
        State *owner = nullptr;
        void *slot = nullptr;
        AvsBlockHeap::Lease work;
        std::shared_ptr<AvsImageFilesystem> image;
        AvsResolvedPath target;
        std::string device;
        uint32_t token = 0;
        uint32_t references = 0;
        bool posix = false, pending = true;
    };
    State(uint32_t count, uint32_t mounts)
        : owned(std::make_unique<AvsDescriptors>(count)), descriptors(*owned), capacity(mounts) {}
    State(AvsDescriptors &d, AvsResourcePool &m, AvsResourcePool &f, AvsServiceMutex &guard)
        : descriptors(d), capacity(m.capacity()), mountPool(&m), filePool(&f), service(&guard) {}
    void lock() { if (service) service->lock(); else mutex.lock(); }
    void unlock() { if (service) service->unlock(); else mutex.unlock(); }
    ~State() {
        // Open files own this shared state, so no live file references remain.
        while (!entries.empty()) descriptors.release(entries.begin()->first);
    }
    static int32_t destroy(uintptr_t payload) {
        auto *mount = reinterpret_cast<Mount *>(payload);
        auto &owner = *mount->owner;
        std::lock_guard<State> lock(owner);
        owner.buckets[bucket(mount->target)].remove(mount);
        if (mount->slot) owner.mountPool->release(mount->slot);
        // Dispose the backing descriptor outside the map erase: close() looks
        // up its parent mount and may be the last reference to that parent.
        auto removed = owner.entries.extract(mount->token);
        return 0;
    }
    static size_t depth(const AvsResolvedPath &path) { return uint32_t(path.status) >> 16; }
    static size_t bucket(const AvsResolvedPath &path) { return depth(path)*8+(path.prefixHashes.back()&7); }
    Mount *exact(const AvsResolvedPath &path) const {
        for (auto *entry : buckets[bucket(path)])
            if (!entry->pending && entry->target.path == path.path &&
                entry->target.prefixHashes.back() == path.prefixHashes.back()) return entry;
        return nullptr;
    }
    Mount *resolve(const AvsResolvedPath &path) const {
        // 0x1002C820 visits depth buckets from the input depth down to root.
        for (int d = int(depth(path)); d >= 0; --d) {
            for (auto *entry : buckets[size_t(d)*8+(path.prefixHashes[size_t(d)]&7)]) {
                if (entry->pending) continue;
                if (d == 0) return entry;
                const auto &prefix = entry->target.path;
                if (path.prefixHashes[size_t(d)] != entry->target.prefixHashes.back()) continue;
                if (path.path.compare(0, prefix.size(), prefix) == 0 &&
                    (path.path.size() == prefix.size() || path.path[prefix.size()] == '/')) return entry;
            }
        }
        return nullptr;
    }
    static int32_t hostPath(const Mount &mount, const AvsResolvedPath &path, std::string &out) {
        if (mount.image) return error(95); // No host pathname for a member.
        // 0x1002BD00: exact mount -> '/', root -> entire path, otherwise suffix.
        const std::string suffix = path.path.size() == mount.target.path.size() ? "/" :
            depth(mount.target) == 0 ? path.path : path.path.substr(mount.target.path.size());
        const auto value = mount.device + suffix; // 0x1002A8B0 concatenates, no path join normalization.
        if (value.size() >= 256) return error(36);
        if (mount.owner->heap) {
            // Length checks apply to the original device string, not the
            // potentially long iPad security-scoped directory prefix.
            if (value.find_first_of(":\\") != std::string::npos) return error(13);
            fs::path relative(value);
            if (relative.has_root_path()) return error(13);
            auto cursor = mount.owner->root;
            for (const auto &part : relative) {
                if (part.empty() || part == ".") continue;
                if (part == "..") return error(13);
                cursor /= part;
                std::error_code ec;
                const auto info = fs::symlink_status(cursor, ec);
                if (fs::is_symlink(info) || (ec && ec != std::errc::no_such_file_or_directory))
                    return error(13);
            }
            out = cursor.string();
            return 0;
        }
        out = value;
#ifdef _WIN32
        std::replace(out.begin(), out.end(), '/', '\\'); // Original 0x1002A900.
#endif
        return 0;
    }
    mutable std::recursive_mutex mutex;
    std::unique_ptr<AvsDescriptors> owned;
    AvsDescriptors &descriptors;
    uint32_t capacity;
    AvsResourcePool *mountPool = nullptr, *filePool = nullptr;
    AvsServiceMutex *service = nullptr;
    std::unordered_set<AvsMountedFile *> files;
    const std::string cwd = "/"; // 1002C610
    bool defaultRegistered = false;
    AvsBlockHeap *heap = nullptr;
    fs::path root;
    std::array<std::list<Mount *>, 65*8> buckets;
    std::unordered_map<uint32_t, std::unique_ptr<Mount>> entries;
};
AvsMountRegistry::AvsMountRegistry(uint32_t descriptors, uint32_t mounts)
    : state_(std::make_shared<State>(descriptors, mounts)) {}
AvsMountRegistry::AvsMountRegistry(AvsDescriptors &d, AvsResourcePool &mounts,
                                   AvsResourcePool &files, AvsServiceMutex &mutex)
    : state_(std::make_shared<State>(d, mounts, files, mutex)) {}
AvsMountRegistry::~AvsMountRegistry() {
    // Standalone readers can retain their owned service past the wrapper;
    // runtime readers may not outlive their borrowed descriptor and arena owners.
    while (!state_->files.empty()) (*state_->files.begin())->close();
}
std::string_view AvsMountRegistry::currentDirectory() const { return state_->cwd; }
void AvsMountRegistry::bindDefault(const fs::path &root, AvsBlockHeap &heap) {
    std::lock_guard<State> lock(*state_);
    if (!state_->service || state_->defaultRegistered || !state_->entries.empty())
        throw std::logic_error("AVS default filesystem is already bound or has no runtime");
    state_->root = root;
    state_->heap = &heap;
    state_->defaultRegistered = true;
}
void AvsMountRegistry::detachDefault() {
    std::lock_guard<State> lock(*state_);
    while (!state_->files.empty()) (*state_->files.begin())->close();
    while (!state_->entries.empty()) state_->descriptors.release(state_->entries.begin()->first);
    state_->defaultRegistered = false;
    state_->heap = nullptr;
    state_->root.clear();
}
void AvsMountRegistry::registerReadOnlyDefaultFilesystem() {
    std::lock_guard<State> lock(*state_);
    state_->defaultRegistered = true;
}
int32_t AvsMountRegistry::mount(const AvsMountRequest &request) {
    return mount(request, nullptr);
}
int32_t AvsMountRegistry::mount(const AvsMountRequest &request, AvsMutexes *imageMutexes) {
    auto target = resolveAvsPath("", request.path, 128);
    if (request.filesystem.empty()) return error(22);
    if (target.status < 0) return target.status;
    std::lock_guard<State> lock(*state_);
    const bool image = imageMutexes && state_->heap && request.filesystem == "imagefs";
    if (!state_->defaultRegistered || (!image && request.filesystem != "fs")) return error(19);
    // No other filesystem type is ever routed through the default host path.
    const auto token = state_->descriptors.allocate(10, nullptr, 0);
    if (!token) return 0; // Do not bind the original reserved token zero on exhaustion.
    void *slot = nullptr;
    auto fail = [&](int32_t value) {
        if (slot) state_->mountPool->release(slot);
        state_->descriptors.release(token);
        return value;
    };
    if (state_->exact(target)) return fail(error(17));
    if (state_->entries.size() >= state_->capacity) return fail(error(12));
    if (state_->mountPool && !(slot = state_->mountPool->allocate())) return fail(error(12));
    AvsBlockHeap::Lease work;
    if (state_->heap) {
        work = AvsBlockHeap::Lease(static_cast<uint8_t *>(state_->heap->allocatePrivate((image ? 632 : 2) + 8)),
                                   AvsBlockHeap::Free{state_->heap});
        if (!work) return fail(error(12));
    }
    AvsDefaultMountOptions options;
    const auto optionResult = image ? 0 : parseAvsDefaultMountOptions(request.options, options);
    if (optionResult < 0) return fail(optionResult);
    if (request.device.size() >= 256 || request.device.find('\0') != std::string::npos) return fail(error(36));
    try {
        auto entry = std::make_unique<State::Mount>();
        if (image) {
            entry->image = std::make_shared<AvsImageFilesystem>(state_->descriptors, *imageMutexes);
            const auto rc = entry->image->mount(*this, request.device, *state_->heap);
            if (rc < 0) return fail(rc);
            entry->work = std::move(work);
        } else if (work) {
            work.get()[8] = uint8_t(options.posix);
            work.get()[9] = uint8_t(options.volumeFlush);
            entry->work = std::move(work);
        }
        entry->slot = slot;
        entry->owner = state_.get(); entry->target = std::move(target);
        entry->token = token; entry->device = request.device; entry->posix = options.posix;
        auto *raw = entry.get();
        state_->entries.emplace(token, std::move(entry));
        state_->buckets[State::bucket(raw->target)].push_front(raw);
        raw->pending = false;
        state_->descriptors.replace(token, State::destroy, reinterpret_cast<uintptr_t>(raw));
    } catch (const Error &) {
        return fail(error(5)); // Invalid IFS header or property document.
    } catch (const std::runtime_error &) {
        return fail(error(12)); // No image mutex.
    } catch (const std::bad_alloc &) {
        const auto found = state_->entries.find(token);
        if (found != state_->entries.end()) {
            state_->buckets[State::bucket(found->second->target)].remove(found->second.get());
            auto removed = state_->entries.extract(found);
        }
        return fail(error(12));
    }
    // The default mount callback accepts a device without opening it. Missing
    // device paths therefore fail at actual file open, not mount registration.
    return int32_t(token);
}
int32_t AvsMountRegistry::unmount(std::string_view path) {
    const auto target = resolveAvsPath("", path, 128);
    if (target.status < 0) return target.status;
    std::lock_guard<State> lock(*state_);
    auto *mount = state_->exact(target);
    if (!mount) return error(19);
    if (mount->references) return error(16);
    mount->pending = true;
    return state_->descriptors.release(mount->token);
}
int32_t AvsMountRegistry::convertPath(std::string_view path, std::string &host) const {
    const auto target = resolveAvsPath(currentDirectory(), path);
    if (target.status < 0) return target.status;
    std::lock_guard<State> lock(*state_);
    const auto *mount = state_->resolve(target);
    return mount ? State::hostPath(*mount, target, host) : error(19);
}
int32_t AvsMountRegistry::open(std::string_view path, std::unique_ptr<AvsMountedFile> &output,
                              uint32_t flags, uint16_t permissions) {
    if (output) return error(16);
    const auto target = resolveAvsPath(currentDirectory(), path);
    if (target.status < 0) return target.status;
    std::lock_guard<State> lock(*state_);
    auto *mount = state_->resolve(target);
    if (!mount) return error(19);
    std::string host;
    if (!mount->image) {
        const auto result = State::hostPath(*mount, target, host);
        if (result < 0) return result;
    }
    auto file = std::unique_ptr<AvsMountedFile>(new AvsMountedFile(state_, mount->token));
    ++mount->references;
    if (state_->filePool) {
        // 1002D360: reserve a type-12 token before checking out a file record.
        file->token_ = state_->descriptors.allocate(12, nullptr, 0);
        if (!file->token_) return error(12);
        file->slot_ = state_->filePool->allocate();
        if (!file->slot_) return error(12);
        if (state_->heap) {
            const int32_t workSize = (mount->image ? 260 : 268) + 16;
            file->work_ = AvsBlockHeap::Lease(static_cast<uint8_t *>(state_->heap->allocatePrivate(workSize)),
                                               AvsBlockHeap::Free{state_->heap});
            if (!file->work_) return error(12);
        }
        state_->files.insert(file.get());
    }
    auto suffix = std::string_view(target.path).substr(State::depth(mount->target) ? mount->target.path.size() : 0);
    const auto status = mount->image ? mount->image->open(suffix.empty() ? "/" : suffix, flags, file->image_) :
                                      file->file_.open(host, flags, permissions, mount->posix);
    if (status < 0) return status; // File destructor releases the acquired mount reference.
    file->imageOwner_ = mount->image; // Also retain the source through forced descriptor cleanup.
    if (file->token_ && !state_->descriptors.replace(file->token_, AvsMountedFile::dispose,
                                                     reinterpret_cast<uintptr_t>(file.get())))
        return error(9);
    output = std::move(file);
    return 0;
}
IfsArchive AvsMountRegistry::readImage(std::string_view path) {
    const auto target = resolveAvsPath("", path, 128);
    if (target.status < 0) throw Error("Invalid imagefs path");
    std::lock_guard<State> lock(*state_);
    auto *mount = state_->exact(target);
    if (!mount || !mount->image) throw Error("No imagefs mount");
    const auto &entries = mount->image->entries();
    std::vector<Bytes> members;
    members.reserve(entries.size());
    size_t remaining = 128u * 1024 * 1024;
    for (const auto &entry : entries) {
        const auto name = target.path + AvsImageFilesystem::memberPath(entry.path);
        const auto member = resolveAvsPath("", name);
        // A malformed manifest must not escape the mounted package or read a
        // nested override. Do not treat concatenated names as host paths.
        if (member.status < 0 || member.path != name || state_->resolve(member) != mount || entry.size > remaining)
            throw Error("Invalid imagefs member range or path");
        std::unique_ptr<AvsMountedFile> file;
        if (open(name, file) < 0) throw Error("Cannot open imagefs member");
        auto &data = members.emplace_back(entry.size);
        if (file->read(data.data(), uint32_t(data.size())) != int32_t(data.size()) || file->close() < 0)
            throw Error("Cannot read imagefs member");
        remaining -= data.size();
    }
    return IfsArchive(entries, std::move(members));
}
size_t AvsMountRegistry::mountedCount() const {
    std::lock_guard<State> lock(*state_);
    return state_->entries.size();
}
AvsMountedFile::AvsMountedFile(std::shared_ptr<AvsMountRegistry::State> state, uint32_t mount)
    : state_(std::move(state)), mount_(mount) {}
AvsMountedFile::~AvsMountedFile() { close(); }
int32_t AvsMountedFile::read(void *buffer, uint32_t size) {
    const AvsReadBuffer part{buffer, size};
    return image_ ? image_->read(&part, 1) : file_.read(buffer, size);
}
int32_t AvsMountedFile::readv(const std::vector<AvsReadBuffer> &buffers) {
    return image_ ? image_->read(buffers.data(), buffers.size()) : file_.readv(buffers);
}
int64_t AvsMountedFile::seek(int64_t offset, int origin) {
    return image_ ? image_->seek(offset, origin) : file_.seek(offset, origin);
}
bool AvsMountedFile::stat(AvsFileStat &info) const {
    return image_ ? image_->stat(info) : file_.stat(info);
}
int32_t AvsMountedFile::close() {
    if (!state_) return error(9);
    if (token_) {
        const auto result = state_->descriptors.release(token_);
        if (!state_) return result; // Bound descriptor invoked dispose.
    }
    return finish(); // Standalone or failed before descriptor binding.
}
int32_t AvsMountedFile::dispose(uintptr_t payload) {
    return reinterpret_cast<AvsMountedFile *>(payload)->finish();
}
int32_t AvsMountedFile::finish() {
    image_.reset();
    imageOwner_.reset();
    const auto status = file_.isOpen() ? file_.close() : 0;
    {
        std::lock_guard<AvsMountRegistry::State> lock(*state_);
        state_->files.erase(this);
        work_.reset();
        if (slot_) state_->filePool->release(slot_);
        slot_ = nullptr;
        token_ = 0;
        const auto found = state_->entries.find(mount_);
        if (found != state_->entries.end()) --found->second->references;
    }
    state_.reset();
    return status;
}
}
