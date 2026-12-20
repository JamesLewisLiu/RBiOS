#include "rb/AvsImageFilesystem.hpp"
#include <algorithm>
#include <mutex>

namespace rb {
namespace {
constexpr int32_t error(uint32_t code) {
    return int32_t(0x80070000u | code);
}
constexpr std::string_view escaped = " $+-.:@~";
bool digit(char c) {
    return c >= '0' && c <= '9';
}
// 100239FC and the 1006B6C0 translation table. Prefix decimal starts in
// every component, double literal underscores and escape punctuation.
int32_t innerPath(std::string_view path, std::string &out) {
    bool start = true;
    if (path.empty() || path.front() != '/')
        return error(22);
    for (char c : path.substr(1)) {
        const auto at = escaped.find(c);
        if (at != std::string_view::npos) {
            out += '_';
            out += char('A' + at);
        } else {
            if (c == '_' || (start && digit(c)))
                out += '_';
            else if (c != '/' && !digit(c) && !(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z'))
                return error(22);
            out += c;
        }
        if (out.size() >= 255)
            return error(36);
        start = c == '/';
    }
    return 0;
}
} // namespace
std::string AvsImageFilesystem::memberPath(std::string_view key) {
    std::string path = "/";
    for (size_t i = 0; i < key.size(); ++i) {
        char c = key[i];
        if (c == '_') {
            if (++i == key.size())
                throw Error("Incomplete imagefs escape");
            c = key[i];
            if (c >= 'A' && c <= 'H')
                c = escaped[c - 'A'];
            else if (c != '_' && !digit(c))
                throw Error("Unknown imagefs escape");
        }
        path += c;
    }
    std::string roundTrip;
    if (innerPath(path, roundTrip) < 0 || roundTrip != key)
        throw Error("Noncanonical imagefs path");
    return path;
}
AvsImageFilesystem::AvsImageFilesystem(AvsDescriptors &d, AvsMutexes &m)
    : guard_(d, m, "imagefs") {}
int32_t AvsImageFilesystem::mount(AvsMountRegistry &registry, const std::string &device,
                                  AvsBlockHeap &heap) {
    // 10023B90 -> 10023F60 -> 10024330 -> 10024390. The digest covers
    // the padded manifest, not just the KBinXML node and data streams.
    const auto result = registry.open(device, source_, 1, 0644);
    if (result < 0)
        return result;
    AvsFileStat file;
    Bytes header(20);
    if (!source_->stat(file) || file.type != 2 || source_->read(header.data(), 20) != 20)
        return error(5);
    Reader r(header);
    if (r.be32() != 0x6cad8f89)
        return error(5);
    const auto version = r.be16();
    if ((r.be16() ^ version) != 0xffff)
        return error(5);
    const auto timestamp = int32_t(r.be32());
    const auto workspace = r.be32(), base = r.be32();
    const uint32_t prefix = (version & 2) ? 36 : 20;
    if (base <= prefix || base > file.size || base - prefix > heap.geometry().payloadBytes ||
        !workspace || workspace > INT32_MAX)
        return error(5);
    std::array<uint8_t, 16> digest{};
    if ((version & 2) && source_->read(digest.data(), 16) != 16)
        return error(5);
    tree_ = AvsBlockHeap::Lease(static_cast<uint8_t *>(heap.allocatePrivate(int32_t(workspace))),
                                AvsBlockHeap::Free{&heap});
    if (!tree_)
        return error(12);
    Bytes manifest(base - prefix);
    if (source_->read(manifest.data(), uint32_t(manifest.size())) != int32_t(manifest.size()) ||
        ((version & 2) && digest != legacyMd5Bytes(manifest)))
        return error(5);
    const auto doc = PropertyDocument::decode(manifest);
    if (doc.root.name != "imgfs")
        return error(5);
    if (doc.root.child("_super_"))
        return error(95);
    nodes_.emplace("", Node{0, 0, timestamp, true});
    // 100233D0: directory, timed directory, offset/size and timed file.
    const auto walk = [&](auto &self, const Property &parent,
                          const std::string &prefix) -> int32_t {
        for (const auto &child : parent.children) {
            if (child.name == "_info_")
                continue;
            if (child.name.empty() || child.name.find_first_of("/\\") != std::string::npos ||
                child.name.find('\0') != std::string::npos || child.array)
                return error(5);
            const auto path = prefix + child.name;
            if (path.size() >= 255)
                return error(36);
            const bool dir = child.type == 1 || child.type == 6;
            Node node{0, 0, timestamp, dir};
            if (dir) {
                if (child.type == 6)
                    node.timestamp = int32_t(Reader(child.value).be32());
                const auto rc = self(self, child, path + "/");
                if (rc < 0)
                    return rc;
            } else {
                if (child.type != 20 && child.type != 30)
                    return error(5);
                if (auto *index = child.child("i")) {
                    if (index->type != 3 || index->value.size() != 1 || index->value[0] >= 8)
                        return error(5);
                    if (index->value[0])
                        return error(95);
                }
                Reader data(child.value);
                auto offset = data.be32();
                node.size = data.be32();
                if (child.type == 30)
                    node.timestamp = int32_t(data.be32());
                if (uint64_t(base) + offset + node.size > std::min<uint64_t>(file.size, INT32_MAX))
                    return error(5);
                node.offset = base + offset;
                entries_.push_back({path, node.offset, node.size});
            }
            if (!nodes_.emplace(path, node).second)
                return error(5);
        }
        return 0;
    };
    return walk(walk, doc.root, "");
}
int32_t AvsImageFilesystem::open(std::string_view suffix, uint32_t flags,
                                 std::unique_ptr<AvsImageFile> &out) {
    if ((flags & 3) != 1)
        return error((flags & 3) ? 95 : 22);
    std::string key;
    auto result = innerPath(suffix, key);
    if (result < 0)
        return result;
    auto it = nodes_.find(key);
    if (it == nodes_.end())
        return error(2);
    if (it->second.directory)
        return error(21);
    out = std::make_unique<AvsImageFile>(*this, it->second);
    return 0;
}
AvsImageFile::AvsImageFile(AvsImageFilesystem &image, const AvsImageFilesystem::Node &node)
    : image_(image), node_(node) {}
int32_t AvsImageFile::read(const AvsReadBuffer *buffers, size_t count) {
    // 1002367C serializes seek + clipped scatter read on the common source.
    std::lock_guard<AvsServiceMutex> lock(image_.guard_);
    if (position_ >= node_.size)
        return 0;
    auto rc = image_.source_->seek(node_.offset + position_, 0);
    if (rc < 0)
        return int32_t(rc);
    uint32_t total = 0;
    for (size_t i = 0; i < count && total < node_.size - position_; ++i) {
        auto length = std::min(buffers[i].size, node_.size - position_ - total);
        auto n = image_.source_->read(buffers[i].data, length);
        if (n < 0)
            return n;
        total += uint32_t(n);
        if (uint32_t(n) < length)
            break;
    }
    position_ += total;
    return int32_t(total);
}
int64_t AvsImageFile::seek(int64_t offset, int origin) {
    std::lock_guard<AvsServiceMutex> lock(image_.guard_);
    if (origin < 0 || origin > 2)
        return error(22);
    const auto next = int32_t(uint32_t(offset) + (origin == 2   ? node_.size
                                                  : origin == 1 ? position_
                                                                : 0));
    if (next < 0)
        return error(22);
    return position_ = uint32_t(next);
}
bool AvsImageFile::stat(AvsFileStat &out) const {
    // 100235B0 sign-extends the stored time without a unit conversion.
    out = {node_.timestamp, node_.timestamp, node_.timestamp, 1, node_.size, 2, 0444};
    return true;
}
} // namespace rb
