#pragma once
#include "rb/AvsBootConfig.hpp"
#include "rb/AvsMountRegistry.hpp"
#include "rb/AvsMutexes.hpp"
#include "rb/AvsResourcePool.hpp"
#include <array>

namespace rb {
// 10022CD0 initializes empty resources. Backend registration/mounting happens
// at 10013E00, after the private and standard heaps and time service.
class AvsFilesystemResources {
public:
    enum class Kind { filesystem, mount, table, file };
    AvsFilesystemResources(AvsDescriptors &, AvsMutexes &, const AvsBootConfigImage &, AvsArena &);
    AvsResourcePool &pool(Kind kind) { return *pools_.at(size_t(kind)); }
    AvsServiceMutex &guard() { return mutex_; }
    uint32_t mutexToken() const { return mutex_.token(); }
    uint16_t linkLimit() const { return linkLimit_; }
    AvsMountRegistry &registry() { return *registry_; }
private:
    AvsServiceMutex mutex_;
    std::array<std::unique_ptr<AvsResourcePool>, 4> pools_;
    uint16_t linkLimit_ = 0;
    std::unique_ptr<AvsMountRegistry> registry_;
};

// Export 100 initializes local records only. This does not perform network I/O.
class AvsPrivateNetwork {
public:
    AvsPrivateNetwork(AvsDescriptors &, AvsMutexes &, const AvsBootConfigImage &, AvsArena &);
    AvsServiceMutex &tableGuard() { return tableMutex_; }
    uint32_t tableMutex() const { return tableMutex_.token(); }
    AvsServiceMutex &socketGuard() { return socketMutex_; }
    uint32_t socketMutex() const { return socketMutex_.token(); }
    const std::array<uint8_t, 14> &config() const { return config_; }
    AvsResourcePool *sockets() const { return sockets_.get(); }
    AvsArenaSpan table() const { return table_; }
private:
    std::array<uint8_t, 14> config_;
    AvsServiceMutex tableMutex_;
    AvsArenaSpan table_;
    AvsServiceMutex socketMutex_;
    std::unique_ptr<AvsResourcePool> sockets_;
};
} // namespace rb
