#include "rb/Ea3CabinetSession.hpp"
#include "rb/Ea3Config.hpp"
#include <algorithm>

namespace rb {
namespace {
using Session = Ea3CabinetSession;
using Clock = std::chrono::steady_clock;
bool valid(std::string_view id,bool pcb) {
    if (id.empty() || id.size()>47 || (pcb && id.size()%2)) return false;
    return std::all_of(id.begin(),id.end(),[pcb](unsigned char c) {
        if ((c>='0' && c<='9') || (c>='A' && c<='F')) return true;
        return !pcb && ((c>='G' && c<='Z') || (c>='a' && c<='z') || c=='.' || c=='_' || c=='-');
    });
}
struct Identity {
    std::array<std::string,4> fields;
    ~Identity() {
        for (auto &text : fields) {
            volatile char *p=text.data();
            for (size_t i=0;i<text.size();++i) p[i]=0;
        }
    }
};
std::string lower(std::string_view text) {
    std::string result(text);
    for (char &c : result) if (c>='A' && c<='Z') c=char(c+'a'-'A');
    return result;
}
std::string origin(const std::string &url) {
    const auto sep=url.find("://");
    if (sep==url.npos) return {};
    const auto end=url.find('/',sep+3);
    return url.substr(0,end);
}
bool safePath(std::string_view path) {
    // A returned service cannot introduce a new authority or path traversal.
    if (path.empty() || path.front()!='/' || path.find("//")!=path.npos ||
        path.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ&+-./=?_~")!=path.npos)
        return false;
    path=path.substr(0,path.find('?'));
    for (;;) {
        const auto pos=path.find('/');
        const auto part=path.substr(0,pos);
        if (part=="." || part=="..") return false;
        if (pos==path.npos) return true;
        path.remove_prefix(pos+1);
    }
}
void attribute(Property &p,const char *key,std::string_view value) {
    Bytes text(value.begin(),value.end());
    text.push_back(0);
    p.attributes.emplace(key,std::move(text));
}
Bytes packet(const Session::Call &call,const Identity &identity) {
    // EA3 10010890 -> 10029AE0 or 100273D0. The method-local model
    // argument is null on both primary paths. The build is on the root.
    PropertyDocument document;
    auto &root=document.root;
    root.name="call";
    attribute(root,"srcid",identity.fields[0]);
    attribute(root,"model",call.model);
    attribute(root,"tag",call.tag);
    auto &node=root.children.emplace_back();
    node.name=Session::name(call.method);
    if (call.method==Session::Method::tracker) {
        attribute(node,"method","alive");
        attribute(node,"hardid",identity.fields[1]);
        attribute(node,"softid",identity.fields[2]);
        attribute(node,"accountid",identity.fields[3]);
        if (call.agree) attribute(node,"agree","1");
        if (call.ecflag) attribute(node,"ecflag","1");
    } else {
        attribute(node,"method","get");
    }
    return document.encode();
}
} // namespace

const char *Ea3CabinetSession::name(Method m) {
    switch (m) {
    case Method::tracker: return "pcbtracker";
    case Method::message: return "message";
    }
    throw Error("Invalid EA3 cabinet operation");
}
std::optional<std::string> Ea3CabinetSession::target(const std::string &approved,
                                                     const Ea3ServiceList::Endpoint &ep,Method m) {
    const auto base=origin(approved);
    if (!ep.address || base.empty()) return {};
    try {
        const auto server=parseEa3ServiceUrl(base);
        const auto protocol=lower(server.protocol);
        if ((protocol!="http" && protocol!="https") || protocol!=lower(ep.protocol) ||
            lower(server.host)!=lower(ep.host) || server.port!=ep.port) return {};
    } catch (const Error &) { return {}; }
    if (!safePath(ep.path)) return {};
    auto path=ep.path;
    if (path.back()=='+') {
        path.pop_back();
        path+=name(m);
    }
    if (path.size()>=176) return {};
    return base+path;
}

Ea3CabinetSession::Sender Ea3CabinetSession::authorize(std::string approved,
        std::array<std::string,4> identifiers,std::shared_ptr<NetworkTransport> transport) {
    const auto base=origin(approved);
    if (!transport || base.empty()) throw Error("Invalid cabinet test destination");
    const auto parsed=parseEa3ServiceUrl(base);
    if (lower(parsed.protocol)!="https" && lower(parsed.protocol)!="http")
        throw Error("Unsupported cabinet test destination");
    auto identity=std::make_shared<Identity>();
    identity->fields=std::move(identifiers);
    for (size_t i=0;i<identity->fields.size();++i)
        if (!valid(identity->fields[i],i==0)) throw Error("Invalid test cabinet fields");
    return [identity,base,transport=std::move(transport)](const Call &call,const std::atomic_bool &stop) {
        if (stop.load() || origin(call.url)!=base || !safePath(std::string_view(call.url).substr(base.size())) ||
            call.model.empty() || call.tag.size()>8 || call.model.size()>47)
            throw Error("Cabinet session cannot use this endpoint");
        NetworkRequest request{call.url,packet(call,*identity),call.deadline,identity->fields.front()};
        return transport->send(request,stop);
    };
}

Ea3CabinetSession::Reply Ea3CabinetSession::exchange(const Sender &send,const Call &call,
                                                     const DecodeXml &xml,const std::atomic_bool &cancelled) {
    Reply result;
    if (!send || cancelled.load() || Clock::now()>=call.deadline) return result;
    NetworkResponse response;
    try {
        result.attempted=true;
        response=send(call,cancelled);
    } catch (...) {
        // Never forward a transport exception, URL, header or payload to diagnostics.
        result.fields.result=-11;
        return result;
    }
    if (cancelled.load() || Clock::now()>=call.deadline) {
        result.fields.result=-11;
        return result;
    }
    const auto code=response.status;
    if (code<100 || code>599) {
        result.fields.result=-11;
        return result;
    }
    result.httpStatus=code;
    if (code!=200) {
        result.fields={-11,2000u+unsigned(code),0,0,0};
        return result;
    }
    result.fields.result=-16;
    if (response.body.empty() || response.body.size()>256*1024) return result;
    try {
        if (response.body.front()==0xa0)
            result.document=PropertyDocument::decode(response.body);
        else if (xml)
            result.document=xml(response.body);
        else return result;
        result.fields=ea3response::inspect(result.document.root,name(call.method));
    } catch (...) { result.fields={-16,0,0,0,0}; }
    if (cancelled.load() || Clock::now()>=call.deadline)
        result.fields={-11,0,0,0,0};
    return result;
}
} // namespace rb
