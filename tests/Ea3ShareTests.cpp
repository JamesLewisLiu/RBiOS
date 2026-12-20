#include "PropertyWire.hpp"
#include "rb/Assets.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsThreadLocal.hpp"
#include "rb/Ea3Share.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
using namespace rb;
namespace fs = std::filesystem;
using property_wire::document;
using property_wire::hex;
using property_wire::unhex;
void check(bool ok, int line) {
    if (!ok)
        throw Error("Share assertion failed at line " + std::to_string(line));
}
#define CHECK(x) check(bool(x), __LINE__)
struct Owner {
    AvsDescriptors d{128};
    AvsMutexes m{d, 16};
    Owner() {
        const auto id = reinterpret_cast<uintptr_t>(this);
        AvsThreadLocal::bind(id);
        m.registerCurrentThread(id);
    }
    ~Owner() {
        m.unregisterCurrentThread();
        AvsThreadLocal::unbind(reinterpret_cast<uintptr_t>(this));
    }
};
struct Fixture : Owner {
    uint32_t mono = 8000;
    AvsThreadBootstrapPlan plan = [] {
        auto image = importAvsBootConfig();
        image[88] = 2;
        return planAvsThreadBootstrap(image, 3);
    }();
    AvsNativeWorkerPool workers{plan, m};
    AvsTasks tasks{d, workers, plan};
    AvsResourcePool events{d, 24, 2};
    AvsArena arena{1024 * 1024};
    AvsBlockHeap heap{d, m, arena.tail(), AvsBlockHeap::Kind::privateHeap};
    AvsAlarms alarms{d, 1, plan.semaphoreLimit, [this] { return mono; }};
    AvsMountRegistry mounts;
    void clean() {
        alarms.poll();
        CHECK(!alarms.state().used && !heap.usage().usedBytes && m.available() == 15);
        CHECK(events.freeCount() == 2 && tasks.freeCount() == plan.threadCount);
    }
};
constexpr auto software = "MBR:J:A:A:2019121100";
Property node(std::string name, uint8_t type = 1, Bytes value = {}) {
    Property p;
    p.name = std::move(name);
    p.type = type;
    p.value = std::move(value);
    return p;
}
PropertyDocument source() {
    PropertyDocument doc;
    doc.root = node("share");
    doc.root.children = {node("nr_files", 5, {0, 3}), node("nr_open", 5, {0, 2}),
                         node("verbose", 52, {1}), node("use_previous_cache", 52, {0}),
                         node("log_mask", 5, {0, 255})};
    return doc;
}
void lifecycle(Fixture &r) {
    for (unsigned n = 0; n < 14; ++n) {
        uint32_t denied = 0, reads = 0;
        {
            AvsBootEnvironment env(r.heap, false);
            env.setProfileString("soft_id_code", software);
            if (n != 9)
                env.setProfileString("system_id", "fixture");
            auto doc = source();
            if (n == 10)
                doc.root.children[0].value = {0, 0};
            if (n == 11)
                doc.root.children[1].value = {0, 0};
            if (n == 12)
                doc.root.children.push_back(node("pool_dir", 11, Bytes(29, 'x')));
            if (n == 13)
                doc.root.children[1].type = 4;
            Ea3Share::Input input{env,
                                  nullptr,
                                  "/fixture",
                                  false,
                                  [&](std::string_view path) {
                                      CHECK(path == "/fixture");
                                      ++reads;
                                      return doc;
                                  },
                                  [&](unsigned i) -> uint64_t {
                                      CHECK(i == 2 || i == 3);
                                      return i == 2 ? r.mono : 2000003u;
                                  },
                                  [&](uint32_t amount) { denied += amount; }};
            bool rejected = false;
            const auto reserved = n == 8 ? r.alarms.create([](uint64_t) { return false; }) : 0;
            if (n == 8)
                CHECK(reserved > 0 && r.alarms.set(reserved, 60000) == 0);
            try {
                Ea3Share share(r.d, r.m, r.events, r.tasks, r.alarms, r.heap, r.mounts, input,
                               [&](auto part) {
                                   if (n == 1 + unsigned(part))
                                       throw Error("cancelled");
                               });
                if (n)
                    throw std::logic_error("unexpected cache admission");
                auto state = share.state();
                CHECK(state.now == 131078 && state.clockOffset == 2000u - 131078u &&
                      state.finalizers == 6);
                CHECK(state.entered && !state.failed && state.task && state.alarm && state.mutex);
                CHECK(denied == 3 && reads == 2 && share.config().loaded &&
                      share.config().word(178) == 3);
                CHECK(share.files().opened && !share.files().files);
                CHECK(r.events.freeCount() == 1 && r.m.available() == 12);
                CHECK(r.alarms.state().records[0].period == 100);
                r.mono += 1100;
                CHECK(r.alarms.poll() == 1 && share.state().now == 131079);
                for (unsigned pass = 1; pass <= 5; ++pass)
                    CHECK(share.wakeCommands() && share.waitForPass(pass, 5000));
            } catch (const std::invalid_argument &) {
                CHECK(n == 10 || n == 11);
                rejected = true;
            } catch (const Error &error) {
                if (!n)
                    throw;
                if (n <= 7)
                    CHECK(std::string(error.what()) == "cancelled");
                rejected = true;
            }
            CHECK(rejected == (n != 0));
            if (!n)
                CHECK(denied == 5);
            if (n == 8)
                CHECK(r.alarms.destroy(reserved) == 0);
        }
        r.clean();
    }
}
void config(Fixture &r) {
    auto doc = source();
    auto item = node("MBRJAA");
    item.children = {node("nr_files", 3, {77}), node("fast_start", 52, {1}),
                     node("pool_dir", 11, {'/', 'x', 0})};
    auto part = node("part");
    part.children.push_back(item);
    doc.root.children.push_back(part);
    auto debug = node("fscache");
    debug.children = {node("enable_server", 52, {0}), node("port", 5, {0, 55})};
    const auto load = [&](std::string_view) { return doc; };
    auto cfg = Ea3ShareConfig::load(r.heap, load, "", software, &debug, false);
    CHECK(cfg.loaded && cfg.overlay && !cfg.badDebug && cfg.word(8) == 3 && cfg.word(98) == 55);
    CHECK(!cfg.image[202] && cfg.directory() == "/x" && cfg.image[85] && cfg.image[213]);
    CHECK(cfg.dword(192) == 102400);
    CHECK(Ea3ShareSchedule::initial(cfg, "fixture", 131078, {}).nextAccess == 0);
    debug.children.push_back(node("proxy_port", 3, {1}));
    cfg = Ea3ShareConfig::load(r.heap, load, "", software, &debug, false);
    CHECK(cfg.badDebug && cfg.image[202] && cfg.word(98) == 5854);
    cfg = Ea3ShareConfig::load(r.heap, load, "", software, &debug, true);
    CHECK(!cfg.badDebug && !cfg.image[82] && !cfg.word(204) && cfg.dword(192) == 46875);
    doc.root.children.clear();
    cfg = Ea3ShareConfig::load(r.heap, load, "", software, nullptr, false);
    CHECK(!cfg.loaded && cfg.workspace == 688 && cfg.word(8) == 10);
    r.clean();
}
struct Directory {
    fs::path path;
    const std::string name = "abcdef0123456789ABCDEF0123456789";
    explicit Directory(const fs::path &base) : path(base / "ea3-share-fixture") {
        CHECK(fs::create_directory(path));
    }
    void write(const std::string &key, const Bytes &bytes) {
        std::ofstream stream(path / key, std::ios::binary | std::ios::trunc);
        stream.write(reinterpret_cast<const char *>(bytes.data()), std::streamsize(bytes.size()));
        CHECK(stream.good());
    }
    ~Directory() {
        std::error_code ec;
        fs::remove(path / name, ec);
        fs::remove(path / "unrecognized", ec);
        fs::remove(path, ec);
    }
};
Ea3ShareConfig defaults(Fixture &r) {
    return Ea3ShareConfig::load(
        r.heap, [](std::string_view) -> std::optional<PropertyDocument> { return {}; }, "",
        software, nullptr, false);
}
void files(Fixture &r, Directory &dir) {
    auto cfg = defaults(r);
    auto scan = [&] { return Ea3ShareFiles::scan(r.mounts, r.heap, cfg); };
    CHECK(scan().opened && !scan().files);
    dir.write(dir.name, {1, 2});
    dir.write("unrecognized", {5});
    auto result = scan();
    CHECK(result.opened && result.refusedRemovals == 2 && !result.files);
    CHECK(fs::file_size(dir.path / dir.name) == 2 && fs::file_size(dir.path / "unrecognized") == 1);
    // Synthetic complete entry with 1,025 ASCII ones, then a short and a damaged copy.
    auto data = unhex("8adf327ad9d6262900000401000000010000000000000000"
                      "0000000000000000cff33b78ebc9b7fc896610b27433ecb3");
    data.resize(48 + 1025, '1');
    cfg.image[83] = 1;
    dir.write(dir.name, data);
    result = scan();
    CHECK(result.files == 1 && result.checked == 1 && result.bytes == 1025 &&
          result.refusedRemovals == 1);
    {
        AvsArena small(2048);
        AvsBlockHeap heap(r.d, r.m, small.tail(), AvsBlockHeap::Kind::privateHeap);
        result = Ea3ShareFiles::scan(r.mounts, heap, cfg);
        CHECK(result.files == 1 && result.checked == 1 && result.bytes == 1025 &&
              !heap.usage().usedBytes);
    }
    data.back() = '2';
    dir.write(dir.name, data);
    CHECK(scan().refusedRemovals == 2 && readFile((dir.path / dir.name).string()) == data);
    data.pop_back();
    dir.write(dir.name, data);
    result = scan();
    CHECK(result.partial == 1 && !result.checked && result.bytes == 1024);
    r.clean();
}
void batch(Fixture &r, Directory &dir) {
    std::string op;
    while (std::cin >> op) {
        if (op == "C") {
            int line, product, debugPresent, sourcePresent;
            uint64_t wall;
            uint32_t now;
            std::string system;
            CHECK(std::cin >> product >> line >> now >> wall >> system >> sourcePresent >>
                  debugPresent);
            std::optional<PropertyDocument> tree, debug;
            if (sourcePresent)
                tree = document(true);
            if (debugPresent)
                debug = document(true);
            try {
                const auto cfg = Ea3ShareConfig::load(
                    r.heap, [&](std::string_view) { return tree; }, "", software,
                    debug ? &debug->root : nullptr, product,
                    line < 0 ? std::nullopt : std::optional<uint8_t>(uint8_t(line)));
                const auto timing =
                    Ea3ShareSchedule::initial(cfg, system, now, [&](unsigned index) {
                        CHECK(index == 3);
                        return wall;
                    });
                std::cout << hex({reinterpret_cast<const char *>(cfg.image.data()),
                                  cfg.image.size()})
                          << ' ' << timing.coefficient << ' ' << timing.nextAccess << ' '
                          << cfg.workspace << ' ' << cfg.loaded << '\n';
            } catch (const Error &) {
                std::cout << "rejected\n";
            }
        } else if (op == "F") {
            unsigned full;
            std::string bytes;
            CHECK(std::cin >> full >> bytes);
            dir.write(dir.name, unhex(bytes));
            auto cfg = defaults(r);
            cfg.image[83] = uint8_t(full);
            const auto result = Ea3ShareFiles::scan(r.mounts, r.heap, cfg);
            CHECK(result.opened && fs::exists(dir.path / dir.name));
            std::cout << result.files << ' ' << result.bytes << ' ' << result.checked << ' '
                      << result.partial << ' ' << result.refusedRemovals << '\n';
        } else
            throw Error("Unknown share fixture");
        r.clean();
    }
}
} // namespace
int main(int argc, char **argv) {
    try {
        Fixture fixture;
        Directory dir(fs::absolute(argv[0]).parent_path());
        fixture.mounts.registerReadOnlyDefaultFilesystem();
        CHECK(fixture.mounts.mount({"/dev/raw/fscache", dir.path.string(), "fs", "posix=0"}) > 0);
        if (argc == 2 && std::string(argv[1]) == "--batch") {
            batch(fixture, dir);
            return 0;
        }
        lifecycle(fixture);
        config(fixture);
        files(fixture, dir);
        std::cout
            << "PASS EA3 share map, two pools, alarm, cache file policy, idle task and rollback\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
