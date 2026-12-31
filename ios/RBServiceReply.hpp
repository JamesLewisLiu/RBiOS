#pragma once
#include "rb/Property.hpp"

namespace rb {
// Throws Error on malformed or out-of-bounds discovery XML. Status is opaque.
PropertyDocument decodeServiceXML(const Bytes &bytes);
} // namespace rb
