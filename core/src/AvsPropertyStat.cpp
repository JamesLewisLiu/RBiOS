#include "rb/AvsPropertyStat.hpp"
#include <string_view>

namespace rb {
namespace {
uint64_t aligned(uint64_t n) {
    return (n + 3) & ~uint64_t(3);
}
struct Counter {
    uint64_t nodes = 0, external = 0, names = 1, values = 0, bytes = 0, words = 0;
    uint64_t minimum = 576 + 48; // control block and document root
    void entry(std::string_view name, uint8_t type, bool array, size_t size, bool attribute) {
        if (name.empty() || name.size() > 36 || size > 0xffffff)
            throw Error("AVS packed property field too large");
        for (unsigned char c : name)
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                  c == '_' || c == ':'))
                throw Error("AVS packed property name unsupported");
        ++nodes;
        minimum += 48;
        if (size > 4)
            minimum += (size + 4 + 7) & ~uint64_t(7);
        // The packed name is six bits per character. Attributes do not have
        // a corresponding end-node marker in the serialized header stream.
        names += 2 + (6 * name.size() + 7) / 8 + (!attribute);
        if (!array && (type == 2 || type == 3 || type == 52))
            ++bytes;
        else if (!array && (type == 4 || type == 5))
            words += 2;
        else {
            const auto extent = aligned(size);
            if (extent > 4)
                external += extent;
            values += extent;
            if (array || type == 10 || type == 11 || type == 46)
                values += 4;
        }
    }
    void visit(const Property &node, unsigned depth) {
        if (depth > 256)
            throw Error("AVS packed property depth exceeded");
        entry(node.name, node.type, node.array, node.value.size(), false);
        for (const auto &kv : node.attributes)
            entry(kv.first, 46, false, kv.second.size(), true);
        for (const auto &child : node.children)
            visit(child, depth + 1);
    }
};
} // namespace
AvsPropertyStat packedPropertyStat(const Property &root) {
    Counter total;
    total.visit(root, 0);
    const auto arena = (52 * total.nodes + aligned(total.external) + 638) & ~uint64_t(7);
    const auto data = total.values + aligned(total.bytes) + aligned(total.words);
    if (arena > INT32_MAX || total.minimum > INT32_MAX || data > UINT32_MAX ||
        aligned(total.names) > UINT32_MAX)
        throw Error("AVS packed property exceeds the original size domain");
    return {uint32_t(total.nodes),          uint32_t(total.external), 0,
            uint32_t(aligned(total.names)), uint32_t(data),           uint32_t(arena),
            uint32_t(total.minimum)};
}
} // namespace rb
