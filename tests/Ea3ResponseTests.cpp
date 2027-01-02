#include "PropertyWire.hpp"
#include "rb/Ea3Response.hpp"
#include <iostream>

namespace {
using namespace rb;
using ea3response::inspect;
using ea3response::Result;

#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x))                                                                                  \
            throw rb::Error("EA3 response test line " + std::to_string(__LINE__));                 \
    } while (false)

constexpr Result invalid{-10, 0, 0, 0, 0};

bool same(Result a, Result b) {
    return a.result == b.result && a.transport == b.transport && a.status == b.status &&
           a.auxiliary == b.auxiliary && a.lifetime == b.lifetime;
}

Property response() {
    Property root;
    root.name = "response";
    root.children.emplace_back().name = "echo";
    return root;
}

void precedence() {
    auto root = response();
    auto &child = root.children.front();
    CHECK(same(inspect(root, "echo"), {}));
    root.attributes["expire"] = {'9'};
    CHECK(same(inspect(root, "echo"), {}));
    root.attributes["fault"] = {'4', '2', 0};
    child.attributes["fault"] = {'7'};
    child.attributes["status"] = {'1', '2', '8', 0};
    child.attributes["expire"] = {'3', '6', '0', '0'};
    CHECK(same(inspect(root, "echo"), {-17, 0, 0, 42, 0}));
    root.attributes["fault"] = {'0'};
    CHECK(same(inspect(root, "echo"), {-17, 0, 0, 7, 0}));
    child.attributes["fault"] = {'0', 0};
    CHECK(same(inspect(root, "echo"), {-18, 0, 128, 0, 0}));
    child.attributes["status"] = {'0', 0};
    CHECK(same(inspect(root, "echo"), {0, 0, 0, 0, 3600}));
    root.children.clear();
    CHECK(same(inspect(root, "echo"), invalid));
    root.attributes["fault"] = {'1'};
    CHECK(same(inspect(root, "echo"), {-17, 0, 0, 1, 0}));
    root.name = "other";
    CHECK(same(inspect(root, "echo"), invalid));
}

void envelope() {
    auto root = response();
    CHECK(same(inspect(root, "Echo"), invalid));
    for (const auto &name : {std::string(), std::string("a.b"), std::string("echo\0x", 6)}) {
        root.children.front().name = name;
        CHECK(same(inspect(root, name), invalid));
    }
    root = response();
    root.children.emplace_back().name = "echo";
    CHECK(same(inspect(root, "echo"), invalid));
    root.children.back().name = "other";
    CHECK(same(inspect(root, "echo"), invalid));
    CHECK(same(inspect(root, "other"), invalid));
    root = response();
    for (auto *node : {&root, &root.children.front()}) {
        node->type = 11;
        CHECK(same(inspect(root, "echo"), invalid));
        node->type = 1;
        node->array = true;
        CHECK(same(inspect(root, "echo"), invalid));
        node->array = false;
        node->value = {0};
        CHECK(same(inspect(root, "echo"), invalid));
        node->value.clear();
        node->attributes[std::string("fault\0x", 7)] = {'1'};
        CHECK(same(inspect(root, "echo"), invalid));
        node->attributes.clear();
        node->attributes["other"] = {'a', 0, 'b'};
        CHECK(same(inspect(root, "echo"), invalid));
        node->attributes.clear();
    }
    // Root status cannot supply a method-specific error or authorize success.
    for (const auto &status : {Bytes{'1'}, Bytes{'0', '0'}, Bytes{'0', 0, 0}, Bytes{}}) {
        root.attributes["status"] = status;
        CHECK(same(inspect(root, "echo"), invalid));
    }
    root.attributes["status"] = {'0', 0};
    CHECK(same(inspect(root, "echo"), {}));
}

void numbers() {
    const std::vector<Bytes> malformed{{},
                                       {0},
                                       {'0', 0, '1'},
                                       {'0', 0, 0},
                                       {'0', ' '},
                                       {' ', '0'},
                                       {'+', '0'},
                                       {'-', '1'},
                                       {'0', 'x', '1'},
                                       {'0', 'a'},
                                       {0xff},
                                       {'4', '2', '9', '4', '9', '6', '7', '2', '9', '6'},
                                       Bytes(32, '0')};
    auto root = response();
    auto &attrs = root.children.front().attributes;
    root.attributes["fault"] = {'0'};
    attrs = {{"fault", {'0'}}, {"status", {'0'}}, {"expire", {'0'}}};
    for (auto *field :
         {&root.attributes["fault"], &attrs["fault"], &attrs["status"], &attrs["expire"]}) {
        for (const auto &value : malformed) {
            *field = value;
            CHECK(same(inspect(root, "echo"), invalid));
        }
        *field = {'0'};
    }
    const std::string maximum = "4294967295";
    attrs["expire"] = Bytes(maximum.begin(), maximum.end());
    CHECK(same(inspect(root, "echo"), {0, 0, 0, 0, UINT32_MAX}));
    attrs["status"] = attrs["expire"];
    CHECK(same(inspect(root, "echo"), {-18, 0, UINT32_MAX, 0, 0}));
    attrs["fault"] = attrs["expire"];
    CHECK(same(inspect(root, "echo"), {-17, 0, 0, UINT32_MAX, 0}));
}

void decoded() {
    AvsXmlPropertyBuilder xml(0x80, false);
    xml.begin("response", {{"status", {'0'}}});
    Bytes padded(30, '0');
    padded.push_back('8');
    xml.begin("Test_2", {{"fault", {'0'}}, {"status", {'0', '0'}}, {"expire", padded}});
    xml.begin("item", {{"status", {'1'}}});
    xml.end("item");
    xml.end("Test_2");
    xml.end("response");
    const auto document = xml.finish();
    CHECK(same(inspect(document.root, "Test_2"), {0, 0, 0, 0, 8}));
    const auto binary = PropertyDocument::decode(document.encode());
    CHECK(same(inspect(binary.root, "Test_2"), {0, 0, 0, 0, 8}));
}

void batch() {
    std::string expected, hex;
    while (std::cin >> expected) {
        CHECK(std::cin >> hex);
        const auto document = PropertyDocument::decode(property_wire::unhex(hex));
        const auto r = inspect(document.root, expected);
        std::cout << r.result << ' ' << r.transport << ' ' << r.status << ' ' << r.auxiliary << ' '
                  << r.lifetime << '\n';
    }
}
} // namespace

int main(int argc, char **argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--batch") {
            batch();
            return 0;
        }
        CHECK(argc == 1);
        precedence();
        envelope();
        numbers();
        decoded();
        std::cout << "PASS EA3 response envelope, faults, status and expiry\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
