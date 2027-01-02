#include "ResidentFixture.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsNativeFilesystem.hpp"
#include "rb/AvsThreadLocal.hpp"
#include "rb/Binary.hpp"
#include "rb/OriginalBm2d.hpp"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <iostream>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
namespace {
using namespace rb;
using BM = OriginalBm2d;
void check(bool ok, int n) {
    if (!ok)
        throw std::logic_error("BM2D assertion at " + std::to_string(n));
}
#define CHECK(x) check(bool(x), __LINE__)
template <class F> void rejects(F fn) {
    try {
        fn();
    } catch (const std::exception &) {
        return;
    }
    CHECK(false);
}
struct Rig {
    AvsDescriptors d{32};
    AvsMutexes m;
    explicit Rig(uint32_t capacity = 8) : m(d, capacity) {
        auto id = reinterpret_cast<uintptr_t>(this);
        AvsThreadLocal::bind(id);
        m.registerCurrentThread(id);
    }
    ~Rig() {
        m.unregisterCurrentThread();
        AvsThreadLocal::unbind(reinterpret_cast<uintptr_t>(this));
    }
};
struct Device final : Bm2dDevice {
    uint32_t installed = 0, closed = 0, effects = 7;
    bool writes = true;
    std::array<uint32_t, 2> viewport{768, 1360};
    std::array<uint32_t, 2> bmViewport() const override {
        return viewport;
    }
    uint32_t bmInstallEffects() override {
        ++installed;
        return effects;
    }
    bool bmColorWrite() const override {
        CHECK(installed == 1);
        return writes;
    }
    bool bmUploadSheet(uint32_t, uint32_t, uint32_t, const uint8_t *) override { return false; }
    bool bmUpdateSheet(uint32_t, uint32_t, uint32_t, const uint8_t *) override { return false; }
    void bmReleaseSheet(uint32_t) noexcept override {}
    void bmReleaseEffects() noexcept override {
        ++closed;
    }
};
void emit(uint32_t n) {
    std::cout.write(reinterpret_cast<const char *>(&n), 4);
}
void image(const uint8_t *p, uint32_t bytes) {
    emit(bytes);
    std::cout.write(reinterpret_cast<const char *>(p), bytes);
}
void snapshot(const BM &bm) {
    const auto &s = bm.state();
    for (auto n :
         {s.width, s.height, s.effects, s.streams, s.policy, s.attributes, s.utilityAttributes,
          s.packageId, s.renderCapacity, s.secondaryCapacity, s.resources, s.slots, s.sprites,
          s.layers, s.names, s.drawBuffers, uint32_t(s.colorWrite)})
        emit(n);
    for (auto n : s.counters)
        emit(n);
    for (bool util : {false, true}) {
        const auto &h = bm.heap(util);
        const auto v = h.stats();
        image(h.base(), 60 + 8 * (util ? 1929 : 1537));
        image(h.base() + v.payload, util ? 1928 * 64u : 1536 * 32u);
    }
    for (unsigned k = 0; k <= unsigned(BM::Image::work); ++k) {
        auto v = bm.inspect(BM::Image(k));
        image(v.data, uint32_t(v.bytes));
    }
}
void run(bool writes, bool dump) {
    Rig rig;
    const auto available = rig.m.available();
    Device gpu;
    gpu.writes = writes;
    BM bm;
    std::string log;
    unsigned part = 0;
    bm.start(
        rig.d, rig.m, gpu, [&](std::string_view s) { log += s; },
        [&](auto p) { CHECK(unsigned(p) == part++); });
    const auto state = bm.state();
    CHECK(state.initialized && state.reset && state.colorWrite == writes);
    CHECK(state.width == 768 && state.height == 1360 && state.effects == 7 && gpu.installed == 1);
    CHECK(state.policy == 1 && state.attributes == 24 && state.utilityAttributes == 24);
    CHECK(state.packageId == 0x30000000 && state.renderCapacity == 4096 &&
          state.secondaryCapacity == 9);
    CHECK(state.resources == 256 && state.slots == 101 && state.sprites == 8192 &&
          state.layers == 2048);
    CHECK(state.names == 2048 && state.drawBuffers == 2 && state.counters[1] >= 1442 &&
          state.counters[4] == 3);
    CHECK(log == "afp-sys: AFP ver2.10.5t11\n" && part == unsigned(BM::Part::drawBuffers) + 1);
    CHECK(state.allocatorMutex != state.resourceMutex && rig.d.lookup(state.allocatorMutex) &&
          rig.d.lookup(state.resourceMutex));
    CHECK(available == rig.m.available() + 2);
    CHECK(state.afp.capacity == 16777152 && state.afp.used == 49152 &&
          state.afp.allocations == 257);
    CHECK(state.utility.capacity == 67108800 && state.utility.used == 98816 &&
          state.utility.allocations == 8 && state.utility.releases == 1);
    CHECK(state.streams == 2048 && state.utility.freeRuns == 2 &&
          state.utility.largest == 66985408);
    for (unsigned i = 0; i < state.streams; ++i) {
        const auto *v = bm.stream(i);
        CHECK(v == bm.heap(false).base() + state.afp.payload + 8192 + 20 * i);
        CHECK(std::all_of(v, v + 20, [](auto b) { return !b; }));
    }
    rejects([&] { bm.stream(2048); });
    rejects([&] { bm.start(rig.d, rig.m, gpu, {}); });
    if (dump)
        snapshot(bm);
    bm.stop();
    bm.stop();
    CHECK(gpu.closed == 1 && available == rig.m.available() && !bm.state().initialized);
    CHECK(!rig.d.lookup(state.allocatorMutex) && !rig.d.lookup(state.resourceMutex));
    rejects([&] { bm.stream(0); });
}
void smallPackageTests() {
    namespace fs = std::filesystem;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto root = fs::temp_directory_path() / ("rb-bm2d-" + std::to_string(stamp));
    CHECK(fs::create_directory(root));
    struct Cleanup {
        fs::path root;
        ~Cleanup() {
            std::error_code ec;
            fs::remove_all(root, ec);
        }
    } cleanup{root};
    test::ResidentFixture::install(root);
    const auto dir = root / "data/graphics_rb6";
    for (char prefix : std::string("kltmz"))
        for (auto suffix : {"00s", "01s", "90s"})
            CHECK(fs::copy_file(dir / "tail.ifs", dir / (std::string("mj_") + prefix + suffix + ".ifs")));
    CHECK(fs::remove(dir / "mj_l00s.ifs"));

    Rig rig(24);
    auto image = importAvsBootConfig();
    std::copy_n("posix=0", 8, image.begin() + 412);
    image[686] = image[1217] = 0;
    AvsArena arena(0x300000);
    AvsFilesystemResources resources(rig.d, rig.m, image, arena);
    AvsBlockHeap heap(rig.d, rig.m, arena.tail(), AvsBlockHeap::Kind::privateHeap);
    AvsAlarms alarms(rig.d, 2, 2);
    AvsNativeFilesystem files(resources, rig.d, rig.m, alarms, heap, root);
    CHECK(runAvsFilesystemBoot(image, files) == 0);
    Device gpu;
    BM bm;
    bm.start(rig.d, rig.m, gpu, {});
    rejects([&] { bm.loadSmallJackets(files); });
    rejects([&] { bm.loadSmallPortraits(files); });
    CHECK(bm.state().smallJacketPackages == 3 && !bm.state().smallPortraitPackages);
    CHECK(files.registry().mountedCount() == 1);

    // The menu must resume at bank three even if the first bank is no longer on disk.
    CHECK(fs::remove(dir / "mj_k00s.ifs"));
    CHECK(fs::copy_file(dir / "tail.ifs", dir / "mj_l00s.ifs"));
    CHECK(fs::copy_file(dir / "tail.ifs", dir / "characard_s_00.ifs"));
    OriginalGameTables tables;
    OriginalProcesses::PostCaution menu{};
    bm.bindPostCautionGraphics(menu, tables, files);
    menu.loadSmallJackets();
    bm.loadSmallPortraits(files);
    menu.release(25);
    CHECK(fs::remove(dir / "characard_s_00.ifs"));
    bm.loadSmallJackets(files);
    bm.loadSmallPortraits(files);
    CHECK(bm.state().smallJacketPackages == 15 && bm.state().smallPortraitPackages == 1);
    CHECK(files.registry().mountedCount() == 1);
    bm.stop();
    CHECK(!bm.state().smallJacketPackages && !bm.state().smallPortraitPackages);
}
void heapTests() {
    for (auto mode : {AfpHeap::Fill::afp, AfpHeap::Fill::utilities}) {
        AfpHeap h(0x1000, mode);
        const auto first = h.stats();
        CHECK(first.blockSize == 32 && first.available == first.capacity && !first.used);
        auto a = h.allocate(0), b = h.allocate(33), c = h.allocate(128);
        CHECK(a == first.payload && b == a + 32 && c == b + 64 && h.view(b).size == 33);
        CHECK(h.view(a).data[0] == (mode == AfpHeap::Fill::afp ? 255 : 0));
        h.release(b);
        rejects([&] { h.release(b); });
        rejects([&] { h.view(b); });
        CHECK(h.stats().freeRuns == 2 && h.allocate(64) == b);
        h.release(a);
        h.release(c);
        h.release(b);
        CHECK(h.stats().freeRuns == 1 && h.stats().available == first.capacity);
        auto full = h.allocate(first.capacity);
        rejects([&] { h.allocate(1); });
        CHECK(!h.stats().freeRuns);
        h.release(full);
        rejects([&] { h.allocate(UINT32_MAX); });
    }
    rejects([] { AfpHeap tiny(32, AfpHeap::Fill::afp); });
}
void failureTests() {
    {
        Rig r;
        Bm2dMemory m(r.d, r.m);
        auto a = m.allocate(0);
        auto b = m.allocate(73);
        const auto counters = m.counters();
        CHECK(a && b && counters[1] >= 74 && counters[4] == 2 && !counters[5]);
        b.reset();
        a.reset();
        CHECK(!m.counters()[1] && m.counters()[5] == 2);
    }
    for (unsigned i = 0; i <= unsigned(BM::Part::drawBuffers) + 2; ++i) {
        Rig r;
        const auto free = r.m.available();
        Device device;
        BM bm;
        if (i == unsigned(BM::Part::drawBuffers) + 1)
            device.viewport = {0, 0};
        if (i == unsigned(BM::Part::drawBuffers) + 2)
            device.effects = 6;
        rejects([&] {
            bm.start(r.d, r.m, device, {}, [&](auto phase) {
                if (unsigned(phase) == i)
                    throw Error("cancelled");
            });
        });
        CHECK(!bm.state().reset && !bm.state().allocatorMutex && !bm.state().resourceMutex);
        CHECK(r.m.available() == free && device.closed == device.installed);
    }
    Rig r(1);
    Device device;
    BM bm;
    rejects([&] { bm.start(r.d, r.m, device, {}); });
    CHECK(!bm.state().initialized && device.closed == 1 && r.m.available() == 1);
}
} // namespace
int main(int argc, char **argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--snapshot") {
#ifdef _WIN32
            _setmode(_fileno(stdout), _O_BINARY);
#endif
            run(false, true);
            run(true, true);
            return 0;
        }
        heapTests();
        run(true, false);
        run(false, false);
        smallPackageTests();
        failureTests();
        std::cout << "PASS BM2D/AFP heap extents, render parameters, stream and layer owners, "
                     "cancellation and cleanup\n";
    } catch (const std::exception &err) {
        std::cerr << err.what() << '\n';
        return 1;
    }
}
