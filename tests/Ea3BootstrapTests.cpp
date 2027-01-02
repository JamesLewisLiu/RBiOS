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
            if (op == 'M' || op == 'P' || op == 'X') {
                bool product = false;
                std::string account;
                if (op != 'M')
                    in >> product >> account;
                uint64_t now = 0;
                std::vector<Ea3Xrpc::Interface> interfaces;
                if (op == 'X') {
                    std::string raw;
                    in >> now >> raw;
                    auto rows = decode(raw);
                    CHECK(rows.size() % 10 == 0);
                    for (size_t start = 0; start < rows.size(); start += 10) {
                        auto &item = interfaces.emplace_back();
                        std::copy_n(rows.begin() + start, 4, item.ipv4.begin());
                        std::copy_n(rows.begin() + start + 4, 6, item.hardware.begin());
                    }
                }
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
                    if (op == 'X') {
                        const auto base = host.heap.usage().usedBytes;
                        auto &x = boot.startXrpc(
                            host.descriptors, host.mutexes, [&] { return now; }, interfaces);
                        CHECK(host.descriptors.lookup(x.mutexToken()));
                        x.registerProtocol();
                        x.registerModules();
                        const auto &url = x.serviceListInput();
                        row << ' ' << boot.finalizerCount() << ' ' << hex(x.tag()) << ' '
                            << hex(x.host()) << ' ' << x.urlSlash() << x.ssl() << x.http11();
                        row << ' ' << url.bufferSize << ' ' << hex(url.url) << ' '
                            << unsigned(url.notifiers) << ' ' << unsigned(url.service);
                        row << ' ' << (host.heap.usage().usedBytes - base);
                        for (size_t i = 0; i < x.moduleCount(); ++i) {
                            const auto &m = x.module(i);
                            row << ' ' << m.name << ' ' << m.internal << m.secondInternal;
                            for (size_t j = 0; j < m.count; ++j) {
                                const auto &method = m.methods[j];
                                const auto flags = x.filters(i, j);
                                CHECK(x.lookup(m.name, method.name) == &method);
                                row << ' ' << method.name << ' ' << method.field16
                                    << unsigned(method.type) << unsigned(method.field21)
                                    << unsigned(method.field22) << unsigned(method.field23);
                                row << ' ' << flags[0] << flags[1] << flags[2];
                            }
                        }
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
void xrpc(Host &host) {
    CHECK(Ea3Xrpc::validName("services") && Ea3Xrpc::validName("A_3"));
    CHECK(!Ea3Xrpc::validName("") && !Ea3Xrpc::validName("b.a") && !Ea3Xrpc::validName("a-b"));
    AvsBootEnvironment env(host.heap, false);
    env.addString("profile", "account_id", "fixture");
    const auto used = host.heap.usage().usedBytes;
    auto root = config();
    text(root, "network/services", "example.invalid");
    text(root, "network/tag", "configured1");
    text(root, "debug/verbose", "message.get sidmgr");
    text(root, "debug/text_xml", "sidmgr.open");
    auto rejects = [](auto action) {
        try {
            action();
        } catch (const std::runtime_error &) {
            return true;
        }
        return false;
    };
    // At this point the finalizer list holds configuration and filter cleanup.
    // Fail both before and after the XRPC cleanup registration.
    for (int failure : {1, 2, 0}) {
        Ea3Bootstrap boot(host.heap);
        boot.configure(root, env);
        boot.loadDebugLists(root);
        boot.publishProfile(env);
        boot.prepareServiceUrl();
        auto clock = [] { return uint64_t(123); };
        if (failure == 1) {
            auto pressure = host.heap.reservePrivate(
                int32_t(host.heap.geometry().payloadBytes - host.heap.usage().usedBytes));
            CHECK(rejects([&] { boot.startXrpc(host.descriptors, host.mutexes, clock); }));
            CHECK(boot.finalizerCount() == 2);
            continue;
        }
        auto &x = boot.startXrpc(host.descriptors, host.mutexes, clock);
        auto token = x.mutexToken();
        CHECK(boot.finalizerCount() == 3 && host.descriptors.lookup(token));
        CHECK(x.host() == "example.invalid" && x.tag() == "configur");
        CHECK(rejects([&] { x.serviceListInput(); }) && rejects([&] { x.registerModules(); }));
        x.registerProtocol();
        CHECK(rejects([&] { x.registerProtocol(); }));
        if (failure == 2) {
            auto pressure = host.heap.reservePrivate(
                int32_t(host.heap.geometry().payloadBytes - host.heap.usage().usedBytes - 64));
            CHECK(rejects([&] { x.registerModules(); }));
            CHECK(x.moduleCount() == 1 && rejects([&] { x.serviceListInput(); }));
        } else {
            x.registerModules();
            CHECK(x.moduleCount() == 7 && rejects([&] { x.registerModules(); }));
            CHECK(x.lookup("sidmgr", "open")->binding == Ea3Xrpc::Binding::sidmgrOpen);
            CHECK(!x.lookup("sidmgr", "Open") && !x.lookup("absent", "get"));
            CHECK(x.filters(3, 0)[0] && !x.filters(1, 0)[0] && x.filters(6, 1)[1]);
            CHECK(!x.filters(6, 0)[1] && x.filters(6, 4)[0]);
            CHECK(x.serviceListInput().url == "http://example.invalid/");
            x.registerUploader();
            x.registerUploader();
            CHECK(x.moduleCount() == 8);
            CHECK(x.lookup("uploader","declareUpload")->binding == Ea3Xrpc::Binding::declareUpload);
            CHECK(x.lookup("uploader","commitUpload")->binding == Ea3Xrpc::Binding::commitUpload);
            CHECK(!x.lookup("uploader","upload"));
            {
                const auto free=host.heap.geometry().payloadBytes-host.heap.usage().usedBytes;
                auto pressure=host.heap.reservePrivate(int32_t(free-64));
                CHECK(rejects([&]{ x.registerGameModules(); }));
                CHECK(x.moduleCount()==8 && !x.lookup("info","rb6_info_read"));
            }
            x.registerGameModules();
            x.registerGameModules();
            CHECK(x.moduleCount()==13 && x.module(8).name=="info");
            CHECK(x.module(9).serviceName()=="local2" && x.module(10).serviceName()=="lobby2");
            CHECK(x.lookup("player","rb6_player_start")->binding==Ea3Xrpc::Binding::game);
            CHECK(x.lookup("pcb","rb6_pcb_boot")->field16==0);
            CHECK(!x.lookup("cardmng","inquire") && !x.lookup("services","rb4get"));
        }
        boot.shutdown();
        boot.shutdown();
        CHECK(!host.descriptors.lookup(token) && host.heap.usage().usedBytes == used);
    }
    CHECK(host.heap.usage().usedBytes == used);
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
        xrpc(host);
        CHECK(!host.heap.usage().usedBytes);
        std::cout
            << "PASS EA3 map, validation, debug lists, environment, URL and finalizer lifetimes\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
