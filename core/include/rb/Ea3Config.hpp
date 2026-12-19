#pragma once
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsStandardServices.hpp"
#include <string_view>

namespace rb {
using Ea3ConfigImage = std::array<uint8_t, 496>;
const std::array<AvsConfigField, 43> &ea3ConfigFields();
Ea3ConfigImage importEa3Fields(const Property &root);
// The caller keeps all cabinet attributes private; validation failures contain
// field names only. Product mode removes debug nodes from the working tree.
void validateEa3Config(Ea3ConfigImage &, Property &, const AvsBootEnvironment &);
void publishEa3Profile(const Ea3ConfigImage &, AvsBootEnvironment &);
std::string_view ea3String(const Ea3ConfigImage &, std::string_view key);

struct Ea3ServiceUrl {
    std::string protocol, host, path;
    uint16_t port = 0;
};
// EA3 1001E770 consumes the AVS URL reader with its own path capacity.
Ea3ServiceUrl parseEa3ServiceUrl(std::string_view url);
} // namespace rb
