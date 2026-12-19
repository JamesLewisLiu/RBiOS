#include "rb/AvsStandardServices.hpp"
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
    size_t text = 576, nodes = 3320 - 48;
    const auto store = [&](std::string_view value) {
        const size_t bytes = (value.size() + 1 + 7) & ~size_t(7);
        if (text > nodes || bytes > nodes - text) throw std::runtime_error("AVS environment exhausted");
        auto *start = storage_.get() + text;
        std::memcpy(start, value.data(), value.size());
        text += bytes;
        return start;
    };
    const auto child = [&](Property &parent, const char *name) -> Property & {
        if (nodes < text + 48) throw std::runtime_error("AVS environment node storage exhausted");
        nodes -= 48;
        parent.children.emplace_back();
        auto &node = parent.children.back();
        node.name = reinterpret_cast<const char *>(store(name));
        return node;
    };
    auto &avs = child(child(root_, "env"), "avs2");
    const auto field = [&](const char *name, std::string_view value) {
        auto &node = child(avs, name);
        node.type = 11;
        auto *bytes = store(value);
        node.value.assign(bytes, bytes + value.size() + 1);
    };
    field("build", "2012-10-09 16:24:25+9");
    field("version", "2.15.8");
    field("revision", "r6631");
    field("platform", "win32"); // Original environment data, not the native platform name.
    field("product_mode", product ? "1" : "0");
}
} // namespace rb
