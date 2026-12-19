#include "rb/AvsBootServices.hpp"
#include <algorithm>
#include <cstring>
#include <string>

namespace rb {
namespace {
uint16_t word(const AvsBootConfigImage &image, size_t offset) {
    return uint16_t(image[offset]) | uint16_t(image[offset + 1]) << 8;
}
std::array<uint8_t, 14> networkConfig(const AvsBootConfigImage &image) {
    std::array<uint8_t, 14> data;
    std::copy_n(image.begin() + 1988, data.size(), data.begin());
    return data;
}
AvsArenaSpan makeNetworkTable(AvsArena &arena) {
    arena.align16();
    auto table = arena.take(0x380);
    std::memset(table.data, 0, table.size);
    // 1003B4D0 always initializes 32 records, independent of nr_protocol.
    for (size_t i = 0; i < 32; ++i) std::memset(table.data + 28 * i + 24, 0xff, 4);
    return table;
}
} // namespace

AvsFilesystemResources::AvsFilesystemResources(AvsDescriptors &descriptors, AvsMutexes &mutexes,
                                               const AvsBootConfigImage &image, AvsArena &arena)
    : mutex_(descriptors, mutexes, "filesystem") {
    constexpr uint32_t sizes[] = {152, 680, 8, 16};
    constexpr const char *names[] = {"filesystem", "mount point", "mount table", "file descriptor"};
    for (size_t i = 0; i < pools_.size(); ++i) {
        const auto count = word(image, 128 + 2 * i);
        try {
            const auto bytes = AvsResourcePool::wrapperArenaBytes(sizes[i], count);
            pools_[i] = std::make_unique<AvsResourcePool>(descriptors, sizes[i], count, 8, arena.take(bytes));
        } catch (const std::exception &e) {
            throw std::runtime_error(std::string("AVS ") + names[i] + " pool: " + e.what());
        }
        if (i == size_t(Kind::mount)) linkLimit_ = word(image, 136);
    }
    registry_ = std::make_unique<AvsMountRegistry>(descriptors, pool(Kind::mount), pool(Kind::file), mutex_);
}

AvsPrivateNetwork::AvsPrivateNetwork(AvsDescriptors &descriptors, AvsMutexes &mutexes,
                                     const AvsBootConfigImage &image, AvsArena &arena)
    : config_(networkConfig(image)), tableMutex_(descriptors, mutexes, "private network table"),
      table_(makeNetworkTable(arena)), socketMutex_(descriptors, mutexes, "private sockets") {
    // 1003A7F0 creates the second mutex even for a disabled socket pool.
    const auto count = word(image, 1990);
    if (count) {
        const auto bytes = (32ull * count + 59) & ~15ull;
        sockets_ = std::make_unique<AvsResourcePool>(descriptors, 12, count, 16, arena.take(bytes));
    }
}
} // namespace rb
