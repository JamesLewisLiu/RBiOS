#include "PropertyWire.hpp"
#include "rb/Ea3Discovery.hpp"
#include <iostream>
#include <string_view>

namespace {
using namespace rb;
using Clock = std::chrono::steady_clock;
using Result = Ea3Discovery::Result;
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x))                                                                                  \
            throw Error("Discovery test at " + std::to_string(__LINE__));                          \
    } while (false)

Bytes bytes(std::string_view text) {
    return {text.begin(), text.end()};
}
Property node(std::string name) {
    Property result;
    result.name = std::move(name);
    return result;
}
Property item(std::string_view name, std::string_view url) {
    auto result = node("item");
    result.attributes["name"] = bytes(name);
    result.attributes["url"] = bytes(url);
    return result;
}
PropertyDocument list() {
    PropertyDocument document;
    document.root = node("response");
    auto services = node("services");
    services.children.push_back(item("local2", "https://service.invalid:8443/first/"));
    document.root.children.push_back(std::move(services));
    return document;
}
struct Mock final : NetworkTransport {
    unsigned calls = 0;
    NetworkRequest request;
    NetworkResponse response{200, list().encode()};
    const std::atomic_bool *flag = nullptr;
    Clock::time_point started;
    std::function<void()> duringSend;
    NetworkResponse send(const NetworkRequest &input, const std::atomic_bool &cancel) override {
        ++calls;
        started = Clock::now();
        request = input;
        flag = &cancel;
        if (duringSend)
            duringSend();
        return response;
    }
};
struct Rig {
    std::shared_ptr<Mock> mock = std::make_shared<Mock>();
    Ea3Discovery discovery;
    Rig() {
        discovery.endpoint = "https://discovery.invalid:8443/Prefix/%2F/services/";
        discovery.cancelled = std::make_shared<std::atomic_bool>(false);
        discovery.transport = mock;
    }
    Result fetch() {
        const auto calls = mock->calls;
        auto result = discovery.fetch();
        CHECK(mock->calls == calls + 1);
        CHECK(mock->request.endpoint == discovery.endpoint);
        CHECK(mock->flag == discovery.cancelled.get());
        CHECK(mock->request.deadline > mock->started &&
              mock->request.deadline <= mock->started + std::chrono::seconds(6));
        CHECK(
            mock->request.body ==
            bytes("<?xml version=\"1.0\" encoding=\"UTF-8\"?><call model=\"MBR:J:A:A:2019121100\">"
                  "<services method=\"get\"/></call>"));
        return result;
    }
};
void rejected(const Result &result) {
    CHECK(!result.success && !result.directPeerIPv4 && result.items.empty() && !result.summary.empty());
    CHECK(result.summary.find(".invalid") == std::string::npos);
    CHECK(result.summary.find("PRIVATE") == std::string::npos);
}
void requests() {
    Rig r;
    Ea3Discovery missing;
    rejected(missing.fetch());
    missing.endpoint = r.discovery.endpoint;
    missing.cancelled = r.discovery.cancelled;
    rejected(missing.fetch());
    missing.transport = r.mock;
    missing.cancelled.reset();
    rejected(missing.fetch());
    const auto endpoint = r.discovery.endpoint;
    for (const auto *bad : {"", "ftp://site.invalid/", "https://", "http:///path",
                            "http://PRIVATE@site.invalid/", "http://site.invalid/a\r\n"}) {
        r.discovery.endpoint = bad;
        rejected(r.discovery.fetch());
    }
    r.discovery.endpoint = endpoint;
    r.discovery.cancelled->store(true);
    rejected(r.discovery.fetch());
    CHECK(!r.mock->calls);
    r.discovery.cancelled->store(false);
    const auto first = r.fetch();
    CHECK(first.success && first.items.size() == 1 && first.items[0].first == "local2");
    CHECK(first.items[0].second == "https://service.invalid:8443/first/");
    CHECK(first.summary == "1 service received.");
    r.discovery.endpoint = "HTTPS://Discovery.invalid/Exact/Path";
    CHECK(r.fetch().success);

    r.discovery.endpoint = "http://192.168.1.10:8111";
    auto document = list();
    auto &services = document.root.children.front();
    document.root.attributes["status"] = {'0'};
    services.attributes["status"] = {'0', 0};
    services.attributes["expire"] = bytes("600");
    services.children.push_back(item("facility.c", "http://options.invalid/?v=3"));
    services.children.push_back(item("lobby2", "https://lobby.invalid"));
    services.children.push_back(item("shop", "https://192.0.2.1/"));
    for (auto &attribute : services.children.front().attributes)
        attribute.second.push_back(0);
    r.mock->response = {201, document.encode(), 0x110200c0};
    unsigned xmlCalls = 0;
    r.discovery.decodeXml = [&](const Bytes &) {
        ++xmlCalls;
        return PropertyDocument{};
    };
    const auto second = r.fetch();
    CHECK(second.success && second.items.size() == 4 && !xmlCalls);
    CHECK(second.directPeerIPv4==0x110200c0);
    r.mock->response.status=503;
    rejected(r.fetch());
    CHECK(second.items[0] == first.items[0] && second.items[1].first == "facility.c");
    CHECK(second.items[1].second == "http://options.invalid/?v=3");
    CHECK(second.items[2].second == "https://lobby.invalid" &&
          second.summary == "4 services received.");
    CHECK(second.items[3].second == "https://192.0.2.1/");
}
void lanServices() {
    Rig r;
    r.discovery.endpoint = "http://10.9.0.19:18083";
    const std::vector<std::pair<std::string, std::string>> expected = {
        {"local2", "http://10.9.0.19:18083/core/"},
        {"ntp", "ntp://clock.local:123/"},
        {"lobby2", "udp://10.9.0.19:5730"},
        {"facility", "http://localhost:18083/facility/"},
        {"shop", "http://127.0.0.1:18083/shop/"},
        {"info", "https://cabinet.local/info/"},
    };
    // Both envelopes omit status. The transport and XML decoder are in-memory fixtures.
    PropertyDocument doc;
    doc.root = node("response");
    auto &services = doc.root.children.emplace_back(node("services"));
    std::string xml = "<response><services>";
    for (const auto &[name, url] : expected) {
        services.children.push_back(item(name, url));
        xml += "<item name=\"" + name + "\" url=\"" + url + "\"/>";
    }
    xml += "</services></response>";
    const auto payload = bytes(xml);
    r.mock->response.body = payload;
    unsigned decodes = 0;
    r.discovery.decodeXml = [&](const Bytes &input) {
        ++decodes;
        return input == payload ? doc : PropertyDocument{};
    };
    const auto text = r.fetch();
    CHECK(text.success && text.items == expected && text.summary == "6 services received.");
    CHECK(decodes == 1 && r.mock->calls == 1);
    r.mock->response.body = doc.encode();
    const auto binary = r.fetch();
    CHECK(binary.success && binary.items == expected && binary.summary == text.summary);
    CHECK(decodes == 1 && r.mock->calls == 2);
}
void xml() {
    Rig r;
    const auto xml = bytes("\xef\xbb\xbf<?xml version=\"1.0\"?>\r\n<!-- header -->"
                           "<response><services status=\"0\"><item name=\"local2\" "
                           "url=\"https://service.invalid:8443/first/\"/></services></response>");
    r.mock->response.body = xml;
    rejected(r.fetch()); // No XML decoder installed.
    Bytes received;
    unsigned calls = 0;
    r.discovery.decodeXml = [&](const Bytes &input) {
        ++calls;
        received = input;
        auto doc = list();
        doc.root.children.front().attributes["status"] = {'0', 0};
        return doc;
    };
    CHECK(r.fetch().success && calls == 1 && received == xml);
    r.mock->response.body.resize(256 * 1024, ' ');
    CHECK(r.fetch().success && calls == 2 && received == r.mock->response.body);
    r.mock->response.body.push_back(' ');
    rejected(r.fetch());
    for (const auto *bad :
         {"", "  \t", "PRIVATE", "<html>PRIVATE</html>", "<?xml version=\"1.0\"?><HTML/>",
          "<!DOCTYPE html><html/>", "<responseError/>", "<!DOCTYPE response><response/>"}) {
        r.mock->response.body = bytes(bad);
        rejected(r.fetch());
    }
    r.mock->response.body = xml;
    r.mock->response.body.push_back(0);
    rejected(r.fetch());
    r.mock->response.body = {0xa0, 0x42, 0x80};
    rejected(r.fetch());
    CHECK(calls == 2);
    r.mock->response.body = bytes("<response>");
    r.discovery.decodeXml = [](const Bytes &) -> PropertyDocument { throw Error("PRIVATE"); };
    rejected(r.fetch());
    r.mock->response.body = xml;
    r.mock->response.status = 503;
    const auto httpFailure = r.fetch();
    rejected(httpFailure);
    CHECK(calls == 2 && httpFailure.summary.find("503") != std::string::npos);
    r.mock->response.status = 200;
    r.discovery.decodeXml = [&](const Bytes &) {
        r.discovery.cancelled->store(true);
        return list();
    };
    rejected(r.fetch());
}
void failures() {
    Rig r;
    for (int status : {0, 101, 302, 307, 401, 404, 500, 503}) {
        r.mock->response.status = status;
        rejected(r.fetch());
    }
    r.mock->response.status = 200;
    for (auto failure :
         {NetworkFailure::disabled, NetworkFailure::cancelled, NetworkFailure::timeout,
          NetworkFailure::http, NetworkFailure::protocol, NetworkFailure::unavailable}) {
        r.mock->duringSend = [failure] { throw NetworkError(failure, "PRIVATE"); };
        const auto result = r.fetch();
        rejected(result);
        if (failure == NetworkFailure::timeout)
            CHECK(result.summary.find("timed out") != std::string::npos);
        if (failure == NetworkFailure::cancelled)
            CHECK(result.summary.find("cancelled") != std::string::npos);
    }
    r.mock->duringSend = [] { throw Error("PRIVATE"); };
    rejected(r.fetch());
    r.mock->duringSend = [&] { r.discovery.cancelled->store(true); };
    rejected(r.fetch());
}
void malformedLists() {
    Rig r;
    const auto reject = [&](const PropertyDocument &d) {
        r.mock->response.body = d.encode();
        rejected(r.fetch());
    };
    auto d = list();
    d.root.attributes["fault"]=bytes("1");
    reject(d);
    d=list();
    d.root.children.front().attributes["fault"]=bytes("500");
    reject(d);
    d=list();
    d.root.name = "html";
    reject(d);
    d = list();
    d.root.children.clear();
    reject(d);
    d = list();
    d.root.children.push_back(node("services"));
    reject(d);
    d = list();
    auto &services = d.root.children.front();
    services.children.clear();
    reject(d);
    services.attributes["status"] = {'0', 0};
    reject(d);
    for (const Bytes &status : {Bytes{}, Bytes{0}, bytes("1"), bytes("PRIVATE"), bytes("0 "),
                                Bytes{'0', 0, '1'}, Bytes{'0', 0, 0}}) {
        auto bad = list();
        bad.root.attributes["status"] = status;
        reject(bad);
        bad.root.attributes["status"] = {'0', 0};
        bad.root.children.front().attributes["status"] = status;
        reject(bad);
    }
    auto valid = item("facility", "http://facility.invalid/");
    const auto badSecond = [&](const Property &bad) {
        auto doc = list();
        doc.root.children.front().children.push_back(bad);
        reject(doc); // Do not return the first, valid item on partial failure.
    };
    for (const auto *name : {"", "PRIVATE NAME", "item/", "..", "name..c", "x\n", "x@y"})
        badSecond(item(name, "https://service.invalid/"));
    for (const auto *url : {"", "relative", "https:///path", "http://host.invalid:65536/",
                            "http://PRIVATE@host.invalid/", "http://host.invalid/#x",
                            "https://host.invalid/path\n", "udp://10.9.0.19:bad/", "ntp://"})
        badSecond(item("facility", url));
    for (const auto *key : {"name", "url"}) {
        auto bad = valid;
        bad.attributes.erase(key);
        badSecond(bad);
        bad = valid;
        bad.attributes[key].insert(bad.attributes[key].end(), {0, 'x', 0});
        badSecond(bad);
    }
    auto bad = valid;
    bad.name = "error";
    badSecond(bad);
    bad = valid;
    bad.children.push_back(node("error"));
    badSecond(bad);
    bad = valid;
    bad.type = 11;
    bad.value = bytes("PRIVATE");
    badSecond(bad);
}
} // namespace

int main(int argc, char **argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--reply") {
            // Accept XML token streams on stdin only. The host never follows
            // an advertised address and prints no server-provided strings.
            Rig r;
            r.mock->response.body = bytes("<response/>");
            r.discovery.decodeXml = [](const Bytes &) { return property_wire::document(true); };
            const auto result = r.fetch();
            CHECK(result.success);
            std::cout << result.items.size() << '\n';
            return 0;
        }
        CHECK(argc == 1);
        requests();
        lanServices();
        xml();
        failures();
        malformedLists();
        std::cout << "PASS mock EA3 discovery, responses, cancellation and failure handling\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
