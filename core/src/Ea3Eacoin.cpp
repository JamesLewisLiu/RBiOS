#include "rb/Ea3Eacoin.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsPropertyPath.hpp"
#include "rb/AvsPropertyStat.hpp"
#include "rb/AvsThreadLocal.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>

namespace rb {
namespace {
constexpr AvsConfigField settings[] = {{3, 0, 1, "eacoin/enable", 0, nullptr},
                                       {10, 1, 64, "eacoin/control_ref", 0, ""},
                                       {7, 68, 4, "eacoin/nr_vslot", 2, nullptr},
                                       {7, 72, 4, "eacoin/sz_opt_buf", 32768, nullptr},
                                       {5, 76, 2, "eacoin/consume_limit", 1000, nullptr}};
constexpr AvsConfigField consume[] = {{10, 0, 50, "event", 0, ""},
                                      {10, 50, 64, "player_ref", 0, nullptr, true},
                                      {10, 114, 64, "price_ref", 0, nullptr, true}};
std::string field(const uint8_t *start, size_t bytes) {
    const auto *last = std::find(start, start + bytes, 0);
    if (last == start + bytes)
        throw Error("Unterminated EA3 eacoin setting");
    return {start, last};
}
uint32_t read(const uint8_t *ptr) {
    uint32_t n;
    std::memcpy(&n, ptr, 4);
    return n;
}
void put(uint8_t *ptr, uint32_t n) {
    std::memcpy(ptr, &n, 4);
}
} // namespace
int32_t Ea3Eacoin::TestControl::begin(bool service, bool enabled, bool workerReady, bool fatal) {
    // 10007340 sets EAX=0 for 10007390. No positive-level tracker or
    // maintenance checks run at this level.
    const bool admitted = service && enabled && workerReady && !fatal;
    lastAdmission = admitted ? 0 : -15;
    if (admitted)
        pending = true;
    return *lastAdmission;
}
Ea3Eacoin::TestControl::Poll Ea3Eacoin::TestControl::poll(bool commandInFlight) {
    if (!pending)
        return Poll::idle;
    if (commandInFlight)
        return Poll::busy;
    pending = false;
    ++completions;
    return Poll::completed;
}
void Ea3Eacoin::TestControl::apply(AvsArenaSpan slot, Operation operation) {
    if (!slot.data || slot.size != slotBytes)
        throw Error("Invalid eacoin virtual slot");
    auto *p = slot.data;
    if (operation == Operation::resetPending) {
        // 100083B0 /eacoin/reset is not the abort completion path.
        put(p + 28, 0);
        return;
    }
    // 10009310 does not clear the whole record. In particular it preserves
    // the index, +28, and the tails of its fixed-size string fields.
    put(p + 4, 0);
    std::memset(p + 8, 0xff, 20);
    std::memset(p + 32, 0, 52);
    for (auto offset : {84, 88, 92, 133, 150, 176, 241, 304, 345, 426})
        p[offset] = 0;
    std::memset(p + 168, 0, 8);
    std::memset(p + 292, 0, 8);
    put(p + 300, UINT32_MAX);
    if (operation == Operation::finishAbort)
        for (auto offset : {48, 52, 56, 60})
            put(p + offset, uint32_t(-22));
}
struct Ea3Eacoin::Impl {
    AvsTasks &tasks;
    Available available;
    const bool servicesEnabled;
    // 10055F78: the current command owner, independent of per-slot +28.
    // The offline client has no posted commands.
    std::optional<uint32_t> currentCommand;
    State info;
    std::array<uint8_t, 80> image{};
    Property configuration, options;
    std::vector<Rule> rules;
    AvsBlockHeap::Lease configWork, optionWork, table;
    std::vector<AvsBlockHeap::Lease> slots;
    std::unique_ptr<AvsServiceMutex> mutex;
    std::unique_ptr<AvsEvent> event;
    std::atomic<bool> active{false};
    mutable std::mutex lifecycle;
    std::condition_variable changed;
    Impl(AvsTasks &tasks, Available query, bool service)
        : tasks(tasks), available(std::move(query)), servicesEnabled(service) {}
    AvsArenaSpan slot(uint32_t i) const {
        if (i >= info.slotCount)
            throw std::out_of_range("Invalid eacoin slot index");
        return {slots.at(read(table.get() + 4 * i) - 1).get(), TestControl::slotBytes};
    }
    void visit(Ea3PrimaryClient &client, const Property &parent, const std::string &path) {
        for (const auto &entry : parent.children) {
            const auto full = path + "/" + entry.name;
            if (entry.name.size() > 36 || full.size() >= 64)
                throw Error("EA3 eacoin path exceeds original capacity");
            if (const auto *type = entry.child("type")) {
                if (type->type != 11 || type->value.empty() || type->value.size() > 16 ||
                    type->value.back() || type->string() != "consume")
                    throw Error("Invalid EA3 eacoin event type");
                // 10006FD0 imports the name and two paths from the clone, then
                // rebinds the second map to those paths in the option document.
                std::array<uint8_t, 182> rule{};
                for (const auto &f : consume)
                    importAvsConfigField(&entry, f, rule.data(), rule.size());
                const auto player = field(rule.data() + 50, 64);
                const auto price = field(rule.data() + 114, 64);
                importAvsConfigField(&options, {3, 178, 1, player.c_str(), 0, nullptr, true},
                                     rule.data(), rule.size());
                importAvsConfigField(&options, {5, 180, 2, price.c_str(), 0, nullptr, true},
                                     rule.data(), rule.size());
                if (!rule[178] || rule[178] >= info.slotCount)
                    throw Error("Invalid EA3 eacoin virtual slot");
                Rule decoded{full, field(rule.data(), 50), rule[178],
                             uint16_t(rule[180] | (uint16_t(rule[181]) << 8))};
                if (!client.registerEventName(decoded.event))
                    ++info.registrationFailures;
                rules.push_back(std::move(decoded));
            }
            visit(client, entry, full);
        }
    }
    std::optional<Property> readOptions(const Loader &load, uint32_t bytes) {
        if (!load)
            throw Error("Missing EA3 eacoin option adapter");
        try {
            auto tree = load({optionWork.get(), bytes});
            // AVS 1000B700 rejects even a small document under 848 bytes.
            if (!tree || bytes < 848 || packedPropertyStat(tree->root).minimumBytes > bytes)
                return std::nullopt;
            return std::move(tree->root);
        } catch (const Error &) {
            // 10006D30: no options is nonfatal. A bad reference in a
            // successfully opened document is handled outside this catch.
            return std::nullopt;
        }
    }
    void start(AvsDescriptors &d, AvsMutexes &m, AvsResourcePool &events, AvsBlockHeap &heap,
               Ea3PrimaryClient &client, Ea3Xrpc &registry, const Property &root,
               const Loader &load, const BeforePart &before) {
        for (const auto &f : settings)
            importAvsConfigField(&root, f, image.data(), image.size());
        info.enabled = image[0] != 0;
        if (!info.enabled)
            return;
        const auto enter = [&](Part part) {
            if (before)
                before(part);
        };
        enter(Part::module);
        registry.registerEacoin();
        enter(Part::configuration);
        const auto source = referAvsProperty(root, "pos/eacoin");
        if (!source.node || source.attribute || source.error != AvsPathError::none)
            throw Error("Missing EA3 POS eacoin subtree");
        info.configurationBytes = packedPropertyStat(*source.node).arenaBytes;
        configWork = heap.reservePrivate(int32_t(info.configurationBytes), AvsBlockHeap::End::high);
        configuration = *source.node;
        const auto bytes = read(image.data() + 72);
        const auto last = read(image.data() + 68);
        if (bytes > INT32_MAX || last >= uint32_t(INT32_MAX / 4))
            throw Error("EA3 eacoin work size exceeds original range");
        optionWork = heap.reservePrivate(int32_t(bytes));
        enter(Part::slots);
        info.slotCount = last + 1;
        table = heap.reservePrivate(int32_t(4 * info.slotCount));
        // Slot zero is allocated, but cannot be selected by a consume rule.
        // Store one-based bindings in the table rather than ARM64 pointers.
        for (uint32_t i = 0; i < info.slotCount; ++i) {
            auto slot = heap.reservePrivate(TestControl::slotBytes);
            put(slot.get(), i);
            TestControl::apply({slot.get(), TestControl::slotBytes},
                               TestControl::Operation::initialize);
            slots.push_back(std::move(slot));
            put(table.get() + 4 * i, i + 1);
        }
        enter(Part::options);
        if (auto loaded = readOptions(load, bytes)) {
            options.children.push_back(std::move(*loaded));
            info.optionsLoaded = true;
            enter(Part::rules);
            visit(client, configuration, "/eacoin");
            const auto control = referAvsProperty(options, field(image.data() + 1, 64));
            info.control = control.node && !control.attribute && control.node->type == 3 &&
                           control.node->value.size() == 1 && control.node->value[0] != 0;
            if (info.control)
                client.requestEacoinTracking();
        }
        mutex = std::make_unique<AvsServiceMutex>(d, m, "EA3 eacoin");
        event = std::make_unique<AvsEvent>(d, events);
        info.mutex = mutex->token();
        info.event = event->token();
        enter(Part::task);
        if (!available)
            throw Error("Missing EA3 eacoin service lookup");
        active.store(true);
        const auto task = tasks.create(worker, reinterpret_cast<uintptr_t>(this), 4096, 2);
        if (task <= 0)
            throw Error("EA3 eacoin task creation failed");
        info.task = uint32_t(task);
        std::unique_lock<std::mutex> lock(lifecycle);
        if (!changed.wait_for(lock, std::chrono::seconds(5),
                              [&] { return info.serviceChecks || info.failed; }) ||
            info.failed)
            throw Error("EA3 eacoin worker failed to enter");
    }
    static int32_t worker(uintptr_t arg) {
        auto &s = *reinterpret_cast<Impl *>(arg);
        try {
            if (!AvsThreadLocal::currentDescriptor())
                throw Error("Missing eacoin worker TLS");
            while (s.active.load()) {
                const bool ready = s.available();
                {
                    std::lock_guard<std::mutex> guard(s.lifecycle);
                    ++s.info.serviceChecks;
                    s.info.waiting = !ready;
                    s.info.ready = ready;
                    s.changed.notify_all();
                }
                if (ready)
                    break;
                const auto rc = s.event->wait(0x7fffffffu, AvsEvent::any, nullptr, 100);
                if (rc && rc != AvsEvent::timeout)
                    throw Error("EA3 eacoin service wait failed");
            }
            // 10006250: no active virtual-slot command has been submitted.
            // Only the high bit wakes the second, unbounded idle wait.
            while (s.active.load())
                if (s.event->wait(0x80000000u, AvsEvent::any, nullptr))
                    throw Error("EA3 eacoin task wait failed");
            std::lock_guard<std::mutex> guard(s.lifecycle);
            s.info.ready = s.info.waiting = false;
            return 0;
        } catch (...) {
            std::lock_guard<std::mutex> guard(s.lifecycle);
            s.info.failed = true;
            s.changed.notify_all();
            return -1;
        }
    }
    ~Impl() {
        active.store(false);
        if (info.task) {
            event->signal(UINT32_MAX);
            try {
                tasks.wait(info.task);
            } catch (...) { /* Release completed task below. */
            }
            try {
                tasks.destroy(info.task);
            } catch (...) { /* Continue partial cleanup. */
            }
        }
        event.reset();
        mutex.reset();
        for (auto &slot : slots)
            slot.reset();
        table.reset();
        optionWork.reset();
        configWork.reset();
    }
};
Ea3Eacoin::Ea3Eacoin(AvsDescriptors &d, AvsMutexes &m, AvsResourcePool &events, AvsTasks &tasks,
                     AvsBlockHeap &heap, Ea3PrimaryClient &client, Ea3Xrpc &registry,
                     const Property &root, const Loader &load, Available available,
                     bool servicesEnabled, const BeforePart &before)
    : impl_(std::make_unique<Impl>(tasks, std::move(available), servicesEnabled)) {
    impl_->start(d, m, events, heap, client, registry, root, load, before);
}
Ea3Eacoin::~Ea3Eacoin() = default;
Ea3Eacoin::State Ea3Eacoin::state() const {
    std::lock_guard<std::mutex> guard(impl_->lifecycle);
    return impl_->info;
}
const std::array<uint8_t, 80> &Ea3Eacoin::configuration() const {
    return impl_->image;
}
std::vector<Ea3Eacoin::Rule> Ea3Eacoin::rules() const {
    std::lock_guard<std::mutex> guard(impl_->lifecycle);
    return impl_->rules;
}
int32_t Ea3Eacoin::playerSlotState(const std::string &path) const {
    // EA3 ordinal 69 reads a player index from the loaded option tree.
    auto &s = *impl_;
    uint32_t index;
    {
        std::lock_guard<std::mutex> guard(s.lifecycle);
        if (!s.servicesEnabled || !s.info.enabled || !s.info.ready || s.info.failed) return -15;
        const auto option = referAvsProperty(s.options,path);
        if (option.error != AvsPathError::none || option.attribute || !option.node ||
            option.node->type != 3 || option.node->value.size() != 1)
            throw Error("Missing EA3 player slot option");
        index = option.node->value.front();
        if (!index || index >= s.info.slotCount) throw Error("Invalid EA3 player slot");
    }
    return int32_t(slot(index).state);
}
int32_t Ea3Eacoin::price(const std::string &path) const {
    // EA3 ordinal 78, 100085E0 -> 10008660 -> 10007390.
    const auto &s = *impl_;
    std::lock_guard<std::mutex> guard(impl_->lifecycle);
    if (!s.servicesEnabled || !s.info.enabled || !s.info.ready || s.info.failed) return -15;
    for (const auto &rule : s.rules)
        if (rule.path == path) return rule.price;
    throw Error("Missing EA3 price rule: " + path);
}
int32_t Ea3Eacoin::reloadOptions(Ea3PrimaryClient &client, const Loader &load) {
    // 100083B0 -> 10006D30: release the old document before opening the
    // mounted file. A reload does not reset slots or re-run tracker setup.
    auto &s = *impl_;
    if (!s.info.enabled)
        return -15;
    std::lock_guard<AvsServiceMutex> guard(*s.mutex);
    {
        std::lock_guard<std::mutex> lock(s.lifecycle);
        s.options.children.clear();
        s.rules.clear();
        s.info.optionsLoaded = false;
    }
    auto tree = s.readOptions(load, read(s.image.data() + 72));
    if (tree) {
        std::lock_guard<std::mutex> lock(s.lifecycle);
        s.options.children.push_back(std::move(*tree));
        try {
            s.visit(client, s.configuration, "/eacoin");
        } catch (...) {
            s.rules.clear();
            s.options.children.clear();
            throw;
        }
        s.info.optionsLoaded = true;
    }
    // The original returns zero on dispatch even if the file was absent.
    return 0;
}
int32_t Ea3Eacoin::resetPending() {
    auto &s = *impl_;
    if (!s.info.enabled)
        return -15;
    std::lock_guard<AvsServiceMutex> guard(*s.mutex);
    for (uint32_t i = 0; i < s.info.slotCount; ++i)
        TestControl::apply(s.slot(i), TestControl::Operation::resetPending);
    return 0;
}
void Ea3Eacoin::beginTestWait() {
    auto &s = *impl_;
    {
        std::lock_guard<std::mutex> lock(s.lifecycle);
        if (!s.servicesEnabled || !s.info.enabled || !s.info.ready || s.info.failed) {
            s.info.test.begin(s.servicesEnabled, s.info.enabled, s.info.ready, s.info.failed);
            return;
        }
    }
    // Never hold the lifecycle lock while waiting for an AVS service mutex.
    std::lock_guard<AvsServiceMutex> guard(*s.mutex);
    std::lock_guard<std::mutex> lock(s.lifecycle);
    s.info.test.begin(s.servicesEnabled, s.info.enabled, s.info.ready, s.info.failed);
}
int32_t Ea3Eacoin::readTestWaitStatus() {
    auto &s = *impl_;
    {
        std::lock_guard<std::mutex> lock(s.lifecycle);
        if (!s.info.test.pending)
            return 0;
    }
    std::lock_guard<AvsServiceMutex> guard(*s.mutex);
    std::lock_guard<std::mutex> lock(s.lifecycle);
    const auto result = s.info.test.poll(s.currentCommand.has_value());
    if (result == TestControl::Poll::busy)
        return 1;
    if (result == TestControl::Poll::completed)
        for (uint32_t i = 0; i < s.info.slotCount; ++i)
            TestControl::apply(s.slot(i), TestControl::Operation::finishAbort);
    return 0;
}
Ea3Eacoin::Slot Ea3Eacoin::slot(uint32_t index) const {
    auto &s = *impl_;
    if (index >= s.info.slotCount)
        throw std::out_of_range("Invalid eacoin slot index");
    std::lock_guard<AvsServiceMutex> guard(*s.mutex);
    const auto *record = s.slot(index).data;
    Slot out{};
    out.index = read(record);
    out.state = read(record + 4);
    out.pending = read(record + 28);
    out.result = int32_t(read(record + 300));
    std::memcpy(out.commands.data(), record + 8, 20);
    std::memcpy(out.commandStatus.data(), record + 48, 16);
    return out;
}
bool Ea3Eacoin::waitForServiceCheck(uint32_t minimum, uint32_t milliseconds) const {
    auto &s = *impl_;
    std::unique_lock<std::mutex> guard(s.lifecycle);
    return s.changed.wait_for(guard, std::chrono::milliseconds(milliseconds), [&] {
        return s.info.failed || s.info.serviceChecks >= minimum;
    }) && !s.info.failed;
}
} // namespace rb
