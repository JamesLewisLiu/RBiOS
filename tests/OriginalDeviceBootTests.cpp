#include "rb/Assets.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsNativeFilesystem.hpp"
#include "rb/AvsTasks.hpp"
#include "rb/AvsThreadLocal.hpp"
#include "rb/OriginalDeviceBoot.hpp"
#include "rb/OriginalCabinetInput.hpp"
#include "rb/MbrSecurityPlug.hpp"
#include <chrono>
#include <fstream>
#include <future>
#include <iostream>
#include <thread>

namespace {
using namespace rb;
using namespace std::chrono_literals;
namespace fs = std::filesystem;
using Device = OriginalDeviceBoot;
void check(bool value, int line) {
    if (!value)
        throw Error("Device check failed at line " + std::to_string(line));
}
#define CHECK(v) check(bool(v), __LINE__)
struct Root {
    fs::path path, media, file;
    explicit Root(fs::path dir)
        : path(std::move(dir)), media(path / "dev/vfs/drive_g"), file(media / "rbfact00.txt") {
        CHECK(fs::create_directory(path));
    }
    ~Root() {
        std::error_code ec;
        for (const auto &p : {file, media, path / "dev/vfs", path / "dev", path})
            fs::remove(p, ec);
    }
};
struct Owner {
    AvsDescriptors descriptors{96};
    AvsMutexes mutexes{descriptors, 20};
    Owner() {
        auto id = reinterpret_cast<uintptr_t>(this);
        AvsThreadLocal::bind(id);
        mutexes.registerCurrentThread(id);
    }
    ~Owner() {
        mutexes.unregisterCurrentThread();
        AvsThreadLocal::unbind(reinterpret_cast<uintptr_t>(this));
    }
};
template <class F> void reject(F fn) {
    try {
        fn();
    } catch (const Error &) {
        return;
    }
    CHECK(false);
}
void run(Root &root, bool inspect) {
    Owner owner;
    auto image = importAvsBootConfig();
    std::copy_n("posix=0", 8, image.begin() + 412);
    image[686] = image[1217] = 0;
    AvsArena arena(0x300000);
    AvsFilesystemResources resources(owner.descriptors, owner.mutexes, image, arena);
    AvsBlockHeap heap(owner.descriptors, owner.mutexes, arena.tail(),
                      AvsBlockHeap::Kind::privateHeap);
    AvsAlarms alarms(owner.descriptors, 2, 2);
    AvsThreadBootstrapPlan plan;
    plan.threadCount = plan.initialCount = 1;
    plan.minimumStack = 4096;
    plan.maximumStack = 131072;
    plan.workerStack = 65536;
    plan.affinityMask = 3;
    AvsNativeWorkerPool workers(plan, owner.mutexes);
    AvsTasks tasks(owner.descriptors, workers, plan);
    AvsNativeFilesystem files(resources, owner.descriptors, owner.mutexes, alarms, heap, root.path);
    CHECK(runAvsFilesystemBoot(image, files) == 0 && files.registry().mountedCount() == 1);
    const auto baseline = heap.usage().usedBytes;
    for (unsigned mode = 0; mode < 5; ++mode) {
        if (mode == 1)
            CHECK(fs::create_directories(root.media));
        if (mode >= 2) {
            std::ofstream f(root.file, std::ios::binary | std::ios::trunc);
            if (mode == 2)
                f << "test marker";
            if (mode == 4) {
                f.seekp(0x100000);
                f.put('!');
            }
            CHECK(f.good());
        }
        const auto before = mode >= 2 ? readFile(root.file.string()) : Bytes{};
        std::vector<Device::Port> opened;
        Device::OpenPort unavailable;
        if (mode == 1)
            unavailable = [&](Device::Port port) {
                opened.push_back(port);
                return std::unique_ptr<Device::Endpoint>{};
            };
        Device device(files, tasks, std::move(unavailable));
        const auto start = std::chrono::steady_clock::now();
        CHECK(device.start());
        reject([&] { device.start(); });
        auto state = device.collect();
        while (state.running && std::chrono::steady_clock::now() - start < 3s) {
            std::this_thread::sleep_for(1ms);
            state = device.collect();
        }
        CHECK(!state.running && state.joined && state.admission > 0 && !state.task);
        CHECK(state.factoryChecked && (state.factoryMount > 0) == (mode != 0));
        CHECK(state.factoryMarker == (mode == 2 || mode == 3));
        CHECK(state.failed == (mode == 4));
        CHECK(state.portProvider == (mode == 1));
        if (mode == 1)
            CHECK(
                (opened == std::vector<Device::Port>{Device::Port::interrupt, Device::Port::bulk}));
        if (mode != 4) {
            CHECK(state.factoryUnmounted == (mode != 0));
            CHECK(state.timeout == 600 && state.openAttempts == 2 && state.deviceResult == -1);
            CHECK(state.phase == 26 && state.workerError && state.status == 3 && state.detail == 3);
            CHECK(state.delays == 3 && std::chrono::steady_clock::now() - start >= 48ms);
            if (inspect)
                std::cout << mode << ' ' << state.factoryMarker << ' ' << state.factoryUnmounted
                          << ' ' << state.timeout << ' ' << state.openAttempts << ' '
                          << state.deviceResult << ' ' << state.phase << ' ' << state.status << ' '
                          << state.detail << ' ' << state.workerError << ' ' << state.delays
                          << '\n';
        }
        if (mode >= 2)
            CHECK(before == readFile(root.file.string()));
        else
            CHECK(!fs::exists(root.file));
        device.stop();
        device.stop();
        // Task result publication precedes return to the pool. This fixture
        // deliberately has only one worker and must await both events.
        workers.waitIdle(0);
        CHECK(tasks.freeCount() == 1 && heap.usage().usedBytes == baseline &&
              files.registry().mountedCount() == 1);
    }
    CHECK(fs::remove(root.file));
    for (bool attached : {false, true}) {
        auto controls = std::make_shared<CabinetControls>();
        controls->enableNativeInput();
        controls->setSurfaceActive(attached);
        controls->sample();
        Device::ReadSecuritySlots reversed = []() noexcept { return Device::SecuritySlots{0x101, 0x100}; };
        Device device(files, tasks, {}, controls, attached ? reversed : MbrSecurityPlug::update);
        CHECK(device.start());
        const auto deadline = std::chrono::steady_clock::now() + 3s;
        auto state = device.collect();
        while (state.running && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(1ms);
            state = device.collect();
        }
        CHECK(state.joined && !state.failed && state.workerError && !state.openAttempts);
        if (attached) {
            CHECK(state.status == 1 && state.securityStatus == 3 && state.securityResult == 50);
            CHECK(state.securitySlots == reversed());
        } else {
            CHECK(state.status == 3 && !state.securityStatus && !state.securityResult);
            CHECK(state.securitySlots == Device::SecuritySlots{});
        }
        workers.waitIdle(0);
    }
    // No spare task record. The admission error must not be reported as
    // a completed worker or as a hardware check.
    std::promise<int> release;
    auto pending = release.get_future();
    auto block = tasks.create(
        [](uintptr_t value) -> int32_t {
            return reinterpret_cast<std::future<int> *>(value)->get();
        },
        reinterpret_cast<uintptr_t>(&pending), 4096, 3);
    CHECK(block > 0);
    Device refused(files, tasks);
    const auto started = refused.start();
    release.set_value(7);
    CHECK(!started && refused.state().admission < 0 && !refused.state().task &&
          !refused.state().factoryChecked);
    CHECK(tasks.wait(uint32_t(block)) == 7 && tasks.destroy(uint32_t(block)) == 0);
    workers.waitIdle(0);
    for (unsigned i = 0; i < 8; ++i) {
        Device cancelled(files, tasks);
        CHECK(cancelled.start());
        if (i % 2)
            std::this_thread::sleep_for(3ms);
        cancelled.stop();
        workers.waitIdle(0);
        CHECK(!cancelled.state().task && tasks.freeCount() == 1 &&
              files.registry().mountedCount() == 1);
    }
    CHECK(heap.usage().usedBytes == baseline);
}
} // namespace
int main(int argc, char **argv) {
    try {
        const bool inspect = argc == 2 && std::string(argv[1]) == "--inspect";
        CHECK(argc == 1 || inspect);
        Root root(fs::absolute(argv[0]).parent_path() /
                  (inspect ? "device-compare" : "device-control-tests"));
        run(root, inspect);
        if (!inspect)
            std::cout << "PASS device task, unavailable P4IO, factory mount, join, cancellation "
                         "and refusal\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
