#include "rb/Assets.hpp"
#include "rb/Ea3Share.hpp"
#include <algorithm>
#include <filesystem>

namespace rb {
namespace {
// AVS export 260, reflected CRC-16. The two checksum words are excluded.
uint16_t headerCrc(const Bytes &header) {
    uint16_t crc = 0xffff;
    for (size_t i = 0; i < header.size(); ++i) {
        if (i >= 4 && i < 8)
            continue;
        crc ^= header[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = uint16_t((crc >> 1) ^ ((crc & 1) ? 0x8408 : 0));
    }
    return uint16_t(~crc);
}
bool checkBody(AvsMountedFile &file, AvsBlockHeap &heap, uint32_t size, const uint8_t *expected) {
    // AVS 309 reserves the 88-byte type-0 context before the transfer buffer.
    AvsBlockHeap::Lease context(static_cast<uint8_t *>(heap.allocatePrivate(88)),
                                AvsBlockHeap::Free{&heap});
    if (!context)
        return false;
    // 10034890 falls back to 512 bytes on the stack if the 16 KiB lease fails.
    AvsBlockHeap::Lease work(static_cast<uint8_t *>(heap.allocatePrivate(0x4000)),
                             AvsBlockHeap::Free{&heap});
    std::array<uint8_t, 512> small;
    auto *buffer = work ? work.get() : small.data();
    const uint32_t capacity = work ? 0x4000 : uint32_t(small.size());
    LegacyMd5 digest;
    while (size) {
        auto n = file.read(buffer, std::min(size, capacity));
        if (n <= 0)
            return false;
        digest.update(buffer, size_t(n));
        size -= uint32_t(n);
    }
    const auto bytes = digest.finish();
    context.reset();
    return std::equal(bytes.begin(), bytes.end(), expected);
}
// 10034090, 100346D0: a complete file is checked only when cache_full_check
// is enabled. A partial file contributes its actual byte count, not its goal.
bool account(AvsMountedFile &file, AvsBlockHeap &heap, bool fullCheck, Ea3ShareFiles &result) {
    Bytes header(48);
    if (file.read(header.data(), 48) != 48)
        return false;
    Reader reader(header);
    if (reader.be32() != 0x8adf327au)
        return false;
    const auto crc = headerCrc(header);
    if (reader.be16() != crc || reader.be16() != uint16_t(~crc))
        return false;
    const auto expected = reader.be32();
    AvsFileStat stat;
    if (!file.stat(stat) || stat.type != 2 || stat.size <= 48 || stat.size - 48 > INT32_MAX)
        return false;
    const uint32_t actual = uint32_t(stat.size - 48);
    if (expected > INT32_MAX || actual > expected)
        return false;
    const bool unbounded = expected == INT32_MAX && std::all_of(header.begin() + 32, header.end(),
                                                                [](uint8_t b) { return !b; });
    if (actual < expected || unbounded)
        ++result.partial;
    else if (fullCheck) {
        if (!checkBody(file, heap, actual, header.data() + 32))
            return false;
        ++result.checked;
    }
    result.bytes += actual;
    ++result.files;
    return true;
}
bool cacheName(std::string_view name) {
    return name.size() == 32 && std::all_of(name.begin(), name.end(), [](char c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
           });
}
} // namespace
Ea3ShareFiles Ea3ShareFiles::scan(AvsMountRegistry &registry, AvsBlockHeap &heap,
                                  const Ea3ShareConfig &cfg) {
    namespace fs = std::filesystem;
    const auto dir = cfg.directory();
    if (dir.size() + 37 > 64)
        throw Error("EA3 cache directory exceeds original path capacity");
    Ea3ShareFiles result;
    std::string host;
    if (registry.convertPath(dir, host) < 0)
        return result;
    std::error_code error;
    fs::directory_iterator it(host, error), end;
    if (error)
        return result; // 100342B0 treats failed opendir as zero entries.
    result.opened = true;
    for (; it != end; it.increment(error)) {
        if (error)
            break;
        const auto name = it->path().filename().u8string();
        if (name == "." || name == "..")
            continue;
        if (dir.size() + 1 + name.size() >= 256) {
            ++result.skipped;
            continue;
        }
        // Do not unlink bad files, recurse into directories or follow links.
        if (!cacheName(name)) {
            ++result.refusedRemovals;
            continue;
        }
        std::error_code ec;
        const auto status = it->symlink_status(ec);
        if (ec || fs::is_symlink(status)) {
            ++result.skipped;
            continue;
        }
        if (!fs::is_regular_file(status)) {
            ++result.refusedRemovals;
            continue;
        }
        std::unique_ptr<AvsMountedFile> file;
        if (registry.open(dir + "/" + name, file, 1, 0644) < 0 || !file ||
            !account(*file, heap, cfg.image[83] != 0, result))
            ++result.refusedRemovals;
    }
    if (error)
        ++result.skipped;
    return result;
}
} // namespace rb
