#pragma once
#include "AvsBootConfig.hpp"
#include "Property.hpp"

namespace rb {
// One flat AVS psmap record (the core and EA3 use different maps). Offsets refer
// to the respective original byte image, never to host C++ object layout.
struct AvsConfigField {
    uint8_t handleType;
    uint16_t offset;
    uint16_t size;
    const char *path;
    uint64_t defaultInteger;
    const char *defaultString;
    bool required = false;
};
const std::array<AvsConfigField, 48> &avsBootConfigFields();
// Typed flat-map write into an already zeroed original image. Required
// versus optional is decided by the source map, not by the default value.
void importAvsConfigField(const Property *root, const AvsConfigField &, uint8_t *image, size_t bytes);

// 0x10013A70 / 0x10006C8C: zero image, import in table order, use defaults
// for missing nodes. Input is an already-decoded property tree, not XML.
// Base node types must match. Array flags are ignored by original node_read;
// scalar byte counts must still match. Oversized values throw Error.
// This is configuration import only, not AVS boot or host service startup.
AvsBootConfigImage importAvsBootConfig(const Property *config = nullptr);
} // namespace rb
