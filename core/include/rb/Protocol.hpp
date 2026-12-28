#pragma once
#include "Property.hpp"
#include <array>

namespace rb {
struct ProtocolMethod {
    const char *service;
    const char *module;
    const char *method;
    uint32_t fieldBuilder;
};
const ProtocolMethod &playerReadMethod();
const ProtocolMethod &playerReadScoreMethod();
const ProtocolMethod &playerStartMethod();

// Request fields only. EA3's call envelope and transport options are not inferred.
// Strings are original encoding bytes, not UTF-8 conversions.
struct PlayerReadRequest {
    std::string referenceID, locationID, cardID;
    int16_t version = 0, cardType = 0;
    // 0x1009CFE0 mapping. Out-of-capacity strings are rejected by the adapter;
    // original AVS string-copy truncation is deliberately not guessed.
    static PlayerReadRequest prepare(std::string rid, std::string lid, int16_t version,
                                     std::string cardID, int32_t inputCardType);
    std::vector<Property> fields() const; // 0x1009CEE0 field order/types
};
std::vector<Property> playerReadScoreFields(const std::string &referenceID); // 0x1009C430

struct PlayerStartRequest {
    std::string referenceID;
    std::array<uint8_t,4> globalAddress{}, localAddress{};
    uint16_t globalPort = 0;
    std::array<uint8_t,16> endpoint{};
    std::vector<Property> fields() const; // 0x1009B940
};

// Selected fields of the original +520 callback state. Keep numeric meanings
// until EA3's error constants are recovered; this is not an HTTP status map.
struct XrpcCallbackState {
    int32_t callback0 = 0;          // +520
    int32_t callback2 = 0;          // +528
    int32_t callback3 = 0;          // +532
    bool pending = false;           // +540
    int32_t callback1 = 0;          // +524, retained but ignored by 0x1009F1B0
    bool prepare(uint32_t serviceState); // 0x1009EB40
    bool submitted(int32_t admission); // 0x1009EAF0
    void complete(int32_t first, int32_t second, int32_t code, int32_t detail); // 0x1009EB80
    int32_t originalStatus() const; // 0x1009F1B0
};
} // namespace rb
