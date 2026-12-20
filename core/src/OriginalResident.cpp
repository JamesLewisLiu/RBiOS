#include "rb/OriginalResident.hpp"
#include "rb/AfpTimeline.hpp"
#include "rb/AvsNativeFilesystem.hpp"
#include "rb/AvsTasks.hpp"
#include "rb/OriginalBm2d.hpp"
#include "rb/OriginalGameData.hpp"
#include <algorithm>
#include <cstring>
#include <mutex>

namespace rb {
namespace {
uint32_t word(const uint8_t *p) {
    uint32_t n;
    std::memcpy(&n, p, 4);
    return n;
}
void put(uint8_t *p, uint32_t n) {
    std::memcpy(p, &n, 4);
}
void half(uint8_t *p, uint16_t n) {
    std::memcpy(p, &n, 2);
}
void pathField(uint8_t *p, const std::string &value) {
    if (value.size() >= 256)
        throw Error("Resident path exceeds BM2D field");
    std::memcpy(p, value.c_str(), value.size() + 1);
}
// 1005FB50 -> 10020870 -> 10020990 -> 1005FA80. The initial list is empty;
// use one-based links within this owner in place of truncated host pointers.
struct BootList {
    std::unique_ptr<uint8_t[]> owner{new uint8_t[32]()};
    std::unique_ptr<uint8_t[]> proxy{new uint8_t[4]()};
    std::unique_ptr<uint8_t[]> sentinel{new uint8_t[12]()};
    BootList() {
        put(proxy.get(), 1);
        put(owner.get(), 2);
        put(owner.get() + 20, 3);
        owner[28] = 0;
        put(sentinel.get(), 3);
        put(sentinel.get() + 4, 3);
        put(owner.get() + 24, 0);
    }
};
struct Movie {
    std::unique_ptr<AfpTimeline> timeline;
    uint32_t stream = 0;
};
struct Package {
    AfpPackage source;
    uint32_t id = 0, sheet = 0, imageTable = 0, texture = 0;
    std::vector<Movie> movies;
    explicit Package(IfsArchive archive) : source(std::move(archive)) {}
};
// Release all provisional AFPU heap blocks if any stage of the import fails.
// Once published they share the lifetime of the BM2D utility arena.
struct Import {
    AfpHeap &heap;
    std::vector<uint32_t> pending;
    explicit Import(AfpHeap &heap) : heap(heap) {}
    ~Import() {
        for (auto i = pending.rbegin(); i != pending.rend(); ++i)
            heap.release(*i);
    }
    uint32_t allocate(size_t n) {
        if (!n || n > UINT32_MAX)
            throw Error("Invalid AFPU allocation");
        pending.emplace_back(0);
        const auto offset = pending.back() = heap.allocate(uint32_t(n));
        std::memset(heap.view(offset).data, 0, n);
        return offset;
    }
    uint32_t copy(const Bytes &bytes) {
        auto offset = allocate(bytes.size());
        std::memcpy(heap.view(offset).data, bytes.data(), bytes.size());
        return offset;
    }
    uint32_t label(const std::string &name) {
        const auto offset = allocate((name.size() + 4) & ~size_t(3));
        std::memcpy(heap.view(offset).data, name.data(), name.size());
        return offset;
    }
};
} // namespace
struct OriginalResident::Impl {
    Bindings binding;
    State info;
    std::unique_ptr<BootList> list;
    std::vector<std::unique_ptr<Package>> packages;
    uint32_t serial = 1; // afpu_sys consumed the first generation at 10003490.
    explicit Impl(Bindings b) : binding(b) {}
    ~Impl() {
        for (auto it = packages.rbegin(); it != packages.rend(); ++it)
            binding.device.bmReleaseSheet((*it)->sheet);
    }
    uint32_t object(uint32_t type, uint32_t parent, uint32_t index) {
        return type | ((serial++ & 15u) << 23) | ((parent & 255u) << 15) | (index & 0x7fffu);
    }
    // 1000A050, one NGPF entry. AFPU identifiers share a generation counter
    // across packages, sheets, images, movies and geometry. AFP uses its own.
    uint32_t bind(const std::string &name, IfsArchive archive) {
        auto &h = binding.utility;
        const auto members = uint32_t(archive.entries().size());
        std::string version;
        for (const auto &entry : archive.entries()) {
            if (entry.path == "cversion") {
                const auto v = archive.read(entry.path);
                version.assign(v.begin(), std::find(v.begin(), v.end(), 0));
                if (version.size() >= 32)
                    throw Error("Invalid AFPU converter version");
            }
            if (entry.path == "depend_Exml" || entry.path == "font/flist_Exml" ||
                entry.path == "tex/layoutlist_Exml")
                throw Error("Unsupported AFPU resident extension");
        }
        auto package = std::make_unique<Package>(std::move(archive));
        auto &src = package->source;
        auto sheet = src.residentSheet();
        const auto images = src.textures().size(), movies = src.movies().size();
        size_t shapes = 0;
        for (const auto &m : src.movies())
            shapes += m.shapes.size();
        if (images >= 0x7fff || movies > 2048 - info.streams || shapes >= 0x7fff)
            throw Error("Resident package exceeds AFPU table capacity");
        const auto index = uint32_t(packages.size() + 1);
        Import work(h);
        auto directory = work.allocate(4 * (index + 1));
        auto *entries = h.view(directory).data;
        std::memcpy(entries, h.view(binding.packages).data, index * 4);
        const auto block = work.allocate(72);
        put(entries + index * 4, block);
        auto *head = h.view(block).data;
        const auto id = package->id = object(0x30000000, index, index);
        put(head, id);
        half(head + 26, 1);
        put(head + 56, work.label(name));
        if (!version.empty())
            put(head + 60, work.label(version));
        // 10005968/10005D60 allocate sheet and image tables first. 10005F1D
        // stores source UV half-pixel units and links the image to its sheet.
        const auto texture = work.allocate(28), imageTable = work.allocate(20 * images);
        package->imageTable = imageTable;
        package->texture = texture;
        half(head + 8, 1);
        half(head + 10, uint16_t(images));
        put(head + 28, texture);
        put(head + 32, imageTable);
        auto *tex = h.view(texture).data;
        package->sheet = object(0x08000000, id, 0);
        put(tex, package->sheet);
        put(tex + 4, package->sheet); // native device binding, not a Metal pointer
        put(tex + 8, sheet.width);
        put(tex + 12, sheet.height);
        put(tex + 16, 32);         // argb8888rev
        put(tex + 20, 0x01010101); // nearest/nearest/clamp/clamp
        if (!sheet.name.empty())
            put(tex + 24, work.label(sheet.name));
        for (size_t i = 0; i < images; ++i) {
            const auto &t = src.textures()[i];
            auto *row = h.view(imageTable).data + 20 * i;
            put(row, object(0x10000000, id, uint32_t(i)));
            put(row + 4, package->sheet);
            for (size_t k = 0; k < 4; ++k)
                half(row + 8 + 2 * k, uint16_t(t.uvRect[k] * 2));
            put(row + 16, work.label(t.nameCP932));
        }
        // 1000D2EC -> 10008970 and 100075E0. Pre-size the final arrays;
        // use the same movie/shape traversal for generation and name binding.
        uint8_t *movieTable = nullptr, *geometry = nullptr;
        if (movies) {
            auto offset = work.allocate(movies * 20);
            put(head + 48, offset);
            half(head + 18, uint16_t(movies));
            movieTable = h.view(offset).data;
        }
        if (shapes) {
            auto offset = work.allocate(shapes * 16);
            put(head + 44, offset);
            half(head + 16, uint16_t(shapes));
            geometry = h.view(offset).data;
        }
        uint32_t g = 0, frames = 0;
        for (const auto &m : src.movies()) {
            const auto i = uint32_t(package->movies.size());
            auto prepared = AfpTimeline::prepare(src.movieBytes(m.name), src.bitStreamBytes(m.name));
            // BSI is consumed by source preparation. The fourth word of the
            // 20-byte AFPU row is the movie length, not a pointer to BSI.
            auto *row = movieTable + 20 * i;
            put(row, object(0x48000000, id, i));
            put(row + 4, work.copy(prepared.bytes));
            put(row + 8, work.label(m.name));
            put(row + 12, uint32_t(prepared.bytes.size()));
            auto timeline = std::make_unique<AfpTimeline>(std::move(prepared));
            frames += uint32_t(timeline->root->frames.size());
            package->movies.push_back({std::move(timeline), 0});
            for (const auto shape : m.shapes) {
                const auto raw = src.geometryBytes(m.name, shape);
                Reader reader(raw);
                if (reader.be32() != 0x47453244 || raw.size() < 52 ||
                    Reader(raw, 12).be32() != raw.size())
                    throw Error("Invalid resident GE2D record");
                auto *geo = geometry + 16 * g;
                put(geo, object(0x18000000, id, g++));
                put(geo + 4, work.copy(raw)); // immutable GE2D; parsed on display-list traversal
                put(geo + 12, work.label(m.name + "_shape" + std::to_string(shape)));
            }
        }
        // 10004C90 -> 10001AE0 -> 10001B60. Reserve every free stream before
        // publishing any; a failed upload cannot leave a dangling stream.
        std::vector<uint32_t> slots;
        auto &afp = binding.afp;
        const auto *addresses = afp.view(binding.streams).data;
        for (uint32_t n = 0; n < 2048 && slots.size() < movies; ++n)
            if (!word(afp.base() + word(addresses + 4 * n) + 4))
                slots.push_back(n);
        if (slots.size() != movies)
            throw Error("AFP stream table exhausted");
        info.streamIds.reserve(info.streamIds.size() + movies);
        if (!binding.device.bmUploadSheet(package->sheet, sheet.width, sheet.height,
                                          sheet.bgra.data()))
            throw Error("BM2D resident texture upload failed");
        for (size_t i = 0; i < movies; ++i) {
            auto *row = movieTable + i * 20;
            const auto slot = slots[i], offset = word(addresses + slot * 4);
            const auto gen = uint16_t(word(binding.system + 4));
            const auto handle = 0x08000000u | ((gen & 2047u) << 16) | slot;
            half(binding.system + 4, uint16_t(gen + 1));
            const auto base = word(addresses + (slot & ~7u) * 4);
            auto *stream = afp.view(base).data + (offset - base);
            put(stream + 4, handle);
            put(stream + 8, word(row + 4));
            put(stream + 16, word(row + 8));
            put(row + 16, handle);
            package->movies[i].stream = handle;
            info.streamIds.push_back(handle);
        }
        put(head + 4, word(head + 4) | 4);
        h.release(binding.packages);
        binding.packages = directory;
        work.pending.clear();
        packages.push_back(std::move(package));
        info.packageIds.push_back(id);
        info.members += members;
        ++info.packages;
        ++info.sheets;
        info.sheetBytes += uint32_t(sheet.bgra.size());
        info.images += uint32_t(images);
        info.geometry += g;
        info.streams += uint32_t(movies);
        info.rootFrames += frames;
        return id;
    }
    struct Job {
        Impl &owner;
        AvsNativeFilesystem &files;
        std::string path;
        uint32_t group;
        Failure failure = Failure::none;
        int32_t status = 0;
        std::exception_ptr exception;
        int32_t fail(Failure f, int32_t code = 0) {
            failure = f;
            status = code;
            return 0;
        }
    };
    static int32_t worker(uintptr_t data) noexcept {
        auto &j = *reinterpret_cast<Job *>(data);
        try {
            return j.owner.load(j);
        } catch (...) {
            j.exception = std::current_exception();
            return 0;
        }
    }
    int32_t load(Job &j) {
        uint8_t *slot = nullptr;
        uint32_t n = 0;
        {
            std::lock_guard<AvsServiceMutex> lock(binding.guard);
            for (uint32_t i = 0; i < 256; ++i) {
                auto *row = binding.resources + i * 792;
                if (word(row + 784) == 2 && j.path == reinterpret_cast<const char *>(row + 8)) {
                    put(row + 780, word(row + 780) + 1);
                    ++info.reused;
                    return int32_t(i + 1);
                }
                if (!slot && !word(row + 784)) {
                    slot = row;
                    n = i;
                }
            }
            if (!slot)
                return j.fail(Failure::slots);
            put(slot + 784, 1);
            put(slot + 780, word(slot + 780) + 1);
            put(slot, n);
        }
        const auto target = "/afp" + std::to_string(n) + j.path;
        pathField(slot + 8, j.path);
        pathField(slot + 264, j.path);
        pathField(slot + 520, target);
        const auto mount = j.files.mount({target, j.path, "imagefs", ""});
        if (mount <= 0)
            return j.fail(Failure::mount, mount);
        ++info.mounts;
        auto &registry = j.files.registry();
        auto archive = registry.readImage(target);
        const auto magic = std::find_if(archive.entries().begin(), archive.entries().end(),
                                        [](const auto &e) { return e.path == "magic"; });
        if (magic == archive.entries().end() || magic->size != 4 ||
            archive.read("magic") != Bytes{'N', 'G', 'P', 'F'}) {
            const int32_t code = (magic == archive.entries().end() || magic->size != 4) ? -1 : -8;
            put(slot + 788, uint32_t(code));
            // 1002B910 returns before unmount on negative afpu_ngp_read.
            return j.fail(Failure::magic, code);
        }
        const auto id = bind(j.path, std::move(archive));
        put(slot + 788, id);
        put(slot + 4, j.group);
        put(slot + 784, 2);
        const auto rc = registry.unmount(target);
        if (rc < 0)
            return j.fail(Failure::unmount, rc);
        ++info.unmounts;
        return int32_t(n + 1);
    }
    bool group(uint32_t value, const OriginalGameTables &tables, AvsNativeFilesystem &files,
               AvsTasks &tasks, const std::function<void()> &cancel) {
        for (uint32_t index = 0; index < tables.residents.size(); ++index) {
            const auto &file = tables.residents[index];
            if (file.group != value)
                continue;
            if (cancel)
                cancel();
            if (file.storage != 2 || file.regional)
                throw Error("Unsupported cold resident file variant");
            info.rows.push_back(index);
            Job job{*this, files, "/data/graphics_rb6/" + file.name, value, Failure::none, 0, {}};
            auto token = tasks.create(worker, reinterpret_cast<uintptr_t>(&job), 4096, 1);
            int32_t result = 0;
            if (token > 0) {
                ++info.tasks;
                result = tasks.wait(uint32_t(token));
                tasks.destroy(uint32_t(token));
                ++info.joined;
                if (job.exception)
                    std::rethrow_exception(job.exception);
            } else
                job.fail(Failure::admission, token);
            if (!result) {
                if (!info.error) {
                    info.error = true;
                    info.errorCode = info.errorDetail = 0;
                    info.firstFailedIndex = index;
                    info.failure = job.failure;
                    info.status = job.status;
                }
                return false;
            }
        }
        return true;
    }
};
OriginalResident::OriginalResident(Bindings b) : impl_(std::make_unique<Impl>(b)) {}
OriginalResident::~OriginalResident() = default;
void OriginalResident::start(const OriginalGameTables &tables, AvsNativeFilesystem &files,
                             AvsTasks &tasks, const Before &before,
                             const std::function<void()> &cancel) {
    auto &s = *impl_;
    if (before)
        before(Part::list);
    s.list = std::make_unique<BootList>();
    s.info.listReady = true;
    if (tables.residents.size() != 103)
        throw Error("Missing original resident table");
    s.packages.reserve(103);
    s.info.packageIds.reserve(103);
    if (before)
        before(Part::firstGroup);
    s.info.firstGroup = s.group(0, tables, files, tasks, cancel);
    // 1016A3CD is unconditional even when the first scan returned false.
    if (before)
        before(Part::secondGroup);
    s.info.secondGroup = s.group(2, tables, files, tasks, cancel);
    s.info.utilityUsed = s.binding.utility.stats().used;
}
void OriginalResident::updateBootList() {
    const auto &list = impl_->list;
    // 1005FC00. On cold entry there must be no queued work or reset request.
    if (!list || list->owner[28] || word(list->owner.get() + 24) ||
        word(list->sentinel.get()) != word(list->owner.get() + 20))
        throw Error("Active game asset-list update is not bound");
}
const OriginalResident::State &OriginalResident::state() const {
    return impl_->info;
}
const AfpPackage &OriginalResident::package(uint32_t id) const {
    for (const auto &p : impl_->packages)
        if (p->id == id)
            return p->source;
    throw Error("Unknown resident package");
}
OriginalResident::Bitmap OriginalResident::bitmap(std::string_view name) const {
    // AFPU 10007E98 -> 10007E1C searches packages and image records in
    // registration order. Resolve the actual published image and sheet IDs.
    auto &heap = impl_->binding.utility;
    for (const auto &package : impl_->packages) {
        const auto &textures = package->source.textures();
        for (size_t i = 0; i < textures.size(); ++i) {
            if (textures[i].nameCP932 != name)
                continue;
            const auto *image = heap.view(package->imageTable).data + 20 * i;
            const auto *texture = heap.view(package->texture).data;
            const uint32_t w = word(texture + 8), h = word(texture + 12);
            if (!w || !h || word(image + 4) != word(texture))
                throw Error("Invalid resident sprite binding");
            Bitmap b;
            b.id = word(image);
            b.sheet = word(texture + 4);
            b.name = word(image + 16);
            // 10006150 normalizes half-pixel coordinates, then truncates
            // the visible width and height from the floating-point UVs.
            for (unsigned k = 0; k < 4; ++k) {
                uint16_t coordinate;
                std::memcpy(&coordinate, image + 8 + 2 * k, 2);
                b.uv[k] = float(coordinate) * (0.5f / float(k < 2 ? w : h));
            }
            if (b.uv[0] >= b.uv[1] || b.uv[2] >= b.uv[3] || b.uv[1] > 1 || b.uv[3] > 1)
                throw Error("Invalid resident sprite UVs");
            b.width = uint32_t(float(w) * (b.uv[1] - b.uv[0]));
            b.height = uint32_t(float(h) * (b.uv[3] - b.uv[2]));
            return b;
        }
    }
    throw Error("Missing resident sprite for boot error");
}
const AfpTimeline &OriginalResident::timeline(uint32_t id) const {
    for (const auto &p : impl_->packages)
        for (const auto &m : p->movies)
            if (m.stream == id)
                return *m.timeline;
    throw Error("Unknown resident stream");
}
} // namespace rb
