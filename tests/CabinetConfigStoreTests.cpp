#include "rb/CabinetConfigStore.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <future>
#endif
namespace fs = std::filesystem;
using namespace rb;
void require(bool value) { if (!value) throw Error("Cabinet configuration assertion failed"); }
Bytes read(const fs::path &p) {
    std::ifstream in(p, std::ios::binary);
    return Bytes(std::istreambuf_iterator<char>(in), {});
}
void put(const fs::path &p, const Bytes &bytes) {
    std::ofstream out(p, std::ios::binary);
    out.write(reinterpret_cast<const char *>(bytes.data()), std::streamsize(bytes.size()));
    require(bool(out));
}
template<class F> void rejects(F f) { bool caught = false; try { f(); } catch (const std::exception &) { caught = true; } require(caught); }
int main(int argc, char **argv) { try {
    (void)argc;
    const auto owned = fs::absolute(argv[0]).parent_path() /
        ("cabinet-config-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    require(fs::create_directory(owned));
    const auto root = owned / "File Provider Storage/RBR", backups = owned / "backups";
    fs::create_directories(root / "prop");
    const Bytes original{'<','x','>',0x82,0xa0,'<','/','x','>'};
    put(root / "prop/ea3-config.xml", original);
    CabinetConfigStore store(root, backups);
    put(root / "dev", {'x'});
    rejects([&] { store.replace("dev/nvram/clock.xml", {'c'}); });
    require(read(root / "dev") == Bytes({'x'}) && fs::remove(root / "dev"));
    std::error_code linkError;
    fs::create_directory_symlink(owned, root / "dev", linkError);
    if (!linkError) {
        rejects([&] { store.replace("dev/nvram/clock.xml", {'c'}); });
        require(!fs::exists(owned / "nvram") && fs::remove(root / "dev"));
    }
    require(store.createMissing("dev/nvram/clock.xml", {'c'}));
    require(!store.createMissing("dev/nvram/clock.xml", {'x'}));
    require(read(root / "dev/nvram/clock.xml") == Bytes({'c'}));
    store.replace("prop/ea3-config.xml", {'n','e','w'});
    require(read(backups / "prop/ea3-config.xml") == original);
    store.replace("prop/ea3-config.xml", {'l','a','s','t'});
    require(read(backups / "prop/ea3-config.xml") == original);
    require(read(root / "prop/ea3-config.xml") == Bytes({'l','a','s','t'}));
#ifdef _WIN32
    const auto hold = [&] {
        HANDLE handle = CreateFileW((root / "prop/ea3-config.xml").c_str(), GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        require(handle != INVALID_HANDLE_VALUE);
        return handle;
    };
    const auto busy = hold();
    auto release = std::async(std::launch::async, [busy] { Sleep(30); CloseHandle(busy); });
    store.replace("prop/ea3-config.xml", {'a'});
    release.get();
    require(read(root / "prop/ea3-config.xml") == Bytes({'a'}));
    const auto locked = hold();
    rejects([&] { store.replace("prop/ea3-config.xml", {'b'}); });
    CloseHandle(locked);
    require(read(root / "prop/ea3-config.xml") == Bytes({'a'}));
    require(read(backups / "prop/ea3-config.xml") == original);
    store.replace("prop/ea3-config.xml", {'l','a','s','t'});
#endif
    store.replace("dev/nvram/clock.xml", {'c'});
    require(read(root / "dev/nvram/clock.xml") == Bytes({'c'}));
    for (const auto *path : {"data/a.xml", "prop/a.ifs", "prop/../a.xml", "prop/./a.xml", "dev/missing/a.xml"})
        rejects([&] { store.replace(path, {}); });
    rejects([&] { store.replace(root / "prop/ea3-config.xml", {}); });
    rejects([&] { CabinetConfigStore bad(root, root / "backups"); });
    put(owned / "blocked", {'b'});
    rejects([&] { CabinetConfigStore blocked(root, owned / "blocked/backups"); blocked.replace("prop/ea3-config.xml", {'x'}); });
    require(read(root / "prop/ea3-config.xml") == Bytes({'l','a','s','t'}));
    for (const auto &entry : fs::directory_iterator(root / "prop"))
        require(entry.path().filename() == "ea3-config.xml");
    std::cout << "PASS cabinet configuration raw-byte backup, replacement and write boundaries\n";
} catch (const std::exception &e) { std::cerr << e.what() << '\n'; return 1; } }
