#include "WordFilterFixture.hpp"
#include "rb/Assets.hpp"
#include "rb/AvsMountRegistry.hpp"
#include <iostream>
#include <sstream>

namespace {
using namespace rb;
namespace fs = std::filesystem;
using Fixture = rb::test::WordFilterFixture;
using Filter = OriginalWordFilter;
using Result = Filter::Result;
void require(bool value, int n) {
    if (!value)
        throw Error("Word filter assertion at " + std::to_string(n));
}
#define CHECK(x) require(bool(x), __LINE__)
void check() {
    Filter filter;
    CHECK(filter.state().result == Result::idle);
    auto data = Fixture::file();
    const auto names = Fixture::removals();
    CHECK(filter.loadBytes(data, names));
    CHECK(filter.state().bytes == 75 && filter.state().ready());
    CHECK((filter.state().counts == std::array<uint32_t, 7>{2, 1, 1, 1, 1, 1, 29}));
    CHECK(filter.matches("RANK") && filter.matches("CHECK") && !filter.matches("CHECKS"));
    CHECK(filter.matches("le" + names[2] + names[2] + "vEL"));
    CHECK(filter.matches("aPRobez") && filter.matches("aSAMPLEz"));
    CHECK(filter.matches("start1") && !filter.matches("1start"));
    CHECK(filter.matches("theEnd") && !filter.matches("endpoint"));
    CHECK(filter.matches(std::string("level\0x", 7)) && !filter.matches(""));
    CHECK(filter.normalize("\x82\x4f\x82\x58\x82\x60\x82\x79\x82\x81\x82\x9a") == "09azaz");
    CHECK(filter.normalize("\x83\x40\x83\x7e\x83\x80\x83\x93") ==
          "\x82\x9f\x82\xdd\x82\xde\x82\xf1");
    CHECK(filter.normalize("\x83\x7f\x83\x94") == "\x83\x7f\x83\x94");
    CHECK(filter.normalize("\x88\x41\x41") == "\x88\x41"
                                              "a");
    CHECK(!filter.loadBytes({}, names) && filter.state().result == Result::signature);
    data.back() ^= 1;
    CHECK(!filter.loadBytes(data, names) && filter.state().result == Result::checksum);
    CHECK(filter.state().counts[0] == 2 && filter.state().counts[6] == 29);
    CHECK(!filter.loadBytes(Fixture::file(0x0f478edb, "1,1,1,1,1\n1,a\n"), names));
    CHECK(filter.state().result == Result::columns && filter.state().counts[0] == 2);
    CHECK(
        !filter.loadBytes(Fixture::file(0xb2b153d8, "1,1,1,1,1,1\n1,first,2,partial,3\n"), names));
    CHECK(filter.state().result == Result::pairs && filter.entries(0).back() == "partial");
    CHECK(filter.entries(1).empty() && filter.entries(6).size() == 29);
    CHECK(filter.loadBytes(Fixture::file(), names));
    CHECK(filter.state().counts[6] == 58 && filter.matches("RA" + names.back() + "NK"));
}
void mount(AvsMountRegistry &files, const fs::path &root) {
    files.registerReadOnlyDefaultFilesystem();
    CHECK(files.mount({"/", fs::canonical(root).string(), "fs", "posix=0"}) > 0);
}
void mounted(const fs::path &base) {
    CHECK(fs::create_directory(base));
    struct Cleanup {
        fs::path root;
        ~Cleanup() {
            Fixture::remove(root);
            std::error_code ec;
            fs::remove(root, ec);
        }
    } owned{base};
    AvsMountRegistry files;
    mount(files, base);
    Filter filter;
    auto names = Fixture::removals();
    CHECK(!filter.load(files, names) && filter.state().result == Result::openFailed);
    Fixture::install(base);
    int order = 0;
    CHECK(filter.load(files, names, [&](auto stage) { CHECK(int(stage) == order++); }));
    CHECK(order == 3 && filter.matches("RANK") && files.unmount("/") == 0);
    for (int i = 0; i < 3; ++i) {
        AvsMountRegistry registry;
        mount(registry, base);
        Filter other;
        bool threw = false;
        try {
            other.load(registry, names, [&](auto stage) {
                if (int(stage) == i)
                    throw Error("Cancelled");
            });
        } catch (const Error &) {
            threw = true;
        }
        CHECK(threw && !other.state().ready() && registry.unmount("/") == 0);
    }
}
Bytes unhex(const std::string &s) {
    if (s == "-")
        return {};
    CHECK(!(s.size() % 2));
    Bytes out;
    for (size_t i = 0; i < s.size(); i += 2)
        out.push_back(uint8_t(std::stoul(s.substr(i, 2), nullptr, 16)));
    return out;
}
void batch(const fs::path &root) {
    AvsMountRegistry files;
    mount(files, root);
    const auto names = Filter::readRemovals(readFile((root / "modules/reflecbeat.dll").string()));
    Filter filter;
    // Keep the user's word data inside the comparison processes. Report
    // only counts and fingerprints for the normalized strings and vectors.
    std::string command, raw;
    while (std::cin >> command) {
        if (command == "Q") {
            CHECK(std::cin >> raw);
            const auto data = unhex(raw);
            const std::string name(data.begin(), data.end());
            const auto folded = filter.normalize(name);
            std::cout << filter.matches(name) << ' '
                      << assetMD5(Bytes(folded.begin(), folded.end())) << '\n';
            continue;
        }
        if (command == "L")
            filter.load(files, names);
        else if (command == "D") {
            CHECK(std::cin >> raw);
            filter.loadBytes(unhex(raw), names);
        } else
            throw Error("Invalid word test command");
        const auto state = filter.state();
        std::cout << state.ready();
        Bytes packed;
        for (size_t i = 0; i < state.counts.size(); ++i) {
            std::cout << ' ' << state.counts[i];
            for (const auto &name : filter.entries(i)) {
                packed.insert(packed.end(), name.begin(), name.end());
                packed.push_back(0);
            }
        }
        std::cout << ' ' << assetMD5(packed) << '\n';
    }
    CHECK(files.unmount("/") == 0);
}
} // namespace
int main(int argc, char **argv) {
    try {
        if (argc == 3 && std::string(argv[1]) == "--batch") {
            batch(fs::canonical(argv[2]));
            return 0;
        }
        CHECK(argc == 1);
        check();
        mounted(fs::absolute(argv[0]).parent_path() / "word-filter-fixture");
        std::cout << "PASS word filter CRC, six lists, CP932 folds, matching, partial errors and "
                     "mount lifetime\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
