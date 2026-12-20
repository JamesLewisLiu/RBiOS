#pragma once
#include "rb/AfpHeap.hpp"
#include <functional>
#include <memory>
#include <string_view>
#include <vector>

namespace rb {
class AfpPackage;
class AfpTimeline;
class AvsTasks;
class AvsNativeFilesystem;
class Bm2dDevice;
struct OriginalGameTables;

// Cold CApp dispatch at 1016A39E..1016A3D7. The two scan results and the
// sticky game error are distinct from reaching the caller's next instruction.
class OriginalResident {
  public:
    enum class Part { list, firstGroup, secondGroup };
    using Before = std::function<void(Part)>;
    enum class Failure { none, admission, slots, mount, magic, package, unmount };
    struct State {
        bool listReady = false, firstGroup = false, secondGroup = false, error = false;
        uint32_t errorCode = 0, errorDetail = 0, firstFailedIndex = UINT32_MAX;
        Failure failure = Failure::none;
        int32_t status = 0;
        uint32_t tasks = 0, joined = 0, mounts = 0, unmounts = 0, reused = 0;
        uint32_t members = 0, packages = 0, sheets = 0, images = 0, geometry = 0, streams = 0;
        uint32_t rootFrames = 0, sheetBytes = 0, utilityUsed = 0;
        std::vector<uint32_t> rows, packageIds, streamIds;
    };
    ~OriginalResident();
    OriginalResident(const OriginalResident &) = delete;
    OriginalResident &operator=(const OriginalResident &) = delete;
    const State &state() const;
    const AfpPackage &package(uint32_t packageId) const;
    struct Bitmap {
        uint32_t id = 0, sheet = 0, width = 0, height = 0, name = 0;
        std::array<float, 4> uv{};
    };
    Bitmap bitmap(std::string_view name) const;
    const AfpTimeline &timeline(uint32_t streamId) const;
    void updateBootList();

  private:
    friend class OriginalBm2d;
    struct Bindings {
        Bm2dDevice &device;
        AvsServiceMutex &guard;
        uint8_t *resources, *system;
        AfpHeap &afp, &utility;
        uint32_t streams, &packages;
    };
    explicit OriginalResident(Bindings);
    void start(const OriginalGameTables &, AvsNativeFilesystem &, AvsTasks &, const Before &,
               const std::function<void()> &cancel);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rb
