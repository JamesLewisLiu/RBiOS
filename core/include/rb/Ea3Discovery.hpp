#pragma once
#include "rb/Network.hpp"
#include "rb/Ea3CabinetSession.hpp"
#include <functional>
#include <utility>

namespace rb {
// The caller supplies the exact endpoint and owns scheduling and publication.
class Ea3Discovery {
  public:
    std::string endpoint;
    std::shared_ptr<NetworkTransport> transport;
    std::shared_ptr<std::atomic_bool> cancelled;
    std::function<PropertyDocument(const Bytes &)> decodeXml;
    // Fixed diagnostic text only, delivered after the manual event sequence.
    std::function<void(const std::string &,const std::string &,bool)> onRefresh = {};
    Ea3CabinetSession::Sender cabinet = {};
    Ea3CabinetSession::DecodeXml decodeCabinet = {};
    struct Result {
        std::vector<std::pair<std::string, std::string>> items;
        std::string summary;
        bool success = false;
        int httpStatus = 0;
        uint32_t directPeerIPv4 = 0;
    };
    Result fetch() const;
};
} // namespace rb
