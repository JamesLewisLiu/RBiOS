#pragma once
#include "rb/CPU.hpp"
#include "rb/OriginalBm2d.hpp"
#include "rb/OriginalEntryIdentity.hpp"
#include "rb/OriginalGameData.hpp"
#include "rb/OriginalGameNetwork.hpp"
#include "rb/OriginalUpdate.hpp"
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace rb {
class AvsFilesystemBackend;
class AvsBootClock;
class Ea3Eacoin;
class Ea3EventLoop;
class Ea3Keepalive;
class Ea3Pos;
class Ea3ClientSetup;
class OriginalLauncher;
struct OriginalWindow {
    uint32_t width = 768, height = 1360;
    bool fullscreen = true, fitWorkArea = false;
    static OriginalWindow forMode(uint32_t);
};

// Original D3D9 presentation and pretransformed vertex data. The platform
// owns native objects, not copies of 32-bit Windows resource pointers.
struct OriginalDeviceSetup {
    struct Request {
        uint32_t type, flags;
    };
    struct Vertex {
        float x, y, z, rhw;
        uint32_t color;
        float u, v;
    };
    using Quad = std::array<Vertex, 4>;
    static constexpr uint32_t width = 768, height = 1360;
    static constexpr std::array<Request, 3> attempts{{{1, 132}, {1, 36}, {2, 68}}};
    static constexpr std::array<std::array<uint32_t, 2>, 8> states{
        {{22, 1}, {137, 0}, {27, 1}, {19, 5}, {20, 6}, {7, 0}, {14, 0}, {52, 1}}};
    std::array<uint32_t, 14> presentation{};
    uint32_t clearColor = 0xff000000u;
    bool inverted = false;
    std::array<Quad, 2> textures{};
    Quad white{};
    static OriginalDeviceSetup prepare(bool fullscreen, uint32_t region);
};

// The window and device remain alive throughout game initialization. A
// missing platform differs from the original window/device failure exits.
class OriginalDisplay : public Bm2dDevice {
    // One event source belongs to one display lease. A queued close of an
    // old window must not release the buttons of a newer run.
    const std::shared_ptr<CabinetControls> controls_ = std::make_shared<CabinetControls>();

  public:
    virtual ~OriginalDisplay() {
        controls_->retire();
    }
    std::shared_ptr<CabinetControls> controls() const {
        return controls_;
    }
    virtual bool openWindow(const OriginalWindow &) = 0;
    virtual bool openGraphics() = 0;
    virtual bool createDevice(const OriginalDeviceSetup &, OriginalDeviceSetup::Request) = 0;
    virtual void clearAndPresent(const OriginalDeviceSetup &) = 0;
    virtual void createTargets(const OriginalDeviceSetup &) = 0;
    virtual void bindApplication() = 0;
    virtual bool pollGameEvents() = 0;
    // A scene can release its sheets during end-of-frame process retirement.
    virtual void retainFrameSheets(const BootFrame &) {}
    virtual void presentGameFrame(const BootFrame &) = 0;
    virtual void close() noexcept = 0;
};

// Native lifetime of dll_entry_main -> CApp. No emulator or host DLL loading.
class OriginalGameMain {
  public:
    enum class Part {
        wrapper,
        construct,
        initialize,
        seed,
        delay,
        window,
        device,
        present,
        targets,
        bind,
        paths,
        gameBoot,
        data
    };
    enum class Outcome {
        missingDisplay,
        returned,
        awaitingGameData,
        awaitingNetwork,
        awaitingBM2D
    };
    enum class StorageStep { fileCache, mount, network };
    enum class FinalStep { flags, log, frequency, hardware, initialized, loop, counter };
    enum class FramePart {
        errors,
        network,
        graphics,
        processes,
        boot,
        update,
        progress,
        display,
        labels,
        present,
        sound,
        deviceTask,
        deviceCollect,
        deviceError,
        devicePanel,
        deviceWait,
        deviceReady
    };
    using BeforeFrame = std::function<void(FramePart)>;
    struct Frames {
        uint32_t polls = 0, presented = 0, labels = 0, vertices = 0, soundTicks = 0;
        bool dispatched = false;
        OriginalUpdate::State update;
        OriginalCabinetInput::Frame input;
    };
    using BeforeFinal = std::function<void(FinalStep)>;
    using WriteLog = std::function<void(uint32_t, std::string_view)>;
    enum class CabinetIo { notRequested, unavailable };
    using BeforeStorage = std::function<void(StorageStep)>;
    using BeforePart = std::function<void(Part)>;
    using Tick = std::function<uint32_t()>;
    using Wait = std::function<bool(uint32_t)>;
    struct Input {
        std::shared_ptr<OriginalDisplay> display;
        Tick tick;
        Wait delay;
        uint32_t windowMode = 0;
        OriginalDeviceBoot::OpenPort cabinetPort = {};
        OriginalDeviceBoot::ReadSecuritySlots readSecuritySlots = nullptr;
    };
    struct State {
        OriginalWindow window;
        OriginalGameData::Progress data;
        int32_t fileCacheResult = 0, driveResult = 0;
        bool networkAllocated = false;
        OriginalGameNetwork::State network;
        OriginalBm2d::State graphics;
        OriginalResident::State resident;
        OriginalSystemSound::State sound;
        OriginalWordFilter::State filter;
        OriginalFonts::State fonts;
        OriginalProcesses::State processes;
        OriginalFrameClock frameClock;
        Frames frames;
        CabinetIo cabinetIo = CabinetIo::notRequested;
        bool loopEntered = false, mainTestBound = false;
        uint32_t region = 0, regionSetting = 3, deviceAttempts = 0, error = 0;
        bool timerActive = false, allocatorPublished = false, constructed = false, seeded = false;
        bool windowOpen = false, deviceReady = false, presented = false, targetsReady = false;
        bool applicationBound = false, pathsReady = false, allocatorBound = false;
        bool initializationComplete = false;
        std::optional<int32_t> returnCode;
    };
    OriginalGameMain();
    ~OriginalGameMain();
    OriginalGameMain(const OriginalGameMain &) = delete;
    OriginalGameMain &operator=(const OriginalGameMain &) = delete;
    Outcome enter(const OriginalEntryIdentity &, Input, const BeforePart & = {});
    void prepareGameData(const OriginalGameTables &, const OriginalGameData::Clock &,
                         const OriginalGameData::Location &, const OriginalGameData::Before & = {},
                         const OriginalCabinet::Services * = nullptr,
                         const OriginalGameData::BeforeAuxiliary & = {});
    Outcome startStorage(AvsFilesystemBackend &, const BeforeStorage & = {});
    Outcome startNetwork(OriginalGameNetwork::Inputs, const OriginalGameNetwork::Before & = {});
    void startBm2d(AvsDescriptors &, AvsMutexes &, const OriginalBm2d::Log &,
                   const OriginalBm2d::Before & = {});
    void startResidents(const OriginalGameTables &, AvsNativeFilesystem &, AvsTasks &,
                        const OriginalResident::Before &, const std::function<void()> &cancel);
    void startSound(const OriginalSoundTable &, AvsMountRegistry &, AvsTasks &,
                    std::shared_ptr<OriginalSoundOutput>, const OriginalSystemSound::Before &,
                    const OriginalSystemSound::Cancel &);
    bool loadWordFilter(AvsMountRegistry &, const OriginalWordFilter::Removals &,
                        const OriginalWordFilter::Before &);
    bool matchesFilteredName(std::string_view cp932) const;
    void startFonts(const OriginalFontTables &, AvsMountRegistry &, std::shared_ptr<OriginalFontDevice>,
                    const OriginalFonts::Before &, const OriginalFonts::Cancel &);
    void finishBoot(const OriginalProcessTable &, const WriteLog &, const OriginalProcesses::Before &,
                    const BeforeFinal &);
    // The title, cabinet display and entry scene share a single EA3 POS owner.
    struct CreditBindings {
        explicit CreditBindings(Ea3Pos &);
        std::function<std::optional<int32_t>()> start;
        std::function<std::array<int32_t,2>()> balance;
        std::function<std::optional<bool>(std::string_view)> canConsume;
        std::function<bool(std::string_view)> post;
    };
    static void bindCardEntry(OriginalProcesses::CardEntry &,OriginalGameData &,const OriginalGameTables &,
                              const OriginalCabinet::Services &,OriginalGameNetwork &,OriginalSystemSound &,
                              OriginalBm2d &,AvsNativeFilesystem &,AvsTasks &,unsigned region,
                              AvsArenaSpan,std::function<uint32_t()> area);
    void runBootFrames(const OriginalGameTables &, AvsNativeFilesystem &, AvsTasks &, Ea3Packages &,
                       AvsBootClock &, Ea3Bookkeeping &, Ea3Eacoin &, Ea3Pos &, const Ea3ClientSetup &, OriginalLauncher &,
                       const OriginalPhotoService::Context &photoService,
                       const OriginalCabinet::Services &cabinet, Ea3EventLoop &, Ea3Keepalive &,
                       const std::function<int32_t()> &gameStatus,
                       const std::function<void(unsigned)> &resetDeadline, const BeforeFrame &,
                       const std::function<void()> &cancel,
                       const std::function<bool(const State &)> &publish);
    void stop() noexcept;
    const State &state() const;
    OriginalUpdate::State updateState() const;
    const OriginalRandom &random() const;
    uint32_t crtState() const;
    const std::string &moduleSearchPath() const;
    const std::array<std::string, 3> &diagnosticNames() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rb
