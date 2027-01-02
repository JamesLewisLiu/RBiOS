#include "rb/OriginalDeviceBoot.hpp"
#include "rb/AvsNativeFilesystem.hpp"
#include "rb/AvsTasks.hpp"
#include "rb/Binary.hpp"
#include "rb/OriginalCabinetInput.hpp"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <mutex>

namespace rb {
namespace {
// device.dll:100012A0 -> 100025F0 -> 100033E0. The two endpoints are
// independently opened even if the first attempt fails. Neither native
// platform has a P4IO driver. Do not represent the touch screen as one.
struct CabinetBoard {
    std::array<uint8_t, 280> device{};
    std::array<uint8_t, 1144> control{};
    std::array<uint8_t, 24> handles{};
    using Port = OriginalDeviceBoot::Port;
    OriginalDeviceBoot::OpenPort provider;
    std::unique_ptr<OriginalDeviceBoot::Endpoint> open(Port port, OriginalDeviceBoot::State &s) {
        ++s.openAttempts;
        return provider ? provider(port) : nullptr;
    }
    int32_t initialize(uint32_t timeout, OriginalDeviceBoot::State &s) {
        s.timeout = timeout;
        s.portProvider = bool(provider);
        device.fill(0);
        control.fill(0);
        handles.fill(0);
        const auto interrupt = open(Port::interrupt, s);
        const auto bulk = open(Port::bulk, s);
        if (!interrupt || !bulk)
            return -1;
        throw Error("P4IO endpoint processing is not available");
    }
};

// 10064A90 reads the marker contents but only tests the returned pointer.
// Retain the source's nonnegative read test, including the zero-length case.
bool marker(AvsMountRegistry &files) {
    std::unique_ptr<AvsMountedFile> file;
    if (files.open("/factory/rbfact00.txt", file, 1, 0644) < 0)
        return false;
    AvsFileStat info;
    if (!file->stat(info) || info.type != 2 || info.size > 0x100000)
        throw Error("Invalid cabinet factory marker");
    Bytes bytes(std::max<size_t>(1, size_t(info.size)));
    const auto read = file->read(bytes.data(), uint32_t(info.size));
    file->close();
    return read >= 0;
}
} // namespace

struct OriginalDeviceBoot::Impl {
    AvsNativeFilesystem &files;
    AvsTasks &tasks;
    CabinetBoard board;
    std::shared_ptr<CabinetControls> controls;
    ReadSecuritySlots readSecuritySlots = nullptr;
    bool pollNative(State &s) {
        const auto sample = controls->nativeState();
        s.inputSamples = sample.samples;
        s.nativeReady = sample.enabled && sample.attached && sample.samples;
        return s.nativeReady;
    }
    std::mutex lifecycle;
    mutable std::mutex gate;
    std::condition_variable wake;
    State info;
    Services services;
    uint32_t ownerRequest = 0;
    DataResult charts{};
    NetworkResult network{};
    // Called by the worker without gate held. Publishing the request and
    // entering the wait are atomic with respect to collect() and stop().
    bool request(const State &s) {
        std::unique_lock<std::mutex> lock(gate);
        info = s;
        ownerRequest = s.phase;
        wake.wait(lock,[&] { return !ownerRequest || closing; });
        return !closing;
    }
    void serve() {
        std::unique_lock<std::mutex> lock(gate);
        if (!ownerRequest || closing) return;
        const auto phase = ownerRequest;
        lock.unlock();
        if (phase == 12) {
            if (!services.loadData) throw Error("Missing boot data owner");
            charts = services.loadData();
        } else if (phase == 22) {
            if (!services.startNetwork) throw Error("Missing boot service owner");
            network = services.startNetwork();
        }
        lock.lock();
        ownerRequest = 0;
        wake.notify_all();
    }
    bool closing = false, entered = false;
    Impl(AvsNativeFilesystem &f, AvsTasks &t) : files(f), tasks(t) {}

    void factory(State &s) {
        s.factoryChecked = true;
        // AVS export 2 selects fs. Never probe a host volume named G:.
        s.factoryMount = files.mount({"/factory", "g:/", "fs", ""});
        if (s.factoryMount <= 0)
            return;
        try {
            s.factoryMarker = marker(files.registry());
        } catch (...) {
            files.registry().unmount("/factory");
            throw;
        }
        s.factoryUnmounted = files.registry().unmount("/factory") == 0;
        if (!s.factoryUnmounted)
            throw Error("Cannot release factory mount");
    }
    static int32_t worker(uintptr_t context) {
        auto &owner = *reinterpret_cast<Impl *>(context);
        // A private copy prevents a partially updated phase/status pair from
        // being observed. The owner publishes after each original switch arm.
        std::unique_lock<std::mutex> lock(owner.gate);
        State s = owner.info;
        try {
            while (!owner.closing) {
                lock.unlock();
                switch (s.phase) {
                case 0:
                    s.phase = 1;
                    owner.factory(s);
                    break;
                case 1:
                    s.status = 2;
                    if (s.nativeInput) {
                        // The platform input path has no USB endpoint or coin output.
                        s.deviceResult = -1;
                        s.phase = owner.pollNative(s) ? 2 : 3;
                        break;
                    }
                    s.deviceResult = owner.board.initialize(600, s);
                    if (s.deviceResult >= 0)
                        throw Error("Hardware success path is not bound");
                    s.phase = 3;
                    break;
                case 2:
                    // 1005C5E0 publishes the logical input result while
                    // observing the original eleven increments and exit tick.
                    if (!owner.pollNative(s)) { s.phase = 3; break; }
                    s.status = 1;
                    if (s.settleTicks > 10) s.phase = 4;
                    else ++s.settleTicks;
                    break;
                case 4:
                    if (!owner.pollNative(s)) { s.phase = 3; break; }
                    // MBR expects both logical slots, in device order. Keep
                    // the missing-service path independent of surface readiness.
                    if (owner.readSecuritySlots)
                        s.securitySlots = owner.readSecuritySlots();
                    if (s.securitySlots == SecuritySlots{0x100, 0x101}) {
                        s.securityStatus = 1;
                    } else {
                        s.securityResult = 50;
                        s.securityStatus = s.securityDetail = 3;
                    }
                    s.phase = s.securityStatus == 1 ? 5 : 6;
                    break;
                case 5:
                    s.phase = 7;
                    break;
                case 6:
                    s.phase = 26;
                    break;
                case 7:
                    s.backupStatus = 2;
                    s.phase = (owner.controls->nativeState().held & 1) ? 8 : 10;
                    break;
                case 8:
                    s.backupStatus = 5;
                    s.phase = 9;
                    break;
                case 9:
                    // Keep the release gate. A destructive backup reset has
                    // no native owner. Never signal that a reset was saved.
                    if (owner.controls->nativeState().held & 1) {
                        s.backupResetUnavailable = true;
                        break;
                    }
                    s.backupStatus = 7;
                    s.phase = 12;
                    break;
                case 10:
                    s.backupStatus = 1;
                    s.phase = 12;
                    break;
                case 12:
                    s.gameDataStatus = 2;
                    if (!owner.request(s)) { lock.lock(); continue; }
                    s.charts = owner.charts;
                    s.phase = 13;
                    break;
                case 13:
                    s.gameDataStatus = 1;
                    s.phase = 15;
                    break;
                case 15:
                    if (s.factoryMarker) {
                        s.cardStatus = 4;
                        s.phase = 18;
                    } else {
                        s.cardStatus = 2;
                        s.cardPanel = owner.controls->nativeState().cardInputBound;
                        s.phase = s.cardPanel ? 16 : 17;
                    }
                    break;
                case 16:
                    s.cardStatus = 1;
                    s.phase = 18;
                    break;
                case 17:
                    s.cardStatus = s.cardDetail = 3;
                    s.phase = 26;
                    break;
                case 18:
                    if (s.factoryMarker) {
                        s.lampStatus = 4;
                        s.phase = 22;
                    } else {
                        s.lampStatus = 2;
                        s.lampPreview = owner.controls->nativeState().lampPreviewBound;
                        s.phase = s.lampPreview ? 19 : 21;
                    }
                    break;
                case 19:
                    s.phase = owner.controls->nativeState().lampPreviewBound ? 20 : 21;
                    break;
                case 20:
                    s.lampStatus = 1;
                    s.phase = 22;
                    break;
                case 21:
                    s.lampStatus = s.lampDetail = 3;
                    s.phase = 26;
                    break;
                case 22:
                    s.networkStatus = 2;
                    if (!owner.request(s)) { lock.lock(); continue; }
                    s.networkCode = owner.network.code;
                    s.networkDetail = owner.network.detail;
                    s.networkState = owner.network.state;
                    if (owner.network.ready) {
                        s.networkStatus = 1;
                        s.phase = 23;
                    } else {
                        s.networkStatus = 3;
                        s.phase = s.factoryMarker || s.networkState == 6 ? 25 : 26;
                    }
                    break;
                case 23:
                    // No locker request is present on the unregistered path.
                    s.phase = 25;
                    break;
                case 3:
                    s.status = s.detail = 3;
                    s.phase = 26;
                    break;
                case 25:
                case 26:
                    s.workerError = s.phase == 26;
                    s.running = false;
                    lock.lock();
                    owner.info = s;
                    return 0; // task completed, not a successful device check
                default:
                    throw Error("Unexpected device task phase");
                }
                ++s.delays;
                lock.lock();
                owner.info = s;
                owner.wake.wait_for(lock, std::chrono::milliseconds(16),
                                    [&] { return owner.closing; });
            }
        } catch (...) {
            if (!lock.owns_lock())
                lock.lock();
            s.failed = true;
        }
        s.running = false;
        owner.info = s;
        return -1;
    }
    void finish(uint32_t task, bool cancel) {
        // XCd229cc000111(task, nullptr) joins. Its second argument is an
        // optional result pointer, NOT a timeout or a polling interval.
        const auto rc = tasks.wait(task);
        const auto released = tasks.destroy(task);
        std::lock_guard<std::mutex> lock(gate);
        info.task = 0;
        info.joined = released == 0;
        if (!cancel && (rc || released))
            info.failed = true;
    }
    void stop() noexcept {
        std::lock_guard<std::mutex> lifetime(lifecycle);
        uint32_t task;
        {
            std::lock_guard<std::mutex> lock(gate);
            closing = true;
            task = info.task;
        }
        wake.notify_all();
        if (task)
            finish(task, true);
    }
};
OriginalDeviceBoot::OriginalDeviceBoot(AvsNativeFilesystem &files, AvsTasks &tasks, OpenPort open,
                                       std::shared_ptr<CabinetControls> controls, ReadSecuritySlots readSlots,
                                       Services services)
    : impl_(std::make_unique<Impl>(files, tasks)) {
    impl_->board.provider = std::move(open);
    impl_->services = std::move(services);
    if (!impl_->board.provider && controls && controls->nativeState().enabled) {
        impl_->info.nativeInput = true;
        impl_->controls = std::move(controls);
        impl_->readSecuritySlots = readSlots;
    }
}
OriginalDeviceBoot::~OriginalDeviceBoot() {
    stop();
}
bool OriginalDeviceBoot::start() {
    auto &s = *impl_;
    std::lock_guard<std::mutex> lifetime(s.lifecycle);
    std::lock_guard<std::mutex> lock(s.gate);
    if (s.entered || s.closing)
        throw Error("Device boot already entered or stopped");
    s.entered = true;
    s.info.running = true;
    const auto rc = s.tasks.create(Impl::worker, reinterpret_cast<uintptr_t>(&s), 4096, 3);
    s.info.admission = rc;
    if (rc <= 0) {
        s.info.running = false;
        return false;
    }
    s.info.task = uint32_t(rc);
    return true;
}
OriginalDeviceBoot::State OriginalDeviceBoot::state() const {
    std::lock_guard<std::mutex> lock(impl_->gate);
    return impl_->info;
}
OriginalDeviceBoot::State OriginalDeviceBoot::collect() {
    std::lock_guard<std::mutex> lifetime(impl_->lifecycle);
    impl_->serve();
    const auto snapshot = state();
    if (!snapshot.task || snapshot.running)
        return snapshot;
    impl_->finish(snapshot.task, false);
    return state();
}
void OriginalDeviceBoot::stop() noexcept {
    impl_->stop();
}
} // namespace rb
