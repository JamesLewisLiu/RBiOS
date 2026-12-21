#include "rb/Ea3Packages.hpp"
#include "rb/AvsThreadLocal.hpp"
#include "rb/Binary.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>

namespace rb {
namespace {
uint32_t get(const uint8_t *p) {
    uint32_t n;
    std::memcpy(&n, p, 4);
    return n;
}
void put(uint8_t *p, uint32_t n) {
    std::memcpy(p, &n, 4);
}
bool supported(const Ea3Packages::Record &r) {
    // AVS 223 at 10011800 compares the sumtype case-insensitively.
    return (r[548] == 'M' || r[548] == 'm') && (r[549] == 'D' || r[549] == 'd') && r[550] == '5' &&
           !r[551];
}
} // namespace
struct Ea3Packages::Impl {
    struct Page {
        int32_t count = -1;
        AvsBlockHeap::Lease data;
    };
    struct Cursor {
        Impl *owner = nullptr;
        uint8_t *slot = nullptr;
    };
    AvsDescriptors &d;
    AvsBlockHeap &heap;
    AvsTasks &tasks;
    Input input;
    AvsBlockHeap::Lease listArena, fileArena, pagePointers;
    std::unique_ptr<AvsResourcePool> lists, files;
    std::unique_ptr<AvsServiceMutex> descriptorLock, swapLock;
    std::unique_ptr<AvsEvent> event;
    std::array<Page, 2> pages;
    unsigned current = 0;
    uint32_t generation = 0;
    std::vector<Cursor> cursors;
    std::atomic<bool> stopping{false};
    std::atomic<uint32_t> period{0};
    std::atomic<bool> automatic{false};
    std::mutex lifecycle;
    std::condition_variable changed;
    State info;
    Impl(AvsDescriptors &desc, AvsBlockHeap &heap, AvsTasks &tasks, Input in)
        : d(desc), heap(heap), tasks(tasks), input(std::move(in)) {}
    void start(AvsMutexes &m, AvsResourcePool &events, const BeforePart &before) {
        const auto enter = [&](Part part) {
            if (before)
                before(part);
        };
        if (!input.clock || !input.available || !input.period || !input.files || !input.open ||
            !input.entries)
            throw Error("Invalid EA3 package list parameters");
        const auto high = [&](int32_t bytes) {
            return heap.reservePrivate(bytes, AvsBlockHeap::End::high);
        };
        period.store(input.period);
        automatic.store(input.autoDownload);
        const uint32_t listBytes = 32u * input.files + 44, fileBytes = 640u * input.open + 44;
        listArena = high(int32_t(listBytes));
        fileArena = high(int32_t(fileBytes));
        lists = std::make_unique<AvsResourcePool>(d, 16, input.files, 16,
                                                  AvsArenaSpan{listArena.get(), listBytes});
        files = std::make_unique<AvsResourcePool>(d, 620, input.open, 16,
                                                  AvsArenaSpan{fileArena.get(), fileBytes});
        descriptorLock = std::make_unique<AvsServiceMutex>(d, m, "EA3 package descriptors");
        info.listPool = lists->descriptor();
        info.filePool = files->descriptor();
        info.descriptorMutex = descriptorLock->token();
        cursors.resize(input.files);
        enter(Part::buffers);
        pagePointers = high(8);
        for (unsigned i = 0; i < 2; ++i) {
            pages[i].data = high(604 * input.entries);
            put(pagePointers.get() + 4 * i,
                i + 1); // native page binding, never a truncated pointer
        }
        enter(Part::machine);
        event = std::make_unique<AvsEvent>(d, events);
        swapLock = std::make_unique<AvsServiceMutex>(d, m, "EA3 package swap");
        info.swapMutex = swapLock->token();
        info.event = event->token();
        enter(Part::listTask);
        const auto list = tasks.create(listWorker, reinterpret_cast<uintptr_t>(this), 4096, 2);
        if (list <= 0)
            throw Error("EA3 package list task creation failed");
        info.listTask = uint32_t(list);
        enter(Part::downloadTask);
        const auto download =
            tasks.create(downloadWorker, reinterpret_cast<uintptr_t>(this), 16384, 2);
        if (download <= 0)
            throw Error("EA3 package download task creation failed");
        info.downloadTask = uint32_t(download);
        std::unique_lock<std::mutex> lock(lifecycle);
        if (!changed.wait_for(lock, std::chrono::seconds(5),
                              [&] {
                                  return info.failed ||
                                         ((info.listReady || (info.unavailableWorkers & 1)) &&
                                          (info.downloadReady || (info.unavailableWorkers & 2)));
                              }) ||
            info.failed)
            throw Error("EA3 package task initialization failed");
    }
    static int32_t listWorker(uintptr_t arg) {
        return reinterpret_cast<Impl *>(arg)->run(true);
    }
    static int32_t downloadWorker(uintptr_t arg) {
        return reinterpret_cast<Impl *>(arg)->run(false);
    }
    int32_t run(bool list) {
        try {
            if (!AvsThreadLocal::currentDescriptor())
                throw Error("Missing EA3 package task TLS");
            if (list)
                fetch();
            else
                download();
            return 0;
        } catch (...) {
            std::lock_guard<std::mutex> guard(lifecycle);
            info.failed = true;
            changed.notify_all();
            return -1;
        }
    }
    void wait(uint64_t delay) {
        if (!delay || stopping.load())
            return;
        const auto rc = event->wait(UINT32_MAX, AvsEvent::any, nullptr, delay);
        if (rc && rc != AvsEvent::timeout)
            throw Error("EA3 package event wait failed");
    }
    bool publish(const std::optional<std::vector<Record>> &reply) {
        if (!reply || reply->size() > input.files || reply->size() > input.entries)
            return false;
        // Only the list task writes the inactive page. Readers hold the swap
        // mutex while copying a row, so no pointer escapes the prior generation.
        auto &target = pages[current ^ 1u];
        target.count = 0;
        for (const auto &row : *reply)
            if (supported(row)) {
                std::memcpy(target.data.get() + 604 * target.count, row.data(), 604);
                ++target.count;
            }
        std::lock_guard<AvsServiceMutex> guard(*swapLock);
        current ^= 1u;
        ++generation;
        std::lock_guard<std::mutex> lock(lifecycle);
        info.generation = generation;
        info.count = target.count;
        return true;
    }
    void unavailable(unsigned mask) {
        std::lock_guard<std::mutex> guard(lifecycle);
        info.unavailableWorkers |= mask;
        changed.notify_all();
    }
    void fetch() {
        Ea3Balancer timer(heap, input.localTag, "pkglist", 180, false, true, input.clock());
        if (!timer.active())
            return unavailable(1);
        while (!stopping.load()) {
            const bool ready = input.available();
            {
                std::lock_guard<std::mutex> guard(lifecycle);
                info.listReady = true;
                info.waiting = !ready;
                ++info.serviceChecks;
                changed.notify_all();
            }
            if (ready)
                break;
            wait(100);
        }
        uint32_t retry = 5;
        while (!stopping.load()) {
            timer.mark(input.clock());
            pages[current ^ 1u].count = -1;
            const bool received = input.request && publish(input.request(input.files));
            const auto cap = period.load();
            const auto cycle = received ? cap : std::min(cap, retry * 2u);
            if (cycle != retry)
                timer.setCycle(int32_t(cycle), input.clock());
            retry = cycle;
            {
                std::lock_guard<std::mutex> guard(lifecycle);
                ++info.listCalls;
                if (!received)
                    ++info.rejectedLists;
                changed.notify_all();
            }
            wait(timer.remaining(input.clock()));
        }
    }
    void download() {
        AvsBlockHeap::Lease records(static_cast<uint8_t *>(heap.allocatePrivate(624 * input.files)),
                                    AvsBlockHeap::Free{&heap});
        if (!records)
            return unavailable(2);
        Ea3Balancer checks(heap, input.localTag, "pkglist-download-all-check", 10, false, false,
                           input.clock());
        Ea3Balancer reports(heap, input.localTag, "pkglist-download-all-progress", 1800, false,
                            false, input.clock());
        if (!checks.active() || !reports.active())
            return unavailable(2);
        std::unique_lock<std::mutex> lock(lifecycle);
        info.downloadReady = true;
        changed.notify_all();
        while (!changed.wait_for(lock, std::chrono::milliseconds(100),
                                 [&] { return stopping.load(); })) {
            lock.unlock();
            bool checked = false, missing = false, report = false, accepted = false;
            uint32_t reportPercent = 0;
            uint32_t reportPercent = 0;
            if (automatic.load()) {
                if (checks.due(input.clock())) {
                    checks.mark(input.clock());
                    checked = true;
                    const auto id = open();
                    missing = !id;
                    if (id) {
                        Record row;
                        const auto result = next(id, row);
                        close(id);
                        if (result > 0)
                            throw Error("EA3 package transfer is unavailable offline");
                    }
                }
                if (reports.due(input.clock())) {
                    reports.mark(input.clock());
                    report = true;
                    // 10016E20: the total and downloaded byte fields are
                    // +540 and +608 in the 624-byte working records.
                    uint64_t total = 0, done = 0;
                    for (uint32_t i = 0; i < input.files; ++i) {
                        const auto *slot = records.get() + 624 * i;
                        total += get(slot + 540);
                        done += get(slot + 608) | (uint64_t(get(slot + 612)) << 32);
                    }
                    const auto percent = total ? uint32_t(100 * done / total) : 0u;
                    info.progressPercent = percent;
                    accepted = input.progress && input.progress(percent);
                }
            }
            lock.lock();
            ++info.downloadPasses;
            info.checks += checked;
            info.missingLists += missing;
            info.progressCalls += report;
            info.rejectedProgress += report && !accepted;
            changed.notify_all();
        }
    }
    static int32_t release(uintptr_t payload) {
        auto &c = *reinterpret_cast<Cursor *>(payload);
        auto &self = *c.owner;
        std::lock_guard<AvsServiceMutex> lock(*self.descriptorLock);
        self.d.replace(get(c.slot), nullptr, 0);
        std::memset(c.slot, 0, 12);
        put(c.slot + 12, UINT32_MAX);
        self.lists->release(c.slot);
        c.slot = nullptr;
        return 0;
    }
    uint32_t open() {
        std::lock_guard<AvsServiceMutex> guard(*swapLock);
        if (pages[current].count < 0)
            return 0;
        std::lock_guard<AvsServiceMutex> lock(*descriptorLock);
        auto *slot = static_cast<uint8_t *>(lists->allocate());
        if (!slot)
            return 0;
        const auto index = lists->indexOf(slot);
        auto &cursor = cursors.at(index);
        cursor = {this, slot};
        const auto id = d.allocate(18, release, reinterpret_cast<uintptr_t>(&cursor));
        if (!id) {
            lists->release(slot);
            cursor.slot = nullptr;
            return 0;
        }
        put(slot, id);
        put(slot + 4, 1);
        put(slot + 8, generation);
        put(slot + 12, UINT32_MAX);
        return id;
    }
    uint8_t *find(uint32_t token) {
        uintptr_t payload = 0;
        if ((token & 0x7e0000u) != 0x240000u || !d.lookup(token, &payload) || !payload)
            return nullptr;
        for (const auto &cursor : cursors)
            if (reinterpret_cast<uintptr_t>(&cursor) == payload && cursor.slot &&
                get(cursor.slot) == token)
                return cursor.slot;
        return nullptr;
    }
    int32_t next(uint32_t token, Record &out) {
        std::lock_guard<AvsServiceMutex> guard(*swapLock);
        std::lock_guard<AvsServiceMutex> lock(*descriptorLock);
        auto *slot = find(token);
        if (!slot || get(slot + 8) != generation)
            return -1;
        auto &page = pages[current];
        const auto at = int32_t(get(slot + 12));
        if (at >= page.count)
            return 0;
        put(slot + 12, uint32_t(at + 1));
        if (at + 1 >= page.count)
            return 0;
        std::memcpy(out.data(), page.data.get() + 604 * (at + 1), 604);
        return 1;
    }
    bool close(uint32_t token) {
        std::lock_guard<AvsServiceMutex> guard(*descriptorLock);
        return find(token) && d.release(token) == 0;
    }
    void join(uint32_t token) noexcept {
        if (!token)
            return;
        try {
            tasks.wait(token);
        } catch (...) { /* Still release completed worker ownership. */
        }
        try {
            tasks.destroy(token);
        } catch (...) { /* Finish cancellation. */
        }
    }
    ~Impl() {
        stopping.store(true);
        changed.notify_all();
        join(info.downloadTask);
        // No original list or file may remain open when the package owner
        // detaches. Invalidate any outstanding native cursors on cancellation.
        for (auto &cursor : cursors)
            if (cursor.slot)
                d.release(get(cursor.slot));
        if (event)
            event->signal(1);
        join(info.listTask);
        swapLock.reset();
        event.reset();
        for (auto &page : pages)
            page.data.reset();
        pagePointers.reset();
        descriptorLock.reset();
        files.reset();
        lists.reset();
        fileArena.reset();
        listArena.reset();
    }
};
Ea3Packages::Ea3Packages(AvsDescriptors &d, AvsMutexes &m, AvsBlockHeap &heap,
                         AvsResourcePool &events, AvsTasks &tasks, Input input,
                         const BeforePart &before)
    : impl_(std::make_unique<Impl>(d, heap, tasks, std::move(input))) {
    impl_->start(m, events, before);
}
Ea3Packages::~Ea3Packages() = default;
Ea3Packages::State Ea3Packages::state() const {
    std::lock_guard<std::mutex> guard(impl_->lifecycle);
    return impl_->info;
}
bool Ea3Packages::waitFor(uint32_t checks, uint32_t lists, uint32_t downloads, uint32_t ms) const {
    std::unique_lock<std::mutex> guard(impl_->lifecycle);
    return impl_->changed.wait_for(guard, std::chrono::milliseconds(ms), [&] {
        const auto &s = impl_->info;
        return s.failed ||
               (s.serviceChecks >= checks && s.listCalls >= lists && s.downloadPasses >= downloads);
    }) && !impl_->info.failed;
}
void Ea3Packages::updatePolicy(uint32_t period, bool autoDownload) {
    impl_->period.store(period);
    impl_->automatic.store(autoDownload);
}
bool Ea3Packages::wakeList() {
    return impl_->event->signal(1);
}
uint32_t Ea3Packages::openList() {
    return impl_->open();
}
int32_t Ea3Packages::next(uint32_t token, Record &row) {
    return impl_->next(token, row);
}
bool Ea3Packages::closeList(uint32_t token) {
    return impl_->close(token);
}
} // namespace rb
