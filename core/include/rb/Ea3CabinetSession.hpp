#pragma once
#include "rb/Ea3Response.hpp"
#include "rb/Ea3ServiceList.hpp"
#include "rb/Network.hpp"
#include <array>
#include <functional>

namespace rb {
// Per-launch permission. The configuration's offline profile and the
// player/card paths are not inputs to this interface.
class Ea3CabinetSession {
  public:
    enum class Method { tracker, message };
    struct Call {
        Method method;
        std::string url, model, tag;
        bool agree = false, ecflag = false;
        std::chrono::steady_clock::time_point deadline;
    };
    using Sender = std::function<NetworkResponse(const Call &,const std::atomic_bool &)>;
    using DecodeXml = std::function<PropertyDocument(const Bytes &)>;
    struct Reply {
        ea3response::Result fields{-15,0,0,0,0};
        PropertyDocument document;
        int httpStatus = 0;
        bool attempted = false;
    };
    static const char *name(Method);
    static std::optional<std::string> target(const std::string &approved,
                                            const Ea3ServiceList::Endpoint &,Method);
    static Sender authorize(std::string approved,std::array<std::string,4> identifiers,
                            std::shared_ptr<NetworkTransport>);
    static Reply exchange(const Sender &,const Call &,const DecodeXml &,const std::atomic_bool &);
};
} // namespace rb
