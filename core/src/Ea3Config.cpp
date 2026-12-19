#include "rb/Ea3Config.hpp"
#include "rb/AvsPropertyPath.hpp"
#include <algorithm>
#include <utility>

namespace rb {
namespace {
// libavs-win32-ea3.dll:10052CA0. These are offsets in the byte image,
// not a C++ struct layout. The six non-optional records have no default.
constexpr std::array<AvsConfigField, 43> fields{{
    {10, 1, 48, "id/pcbid", 0, nullptr, true},
    {10, 49, 48, "id/hardid", 0, nullptr, true},
    {10, 97, 48, "id/softid", 0, ""},
    {10, 145, 48, "id/accountid", 0, ""},
    {10, 193, 4, "soft/model", 0, nullptr, true},
    {10, 197, 4, "soft/dest", 0, nullptr, true},
    {10, 201, 4, "soft/spec", 0, nullptr, true},
    {10, 205, 4, "soft/rev", 0, nullptr, true},
    {10, 209, 16, "soft/ext", 0, ""},
    {10, 225, 16, "encoding", 0, "ascii"},
    {10, 260, 8, "network/protocol", 0, "httpac"},
    {10, 268, 64, "network/services", 0, "http://eamuse.konami.fun/service/services/services/"},
    {7, 332, 4, "network/timeout", 60000, nullptr},
    {7, 336, 4, "network/sz_xrpc_buf", 4096, nullptr},
    {50, 340, 1, "network/url_slash", 0, nullptr},
    {50, 341, 1, "network/ssl", 0, nullptr},
    {50, 342, 1, "network/http11", 0, nullptr},
    {10, 343, 16, "network/tag", 0, ""},
    {10, 360, 64, "share/config_file", 0, "./share-config.xml"},
    {3, 424, 1, "option/service", 1, nullptr},
    {3, 425, 1, "option/pcbevent", 1, nullptr},
    {3, 426, 1, "option/antiresale", 1, nullptr},
    {3, 427, 1, "option/bookkeeping", 1, nullptr},
    {3, 428, 1, "option/apsmanager", 0, nullptr},
    {7, 432, 4, "pos/nr_coinslot", 1, nullptr},
    {7, 436, 4, "pos/report_delay", 15, nullptr},
    {7, 440, 4, "pos/report_maxdelay", 60, nullptr},
    {7, 444, 4, "pos/retry_basetime", 15, nullptr},
    {7, 448, 4, "pos/retry_maxtime", 900, nullptr},
    {7, 452, 4, "pos/sz_opt_buf", 10240, nullptr},
    {7, 456, 4, "pos/sz_evt_queue", 256, nullptr},
    {7, 460, 4, "pos/send_level", 128, nullptr},
    {7, 464, 4, "pos/alert_level", 160, nullptr},
    {7, 468, 4, "pos/stuck_timeout", 3600, nullptr},
    {3, 472, 1, "service/cardmng", 0, nullptr},
    {3, 473, 1, "service/package", 0, nullptr},
    {3, 474, 1, "service/userdata", 0, nullptr},
    {3, 475, 1, "service/userid", 0, nullptr},
    {3, 476, 1, "servurl/nr_notifier", 8, nullptr},
    {7, 480, 4, "client/nr_clients", 0, nullptr},
    {7, 484, 4, "client/sz_conf_buf", 10240, nullptr},
    {7, 488, 4, "client/sz_opt_buf", 10240, nullptr},
    {7, 492, 4, "client/nr_coinslot", 1, nullptr},
}};
bool digit(char c) {
    return c >= '0' && c <= '9';
}
bool upper(char c) {
    return c >= 'A' && c <= 'Z';
}
bool alnum(char c) {
    return upper(c) || digit(c) || (c >= 'a' && c <= 'z');
}
} // namespace
const std::array<AvsConfigField, 43> &ea3ConfigFields() {
    return fields;
}
Ea3ConfigImage importEa3Fields(const Property &root) {
    if (root.name != "ea3")
        throw Error("EA3 requires the ea3 property root");
    Ea3ConfigImage image{};
    for (const auto &field : fields)
        importAvsConfigField(&root, field, image.data(), image.size());
    return image;
}
std::string_view ea3String(const Ea3ConfigImage &image, std::string_view key) {
    const auto f =
        std::find_if(fields.begin(), fields.end(), [key](const auto &v) { return key == v.path; });
    if (f == fields.end() || f->handleType != 10)
        throw Error("Unknown EA3 configuration string");
    const uint8_t *p = image.data() + f->offset;
    const auto end = std::find(p, p + f->size, 0);
    if (end == p + f->size)
        throw Error(std::string("Unterminated EA3 field: ") + f->path);
    return {reinterpret_cast<const char *>(p), size_t(end - p)};
}
void validateEa3Config(Ea3ConfigImage &image, Property &root, const AvsBootEnvironment &env) {
    const auto model = ea3String(image, "soft/model");
    if (model.size() != 3 ||
        !std::all_of(model.begin(), model.end(), [](char c) { return upper(c) || digit(c); }))
        throw Error("Invalid EA3 software model");
    for (const auto key : {"soft/dest", "soft/spec", "soft/rev"}) {
        auto value = ea3String(image, key);
        if (value.size() != 1 || !upper(value.front()))
            throw Error(std::string("Invalid EA3 ") + key);
    }
    const auto ext = ea3String(image, "soft/ext");
    const auto digits = ext.size() & ~size_t(1);
    if (ext.size() < 8 || ext.size() >= 12 || (digits != ext.size() && ext.back() != 'X') ||
        !std::all_of(ext.begin(), ext.begin() + digits, digit))
        throw Error("Invalid EA3 release code");
    const auto pcb = ea3String(image, "id/pcbid");
    if (pcb.empty() || (pcb.size() & 1) || !std::all_of(pcb.begin(), pcb.end(), [](char c) {
            return digit(c) || (c >= 'A' && c <= 'F');
        }))
        throw Error("Invalid EA3 cabinet ID");
    const auto *mode = referAvsProperty(env.root(), "/env/avs2/product_mode").node;
    image[0] = mode && mode->type == 11 && mode->string() == "1";
    const auto *account = referAvsProperty(env.root(), "/env/profile/account_id").node;
    const auto configured = ea3String(image, "id/accountid");
    // 1000B3F9 -> 1000B4CD accepts the configured value without an
    // environment entry. A conflict, or absence of both sources, is fatal.
    if (!account || account->type != 11 || account->value.empty() || account->value.size() > 48) {
        if (configured.empty())
            throw Error("EA3 cabinet account is missing");
    } else if (configured.empty()) {
        std::copy(account->value.begin(), account->value.end(), image.begin() + 145);
    } else if (configured != account->string()) {
        throw Error("EA3 cabinet account mismatch");
    }
    if (image[0]) {
        root.children.erase(std::remove_if(root.children.begin(), root.children.end(),
                                           [](const auto &node) { return node.name == "debug"; }),
                            root.children.end());
    }
}
void publishEa3Profile(const Ea3ConfigImage &image, AvsBootEnvironment &env) {
    for (const auto &pair : {std::pair{"system_id", "id/pcbid"},
                             {"hardware_id", "id/hardid"},
                             {"license_id", "id/softid"},
                             {"software_id", "id/softid"},
                             {"account_id", "id/accountid"}})
        env.setProfileString(pair.first, ea3String(image, pair.second));
    std::string code;
    for (const char *field : {"soft/model", "soft/dest", "soft/spec", "soft/rev", "soft/ext"}) {
        if (!code.empty())
            code += ':';
        code += ea3String(image, field);
    }
    env.setProfileString("soft_id_code", code);
}
Ea3ServiceUrl parseEa3ServiceUrl(std::string_view url) {
    // AVS 1001D820 parses protocol / host / port / path independently.
    // No host lookup or connection occurs during parsing.
    Ea3ServiceUrl out{"http", {}, "/", 0};
    const auto take = [&](size_t limit, auto accepts) {
        size_t n = 0;
        while (n < limit && n < url.size() && accepts(url[n]))
            ++n;
        auto field = url.substr(0, n);
        url.remove_prefix(n);
        return field;
    };
    const auto scheme = take(15, [](char c) { return alnum(c) || c == '-'; });
    if (!scheme.empty()) {
        if (url.substr(0, 3) != "://")
            throw Error("Invalid EA3 service protocol");
        url.remove_prefix(3);
        out.protocol = scheme;
    }
    out.host = take(63, [](char c) { return alnum(c) || c == '-' || c == '.'; });
    if (out.host.empty())
        throw Error("Missing EA3 service host");
    if (!url.empty() && url.front() == ':') {
        url.remove_prefix(1);
        const auto port = take(7, digit);
        uint32_t n = 0;
        for (char c : port)
            n = n * 10 + (c - '0');
        if (port.empty() || n > UINT16_MAX)
            throw Error("Invalid EA3 service port");
        out.port = uint16_t(n);
    }
    if (!url.empty()) {
        if (url.front() != '/' || url.size() >= 176 ||
            !std::all_of(url.begin(), url.end(), [](char c) {
                return alnum(c) || std::string_view("&+-./=?_~").find(c) != std::string_view::npos;
            }))
            throw Error("Invalid EA3 service path");
        out.path = url;
    }
    return out;
}
} // namespace rb
