#pragma once
#include "rb/Property.hpp"

namespace rb {
// Throws Error on malformed or out-of-bounds discovery XML. Status is opaque.
PropertyDocument decodeServiceXML(const Bytes &bytes);

// Accept one pcbtracker.alive or message.get reply, or a methodless root fault.
// The caller checks the expected method and status with ea3response::inspect.
PropertyDocument decodeCabinetXML(const Bytes &bytes);
} // namespace rb
