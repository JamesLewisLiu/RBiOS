#include "rb/AvsStandardServices.hpp"
#include <algorithm>
#include <cstring>
#include <string_view>

namespace rb {
AvsStandardStreams::AvsStandardStreams(AvsDescriptors &descriptors, AvsBlockHeap &heap,
                                       std::array<std::FILE *, 3> handles)
    : descriptors_(descriptors), filesystem_(heap.reservePrivate(24)), mount_(heap.reservePrivate(2 + 8)) {
    // 100436B0 uses static records, NOT the general mount/file pools. Its
    // built-in init and mount callbacks both resolve to 100514E0 (no-op).
    try {
        for (size_t i = 0; i < streams_.size(); ++i) {
            auto &stream = streams_[i];
            stream.work = heap.reservePrivate(268 + 16);
            if (!handles[i]) throw std::runtime_error("AVS standard stream is unavailable");
            stream.handle = handles[i];
            stream.mode = i == 0 ? 1 : 2;
            uintptr_t current = 0;
            const auto token = firstToken + uint32_t(i);
            if (!descriptors_.lookup(token, &current) || current ||
                !descriptors_.replace(token, close, reinterpret_cast<uintptr_t>(&stream)))
                throw std::runtime_error("AVS standard stream descriptor is unavailable");
        }
    } catch (...) { detach(); throw; }
}
const AvsStandardStreams::Stream *AvsStandardStreams::lookup(uint32_t token) const {
    if (token - firstToken >= streams_.size()) return nullptr;
    const auto &stream = streams_[token - firstToken];
    uintptr_t payload = 0;
    if (!stream.handle || !descriptors_.lookup(token, &payload) ||
        payload != reinterpret_cast<uintptr_t>(&stream)) return nullptr;
    return &stream;
}
int32_t AvsStandardStreams::close(uintptr_t payload) {
    auto &stream = *reinterpret_cast<Stream *>(payload);
    stream.handle = nullptr;
    stream.work.reset();
    return 0;
}
void AvsStandardStreams::detach() {
    for (size_t i = 0; i < streams_.size(); ++i) {
        const auto token = firstToken + uint32_t(i);
        uintptr_t payload = 0;
        if (descriptors_.lookup(token, &payload) && payload == reinterpret_cast<uintptr_t>(&streams_[i]))
            descriptors_.replace(token, nullptr, 0);
    }
}
AvsStandardStreams::~AvsStandardStreams() { detach(); }

AvsBootEnvironment::AvsBootEnvironment(AvsBlockHeap &heap, bool product)
    : storage_(heap.reservePrivate(3320)) {
    // 10005FE0 / 1000B08C: flags 7, 576-byte property control, 48-byte
    // node slots growing down, strings growing up. Keep native Property owners;
    // this is the bounded initial tree, not a general property allocator.
    constexpr uint32_t flags = 7;
    std::memcpy(storage_.get() + 560, &flags, sizeof(flags));
    root_.children.emplace_back().name = "env";
    nodes_ -= 48;
    std::memcpy(storage_.get() + text_, "env", 4);
    text_ += 8;
    addString("avs2", "build", "2012-10-09 16:24:25+9");
    addString("avs2", "version", "2.15.8");
    addString("avs2", "revision", "r6631");
    addString("avs2", "platform", "win32");
    addString("avs2", "product_mode", product ? "1" : "0");
}
void AvsBootEnvironment::addString(std::string_view group, std::string_view key, std::string_view value) {
    if (group.empty() || key.empty() || group.find_first_of("/@#") != group.npos ||
        key.find_first_of("/@#") != key.npos || group.find('\0') != group.npos ||
        key.find('\0') != key.npos || value.find('\0') != value.npos)
        throw Error("Invalid AVS environment string");
    auto &groups = root_.children.front().children;
    auto found = std::find_if(groups.begin(), groups.end(), [&](const auto &g) {return g.name == group;});
    const bool create = found == groups.end();
    if (!create && found->child(std::string(key))) throw Error("AVS environment key already exists");
    const auto extent = [](std::string_view v) {
        if (v.size() >= 3320) throw Error("AVS environment string too large");
        return (v.size() + 8) & ~size_t(7);
    };
    const auto bytes = (create ? extent(group) + 48 : 0) + extent(key) + extent(value) + 48;
    if (text_ > nodes_ || bytes > nodes_ - text_) throw Error("AVS environment exhausted");
    const auto store = [&](std::string_view v) {
        auto *ptr = storage_.get() + text_;
        if (!v.empty()) std::memcpy(ptr, v.data(), v.size());
        ptr[v.size()] = 0;
        text_ += extent(v);
    };
    if (create) {
        groups.emplace_back().name = group;
        found = groups.end() - 1;
        store(group);
        nodes_ -= 48;
    }
    auto &entry = found->children.emplace_back();
    entry.name = key;
    entry.type = 11;
    entry.value.assign(value.begin(),value.end());
    entry.value.push_back(0);
    store(key); store(value);
    nodes_ -= 48;
}
void AvsBootEnvironment::setProfileString(std::string_view key, std::string_view value) {
    for (auto &group : root_.children.front().children) {
        if (group.name != "profile") continue;
        for (auto &node : group.children) {
            if (node.name != key) continue;
            if (node.type != 11 || value.find('\0') != value.npos || value.size() >= 3320)
                throw Error("Invalid AVS environment replacement");
            if (node.string() == value) return;
            const size_t bytes = (value.size()+8) & ~size_t(7);
            if (text_ > nodes_ || bytes > nodes_ - text_) throw Error("AVS environment exhausted");
            Bytes updated(value.begin(),value.end());
            updated.push_back(0);
            std::memcpy(storage_.get()+text_,updated.data(),updated.size());
            text_ += bytes;
            node.value = std::move(updated);
            return;
        }
    }
    addString("profile",key,value);
}
} // namespace rb
