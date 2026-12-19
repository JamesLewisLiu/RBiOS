#include "rb/AvsPropertyPath.hpp"
#include "rb/AvsThreadLocal.hpp"
#include "rb/Ea3Bootstrap.hpp"
#include <algorithm>
#include <iostream>
#include <sstream>
#include <stdexcept>

using namespace rb;
namespace {
void check(bool value, int line) {
    if (!value)
        throw std::runtime_error("EA3 startup assertion failed at line " + std::to_string(line));
}
#define CHECK(x) check(bool(x), __LINE__)
struct Host {
    AvsDescriptors descriptors{64};
    AvsMutexes mutexes{descriptors, 8};
    AvsArena arena{0x20000};
    AvsBlockHeap heap{descriptors, mutexes, arena.tail(), AvsBlockHeap::Kind::privateHeap};
    Host() {
        auto identity = reinterpret_cast<uintptr_t>(this);
        AvsThreadLocal::bind(identity);
        mutexes.registerCurrentThread(identity);
    }
    ~Host() {
        mutexes.unregisterCurrentThread();
        AvsThreadLocal::unbind(reinterpret_cast<uintptr_t>(this));
    }
};
Property &at(Property &node, const std::string &path) {
    const size_t end = path.find('/');
    const auto key = path.substr(0, end);
    auto it = std::find_if(node.children.begin(), node.children.end(),
                           [&](const auto &p) { return p.name == key; });
    if (it == node.children.end()) {
        node.children.emplace_back().name = key;
        it = node.children.end() - 1;
    }
    return end == std::string::npos ? *it : at(*it, path.substr(end + 1));
}
void text(Property &root, const std::string &path, std::string_view value) {
    auto &p = at(root, path);
    p.type = 11;
    p.value.assign(value.begin(), value.end());
    p.value.push_back(0);
}
Property config() {
    Property root;
    root.name = "ea3";
    text(root, "id/pcbid", "0A");
    text(root, "id/hardid", "fixture");
    text(root, "soft/model", "MBR");
    text(root, "soft/dest", "J");
    text(root, "soft/spec", "A");
    text(root, "soft/rev", "A");
    text(root, "soft/ext", "2019121100");
    text(root, "network/services", "https://fixture.invalid:123/path/");
    return root;
}
template <class T> std::string hex(const T &data) {
    constexpr char symbols[] = "0123456789abcdef";
    std::string result;
    for (unsigned char c : data) {
        result += symbols[c >> 4];
        result += symbols[c & 15];
    }
    return result.empty() ? "-" : result;
}
std::string decode(const std::string &s) {
    if (s == "-")
        return {};
    std::string data;
    for (size_t i = 0; i < s.size(); i += 2)
        data += char(std::stoul(s.substr(i, 2), nullptr, 16));
    return data;
}
struct Call {
    std::string *trace;
    char id;
    static void run(void *context) noexcept {
        const auto &c = *static_cast<Call *>(context);
        c.trace->push_back(c.id);
    }
};
void batch(Host &host) {
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream in(line);
        char op;
        in >> op;
        try {
            if (op == 'M' || op == 'P') {
                bool product = false;
                std::string account;
                if (op == 'P')
                    in >> product >> account;
                Property root;
                root.name = "ea3";
                std::string path, raw;
                unsigned type;
                while (in >> path >> type >> raw) {
                    auto &p = at(root, path);
                    p.type = uint8_t(type & 63);
                    p.array = bool(type & 64);
                    auto value = decode(raw);
                    p.value.assign(value.begin(), value.end());
                }
                if (op == 'M') {
                    std::cout << hex(importEa3Fields(root)) << '\n';
                } else {
                    AvsBootEnvironment env(host.heap, product);
                    if (account != "-")
                        env.addString("profile", "account_id", decode(account));
                    env.addString("profile", "soft_id_code", "old");
                    const auto initial = host.heap.usage().usedBytes;
                    Ea3Bootstrap boot(host.heap);
                    boot.configure(root, env);
                    boot.loadDebugLists(root);
                    boot.publishProfile(env);
                    boot.prepareServiceUrl();
                    const auto &input = boot.xrpcInput();
                    std::ostringstream row;
                    row << hex(boot.image()) << ' ' << boot.productMode() << ' ' << boot.pcbEvents()
                        << ' ' << boot.finalizerCount();
                    row << ' ' << hex(input.endpoint.host) << ' ' << input.urlSlash << input.ssl
                        << input.http11 << ' ' << hex(input.tag);
                    for (auto key : {"system_id", "hardware_id", "license_id", "software_id",
                                     "account_id", "soft_id_code"}) {
                        const auto *node =
                            referAvsProperty(env.root(), std::string("/env/profile/") + key).node;
                        CHECK(node);
                        row << ' ' << hex(node->string());
                    }
                    for (size_t i = 0; i < 3; ++i) {
                        row << ' ' << boot.filterCount(i);
                        for (size_t j = 0; j < boot.filterCount(i); ++j)
                            row << ' ' << hex(boot.filter(i, j));
                    }
                    boot.shutdown();
                    CHECK(host.heap.usage().usedBytes == initial);
                    std::cout << row.str() << '\n';
                }
            } else if (op == 'V') {
                auto root = config();
                std::string token;
                for (auto key :
                     {"soft/model", "soft/dest", "soft/spec", "soft/rev", "soft/ext", "id/pcbid"}) {
                    in >> token;
                    text(root, key, decode(token));
                }
                AvsBootEnvironment env(host.heap, false);
                env.addString("profile", "account_id", "fixture");
                auto image = importEa3Fields(root);
                validateEa3Config(image, root, env);
                std::cout << "1\n";
            } else if (op == 'U') {
                std::string raw;
                in >> raw;
                const auto url = parseEa3ServiceUrl(decode(raw));
                std::cout << hex(url.protocol) << ' ' << hex(url.host) << ' ' << url.port << ' '
                          << hex(url.path) << '\n';
            } else if (op == 'F') {
                unsigned pad, bytes, capacity, add, seal, fix;
                in >> pad >> bytes >> capacity >> add >> seal >> fix;
                alignas(4) std::array<uint8_t, 320> arena{};
                CHECK(pad + bytes <= arena.size() && add <= 40);
                std::string trace;
                trace.reserve(40);
                Call calls[40];
                AvsFinalizer f({arena.data() + pad, bytes}, capacity);
                for (unsigned i = 0; i < add; ++i) {
                    calls[i] = {&trace, char('A' + i)};
                    f.push(Call::run, &calls[i]);
                }
                if (seal)
                    f.seal();
                if (fix)
                    f.fix(host.heap);
                const auto size = f.size();
                const auto state = f.state();
                const auto used = host.heap.usage().usedBytes;
                f.unwind();
                f.unwind();
                std::cout << size << ' ' << uint32_t(state) << ' ' << used << ' ' << hex(trace)
                          << '\n';
            } else
                throw std::logic_error("Unknown command");
        } catch (const Error &) {
            std::cout << "ERROR\n";
        } catch (const std::invalid_argument &) {
            std::cout << "ERROR\n";
        }
        CHECK(host.heap.usage().usedBytes == 0);
    }
}
void finalizers(Host &host) {
    alignas(4) std::array<uint8_t, 272> storage{};
    std::string trace;
    trace.reserve(8);
    Call a{&trace, 'A'}, b{&trace, 'B'};
    {
        AvsFinalizer f({storage.data(), storage.size()}, 2);
        CHECK(!f.push(nullptr, &a));
        CHECK(f.push(Call::run, &a));
        CHECK(f.push(Call::run, &b));
        CHECK(!f.push(Call::run, &a));
        auto all = host.heap.reservePrivate(int32_t(host.heap.geometry().payloadBytes));
        CHECK(!f.fix(host.heap) && f.state() == AvsFinalizer::State::collecting);
        all.reset();
        CHECK(f.fix(host.heap));
        CHECK(f.fix(host.heap));
        CHECK(host.heap.usage().usedBytes == 64 && !f.push(Call::run, &a));
        CHECK(storage[8] == 2);
    }
    CHECK(trace == "BA" && !host.heap.usage().usedBytes);
    AvsFinalizer f({storage.data() + 1, 271}, 32);
    CHECK(f.push(Call::run, &a));
    f.seal();
    CHECK(!f.fix(host.heap) && !f.push(Call::run, &b));
    f.unwind();
    f.unwind();
    CHECK(trace == "BAA");
}
void startup(Host &host) {
    for (bool product : {false, true}) {
        AvsBootEnvironment env(host.heap, product);
        env.addString("profile", "account_id", "fixture");
        env.addString("profile", "soft_id_code", "old");
        auto root = config();
        text(root, "debug/verbose", "a,B.2|x_y :../9");
        text(root, "debug/plain", "");
        text(root, "debug/text_xml", "-test/abc:");
        auto &event = at(root, "option/pcbevent");
        event.type = 3;
        event.value = {2};
        const auto used = host.heap.usage().usedBytes;
        Ea3Bootstrap boot(host.heap);
        boot.configure(root, env);
        CHECK(boot.productMode() == product && boot.pcbEvents());
        CHECK(boot.finalizerCount() == 1 && bool(root.child("debug")) != product);
        CHECK(ea3String(boot.image(), "id/accountid") == "fixture");
        CHECK(boot.image()[332] == 0x60 && boot.image()[333] == 0xea);
        CHECK(boot.image()[424] == 1 && boot.image()[476] == 8 && boot.image()[484] == 0 &&
              boot.image()[485] == 40);
        boot.loadDebugLists(root);
        CHECK(boot.finalizerCount() == 2);
        if (!product) {
            CHECK(boot.filterCount(0) == 5 && boot.filter(0, 1) == "B.2" &&
                  boot.filter(0, 2) == "x_y");
            CHECK(boot.filterCount(1) == 2 && boot.filter(1, 1) == "abc" && !boot.filterCount(2));
            CHECK(host.heap.usage().usedBytes > used);
        } else
            CHECK(!boot.filterCount(0) && host.heap.usage().usedBytes == used);
        boot.publishProfile(env);
        CHECK(referAvsProperty(env.root(), "/env/profile/soft_id_code").node->string() ==
              "MBR:J:A:A:2019121100");
        boot.prepareServiceUrl();
        const auto &url = boot.xrpcInput().endpoint;
        CHECK(url.protocol == "https" && url.port == 123 && url.path == "/path/");
        boot.shutdown();
        boot.shutdown();
        CHECK(host.heap.usage().usedBytes == used && !boot.finalizerCount() &&
              !boot.filterCount(0));
    }
    {
        AvsBootEnvironment env(host.heap, false);
        auto root = config();
        bool missing = false;
        try {
            Ea3Bootstrap(host.heap).configure(root, env);
        } catch (const Error &) {
            missing = true;
        }
        CHECK(missing);
        text(root, "id/accountid", "fixture");
        Ea3Bootstrap boot(host.heap);
        boot.configure(root, env);
        boot.loadDebugLists(root);
        boot.publishProfile(env);
        CHECK(referAvsProperty(env.root(), "/env/profile/account_id").node->string() == "fixture");
    }
    for (const auto &bad : {"id/pcbid", "soft/spec", "soft/rev", "soft/model", "soft/dest",
                            "soft/ext", "id/accountid"}) {
        auto root = config();
        text(root, bad, "x");
        AvsBootEnvironment env(host.heap, false);
        env.addString("profile", "account_id", "fixture");
        Ea3Bootstrap boot(host.heap);
        bool rejected = false;
        try {
            boot.configure(root, env);
        } catch (const Error &) {
            rejected = true;
        }
        CHECK(rejected && !boot.finalizerCount());
    }
    auto root = config();
    AvsBootEnvironment env(host.heap, false);
    env.addString("profile", "account_id", "fixture");
    text(root, "debug/text_xml", "first");
    auto &last = at(root, "debug/plain");
    last.type = 3;
    last.value = {1};
    const auto initial = host.heap.usage().usedBytes;
    {
        Ea3Bootstrap boot(host.heap);
        boot.configure(root, env);
        bool failed = false;
        try {
            boot.loadDebugLists(root);
        } catch (const Error &) {
            failed = true;
        }
        CHECK(failed && boot.finalizerCount() == 1 && host.heap.usage().usedBytes == initial);
    }
    CHECK(host.heap.usage().usedBytes == initial);
}
} // namespace
int main(int argc, char **argv) {
    try {
        Host host;
        if (argc == 2 && std::string(argv[1]) == "--batch") {
            batch(host);
            return 0;
        }
        finalizers(host);
        startup(host);
        CHECK(!host.heap.usage().usedBytes);
        std::cout
            << "PASS EA3 map, validation, debug lists, environment, URL and finalizer lifetimes\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
