#pragma once
#include "rb/AvsXmlProperty.hpp"
#include <iostream>
#include <string_view>

namespace property_wire {
using namespace rb;
inline void read(std::istream &stream) {
    if (!stream)
        throw Error("Incomplete XML event fixture");
}
inline Bytes unhex(const std::string &s) {
    Bytes out;
    if (s != "-")
        for (size_t i = 0; i < s.size(); i += 2)
            out.push_back(uint8_t(std::stoul(s.substr(i, 2), nullptr, 16)));
    return out;
}
inline std::string hex(std::string_view data) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string out;
    for (unsigned char c : data) {
        out += digits[c >> 4];
        out += digits[c & 15];
    }
    return out.empty() ? "-" : out;
}
inline PropertyDocument document(bool duplicates) {
    unsigned encoding;
    read(std::cin >> encoding);
    AvsXmlPropertyBuilder builder(uint8_t(encoding), duplicates);
    std::string op, tag, value;
    while (std::cin >> op && op != "X") {
        if (op == "B") {
            unsigned n;
            read(std::cin >> tag >> n);
            std::vector<std::pair<std::string, Bytes>> attributes;
            for (unsigned i = 0; i < n; ++i) {
                std::string key;
                read(std::cin >> key >> value);
                attributes.emplace_back(key, unhex(value));
            }
            builder.begin(tag, attributes);
        } else if (op == "T") {
            read(std::cin >> value);
            builder.text(unhex(value));
        } else if (op == "E") {
            read(std::cin >> tag);
            builder.end(tag);
        } else
            throw Error("Invalid event stream");
    }
    return builder.finish();
}
} // namespace property_wire
