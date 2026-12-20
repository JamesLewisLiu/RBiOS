#include "rb/AvsConfigImport.hpp"
#include "rb/AvsThreadLocal.hpp"
#include "rb/CabinetConfigStore.hpp"
#include "rb/Ea3Bookkeeping.hpp"
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <thread>

using namespace rb;
namespace fs = std::filesystem;
namespace {
using Data = Ea3BookkeepingData;
using Cmd = Data::Command;
using Service = Ea3Bookkeeping;
using Banks = std::array<std::optional<Bytes>, 3>;
using Writes = std::vector<std::pair<unsigned, Bytes>>;
void check(bool pass, int line) {
    if (!pass)
        throw std::runtime_error("EA3 bookkeeping assertion failed at line " +
                                 std::to_string(line));
}
#define CHECK(x) check(bool(x), __LINE__)
struct Owner {
    AvsDescriptors descriptors{128};
    AvsMutexes mutexes{descriptors, 24};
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
struct Fixture : Owner {
    AvsBootConfigImage image = [] {
        auto cfg = importAvsBootConfig();
        cfg[88] = 2;
        return cfg;
    }();
    AvsThreadBootstrapPlan plan = planAvsThreadBootstrap(image, 3);
    AvsNativeWorkerPool workers{plan, mutexes};
    AvsTasks tasks{descriptors, workers, plan};
    AvsResourcePool events{descriptors, 24, 3};
    AvsArena arena{0x10000};
    AvsBlockHeap heap{descriptors, mutexes, arena.tail(), AvsBlockHeap::Kind::privateHeap};
    std::atomic<uint64_t> now{1700000000000ull};
    Service open(Service::IO io) {
        return Service(
            descriptors, mutexes, events, heap, tasks, [this] { return now.load(); },
            std::move(io));
    }
    void clean() {
        CHECK(mutexes.available() == 23 && !events.statistics().active &&
              tasks.freeCount() == plan.threadCount);
        CHECK(!heap.usage().usedBytes && heap.usage().allocations == heap.usage().releases);
    }
};
Bytes unhex(const std::string &raw) {
    CHECK(raw.size() % 2 == 0);
    Bytes bytes;
    for (size_t i = 0; i < raw.size(); i += 2)
        bytes.push_back(uint8_t(std::stoul(raw.substr(i, 2), nullptr, 16)));
    return bytes;
}
void dataTests() {
    Data records;
    constexpr uint64_t now = 1700000000000ull;
    CHECK(records.document(0).encode().size() == 792 && records.document(2).encode().size() == 232);
    CHECK(!records.command(Cmd::enable, 1, 0, now).signals);
    records.command(Cmd::calendar, 1, 0, now);
    CHECK(records.command(Cmd::enable, 1, 0, now).signals == 3);
    CHECK(records.command(Cmd::add, 0, 7, now).signals == 1);
    CHECK(records.command(Cmd::add, 0, 5, now).signals == 1);
    CHECK(records.command(Cmd::series, 0, 0, now).words.at(0) == 12);
    CHECK(records.command(Cmd::series, 1, 0, now).words.at(0) == UINT32_MAX);
    CHECK(records.command(Cmd::summary, 0, 0, now).words == std::vector<uint32_t>({12, 12}));
    CHECK(records.command(Cmd::series, 0, 1, now).words.size() == 53);
    CHECK(records.command(Cmd::series, 1, 2, now).words.size() == 7);
    CHECK(records.command(Cmd::series, 1, 3, now).words.size() == 24);
    for (auto d : {20u, 7u, 30u})
        CHECK(records.command(Cmd::duration, d, 0, now).signals == 4);
    CHECK(records.command(Cmd::time, 2, 0, now).value == 7 &&
          records.command(Cmd::time, 3, 0, now).value == 30);
    records.command(Cmd::setVariable, 31, 3, now);
    records.command(Cmd::setVariable, 0, 2, now);
    CHECK(records.command(Cmd::variableSum, 0x80000001u, 0, now).value == 5);
    CHECK(records.command(Cmd::time, 4, 1, now).value == 28);
    Data copy;
    for (unsigned bank = 0; bank < 3; ++bank) {
        const auto bytes = records.document(bank).encode();
        auto doc = PropertyDocument::decode(bytes);
        CHECK(copy.import(bank, doc));
        CHECK(copy.document(bank).encode() == bytes);
        doc.root.children.pop_back();
        CHECK(!copy.import(bank, doc));
        CHECK(copy.document(bank).encode() == bytes);
    }
    CHECK(copy.command(Cmd::reset, 0, 0, now).signals == 7);
    CHECK(copy.command(Cmd::enabled, 0, 0, now).value == 1);
    CHECK(copy.command(Cmd::variableSum, UINT32_MAX, 0, now).value == 0);
    copy.begin(0);
    auto tick = copy.tick(3600000, 0, true);
    CHECK(tick.waitMs == 3600000 && tick.signals == 4);
    CHECK(copy.tick(3600001, 0, true).waitMs == 3599999);
    CHECK(copy.tick(7199999, 0, true).waitMs == 1);
}
void workerTests(Fixture &r) {
    const auto empty = [](unsigned) -> std::optional<Bytes> { return std::nullopt; };
    {
        uint32_t failures = 0;
        auto s = r.open({empty, {}, [&](unsigned bank) { failures |= 1u << bank; }});
        const auto before = s.state();
        CHECK(before.entered && !before.loadedMask && !before.invalidMask);
        for (auto handle : {before.task, before.mutex, before.event})
            CHECK(r.descriptors.lookup(handle));
        CHECK(s.waitForPass(1, 3000));
        r.now += 2300;
        s.stop();
        s.stop();
        auto state = s.state();
        CHECK(!state.entered && !state.failed && !state.task && state.attempts == 3);
        CHECK(failures == 7 && state.failures == 3 && !r.descriptors.lookup(before.task));
    }
    r.clean();
    {
        auto invalid = [](unsigned i) -> std::optional<Bytes> {
            if (i == 0)
                return Bytes{1, 2};
            if (i == 1)
                return Bytes(2561);
            return Data{}.document(2).encode();
        };
        auto s =
            r.open({invalid,
                    [](unsigned, const Bytes &) -> bool { throw Error("write error fixture"); },
                    {}});
        CHECK(s.waitForPass(1, 3000));
        CHECK(s.state().invalidMask == 3 && s.state().loadedMask == 4);
        auto reply = s.command(Cmd::duration, 123);
        CHECK(reply.signals == 4 && s.waitForPass(2, 3000));
        CHECK(s.state().failures == 1);
        s.stop();
        CHECK(s.state().failures == 3);
    }
    r.clean();
    {
        auto pressure = r.heap.reservePrivate(int32_t(r.heap.geometry().payloadBytes - 2496));
        bool failed = false;
        try {
            auto s = r.open({empty, {}, {}});
        } catch (const std::runtime_error &) {
            failed = true;
        }
        CHECK(failed);
    }
    r.clean();
    {
        std::vector<uint32_t> held;
        while (auto token = r.descriptors.allocate(9, nullptr, 0))
            held.push_back(token);
        for (int i = 0; i < 2; ++i) {
            r.descriptors.release(held.back());
            held.pop_back();
        }
        bool failed = false;
        try {
            auto s = r.open({empty, {}, {}});
        } catch (const std::runtime_error &) {
            failed = true;
        }
        CHECK(failed);
        for (auto id : held)
            r.descriptors.release(id);
    }
    r.clean();
}
void isolatedWriter(Fixture &r, const fs::path &dir) {
    CHECK(fs::create_directory(dir));
    const auto root = dir / "fixture", backup = dir / "first";
    const auto path = [](unsigned i) {
        return fs::path("dev/nvram") / ("bookkeep" + std::to_string(i) + ".xml");
    };
    fs::create_directories(root / "dev/nvram");
    CabinetConfigStore store(root, backup);
    Data defaults;
    for (unsigned i = 0; i < 3; ++i)
        CHECK(store.createMissing(path(i), defaults.document(i).encode()));
    Service::IO io;
    io.read = [&](unsigned i) { return readFile((root / path(i)).string()); };
    io.write = [&](unsigned i, const Bytes &bytes) {
        try {
            store.replace(path(i), bytes);
        } catch (const std::exception &error) {
            std::cerr << "Generated bookkeeping bank " << i << ": " << error.what() << '\n';
            throw;
        }
        return true;
    };
    for (unsigned turn = 0; turn < 2; ++turn) {
        auto service = r.open(io);
        CHECK(service.waitForPass(1, 3000));
        CHECK(service.state().loadedMask == 7);
        CHECK(service.command(Cmd::time, 1).value == turn * 10);
        service.command(Cmd::duration, 10);
        CHECK(service.waitForPass(2, 3000));
        service.stop();
        CHECK(!service.state().failures && !service.state().failed);
    }
    for (unsigned i = 0; i < 3; ++i) {
        CHECK(readFile((backup / path(i)).string()) == defaults.document(i).encode());
        CHECK(fs::remove(backup / path(i)) && fs::remove(root / path(i)));
    }
    auto drop = [](const fs::path &folder) {
        // Windows may still be retiring the last removed child. Never
        // recurse or remove any unexpected file from a test directory.
        for (int i = 0; i < 6; ++i) {
            std::error_code ec;
            if (fs::remove(folder, ec)) return true;
            if (ec != std::errc::directory_not_empty) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(4 << i));
        }
        return false;
    };
    for (auto &p : {root, backup}) {
        CHECK(drop(p / "dev/nvram"));
        CHECK(drop(p / "dev"));
        CHECK(drop(p));
    }
    CHECK(drop(dir));
    r.clean();
}
void batch(Fixture &r) {
    Data model;
    Banks banks;
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream in(line);
        char op;
        in >> op;
        if (op == 'I') {
            model = Data{};
            for (unsigned i = 0; i < 3; ++i) {
                std::string bytes;
                in >> bytes;
                banks[i].reset();
                if (bytes != "-") {
                    banks[i] = unhex(bytes);
                    try {
                        model.import(i, PropertyDocument::decode(*banks[i]));
                    } catch (const Error &) {
                    }
                }
            }
            std::cout << "ok\n";
        } else if (op == 'C') {
            uint64_t now;
            unsigned code;
            uint32_t a, b;
            in >> now >> code >> a >> b;
            const auto result = model.command(Cmd(code), a, b, now);
            std::cout << result.value << ' ' << result.signals;
            for (auto word : result.words)
                std::cout << ' ' << word;
            std::cout << '\n';
        } else if (op == 'B') {
            uint64_t now;
            in >> now;
            model.begin(now);
            std::cout << "ok\n";
        } else if (op == 'T') {
            uint64_t now;
            uint32_t mask;
            bool timeout;
            in >> now >> mask >> timeout;
            const auto tick = model.tick(now, mask, timeout);
            std::cout << tick.signals << ' ' << tick.waitMs << '\n';
        } else if (op == 'V') {
            bool equal = true;
            for (unsigned i = 0; i < 3; ++i) {
                std::string raw;
                in >> raw;
                if (raw != "-")
                    equal &= model.document(i).encode() == unhex(raw);
            }
            std::cout << equal << '\n';
        } else if (op == 'W') {
            uint64_t start, elapsed;
            unsigned count;
            in >> start >> elapsed >> count;
            Writes expected, actual;
            for (unsigned i = 0; i < count; ++i) {
                unsigned id;
                std::string value;
                in >> id >> value;
                expected.emplace_back(id, unhex(value));
            }
            r.now = start;
            {
                auto service = r.open({[&](unsigned i) { return banks.at(i); },
                                       [&](unsigned i, const Bytes &bytes) {
                                           actual.emplace_back(i, bytes);
                                           return true;
                                       },
                                       {}});
                CHECK(service.waitForPass(1, 3000));
                r.now += elapsed;
                service.stop();
                CHECK(!service.state().failed && !service.state().failures);
            }
            r.clean();
            std::cout << (expected == actual) << '\n';
        } else
            throw Error("Unknown bookkeeping test mode");
    }
}
} // namespace
int main(int argc, char **argv) {
    try {
        Fixture r;
        if (argc == 2 && std::string(argv[1]) == "--batch") {
            batch(r);
            return 0;
        }
        dataTests();
        workerTests(r);
        const auto unique = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        isolatedWriter(r, fs::absolute(argv[0]).parent_path() / ("bookkeeping-test-" + unique));
        std::cout << "PASS EA3 bookkeeping records, time buckets, AVS task and isolated writer "
                     "lifecycle\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
