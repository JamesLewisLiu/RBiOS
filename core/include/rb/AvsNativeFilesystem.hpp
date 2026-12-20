#pragma once
#include "rb/AvsBootClock.hpp"
#include "rb/AvsBootServices.hpp"
#include <filesystem>
#include <optional>

namespace rb {
// Boot-time registration for the closed set of factories in AVS2 2.15.8.
// A registered type is not permission to substitute fs for a different mount.
class AvsNativeFilesystem final : public AvsFilesystemBackend {
public:
    AvsNativeFilesystem(AvsFilesystemResources &, AvsDescriptors &, AvsMutexes &,
                        AvsAlarms &, AvsBlockHeap &, std::filesystem::path root);
    ~AvsNativeFilesystem();
    AvsNativeFilesystem(const AvsNativeFilesystem &) = delete;
    AvsNativeFilesystem &operator=(const AvsNativeFilesystem &) = delete;
    uintptr_t createFilesystem(const AvsFilesystemType &) override;
    int32_t addFilesystem(uintptr_t descriptor) override;
    int32_t mount(const AvsMountRequest &) override;
    int32_t openMountTable(std::string_view) override;
    int32_t applyMountTable(int32_t, std::string_view) override;
    using CabinetAddress = std::array<uint8_t, 6>;
    // Only an explicitly provided cabinet interface is eligible, never an
    // identifier inferred from the user's personal device.
    int32_t registerNetsci(const std::optional<CabinetAddress> &);
    size_t registeredCount() const;
    uint32_t descriptor(std::string_view name) const;
    const std::filesystem::path &root() const { return root_; }
    AvsMountRegistry &registry() { return resources_.registry(); }
private:
    struct Registration;
    static int32_t dispose(uintptr_t);
    AvsFilesystemResources &resources_;
    AvsDescriptors &descriptors_;
    AvsMutexes &mutexes_;
    AvsAlarms &alarms_;
    AvsBlockHeap &heap_;
    std::filesystem::path root_;
    int32_t addBuiltin(uintptr_t, const CabinetAddress *);
    std::array<std::unique_ptr<Registration>, 8> registrations_;
};

// 100140B0: load the two signed offsets, or initialize a missing cabinet clock.
// The only supported write target is the original canonical cabinet path.
enum class AvsClockFileResult { restored, created };
AvsClockFileResult loadAvsClockFile(AvsNativeFilesystem &, AvsBootClock &,
                                    const std::filesystem::path &backupRoot);
} // namespace rb
