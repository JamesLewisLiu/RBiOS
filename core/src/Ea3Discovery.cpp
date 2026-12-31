#include "rb/Ea3Discovery.hpp"
#include "rb/Ea3Config.hpp"
#include <algorithm>
#include <string_view>

namespace rb {
namespace {
using Clock = std::chrono::steady_clock;
constexpr size_t responseLimit = 256 * 1024;
constexpr std::string_view requestBody =
    R"(<?xml version="1.0" encoding="UTF-8"?><call model="MBR:J:A:A:2019121100">)"
    R"(<services method="get"/></call>)";

// The configured transport validates the full endpoint. Keep its exact spelling,
// including any port, path prefix and trailing slash, for the single request.
bool httpEndpoint(std::string_view url) {
    const auto separator = url.find("://");
    if (separator != 4 && separator != 5)
        return false;
    const auto scheme = url.substr(0, separator);
    if (!std::equal(scheme.begin(), scheme.end(), "https",
                    [](char c, char lower) { return c == lower || c == lower - ('a' - 'A'); }))
        return false;
    url.remove_prefix(separator + 3);
    const auto authority = url.substr(0, url.find_first_of("/?#"));
    return !authority.empty() && authority.front() != ':' && authority.back() != ':' &&
           authority.find_first_of("@%") == url.npos && url.find_first_of("\\#") == url.npos &&
           std::none_of(url.begin(), url.end(),
                        [](unsigned char c) { return c <= 32 || c == 127; });
}

// Only the XML decoder handles XML syntax. Check the envelope before passing a
// possible HTML error page or an unrecognized binary format to that callback.
bool xmlResponse(const Bytes &bytes) {
    std::string_view text(reinterpret_cast<const char *>(bytes.data()), bytes.size());
    if (text.substr(0, 3) == "\xef\xbb\xbf")
        text.remove_prefix(3);
    if (text.find('\0') != text.npos)
        return false;
    for (;;) {
        const auto start = text.find_first_not_of(" \t\r\n");
        if (start == text.npos)
            return false;
        text.remove_prefix(start);
        if (text.substr(0, 9) == "<response")
            return text.size() > 9 && std::string_view(" \t\r\n>/").find(text[9]) != text.npos;
        const bool comment = text.substr(0, 4) == "<!--";
        if (!comment && text.substr(0, 2) != "<?")
            return false;
        const auto end = text.find(comment ? "-->" : "?>", comment ? 4 : 2);
        if (end == text.npos)
            return false;
        text.remove_prefix(end + (comment ? 3 : 2));
    }
}

// AVS appends one NUL to attribute values. Never truncate an embedded NUL.
std::string_view attribute(const Bytes &value) {
    if (value.empty())
        return {};
    return {reinterpret_cast<const char *>(value.data()), value.size() - (value.back() == 0)};
}
bool element(const Property &node, std::string_view name) {
    return node.name == name && node.type == 1 && !node.array && node.value.empty();
}
bool accepted(const Property &node) {
    const auto status = node.attributes.find("status");
    return status == node.attributes.end() || attribute(status->second) == "0";
}
bool serviceName(std::string_view name) {
    const auto alnum = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    };
    return !name.empty() && alnum(name.front()) && name.back() != '.' &&
           name.find("..") == name.npos && std::all_of(name.begin(), name.end(), [&](char c) {
               return alnum(c) || c == '_' || c == '-' || c == '.';
           });
}
Ea3Discovery::Result services(const Property &root) {
    if (!element(root, "response") || root.children.size() != 1 ||
        !element(root.children.front(), "services"))
        return {{}, "Invalid service response."};
    const auto &list = root.children.front();
    if (!accepted(root) || !accepted(list))
        return {{}, "Service discovery rejected."};
    if (list.children.empty())
        return {{}, "Empty service list."};

    Ea3Discovery::Result result;
    for (const auto &item : list.children) {
        const auto name = item.attributes.find("name"), url = item.attributes.find("url");
        if (!element(item, "item") || !item.children.empty() || !accepted(item) ||
            name == item.attributes.end() || url == item.attributes.end() ||
            !serviceName(attribute(name->second)))
            return {{}, "Invalid service item."};
        // Advertised addresses are table data. Use the publisher's URL grammar
        // and preserve the original bytes without resolving or following them.
        const auto address = attribute(url->second);
        parseEa3ServiceUrl(address);
        result.items.emplace_back(attribute(name->second), address);
    }
    result.summary = std::to_string(result.items.size()) +
                     (result.items.size() == 1 ? " service received." : " services received.");
    result.success = true;
    return result;
}
} // namespace

Ea3Discovery::Result Ea3Discovery::fetch() const {
    const auto deadline = Clock::now() + std::chrono::seconds(6);
    const auto stop = cancelled;
    const auto sender = transport;
    if (!stop || !sender || !httpEndpoint(endpoint))
        return {{}, "Service discovery unavailable."};
    const auto interruption = [&]() -> const char * {
        if (stop->load())
            return "Service discovery cancelled.";
        if (Clock::now() >= deadline)
            return "Service discovery timed out.";
        return nullptr;
    };
    try {
        NetworkRequest request{endpoint, Bytes(requestBody.begin(), requestBody.end()), deadline};
        if (const auto reason = interruption())
            return {{}, reason};
        const auto response = sender->send(request, *stop);
        if (const auto reason = interruption())
            return {{}, reason};
        if (response.status < 100 || response.status > 599)
            return {{}, "Invalid HTTP status."};
        if (response.status < 200 || response.status >= 300)
            return {{}, "Service request failed (HTTP " + std::to_string(response.status) + ")."};
        const auto &body = response.body;
        if (body.empty() || body.size() > responseLimit)
            return {{}, "Empty or oversized service response."};
        const bool binary = body.front() == 0xa0;
        if (!binary && (!decodeXml || !xmlResponse(body)))
            return {{}, "Invalid service response."};
        const auto document = binary ? PropertyDocument::decode(body) : decodeXml(body);
        if (const auto reason = interruption())
            return {{}, reason};
        auto result = services(document.root);
        result.httpStatus = response.status;
        if (const auto reason = interruption())
            return {{}, reason};
        return result;
    } catch (const NetworkError &e) {
        if (e.kind == NetworkFailure::timeout)
            return {{}, "Service discovery timed out."};
        if (e.kind == NetworkFailure::cancelled)
            return {{}, "Service discovery cancelled."};
    } catch (...) {
        // Transport and decoder exception text may contain private response data.
    }
    if (const auto reason = interruption())
        return {{}, reason};
    return {{}, "Service discovery failed."};
}
} // namespace rb
