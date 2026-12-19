#pragma once
#include "rb/Property.hpp"

namespace rb {
// AVS node_query_stat for the packed-name trees produced by flags 23 and 7.
struct AvsPropertyStat {
    uint32_t nodes, externalBytes, nameBytes, encodedNames, encodedValues, arenaBytes;
    // Aligned live workspace, distinct from the conservative clone request.
    uint32_t minimumBytes;
};
AvsPropertyStat packedPropertyStat(const Property &);
} // namespace rb
