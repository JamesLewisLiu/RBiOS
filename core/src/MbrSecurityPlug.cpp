#include "rb/MbrSecurityPlug.hpp"
#include <algorithm>

namespace rb {
MbrSecurityPlugProfile mbrSecurityPlugProfile(std::string_view build) {
    // MBR:dest:spec:rev:ext. Use the pre-entry fields: the original entry
    // routine does not necessarily copy spec and revision into its globals.
    if (build.size() != 20 || build.substr(0, 4) != "MBR:" || build[5] != ':' ||
        build[7] != ':' || build[9] != ':' || build.find('\0') != std::string_view::npos ||
        build[4] == ':' || build[6] == ':' || build[8] == ':' || build.find(':', 10) != build.npos)
        throw Error("expected MBR:D:S:R:XXXXXXXXXX");

    MbrSecurityPlugProfile result;
    std::remove_copy(build.begin(), build.end(), result.initCode.begin(), ':');
    const char code[] = {'G', '*', 'M', 'B', 'R', build[4], build[6], build[8]};
    auto &profile = result.profile;
    profile.name = "profile";
    profile.children.reserve(3);
    auto addString = [&](const char *name, std::string_view value) {
        auto &field = profile.children.emplace_back();
        field.name = name;
        field.type = 11;
        field.value.resize(value.size() + 1);
        std::copy(value.begin(), value.end(), field.value.begin());
    };
    const std::string_view securityCode(code, sizeof(code));
    addString("security_code", securityCode);
    addString("secplug_b_security_code", securityCode);
    addString("soft_id_code", build);
    return result;
}
} // namespace rb
