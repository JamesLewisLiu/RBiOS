#pragma once
#include "rb/AfpHeap.hpp"
#include "rb/OriginalFonts.hpp"
#include "rb/OriginalProcesses.hpp"
#include "rb/OriginalResident.hpp"
#include "rb/OriginalTestDisplay.hpp"
#include <functional>
#include <memory>
#include <string_view>

namespace rb {
struct BootPanel;
struct BootFrame {
    struct Sprite {
        uint32_t sheet = 0;
        std::array<FontVertex, 6> vertices{};
        bool additive = false;
        std::array<uint32_t,4> scissor{0,0,768,1360};
    };
    std::vector<FontVertex> glyphs;
    std::vector<Sprite> sprites;
    // The result overlay sits above captions. Other scenes retain the
    // default final glyph pass.
    size_t glyphBeforeSprite = SIZE_MAX;
    size_t cabinetGlyphBegin = SIZE_MAX;
    void appendCabinetText();
    TestGeometry geometry;
    uint32_t clearColor = 0xff000000u;
    bool clearOnly = false;
    bool captureTransition = false;
    uint8_t transitionAlpha = 0;
    void advanceTransition(AvsArenaSpan render);
};
// The original owner asks its existing graphics device for the viewport,
// shaders, white texture and write-mask capability. No second UI or device.
class Bm2dDevice {
  public:
    virtual ~Bm2dDevice() = default;
    virtual std::array<uint32_t, 2> bmViewport() const = 0;
    virtual uint32_t bmInstallEffects() = 0;
    virtual bool bmColorWrite() const = 0;
    virtual bool bmUploadSheet(uint32_t id, uint32_t width, uint32_t height,
                               const uint8_t *bgra) = 0;
    virtual bool bmUpdateSheet(uint32_t id, uint32_t width, uint32_t height,
                               const uint8_t *bgra) = 0;
    virtual void bmReleaseSheet(uint32_t id) noexcept = 0;
    virtual void bmReleaseEffects() noexcept = 0;
};

class Bm2dMemory {
  public:
    struct Free {
        Bm2dMemory *owner;
        void operator()(uint8_t *) const;
    };
    using Block = std::unique_ptr<uint8_t, Free>;
    Bm2dMemory(AvsDescriptors &, AvsMutexes &);
    Bm2dMemory(const Bm2dMemory &) = delete;
    Bm2dMemory &operator=(const Bm2dMemory &) = delete;
    Block allocate(uint32_t);
    std::array<uint32_t, 6> counters() const;
    uint32_t token() const {
        return mutex_.token();
    }

  private:
    mutable AvsServiceMutex mutex_;
    std::array<uint32_t, 6> counts_{};
};

class OriginalBm2d {
  public:
    enum class Part {
        allocator,
        boot,
        afpArena,
        afpBoot,
        streams,
        utilityArena,
        utilityBoot,
        renderParams,
        viewport,
        effects,
        parameters,
        resources,
        slots,
        capabilities,
        reset,
        sprites,
        layers,
        names,
        drawBuffers
    };
    using Before = std::function<void(Part)>;
    using Log = std::function<void(std::string_view)>;
    struct State {
        uint32_t allocatorMutex = 0, resourceMutex = 0, width = 0, height = 0, effects = 0;
        uint32_t streams = 0, policy = 0, attributes = 0, utilityAttributes = 0, packageId = 0;
        uint32_t renderCapacity = 0, secondaryCapacity = 0, resources = 0, slots = 0;
        uint32_t smallJacketPackages = 0, smallPortraitPackages = 0;
        uint32_t sprites = 0, layers = 0, names = 0, drawBuffers = 0;
        uint32_t advances = 0, submissions = 0, primitiveBytes = 0;
        std::array<uint32_t, 2> progressLayers{};
        uint32_t tutorialLayer = 0, modeLayer = 0;
        uint32_t dialogLayer = 0, dialogImage = 0, dialogSheet = 0, dialogWidth = 0,
                 dialogHeight = 0;
        float elapsed = 0;
        AfpHeap::Stats afp, utility;
        std::array<uint32_t, 6> counters{};
        bool colorWrite = false, initialized = false, reset = false;
    };
    OriginalBm2d();
    ~OriginalBm2d();
    OriginalBm2d(const OriginalBm2d &) = delete;
    OriginalBm2d &operator=(const OriginalBm2d &) = delete;
    void start(AvsDescriptors &, AvsMutexes &, Bm2dDevice &, const Log &, const Before & = {});
    void startResidents(const OriginalGameTables &, AvsNativeFilesystem &, AvsTasks &,
                        const OriginalResident::Before & = {}, const std::function<void()> &cancel = {});
    const OriginalResident &residents() const;
    // Frame owner only. Boot and scene requests share these packages until stop().
    void loadSmallJackets(AvsNativeFilesystem &);
    void loadSmallPortraits(AvsNativeFilesystem &);
    void startFonts(const OriginalFontTables &, AvsMountRegistry &, std::shared_ptr<OriginalFontDevice>,
                    const OriginalFonts::Before &before = {}, const OriginalFonts::Cancel &cancel = {});
    const OriginalFonts &fonts() const;
    OriginalFonts &fonts();
    void advanceBootFrame(float seconds);
    std::array<uint32_t, 2> createProgressLayers();
    void setProgressEnabled(bool);
    void setDisplayCheck(uint32_t id);
    void bindCardGraphics(OriginalProcesses::CardEntry &, const OriginalGameTables &, AvsNativeFilesystem &,
                          uint32_t language);
    void bindCautionGraphics(OriginalProcesses::Caution &, const OriginalGameTables &, AvsNativeFilesystem &);
    void appendCaution(BootFrame &);
    void bindPostCautionGraphics(OriginalProcesses::PostCaution &,const OriginalGameTables &,AvsNativeFilesystem &);
    void appendOpening(BootFrame &);
    void appendMode(BootFrame &);
    void bindSceneOverlays(OriginalProcesses::SceneOverlays &,const OriginalGameTables &,
                           OriginalGameData &,OriginalSystemSound &,AvsNativeFilesystem &);
    void appendMenuBackground(BootFrame &);
    void appendMenuBar(BootFrame &);
    void appendMusic(BootFrame &);
    void appendVersus(BootFrame &);
    void appendResult(BootFrame &);
    void appendGuestEnd(BootFrame &);
    std::unique_ptr<OriginalProcesses::FadeLayer> createFade(const OriginalGameTables &,AvsNativeFilesystem &);
    void appendFade(BootFrame &);
    void appendTutorial(BootFrame &);
    void bindTitleGraphics(OriginalProcesses::Title &, const OriginalGameTables &, AvsNativeFilesystem &,
                           uint32_t language);
    void bindLogoGraphics(OriginalProcesses::Logo &, const OriginalGameTables &, AvsNativeFilesystem &);
    void appendLogo(BootFrame &);
    void clearTemporarySprites();
    void advanceTitle();
    void appendTitle(BootFrame &);
    void appendCardIntro(BootFrame &);
    void appendTouchEffects(BootFrame &, const OriginalProcesses::Draw &) const;
    struct FrameLayers {
        size_t sceneSprites = 0, menuSprites = 0, touchSprites = 0, fadeSprites = 0;
        size_t cabinetGlyphBegin = SIZE_MAX, cabinetGlyphCount = 0;
    };
    BootFrame composeGameFrame(const OriginalProcesses::Draw &,AvsArenaSpan render,FrameLayers * = nullptr);
    BootFrame composeBootFrame(const std::vector<BootLabel> &, const BootPanel &);
    BootFrame composeTestFrame(const std::vector<BootLabel> &, const std::vector<BootPanel> &,
                               const TestGeometry & = {});
    void stop() noexcept;
    const State &state() const;
    const AfpHeap &heap(bool utility) const;
    const uint8_t *stream(uint32_t index) const;
    // Read-only normalized images for the first-pass reference checks.
    enum class Image {
        resources,
        spriteA,
        spriteB,
        layers,
        names,
        buffers,
        slots,
        flags,
        system,
        render,
        utilitySystem,
        package,
        work
    };
    struct View {
        const uint8_t *data;
        size_t bytes;
    };
    View inspect(Image) const;

  private:
    std::array<uint32_t, 2> createLayers(uint32_t check);
    void releaseLayers();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rb
