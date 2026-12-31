#include "rb/MbrSecurityPlug.hpp"
#include "rb/OriginalEntryIdentity.hpp"
#include <iostream>

using namespace rb;
namespace {
void require(bool condition, const char *message) {
    if (!condition)
        throw Error(message);
}

void checkSlots() {
    using Plug = MbrSecurityPlug;
    const auto initial = Plug::update();
    require(initial[0] == 0x100 && initial[1] == 0x101, "MBR slot order");
    require(Plug::check(2) == 0 && Plug::check(-1) == 0xff, "signed slot bounds");
    for (int slot : {0, 1, 2}) {
        std::array<uint8_t, 2> id{0x12, 0x34}, data{0x56, 0x78};
        const auto oldId = id, oldData = data;
        require(Plug::get(slot, id.data(), data.data()) == 1 && id == oldId && data == oldData,
                "get must leave both buffers intact");
        require(Plug::read(slot, id.data(), data.data()) == 1 && id == oldId && data == oldData,
                "read must leave both buffers intact");
        require(Plug::forceCheck(slot, 1) == 0 && Plug::error(slot) == 0, "forced check error");
        require(Plug::history(slot, 1, data[0]) == 0 && data[0] == 0 && data[1] == oldData[1],
                "history must clear only its first byte");
    }
    require(Plug::update() == initial, "queries must not change slot order or presence");
}

void checkProfile(std::string_view build, std::string_view code, std::string_view init, bool korean) {
    const auto plug = mbrSecurityPlugProfile(build);
    PropertyDocument document;
    document.root.name = "env";
    document.root.children.push_back(plug.profile);
    const auto decoded = PropertyDocument::decode(document.encode());
    const auto *profile = decoded.root.child("profile");
    require(profile, "missing /env/profile");
    for (const char *key : {"security_code", "secplug_b_security_code", "soft_id_code"}) {
        const auto *field = profile->child(key);
        const auto expected = std::string_view(key) == "soft_id_code" ? build : code;
        require(field && field->type == 11 && field->value.size() == expected.size() + 1 &&
                    field->value.back() == 0 && field->string() == expected,
                key);
    }
    require(std::string(plug.initCode.begin(), plug.initCode.end()) == init, "entry byte layout");
    OriginalEntryIdentity entry;
    require(entry.apply(plug.initCode) == korean && entry.bytes[4] == build[4] &&
                std::string(entry.bytes.begin() + 10, entry.bytes.begin() + 20) == build.substr(10),
            "entry region or extension");
}
} // namespace

int main() {
    try {
        checkSlots();
        checkProfile(sourceBuild, "G*MBRJAA", "MBRJAA2019121100", false);
        checkProfile("MBR:K:B:C:2020010203", "G*MBRKBC", "MBRKBC2020010203", true);
        for (const char *invalid : {"MBR", "J44:J:A:A:2019121100", "MBR::A:A:2019121100",
                                    "MBR:J:A:A:201912110:", "MBR:J:A:A:20191211000"}) {
            try {
                mbrSecurityPlugProfile(invalid);
            } catch (const Error &) {
                continue;
            }
            throw Error("invalid build accepted");
        }
        std::cout << "PASS MBR Security Plug slot, buffer, profile and entry behavior\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
