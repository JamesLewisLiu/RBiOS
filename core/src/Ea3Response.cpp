#include "rb/Ea3Response.hpp"
#include "rb/Ea3Xrpc.hpp"
#include <charconv>
#include <optional>
#include <system_error>

namespace rb::ea3response {
namespace {
// An unpacked binary name can contain a NUL that would hide a field from
// the map lookup. Only the final terminator of an attribute value is optional.
bool validAttributes(const Property &node) {
    for (const auto &[key, value] : node.attributes)
        if (key.empty() || key.find('\0') != key.npos ||
            attribute(value).find('\0') != std::string_view::npos)
            return false;
    return true;
}

// A missing field defaults to zero. The original reads into 32 bytes and calls
// AVS ordinal 233 in base 10. Require the entire field to fit, including room
// for the terminator, and reject signs, whitespace, partial parses and overflow.
std::optional<uint32_t> number(const Property &node, const char *key) {
    const auto it = node.attributes.find(key);
    if (it == node.attributes.end())
        return 0;
    const auto text = attribute(it->second);
    if (text.empty() || text.size() >= 32)
        return std::nullopt;
    uint32_t value;
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value, 10);
    if (parsed.ec != std::errc{} || parsed.ptr != end)
        return std::nullopt;
    return value;
}
} // namespace

Result inspect(const Property &root, std::string_view expected) {
    constexpr Result invalid{-10, 0, 0, 0, 0};
    if (!element(root, "response"))
        return invalid;

    // 1000ECC0 reads the envelope fault before looking for any child.
    const auto fault = number(root, "fault");
    if (!fault)
        return invalid;
    if (*fault)
        return {-17, 0, 0, *fault, 0};

    // The original takes the first child. Require one matching XRPC element.
    const auto *child = method(root, expected);
    if (!child || !Ea3Xrpc::validName(expected))
        return invalid;
    const auto childFault = number(*child, "fault");
    if (!childFault)
        return invalid;
    if (*childFault)
        return {-17, 0, 0, *childFault, 0};
    const auto status = number(*child, "status");
    if (!status)
        return invalid;
    if (*status)
        return {-18, 0, *status, 0, 0};

    // EA3 ignores root status. Preserve the native envelope guard for success
    // (absent or exactly "0") without inventing a method status code.
    if (!accepted(root) || !validAttributes(root) || !validAttributes(*child))
        return invalid;

    // 1000EA00 reads expire only after 1000ECC0 returns a method.
    const auto lifetime = number(*child, "expire");
    if (!lifetime)
        return invalid;
    return {0, 0, 0, 0, *lifetime};
}
} // namespace rb::ea3response
