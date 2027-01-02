#pragma once
#include "rb/Property.hpp"
#include <string_view>

namespace rb::ea3response {
// AVS appends one NUL to attribute values. Never truncate an embedded NUL.
inline std::string_view attribute(const Bytes &value) {
    if (value.empty())
        return {};
    return {reinterpret_cast<const char *>(value.data()), value.size() - (value.back() == 0)};
}
inline bool element(const Property &node, std::string_view name) {
    return node.name == name && node.type == 1 && !node.array && node.value.empty();
}
inline bool accepted(const Property &node) {
    const auto status = node.attributes.find("status");
    return status == node.attributes.end() || attribute(status->second) == "0";
}
// Validate the envelope independently of the operation-specific attributes.
inline const Property *method(const Property &root, std::string_view name) {
    if (!element(root,"response") || root.children.size()!=1 ||
        !element(root.children.front(),name))
        return nullptr;
    return &root.children.front();
}

// Completion arguments at 1000E920, request offsets +400 through +416.
struct Result {
    int32_t result;
    uint32_t transport, status, auxiliary, lifetime;
};

// Inspect an already decoded reply. The caller supplies the expected child name
// and owns transport errors, property read failure (-16) and payload validation.
Result inspect(const Property &root, std::string_view expected);
} // namespace rb::ea3response
