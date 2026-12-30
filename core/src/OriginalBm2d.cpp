#include "rb/StageGraphic.hpp"
#include "rb/StageScoreGraphic.hpp"
#include "rb/GamePresentation.hpp"
#include "rb/OriginalBm2d.hpp"
#include "rb/Binary.hpp"
#include "rb/AfpTimeline.hpp"
#include "rb/OriginalGameData.hpp"
#include "rb/AvsNativeFilesystem.hpp"
#include <cmath>
#include "rb/OriginalProcesses.hpp"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <type_traits>
#ifdef __APPLE__
#include <malloc/malloc.h>
#else
#include <malloc.h>
#endif

namespace rb {
namespace {
size_t usable(void *block) {
#ifdef __APPLE__
    return malloc_size(block);
#elif defined(_WIN32)
    return _msize(block);
#else
    return malloc_usable_size(block);
#endif
}
void put(uint8_t *p, uint32_t n) {
    std::memcpy(p, &n, 4);
}
uint32_t word(const uint8_t *p) {
    uint32_t n;
    std::memcpy(&n, p, 4);
    return n;
}
void resetName(uint8_t *p) {
    std::memset(p, 0, 520);
    put(p + 256, uint32_t(-18));
}
} // namespace
Bm2dMemory::Bm2dMemory(AvsDescriptors &d, AvsMutexes &m) : mutex_(d, m, "BM2D allocator") {}
Bm2dMemory::Block Bm2dMemory::allocate(uint32_t size) {
    auto *p = static_cast<uint8_t *>(std::malloc(std::max(size, 1u)));
    if (!p)
        throw Error("BM2D allocation failed");
    // 10024370 counts the usable extent returned by _msize, not the request.
    const auto n = usable(p);
    try {
        std::lock_guard<AvsServiceMutex> guard(mutex_);
        counts_[1] += uint32_t(n);
        ++counts_[4];
    } catch (...) {
        std::free(p);
        throw;
    }
    return Block(p, Free{this});
}
void Bm2dMemory::Free::operator()(uint8_t *p) const {
    if (!p)
        return;
    const auto n = usable(p);
    {
        std::lock_guard<AvsServiceMutex> guard(owner->mutex_);
        owner->counts_[1] -= uint32_t(n);
        ++owner->counts_[5];
    }
    std::free(p);
}
std::array<uint32_t, 6> Bm2dMemory::counters() const {
    std::lock_guard<AvsServiceMutex> guard(mutex_);
    return counts_;
}

void BootFrame::appendCabinetText() {
    if (cabinetGlyphBegin == SIZE_MAX) return;
    if (cabinetGlyphBegin > glyphs.size() || (glyphs.size()-cabinetGlyphBegin)%6)
        throw Error("Invalid cabinet glyph boundary");
    // Keep the normal single glyph pass when it is already above the
    // scene. Only split when scene captions must be below a later movie.
    if (glyphBeforeSprite < sprites.size()) {
        for (size_t i = cabinetGlyphBegin; i < glyphs.size(); i += 6) {
            auto &quad = sprites.emplace_back();
            quad.sheet = OriginalFonts::textureId;
            std::copy_n(glyphs.data()+i,6,quad.vertices.begin());
        }
        glyphs.resize(cabinetGlyphBegin);
    }
    cabinetGlyphBegin = SIZE_MAX;
}
void BootFrame::advanceTransition(AvsArenaSpan render) {
    // 10077C20 snapshots a scene, then blends it over later frames.
    if (!render.data || render.size < 760) throw Error("Missing screen transition owner");
    auto *p = render.data;
    captureTransition = p[742] != 0;
    transitionAlpha = 0;
    if (captureTransition) {
        p[741] = 1;
        p[742] = 0;
    }
    const auto left = int32_t(word(p+748));
    if (left <= 0) return;
    if (p[741]) {
        const auto duration = word(p+752);
        if (!duration || unsigned(left) > duration) throw Error("Invalid screen transition duration");
        transitionAlpha = uint8_t(uint64_t(left)*255/duration);
        const auto age = word(p+756);
        if (age > 600) {
            put(p+744,0);
            put(p+748,0);
            put(p+756,0);
            return;
        }
        put(p+756,age+1);
    }
    put(p+748,uint32_t(left)-word(p+744));
}

struct OriginalBm2d::Impl {
    State info;
    Bm2dDevice *device = nullptr;
    std::unique_ptr<Bm2dMemory> memory;
    std::unique_ptr<AvsServiceMutex> resourcesLock;
    std::unique_ptr<AfpHeap> afp, utility;
    std::unique_ptr<OriginalResident> residents;
    struct RipplePart {
        AfpSpriteCommand command;
        OriginalResident::Bitmap bitmap;
    };
    // The frame owner is single-threaded. Cached UVs borrow the resident sheet lifetime.
    std::map<uint32_t, std::vector<RipplePart>> rippleFrames;
    struct LogoLayer {
        std::string name;
        std::shared_ptr<const AfpTimeline> timeline;
        uint32_t frames = 0, tick = 0;
        int32_t originX = 0, originY = 0;
        float rotation = 0;
        std::array<unsigned,2> alignment{};
        float opacity = 1.f;
        bool centered = false;
        const AfpPackage *source = nullptr;
        unsigned packageId = 0;
        bool visible = false, playing = false;
        std::array<uint32_t,5> userParams{};
        AfpSampleOptions options;
        AfpMatrix placement{};
        unsigned level = 0, mcParam1006 = 0, priority = 0, afpBlend = 0;
        std::optional<std::array<int,4>> layerMask;
        std::string portrait;
        unsigned jacketBank = 0, number = 0;
    };
    struct MenuGraphics {
        std::array<LogoLayer,4> bar;
        std::unique_ptr<AfpPackage> archive;
        LogoLayer background;
        unsigned row = 0, round = 0, age = 0, backgroundAge = 0;
        bool leaving = false, submitted = false;
        std::map<std::string,uint32_t> textures;
    };
    std::unique_ptr<MenuGraphics> menuGraphics;
    void releaseMenu() noexcept {
        if (menuGraphics) {
            for (const auto &entry : menuGraphics->textures) device->bmReleaseSheet(entry.second);
            menuGraphics.reset();
        }
    }
    std::map<unsigned,std::unique_ptr<AfpPackage>> postPackages;
    std::unique_ptr<AfpPackage> characterPackage, smallCharacterPackage;
    std::vector<LogoLayer> postLayers, modeLayers, unlockLayers, tutorialLayers;
    std::array<std::vector<LogoLayer>,2> resultUnlockLayers;
    OriginalProcesses::PostCaution::SelectedMusic selectedMusic{};
    std::array<std::array<std::array<int,2>,2>,2> captionPoints{};
    std::array<std::array<unsigned,2>,2> captionWidths{};
    void measureCaptions(const LogoLayer &layer,unsigned slot) {
        const auto parts = layer.timeline->sampleExportedFrame(*layer.source,layer.name,0,layer.options);
        for (unsigned i = 0; i < 2; ++i) {
            const auto path = layer.name+"/"+layer.name+(i ? "_art_name" : "_music_name");
            const auto found = std::find_if(parts.begin(),parts.end(),[&](const auto &p) {
                return p.instancePath == path;
            });
            if (found == parts.end() || found->bounds[1] <= found->bounds[0])
                throw Error("Missing music caption: "+path);
            captionWidths[slot][i] = unsigned(found->bounds[1]-found->bounds[0]);
            captionPoints[slot][i] = {int(found->matrix.tx),int(found->matrix.ty)};
        }
    }
    std::array<int,2> cardBaseOrigin{},cardSelectOrigin{},friendScoreOrigin{},friendTextOrigin{};
    std::array<std::pair<std::string,std::string>,15> jumpPaths{};
    std::array<bool,15> jumpGroups{};
    unsigned jumpIndex = 0, genreIndex = 0, optionIndex = 0;
    OriginalProcesses::StartArea sortArea{};
    int scrollMarker = 0;
    bool musicSubmitted = false;
    bool versusSubmitted = false;
    OriginalProcesses::PostCaution::VersusSetup versusSetup{};
    std::vector<BootLabel> versusLabels, resultLabels;
    std::vector<unsigned> resultActive;
    bool guestEndSubmitted = false, gameOverSubmitted = false;
    struct ScreenFade;
    // Switch textures outlive any group-9 scene, including the last
    // frame posted by scene 31. Either device shutdown or process 72
    // retirement can release them first.
    struct FadeTextures {
        explicit FadeTextures(Bm2dDevice &owner) : gpu(&owner) {}
        Bm2dDevice *gpu;
        std::map<std::string,uint32_t> handles;
        void release() noexcept {
            for (const auto &entry : handles) gpu->bmReleaseSheet(entry.second);
            handles.clear();
            gpu = nullptr;
        }
        ~FadeTextures() { release(); }
    };
    std::weak_ptr<FadeTextures> fadeTextures;
    std::weak_ptr<LogoLayer> fadeSubmission;
    uint32_t fadeColor = 0;
    OriginalProcesses::PostCaution::ResultNumbers resultNumbers{};
    unsigned resultBpm = 2, resultOutcome = 14, outcomeTick = 0, outcomeAge = 0;
    unsigned resultRankAge = 0;
    bool resultNext = false, resultRankOut = false, resultAfterOutcome = false;
    std::array<bool,2> resultRecords{};
    std::array<AfpMatrix,3> versusColors{};
    OriginalProcesses::StartArea versusGood{};
    std::vector<unsigned> versusActive;
    unsigned versusGrade = 0;
    std::vector<unsigned> musicActive;
    static std::array<int,2> musicOrigin(const LogoLayer &layer,const char *name) {
        const auto &timeline = *layer.timeline;
        for (const auto &tag : timeline.root->tags) {
            if (!tag.sprite || tag.id != timeline.exports.at(layer.name)) continue;
            const auto &f = tag.sprite->frames.front();
            for (unsigned i = 0; i < f.first+f.count; ++i) {
                const auto &item = tag.sprite->tags.at(i);
                if (item.kind != 0x7f) continue;
                const auto p = timeline.placement(item);
                if (p.instanceName == name)
                    return {int(p.matrix.tx-p.originX),int(p.matrix.ty-p.originY)};
            }
        }
        throw Error("Missing music control: "+layer.name+"/"+name);
    }
    std::array<LogoLayer,8> musicDifficultyEffects{};
    std::array<LogoLayer,8> sortEffects{};
    std::array<LogoLayer,2> rivalEffects{};
    std::array<AfpSpriteCommand,21> composerImages{}, composerMarks{};
    std::array<unsigned,21> composerBanks{};
    unsigned composerPage = 0;
    static AfpMatrix composePlacement(const AfpMatrix &outer,const AfpMatrix &local) {
        auto result = local;
        result.a = outer.a*local.a+outer.c*local.b;
        result.b = outer.b*local.a+outer.d*local.b;
        result.c = outer.a*local.c+outer.c*local.d;
        result.d = outer.b*local.c+outer.d*local.d;
        result.tx = outer.a*local.tx+outer.c*local.ty+outer.tx;
        result.ty = outer.b*local.tx+outer.d*local.ty+outer.ty;
        return result;
    }
    std::map<std::string,uint32_t> postTextures;
    bool tutorialSubmitted = false, modeSubmitted = false;
    std::string modeCharacter, modeInfoPicture;
    struct UnlockImage {
        const AfpPackage *source;
        unsigned package;
        std::string key;
    };
    std::map<std::string,UnlockImage> unlockImages;
    std::vector<BootLabel> unlockLabels;
    std::unique_ptr<AfpPackage> largeJacket;
    std::array<std::unique_ptr<AfpPackage>,15> smallJackets{};
    std::string jacketKey;
    void hideUnlock() {
        for (auto &layer : unlockLayers) layer.visible = false;
        unlockImages.clear();
        unlockLabels.clear();
    }
    OriginalProcesses::PostCaution::ModeIcons modeIcons;
    std::array<OriginalProcesses::StartArea,7> modeAreas{};
    std::unique_ptr<GamePresentation> tutorialPresentation;
    PresentationFrame tutorialDraws;
    unsigned tutorialAutoOff = 0;
    const AfpPackage &stagePackage(unsigned row) const {
        auto it = postPackages.find(row);
        if (it != postPackages.end()) return *it->second;
        const auto &state = residents->state();
        auto found = std::find(state.rows.begin(),state.rows.end(),row);
        if (found == state.rows.end()) throw Error("Missing mounted scene package");
        return residents->package(state.packageIds.at(size_t(found-state.rows.begin())));
    }
    LogoLayer makeMusicLayer(const OriginalProcesses::PostCaution::MusicPanelMovie &d,
                             const AfpPackage *source = nullptr) const {
        LogoLayer layer;
        layer.source = source ? source : &stagePackage(d.package);
        layer.packageId = d.package;
        layer.level = d.level;
        layer.name = d.name;
        layer.playing = d.play;
        layer.visible = d.visible;
        const auto &p = *layer.source;
        layer.timeline = std::make_shared<AfpTimeline>(p.movieBytes(d.name),p.bitStreamBytes(d.name));
        const auto &t = *layer.timeline;
        for (const auto &tag : t.root->tags)
            if (tag.sprite && tag.id == t.exports.at(d.name))
                layer.frames = uint32_t(tag.sprite->frames.size());
        if (!layer.frames) throw Error("Empty music panel movie: "+layer.name);
        return layer;
    }
    OriginalProcesses::StartArea postArea(unsigned parent,const char *marker) const {
        const auto &root = postLayers.at(parent);
        auto parts = root.timeline->sampleExportedFrame(*root.source,root.name,0);
        const auto path = root.name+"/"+marker;
        float l = 0, r = 0, top = 0, bottom = 0;
        bool found = false;
        for (const auto &part : parts) {
            if (part.instancePath != path && part.instancePath.find(path+"/") != 0) continue;
            const auto m = Impl::composePlacement(root.placement,part.matrix);
            for (unsigned i : {0u,1u}) for (unsigned j : {2u,3u}) {
                const auto pos = m.project(part.bounds[i],part.bounds[j]);
                if (!found) { l = r = pos[0]; top = bottom = pos[1]; found = true; }
                l = std::min(l,pos[0]); r = std::max(r,pos[0]);
                top = std::min(top,pos[1]); bottom = std::max(bottom,pos[1]);
            }
        }
        if (!found) throw Error("Missing AFP hit area "+path);
        return OriginalProcesses::StartArea{1,0,0,1,l,top,{0,r-l,0,bottom-top}};
    }
    void placePostLayer(unsigned parent,unsigned child,const char *marker) {
        auto &layers = postLayers;
        auto &root = layers.at(parent);
        auto &layer = layers.at(child);
        const auto &t = *root.timeline;
        for (const auto &tag : t.root->tags) {
            if (!tag.sprite || tag.id != t.exports.at(root.name)) continue;
            const auto &first = tag.sprite->frames.front();
            for (unsigned i = first.first; i < first.first+first.count; ++i) {
                const auto &item = tag.sprite->tags.at(i);
                if (item.kind != 0x7f) continue;
                auto p = t.placement(item);
                if (p.instanceName != marker) continue;
                auto m = p.matrix;
                m.tx -= m.a*p.originX+m.c*p.originY;
                m.ty -= m.b*p.originX+m.d*p.originY;
                layer.placement = Impl::composePlacement(root.placement,m);
                layer.opacity = root.opacity*p.multiply[3];
                layer.afpBlend = p.blend ? p.blend : root.afpBlend;
                root.options.hiddenObjects.insert(marker);
                return;
            }
        }
        throw Error("Missing AFP placement "+root.name+"/"+marker);
    }
    static unsigned stagePackageId(const std::string &name) {
        if (name == "gmobject") return 33;
        if (name == "gmparts") return 34;
        if (name == "gmexp_effect") return 36;
        throw Error("Unbound tutorial sprite package: "+name);
    }
    std::vector<SpriteDraw> tutorialLines, tutorialSparks;
    std::array<std::vector<LogoLayer>,15> stageEffects{};
    std::array<std::optional<uint32_t>,2> damageAges{};
    std::optional<uint32_t> bigbangAge;
    struct LongSprite {
        SpriteDraw draw;
        uint32_t priority;
    };
    std::vector<LongSprite> tutorialLongSprites;
    std::vector<BootLabel> tutorialLabels;
    std::array<SpriteDraw,2> tutorialPortraits{};
    std::vector<PresentationSprite> tutorialField, stageDigits;
    float tutorialLineAlpha = 0;
    std::array<std::array<int,4>,2> tutorialClips{};
    std::string openingLabel;
    std::array<OriginalProcesses::StartArea,4> openingAreas{};
    unsigned openingHighlight = 0;
    void releasePost() noexcept {
        for (const auto &entry : postTextures) device->bmReleaseSheet(entry.second);
        postTextures.clear();
        musicActive.clear();
        musicSubmitted = false;
        versusSubmitted = false;
        versusActive.clear();
        versusLabels.clear();
        resultLabels.clear();
        guestEndSubmitted = gameOverSubmitted = false;
        resultActive.clear();
        resultRecords = {};
        outcomeTick = outcomeAge = resultRankAge = 0;
        resultNext = resultRankOut = resultAfterOutcome = false;
        resultNumbers = {};
        versusSetup = {};
        jumpPaths = {};
        selectedMusic = {};
        postLayers.clear();
        musicDifficultyEffects = {};
        sortEffects = {};
        rivalEffects = {};
        composerImages = {};
        composerMarks = {};
        composerBanks = {};
        composerPage = 0;
        modeLayers.clear();
        modeSubmitted = false;
        modeCharacter.clear();
        modeInfoPicture.clear();
        modeIcons = {};
        modeAreas = {};
        hideUnlock();
        unlockLayers.clear();
        for (auto &layers : resultUnlockLayers) layers.clear();
        largeJacket.reset();
        jacketKey.clear();
        tutorialSubmitted = false;
        tutorialPresentation.reset();
        tutorialDraws = {};
        tutorialAutoOff = 0;
        tutorialLayers.clear();
        tutorialLines.clear();
        tutorialSparks.clear();
        stageEffects = {};
        damageAges = {};
        bigbangAge.reset();
        tutorialLongSprites.clear();
        tutorialPortraits = {};
        tutorialField.clear();
        stageDigits.clear();
        tutorialLabels.clear();
        tutorialLineAlpha = 0;
        tutorialClips = {};
        openingAreas = {};
        openingHighlight = 0;
        openingLabel.clear();
        characterPackage.reset();
        postPackages.clear();
    }
    LogoLayer caution{};
    std::unique_ptr<AfpPackage> cautionPackage, cautionRegion;
    std::map<std::string,uint32_t> cautionTextures;
    void releaseCaution() noexcept {
        for (const auto &entry : cautionTextures) device->bmReleaseSheet(entry.second);
        cautionTextures.clear();
        caution = {};
        cautionPackage.reset();
        cautionRegion.reset();
    }
    std::array<LogoLayer,3> cardIntro{};
    std::array<LogoLayer,11> newMovies{};
    std::array<LogoLayer,6> secondMovies{};
    std::array<LogoLayer,7> nameMovies{};
    std::array<LogoLayer,60> nameKeys{};
    std::array<LogoLayer,11> playerMovies{};
    std::array<LogoLayer,7> rivalMovies{};
    std::array<LogoLayer,21> startMovies{};
    std::array<LogoLayer,23> commonMovies{};
    std::array<LogoLayer,5> gradeMovies{};
    // Keep only the current local geometry. Parent transforms and live
    // counters are applied to a fresh copy at submission.
    struct PanelFrame {
        uint32_t index = UINT32_MAX;
        std::vector<AfpSpriteCommand> sprites;
        const std::vector<AfpSpriteCommand> &sample(const AfpPackage &package,
                                                    const LogoLayer &layer,uint32_t frame) {
            if (index != frame) {
                sprites = layer.timeline->sampleExportedFrame(package,layer.name,frame,layer.options);
                index = frame;
            }
            return sprites;
        }
    };
    PanelFrame summaryFrame, gradeFrame, gaugeFrame;
    std::map<unsigned,std::unique_ptr<AfpPackage>> cardPackages;
    std::unique_ptr<AfpPackage> titleRegion, titlePackage;
    std::array<LogoLayer,5> titleLayers{};
    std::map<std::string,uint32_t> titleTextures, cardTextures;
    OriginalProcesses::CardSummary summary{};
    OriginalProcesses::CardEntry::Counters counters{};
    std::array<OriginalProcesses::StartArea,2> playerAreas{};
    bool tutorial = false;
    bool playersSubmitted = false, playersLeaving = false, playerEnd = false;
    bool cardSubmitted = false, cardLeaving = false, cardFinished = false;
    OriginalProcesses::StartArea guestArea{};
    void releaseCardTextures() noexcept {
        guestArea = {};
        summary = {};
        summaryFrame = {};
        gradeFrame = {};
        gaugeFrame = {};
        playerAreas = {};
        playersSubmitted = playersLeaving = playerEnd = false;
        cardSubmitted = cardLeaving = cardFinished = false;
        for (const auto &entry : cardTextures) device->bmReleaseSheet(entry.second);
        cardTextures.clear();
    }
    bool titleSubmitted = false;
    OriginalProcesses::Title::StartArea startArea{};
    std::optional<OriginalProcesses::Title::Prompt> prompt;
    void releaseTitle() noexcept {
        titleSubmitted = false;
        for (const auto &entry : titleTextures) device->bmReleaseSheet(entry.second);
        titleTextures.clear();
        startArea = {};
        prompt.reset();
        titleLayers = {};
        titlePackage.reset();
        titleRegion.reset();
    }
    std::unique_ptr<AfpPackage> readTitle(AvsNativeFilesystem &files, unsigned row, const std::string &name,
                                          const char *directory = "/data/graphics_rb6/") {
        const auto path = directory + name;
        const auto target = "/afp" + std::to_string(row) + path;
        if (files.mount({target,path,"imagefs",""}) <= 0) return {};
        auto &registry = files.registry();
        std::unique_ptr<AfpPackage> package;
        try {
            package = std::make_unique<AfpPackage>(registry.readImage(target));
        } catch (...) {
            registry.unmount(target);
            throw;
        }
        if (registry.unmount(target) < 0) throw Error("Title package unmount failed");
        return package;
    }
    void loadLargeJacket(AvsNativeFilesystem &files,const std::string &key) {
        if (key.empty() || key.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") !=
            std::string::npos) throw Error("Invalid large jacket key");
        if (jacketKey != key) {
            auto jacket = readTitle(files,104,key+".ifs","/data/graphics_jacket2/");
            if (!jacket) throw Error("Missing large jacket: "+key);
            (void)jacket->texture(key);
            largeJacket = std::move(jacket);
            jacketKey = key;
        }
    }
    std::unique_ptr<AfpPackage> logoPackage;
    std::array<LogoLayer,11> logoLayers{};
    std::map<std::string,uint32_t> logoTextures;
    void releaseLogo() noexcept {
        for (const auto &entry : logoTextures) device->bmReleaseSheet(entry.second);
        logoTextures.clear();
        logoLayers = {};
        logoPackage.reset();
    }
    uint32_t movieTexture(const std::string &key, bool title, unsigned card,const AfpPackage *source = nullptr) {
        const bool isSwitch = source && card == 2;
        const auto layer = isSwitch ? fadeTextures.lock() : nullptr;
        if (isSwitch && (!layer || !layer->gpu)) throw Error("Switch texture owner unavailable");
        const bool menu = source && card >= 3 && card <= 6 && menuGraphics;
        auto &textures = menu ? menuGraphics->textures : layer ? layer->handles : source || card == 69 ? postTextures :
                         card == 27 ? cautionTextures : card ? cardTextures : title ? titleTextures : logoTextures;
        const auto *package = source ? source : (card == 69 ? postPackages.at(69) : card == 27 ? cautionPackage : card ? cardPackages.at(card) : title ? titlePackage : logoPackage).get();
        const auto cacheKey = card ? std::to_string(card)+"/"+key : key;
        auto found = textures.find(cacheKey);
        if (found != textures.end()) return found->second;
        const auto base = menu ? 0x76000000u : layer ? 0x75000000u : source || card == 69 ? 0x74000000u :
                          card == 27 ? 0x73000000u : card ? 0x72000000u : title ? 0x71000000u : 0x70000000u;
        const auto handle = base + uint32_t(textures.size());
        auto bitmap = key.empty() ? AfpBitmap{{},1,1,{255,255,255,255}} : package->bitmap(key);
        if (!device->bmUploadSheet(handle,bitmap.width,bitmap.height,bitmap.bgra.data()))
            throw Error("Movie texture upload failed");
        try { textures.emplace(cacheKey,handle); }
        catch (...) { device->bmReleaseSheet(handle); throw; }
        return handle;
    }
    // Replace the exported placeholders in display-list order, retaining
    // the parent's transform, opacity and mask for every child primitive.
    static void placeChild(const AfpSpriteCommand &parent,AfpSpriteCommand &part) {
        const auto &a = parent.matrix;
        const auto b = part.matrix;
        part.matrix = {a.a*b.a+a.c*b.b, a.b*b.a+a.d*b.b, a.a*b.c+a.c*b.d, a.b*b.c+a.d*b.d,
                       a.a*b.tx+a.c*b.ty+a.tx, a.b*b.tx+a.d*b.ty+a.ty};
        for (auto &clip : part.clips) for (auto &point : clip) {
            const auto x = point[0], y = point[1];
            point = {a.a*x+a.c*y+a.tx,a.b*x+a.d*y+a.ty};
        }
        part.clips.insert(part.clips.end(),parent.clips.begin(),parent.clips.end());
        for (unsigned i = 0; i < 4; ++i) part.multiply[i] *= parent.multiply[i];
        if (!part.blend) part.blend = parent.blend;
    }
    void expandPrompt(std::vector<AfpSpriteCommand> &output, const AfpSpriteCommand &parent,
                      unsigned slot) const {
        const auto &layer = titleLayers.at(slot);
        if (!layer.timeline || !layer.frames) throw Error("Missing title prompt timeline");
        for (auto part : layer.timeline->sampleExportedFrame(*titlePackage,layer.name,layer.tick % layer.frames)) {
            placeChild(parent,part);
            if (slot == 1 && part.instancePath == "start/start_bt_text") {
                expandPrompt(output,part,prompt->layer);
                continue;
            }
            const auto key = part.instancePath.substr(part.instancePath.rfind('/')+1);
            if (key == "start_coin_as_10" || key == "start_coin_as_01") {
                const auto digit = key == "start_coin_as_10" ? prompt->cost/10 : prompt->cost%10;
                part.texture = "start_coin_as_0" + std::to_string(digit);
            }
            output.push_back(std::move(part));
        }
    }
    // Clip a projected sprite against the four edges in perimeter order.
    // Interpolate UV times reciprocal W in screen space, as in OriginalScreen.metal.
    static void clipMovie(std::vector<FontVertex> &polygon,const AfpClipQuad &q) {
        constexpr unsigned order[] = {0,1,3,2,0};
        const float area = (q[1][0]-q[0][0])*(q[2][1]-q[0][1])-
                           (q[1][1]-q[0][1])*(q[2][0]-q[0][0]);
        if (!std::isfinite(area)) throw Error("Invalid movie clip area");
        if (area == 0) { polygon.clear(); return; }
        for (unsigned i = 0; i < 4 && !polygon.empty(); ++i) {
            const auto &a = q[order[i]], &b = q[order[i+1]];
            auto distance = [&](const FontVertex &p) {
                const auto d = (b[0]-a[0])*(p.y+.5f-a[1])-(b[1]-a[1])*(p.x+.5f-a[0]);
                return area < 0 ? -d : d;
            };
            std::vector<FontVertex> result;
            auto prev = polygon.back();
            float from = distance(prev);
            for (auto cur : polygon) {
                const float to = distance(cur);
                if ((from < 0) != (to < 0)) {
                    const float t = from/(from-to);
                    auto mix = [t](float x,float y) { return x+(y-x)*t; };
                    const float w = mix(prev.rhw,cur.rhw);
                    result.push_back({mix(prev.x,cur.x),mix(prev.y,cur.y),0,w,cur.color,
                        mix(prev.u*prev.rhw,cur.u*cur.rhw)/w,mix(prev.v*prev.rhw,cur.v*cur.rhw)/w});
                }
                if (to >= 0) result.push_back(cur);
                prev = cur;
                from = to;
            }
            polygon.swap(result);
        }
    }
    void appendMovie(BootFrame &frame, const LogoLayer &layer, bool title, unsigned card = 0,
                     bool shadowOnly = false,const AfpSpriteCommand *anchor = nullptr) {
        const auto *package = layer.source ? layer.source : (card == 69 ? postPackages.at(69) : card == 27 ? cautionPackage : card ? cardPackages.at(card) : title ? titlePackage : logoPackage).get();
        if (!layer.visible) return;
        if (!layer.timeline || !package) throw Error("Unbound scene movie");
        const auto &t = *layer.timeline;
        auto index = uint32_t(uint64_t(layer.tick * double(t.fps) / 60.) % layer.frames);
        if (card && (layer.name == "cmp_a" || layer.name == "cmp_b")) {
            index = t.resolveMovieClipFrame(layer.name,cardLeaving ? "out" : "",layer.tick);
            cardFinished = index+1 == layer.frames;
        }
        if (card == 69) {
            index = t.resolveMovieClipFrame(layer.name,openingLabel,layer.tick);
        } else if (card == 27) {
            index = t.playFromIndex(layer.name,13,layer.tick);
        } else if (card == 25) {
            index = t.resolveMovieClipFrame(layer.name,playersLeaving ? "out" : "",layer.tick);
            if (layer.name == "cmp_player" || layer.name == "cmp_tuto") playerEnd = index+1 == layer.frames;
        } else if (anchor && !layer.playing) {
            index = layer.tick;
        } else if (anchor && (card == 55 || card == 68)) {
            index = t.resolveMovieClipFrame(layer.name,"",layer.tick);
        }
        if (layer.source) index = layer.tick;
        std::vector<AfpSpriteCommand> parts;
        try {
            if (&layer == &commonMovies[0]) parts = summaryFrame.sprites;
            else if (&layer == &commonMovies[21]) parts = gaugeFrame.sample(*package,layer,index);
            else if (anchor && card == 11) parts = gradeFrame.sample(*package,layer,index);
            else parts = t.sampleExportedFrame(*package,layer.name,index,layer.options);
        }
        catch (const Error &e) { throw Error(layer.name+" "+e.what()); }
        if (layer.packageId == 40 && (layer.name == "result_score_00" || layer.name == "result_score_01")) {
            const unsigned side = &layer == &postLayers.at(30) || &layer == &postLayers.at(31);
            const auto &numbers = resultNumbers[side];
            std::vector<AfpSpriteCommand> expanded;
            for (auto &part : parts) {
                const auto key = part.instancePath.substr(part.instancePath.rfind('/')+1);
                const auto match = std::find_if(numbers.begin(),numbers.end(),[&](const auto &n) {
                    return !key.empty() && key == n.marker;
                });
                if (match == numbers.end()) { expanded.push_back(std::move(part)); continue; }
                for (unsigned j = 0; j < match->count; ++j) {
                    const auto &entry = match->digits[j];
                    auto digit = part;
                    digit.matrix.tx += digit.matrix.a*entry.offset;
                    digit.matrix.ty += digit.matrix.b*entry.offset;
                    digit.multiply[3] *= entry.alpha;
                    digit.texture = entry.texture;
                    expanded.push_back(std::move(digit));
                }
            }
            parts = std::move(expanded);
        }
        if (layer.packageId == 42 && (layer.name == "friend_card_score" || layer.name == "friend_card_skill")) {
            std::vector<AfpSpriteCommand> expanded;
            const auto skill = layer.name == "friend_card_skill";
            for (auto &part : parts) {
                if (part.instancePath == layer.name+"/friend_card_as_small") {
                    part.texture = "friend_card_as_small_0"+std::to_string(layer.number%10);
                } else if (part.instancePath == layer.name+"/friend_card_as_big") {
                    auto value = std::min(skill ? 9999u : 999999999u,skill ? layer.number/10 : layer.number);
                    const unsigned width = skill ? 4 : unsigned(std::to_string(value).size());
                    if (!skill) part.matrix.tx += 9*int(width-1);
                    do {
                        part.texture = "friend_card_as_big_0"+std::to_string(value%10);
                        expanded.push_back(part);
                        part.matrix.tx -= 18;
                        value /= 10;
                    } while (value);
                    continue;
                }
                expanded.push_back(std::move(part));
            }
            parts = std::move(expanded);
        }
        if (layer.packageId == 90 && (layer.name == "com_base_00" || layer.name == "com_base_01")) {
            const unsigned page = layer.name == "com_base_01";
            if (page != composerPage) return;
            for (unsigned i = page*12; i < (page ? 21u : 12u); ++i) {
                parts.push_back(composerImages[i]);
                if (composerMarks[i].multiply[3] > 0) parts.push_back(composerMarks[i]);
            }
        }
        if (layer.source) {
            const float x = layer.originX-(layer.centered ? float(t.location[1]+t.location[0])/2 : 0);
            const float y = layer.originY-(layer.centered ? float(t.location[3]+t.location[2])/2 : 0);
            const auto &m = layer.placement;
            for (auto &part : parts) {
                part.matrix = composePlacement(m,part.matrix);
                part.matrix.tx += x;
                part.matrix.ty += y;
                part.multiply[3] *= layer.opacity;
                if (layer.afpBlend) part.blend = uint8_t(layer.afpBlend);
                for (auto &clip : part.clips)
                    for (auto &point : clip) {
                        point = {m.a*point[0]+m.c*point[1]+m.tx+x,m.b*point[0]+m.d*point[1]+m.ty+y};
                    }
            }
        }
        if (layer.source && layer.name == "mode_info" && layer.packageId == 17) {
            for (auto &part : parts) {
                if (part.instancePath != "mode_info/mode_info") continue;
                part.texture = modeInfoPicture;
                part.solidColor.reset();
            }
        }
        if (layer.source && layer.name == "mode_info_s_icon" && layer.packageId == 17) {
            for (unsigned i = 0; i < modeIcons.count; ++i) {
                if (modeIcons.labels[i].empty() ||
                    (&layer != &modeLayers.at(6+i) && &layer != &postLayers.at(1+i))) continue;
                for (auto &part : parts) {
                    if (part.instancePath != "mode_info_s_icon/mode_info_s") continue;
                    part.texture = modeIcons.labels[i];
                    part.solidColor.reset();
                }
            }
        }
        if (layer.source && layer.name == "mode") {
            for (auto &part : parts) {
                if (part.instancePath == "mode/characard_b" || part.instancePath == "mode/characard_b_sdw") {
                    part.texture = modeCharacter;
                    part.solidColor.reset();
                    if (part.instancePath == "mode/characard_b_sdw") {
                        part.multiply = {0,0,0,.5f};
                    }
                }
            }
        }
        if (card == 69) {
            openingAreas = {};
            std::vector<AfpSpriteCommand> expanded;
            auto attach = [&](const AfpSpriteCommand &parent, AfpSpriteCommand child) {
                placeChild(parent,child);
                return child;
            };
            auto sample = [&](unsigned slot) {
                const auto &child = postLayers.at(slot);
                const auto frameIndex = child.timeline->resolveMovieClipFrame(child.name,"",child.tick);
                return child.timeline->sampleExportedFrame(*package,child.name,frameIndex);
            };
            for (auto &parent : parts) {
                const bool confirm = parent.instancePath == "opening/deside_bt";
                if (!confirm && parent.instancePath != "opening/characard_select") {
                    expanded.push_back(std::move(parent));
                    continue;
                }
                if (parent.multiply[3] <= 0) continue;
                if (confirm) {
                    const auto &m = parent.matrix;
                    openingAreas[3] = {m.a,m.b,m.c,m.d,m.tx,m.ty,parent.bounds};
                    for (auto &child : sample(3)) expanded.push_back(attach(parent,std::move(child)));
                    continue;
                }
                for (auto &child : sample(1)) {
                    auto part = attach(parent,std::move(child));
                    constexpr std::string_view prefix = "characard_select/characard_select_0";
                    const auto &name = part.instancePath;
                    if (name.size() == prefix.size()+1 && name.compare(0,prefix.size(),prefix)==0 &&
                        name.back() >= '0' && name.back() <= '2') {
                        const auto id = unsigned(name.back()-'0');
                        const auto &m = part.matrix;
                        if (part.multiply[3] > 0) openingAreas[id] = {m.a,m.b,m.c,m.d,m.tx,m.ty,part.bounds};
                        if (id == openingHighlight)
                            for (auto &mark : sample(2)) expanded.push_back(attach(part,std::move(mark)));
                    } else expanded.push_back(std::move(part));
                }
            }
            parts = std::move(expanded);
        }
        if (card == 55 && layer.name == "playdata_in") {
            // Keep the source movie's matrices and draw order at each digit anchor.
            constexpr const char *counts[] = {
                "b_l","b_r","m_l","m_r","h_l","h_r","wh_l","wh_r",
                "fcb_l","fcb_r","fcm_l","fcm_r","fch_l","fch_r","fcwh_l","fcwh_r"
            };
            const auto number = [](unsigned digit) { return "result_as_f_0"+std::to_string(digit); };
            std::vector<AfpSpriteCommand> expanded;
            for (auto &part : parts) {
                const auto key = part.instancePath.substr(part.instancePath.rfind('/')+1);
                const auto match = std::find(std::begin(counts),std::end(counts),key);
                if (match != std::end(counts)) {
                    const auto slot = size_t(match-std::begin(counts));
                    auto value = counters[slot];
                    for (unsigned j = 0; j < 3; ++j,value /= 10) {
                        auto digit = part;
                        const float offset = float((slot%2 ? 28 : 0)-14*int(j));
                        digit.matrix.tx += digit.matrix.a*offset;
                        digit.matrix.ty += digit.matrix.b*offset;
                        if (j && !value) digit.multiply[3] *= 0.3f;
                        digit.texture = number(value%10);
                        expanded.push_back(std::move(digit));
                    }
                    continue;
                }
                const auto suffix = key.substr(key.rfind('_')+1);
                const unsigned place = suffix.size() >= 2 && suffix.front() == '1' ? unsigned(suffix.size()-1) : 0;
                auto digit = [&](unsigned value,unsigned position) {
                    for (unsigned j = 0; j < position; ++j) value /= 10;
                    if (position && !value) return false;
                    part.texture = number(value%10);
                    return true;
                };
                if (key == "name" || key == "id" || key == "torina" || key == "pastel_lvup") continue;
                if (key == "class" && summary.playerClass == -1) continue;
                if (key == "property") {
                    if (summary.missingCharacter) continue;
                    part.texture = "prop_0"+std::to_string(summary.property);
                }
                if (key.rfind("hp_",0) == 0 && !digit(summary.hp,place)) continue;
                if (key.rfind("hit_",0) == 0 && !digit(summary.hit,place)) continue;
                if (key.rfind("level_",0) == 0 && !digit(summary.level+1,key == "level_10")) continue;
                if (key.rfind("rank_",0) == 0 &&
                    (summary.missingCharacter || !digit(summary.rank+1,key == "rank_10"))) continue;
                if (key.rfind("sp_",0) == 0) {
                    const bool decimal = key == "sp_01";
                    unsigned value = summary.skill;
                    if (!decimal) {
                        value /= 10;
                        for (unsigned j = 0; j < place; ++j) value /= 10;
                        if (!value && key != "sp_00") part.multiply[3] *= 0.3f;
                    }
                    part.texture = decimal ? "result_ass_f_0"+std::to_string(value%10) : number(value%10);
                    for (unsigned j = 0; j < 3; ++j) part.multiply[j] *= summary.color[j];
                }
                expanded.push_back(std::move(part));
            }
            parts = std::move(expanded);
        }
        if (card && (layer.name == "cmp_a" || layer.name == "cmp_player" || layer.name == "cmp_tuto")) {
            std::vector<AfpSpriteCommand> expanded;
            for (auto &parent : parts) {
                const bool lower = parent.instancePath == "cmp_player/bt_2p" ||
                                   parent.instancePath == "cmp_tuto/bt_notuto";
                if (parent.instancePath != "cmp_a/bt_guest" && !lower &&
                    parent.instancePath != "cmp_player/bt_1p" && parent.instancePath != "cmp_tuto/bt_tuto") {
                    expanded.push_back(std::move(parent));
                    continue;
                }
                if (parent.multiply[3] <= 0) continue;
                const auto &m = parent.matrix;
                const OriginalProcesses::StartArea area{m.a,m.b,m.c,m.d,m.tx,m.ty,parent.bounds};
                if (card == 19 && !cardLeaving) guestArea = area;
                if (card == 25 && !playersLeaving) playerAreas[lower] = area;
                const auto &guest = card == 19 ? cardIntro[2] : playerMovies[(tutorial ? 4 : 2)+unsigned(lower)];
                for (auto child : guest.timeline->sampleExportedFrame(*package,guest.name,guest.tick%guest.frames,guest.options)) {
                    placeChild(parent,child);
                    expanded.push_back(std::move(child));
                }
            }
            parts = std::move(expanded);
        }
        if (title && prompt && layer.name == "title") {
            std::vector<AfpSpriteCommand> expanded;
            for (auto &part : parts) {
                if (part.instancePath != "title/start") expanded.push_back(std::move(part));
                else if (prompt->layer) {
                    if (prompt->layer == 2 && part.multiply[3] > 0) {
                        const auto &m = part.matrix;
                        startArea = {m.a,m.b,m.c,m.d,m.tx,m.ty,part.bounds};
                    }
                    expandPrompt(expanded,part,1);
                }
            }
            parts = std::move(expanded);
        }
        for (auto &part : parts) {
            if (anchor) placeChild(*anchor,part);
            // 10132850 registers separate clips. The marker supplies placement,
            // including the moving mask, and never contributes its own color.
            if (card == 55) {
                if (part.instancePath == "playdata_in/grade") {
                    const auto grade = std::find_if(gradeMovies.begin(),gradeMovies.end(),
                                                    [](const auto &clip) { return clip.visible; });
                    if (grade != gradeMovies.end() && part.multiply[3] > 0)
                        appendMovie(frame,*grade,false,11,false,&part);
                    continue;
                }
                if (part.instancePath == "playdata_in/characard") {
                    appendMovie(frame,commonMovies[18],false,55,false,&part);
                    continue;
                }
                if (part.instancePath == "playdata_in/pastel") {
                    appendMovie(frame,commonMovies[19],false,55,false,&part);
                    continue;
                }
                if (part.instancePath == "pastel/pastelcard") {
                    appendMovie(frame,commonMovies[20],false,68,false,&part);
                    continue;
                }
                if (part.instancePath == "playdata_in/pastel_lvgauge") {
                    appendMovie(frame,commonMovies[21],false,55,false,&part);
                    continue;
                }
                if (part.instancePath == "characard/characard_s") {
                    part.texture = layer.portrait;
                    part.solidColor.reset();
                }
            }
            auto source = layer.source;
            auto packageId = source ? layer.packageId : card;
            if (packageId == 42 && layer.name == "card" &&
                (part.instancePath == "card/card_base_sdw") != shadowOnly) continue;
            if (source && packageId == 42 && layer.name.find("jump_") == 0) {
                for (unsigned i = 0; i < jumpPaths.size(); ++i) {
                    if (part.instancePath != jumpPaths[i].first || jumpPaths[i].first.empty()) continue;
                    part.texture = jumpPaths[i].second;
                    if (!jumpGroups[i]) part.multiply[3] *= .5f;
                }
            }
            if (source && packageId == 42 && part.instancePath == "music/position_range_l") {
                part.texture = "position_point";
                part.solidColor.reset();
                part.matrix.tx += scrollMarker+(part.bounds[1]+part.bounds[0])*.5f;
                part.matrix.ty += (part.bounds[3]+part.bounds[2])*.5f;
                const auto &uv = source->texture(part.texture).uvRect;
                const float w = float(uv[1]-uv[0]), h = float(uv[3]-uv[2]);
                part.bounds = {-w*.5f,w*.5f,-h*.5f,h*.5f};
            }
            if (source && packageId == 42 && part.instancePath == "friend_card/characard_s") {
                source = smallCharacterPackage.get();
                packageId = 103;
                part.texture = layer.portrait.empty() ? "characard_s_999" : layer.portrait;
                part.solidColor.reset();
            }
            if (source && packageId == 42 && part.instancePath == "card/mjs") {
                source = smallJackets.at(layer.jacketBank).get();
                if (!source || layer.portrait.empty()) throw Error("Unbound card jacket");
                packageId = 105+layer.jacketBank;
                part.texture = layer.portrait;
                part.solidColor.reset();
            }
            if (source && packageId == 40 && part.instancePath == "characard_rankup/characard") {
                source = &stagePackage(75);
                packageId = 75;
                part.texture = layer.portrait;
                part.solidColor.reset();
            }
            if (source && ((packageId == 38 && part.instancePath == "vs_player/characard_s") ||
                           (packageId == 40 && part.instancePath == "result_score_00/characard_s"))) {
                source = smallCharacterPackage.get();
                packageId = 103;
                part.texture = layer.portrait;
                part.solidColor.reset();
            }
            if (source && packageId == 38 && (part.instancePath == "stamp_icon/stamp_icon" ||
                part.instancePath == "stamp_hukidashi/stamp_icon")) {
                source = &stagePackage(10);
                packageId = 10;
                part.texture = layer.portrait;
                part.solidColor.reset();
            }
            if (source && (((packageId == 42 || packageId == 38) && part.instancePath == "main/mj") ||
                           (packageId == 40 && part.instancePath == "music_main/mj"))) {
                if (!largeJacket) throw Error("Unbound selection jacket");
                source = largeJacket.get();
                packageId = 104;
                part.texture = jacketKey;
                part.solidColor.reset();
            }
            if (source && packageId == 90 && part.instancePath == layer.name+"/mjs") {
                auto found = std::find_if(composerImages.begin(),composerImages.end(),[&](const auto &image) {
                    return image.texture == part.texture;
                });
                if (found == composerImages.end()) throw Error("Missing event image binding");
                const auto bank = composerBanks[size_t(found-composerImages.begin())];
                source = smallJackets.at(bank).get();
                packageId = 105+bank;
            }
            if (source && packageId == 76 && !layer.portrait.empty() && part.instancePath == "fcard/characard_s") {
                source = smallCharacterPackage.get();
                packageId = 103;
                part.texture = layer.portrait;
                part.solidColor.reset();
            }
            if (source && packageId == 13 && !unlockImages.empty()) {
                auto image = unlockImages.find(part.instancePath);
                if (image != unlockImages.end()) {
                    source = image->second.source;
                    packageId = image->second.package;
                    part.texture = image->second.key;
                    part.solidColor.reset();
                }
            }
            if (part.blend != 0 && part.blend != 8)
                throw Error("Unsupported movie blend");
            int left = 0, top = 0, right = 768, bottom = 1360;
            if (layer.source && layer.layerMask) {
                const auto &mask = *layer.layerMask;
                left = std::max(left,mask[0]);
                top = std::max(top,mask[1]);
                right = std::min(right,mask[0]+mask[2]);
                bottom = std::min(bottom,mask[1]+mask[3]);
            }
            bool rotated = false;
            for (const auto &q : part.clips) {
                if (q[0][0] != q[2][0] || q[1][0] != q[3][0] ||
                    q[0][1] != q[1][1] || q[2][1] != q[3][1])
                    { rotated = true; continue; }
                auto edge = [](float v) {
                    if (!std::isfinite(v)) throw Error("Invalid movie mask");
                    return int(std::ceil(std::clamp(v,0.f,1360.f) - 0.5f));
                };
                left = std::max(left, edge(std::min(q[0][0],q[1][0])));
                right = std::min(right, edge(std::max(q[0][0],q[1][0])));
                top = std::max(top, edge(std::min(q[0][1],q[2][1])));
                bottom = std::min(bottom, edge(std::max(q[0][1],q[2][1])));
            }
            if (left >= right || top >= bottom) continue;
            auto rgba = part.multiply;
            if (part.solidColor)
                for (unsigned i = 0; i < 4; ++i) rgba[i] *= (*part.solidColor)[i];
            auto byte = [](float f) { return uint32_t(std::lround(std::clamp(f,0.f,1.f)*255)); };
            const auto color = (byte(rgba[3])<<24) | (byte(rgba[0])<<16) | (byte(rgba[1])<<8) | byte(rgba[2]);
            const auto &m = part.matrix;
            auto vertex = [&](unsigned u, unsigned v) {
                const float x = part.bounds[u], y = part.bounds[2+v];
                const auto point = m.project(x,y);
                return FontVertex{point[0]-0.5f,point[1]-0.5f,0,point[2],color,float(u),float(v)};
            };
            if (source && layer.name == "mode" && part.texture == modeCharacter && !modeCharacter.empty()) {
                source = characterPackage.get();
                packageId = 7;
            }
            if (source && layer.name == "mode_info_s_icon" && !part.texture.empty() &&
                part.instancePath == "mode_info_s_icon/mode_info_s") {
                source = &stagePackage(15);
                packageId = 15;
            }
            if (source && layer.name == "mode_info" && part.instancePath == "mode_info/mode_info") {
                source = &stagePackage(16);
                packageId = 16;
            }
            const auto texture = movieTexture(part.texture,title,packageId,source);
            if (rotated) {
                std::vector<FontVertex> polygon{vertex(0,0),vertex(1,0),vertex(1,1),vertex(0,1)};
                for (const auto &clip : part.clips) clipMovie(polygon,clip);
                for (size_t j = 2; j < polygon.size(); j += 2) {
                    const auto &last = polygon[std::min(j+1,polygon.size()-1)];
                    frame.sprites.push_back({texture,
                        {polygon[0],polygon[j-1],polygon[j],polygon[0],polygon[j],last},
                        part.blend==8,{0,0,768,1360}});
                    frame.clearOnly = false;
                }
                continue;
            }
            frame.sprites.push_back({texture,
                {vertex(0,0),vertex(1,0),vertex(0,1),vertex(1,0),vertex(0,1),vertex(1,1)},part.blend==8,
                {uint32_t(left),uint32_t(top),uint32_t(right-left),uint32_t(bottom-top)}});
            frame.clearOnly = false;
        }
    }
    void appendStageSprite(BootFrame &frame,const PresentationSprite &sprite) {
        const bool portrait = sprite.package == "characard_s_00";
        const unsigned id = portrait ? 103 : stagePackageId(sprite.package);
        const auto &pkg = portrait ? *smallCharacterPackage : stagePackage(id);
        auto rgba = sprite.multiply;
        if (sprite.solidColor)
            for (unsigned i = 0; i < 4; ++i) rgba[i] *= (*sprite.solidColor)[i];
        rgba[3] *= sprite.alpha;
        if (rgba[3] <= 0) return;
        auto byte = [](float value) { return uint32_t(std::lround(std::clamp(value,0.f,1.f)*255)); };
        const auto tint = (byte(rgba[3])<<24)|(byte(rgba[0])<<16)|(byte(rgba[1])<<8)|byte(rgba[2]);
        auto vertex = [&](unsigned index) {
            const auto &p = sprite.quad[index];
            return FontVertex{p.x-.5f,p.y-.5f,0,1,tint,float(index&1),float(index<2)};
        };
        std::vector<FontVertex> poly{vertex(2),vertex(3),vertex(1),vertex(0)};
        for (const auto &clip : sprite.clips) {
            AfpClipQuad q{};
            for (unsigned i = 0; i < 4; ++i) q[i] = {clip[i].x,clip[i].y};
            clipMovie(poly,q);
        }
        if (poly.size() < 3) return;
        const auto handle = movieTexture(sprite.texture,false,id,&pkg);
        for (size_t j = 2; j < poly.size(); j += 2) {
            frame.sprites.push_back({handle,{poly[0],poly[j-1],poly[j],poly[0],poly[j],
                poly[std::min(j+1,poly.size()-1)]},sprite.blend == 8,{0,0,768,1360}});
            frame.clearOnly = false;
        }
    }
    std::unique_ptr<OriginalFonts> fonts;
    // AFP and AFPU use 32-bit offsets in their local arenas. Render backends
    // and order-table owners live on the native side of the boundary.
    std::array<uint8_t, 140> system{};
    std::array<uint8_t, 456> render{};
    std::array<uint8_t, 64> scratch{};
    std::array<uint8_t, 0x1180> work{};
    uint32_t table = 0, utilitySystem = 0, packages = 0, package = 0, font = 0, primary = 0,
             secondary = 0;
    std::unique_ptr<Bm2dMemory::Block[]> blocks;
    struct UserLayer {
        uint32_t id = 0, record = 0, helper = 0;
        std::array<uint32_t, 2> params{};
        Bm2dMemory::Block vertices;
    };
    std::array<UserLayer, 2> progress{};
    UserLayer background, memoryList, memoryPlate;
    uint32_t createUserLayer(UserLayer &layer,uint32_t i,uint32_t n,uint32_t kind,uint32_t priority) {
        auto &s = *this;
        layer.vertices = s.memory->allocate(n);
        s.info.primitiveBytes += n;
        if (!s.layerTable || i >= s.system[8]) {
            const uint8_t capacity = i < 8 ? 8 : 16;
            const auto table = s.afp->allocate(4*capacity);
            auto *slots = s.afp->view(table).data;
            std::memset(slots,0,4*capacity);
            if (s.layerTable) {
                std::memcpy(slots,s.afp->view(s.layerTable).data,4*s.system[8]);
                s.afp->release(s.layerTable);
            }
            s.layerTable = table;
            put(s.system.data() + 24, s.layerTable);
            s.system[8] = capacity;
        }
        layer.record = s.afp->allocate(264);
        put(s.afp->view(s.layerTable).data + 4 * i, layer.record);
        auto *p = s.afp->view(layer.record).data;
        std::memset(p, 0, 264);
        layer.helper = s.afp->allocate(188);
        std::memset(s.afp->view(layer.helper).data, 0, 188);
        const uint16_t gen = uint16_t(word(s.system.data() + 4));
        const auto next = uint16_t(gen + 1);
        std::memcpy(s.system.data() + 4, &next, 2);
        const auto handle = 0x10000000u | ((gen & 2047u) << 16) | i;
        layer.id = kind;
        put(p + 16, 0x28000000);
        put(p + 20, handle);
        put(p + 24, 0x1208);
        put(p + 28, 1);
        put(p + 36, priority);
        put(p + 48, 0x3f800000);
        put(p + 68, 1807);
        put(p + 72, 575);
        put(p + 100, 1487872781);
        put(p + 164, layer.helper);
        return handle;
    }
    void releaseMemoryLayers() noexcept {
        auto release = [&](UserLayer &layer,unsigned slot,unsigned bytes) {
            if (layer.record) {
                put(afp->view(layerTable).data+slot*4,0);
                if (layer.helper) afp->release(layer.helper);
                afp->release(layer.record);
            }
            if (layer.vertices) info.primitiveBytes -= bytes;
            layer = {};
        };
        release(memoryPlate,10,120);
        release(memoryList,9,120*1024);
    }
    void releaseBackground() noexcept {
        if (background.record) {
            put(afp->view(layerTable).data+8*4,0);
            if (background.helper) afp->release(background.helper);
            afp->release(background.record);
        }
        if (background.vertices) info.primitiveBytes -= 120;
        background = {};
        info.tutorialLayer = info.modeLayer = 0;
        if (afp) info.afp = afp->stats();
        if (memory) info.counters = memory->counters();
    }
    uint32_t displayCheck = 0;
    struct TemporarySprite {
        uint32_t record = 0, helper = 0, bitmap = 0, handle = 0;
    };
    // The first AFP group has eight places. Two belong to update progress.
    std::array<TemporarySprite, 6> temporary{};
    uint32_t layerTable = 0;
    enum class Binding { none, direct, utilities };
    Binding renderBinding = Binding::none;
    // 101885B0..10188690: CRT construction precedes the indexed reset calls.
    Bytes resources = Bytes(256 * 792), spritesA = Bytes(4096 * 548), spritesB = Bytes(4096 * 548);
    Bytes layers = Bytes(2048 * 556), names = Bytes(2048 * 520), draws = Bytes(2 * 86088);
    bool started = false, closed = false;
    Impl() {
        for (size_t i = 0; i < 256; ++i)
            put(resources.data() + 792 * i + 4, 16);
        resetSprites();
        resetLayers();
        resetNames();
    }
    void resetSprites() {
        // Both sprite banks use CSprite -> CLayerBase at +8. The native type
        // is the binding, so no x86 vtable address is stored in the first word.
        for (auto *bank : {&spritesA, &spritesB})
            for (size_t i = 0; i < 4096; ++i) {
                auto *row = bank->data() + 548 * i;
                resetName(row + 8);
                put(row + 4, 0);
                put(row + 528, 0);
                put(row + 532, 0);
            }
    }
    void resetLayers() {
        for (size_t i = 0; i < 2048; ++i) {
            auto *row = layers.data() + 556 * i;
            resetName(row + 8);
            put(row + 4, 0);
            put(row + 528, 0);
            put(row + 532, 0);
            put(row + 548, 1);
            put(row + 552, UINT32_MAX);
        }
    }
    void resetNames() {
        for (size_t i = 0; i < 2048; ++i)
            resetName(names.data() + 520 * i);
    }
    void streams() {
        // 10001960: allocate each group of eight together. The first heap is
        // initialized to FF, so each twenty-byte stream must be explicitly reset.
        constexpr uint32_t count = 2048;
        table = afp->allocate(count * 4);
        auto *slots = afp->view(table).data;
        for (uint32_t i = 0; i < count; i += 8) {
            auto offset = afp->allocate(8 * 20);
            auto *p = afp->view(offset).data;
            for (uint32_t j = 0; j < 8; ++j) {
                put(slots + 4 * (i + j), offset + j * 20);
                std::memset(p + j * 20, 0, 20);
            }
        }
        put(system.data() + 20, table);
        put(system.data() + 52, 4);
        const uint16_t n = count;
        std::memcpy(system.data() + 6, &n, 2);
        system[0] = 1;
        put(system.data() + 56, 8 | 16);
        info.streams = count;
        info.policy = system[0];
        info.attributes = word(system.data() + 56);
    }
    void utilities() {
        // 10001020 calls with no configuration node. The flag and capacity
        // defaults come from 10025040 in the selected AFPU image.
        utilitySystem = utility->allocate(12);
        packages = utility->allocate(4);
        package = utility->allocate(72);
        put(utility->view(packages).data, package);
        auto *p = utility->view(package).data;
        info.packageId = 0x30000000;
        put(p, info.packageId);
        put(p + 4, 1);
        p[26] = 1;
        const auto label = utility->allocate(12);
        std::memcpy(utility->view(label).data, "afpu_sys", 9);
        put(p + 56, label);
        font = utility->allocate(16);
        put(render.data() + 76, 0x3f800000);
        put(render.data() + 80, 0x447a0000);
        info.renderCapacity = 1024;
        info.secondaryCapacity = 9;
        put(render.data() + 4, info.renderCapacity);
        put(render.data() + 12, info.secondaryCapacity);
        render[1] = uint8_t(info.secondaryCapacity);
    }
    void bindRender() {
        // The utility wrapper supersedes the direct AFP rendering parameters.
        primary = utility->allocate(info.renderCapacity * 24);
        secondary = utility->allocate(info.secondaryCapacity * 12);
        put(render.data() + 88, primary);
        put(render.data() + 92, secondary);
        renderBinding = Binding::utilities;
    }
    void parameters() {
        // 10015240 releases the first table before expanding to 4,096 rows.
        utility->release(primary);
        primary = 0;
        info.renderCapacity = 4096;
        put(render.data() + 4, info.renderCapacity);
        primary = utility->allocate(24 * info.renderCapacity);
        put(render.data() + 88, primary);
        auto *p = utility->view(utilitySystem).data;
        auto attrs = word(p);
        attrs &= ~4u;
        attrs |= 8u;
        attrs |= 16u;
        put(p, attrs);
        info.utilityAttributes = attrs;
    }
    void start(AvsDescriptors &d, AvsMutexes &m, Bm2dDevice &gpu, const Log &log,
               const Before &before) {
        const auto enter = [&](Part part) {
            if (before)
                before(part);
        };
        enter(Part::allocator);
        memory = std::make_unique<Bm2dMemory>(d, m);
        info.allocatorMutex = memory->token();
        enter(Part::boot);
        enter(Part::afpArena);
        afp = std::make_unique<AfpHeap>(0x1400000, AfpHeap::Fill::afp);
        enter(Part::afpBoot);
        if (log)
            log("afp-sys: AFP ver2.10.5t11\n");
        put(system.data() + 72, 0x3f000000);
        renderBinding = Binding::direct;
        enter(Part::streams);
        streams();
        enter(Part::utilityArena);
        utility = std::make_unique<AfpHeap>(0x4800000, AfpHeap::Fill::utilities);
        enter(Part::utilityBoot);
        utilities();
        enter(Part::renderParams);
        bindRender();
        enter(Part::viewport);
        auto viewport = gpu.bmViewport();
        info.width = viewport[0];
        info.height = viewport[1];
        if (!info.width || !info.height)
            throw Error("BM2D viewport unavailable");
        enter(Part::effects);
        device = &gpu;
        info.effects = gpu.bmInstallEffects();
        if (info.effects != 7)
            throw Error("BM2D requires all seven pixel effects");
        enter(Part::parameters);
        parameters();
        scratch.fill(0);
        enter(Part::resources);
        resourcesLock = std::make_unique<AvsServiceMutex>(d, m, "BM2D resources");
        info.resourceMutex = resourcesLock->token();
        for (uint32_t i = 0; i < 256; ++i)
            put(resources.data() + 792 * i, i);
        info.resources = 256;
        enter(Part::slots);
        blocks = std::make_unique<Bm2dMemory::Block[]>(3);
        blocks[0] = memory->allocate(1212);
        // The source does not initialize the third word of each slot. Use
        // deterministic padding rather than exposing prior malloc contents.
        std::memset(blocks[0].get(), 0, 1212);
        for (uint32_t i = 0; i < 101; ++i) {
            auto *p = blocks[0].get() + i * 12;
            put(p, i);
            put(p + 4, 1); // one-based owner binding
        }
        blocks[1] = memory->allocate(202);
        blocks[2] = memory->allocate(28);
        std::memset(blocks[2].get(), 0, 28);
        std::memset(blocks[1].get(), 0, 202);
        work.fill(0);
        info.slots = 101;
        info.counters = memory->counters();
        enter(Part::capabilities);
        info.colorWrite = gpu.bmColorWrite();
        info.afp = afp->stats();
        info.utility = utility->stats();
        info.initialized = true;
        enter(Part::reset);
        enter(Part::sprites);
        resetSprites();
        info.sprites = 8192;
        enter(Part::layers);
        resetLayers();
        info.layers = 2048;
        enter(Part::names);
        resetNames();
        info.names = 2048;
        enter(Part::drawBuffers);
        for (size_t i = 0; i < 2; ++i) {
            auto *p = draws.data() + i * 86088;
            std::memset(p, 0, 24);
            put(p + 4, UINT32_MAX);
        }
        info.drawBuffers = 2;
        info.reset = true;
    }
    void submitPanel(const BootPanel &panel, BootFrame &frame, bool dialog) {
        // 1002AC30 consumes the next temporary CSprite. 1002AF20 creates
        // once and 1002AFE0 changes the image on subsequent display passes.
        if (panel.level > 100 || frame.sprites.size() >= temporary.size())
            throw Error("Invalid temporary sprite layer");
        const auto index = uint32_t(frame.sprites.size());
        auto &[spriteRecord, spriteHelper, spriteBitmap, handle] = temporary[index];
        const auto bitmap = residents->bitmap(panel.image);
        if (!bitmap.width || !bitmap.height)
            throw Error("Empty boot error sprite");
        if (!spriteRecord) {
            // AFP 100033A0 / 10003470. Reuse the current eight-slot table
            // and the same generation sequence as streams and user layers.
            spriteRecord = afp->allocate(264);
            spriteHelper = afp->allocate(188);
            spriteBitmap = afp->allocate(32);
            auto *p = afp->view(spriteRecord).data;
            std::memset(p, 0, 264);
            auto *helper = afp->view(spriteHelper).data;
            std::memset(helper, 0, 188);
            put(helper + 36, 0x12);
            put(afp->view(layerTable).data + 4 * (index + 2), spriteRecord);
            const uint16_t gen = uint16_t(word(system.data() + 4)), next = uint16_t(gen + 1);
            std::memcpy(system.data() + 4, &next, 2);
            handle = 0x10000000u | ((gen & 2047u) << 16) | (index + 2);
            put(p + 16, 0x20000000);
            put(p + 20, handle);
            put(p + 48, 0x3f800000);
            put(p + 68, 1807);
            put(p + 72, 575);
            put(p + 100, 1487872781);
            put(p + 164, spriteHelper);
            put(p + 208, spriteBitmap);
            put(spritesB.data() + 548 * index + 4, handle);
            info.afp = afp->stats();
        }
        auto *p = afp->view(spriteRecord).data;
        put(p + 24, 0x608);
        put(p + 28, 1);
        put(p + 32, (bitmap.height << 16) | bitmap.width);
        put(p + 36, 100 - panel.level);
        const bool center = displayCheck == OriginalTestDisplay::touchPanel;
        const float x = float(panel.x) - (center ? bitmap.width * 0.5f : 0);
        const float y = float(panel.y) - (center ? bitmap.height * 0.5f : 0);
        std::memcpy(p + 124, &x, 4);
        std::memcpy(p + 128, &y, 4);
        auto *data = afp->view(spriteBitmap).data;
        put(data, bitmap.sheet);
        put(data + 4, bitmap.width);
        put(data + 8, bitmap.height);
        std::memcpy(data + 12, bitmap.uv.data(), 16);
        put(data + 28, bitmap.name);
        if (dialog) {
            info.dialogLayer = handle;
            info.dialogImage = bitmap.id;
            info.dialogSheet = bitmap.sheet;
            info.dialogWidth = bitmap.width;
            info.dialogHeight = bitmap.height;
        }
        // Pretransformed screen vertices: the screen shader restores the
        // D3D9 half-pixel offset. Keep the original sheet UVs, not a crop.
        const auto vertex = [&](unsigned right, unsigned bottom) {
            return FontVertex{x - 0.5f + right * bitmap.width,
                              y - 0.5f + bottom * bitmap.height,
                              0,
                              1,
                              0xffffffu | (uint32_t(panel.alpha)<<24),
                              bitmap.uv[right],
                              bitmap.uv[2 + bottom]};
        };
        frame.sprites.push_back(
            {bitmap.sheet,
             {vertex(0, 0), vertex(1, 0), vertex(0, 1), vertex(1, 0), vertex(0, 1), vertex(1, 1)}});
    }
    BootFrame compose(const std::vector<BootLabel> &lines, const BootPanel *panels, size_t count,
                      bool dialog, const TestGeometry &geometry = {}) {
        const bool clearOnly = !dialog && lines.empty() && !count;
        if (info.advances != info.submissions + 1 || (!layerTable && !clearOnly))
            throw Error("Missing BM2D layer list");
        // An idle progress component emits empty spans. A child dispatch
        // can relinquish both primitives while its parent is dormant.
        for (uint32_t i = 0; i < progress.size(); ++i) {
            auto &layer = progress[i];
            if (!layer.id && !dialog)
                continue;
            if (!layer.vertices || !layer.id)
                throw Error("Unbound progress primitive");
            layer.params = {0, i + 1};
        }
        BootFrame frame;
        if (!geometry.triangles.empty() || !geometry.lines.empty() || displayCheck) {
            const bool touch = displayCheck == OriginalTestDisplay::touchPanel;
            if (!displayCheck || clearOnly || dialog || (touch ? geometry.lines.empty() : geometry.triangles.empty()))
                throw Error("Display check primitive owner missing");
            // 10029430 publishes count and vertex storage. Snapshot the
            // submitted span before end-of-pass removal frees that storage.
            auto publish = [&](unsigned slot, const auto &source, auto &snapshot, size_t stride) {
                auto &layer = progress[slot];
                if (!layer.vertices || source.size() % stride || source.size() / stride > (touch && slot ? 4096u : 1024u))
                    throw Error("Invalid display check primitive span");
                layer.params[0] = uint32_t(source.size() / stride);
                const auto n = source.size() * sizeof(TestGeometry::Vertex);
                if (!n) return;
                std::memcpy(layer.vertices.get(), source.data(), n);
                snapshot.resize(source.size());
                std::memcpy(snapshot.data(), layer.vertices.get(), n);
            };
            publish(0, geometry.triangles, frame.geometry.triangles, 6);
            if (!geometry.lines.empty())
                publish(1, geometry.lines, frame.geometry.lines, 2);
        }
        frame.clearOnly = clearOnly;
        for (size_t i = 0; i < count; ++i)
            submitPanel(panels[i], frame, dialog);
        frame.glyphs = fonts->compose(lines,blocks[1].get(),&frame.cabinetGlyphBegin);
        ++info.submissions;
        return frame;
    }
    void stop() noexcept {
        if (closed)
            return;
        closed = true;
        releaseMemoryLayers();
        releaseBackground();
        for (auto t = temporary.rbegin(); t != temporary.rend(); ++t)
            for (auto offset : {t->bitmap, t->helper, t->record})
                if (offset)
                    afp->release(offset);
        for (auto i = progress.rbegin(); i != progress.rend(); ++i) {
            i->vertices.reset();
            if (i->helper)
                afp->release(i->helper);
            if (i->record)
                afp->release(i->record);
        }
        if (layerTable)
            afp->release(layerTable);
        fonts.reset();
        releaseMenu();
        releasePost();
        smallJackets = {};
        releaseCaution();
        releaseCardTextures();
        cardIntro = {};
        newMovies = {};
        secondMovies = {};
        nameMovies = {};
        nameKeys = {};
        playerMovies = {};
        rivalMovies = {};
        startMovies = {};
        commonMovies = {};
        gradeMovies = {};
        cardPackages.clear();
        releaseTitle();
        releaseLogo();
        rippleFrames.clear();
        if (auto layer = fadeTextures.lock()) layer->release();
        fadeTextures.reset();
        fadeSubmission.reset();
        residents.reset();
        blocks.reset();
        resourcesLock.reset();
        if (device) {
            device->bmReleaseEffects();
            device = nullptr;
        }
        renderBinding = Binding::none;
        afp.reset();
        utility.reset();
        memory.reset();
        info = {};
    }
    ~Impl() {
        stop();
    }
};
OriginalBm2d::OriginalBm2d() : impl_(std::make_unique<Impl>()) {}
OriginalBm2d::~OriginalBm2d() = default;
void OriginalBm2d::start(AvsDescriptors &d, AvsMutexes &m, Bm2dDevice &gpu, const Log &log,
                         const Before &before) {
    if (impl_->started || impl_->closed)
        throw Error("BM2D already entered or stopped");
    impl_->started = true;
    try {
        impl_->start(d, m, gpu, log, before);
    } catch (...) {
        impl_->stop();
        throw;
    }
}
void OriginalBm2d::startResidents(const OriginalGameTables &tables, AvsNativeFilesystem &files,
                                  AvsTasks &tasks, const OriginalResident::Before &before,
                                  const std::function<void()> &cancel) {
    auto &s = *impl_;
    if (!s.info.reset || s.residents)
        throw Error("BM2D resident dispatch is out of order");
    s.residents.reset(new OriginalResident({*s.device, *s.resourcesLock, s.resources.data(),
                                           s.system.data(), *s.afp, *s.utility, s.table, s.packages}));
    s.residents->start(tables, files, tasks, before, cancel);
}
const OriginalResident &OriginalBm2d::residents() const {
    if (!impl_->residents) throw Error("BM2D resident files are not bound");
    return *impl_->residents;
}
void OriginalBm2d::startFonts(const OriginalFontTables &tables, AvsMountRegistry &files,
                              std::shared_ptr<OriginalFontDevice> device,
                              const OriginalFonts::Before &before, const OriginalFonts::Cancel &cancel) {
    auto &s = *impl_;
    if (!s.info.reset || s.fonts) throw Error("BM2D font initialization is out of order");
    s.fonts = std::make_unique<OriginalFonts>();
    try {
        s.fonts->start(tables, files, std::move(device), *s.memory, *s.device,
                       s.blocks[2].get(), s.work.data(), before, cancel);
    } catch (...) {
        s.fonts.reset();
        throw;
    }
}
const OriginalFonts &OriginalBm2d::fonts() const {
    if (!impl_->fonts) throw Error("BM2D font manager is not bound");
    return *impl_->fonts;
}
OriginalFonts &OriginalBm2d::fonts() {
    if (!impl_->fonts)
        throw Error("BM2D font manager is not bound");
    return *impl_->fonts;
}
void OriginalBm2d::clearTemporarySprites() {
    auto &s = *impl_;
    for (auto &sprite : s.temporary)
        if (sprite.record)
            put(s.afp->view(sprite.record).data + 28,0);
}
void OriginalBm2d::advanceBootFrame(float seconds) {
    auto &s = *impl_;
    if (!s.info.reset || !s.residents || !s.fonts || s.info.advances != s.info.submissions ||
        !(seconds > 0))
        throw Error("Invalid BM2D boot frame");
    // Advance before process updates so a newly started title shows frame zero.
    advanceTitle();
    // 1002AB80 hides, but does not destroy, the previous temporary sprite.
    clearTemporarySprites();
    s.info.elapsed += seconds;
    s.resetNames();
    std::memset(s.blocks[1].get(), 0, 202);
    s.fonts->beginFrame();
    s.residents->updateBootList();
    ++s.info.advances;
}
std::array<uint32_t, 2> OriginalBm2d::createProgressLayers() {
    return createLayers(0);
}
std::array<uint32_t, 2> OriginalBm2d::createLayers(uint32_t check) {
    auto &s = *impl_;
    if (!s.afp || !s.info.reset || s.progress[0].record || s.progress[1].record)
        throw Error("Invalid progress layer creation");
    // 10136E40 uses four line entries per rectangle. The display checks
    // use 1024 entries per requested layer and share the AFP generation.
    const uint32_t count = check == OriginalTestDisplay::screen ? 1 : 2;
    try {
        for (uint32_t i = 0; i < count; ++i) {
            auto &layer = s.progress[i];
            const uint32_t n = i ? (check == OriginalTestDisplay::color ? 1024 : 4096) * 40 : 1024 * 120;
            const auto priority = check == OriginalTestDisplay::touchPanel ? 81 + i : check ? 83 : 99 + i;
            const auto handle = s.createUserLayer(layer,i,n,i ? 1 : 3,priority);
            s.info.progressLayers[i] = handle;
        }
    } catch (...) {
        releaseLayers();
        throw;
    }
    s.displayCheck = check;
    s.info.afp = s.afp->stats();
    s.info.counters = s.memory->counters();
    return s.info.progressLayers;
}
void OriginalBm2d::setDisplayCheck(uint32_t id) {
    if (id == 0) {
        if (impl_->displayCheck)
            releaseLayers();
        return;
    }
    if (id != OriginalTestDisplay::touchPanel && id != OriginalTestDisplay::screen && id != OriginalTestDisplay::color)
        throw Error("Unknown display check");
    createLayers(id);
}
void OriginalBm2d::setProgressEnabled(bool enabled) {
    auto &s = *impl_;
    if (!s.afp || s.displayCheck)
        throw Error("No active AFP owner");
    if (enabled) {
        if (!s.progress[0].record)
            createProgressLayers();
        return;
    }
    releaseLayers();
}
void OriginalBm2d::releaseLayers() {
    auto &s = *impl_;
    s.displayCheck = 0;
    // 10136D80: leave the group and temporary sprite bindings alive.
    for (size_t index = 0; index < s.progress.size(); ++index) {
        auto &layer = s.progress[index];
        if (!layer.record) {
            layer = {};
            continue;
        }
        put(s.afp->view(s.layerTable).data + 4 * index, 0);
        if (layer.helper)
            s.afp->release(layer.helper);
        s.afp->release(layer.record);
        layer = {};
    }
    s.info.primitiveBytes = (s.background.vertices ? 120 : 0) +
        (s.memoryList.vertices ? 120*1024 : 0) + (s.memoryPlate.vertices ? 120 : 0);
    s.info.progressLayers = {};
    s.info.afp = s.afp->stats();
    s.info.counters = s.memory->counters();
}
void OriginalBm2d::bindCardGraphics(OriginalProcesses::CardEntry &card, const OriginalGameTables &tables,
                                    AvsNativeFilesystem &files, uint32_t language) {
    card.release = [this] {
        impl_->playerMovies = {};
        impl_->rivalMovies = {};
        impl_->startMovies = {};
        impl_->commonMovies = {};
        impl_->gradeMovies = {};
        impl_->nameKeys = {};
        impl_->nameMovies = {};
        impl_->secondMovies = {};
        impl_->newMovies = {};
        impl_->releaseCardTextures();
        impl_->cardIntro = {};
        impl_->cardPackages.clear();
    };
    auto bindMovies = [this](const auto &descriptors, auto &destination, bool intro, unsigned row = 19) {
        auto &s = *impl_;
        if (!s.cardPackages.count(row) || (row != 11 && !s.cardPackages.count(row+1)))
            throw Error("Card packages unavailable");
        const AfpPackage *common = nullptr;
        if (row == 55) {
            const auto &bank = residents();
            const auto &state = bank.state();
            const auto first = std::find(state.rows.begin(),state.rows.end(),0u);
            if (first == state.rows.end()) throw Error("Common resident missing");
            common = &bank.package(state.packageIds.at(size_t(first-state.rows.begin())));
        }
        std::decay_t<decltype(destination)> layers{};
        for (size_t i = 0; i < layers.size(); ++i) {
            // The common panel mixes cmn.ifs, playdata.ifs and p_wear.ifs.
            const auto &package = common && i >= 15 && i <= 17 ? *common :
                                  *s.cardPackages.at(common && i == 20 ? 68 : row);
            const auto &desc = descriptors[i];
            auto &layer = layers[i];
            layer.name = desc.name;
            layer.playing = desc.play;
            layer.level = desc.level;
            layer.timeline = std::make_unique<AfpTimeline>(package.movieBytes(layer.name),
                                                           package.bitStreamBytes(layer.name));
            const auto &t = *layer.timeline;
            const auto symbol = t.exports.at(layer.name);
            for (const auto &tag : t.root->tags)
                if (tag.sprite && tag.id == symbol) layer.frames = uint32_t(tag.sprite->frames.size());
            if (!layer.frames) throw Error("Empty card export");
            if (intro) t.sampleExportedFrame(package,layer.name,0,layer.options);
        }
        destination = std::move(layers);
    };
    card.cueIntro = [this](unsigned slot) {
        auto &layers = impl_->cardIntro;
        if (slot >= 2 || !layers[slot].timeline) throw Error("Unbound card intro");
        for (auto &layer : layers) layer.visible = false;
        impl_->guestArea = {};
        impl_->cardLeaving = impl_->cardFinished = false;
        layers[2].tick = 0;
        auto &layer = layers[slot];
        layer.visible = layer.playing = true;
        layer.tick = 0;
    };
    card.guestArea = [this] { return impl_->guestArea; };
    card.introOut = [this] {
        auto &layers = impl_->cardIntro;
        auto &active = layers[layers[1].visible ? 1 : 0];
        if (!active.visible) throw Error("Card exit without active movie");
        active.tick = 0;
        impl_->guestArea = {};
        impl_->cardLeaving = true;
        impl_->cardFinished = false;
    };
    card.hideIntro = [this] {
        for (auto &layer : impl_->cardIntro) layer.visible = layer.playing = false;
        impl_->guestArea = {};
    };
    card.introFinished = [this] { return impl_->cardFinished; };
    card.drawIntro = [this] { impl_->cardSubmitted = true; };
    card.drawIntroLabel = [this](unsigned slot,std::string_view marker,BootLabel label,
                                  std::vector<BootLabel> &labels) {
        auto &s = *impl_;
        auto &layer = s.cardIntro.at(slot);
        if (!layer.visible) return;
        const auto &timeline = *layer.timeline;
        const auto frame = timeline.resolveMovieClipFrame(layer.name,s.cardLeaving ? "out" : "",layer.tick);
        const auto path = layer.name+"/"+std::string(marker);
        const auto parts = timeline.sampleExportedFrame(*s.cardPackages.at(19),layer.name,frame);
        layer.options.hiddenObjects.insert(std::string(marker));
        for (const auto &part : parts) {
            if (part.instancePath != path || part.multiply[3] <= 0.f) continue;
            const auto center = part.matrix.project((part.bounds[0]+part.bounds[1])*.5f,
                                                    (part.bounds[2]+part.bounds[3])*.5f);
            label.x = int32_t(std::lround(center[0]));
            label.y = int32_t(std::lround(center[1]));
            const auto opacity = uint32_t(std::lround((label.color>>24)*std::clamp(part.multiply[3],0.f,1.f)));
            label.color = (label.color&0xffffffu)|(opacity<<24);
            label.middle = true;
            labels.push_back(std::move(label));
            break;
        }
    };
    card.bindIntro = [this,bindMovies] {
        bindMovies(OriginalProcesses::CardEntry::movies,impl_->cardIntro,true);
    };
    card.setNewMovieParam = [this](unsigned slot, uint32_t value) {
        auto &layer = impl_->newMovies.at(slot);
        if (!layer.timeline) throw Error("Unbound new card movie");
        layer.userParams[0] = value;
    };
    card.selectGrade = [this](unsigned icon,unsigned frame) {
        auto &selected = impl_->gradeMovies.at(icon);
        if (frame >= selected.frames) throw Error("Invalid grade frame");
        for (auto &layer : impl_->gradeMovies) {
            layer.visible = false;
            layer.tick = 0;
        }
        selected.tick = frame;
        selected.visible = true;
        selected.playing = false;
        impl_->gradeFrame = {};
    };
    card.showSummary = [this,&files](const OriginalProcesses::CardSummary &data) {
        auto &s = *impl_;
        auto &layers = s.commonMovies;
        if (data.gauge >= layers[21].frames) throw Error("Invalid card progress frame");
        if (!s.smallCharacterPackage)
            s.smallCharacterPackage = s.readTitle(files,103,"characard_s_00.ifs");
        if (!s.smallCharacterPackage) throw Error("Missing entry portrait atlas");
        const auto portrait = data.portraitKey();
        (void)s.smallCharacterPackage->texture(portrait);
        if (layers[18].portrait.empty())
            s.cardPackages.at(55)->addTextureFallback(*s.smallCharacterPackage);
        layers[18].portrait = portrait;
        const auto wear = data.wearKeys();
        constexpr const char *slots[] = {"head","top","under","arm_r","arm_l"};
        for (unsigned i = 0; i < wear.size(); ++i)
            layers[20].options.textureOverrides[slots[i]] = wear[i];
        auto &parts = layers[0].options.textureOverrides;
        if (data.playerClass == -1) parts.erase("class");
        else parts["class"] = data.classKey();
        s.summaryFrame = {};
        s.summary = data;
        for (unsigned i : {0u,18u,19u,20u,21u}) {
            layers[i].visible = true;
            layers[i].tick = 0;
        }
        // 101309E0 selects a fixed frame on the attached gauge. The
        // parent rectangle hidden at 10134F53 is only its anchor.
        layers[21].tick = data.gauge;
        layers[21].playing = false;
    };
    card.playerCue = [this](OriginalProcesses::CardEntry::PlayerPanel panel,bool leaving) {
        auto &s = *impl_;
        s.tutorial = panel == OriginalProcesses::CardEntry::PlayerPanel::tutorial;
        s.playerAreas = {};
        s.playersLeaving = leaving;
        s.playerEnd = false;
        s.playerMovies[s.tutorial ? 0 : 1].visible = false;
        if (!leaving) {
            const unsigned first = s.tutorial ? 4 : 2;
            s.playerMovies[first].tick = s.playerMovies[first+1].tick = 0;
        }
        for (unsigned i : {unsigned(s.tutorial),10u}) {
            s.playerMovies[i].tick = 0;
            s.playerMovies[i].visible = true;
        }
        s.playerMovies[3].options.textureOverrides["bt_te_player"] = "bt_player_2p";
    };
    card.playersFinished = [this] { return impl_->playerEnd; };
    card.playerArea = [this](unsigned i) { return impl_->playerAreas.at(i); };
    card.drawPlayers = [this](std::vector<BootLabel> &labels,const OriginalProcesses::CardEntry::Counters &values) {
        auto &s = *impl_;
        s.counters = values;
        const auto &layer = s.commonMovies[0];
        const auto &timeline = *layer.timeline;
        const auto frame = timeline.resolveMovieClipFrame(layer.name,"",layer.tick);
        const auto &parts = s.summaryFrame.sample(*s.cardPackages.at(55),layer,frame);
        s.playersSubmitted = true;
        for (const auto &part : parts) {
            unsigned i;
            if (part.instancePath == "playdata_in/name") i = 0;
            else if (part.instancePath == "playdata_in/torina") i = 1;
            else if (part.instancePath == "playdata_in/id") i = 2;
            else continue;
            if (part.multiply[3] <= 0 || s.summary.encoded[i].empty()) continue;
            const auto &m = part.matrix;
            const auto color = i ? std::array<float,4>{100.f/255,53.f/255,11.f/255,1.f} : s.summary.color;
            auto byte = [](float v) { return uint32_t(std::lround(std::clamp(v,0.f,1.f)*255)); };
            const auto argb = (byte(part.multiply[3])<<24)|(byte(color[0])<<16)|(byte(color[1])<<8)|byte(color[2]);
            labels.push_back({int32_t(m.tx),int32_t(m.ty),argb,s.summary.encoded[i],false,10});
        }
    };
    card.bindCommonGrade = [this,bindMovies] {
        constexpr std::array<OriginalProcesses::CardEntry::IntroMovie,5> icons{{
            {"grade_icon_00",27,true},{"grade_icon_01",27,true},{"grade_icon_02",27,true},
            {"grade_icon_03",27,true},{"grade_icon_04",27,true}
        }};
        bindMovies(icons,impl_->gradeMovies,false,11);
        for (auto &icon : impl_->gradeMovies) icon.visible = icon.playing = false;
        impl_->gradeMovies[0].visible = true;
        impl_->commonMovies[0].visible = false;
    };
    card.bindCommonMovies = [this,bindMovies] {
        auto &layers = impl_->commonMovies;
        bindMovies(OriginalProcesses::CardEntry::commonMovies,layers,false,55);
        for (unsigned i : {5,6}) layers[i].userParams[0] = 0x80000001u;
        layers[22].visible = false;
        for (unsigned i = 7; i <= 14; ++i)
            for (unsigned j = 0; j < 3; ++j)
                layers[i].options.hiddenObjects.insert("nopaly_"+std::to_string(j));
    };
    card.bindStartMovies = [this,bindMovies] {
        bindMovies(OriginalProcesses::CardEntry::startMovies,impl_->startMovies,false,7);
        // 10144C30 hides these placeholders independently of panel visibility.
        auto &layers = impl_->startMovies;
        layers[2].options.hiddenObjects.insert("te_s_04");
        layers[2].options.hiddenObjects.insert("te_s_01");
        layers[5].options.hiddenObjects.insert("te_sta_01");
        for (unsigned i : {6,7,8,9,10,20}) impl_->startMovies[i].userParams[0] = 0x80000001u;
    };
    card.hideStartObject = [this](unsigned slot,const std::string &name) {
        auto &layer = impl_->startMovies.at(slot);
        if (!layer.timeline) throw Error("Unbound start panel");
        layer.options.hiddenObjects.insert(name);
    };
    card.bindMatchMovies = [this,bindMovies](bool rival) {
        if (rival) {
            auto &layers = impl_->rivalMovies;
            bindMovies(OriginalProcesses::CardEntry::rivalMovies,layers,false,25);
            layers[3].userParams[0] = 0x80000001u;
            layers[5].layerMask = std::array<int,4>{0,733,768,393};
            layers[2].visible = false;
        } else {
            auto &layers = impl_->playerMovies;
            bindMovies(OriginalProcesses::CardEntry::playerMovies,layers,false,25);
            for (unsigned i = 6; i < 10; ++i) layers[i].userParams[0] = 0x80000001u;
        }
    };
    card.bindNameMovies = [this,bindMovies] {
        std::array<OriginalProcesses::CardEntry::IntroMovie,60> keys{};
        keys.fill({"bt_font",24,true});
        std::array<Impl::LogoLayer,7> main{};
        bindMovies(OriginalProcesses::CardEntry::nameMovies,main,false,23);
        main[6].userParams[0] = 0x80000001u;
        bindMovies(keys,impl_->nameKeys,false,23);
        main[6].mcParam1006 = 8; // 1002A2D0, selector 1.
        impl_->nameMovies = std::move(main);
    };
    card.bindSecondMovies = [this,bindMovies] {
        bindMovies(OriginalProcesses::CardEntry::secondMovies,impl_->secondMovies,false);
        for (unsigned i = 3; i < 6; ++i) impl_->secondMovies[i].userParams[0] = 0x80000001u;
    };
    card.hideMenuObject = [this](bool second, unsigned slot, const std::string &name) {
        auto &layer = second ? impl_->secondMovies.at(slot) : impl_->newMovies.at(slot);
        if (!layer.timeline) throw Error("Unbound card panel");
        layer.options.hiddenObjects.insert(name);
    };
    card.bindNewMovies = [this,bindMovies] {
        bindMovies(OriginalProcesses::CardEntry::newMovies,impl_->newMovies,false);
    };
    card.load = [this,&tables,&files,language](unsigned row) {
        auto &s = *impl_;
        const auto &order = OriginalProcesses::CardEntry::rows;
        if (s.cardPackages.size() >= order.size() || row != order[s.cardPackages.size()] ||
            row >= tables.residents.size()) return false;
        const auto &r = tables.residents[row];
        if (r.group != 9 || r.storage != 2 || r.regional > 1) return false;
        auto read = [&](unsigned region) {
            auto name = r.name;
            if (r.regional) {
                const auto marker = name.find("%s");
                if (marker == std::string::npos || region >= 5) throw Error("Invalid card resource region");
                name.replace(marker,2,region == 2 ? "ka" : "ja");
            }
            return s.readTitle(files,row,name);
        };
        auto package = read(language);
        if (!package && r.regional) package = read(0);
        if (!package) return false;
        const auto parent = row == 20 || row == 56 || row == 24 || row == 8 || row == 26 ? row-1 : 0;
        if (parent) s.cardPackages.at(parent)->addTextureFallback(*package);
        s.cardPackages.emplace(row,std::move(package));
        return true;
    };
}

void OriginalBm2d::bindPostCautionGraphics(OriginalProcesses::PostCaution &services,
                                           const OriginalGameTables &tables,AvsNativeFilesystem &files) {
    services.load = [this,&tables,&files,region=services.region](unsigned row) {
        if (row >= tables.residents.size()) return false;
        auto &s = *impl_;
        const auto &entry = tables.residents[row];
        const bool localized = row == 22 || row == 58;
        if (entry.storage != 2 || entry.regional != unsigned(localized)) return false;
        if (!entry.group) {
            const auto &loaded = residents().state().rows;
            return std::find(loaded.begin(),loaded.end(),row) != loaded.end();
        }
        if (entry.group != 9) return false;
        if (s.postPackages.count(row)) return true;
        auto read = [&](unsigned language) {
            auto name = entry.name;
            if (localized) {
                const auto marker = name.find("%s");
                if (marker == std::string::npos) throw Error("Invalid card-out language package");
                name.replace(marker,2,language == 2 ? "ka" : "ja");
            }
            return s.readTitle(files,row,name);
        };
        auto package = read(region);
        if (!package && localized && region == 2) package = read(0);
        if (!package) return false;
        if (localized || row == 14 || row == 18 || row == 30 || row == 35 || row == 39 || row == 41 || row == 43 || row == 45 ||
            row == 47 || row == 54 || row == 65 || row == 70 || row == 72 || row == 77 ||
            row == 83 || row == 91) {
            if (!s.postPackages.count(row-1)) return false;
            s.postPackages.at(row-1)->addTextureFallback(*package);
        }
        s.postPackages.emplace(row,std::move(package));
        return true;
    };
    services.loadSmallJackets = [this,&files] {
        // 100B2880 retains fifteen small jacket banks across visits.
        if (impl_->smallJackets.back()) return;
        decltype(impl_->smallJackets) pending{};
        unsigned i = 0;
        for (char prefix : std::string("kltmz")) {
            for (auto suffix : {"00s","01s","90s"}) {
                const auto file = std::string("mj_")+prefix+suffix+".ifs";
                pending[i] = impl_->readTitle(files,105+i,file);
                if (!pending[i]) throw Error("Missing small jacket package: "+file);
                ++i;
            }
        }
        impl_->smallJackets = std::move(pending);
    };
    services.loadCharacter = [this,&files](unsigned id) {
        if (id >= 86) return false;
        const auto name = "characard_b_"+std::to_string(1000+id).substr(1);
        auto package = impl_->readTitle(files,7,name+".ifs","/data/graphics_characard/");
        if (!package) return false;
        (void)package->texture(name); // 10079B00 uses afpu_get_image_info.
        impl_->modeCharacter = name;
        impl_->characterPackage = std::move(package);
        return true;
    };
    services.cardOutText = [&tables,region=services.region] {
        std::array<OriginalProcesses::PostCaution::EndLabel,4> labels{};
        constexpr unsigned ids[] = {77,77,80,78};
        const unsigned first = region == 2 ? 89 : region == 3 ? 178 : 0;
        for (unsigned i = 0; i < labels.size(); ++i) {
            const auto &phrase = tables.fonts.phrases.at(first+ids[i]);
            labels[i] = {phrase.style,phrase.text};
        }
        return labels;
    };
    services.drawGameOver = [this](unsigned age) {
        auto &movie = impl_->postLayers.at(9);
        movie.visible = true;
        movie.tick = movie.timeline->playFromIndex(movie.name,0,age);
        movie.options.playbackTicks = age;
        impl_->gameOverSubmitted = true;
    };
    services.drawGuestEnd = [this,labels=services.cardOutText](unsigned age,std::vector<BootLabel> &out) {
        auto &s = *impl_;
        for (unsigned slot : {0,2}) {
            auto &movie = s.postLayers.at(slot);
            movie.visible = true;
            movie.tick = movie.timeline->playFromIndex(movie.name,0,age);
            movie.options.playbackTicks = age;
        }
        auto &guest = s.postLayers[2];
        // Frame zero has no text anchor. Follow the moving marker and
        // inherited alpha on the subsequent frames of the entrance.
        const auto parts = guest.timeline->sampleExportedFrame(*guest.source,guest.name,guest.tick);
        guest.options.hiddenObjects.insert("te_gameend");
        for (const auto &part : parts) {
            if (part.instancePath != "base_guest/te_gameend") continue;
            const auto pos = part.matrix.project((part.bounds[0]+part.bounds[1])*.5f,part.bounds[2]);
            const auto alpha = uint32_t(std::lround(std::clamp(part.multiply[3],0.f,1.f)*255));
            const auto label = labels()[1];
            BootLabel text{int(pos[0]),int(pos[1]),alpha<<24,"",true,uint8_t(label.style)};
            text.wideText = label.text;
            out.push_back(std::move(text));
            break;
        }
        s.guestEndSubmitted = true;
    };
    services.bind = [this](unsigned id) {
        if (id == 31) {
            auto &s = *impl_;
            if (!s.postLayers.empty()) throw Error("Stale card-out movie table");
            for (const auto &movie : OriginalProcesses::PostCaution::cardOutMovies)
                s.postLayers.push_back(s.makeMusicLayer(movie));
            for (unsigned i = 0; i < 2; ++i) {
                s.postLayers[7+i].userParams[0] = 0x80000001u;
                s.placePostLayer(5+i,7+i,"bt_cmp");
            }
            return;
        }
        if (id == 35) {
            auto &s = *impl_;
            if (!s.postLayers.empty()) throw Error("Stale VS movie table");
            for (const auto &movie : OriginalProcesses::PostCaution::versusMovies)
                s.postLayers.push_back(s.makeMusicLayer(movie));
            for (unsigned index : {4,7}) s.postLayers.at(index).userParams[0] = 0x80000001u;
            return;
        }
        using Desc = OriginalProcesses::CardEntry::IntroMovie;
        const std::vector<Desc> desc = id == 23 ? std::vector<Desc>{
            {"mode_info",20,true},{"mode_info_s_icon",19,false},{"mode_info_s_icon",19,false},
            {"mode_info_s_icon",19,false},{"mode_info_s_icon",19,false},{"bt_close",19,false}
        } : id == 24 ? std::vector<Desc>{
            {"opening",21,true},{"characard_select",21,true},{"characard_select_00",18,false},{"deside_bt",19,false}
        } : id == 25 ? std::vector<Desc>{
            {"music",58,true},{"music_matching",58,true},{"main",57,true},
            {"shibori_bt",47,false},{"friend_switch_bt",47,false},{"music_memory_bt",47,false},
            {"music_memory_stone",47,false},{"music_memory_bt_event",47,false},
            {"matching_00",40,true},{"match_close_bt",33,true},{"matching_01",40,true}
        } : std::vector<Desc>{{"tutorial",29,true},{"tutorial_info",18,false},{"tutorial_end_bt",19,false}};
        if (id != 23 && id != 24 && id != 25 && id != 27) throw Error("Invalid scene package binding");
        std::vector<Impl::LogoLayer> layers(desc.size());
        for (unsigned i = 0; i < desc.size(); ++i) {
            const unsigned row = id == 25 ? (i < 8 ? 42 : 44) : id == 23 ? 17 : id == 24 ? 69 : 53;
            const auto &package = *impl_->postPackages.at(row);
            auto &layer = layers[i];
            layer.name = desc[i].name;
            layer.level = desc[i].level;
            layer.playing = desc[i].play;
            layer.visible = id == 24 && i == 0;
            if (id == 23 || id == 25 || id == 27) {
                layer.source = &package;
                layer.packageId = row;
            }
            if (id == 25) layer.visible = i < 8 && i != 1;
            layer.timeline = std::make_unique<AfpTimeline>(package.movieBytes(layer.name),
                                                           package.bitStreamBytes(layer.name));
            auto &t = *layer.timeline;
            const auto symbol = t.exports.at(layer.name);
            for (const auto &tag : t.root->tags)
                if (tag.sprite && tag.id == symbol) layer.frames = uint32_t(tag.sprite->frames.size());
            if (!layer.frames) throw Error("Empty post-caution export: " + layer.name);
        }
        if (id == 25) {
            // 10066610 reads the parent instance transform before hiding it.
            auto &parent = layers[0];
            auto &main = layers[2];
            const auto parts = parent.timeline->sampleExportedFrame(*parent.source,parent.name,0);
            auto marker = std::find_if(parts.begin(),parts.end(),[](const auto &part) {
                return part.instancePath == "music/main";
            });
            if (marker == parts.end()) throw Error("Music select main placement unavailable");
            main.originX = int(marker->matrix.tx);
            main.originY = int(marker->matrix.ty);
            main.opacity = marker->multiply[3];
            parent.options.hiddenObjects.insert("main");
            layers[3].options.hiddenObjects.insert("shibori_bt_select_00");
        }
        if (id == 27) {
            const auto &tl = *layers[0].timeline;
            for (const auto &tag : tl.root->tags)
                if (tag.sprite && tag.id == tl.exports.at("tutorial"))
                    impl_->tutorialAutoOff = tag.sprite->labels.at("auto_off");
            layers[0].options.hiddenObjects.insert("tutorial_end_bt");
        }
        if (id == 24) {
            for (unsigned i = 0; i < 3; ++i)
                layers[1].options.hiddenObjects.insert("characard_select_0"+std::to_string(i));
        }
        impl_->postLayers = std::move(layers);
    };
    services.hasModeInfo = [this,&tables](unsigned id) {
        const auto &name = tables.modeInfoNames.at(id);
        for (const auto &item : impl_->postPackages)
            for (const auto &texture : item.second->textures())
                if (texture.nameCP932 == name) return true;
        return false;
    };
    services.smallModeInfo = [this,&tables](unsigned id) -> std::string {
        const auto &name = tables.modeSmallNames.at(id);
        for (const auto &item : impl_->postPackages)
            for (const auto &texture : item.second->textures())
                if (texture.nameCP932 == name) return name;
        return {};
    };
    services.bindMusicPanels = [this] {
        auto &s = *impl_;
        using Post = OriginalProcesses::PostCaution;
        if (s.postLayers.size() != 11 || s.postLayers[0].name != "music")
            throw Error("Invalid music panel owner");
        // 1011EC40 uses the same exports but independent timeline and
        // visibility state for each view. Only the parsed AFP data is shared.
        std::array<Impl::LogoLayer,Post::musicPanelMovies.size()> templates;
        for (unsigned i = 0; i < templates.size(); ++i) {
            auto &layer = templates[i];
            layer = s.makeMusicLayer(Post::musicPanelMovies[i]);
            if (i < 6) layer.alignment = {3,3};
            if (i == 0) {
                layer.userParams[0] = 0x80000001u;
                layer.options.hiddenObjects = {"detail_score","card_select","card_base"};
            }
            layer.visible = false;
        }
        s.cardBaseOrigin = Impl::musicOrigin(templates[0],"card_base");
        s.cardSelectOrigin = Impl::musicOrigin(templates[0],"card_select");
        for (auto key : {"card_clear","card_rank","card_rank_base"}) templates[0].options.hiddenObjects.insert(key);
        s.measureCaptions(templates[0],1);
        s.measureCaptions(s.postLayers.at(2),0);
        auto grid = s.makeMusicLayer({42,"card_all",89,true,false});
        // 10125BB0 queries placement origins before any song is assigned.
        // Sampling the placeholder bitmaps would require the dynamic bindings.
        const auto &timeline = *grid.timeline;
        std::array<AfpPlacement,3> markers;
        unsigned mask = 0;
        for (const auto &tag : timeline.root->tags) {
            if (!tag.sprite || tag.id != timeline.exports.at(grid.name)) continue;
            const auto &first = tag.sprite->frames.front();
            for (unsigned j = first.first; j < first.first+first.count; ++j) {
                const auto &item = tag.sprite->tags.at(j);
                if (item.kind != 0x7f) continue;
                auto placement = timeline.placement(item);
                const auto &name = placement.instanceName;
                const unsigned i = name == "card_00" ? 0 : name == "card_01" ? 1 : name == "card_03" ? 2 : 3;
                if (i == 3) continue;
                mask |= 1u<<i;
                markers[i] = std::move(placement);
            }
        }
        if (mask != 7) throw Error("Incomplete music grid placements");
        const auto *space = fonts().lookup(13,u' ');
        if (!space) throw Error("Missing music caption space glyph");
        Post::MusicPanelLayout layout{};
        layout.space = float(space->advance);
        const auto &origin = markers[0];
        layout.stepX = int32_t(markers[2].matrix.tx)-int32_t(origin.matrix.tx);
        layout.stepY = int32_t(markers[1].matrix.ty)-int32_t(origin.matrix.ty);
        layout.left = int32_t(origin.matrix.tx)-int32_t(origin.originX);
        layout.top = int32_t(origin.matrix.ty)-int32_t(origin.originY);
        auto &layers = s.postLayers;
        layers.reserve(layers.size()+templates.size()*Post::musicPanelCount+1);
        for (unsigned i = 0; i < Post::musicPanelCount; ++i)
            layers.insert(layers.end(),templates.begin(),templates.end());
        layers.push_back(std::move(grid));
        return layout;
    };
    services.bindMusicInfo = [this](bool shop) {
        auto &s = *impl_;
        using Post = OriginalProcesses::PostCaution;
        auto &layers = s.postLayers;
        if (shop) layers.push_back(s.makeMusicLayer({42,"shop_decide",31,true,false}));
        const unsigned first = shop ? unsigned(layers.size()+1) : Post::musicInfoFirst;
        const unsigned parentIndex = shop ? first-2 : 2;
        if (layers.size()+1 != first || layers.at(parentIndex).name != (shop ? "shop_decide" : "main"))
            throw Error("Missing music information parent");
        const auto slots = Post::musicInfoMovies.size()-unsigned(shop);
        layers.reserve(layers.size()+slots);
        for (unsigned slot = 0; slot < slots; ++slot) {
            auto d = Post::musicInfoMovies[slot];
            if (shop) d.level -= 25;
            if (slot >= 6 && slot <= 8) {
                // Share the main_dif timeline but keep independent overrides.
                auto copy = layers[first-1+5];
                copy.level = d.level;
                layers.push_back(std::move(copy));
            } else layers.push_back(s.makeMusicLayer(d));
        }
        auto &parent = layers[parentIndex];
        auto &decision = layers.at(first+2);
        decision.userParams[0] = 0x80000001u;
        decision.options.textureOverrides["main_decide_bt_text"] = "main_decide_bt_text_00";
        constexpr const char *suffixes[] = {"b","m","h","wh"};
        for (unsigned i = 0; i < 4; ++i) {
            auto &layer = layers.at(first+4+i);
            for (const char *key : {"main_dif_title","main_dif_base"})
                layer.options.textureOverrides[key] = std::string(key)+"_"+suffixes[i];
        }
        Post::MusicInfoLayout result{};
        // 100741F0 composes child placements before suppressing the named
        // placeholder. Retain the full affine transform for the control hit area.
        auto sample = [](const Impl::LogoLayer &layer) {
            return layer.timeline->sampleExportedFrame(*layer.source,layer.name,layer.tick,layer.options);
        };
        // shop_decide is hidden when attached. Its initial frame is empty.
        // Inspect the loop pose without seeking the live parent.
        const auto pose = shop ? parent.timeline->resolveMovieClipFrame(parent.name,"loop",0) : parent.tick;
        const auto parts = parent.timeline->sampleExportedFrame(*parent.source,parent.name,pose,parent.options);
        auto find = [](const std::vector<AfpSpriteCommand> &commands,const std::string &path) -> const AfpSpriteCommand & {
            const auto it = std::find_if(commands.begin(),commands.end(),[&](const auto &p) {
                return p.instancePath == path;
            });
            if (it == commands.end()) throw Error("Missing music marker: "+path);
            return *it;
        };
        auto area = [&](unsigned slot,const AfpSpriteCommand &part) {
            const auto &m = part.matrix;
            result.controls[slot] = {m.a,m.b,m.c,m.d,m.tx+parent.originX,m.ty+parent.originY,part.bounds};
        };
        area(0,find(parts,parent.name+"/main_decide_bt"));
        area(1,find(parts,parent.name+"/main_change_bt"));
        area(2,find(parts,parent.name+"/mj"));
        for (unsigned i = 0; i < Post::musicAttachments.size(); ++i) {
            const auto &attachment = Post::musicAttachments[i];
            const auto delta = first-Post::musicInfoFirst;
            auto &source = layers.at(attachment.parent == 3 ? parentIndex : attachment.parent+delta-1);
            auto &child = layers.at(attachment.movie+delta-1);
            const auto &t = *source.timeline;
            for (const auto &tag : t.root->tags) {
                if (!tag.sprite || tag.id != t.exports.at(source.name)) continue;
                const auto frame = tag.sprite->frames.at(&source == &parent ? pose : source.tick);
                for (unsigned j = 0; j < frame.first+frame.count; ++j) {
                    const auto &item = tag.sprite->tags.at(j);
                    if (item.kind != 0x7f) continue;
                    const auto place = t.placement(item);
                    if (place.instanceName != attachment.marker) continue;
                    auto m = place.matrix;
                    m.tx -= m.a*place.originX+m.c*place.originY;
                    m.ty -= m.b*place.originX+m.d*place.originY;
                    child.placement = Impl::composePlacement(source.placement,m);
                    child.originX = source.originX;
                    child.originY = source.originY;
                    child.opacity = source.opacity*place.multiply[3];
                    child.visible = source.visible;
                    result.attached[i] = source.visible;
                    source.options.hiddenObjects.insert(attachment.marker);
                }
            }
            if (!source.options.hiddenObjects.count(attachment.marker))
                throw Error("Missing information attachment: "+std::string(attachment.marker));
        }
        for (unsigned i = 0; i < 4; ++i) {
            auto &layer = layers.at(first+4+i);
            const auto commands = sample(layer);
            for (const auto &binding : layer.options.textureOverrides)
                if (std::none_of(commands.begin(),commands.end(),[&](const auto &cmd) {
                        return cmd.texture == binding.second;
                    })) throw Error("Missing music difficulty image: "+binding.second);
            auto button = find(commands,"main_dif/main_dif_base");
            button.matrix = Impl::composePlacement(layer.placement,button.matrix);
            area(3+i,button);
            const auto effect = std::find_if(commands.begin(),commands.end(),[](const auto &cmd) {
                return cmd.instancePath == "main_dif/main_dif_select_eff";
            });
            if (effect == commands.end()) continue;
            auto &child = s.musicDifficultyEffects[i+(shop ? 4 : 0)];
            if (i && s.musicDifficultyEffects[0].timeline) child = s.musicDifficultyEffects[0];
            else child = s.makeMusicLayer({42,"main_dif_select_eff",layer.level,true,true});
            child.level = layer.level;
            // 10029C10 replaces the named instance, retaining its parent blend.
            child.afpBlend = effect->blend;
            child.originX = parent.originX;
            child.originY = parent.originY;
            child.placement = Impl::composePlacement(layer.placement,effect->matrix);
            child.opacity = layer.opacity*effect->multiply[3];
            layer.options.hiddenObjects.insert("main_dif_select_eff");
        }
        (void)sample(decision);
        return result;
    };
    services.bindSelectedMusic = [this,&files,&tables](const OriginalProcesses::PostCaution::SelectedMusic &choice) {
        using Post = OriginalProcesses::PostCaution;
        auto &s = *impl_;
        const auto &rule = tables.catalog.at(choice.song);
        const auto &song = tables.unlockSongs.at(choice.song);
        Post::SongLabels labels{};
        labels.jacket = song.jacket.at(choice.difficulty);
        s.loadLargeJacket(files,labels.jacket);
        labels.low = rule.minimumBpm;
        labels.high = rule.maximumBpm;
        labels.useText = {rule.titleImage == -1,rule.artistImage == -1};
        if (labels.useText[0]) labels.text[0] = fonts().decode932(song.name);
        if (labels.useText[1]) labels.text[1] = fonts().decode932(song.artist);

        auto &layers = s.postLayers;
        auto &main = layers.at(2);
        auto &filter = layers.at(3);
        s.selectedMusic = choice;
        filter.options.textureOverrides["shibori_bt"] = Post::categoryImage(choice.category);
        constexpr const char *parts[] = {"main_mj_base","main_dif","main_kazari_ball_up","main_kazari_ball_down"};
        for (unsigned i = 0; i < 4; ++i)
            main.options.textureOverrides[parts[i]] = Post::difficultyImage(i,choice.difficulty);
        constexpr auto first = Post::musicInfoFirst-1;
        auto &single = layers.at(first);
        auto &range = layers.at(first+1);
        range.originX = single.originX;
        range.originY = single.originY;
        range.placement = single.placement;
        range.opacity = single.opacity;
        single.visible = main.visible && labels.low == labels.high;
        range.visible = main.visible && labels.low != labels.high;
        auto tempo = [](Impl::LogoLayer &layer,std::string prefix,int bpm) {
            constexpr const char *digits[] = {"001","010","100"};
            for (unsigned i = 0; i < 3; ++i) {
                const auto key = prefix+digits[i];
                layer.options.textureOverrides[key] = Post::bpmImage(bpm,i);
                if (i == 2 && bpm/100%10 == 0) layer.options.hiddenObjects.insert(key);
                else layer.options.hiddenObjects.erase(key);
            }
        };
        if (labels.low == labels.high) tempo(single,"bpm_as_",labels.low);
        else {
            tempo(range,"bpma_as_",labels.low);
            tempo(range,"bpmb_as_",labels.high);
        }
        auto &change = layers.at(first+4);
        change.options.textureOverrides["main_change_bt"] = choice.levels ? "main_change_bt_00" : "main_change_bt_01";
        for (unsigned i = 0; i < 4; ++i) {
            auto &layer = layers.at(first+5+i);
            layer.visible = main.visible && choice.available[i];
            layer.level = 54+((choice.difficulty == 3) != (i == 3));
            if (i == choice.difficulty) layer.options.hiddenObjects.erase("main_dif_select");
            else layer.options.hiddenObjects.insert("main_dif_select");
            auto &effect = s.musicDifficultyEffects[i];
            effect.visible = layer.visible && i == choice.difficulty && effect.timeline;
            if (effect.timeline) effect.level = layer.level;
        }
        // Check the real AFP placements while the input gate is still closed.
        for (const auto *layer : {&main,&filter,&change,labels.low == labels.high ? &single : &range})
            (void)layer->timeline->sampleExportedFrame(*layer->source,layer->name,layer->tick,layer->options);
        return labels;
    };
    services.bindResultPlayerLabels = [this](const auto &player) {
        OriginalProcesses::PostCaution::ResultPlayerLabels result{};
        auto &s = *impl_;
        const unsigned first = 25+5*player.index;
        auto &layer = s.postLayers.at(first);
        constexpr const char *fields[] = {"name","shop","area","torina"};
        for (unsigned i = 0; i < 4; ++i) {
            const auto area = s.postArea(first,fields[i]);
            if (i == 2) result.area = area;
            layer.options.hiddenObjects.insert(fields[i]);
            const auto &bytes = player.labels[i];
            if (bytes.empty()) continue;
            result.text[i] = fonts().decode932(bytes);
            const auto &rgba = i ? player.labelColor : player.tint;
            auto channel = [&](unsigned k) { return uint32_t(rgba[k]*255.f+.5f); };
            const auto color = (channel(3)<<24)|(channel(0)<<16)|(channel(1)<<8)|channel(2);
            s.resultLabels.push_back({int(area.tx),int(area.ty),color,bytes,false,
                                      uint8_t(i == 3 ? 16 : 8),false,unsigned(area.bounds[1]),0});
        }
        return result;
    };
    services.bindResultPlayer = [this,&files](const OriginalProcesses::PostCaution::ResultPlayer &player) {
        auto &s = *impl_;
        auto &layers = s.postLayers;
        const unsigned first = 25+5*player.index;
        if (layers.size() != first) throw Error("Unexpected result layer order");
        const auto rank = "result_rank_l_0"+std::to_string(player.grade);
        const char *names[] = {"result_score_00","result_score_01",rank.c_str(),"friend_bt","newrecord"};
        for (unsigned i = 0; i < 5; ++i)
            layers.push_back(s.makeMusicLayer({40,names[i],38u+unsigned(i < 2),i < 2 || i == 3,false}));
        s.placePostLayer(0,first,player.index ? "score_rival" : "score_you_00");
        if (!player.index) s.placePostLayer(0,first+1,"score_you_01");
        s.placePostLayer(first,first+2,"result_rank");
        s.placePostLayer(first,first+4,"newrecord");
        layers[first+4].playing = player.record;
        s.resultRecords[player.index] = player.record;
        if (!s.smallCharacterPackage)
            s.smallCharacterPackage = s.readTitle(files,103,"characard_s_00.ifs");
        if (!s.smallCharacterPackage) throw Error("Missing result portrait atlas");
        (void)s.smallCharacterPackage->texture(player.portrait);
        auto &main = layers[first];
        main.portrait = player.portrait;
        main.options.hiddenObjects.insert("friend_bt");
        main.options.textureOverrides["you"] = player.badge;
        main.options.textureOverrides["friend_card_waku"] = "friend_card_waku_00";
        if (player.outcome >= 0 && player.outcome <= 2) {
            constexpr const char *marks[] = {"mark_win","mark_lose","mark_draw"};
            main.options.textureOverrides["win_mark"] = marks[player.outcome];
        } else main.options.hiddenObjects.insert("win_mark");
        auto &extra = layers[first+1].options;
        if (!player.index && player.goals[22] > 0)
            extra.textureOverrides["sc_jc_up"] = player.color ? "sc_jc_up_bl" : "sc_jc_up_r";
        else extra.hiddenObjects.insert("sc_jc_up");
        extra.textureOverrides["sc_spd"] = player.skillUp ? "result_as_r_10" : "result_as_b_10";
        extra.textureOverrides["sc_tspd"] = player.totalUp ? "result_as_r_10" : "result_as_b_10";
    };
    services.bindResultControls = [this,&tables](const auto &music,const auto &keys) {
        auto &s = *impl_;
        OriginalProcesses::PostCaution::ResultControls result{};
        const auto *space = fonts().lookup(14,u' ');
        if (!space) throw Error("Result font metrics unavailable");
        result.space = float(space->advance);
        auto &layers = s.postLayers;
        s.resultBpm = music.variableBpm ? 3 : 2;
        auto &bpm = layers.at(s.resultBpm);
        constexpr const char *digits[] = {"bpma_001","bpma_010","bpma_100","bpmb_001","bpmb_010","bpmb_100"};
        for (unsigned i = 0; i < 6; ++i) bpm.options.textureOverrides[digits[i]] = keys[3+i];
        if (!keys[14].empty()) {
            auto &rank = layers.at(17);
            rank.options.textureOverrides["characard_rankup_as_00"] = keys[14];
            if (keys[15].empty()) rank.options.hiddenObjects.insert("characard_rankup_as_10");
            else rank.options.textureOverrides["characard_rankup_as_10"] = keys[15];
            rank.options.textureOverrides["characard_rankup_base"] = keys[16];
            // 100C1B00 has already mounted characard_r_00.ifs at 75.
            (void)s.stagePackage(75).texture(keys[17]);
            s.postPackages.at(40)->addTextureFallback(s.stagePackage(75));
            rank.portrait = keys[17];
        }
        const auto &entry = tables.catalog.at(music.song);
        const auto &labels = tables.unlockSongs.at(music.song);
        constexpr uint32_t colors[] = {0xff2b6f07,0xffda7100,0xffa40000,0xff92097c};
        for (unsigned i = 0; i < 2; ++i) {
            if ((i ? entry.artistImage : entry.titleImage) != -1) continue;
            const char *marker = i ? "main_art_name" : "main_music_name";
            const auto &label = i ? labels.artist : labels.name;
            result.captions[i] = fonts().decode932(label);
            auto rect = s.postArea(1,marker);
            layers[1].options.hiddenObjects.insert(marker);
            s.resultLabels.push_back({int(rect.tx),int(rect.ty),colors[music.difficulty],label,
                                      false,14,false,unsigned(rect.bounds[1]),0});
        }
        s.placePostLayer(1,4,"result_next_bt");
        // The button's host has just acquired its world transform.
        // Resolve both states against the same nested composition anchor.
        s.placePostLayer(4,5,"bt_cmp");
        s.placePostLayer(4,6,"bt_cmp");
        s.placePostLayer(0,7,"playshare");
        s.placePostLayer(1,8,"mylist_bt");
        result.buttons[0] = s.postArea(1,"result_next_bt");
        result.buttons[1] = s.postArea(0,"playshare");
        result.buttons[2] = s.postArea(1,"mylist_bt");
        return result;
    };
    services.bindResultImages = [this,&files](const auto &music,const auto &keys) {
        auto &s = *impl_;
        s.loadLargeJacket(files,music.jacket);
        auto &main = s.postLayers.at(1).options.textureOverrides;
        auto &diff = s.postLayers.at(9).options.textureOverrides;
        main["main_mj_base"] = keys[1];
        main["main_dif"] = keys[2];
        main["main_kazari_ball_up"] = keys[9];
        main["main_kazari_ball_down"] = keys[10];
        diff["main_dif_base"] = keys[11];
        diff["main_dif_title"] = keys[12];
        diff["main_difas"] = keys[13];
    };
    services.resultContinueFrame = [this](bool next,unsigned age,bool out) {
        impl_->resultAfterOutcome = true;
        impl_->resultNext = next;
        impl_->resultRankAge = age;
        impl_->resultRankOut = out;
    };
    services.advanceResultOutcome = [this](unsigned age,bool skip) {
        auto &s = *impl_;
        const auto &layer = s.postLayers.at(s.resultOutcome);
        s.outcomeAge = skip ? layer.frames-1 : age;
        s.outcomeTick = skip ? layer.frames-1 : layer.timeline->playFromIndex(layer.name,0,age);
        return s.outcomeTick+1 == layer.frames;
    };
    services.drawResult = [this](unsigned age,const auto &numbers,std::vector<BootLabel> &labels) {
        impl_->resultNumbers = numbers;
        auto &s = *impl_;
        auto &layers = s.postLayers;
        s.resultActive.clear();
        auto show = [&](unsigned slot) {
            auto &layer = s.postLayers.at(slot);
            layer.visible = true;
            layer.tick = layer.playing ? layer.timeline->playFromIndex(layer.name,0,age) : 0;
            layer.options.playbackTicks = age;
            s.resultActive.push_back(slot);
        };
        show(0);
        show(1);
        show(s.resultBpm);
        // 100C2FD3 holds the secondary outcome movie at frame zero
        // until 100C2D10 starts its timeline.
        if (!s.resultAfterOutcome) {
            show(s.resultOutcome);
            s.postLayers[s.resultOutcome].tick = s.outcomeTick;
            s.postLayers[s.resultOutcome].options.playbackTicks = s.outcomeAge;
        }
        if (s.resultNext) {
            show(4);
            show(5);
        }
        if (s.resultRankAge) {
            auto &rank = layers[17];
            const auto start = s.resultRankOut ?
                rank.timeline->resolveMovieClipFrame(rank.name,"characard_rankup_out",0) : 0u;
            const auto tick = rank.timeline->playFromIndex(rank.name,start,s.resultRankAge-1);
            if (!s.resultRankOut || tick+1 < rank.frames) {
                show(17);
                rank.tick = tick;
                rank.options.playbackTicks = std::max(tick,s.resultRankAge-1);
                show(18);
                layers[18].tick = layers[18].timeline->playFromIndex(layers[18].name,0,s.resultRankAge-1);
            }
        }
        labels.insert(labels.end(),s.unlockLabels.begin(),s.unlockLabels.end());
        show(9);
        for (unsigned side = 0; side < 2; ++side) {
            const unsigned first = 25+5*side;
            show(first);
            if (!side) show(first+1);
            show(first+2);
            if (s.resultRecords[side]) show(first+4);
        }
        std::stable_sort(s.resultActive.begin(),s.resultActive.end(),[&](unsigned a,unsigned b) {
            return s.postLayers[a].level > s.postLayers[b].level;
        });
        for (auto label : s.resultLabels) {
            label.captionAge = age;
            labels.push_back(std::move(label));
        }
    };
    services.bindResultMovies = [this](const OriginalProcesses::PostCaution::ResultBindings &bindings) {
        using Post = OriginalProcesses::PostCaution;
        auto &s = *impl_;
        if (!s.postLayers.empty()) throw Error("Stale result movie table");
        for (const auto &movie : Post::resultMovies)
            s.postLayers.push_back(s.makeMusicLayer(movie));
        s.postLayers.at(4).userParams[0] = 0x80000001u;
        s.resultOutcome = bindings[4].child + 2;
        for (const auto &binding : bindings)
            s.placePostLayer(binding.parent,binding.child,binding.marker);
        for (const char *name : {"main_dif_m","main_dif_h","main_dif_wh"})
            s.postLayers.at(1).options.hiddenObjects.insert(name);
    };
    services.bindVersus = [this,&tables,&files](const OriginalProcesses::PostCaution::VersusSetup &setup) {
        using Post = OriginalProcesses::PostCaution;
        auto &s = *impl_;
        auto &layers = s.postLayers;
        if (layers.size() != Post::versusMovies.size()) throw Error("VS movie table unavailable");
        s.versusSetup = setup;
        s.versusLabels.clear();
        s.versusActive.clear();
        Post::VersusLayout result{};
        const auto &music = tables.unlockSongs.at(setup.song);
        const auto &song = tables.catalog.at(setup.song);
        result.jacket = music.jacket.at(setup.difficulty);
        s.loadLargeJacket(files,result.jacket);
        if (!s.smallCharacterPackage)
            s.smallCharacterPackage = s.readTitle(files,103,"characard_s_00.ifs");
        if (!s.smallCharacterPackage) throw Error("Missing VS character atlas");
        const auto *space = fonts().lookup(14,u' ');
        if (!space) throw Error("VS caption font unavailable");
        result.captionSpace = float(space->advance);
        layers.reserve(26+setup.stamps.size());
        auto place = [&](unsigned parent,unsigned child,const char *marker) {
            s.placePostLayer(parent,child,marker);
        };
        auto area = [&](unsigned parent,const char *marker) { return s.postArea(parent,marker); };
        auto label = [&](unsigned parent,const char *marker,const std::string &text,
                         uint32_t color,uint8_t style,bool center) {
            if (text.empty()) return;
            const auto a = area(parent,marker);
            const auto width = unsigned(a.bounds[1]);
            const auto x = int(a.tx)+(center ? int(width/2) : 0);
            const auto clipped = !center && width > 24 ? width : 0u;
            s.versusLabels.push_back({x,int(a.ty),color,text,center,style,false,clipped,0});
        };
        place(0,1,"main");
        place(1,2,"main_dif_select");
        place(2,3,"main_dif_select_eff");
        place(1,4,"main_skip_bt");
        place(1,5,"hspeed_bt_plus");
        place(1,6,"hspeed_bt_minus");
        place(1,8,"justcol_bt");
        layers[9].placement = layers[8].placement;
        layers[9].opacity = layers[8].opacity;
        place(0,11,"record_stone_s");
        place(0,12,"record_change_bt");
        const char *controls[] = {"main_skip_bt","hspeed_bt_plus","hspeed_bt_minus","justcol_bt",
                                  "record_change_bt","color_select_01","color_select_00","color_select_02"};
        for (unsigned i = 0; i < result.controls.size(); ++i)
            result.controls[i] = area(i == 4 ? 0 : 1,controls[i]);
        for (unsigned i = 0; i < 3; ++i) {
            place(1,7,controls[i+5]);
            s.versusColors[i] = layers[7].placement;
            layers[1].options.hiddenObjects.erase(controls[i+5]);
        }
        auto &main = layers[1];
        auto &diff = layers[2];
        main.options.hiddenObjects.insert("good_off");
        main.options.hiddenObjects.insert("main_music_name");
        main.options.hiddenObjects.insert("main_art_name");
        static constexpr const char *markers[] = {"main_mj_base","main_dif","main_kazari_ball_up","main_kazari_ball_down"};
        for (unsigned i = 0; i < 4; ++i)
            main.options.textureOverrides[markers[i]] = Post::difficultyImage(i,setup.difficulty);
        const std::string suffix = setup.difficulty == 3 ? "wh" : setup.difficulty == 2 ? "h" :
                                   setup.difficulty == 1 ? "m" : "b";
        diff.options.textureOverrides["main_dif_base"] = "main_dif_base_"+suffix;
        diff.options.textureOverrides["main_dif_title"] = "main_dif_title_"+suffix;
        diff.options.textureOverrides["main_difas"] = "main_difas_"+suffix+"_"+std::to_string(100+setup.level).substr(1);
        constexpr uint32_t colors[] = {0xff2b6f07,0xffda7100,0xffa40000,0xff92097c};
        if (song.titleImage == -1) {
            result.captions[0] = fonts().decode932(music.name);
            label(1,"main_music_name",music.name,colors[setup.difficulty],14,false);
        }
        if (song.artistImage == -1) {
            result.captions[1] = fonts().decode932(music.artist);
            label(1,"main_art_name",music.artist,colors[setup.difficulty],14,false);
        }
        s.versusGood = area(1,"good_off");
        // 100F5720 attaches each player and its independent equipment movie.
        for (unsigned i = 0; i < 2; ++i) {
            const auto &p = setup.players[i];
            const auto slot = 16+i*2;
            layers.push_back(s.makeMusicLayer({38,"vs_player",26,true,true}));
            layers.push_back(s.makeMusicLayer({68,"pastel",27,true,true}));
            auto &player = layers[slot];
            auto &wear = layers[slot+1];
            wear.userParams[0] = 0x80000001u;
            place(0,slot,i ? "vs_player_rival" : "vs_player_you");
            place(slot,slot+1,"pastel");
            player.portrait = "characard_s_"+std::to_string(1000+p.character).substr(1);
            (void)s.smallCharacterPackage->texture(player.portrait);
            for (const auto *key : {"area","shop","name","torina","grade","stamp_hukidashi"})
                player.options.hiddenObjects.insert(key);
            if (p.rank == UINT32_MAX) player.options.hiddenObjects.insert("class");
            else player.options.textureOverrides["class"] = "class_"+std::to_string(100+p.rank).substr(1);
            const char *parts[] = {"head","top","under","arm_r","arm_l"};
            for (unsigned j = 0; j < 5; ++j) {
                const auto number = p.wear[std::min(3u,j)];
                wear.options.textureOverrides[parts[j]] = std::string(parts[j])+"_"+std::to_string(100+number).substr(1);
            }
            constexpr uint32_t names[] = {
                0xff64350b,0xff7ddf00,0xff32ae07,0xffc29d00,0xffc27800,0xff00c2b8,
                0xff00a4c2,0xff0080c2,0xff0059c2,0xff0200c2,0xffc24300,0xffb90200,
                0xffa10003,0xffea106a,0xffc123c0,0xff9a23c1,0xff5818d7
            };
            label(slot,"area",p.area,names[0],8,false);
            label(slot,"shop",p.shop,names[0],8,false);
            label(slot,"name",p.name,names[p.color <= 16 ? p.color : 0],8,false);
            label(slot,"torina",p.title,names[0],16,false);
        }
        layers.push_back(s.makeMusicLayer({38,"stamp",25,true,true}));
        place(0,20,"stamp");
        result.stamp = area(20,"stamp_icon_00");
        layers[20].options.hiddenObjects.insert("stamp_icon_00");
        for (unsigned i = 0; i < 2; ++i) {
            layers.push_back(s.makeMusicLayer({38,"stamp_hukidashi",24,true,false}));
            place(16+2*i,21+i,"stamp_hukidashi");
        }
        for (auto index : setup.stamps) {
            auto &icon = layers.emplace_back(s.makeMusicLayer({38,"stamp_icon",24,true,false}));
            icon.portrait = tables.unlockIcons[8].at(index);
            (void)s.stagePackage(10).texture(icon.portrait);
            place(20,unsigned(layers.size()-1),"stamp_icon_00");
            icon.layerMask = {24,950,720,274};
        }
        s.versusGrade = unsigned(layers.size());
        for (unsigned i = 0; i < 2; ++i) {
            const auto grade = setup.players[i].grade;
            auto name = "grade_icon_0"+std::to_string(grade < 60 ? grade/12 : 0);
            layers.push_back(s.makeMusicLayer({11,name.c_str(),25,false,true}));
            place(16+i*2,unsigned(layers.size()-1),"grade");
            layers.back().tick = grade%12;
        }
        return result;
    };
    services.drawVersus = [this](const OriginalProcesses::PostCaution::VersusFrame &frame,
                                  std::vector<BootLabel> &labels) {
        auto &s = *impl_;
        auto &layers = s.postLayers;
        auto &active = s.versusActive;
        active.clear();
        auto show = [&](unsigned slot) -> Impl::LogoLayer & {
            auto &layer = layers.at(slot);
            layer.visible = true;
            if (layer.playing) layer.tick = layer.timeline->playFromIndex(layer.name,0,frame.age);
            layer.options.playbackTicks = frame.age;
            active.push_back(slot);
            return layer;
        };
        show(0);
        auto &main = show(1);
        main.options.textureOverrides["hspeed_as_10"] = "hspeed_as_0"+std::to_string((frame.speed+10)/10);
        main.options.textureOverrides["hspeed_as_01"] = "hspeed_as_0"+std::to_string(frame.speed%10);
        main.options.hiddenObjects.insert("color_base_cover");
        show(2);
        show(3);
        show(7).placement = s.versusColors.at(frame.color);
        const unsigned controls[] = {4,5,6,frame.just ? 9u : 8u};
        for (unsigned i = 0; i < 4; ++i) {
            auto &button = show(controls[i]);
            const auto age = frame.buttonAges[i];
            if (age && (i == 1 || i == 2))
                button.tick = button.timeline->resolveMovieClipFrame(button.name,"touch",age-1);
        }
        for (unsigned i = 0; i < 2; ++i) {
            auto &player = show(16+2*i);
            const auto *color = (frame.side^i) ? "blue" : "red";
            player.options.textureOverrides["vs_player_base"] = std::string("vs_player_base_")+color;
            player.options.textureOverrides["vs_player"] = std::string(i ? "vs_player_rival_" : "vs_player_you_")+color;
            show(17+2*i);
            show(s.versusGrade+i);
        }
        show(20);
        for (unsigned i = 0; i < s.versusSetup.stamps.size(); ++i) {
            auto &icon = show(23+i);
            icon.originX = frame.stampOffset+130*int(i/2);
            icon.originY = 130*int(i%2);
        }
        if (frame.stampIndex >= 0 && frame.stampAge < layers[21].frames) {
            auto &bubble = show(21);
            bubble.tick = bubble.timeline->playFromIndex(bubble.name,0,frame.stampAge);
            bubble.portrait = layers.at(23+frame.stampIndex).portrait;
        }
        for (auto label : s.versusLabels) {
            label.captionAge = frame.age;
            labels.push_back(std::move(label));
        }
        if (frame.goodOff)
            labels.push_back({int(s.versusGood.tx),int(s.versusGood.ty),0xffa40000,"GOOD OFF",false,8});
        std::stable_sort(active.begin(),active.end(),[&](unsigned a,unsigned b) {
            return layers[a].level > layers[b].level;
        });
        s.versusSubmitted = true;
    };
    services.musicGrid = [this](unsigned age) {
        using Post = OriginalProcesses::PostCaution;
        auto &grid = impl_->postLayers.at(Post::musicInfoFirst-2);
        Post::MusicGrid out{};
        auto &t = *grid.timeline;
        out.change = t.resolveMovieClipFrame(grid.name,"change",0);
        out.frame = t.playFromIndex(grid.name,out.change,age);
        // 10126400 hides the nine named placements. Their unbound bitmap
        // placeholders must never be sampled as card graphics.
        for (const auto &tag : t.root->tags) {
            if (!tag.sprite || tag.id != t.exports.at(grid.name)) continue;
            const auto f = tag.sprite->frames.at(out.frame);
            for (unsigned j = 0; j < f.first+f.count; ++j) {
                const auto &item = tag.sprite->tags.at(j);
                if (item.kind != 0x7f) continue;
                const auto name = t.placement(item).instanceName;
                if (name.size() != 7 || name.compare(0,6,"card_0") || name[6] < '0' || name[6] > '8') continue;
                out.markers[name[6]-'0'] = true;
                grid.options.hiddenObjects.insert(name);
            }
        }
        grid.tick = out.frame;
        return out;
    };
    services.musicJumpAreas = [this](unsigned sort) {
        using Post = OriginalProcesses::PostCaution;
        auto &s = *impl_;
        auto &root = s.postLayers.at(0);
        auto &jump = s.postLayers.at(s.jumpIndex+1+sort);
        auto &button = s.postLayers.at(s.jumpIndex);
        if (jump.name != Post::jumpMovies.at(sort)) throw Error("Invalid jump movie table");
        const auto &t = *root.timeline;
        bool located = false;
        for (const auto &tag : t.root->tags) {
            if (!tag.sprite || tag.id != t.exports.at(root.name)) continue;
            const auto f = tag.sprite->frames.at(root.tick);
            for (unsigned j = 0; j < f.first+f.count; ++j) {
                const auto &item = tag.sprite->tags.at(j);
                if (item.kind != 0x7f) continue;
                auto place = t.placement(item);
                if (place.instanceName != "jump") continue;
                auto m = place.matrix;
                m.tx -= m.a*place.originX+m.c*place.originY;
                m.ty -= m.b*place.originX+m.d*place.originY;
                jump.placement = Impl::composePlacement(root.placement,m);
                located = true;
            }
        }
        if (!located) throw Error("Missing jump placement");
        jump.options.hiddenObjects.erase("sort_bt");
        auto parts = jump.timeline->sampleExportedFrame(*jump.source,jump.name,0,jump.options);
        std::array<OriginalProcesses::StartArea,15> result{};
        s.jumpPaths = {};
        for (const auto &part : parts) {
            auto m = Impl::composePlacement(jump.placement,part.matrix);
            if (part.instancePath == jump.name+"/sort_bt") {
                button.placement = m;
                s.sortArea = {m.a,m.b,m.c,m.d,m.tx,m.ty,part.bounds};
                button.options.textureOverrides["sort_bt"] = Post::sortTitles[sort];
                jump.options.hiddenObjects.insert("sort_bt");
                continue;
            }
            const auto slash = part.instancePath.rfind('/');
            if (slash == std::string::npos || slash < 3 || part.instancePath[slash-3] != '_') continue;
            const auto key = part.instancePath.substr(slash+1);
            if (key.find("jump_bt_") != 0) continue;
            const auto digits = part.instancePath.substr(slash-2,2);
            if (digits.find_first_not_of("0123456789") != std::string::npos) continue;
            const unsigned i = 10*(digits[0]-'0')+digits[1]-'0';
            if (i >= result.size()) continue;
            const auto image = (sort == 6 ? "jump_bt_skillrate" : key)+"_"+digits;
            (void)jump.source->texture(image);
            s.jumpPaths[i] = {part.instancePath,image};
            result[i] = {m.a,m.b,m.c,m.d,m.tx,m.ty,part.bounds};
        }
        return result;
    };
    services.drawMusic = [this,&tables](const OriginalProcesses::PostCaution::MusicFrame &frame,
                                        std::vector<BootLabel> &labels) {
        using Post = OriginalProcesses::PostCaution;
        auto &s = *impl_;
        auto &layers = s.postLayers;
        auto &active = s.musicActive;
        active.clear();
        auto present = [&](unsigned slot,bool visible=true) -> Impl::LogoLayer & {
            auto &layer = layers.at(slot);
            layer.visible = visible;
            if (visible) {
                if (layer.playing) layer.tick = layer.timeline->playFromIndex(layer.name,0,frame.age);
                layer.options.playbackTicks = frame.age;
                active.push_back(slot);
            }
            return layer;
        };
        auto hide = [](Impl::LogoLayer &layer,const char *key,bool hidden) {
            if (hidden) layer.options.hiddenObjects.insert(key);
            else layer.options.hiddenObjects.erase(key);
        };
        auto two = [](unsigned n) { return std::to_string(100+n%100).substr(1); };
        auto digits = [&](Impl::LogoLayer &layer,unsigned diff,int value) {
            constexpr const char *suffix[] = {"b","m","h","wh"};
            const std::string kind = suffix[diff];
            const bool split = !frame.levels && value >= 10;
            hide(layer,"main_difas",value < 0 || split);
            hide(layer,"main_skillas_10",!split);
            hide(layer,"main_skillas_01",!split);
            if (value < 0) return;
            auto &images = layer.options.textureOverrides;
            if (split) {
                images["main_skillas_10"] = "main_skillas_b_"+kind+"_"+two(value/10%10);
                images["main_skillas_01"] = "main_skillas_b_"+kind+"_"+two(value%10);
            } else images["main_difas"] = (frame.levels ? "main_difas_" : "main_skillas_a_")+kind+"_"+two(value);
        };
        auto caption = [&](Impl::LogoLayer &layer,unsigned song,unsigned diff,bool main,unsigned age) {
            const auto &rule = tables.catalog.at(song);
            const auto &text = tables.unlockSongs.at(song);
            constexpr uint32_t colors[] = {0xff2b6f07,0xffda7100,0xffa40000,0xff92097c};
            const std::string prefix = main ? "main_" : "card_";
            for (unsigned i = 0; i < 2; ++i)
                layer.options.hiddenObjects.insert(prefix+(i ? "art_name" : "music_name"));
            for (unsigned i = 0; i < 2; ++i) {
                if ((i ? rule.artistImage : rule.titleImage) != -1) continue;
                const auto &name = i ? text.artist : text.name;
                if (name.empty()) continue;
                const auto &marker = s.captionPoints[main ? 0 : 1][i];
                labels.push_back({layer.originX+marker[0],layer.originY+marker[1],colors[diff],name,
                                  false,uint8_t(main ? 14 : 13),false,s.captionWidths[main ? 0 : 1][i],age});
            }
        };
        auto &root = present(0);
        root.options.hiddenObjects.insert("sort_select");
        root.options.hiddenObjects.erase("position_range_l");
        root.options.hiddenObjects.insert("position_range_r");
        s.scrollMarker = frame.scrollX;
        auto &main = present(2);
        caption(main,s.selectedMusic.song,s.selectedMusic.difficulty,true,frame.captionAge);
        for (unsigned i = 3; i < 8; ++i) present(i,layers[i].visible);
        constexpr unsigned first = Post::musicInfoFirst-1;
        for (unsigned i = 0; i < 5; ++i) present(first+i,layers[first+i].visible);
        for (unsigned i = 0; i < 4; ++i) {
            auto &layer = present(first+5+i,s.selectedMusic.available[i]);
            digits(layer,i,frame.numbers[i]);
        }
        for (unsigned i = 0; i < 4; ++i) {
            auto &effect = s.musicDifficultyEffects[i];
            if (effect.visible) effect.tick = effect.timeline->playFromIndex(effect.name,0,frame.age);
        }
        s.jumpGroups = frame.groups;
        present(s.jumpIndex);
        present(s.jumpIndex+1+frame.sort);
        auto &grid = present(first-1,frame.gridMoving);
        grid.tick = frame.gridFrame;
        for (const auto &card : frame.cards) {
            const unsigned slot = 11+8*card.view;
            auto &layer = present(slot);
            layer.originX = card.x;
            layer.originY = card.y;
            if (card.touched) layer.tick = layer.timeline->resolveMovieClipFrame(layer.name,"touch",0);
            const auto &rule = tables.catalog.at(card.song);
            const auto &jacket = tables.unlockSongs.at(card.song).jacket.at(card.difficulty);
            const auto key = jacket+"s";
            if (layer.portrait != key) {
                const auto bank = std::find_if(s.smallJackets.begin(),s.smallJackets.end(),[&](const auto &pkg) {
                    if (!pkg) return false;
                    const auto &names = pkg->textures();
                    return std::any_of(names.begin(),names.end(),[&](const auto &it) { return it.nameCP932 == key; });
                });
                if (bank == s.smallJackets.end()) throw Error("Missing panel jacket: "+key);
                layer.portrait = key;
                layer.jacketBank = unsigned(bank-s.smallJackets.begin());
            }
            auto &images = layer.options.textureOverrides;
            const char *suffix[] = {"b","m","h","wh"};
            images["card_dif_base"] = std::string("card_dif_base_")+suffix[card.difficulty];
            hide(layer,"card_dif_base",!card.enabled);
            digits(layer,card.difficulty,card.enabled ? (frame.levels ? int(card.level) :
                                                          rule.skillRates.at(card.difficulty)) : -1);
            auto &base = present(slot+2+card.difficulty);
            base.originX = layer.originX+s.cardBaseOrigin[0];
            base.originY = layer.originY+s.cardBaseOrigin[1];
            base.tick = card.animatedBase ? frame.effectFrame%base.frames : 0;
            auto &select = present(slot+1,card.selected);
            select.originX = layer.originX+s.cardSelectOrigin[0];
            select.originY = layer.originY+s.cardSelectOrigin[1];
            caption(layer,card.song,card.difficulty,false,card.captionAge);
        }
        for (unsigned i = 0; i < 8; ++i) {
            const auto index = first+10+3*i;
            auto &card = present(index);
            if (i >= frame.friends.size()) continue;
            const auto &friendCard = frame.friends[i];
            card.originX = friendCard.x;
            card.originY = friendCard.y;
            card.portrait = "characard_s_"+std::to_string(1000+friendCard.player.character).substr(1);
            auto &score = present(index+(frame.friendsBy == 1 ? 2 : 1));
            score.originX = card.originX+s.friendScoreOrigin[0];
            score.originY = card.originY+s.friendScoreOrigin[1];
            score.number = friendCard.score;
            if (!friendCard.player.name.empty())
                labels.push_back({card.originX+s.friendTextOrigin[0]+64,card.originY+s.friendTextOrigin[1],
                                  friendCard.player.source ? 0xffffffffu : 0xffffff00u,
                                  friendCard.player.name,true,12});
        }
        root.options.textureOverrides["friend_switch_text"] = Post::friendSwitchImage(frame.friendsBy);
        if (frame.genreVisible) {
            auto &genre = present(s.genreIndex);
            genre.tick = frame.genre.frame;
            genre.options.playbackTicks = frame.genreAge;
            for (unsigned i = 0; i < 6; ++i) {
                const auto slot = s.genreIndex+1+i;
                auto &button = present(slot,layers[slot].visible);
                if (!button.visible) continue;
                const auto age = frame.genreTouchAge[i];
                button.tick = age ? button.timeline->resolveMovieClipFrame(button.name,"touch",age-1)
                                  : button.timeline->playFromIndex(button.name,0,frame.genreAge);
            }
        }
        if (frame.optionVisible) {
            auto &options = present(s.optionIndex);
            options.tick = options.timeline->playFromIndex(options.name,0,frame.optionAge);
            for (unsigned i = 1; i <= 2; ++i) present(s.optionIndex+i,layers[s.optionIndex+i].visible);
        }
        std::stable_sort(active.begin(),active.end(),[&](unsigned a,unsigned b) {
            return layers[a].level > layers[b].level;
        });
        s.musicSubmitted = true;
    };
    services.bindFriendCards = [this,&files] {
        using Post = OriginalProcesses::PostCaution;
        auto &s = *impl_;
        auto &layers = s.postLayers;
        if (layers.size()+1 != Post::musicInfoFirst+Post::musicInfoMovies.size())
            throw Error("Invalid friend movie owner");
        auto &music = layers[0];
        const auto parts = music.timeline->sampleExportedFrame(*music.source,music.name,music.tick,music.options);
        const auto marker = std::find_if(parts.begin(),parts.end(),[](const auto &part) {
            return part.instancePath == "music/friend_card";
        });
        if (marker == parts.end()) throw Error("Missing friend card placement");
        Post::FriendLayout layout{int32_t(marker->matrix.tx),int32_t(marker->matrix.ty),
                                  int32_t(marker->bounds[3]-marker->bounds[2])};
        music.options.hiddenObjects.insert("friend_card");
        if (!s.smallCharacterPackage)
            s.smallCharacterPackage = s.readTitle(files,103,"characard_s_00.ifs");
        if (!s.smallCharacterPackage) throw Error("Friend portrait atlas unavailable");
        (void)s.smallCharacterPackage->texture("characard_s_999");
        auto card = s.makeMusicLayer({42,"friend_card",71,true,false});
        s.friendScoreOrigin = Impl::musicOrigin(card,"friend_card_score");
        s.friendTextOrigin = Impl::musicOrigin(card,"friend_card_name");
        card.options.hiddenObjects.insert("friend_card_name");
        const auto score = s.makeMusicLayer({42,"friend_card_score",70,true,false});
        const auto skill = s.makeMusicLayer({42,"friend_card_skill",70,true,false});
        layers.reserve(layers.size()+24);
        int x = layout.x;
        if (x+1320 < 768) x += 1320;
        for (unsigned i = 0; i < 8; ++i) {
            if (x > 768) x -= 1320;
            auto &layer = layers.emplace_back(card);
            layer.originX = x;
            layer.originY = layout.y;
            auto &options = layer.options;
            options.textureOverrides["friend_card_rank_as"] = "friend_card_rank_as_0"+std::to_string(i);
            options.textureOverrides["friend_card_waku"] = "friend_card_waku_0"+std::to_string(std::min(i,3u));
            options.hiddenObjects.insert("friend_card_score");
            const auto sprites = layer.timeline->sampleExportedFrame(*layer.source,layer.name,0,options);
            for (const auto &binding : options.textureOverrides) {
                if (std::none_of(sprites.begin(),sprites.end(),[&](const auto &p) {
                        return p.texture == binding.second;
                    })) throw Error("Missing friend card image: "+binding.second);
            }
            layers.push_back(score);
            layers.push_back(skill);
            x += 165;
        }
        return layout;
    };
    services.bindRecommendations = [this](const OriginalProcesses::PostCaution::Recommendations &rows) {
        using Post = OriginalProcesses::PostCaution;
        auto &s = *impl_;
        auto &layers = s.postLayers;
        if (layers.size()+1 != Post::recommendationFirst || !s.smallCharacterPackage)
            throw Error("Invalid recommendation owner");
        Post::RecommendationLayout layout;
        constexpr auto clip = Post::recommendationClip;
        constexpr unsigned start = Post::recommendationFirst-1;
        layers.reserve(start+28);
        for (const auto &d : Post::recommendationMovies) layers.push_back(s.makeMusicLayer(d));
        auto &window = layers[start];
        layers[start+2].userParams[0] = layers[start+4].userParams[0] = 0x80000001u;
        // Preserve the hidden attachment state. Read open geometry from the
        // normal label without advancing the running movie.
        const auto normal = window.timeline->resolveMovieClipFrame(window.name,"normal",20);
        const auto parts = window.timeline->sampleExportedFrame(*window.source,window.name,normal);
        auto marker = [](const std::vector<AfpSpriteCommand> &commands,const std::string &path)
            -> const AfpSpriteCommand & {
            const auto it = std::find_if(commands.begin(),commands.end(),[&](const auto &cmd) {
                return cmd.instancePath == path;
            });
            if (it == commands.end()) throw Error("Missing recommendation marker: "+path);
            return *it;
        };
        for (unsigned i = 0; i < 2; ++i) {
            const auto key = std::string(i ? "friend_change_bt" : "friend_close_bt");
            const auto &part = marker(parts,"friend_select/"+key);
            const auto &m = part.matrix;
            layout.actions[i] = {m.a,m.b,m.c,m.d,m.tx,m.ty,part.bounds};
            window.options.hiddenObjects.insert(key);
            auto &button = layers[start+1+2*i];
            button.placement = m;
            button.options.hiddenObjects.insert(key+"_cmp");
            layers[start+2+2*i].placement = m;
        }
        const auto &cardOrigin = marker(parts,"friend_select/fcard").matrix;
        window.options.hiddenObjects.insert("fcard");
        if (!rows[0].empty()) window.options.hiddenObjects.insert("no_player");
        window.options.textureOverrides["title"] = "title_osusume";
        const auto action = s.makeMusicLayer({76,"friend_bt",29,true,false});
        for (unsigned i = 0; i < 10; ++i) {
            auto &layer = layers.emplace_back(action);
            layer.layerMask = clip;
            layer.options.textureOverrides["friend_bt"] = "friend_bt_00";
        }
        const auto point = s.makeMusicLayer({76,"position_point",32,true,false});
        layers.push_back(point);
        layers.push_back(point);
        if (rows[0].empty() && rows[1].empty()) return layout;
        const auto card = s.makeMusicLayer({76,"fcard",31,true,false});
        for (unsigned group = 0; group < 2; ++group) {
            const auto count = unsigned(rows[group].size());
            if (count > 5) throw Error("Invalid recommendation group size");
            for (unsigned i = 0; i < count; ++i) {
                const auto &row = rows[group][i];
                auto &layer = layers.emplace_back(card);
                layer.layerMask = clip;
                layer.placement = cardOrigin;
                layer.placement.tx += Post::recommendationX(count,i);
                const auto index = 5*group+i;
                auto &options = layer.options;
                auto texture = [&](const std::string &name,const std::string &prefix,unsigned number) {
                    const auto key = prefix+(number < 10 ? "0" : "")+std::to_string(number);
                    (void)layer.source->texture(key);
                    options.textureOverrides[name] = key;
                };
                texture("fcard","fcard_",group);
                if (row.grade == -1) options.hiddenObjects.insert("fclass");
                else texture("fclass","fclass_",unsigned(row.grade));
                texture("fsp_01","fskill_as_small_",row.skill%10);
                texture("fsp_00","fskill_as_big_",row.skill/10%10);
                unsigned divisor = 100;
                for (const char *key : {"fsp_10","fsp_100","fsp_1000"}) {
                    if (row.skill < divisor) options.hiddenObjects.insert(key);
                    else texture(key,"fskill_as_big_",row.skill/divisor%10);
                    divisor *= 10;
                }
                const auto character = row.character < 86 ? row.character : 0;
                layer.portrait = "characard_s_"+std::to_string(1000+character).substr(1);
                (void)s.smallCharacterPackage->texture(layer.portrait);
                const auto commands = layer.timeline->sampleExportedFrame(*layer.source,layer.name,0,options);
                const auto &area = marker(commands,"fcard/friend_bt");
                const auto transform = Impl::composePlacement(layer.placement,area.matrix);
                auto &button = layers[start+6+index];
                button.placement = transform;
                if (row.linked) button.options.textureOverrides["friend_bt"] = "friend_bt_01";
                else {
                    auto bounds = area.bounds;
                    bounds[0] = std::max(bounds[0],float(clip[0])-transform.tx);
                    bounds[1] = std::min(bounds[1],float(clip[0]+clip[2])-transform.tx);
                    bounds[2] = std::max(bounds[2],float(clip[1])-transform.ty);
                    bounds[3] = std::min(bounds[3],float(clip[1]+clip[3])-transform.ty);
                    if (bounds[1] > bounds[0] && bounds[3] > bounds[2])
                        layout.buttons[index] = {transform.a,transform.b,transform.c,transform.d,
                                                 transform.tx,transform.ty,bounds};
                }
                options.hiddenObjects.insert("friend_name");
                options.hiddenObjects.insert("friend_bt");
                layout.labels[index] = u"[f:2][sz:16][ol:1][olc:3E2710][c:FFFFFF]";
                if (!row.name.empty()) layout.labels[index] += fonts().decode932(row.name);
            }
        }
        return layout;
    };
    services.bindSortJump = [this] {
        auto &s = *impl_;
        using Post = OriginalProcesses::PostCaution;
        auto &layers = s.postLayers;
        layers[0].options.hiddenObjects.insert("jump");
        s.jumpIndex = unsigned(layers.size());
        auto button = s.makeMusicLayer({42,"sort_bt",47,false,false});
        button.options.hiddenObjects.insert("shibori_bt_select_00");
        layers.push_back(std::move(button));
        for (const auto *name : Post::jumpMovies)
            layers.push_back(s.makeMusicLayer({42,name,47,false,false}));
    };
    services.bindSortWindow = [this] {
        auto &s = *impl_;
        using Post = OriginalProcesses::PostCaution;
        if (!s.afp || !s.info.reset || s.background.record) throw Error("Invalid sort layer owner");
        auto &layers = s.postLayers;
        layers[0].options.hiddenObjects.insert("sort_select");
        layers[0].options.hiddenObjects.insert("shibori_select");
        auto base = s.makeMusicLayer({42,"sort_select_base",40,true,false});
        const auto markers = base.timeline->sampleExportedFrame(*base.source,base.name,40);
        const auto &parent = layers[0];
        const auto music = parent.timeline->sampleExportedFrame(*parent.source,parent.name,0);
        for (const auto &part : music)
            if (part.instancePath == "music/sort_select") base.placement = part.matrix;
        const unsigned root = unsigned(layers.size());
        layers.push_back(std::move(base));
        const auto button = s.makeMusicLayer({42,"sort_bt",39,false,false});
        const auto effect = s.makeMusicLayer({42,"shibori_bt_select_00",39,true,true});
        for (unsigned i = 0; i < Post::sortTitles.size(); ++i) {
            auto &child = layers.emplace_back(button);
            auto &window = layers[root];
            const auto key = "sort_bt_0"+std::to_string(i);
            const auto it = std::find_if(markers.begin(),markers.end(),[&](const auto &part) {
                return part.instancePath == window.name+"/"+key;
            });
            if (it == markers.end()) throw Error("Missing sort marker: "+key);
            window.options.hiddenObjects.insert(key);
            child.placement = Impl::composePlacement(window.placement,it->matrix);
            child.options.textureOverrides["sort_bt"] = Post::sortTitles[i];
            const auto parts = child.timeline->sampleExportedFrame(*child.source,child.name,0,child.options);
            for (const auto &part : parts)
                if (part.instancePath == "sort_bt/shibori_bt_select_00") {
                    auto &slot = s.sortEffects[i];
                    slot = effect;
                    slot.placement = Impl::composePlacement(child.placement,part.matrix);
                    child.options.hiddenObjects.insert("shibori_bt_select_00");
                }
        }
        try {
            const auto handle = s.createUserLayer(s.background,8,120,3,41);
            s.info.afp = s.afp->stats();
            s.info.counters = s.memory->counters();
            return handle;
        } catch (...) {
            s.releaseBackground();
            throw;
        }
    };
    services.musicSortArea = [this] { return impl_->sortArea; };
    services.genrePose = [this](bool leaving,unsigned tick) {
        // 10123A00 starts the actual genre player. 10123910 seeks the out
        // label and 100298F0 tests its last frame, including the loop jump.
        auto &s = *impl_;
        auto &parent = s.postLayers.at(s.genreIndex);
        OriginalProcesses::PostCaution::GenrePose pose{};
        const auto &t = *parent.timeline;
        const auto first = leaving ? t.resolveMovieClipFrame(parent.name,"out",0) : 0u;
        parent.tick = pose.frame = t.playFromIndex(parent.name,first,tick);
        pose.ended = parent.tick+1 >= parent.frames;
        const auto parts = t.sampleExportedFrame(*parent.source,parent.name,parent.tick);
        for (unsigned i = 0; i < pose.areas.size(); ++i) {
            const std::string name = "genre_select_bt_0"+std::to_string(i);
            auto &button = s.postLayers.at(s.genreIndex+1+i);
            button.visible = false;
            for (const auto &part : parts) {
                if (part.instancePath != parent.name+"/"+name) continue;
                button.placement = Impl::composePlacement(parent.placement,part.matrix);
                button.opacity = parent.opacity*part.multiply[3];
                button.visible = button.opacity > 0;
                if (button.visible) {
                    const auto &m = button.placement;
                    pose.areas[i] = {m.a,m.b,m.c,m.d,m.tx,m.ty,part.bounds};
                }
                break;
            }
            parent.options.hiddenObjects.insert(name);
        }
        return pose;
    };
    services.musicOptionAreas = [this](unsigned tick) {
        using Post = OriginalProcesses::PostCaution;
        auto &s = *impl_;
        auto &parent = s.postLayers.at(s.optionIndex);
        parent.tick = parent.timeline->playFromIndex(parent.name,0,tick);
        const auto parts = parent.timeline->sampleExportedFrame(*parent.source,parent.name,parent.tick);
        std::array<OriginalProcesses::StartArea,2> areas{};
        for (unsigned i = 0; i < areas.size(); ++i) {
            auto &button = s.postLayers.at(s.optionIndex+1+i);
            button.visible = false;
            const std::string name = Post::optionMovies[i+1].name;
            parent.options.hiddenObjects.insert(name);
            for (const auto &part : parts) {
                if (part.instancePath != parent.name+"/"+name) continue;
                button.placement = Impl::composePlacement(parent.placement,part.matrix);
                button.opacity = parent.opacity*part.multiply[3];
                button.visible = button.opacity > 0;
                const auto &m = button.placement;
                if (button.visible) areas[i] = {m.a,m.b,m.c,m.d,m.tx,m.ty,part.bounds};
                break;
            }
        }
        return areas;
    };
    services.bindGenreWindow = [this] {
        auto &s = *impl_;
        using Post = OriginalProcesses::PostCaution;
        s.genreIndex = unsigned(s.postLayers.size());
        s.postLayers.push_back(s.makeMusicLayer({42,"genre_select",30,true,false}));
        const auto button = s.makeMusicLayer({42,"genre_select_bt",0,true,false});
        for (auto image : Post::genreImages) {
            auto &layer = s.postLayers.emplace_back(button);
            layer.options.textureOverrides["genre_select_bt"] = "genre_select_bt_0"+std::to_string(image);
            (void)layer.timeline->sampleExportedFrame(*layer.source,layer.name,0,layer.options);
        }
    };
    services.bindRivalWait = [this] {
        using Post = OriginalProcesses::PostCaution;
        auto &s = *impl_;
        auto &layers = s.postLayers;
        const auto start = layers.size();
        for (const auto &d : Post::rivalWaitMovies) layers.push_back(s.makeMusicLayer(d));
        for (unsigned i : {0u,2u}) {
            auto &target = layers[start+6+i];
            const auto marker = "x_match_info_0"+std::to_string(i);
            const auto parts = target.timeline->sampleExportedFrame(*target.source,target.name,0);
            for (const auto &part : parts) {
                if (part.instancePath != target.name+"/"+marker) continue;
                auto &effect = s.rivalEffects[i/2];
                effect = s.makeMusicLayer({44,marker.c_str(),target.level,true,false});
                effect.placement = part.matrix;
                target.options.hiddenObjects.insert(marker);
                break;
            }
        }
        auto &music = layers[0];
        std::array<int32_t,4> bounds{};
        unsigned found = 0;
        for (const auto &tag : music.timeline->root->tags) {
            if (!tag.sprite || tag.id != music.timeline->exports.at("music")) continue;
            const auto frame = tag.sprite->frames.at(0);
            for (unsigned j = frame.first; j < frame.first+frame.count; ++j) {
                const auto &item = tag.sprite->tags.at(j);
                if (item.kind != 0x7f) continue;
                const auto marker = music.timeline->placement(item);
                if (marker.instanceName == "position_range_l") {
                    bounds[0] = int32_t(marker.matrix.tx);
                    bounds[1] = int32_t(marker.matrix.ty)-10;
                    found |= 1;
                } else if (marker.instanceName == "position_range_r") {
                    bounds[2] = int32_t(marker.matrix.tx);
                    found |= 2;
                }
            }
        }
        if (found != 3 || bounds[2] <= bounds[0]) throw Error("Invalid music scroll markers");
        bounds[2] -= bounds[0];
        bounds[3] = 20;
        music.options.hiddenObjects.insert("position_range_l");
        music.options.hiddenObjects.insert("position_range_r");
        return bounds;
    };
    services.bindMusicMemory = [this](const OriginalProcesses::PostCaution::MemoryWindow &state,unsigned sort) {
        using Post = OriginalProcesses::PostCaution;
        auto &s = *impl_;
        if (!s.background.record || s.memoryList.record || s.memoryPlate.record || s.postLayers.size() < 8)
            throw Error("Invalid music memory layer owner");
        Post::MemoryLayers result{};
        auto &layers = s.postLayers;
        layers.reserve(layers.size()+60);
        auto sample = [](const Impl::LogoLayer &layer,unsigned frame) {
            return layer.timeline->sampleExportedFrame(*layer.source,layer.name,frame,layer.options);
        };
        auto find = [](const auto &parts,const std::string &key) -> const AfpSpriteCommand & {
            const auto found = std::find_if(parts.begin(),parts.end(),[&](const auto &part) {
                return part.instancePath == key;
            });
            if (found == parts.end()) throw Error("Missing music memory marker: "+key);
            return *found;
        };
        auto attach = [&](Impl::LogoLayer &parent,Impl::LogoLayer &child,const auto &parts,const char *key) {
            const auto &part = find(parts,parent.name+"/"+key);
            child.placement = Impl::composePlacement(parent.placement,part.matrix);
            child.opacity = parent.opacity*part.multiply[3];
            child.originX = parent.originX;
            child.originY = parent.originY;
            parent.options.hiddenObjects.insert(key);
        };
        auto &root = layers[0];
        auto initial = sample(root,root.tick);
        constexpr const char *markers[] = {"shibori_bt","friend_switch_bt","music_memory_bt","music_memory_bt_event"};
        constexpr unsigned indexes[] = {3,4,5,7};
        for (unsigned i = 0; i < 4; ++i) {
            auto &child = layers[indexes[i]];
            attach(root,child,initial,markers[i]);
            const auto &m = child.placement;
            result.buttons[i] = {m.a,m.b,m.c,m.d,m.tx,m.ty,find(initial,root.name+"/"+markers[i]).bounds};
            child.visible = i < 2 || (i == 2 ? state.enabled : state.event);
        }
        result.swipe = {1,0,0,1,0,795,{0,768,0,450}};
        attach(root,layers[6],initial,"music_memory_stone");
        layers[6].visible = state.enabled;
        if (!state.enabled || state.event) root.options.hiddenObjects.insert("music_memory_base");
        if (!state.event) root.options.hiddenObjects.insert("music_memory_base_event");
        root.options.textureOverrides["friend_switch_text"] = Post::friendSwitchImage(sort);
        root.options.textureOverrides["info_text"] = "info_text_00";
        layers[3].options.textureOverrides["shibori_bt"] = "shibori_bt_music_00";
        (void)sample(root,root.tick);
        (void)sample(layers[3],0);
        const auto memory = layers.size();
        for (const auto &d : Post::memoryMovies) layers.push_back(s.makeMusicLayer(d));
        auto &ghost = layers[memory];
        const auto open = sample(ghost,ghost.timeline->resolveMovieClipFrame(ghost.name,"normal",20));
        for (unsigned i = 1; i <= 4; ++i)
            attach(ghost,layers[memory+i],open,Post::memoryMovies[i].name);
        auto &close = layers[memory+4];
        auto &label = layers[memory+5];
        label.userParams[0] = 0x80000001u;
        attach(close,label,sample(close,0),"friend_close_bt_cmp");
        if (state.event) {
            const auto start = layers.size();
            for (const auto &d : Post::composerMovies) layers.push_back(s.makeMusicLayer(d));
            auto &hunt = layers[start];
            const auto parts = sample(hunt,hunt.timeline->resolveMovieClipFrame(hunt.name,"normal",20));
            for (unsigned page = 0; page < 2; ++page) {
                attach(hunt,layers[start+1+page],parts,"com_base");
                const auto pageName = page ? "com_bt_01" : "com_bt_00";
                attach(hunt,layers[start+3+page],parts,pageName);
                auto &action = layers[start+5+page];
                attach(hunt,action,parts,page ? "hunt_bt_00" : "hunt_bt_01");
                auto &child = layers[start+7+page];
                child.userParams[0] = 0x80000001u;
                attach(action,child,sample(action,0),"hunt_bt_cmp");
            }
            const auto select = s.makeMusicLayer({90,"mjs_sel",41,false,false});
            const auto difficulty = s.makeMusicLayer({90,"hunt_dif",39,false,false});
            for (unsigned page = 0; page < 2; ++page) {
                auto &base = layers[start+1+page];
                const auto markers = sample(base,0);
                const auto &cover = find(markers,base.name+"/mjs");
                const auto &cleared = find(markers,base.name+"/toubatsu");
                const unsigned columns = page ? 3 : 4;
                for (unsigned j = 0; j < 3*columns; ++j) {
                    const auto index = page*12+j;
                    const auto &card = state.cards[index];
                    const auto x = int(j%columns*135), y = int(j/columns*130);
                    const auto bank = std::find_if(s.smallJackets.begin(),s.smallJackets.end(),[&](const auto &pkg) {
                        if (!pkg) return false;
                        const auto &names = pkg->textures();
                        return std::any_of(names.begin(),names.end(),[&](const auto &it) {
                            return it.nameCP932 == card.jacket;
                        });
                    });
                    if (bank == s.smallJackets.end()) throw Error("Missing event jacket: "+card.jacket);
                    auto &image = s.composerImages[index];
                    image = cover;
                    image.matrix.tx += x;
                    image.matrix.ty += y;
                    image.texture = card.jacket;
                    image.solidColor.reset();
                    s.composerBanks[index] = unsigned(bank-s.smallJackets.begin());
                    auto &mark = s.composerMarks[index];
                    mark = cleared;
                    mark.matrix.tx += x;
                    mark.matrix.ty += y;
                    mark.texture = "toubatsu_00";
                    mark.solidColor.reset();
                    mark.multiply[3] = card.cleared ? mark.multiply[3] : 0;
                    const auto m = Impl::composePlacement(base.placement,image.matrix);
                    if (!card.cleared)
                        result.cards[index] = {m.a,m.b,m.c,m.d,m.tx,m.ty,image.bounds};
                    auto &sel = layers.emplace_back(select);
                    attach(base,sel,markers,"mjs_sel");
                    sel.originX += x;
                    sel.originY += y;
                    auto &dif = layers.emplace_back(difficulty);
                    attach(base,dif,markers,"hunt_dif");
                    dif.originX += x;
                    dif.originY += y;
                    const char *names[] = {"b","m","h","wh"};
                    if (card.difficulty >= 4 || card.level >= 15) throw Error("Invalid event difficulty");
                    const std::string suffix = names[card.difficulty];
                    dif.options.textureOverrides["hunt_dif_base"] = "dif_base_"+suffix;
                    dif.options.textureOverrides["hunt_difas"] = "difas_"+suffix+"_"+
                        (card.level < 10 ? "0" : "")+std::to_string(card.level);
                    if (card.cleared) {
                        dif.options.hiddenObjects.insert("hunt_dif_base");
                        dif.options.hiddenObjects.insert("hunt_difas");
                    }
                    (void)sample(dif,0);
                }
                base.options.hiddenObjects.insert("mjs");
                base.options.hiddenObjects.insert("toubatsu");
            }
            s.composerPage = state.page;
        }
        s.optionIndex = unsigned(layers.size());
        for (const auto &d : Post::optionMovies) layers.push_back(s.makeMusicLayer(d));
        try {
            result.list = s.createUserLayer(s.memoryList,9,120*1024,3,32);
            result.plate = s.createUserLayer(s.memoryPlate,10,120,3,28);
            s.info.afp = s.afp->stats();
            s.info.counters = s.memory->counters();
        } catch (...) {
            s.releaseMemoryLayers();
            throw;
        }
        return result;
    };
    services.captionSpace = [this] {
        const auto *space = fonts().lookup(14,u' ');
        if (!space) throw Error("Missing mode caption font metrics");
        return float(space->advance);
    };
    using Post = OriginalProcesses::PostCaution;
    auto appendTutorial = [this](size_t start,const auto &descs,unsigned priorityCount) {
        auto &layers = impl_->tutorialLayers;
        if (layers.size() != start) throw Error("Tutorial layers out of order");
        const auto &bank = residents();
        const auto &state = bank.state();
        for (size_t i = 0; i < descs.size(); ++i) {
            const auto &d = descs[i];
            const auto it = impl_->postPackages.find(d.package);
            const AfpPackage *pkg = nullptr;
            if (it != impl_->postPackages.end()) pkg = it->second.get();
            else {
                const auto row = std::find(state.rows.begin(),state.rows.end(),d.package);
                if (row == state.rows.end()) throw Error("Missing tutorial panel package");
                pkg = &bank.package(state.packageIds.at(size_t(row-state.rows.begin())));
            }
            Impl::LogoLayer layer;
            layer.name = d.name;
            layer.source = pkg;
            layer.packageId = d.package;
            layer.level = d.level;
            layer.playing = true;
            layer.visible = d.visible;
            if (i < priorityCount) layer.priority = 0x80000001u;
            layer.timeline = std::make_unique<AfpTimeline>(pkg->movieBytes(layer.name),
                                                           pkg->bitStreamBytes(layer.name));
            const auto &timeline = *layer.timeline;
            const auto symbol = timeline.exports.at(layer.name);
            for (const auto &tag : timeline.root->tags)
                if (tag.sprite && tag.id == symbol) layer.frames = uint32_t(tag.sprite->frames.size());
            if (!layer.frames) throw Error("Empty tutorial panel export: " + layer.name);
            layers.push_back(std::move(layer));
        }
    };
    services.bindTutorialPanel = [appendTutorial] { appendTutorial(0,Post::tutorialLayers,0); };
    services.bindTutorialReady = [appendTutorial] {
        constexpr std::array<Post::TutorialLayer,1> ready{{{34,"ready",24,false}}};
        appendTutorial(6,ready,1);
    };
    auto requireTexture = [this](const std::string &name) {
        for (const auto &entry : impl_->postPackages)
            for (const auto &tex : entry.second->textures())
                if (tex.nameCP932 == name) return;
        const auto &bank = residents();
        for (auto id : bank.state().packageIds)
            for (const auto &tex : bank.package(id).textures())
                if (tex.nameCP932 == name) return;
        throw Error("Missing tutorial texture: " + name);
    };
    services.bindTutorialDamage = [this,appendTutorial,requireTexture](unsigned color) {
        appendTutorial(7,Post::damageLayers,0);
        for (unsigned i = 0; i < 2; ++i) {
            auto &layer = impl_->tutorialLayers[7+i];
            const auto *variant = (color^i) ? "damage_eff_blue" : "damage_eff_red";
            requireTexture(variant);
            layer.afpBlend = 8;
            layer.options.textureOverrides["damage_eff"] = variant;
        }
    };
    services.bindTutorialCombo = [appendTutorial] { appendTutorial(9,Post::comboLayers,8); };
    services.bindStageLines = [this,requireTexture](unsigned color,const FieldGeometry &field) {
        StageGraphicOptions options;
        options.field = field;
        options.localColor = int(color);
        options.topLaneCount = 0;
        auto lines = drawStageJudgmentGraphics(options);
        for (const auto &line : lines) requireTexture(line.name);
        impl_->tutorialLines = std::move(lines);
    };
    services.tutorialCaptionSpace = [this] {
        const auto *space = fonts().lookup(15,u' ');
        if (!space) throw Error("Missing tutorial caption font metrics");
        return float(space->advance);
    };
    services.drawTutorialLabels = [this](std::vector<BootLabel> &out) {
        const auto &s = *impl_;
        if (s.tutorialSubmitted)
            out.insert(out.end(),s.tutorialLabels.begin(),s.tutorialLabels.end());
    };
    services.bindTutorialFrame = [this,appendTutorial,requireTexture,&files](const TutorialController &stage) {
        // 100B27A0 loads the small card atlas separately from the 103 resident rows.
        if (!impl_->smallCharacterPackage)
            impl_->smallCharacterPackage = impl_->readTitle(files,103,"characard_s_00.ifs");
        if (!impl_->smallCharacterPackage) throw Error("Tutorial card atlas unavailable");
        const std::array<Post::TutorialLayer,3> frame{{
            {stage.framePackage,"gmframe",22,true},{34,"danger",77,false},{34,"danger_eff",78,false}
        }};
        appendTutorial(28,frame,0);
        auto &main = impl_->tutorialLayers[28];
        main.originX = -15;
        main.options = stageFrameOptions(stage.difficulty,0,stage.mode,int(stage.movieSettings[0]));
        for (const auto &binding : main.options.textureOverrides) requireTexture(binding.second);
        for (unsigned i = 0; i < 2; ++i) {
            const auto &player = stage.framePlayers[i];
            (void)impl_->smallCharacterPackage->texture(player.portrait);
            impl_->tutorialPortraits[i] = {player.portrait,player.offset[0],player.offset[1],23};
            impl_->tutorialClips[i] = {i ? 609 : 14,1245,144,94};
        }
        // Resolve attachment points from the original display list before
        // suppressing its untextured placeholders. Include the frame offset.
        auto marker = [](const Impl::LogoLayer &layer,const std::string &name) {
            const auto parts = layer.timeline->sampleExportedFrame(*layer.source,layer.name,0);
            for (const auto &part : parts)
                if (part.instancePath == layer.name+"/"+name) return part;
            throw Error("Missing tutorial frame marker: "+name);
        };
        auto &s = *impl_;
        for (unsigned i = 0; i < 2; ++i) {
            const std::string suffix = i ? "_rival" : "_you";
            auto &portrait = s.tutorialPortraits[i];
            const auto anchor = marker(main,"characard_s"+suffix);
            const auto point = anchor.matrix.project((anchor.bounds[0]+anchor.bounds[1])*.5f,
                                                     (anchor.bounds[2]+anchor.bounds[3])*.5f);
            portrait.x += main.originX+int(point[0]);
            portrait.y += main.originY+int(point[1]);
            const char *fields[] = {"area","name","shop","torina"};
            for (unsigned j = 0; j < 4; ++j) {
                const auto label = marker(main,fields[j]+suffix);
                s.tutorialLabels.push_back({main.originX+int(label.matrix.tx),main.originY+int(label.matrix.ty),
                    0xff64350b,stage.framePlayers[i].text[j],false,uint8_t(j == 3 ? 16 : 8)});
            }
        }
        const auto title = marker(s.tutorialLayers.at(1),"mn");
        s.tutorialLayers[1].options.hiddenObjects.insert("mn");
        // 1014C440 uses the fixed label for mode 6 and a width-aware
        // 10129060 caption on the same mn anchor during regular play.
        const auto left = title.matrix.project(title.bounds[0],0);
        const auto right = title.matrix.project(title.bounds[1],0);
        const auto width = unsigned(std::abs(right[0]-left[0]));
        if (!width || width > 768) throw Error("Invalid stage title anchor");
        s.tutorialLabels.push_back({int((left[0]+right[0])*.5f),int(title.matrix.ty),
                                    0xffffffff,stage.mode == 6 ? stage.frameTitle : stage.songTitle,true,15,
                                    false,stage.mode == 6 ? 0u : width});
    };
    services.bindTutorialBackground = [this,appendTutorial](unsigned package) {
        const std::array<Post::TutorialLayer,2> background{{
            {package,"gmbg_00",79,true},{package,"gmbg_01",79,false}
        }};
        appendTutorial(31,background,2);
        for (unsigned i : {31u,32u}) impl_->tutorialLayers[i].centered = true;
    };
    services.createTutorialLayer = [this] {
        auto &s = *impl_;
        if (!s.afp || !s.info.reset || s.background.record || s.tutorialLayers.size() != 33)
            throw Error("Invalid tutorial background layer creation");
        try {
            // 100290F0(80,1). Slots 0..7 are reserved for progress and temporary sprites.
            s.info.tutorialLayer = s.createUserLayer(s.background,8,120,3,80);
            s.info.afp = s.afp->stats();
            s.info.counters = s.memory->counters();
            return s.info.tutorialLayer;
        } catch (...) {
            s.releaseBackground();
            throw;
        }
    };
    services.bindTutorialChip = [this,appendTutorial,requireTexture](unsigned index,unsigned color,int x,int y) {
        if (index >= 6 || color > 1) throw Error("Invalid tutorial top chip");
        const std::array<Post::TutorialLayer,2> movies{{
            {34,"line_top_eff",68,true},{33,"top_assist",68,true}
        }};
        auto &layers = impl_->tutorialLayers;
        const auto start = layers.size();
        if (start < 33) throw Error("Tutorial top chip out of order");
        appendTutorial(start,movies,0);
        auto &effect = layers[start];
        auto &assist = layers[start+1];
        effect.centered = assist.centered = true;
        effect.originX = assist.originX = x;
        effect.originY = y;
        effect.afpBlend = 8;
        assist.originY = FieldGeometry{}.y(4);
        assist.visible = false;
        StageGraphicOptions options;
        options.localColor = int(color);
        for (auto draw : stageTopChip(options,index)) {
            // The chip and its AFP effect share the 1014F8A0 anchor.
            draw.x = x;
            draw.y = y;
            requireTexture(draw.name);
            impl_->tutorialLines.push_back(draw);
        }
    };
    services.bindTutorialScore = [this,requireTexture](unsigned color) {
        auto &base = impl_->tutorialLayers.at(0);
        for (unsigned i = 0; i < 2; ++i) {
            const std::string suffix = i ? "_rival" : "_you";
            for (const char *name : {"score_as","life_as","combo","combo_as"})
                base.options.hiddenObjects.insert(name+suffix);
            const auto name = "score"+suffix;
            const auto image = name+((color^i) ? "_blue" : "_red");
            requireTexture(image);
            base.options.textureOverrides[name] = image;
        }
    };
    services.bindTutorialGauges = [this,appendTutorial] {
        const std::array<Post::TutorialLayer,4> movies{{
            {34,"cl_gauge_you",74,false},{34,"cl_gauge",73,false},
            {34,"jr_gauge_tubu",73,false},{34,"jr_gauge_rival",74,false}
        }};
        auto &layers = impl_->tutorialLayers;
        const auto first = layers.size();
        appendTutorial(first,movies,0);
        layers.front().options.hiddenObjects.insert("cl_gauge");
        layers[first+1].opacity = .75f;
        return layers[first+1].frames;
    };
    services.bindTutorialJR = [this,appendTutorial](unsigned index,unsigned color) {
        auto &layers = impl_->tutorialLayers;
        if (index >= 10 || color > 1 || layers.size() < 37+index)
            throw Error("Invalid tutorial JR slot");
        const auto base = layers.size()-index-4;
        const std::array<Post::TutorialLayer,1> row{{
            {34,color ? "jr_gauge_tubu_blue" : "jr_gauge_tubu_red",73,false}
        }};
        appendTutorial(layers.size(),row,0);
        layers[base+2+index/5].options.hiddenObjects.insert("jr_gauge_tubu_0"+std::to_string(index%5));
    };
    services.bindGaugePart = [this,requireTexture](const std::string &name,const std::string &image) {
        auto &layers = impl_->tutorialLayers;
        if (layers.size() < 47) throw Error("Missing tutorial gauge timelines");
        requireTexture(image);
        // The shutter is added after the gauge constructor. Resolve the
        // named owner for both construction and subsequent digit changes.
        const auto owner = std::find_if(layers.begin(),layers.end(),[](const auto &layer) {
            return layer.name == "cl_gauge_you";
        });
        if (owner == layers.end()) throw Error("Missing clear gauge owner");
        owner->options.textureOverrides[name] = image;
    };
    services.createTutorialLongSprite = [this,requireTexture](unsigned kind) {
        const char *names[] = {"long_body_red","long_tail_red","long_tail_bg_red","long_tail_switch"};
        constexpr int layers[] = {62,40,61,40};
        auto &sprites = impl_->tutorialLongSprites;
        if (kind >= 4 || sprites.size() >= 134) throw Error("Invalid tutorial long sprite");
        if (sprites.size() < 3 || sprites.size() == 102) requireTexture(names[kind]);
        SpriteDraw draw{names[kind],0,0,layers[kind]};
        if (!kind) draw.anchorY = 0;
        if (kind == 0 || kind == 2) draw.afpBlend = 8;
        sprites.push_back({draw,0x80000001u});
        return uint32_t(sprites.size());
    };
    services.createTutorialSpark = [this,requireTexture] {
        auto &sprites = impl_->tutorialSparks;
        if (sprites.empty()) requireTexture("eff_just_red_00");
        if (sprites.size() >= 192) throw Error("Tutorial spark capacity exceeded");
        sprites.push_back({"eff_just_red_00",0,0,0,0,1,0});
        return uint32_t(sprites.size());
    };
    services.positionComboLines = [this](const Post::ComboLines &points) {
        auto &layers = impl_->tutorialLayers;
        for (unsigned i = 0; i < Post::comboLayers.size(); ++i)
            layers.at(9+i).visible = false;
        for (unsigned i = 0; i < points.size(); ++i) {
            auto &layer = layers.at(18+i);
            layer.originX = points[i].x;
            layer.originY = points[i].y;
            layer.rotation = i < 5 ? 0.f : 3.1415927410125732f;
            layer.alignment = {3,2};
            // 1014F220 aligns to bottom center, then turns the five
            // rival rays through pi around that registration point.
            const auto &bounds = layer.timeline->location;
            const float x = .5f*(bounds[0]+bounds[1]), y = bounds[3];
            auto &m = layer.placement;
            m.a = m.d = std::cos(layer.rotation);
            m.b = std::sin(layer.rotation);
            m.c = -m.b;
            m.tx = -(m.a*x+m.c*y);
            m.ty = -(m.b*x+m.d*y);
        }
    };
    services.updateStageCombo = [this](const Post::ComboPanel &combo) {
        uint32_t ended = 0;
        for (unsigned i = 0; i < combo.elapsed.size(); ++i) {
            auto &movie = impl_->tutorialLayers.at(9+i);
            const auto bit = 1u << i;
            movie.visible = (combo.playing & bit) != 0;
            if (!movie.visible) continue;
            const auto age = combo.elapsed[i];
            movie.tick = movie.timeline->playFromIndex(movie.name,0,age);
            movie.options.playbackTicks = age;
            if (movie.tick+1 == movie.frames) {
                ended |= bit;
                movie.visible = false;
            }
        }
        return ended;
    };
    services.advanceReady = [this](unsigned age) {
        auto &ready = impl_->tutorialLayers.at(6);
        ready.tick = ready.timeline->playFromIndex(ready.name,0,age);
        ready.options.playbackTicks = age;
        ready.visible = ready.tick+1 < ready.frames;
        ready.playing = ready.visible;
        return Post::ReadyFrame{ready.tick,ready.frames};
    };
    services.bindTutorialSession = [this](SessionOptions &options,TutorialController &controller) {
        auto &s = *impl_;
        if (!controller.movies || s.tutorialPresentation) throw Error("Invalid tutorial presentation");
        s.tutorialPresentation = std::make_unique<GamePresentation>(
            [this](const std::string &name) -> const AfpPackage & {
                return impl_->stagePackage(Impl::stagePackageId(name));
            },*controller.movies,controller.movieSettings);
        options.onNoteCreated = [this](int32_t id,const std::vector<SessionMovieBinding> &bindings) {
            impl_->tutorialPresentation->noteCreated(id,bindings);
        };
        options.onNoteReleased = [this](int32_t id) { impl_->tutorialPresentation->noteReleased(id); };
        options.onPresentationFrame = [this](const SessionSnapshot &snapshot) {
            auto &s = *impl_;
            s.tutorialPresentation->advance(snapshot);
            s.tutorialDraws = s.tutorialPresentation->noteFrame(snapshot,&s.tutorialSparks);
        };
    };
    services.tutorialTimeline = [this](uint32_t age,float alpha) {
        auto &s = *impl_;
        auto &movie = s.postLayers.at(0);
        auto &end = s.postLayers.at(2);
        // The pinned 60 Hz export is linear. 1013A9C0 may seek in either direction.
        movie.visible = true;
        movie.tick = std::min(age,movie.frames-1);
        movie.options.playbackTicks = movie.tick;
        Post::TimelineFrame result{movie.tick,s.tutorialAutoOff,{}};
        end.visible = false;
        const auto commands = movie.timeline->sampleExportedFrame(*movie.source,movie.name,movie.tick);
        for (const auto &part : commands) {
            if (part.instancePath != "tutorial/tutorial_end_bt") continue;
            const auto &m = part.matrix;
            result.endButton = {m.a,m.b,m.c,m.d,m.tx,m.ty,part.bounds};
            end.originX = int(m.tx);
            end.originY = int(m.ty);
            end.tick = end.timeline->playFromIndex(end.name,0,age);
            end.options.playbackTicks = age;
            end.visible = true;
            end.opacity = alpha*part.multiply[3];
            break;
        }
        return result;
    };
    services.tutorialMovieEnded = [this] {
        const auto &movie = impl_->postLayers.at(0);
        return movie.tick >= movie.frames-1;
    };
    services.stageHintFrame = [this](unsigned index,unsigned age,bool closing) {
        auto &layers = impl_->tutorialLayers;
        if (index >= 3) throw Error("Invalid stage prompt");
        auto &movie = layers.at(2+index);
        const auto first = closing ? movie.timeline->resolveMovieClipFrame(movie.name,"out",0) : 0u;
        movie.tick = movie.timeline->playFromIndex(movie.name,first,age);
        movie.options.playbackTicks = age;
        movie.visible = movie.tick+1 < movie.frames;
        movie.options.hiddenObjects.insert("skip_bt");
        auto &button = layers.at(5);
        button.visible = false;
        OriginalProcesses::StartArea area{};
        if (!movie.visible) return area;
        const auto parts = movie.timeline->sampleExportedFrame(*movie.source,movie.name,movie.tick);
        for (const auto &part : parts) {
            if (part.instancePath != movie.name+"/skip_bt" || !(part.multiply[3] > 0)) continue;
            const auto &m = part.matrix;
            button.placement = m;
            button.tick = button.timeline->playFromIndex(button.name,0,age);
            button.opacity = part.multiply[3];
            button.visible = true;
            area = {m.a,m.b,m.c,m.d,m.tx,m.ty,part.bounds};
            break;
        }
        return area;
    };
    services.drawStageScore = [this](const OriginalStageController &stage) {
        auto &s = *impl_;
        auto &digits = s.stageDigits;
        digits.clear();
        StageScoreGraphicOptions score;
        score.localColor = int(stage.movieSettings[0]);
        score.score = stage.battle.displayedScore;
        score.combo = {stage.players[0].combo,stage.players[1].combo};
        score.comboYellow = {stage.players[0].counts[4] == 0,stage.players[1].fullCombo};
        for (const auto &draw : drawStageScoreGraphics(score)) {
            const auto &uv = s.stagePackage(34).texture(draw.name).uvRect;
            PresentationSprite part;
            part.texture = draw.name;
            part.package = "gmparts";
            part.layer = draw.layer;
            part.blend = draw.afpBlend;
            part.alpha = draw.alpha;
            part.quad = originalSpriteQuad(float(uv[1]-uv[0]),float(uv[3]-uv[2]),float(draw.x),
                float(draw.y),draw.angle,draw.scale,draw.scale,draw.anchorX,draw.anchorY);
            digits.push_back(std::move(part));
        }
    };
    services.tutorialPromptsDone = [this] {
        for (unsigned i : {2,3,4}) {
            const auto &movie = impl_->tutorialLayers.at(i);
            if (movie.visible && movie.tick < movie.frames-1) return false;
        }
        return true;
    };
    services.stageFlash = [this](Post::StageFlash flash) {
        if (flash == Post::StageFlash::bigbang) impl_->bigbangAge = 0;
        else impl_->damageAges[flash == Post::StageFlash::rivalDamage] = 0;
    };
    services.updateStageEffect = [this](const Post::StageEffectFrame &frame) {
        auto &effect = impl_->stageEffects.at(frame.movie).at(frame.slot);
        effect.originX = frame.x;
        effect.originY = frame.y;
        effect.tick = effect.timeline->playFromIndex(effect.name,0,frame.elapsed);
        effect.options.playbackTicks = frame.elapsed;
        effect.visible = frame.movie < 5 || effect.tick+1 < effect.frames;
        return !effect.visible;
    };
    services.updateTutorialDisplay = [this](unsigned backgroundOpacity,unsigned elapsed,
                                             const Post::DangerFrame &warning) {
        for (auto &pool : impl_->stageEffects)
            for (auto &effect : pool) effect.visible = false;
        auto &layers = impl_->tutorialLayers;
        // The warning clips share the stage clock. Changing visibility
        // does not seek either layer to a new frame.
        for (unsigned index : {29u,30u}) {
            auto &movie = layers.at(index);
            movie.visible = warning.visible;
            movie.opacity = warning.opacity;
            if (!movie.visible) continue;
            movie.options.playbackTicks = elapsed;
            movie.tick = movie.timeline->playFromIndex(movie.name,0,elapsed);
        }
        // 1014BB40 runs after the ready label request in the same callback.
        auto &ready = layers.at(6);
        ready.visible = !impl_->tutorialPresentation;
        if (ready.visible) {
            ready.tick = ready.timeline->playFromIndex(ready.name,0,elapsed);
            ready.options.playbackTicks = elapsed;
        }
        // 100297F0 -> 1002A520 requests opcode 0xF09. libafp
        // 100235D0 passes the stored label index to 1002F040 unchanged.
        auto &burst = impl_->bigbangAge;
        for (unsigned index : {0u,1u,28u}) {
            auto &movie = layers.at(index);
            movie.options.playbackTicks = burst.value_or(elapsed);
            movie.tick = burst ? movie.timeline->resolveMovieClipFrame(movie.name,"on",*burst)
                               : movie.timeline->playFromIndex(movie.name,0,elapsed);
        }
        if (burst && ++*burst >= layers[28].frames) burst.reset();
        for (unsigned side = 0; side < 2; ++side) {
            auto &age = impl_->damageAges[side];
            auto &movie = layers.at(7+side);
            movie.visible = age.has_value();
            if (!age) continue;
            movie.options.playbackTicks = *age;
            movie.tick = movie.timeline->playFromIndex(movie.name,0,*age);
            if (++*age >= movie.frames) age.reset();
        }
        layers.at(5).visible = false;
        impl_->tutorialSubmitted = true;
        if (!impl_->tutorialLabels.empty()) impl_->tutorialLabels.back().captionAge = elapsed;
        impl_->tutorialLineAlpha = std::min(1.f,float(elapsed+1)*.02f);
        if (impl_->tutorialField.empty()) {
            auto add = [&](const SpriteDraw &draw,const AfpPackage &pkg,const std::string &name) {
                const auto &uv = pkg.texture(draw.name).uvRect;
                PresentationSprite part;
                part.texture = draw.name;
                part.package = name;
                part.layer = draw.layer;
                part.blend = draw.afpBlend;
                part.quad = originalSpriteQuad(float(uv[1]-uv[0]),float(uv[3]-uv[2]),
                    float(draw.x),float(draw.y),draw.angle,draw.scale,draw.scale,draw.anchorX,draw.anchorY);
                impl_->tutorialField.push_back(std::move(part));
            };
            for (const auto &line : impl_->tutorialLines) add(line,impl_->stagePackage(34),"gmparts");
            for (unsigned i = 0; i < 2; ++i) {
                add(impl_->tutorialPortraits[i],*impl_->smallCharacterPackage,"characard_s_00");
                const auto &r = impl_->tutorialClips[i];
                const auto x = float(r[0]), y = float(r[1]), x1 = x+r[2], y1 = y+r[3];
                impl_->tutorialField.back().clips.push_back({{{x,y1},{x1,y1},{x,y},{x1,y}}});
            }
        }
        if (backgroundOpacity) {
            for (unsigned i : {31u,32u}) {
                auto &layer = layers.at(i);
                layer.originX = 384;
                layer.originY = 680;
                layer.opacity = float(backgroundOpacity)/100.f;
            }
            layers[31].tick = layers[31].timeline->playFromIndex(layers[31].name,0,elapsed);
            layers[31].options.playbackTicks = elapsed;
            layers[31].playing = layers[31].visible = true;
        }
    };
    services.updateTutorialGauges = [this](const Post::GaugeFrame &frame) {
        auto &layers = impl_->tutorialLayers;
        if (layers.size() < 48) throw Error("Incomplete tutorial gauges");
        const auto base = layers.size()-15;
        unsigned attached = 0;
        auto attach = [&](size_t parent,size_t index,const std::string &path) {
            auto &owner = layers.at(parent);
            auto &layer = layers.at(index);
            layer.visible = false;
            if (!owner.visible) return;
            const auto &timeline = *owner.timeline;
            const auto symbol = timeline.exports.at(owner.name);
            for (const auto &tag : timeline.root->tags) {
                if (!tag.sprite || tag.id != symbol) continue;
                const auto &sprite = *tag.sprite;
                const auto range = sprite.frames.at(0);
                for (unsigned i = range.first; i < range.first+range.count; ++i) {
                    if (sprite.tags[i].kind != 0x7f) continue;
                    const auto place = timeline.placement(sprite.tags[i]);
                    if (place.instanceName != path) continue;
                    attached |= 1u << (index-base);
                    // 100741F0 replaces the named child. The registration
                    // point is in child coordinates, including on nested gauges.
                    auto matrix = place.matrix;
                    matrix.tx -= matrix.a*place.originX+matrix.c*place.originY;
                    matrix.ty -= matrix.b*place.originX+matrix.d*place.originY;
                    layer.placement = Impl::composePlacement(owner.placement,matrix);
                    layer.originX = owner.originX;
                    layer.originY = owner.originY;
                    layer.visible = true;
                    owner.options.hiddenObjects.insert(path);
                    return;
                }
            }
        };
        auto &hidden = layers[base].options.hiddenObjects;
        const char *digits[] = {"cl_gauge_ars","cl_gauge_ar_as_001","cl_gauge_ar_as_010","cl_gauge_ar_as_100"};
        for (unsigned i = 0; i < 4; ++i) {
            if (frame.rateVisible[i]) hidden.erase(digits[i]);
            else hidden.insert(digits[i]);
        }
        attach(0,base,"cl_gauge_you");
        attach(base,base+1,"cl_gauge");
        attach(base,base+2,"jr_gauge_tubu");
        attach(0,base+3,"jr_gauge_rival");
        auto &clear = layers[base+1];
        clear.tick = uint32_t(frame.clear)*(clear.frames-1)/1000;
        for (unsigned i = 0; i < 10; ++i) {
            attach(base+2+i/5,base+4+i,"jr_gauge_tubu_0"+std::to_string(i%5));
            auto &slot = layers[base+4+i];
            if (!slot.visible) continue;
            slot.opacity = .75f;
            // 10073E30 requests up to frame 106. libafp 100B22B0 limits
            // opcode 0xF08 to the last frame of the actual export.
            const auto target = uint32_t(std::clamp(frame.jr[i],0,100))*106/100;
            slot.tick = std::min(target,slot.frames-1);
        }
        return attached;
    };
    services.startTutorialReady = [this] {
        auto &ready = impl_->tutorialLayers.at(6);
        ready.tick = ready.timeline->resolveExportedLabelFrame(ready.name,"start",0);
        ready.options.playbackTicks = 0;
        ready.visible = ready.playing = true;
    };
    services.hideTutorialLongSprites = [this] {
        for (auto &sprite : impl_->tutorialLongSprites) sprite.draw.alpha = 0;
    };
    services.activateTutorialLayers = [this](unsigned chips,bool playSkip) {
        auto &s = *impl_;
        auto &layers = s.tutorialLayers;
        if (chips > 6 || layers.size() != 48+2*chips || s.tutorialLines.size() != 4+3*chips)
            throw Error("Incomplete tutorial display graph");
        auto seek = [](Impl::LogoLayer &layer,bool play) {
            layer.tick = 0;
            layer.options.playbackTicks = 0;
            layer.playing = play;
        };
        impl_->bigbangAge.reset();
        impl_->damageAges = {};
        seek(layers[28],true);
        layers[28].visible = true;
        for (unsigned i = 31; i < 33; ++i) {
            seek(layers[i],false);
            layers[i].visible = false;
        }
        for (unsigned i = 0; i < chips; ++i) {
            layers[33+2*i].opacity = 0;
            layers[34+2*i].visible = false;
            for (unsigned j = 0; j < 3; ++j) s.tutorialLines[4+3*i+j].alpha = 0;
        }
        seek(layers.back(),false);
        layers.back().visible = false;
        seek(layers[5],playSkip);
        for (auto &spark : s.tutorialSparks) spark.alpha = 0;
    };
    services.resetTutorialMovies = [this](unsigned first,unsigned count) {
        // 10066920 hides each movie and seeks its initial display list.
        auto &layers = impl_->tutorialLayers;
        if (first > layers.size() || count > layers.size()-first)
            throw Error("Invalid tutorial movie reset");
        for (unsigned i = first; i < first+count; ++i) {
            layers[i].visible = false;
            layers[i].tick = 0;
            layers[i].options.playbackTicks = 0;
        }
    };
    services.updateShutter = [this](uint32_t elapsed) {
        auto &movie = impl_->tutorialLayers.back();
        if (movie.name != "shutter" || !movie.timeline)
            throw Error("Missing stage shutter");
        movie.visible = movie.playing = true;
        movie.tick = movie.timeline->playFromIndex(movie.name,0,elapsed);
        movie.options.playbackTicks = elapsed;
        return movie.tick;
    };
    services.bindShutter = [this,appendTutorial] {
        const std::array<Post::TutorialLayer,1> row{{{34,"shutter",27,false}}};
        appendTutorial(impl_->tutorialLayers.size(),row,0);
    };
    services.bindTutorialMovies = [this](TutorialController &stage) {
        if (!stage.movies) throw Error("Missing tutorial pools");
        const auto &bank = residents();
        const auto &state = bank.state();
        if (stage.mode != 6) {
            // The three opening clips in package 53 reference textures
            // from mounted object, stage and effect atlases by name.
            auto &prompts = *impl_->postPackages.at(53);
            for (unsigned id : {33,34,35,36,0}) prompts.addTextureFallback(impl_->stagePackage(id));
        }
        decltype(stage.timelines) timelines{};
        for (unsigned i = 0; i < timelines.size(); ++i) {
            const auto d = OriginalAfpMoviePool::resolve(i,stage.movieSettings);
            const auto it = impl_->postPackages.find(d.package);
            const AfpPackage *package = nullptr;
            if (it != impl_->postPackages.end()) package = it->second.get();
            else {
                const auto row = std::find(state.rows.begin(),state.rows.end(),d.package);
                if (row == state.rows.end()) throw Error("Missing tutorial effect package");
                package = &bank.package(state.packageIds.at(size_t(row-state.rows.begin())));
            }
            timelines[i] = std::make_shared<AfpTimeline>(package->movieBytes(d.movieName),
                                                         package->bitStreamBytes(d.movieName));
            if (i >= impl_->stageEffects.size()) continue;
            Impl::LogoLayer effect;
            effect.source = package;
            effect.packageId = d.package;
            effect.timeline = timelines[i];
            effect.name = d.movieName;
            effect.level = d.layer;
            // 10164A10 centers each layer. 10148980 enables additive
            // blending for impacts. Grade movies retain their own blend.
            effect.centered = true;
            effect.afpBlend = i >= 5 ? 8 : 0;
            const auto symbol = effect.timeline->exports.at(effect.name);
            for (const auto &tag : effect.timeline->root->tags)
                if (tag.sprite && tag.id == symbol) effect.frames = uint32_t(tag.sprite->frames.size());
            if (!effect.frames) throw Error("Empty stage effect export");
            impl_->stageEffects[i].assign(d.capacity,effect);
        }

        stage.timelines = std::move(timelines);
    };
    auto unlockSet = [this](unsigned base) {
        const auto &package = *impl_->postPackages.at(13);
        const auto &descriptors = OriginalProcesses::PostCaution::unlockMovies;
        std::vector<Impl::LogoLayer> layers(descriptors.size());
        for (size_t i = 0; i < layers.size(); ++i) {
            auto &layer = layers[i];
            layer.name = descriptors[i].name;
            layer.level = base+(descriptors[i].level-18);
            layer.playing = descriptors[i].play;
            layer.source = &package;
            layer.packageId = 13;
            layer.timeline = std::make_unique<AfpTimeline>(package.movieBytes(layer.name),
                                                           package.bitStreamBytes(layer.name));
            const auto &t = *layer.timeline;
            const auto symbol = t.exports.at(layer.name);
            for (const auto &tag : t.root->tags)
                if (tag.sprite && tag.id == symbol) layer.frames = uint32_t(tag.sprite->frames.size());
            if (!layer.frames) throw Error("Empty unlock movie: " + layer.name);
        }
        return layers;
    };
    services.bindUnlocks = [this,unlockSet] { impl_->unlockLayers = unlockSet(18); };
    services.bindResultUnlocks = [this,unlockSet](unsigned slot) {
        impl_->resultUnlockLayers.at(slot) = unlockSet(26);
    };
    services.bindResultPlate = [this] {
        auto &s = *impl_;
        if (!s.afp || !s.info.reset || s.background.record) throw Error("Invalid result plate");
        try {
            s.unlockLayers.swap(s.resultUnlockLayers[0]);
            auto &hidden = s.postLayers.at(0).options.hiddenObjects;
            for (const char *marker : {"stamp","stamp_huki_you","stamp_huki_rival"}) hidden.insert(marker);
            auto handle = s.createUserLayer(s.background,8,120,3,32);
            s.info.afp = s.afp->stats();
            s.info.counters = s.memory->counters();
            return handle;
        } catch (...) {
            s.releaseBackground();
            throw;
        }
    };
    services.hideUnlock = [this] { impl_->hideUnlock(); };
    services.drawUnlockLabels = [this](std::vector<BootLabel> &out) {
        const auto &labels = impl_->unlockLabels;
        out.insert(out.end(),labels.begin(),labels.end());
    };
    services.updateUnlock = [this,&files,&tables,region=services.region](const Post::UnlockFrame &frame) {
        // 1012EF40 binds the selected export and its named children. The same
        // movie may be reused for the next record with different image owners.
        auto &s = *impl_;
        s.hideUnlock();
        Post::UnlockResult result{};
        const auto &row = frame.row;
        if (frame.movie != Post::unlockMovie(row) || row.group >= tables.itemCounts.size() ||
            row.id >= tables.itemCounts[row.group]) throw Error("Invalid unlock record");
        auto play = [&](unsigned slot,const char *label,unsigned age) -> Impl::LogoLayer & {
            auto &layer = s.unlockLayers.at(slot);
            layer.visible = true;
            layer.options = {};
            layer.opacity = 1;
            layer.originX = layer.originY = 0;
            layer.tick = layer.timeline->resolveMovieClipFrame(layer.name,label,age);
            // A seek to a named frame includes placements created before the label.
            layer.options.playbackTicks = std::max(age,layer.tick);
            return layer;
        };
        auto &main = play(frame.movie,frame.closing ? "out" : frame.change ? "change" : "",frame.age);
        result.ended = main.tick+1 == main.frames;
        auto image = [&](const Impl::LogoLayer &layer,const std::string &name,const std::string &key,
                         unsigned id=13) {
            const auto *source = id == 104 ? s.largeJacket.get() : id == 103 ? s.smallCharacterPackage.get() :
                                 &s.stagePackage(id);
            if (!source || key.empty()) throw Error("Missing unlock image: "+name);
            s.unlockImages.emplace(layer.name+"/"+name,Impl::UnlockImage{source,id,key});
        };
        auto digits = [](unsigned number) { return std::to_string(100+number).substr(1); };
        auto markers = [&](Impl::LogoLayer &layer) {
            const auto parts = layer.timeline->sampleExportedFrame(*layer.source,layer.name,layer.tick,layer.options);
            for (const auto &part : parts) {
                const auto name = part.instancePath.substr(part.instancePath.rfind('/')+1);
                const auto &m = part.matrix;
                const int x = int(m.tx), y = int(m.ty);
                const auto alpha = uint32_t(std::lround(255*std::clamp(part.multiply[3],0.f,1.f)))<<24;
                if (name == "item_set_bt") {
                    layer.options.hiddenObjects.insert(name);
                    if (!alpha) continue;
                    const bool equipped = frame.equippedAt != UINT32_MAX;
                    if (!equipped && !frame.closing) result.equip = {m.a,m.b,m.c,m.d,m.tx,m.ty,part.bounds};
                    auto &button = play(9,"normal",frame.age);
                    button.originX = x;
                    button.originY = y;
                    button.opacity = part.multiply[3];
                    if (equipped) play(10,frame.closing ? "out" : "",frame.closing ? frame.age :
                                       frame.age-frame.equippedAt);
                } else if (name == "music_name" || name == "art_name") {
                    layer.options.hiddenObjects.insert(name);
                    const auto &song = tables.unlockSongs.at(row.id);
                    if (alpha) s.unlockLabels.push_back({x,y,alpha|(frame.movie == 0 ? 0x593512u : 0xffffffu),
                        name == "music_name" ? song.name : song.artist,false,14});
                } else if (name == "card_name") {
                    layer.options.hiddenObjects.insert(name);
                    if (alpha) s.unlockLabels.push_back({x+int(part.bounds[1]/2),y,
                        alpha|(frame.movie == 1 ? 0x593512u : 0xffffffu),tables.unlockCharacters.at(row.id),true,10});
                } else if (name == "text" && frame.movie == 4) {
                    layer.options.hiddenObjects.insert(name);
                    if (!alpha) continue;
                    auto text = tables.unlockTitleFormats[region != 0];
                    const auto insertion = text.find("%s");
                    if (insertion != std::string::npos)
                        text.replace(insertion,2,tables.playerPanel.titles.at(row.id));
                    const auto newline = text.find('\n');
                    if (newline == std::string::npos) throw Error("Invalid unlock title format");
                    auto second = text.substr(newline+1);
                    if (region) second.insert(0,text.substr(0,16));
                    const int center = x+int(part.bounds[1]/2);
                    s.unlockLabels.push_back({center,y,alpha|0x593512u,text.substr(0,newline),true,8,true});
                    s.unlockLabels.push_back({center,y+24,alpha|0x593512u,second,true,8,true});
                } else if (name.rfind("reflesia_music_cover_",0) == 0 && frame.movie == 6) {
                    layer.options.hiddenObjects.insert(name);
                    const auto index = unsigned(name.back()-'0');
                    if (index < row.parameter || index > 8 || frame.revealedAt != UINT32_MAX) continue;
                    auto &cover = s.unlockLayers.at(11+index);
                    cover.visible = true;
                    cover.originX = x;
                    cover.originY = y;
                    cover.opacity = part.multiply[3];
                }
            }
        };
        switch (frame.movie) {
        case 0:
        case 6: {
            const bool covered = frame.movie == 6;
            const auto &song = tables.unlockSongs.at(row.id);
            const auto &key = song.jacket[!covered && row.parameter == 8 ? 3 : 0];
            s.loadLargeJacket(files,key);
            image(main,"mj",key,104);
            if (covered && frame.revealedAt == UINT32_MAX) {
                // 1012F85B starts the cover players independently of the
                // parent's placement list. 1012DAC0 polls player eight.
                for (unsigned i = row.parameter; i < 9; ++i) {
                    auto &cover = play(11+i,i == row.parameter ? "start" : "",frame.age);
                    cover.visible = false;
                    if (i == 8) result.coverEnded = cover.tick+1 == cover.frames;
                }
                break;
            }
            // 1012DAF5 sends "out" to the reveal one tick before 1012DBE0
            // closes the parent. Only the parent's end retires the panel.
            if (covered && frame.closing) {
                const auto &reveal = s.unlockLayers.at(8);
                const auto first = reveal.timeline->resolveMovieClipFrame(reveal.name,"out",0);
                if (frame.age+1 >= reveal.frames-first) break;
            }
            auto &songLayer = covered ? play(8,frame.closing ? "out" : "",frame.closing ? frame.age+1 :
                                              frame.age-frame.revealedAt) : main;
            if (covered) {
                image(songLayer,"mj",key,104);
                markers(songLayer);
            }
            const auto mask = covered ? row.extra : row.parameter;
            const std::string prefix = covered ? "reflesia_" : "";
            const char *suffix[] = {"b","m","h","wh"};
            std::string base = "all";
            unsigned slot = 0;
            for (int i = 3; i >= 0; --i) {
                if (mask == (1u<<i)) base = suffix[i];
                if (mask & (1u<<i)) image(songLayer,"open_dif_"+digits(slot++),prefix+"open_dif_"+suffix[i]);
            }
            for (; slot < 4; ++slot) songLayer.options.hiddenObjects.insert("open_dif_"+digits(slot));
            image(songLayer,"mj_base",prefix+"mj_base_"+base);
            break;
        }
        case 1:
        case 2:
            if (!s.smallCharacterPackage)
                s.smallCharacterPackage = s.readTitle(files,103,"characard_s_00.ifs");
            image(main,"characard_s","characard_s_"+std::to_string(1000+row.id).substr(1),103);
            image(main,frame.movie == 1 ? "card_element" : "reflesia_card_element",
                  "card_element_"+digits(tables.playerPanel.properties.at(row.id)));
            break;
        case 3: {
            constexpr unsigned types[] = {0,1,3,2,4};
            const auto type = digits(types[row.group-1]);
            image(main,"icon",tables.unlockIcons.at(row.group).at(row.id),9);
            image(main,"item_title","item_title_"+type);
            image(main,"item_info","item_info_"+type);
            break;
        }
        case 4:
            image(main,"item_title","item_title_05");
            break;
        case 5: {
            const bool stamp = row.group == 8;
            constexpr const char *prefixes[] = {"b_ic_head_","b_ic_top_","b_ic_under_","b_ic_arm_r_"};
            const auto icon = stamp ? tables.unlockIcons.at(8).at(row.id) : prefixes[row.group-9]+digits(row.id);
            image(main,"reflesia_icon",icon,stamp ? 10 : 62);
            image(main,"reflesia_title",stamp ? "reflesia_title_01" : "reflesia_title_00");
            image(main,"reflesia_info",stamp ? "reflesia_info_01" : "reflesia_info_00");
            break;
        }
        case 7:
            image(main,"return_as_01","return_as_"+digits(row.parameter%10));
            image(main,"return_as_10","return_as_"+digits(row.parameter/10));
            break;
        }
        markers(main);
        return result;
    };
    services.bindMode = [this](bool normal) {
        // 100B9E3B binds ten independent movie instances from three packages.
        struct Movie { unsigned row; const char *name; unsigned level; bool play; };
        const Movie movies[] = {
            {29,"mode",28,true},{29,normal ? "bt_normal" : "bt_shop",24,false},
            {29,"bt_new",24,false},{29,"bt_class",24,false},{0,"wait",18,true},
            {17,"mode_info_s",28,true},{17,"mode_info_s_icon",24,true},{17,"mode_info_s_icon",24,true},
            {17,"mode_info_s_icon",24,true},{17,"mode_info_s_icon",24,true}
        };
        const auto &bank = residents();
        const auto &state = bank.state();
        const auto first = std::find(state.rows.begin(),state.rows.end(),0u);
        if (first == state.rows.end()) throw Error("Missing mode common package");
        std::vector<Impl::LogoLayer> layers(std::size(movies));
        for (unsigned i = 0; i < layers.size(); ++i) {
            const auto &desc = movies[i];
            const auto &package = desc.row ? *impl_->postPackages.at(desc.row) :
                bank.package(state.packageIds.at(size_t(first-state.rows.begin())));
            auto &layer = layers[i];
            layer.name = desc.name;
            layer.level = desc.level;
            layer.playing = desc.play;
            layer.source = &package;
            layer.packageId = desc.row;
            layer.visible = i == 0 || i == 5;
            if (i >= 1 && i <= 3) layer.userParams[0] = 0x80000001u;
            layer.timeline = std::make_unique<AfpTimeline>(package.movieBytes(layer.name),
                                                           package.bitStreamBytes(layer.name));
            auto &t = *layer.timeline;
            const auto symbol = t.exports.at(layer.name);
            for (const auto &tag : t.root->tags)
                if (tag.sprite && tag.id == symbol) layer.frames = uint32_t(tag.sprite->frames.size());
            if (!layer.frames) throw Error("Empty mode export: " + layer.name);
        }
        impl_->modeLayers = std::move(layers);
    };
    services.bindModeOverlay = [this](const Post::ModeIcons &icons) {
        auto &s = *impl_;
        if (!s.afp || !s.info.reset || s.background.record || !s.characterPackage ||
            s.modeLayers.size() != 10 || icons.count > 4) throw Error("Invalid mode overlay owner");
        s.modeIcons = icons;
        for (unsigned i = 0; i < 4; ++i) {
            auto &icon = s.modeLayers[6+i];
            if (icons.seen[i]) icon.options.hiddenObjects.insert("new_mark");
            if (i < icons.count && icons.labels[i].empty()) icon.options.hiddenObjects.insert("mode_info_s");
            if (i < icons.count && !icons.labels[i].empty())
                (void)s.stagePackage(15).texture(icons.labels[i]);
        }
        try {
            s.info.modeLayer = s.createUserLayer(s.background,8,120,3,22);
            s.info.afp = s.afp->stats();
            s.info.counters = s.memory->counters();
            return s.info.modeLayer;
        } catch (...) {
            s.releaseBackground();
            throw;
        }
    };
    services.hideModeInfo = [this] {
        for (auto &layer : impl_->postLayers) layer.visible = false;
        impl_->modeInfoPicture.clear();
    };
    services.updateModeInfo = [this,&tables](const Post::ModeInfoFrame &frame) {
        auto &s = *impl_;
        using Phase = Post::ModeInfoFrame::Phase;
        Post::ModeInfoResult result{};
        if (frame.slot >= s.modeIcons.count || frame.id >= tables.modeInfoNames.size() ||
            s.postLayers.size() != 6) throw Error("Invalid information page");
        for (auto &layer : s.postLayers) layer.visible = false;
        auto &page = s.postLayers[0];
        const auto &timeline = *page.timeline;
        const bool change = frame.phase == Phase::changing;
        const bool closing = frame.phase == Phase::closing;
        const char *label = change ? "start" : closing ? "out" : "";
        page.tick = timeline.resolveMovieClipFrame(page.name,label,frame.age);
        page.options = {};
        page.options.playbackTicks = std::max(page.tick,frame.age);
        page.visible = true;
        result.changed = change && page.tick >= timeline.resolveMovieClipFrame(page.name,"change",0);
        result.ended = closing && page.tick+1 == page.frames;
        if ((frame.phase == Phase::opening && !frame.age) || result.changed) {
            s.modeInfoPicture = tables.modeInfoNames[frame.id];
            (void)s.stagePackage(16).texture(s.modeInfoPicture);
            s.modeIcons.seen[frame.slot] = true;
            s.modeLayers.at(6+frame.slot).options.hiddenObjects.insert("new_mark");
        }
        const auto parts = timeline.sampleExportedFrame(*page.source,page.name,page.tick,page.options);
        for (const auto &part : parts) {
            const auto &m = part.matrix;
            auto attach = [&](unsigned slot,int dx) {
                auto &button = s.postLayers[slot];
                button.originX = int(m.tx)+dx;
                button.originY = int(m.ty);
                button.visible = part.multiply[3] > 0;
                button.opacity = part.multiply[3];
                button.tick = button.timeline->resolveMovieClipFrame(button.name,"normal",frame.age);
                button.options = {};
                if (slot != 5) {
                    if (s.modeIcons.seen[slot-1]) button.options.hiddenObjects.insert("new_mark");
                    if (s.modeIcons.labels[slot-1].empty()) button.options.hiddenObjects.insert("mode_info_s");
                }
                if (button.visible)
                    result.controls[slot == 5 ? 0 : slot] = {m.a,m.b,m.c,m.d,m.tx+dx,m.ty,part.bounds};
            };
            if (part.instancePath == "mode_info/bt_close") attach(5,0);
            if (part.instancePath == "mode_info/mode_info_s_icon")
                for (unsigned i = 0; i < s.modeIcons.count; ++i)
                    attach(i+1,(2*int(i)+1-int(s.modeIcons.count))*89);
        }
        page.options.hiddenObjects.insert("bt_close");
        page.options.hiddenObjects.insert("mode_info_s_icon");
        return result;
    };
    services.modeArea = [this](unsigned slot) { return impl_->modeAreas.at(slot); };
    services.updateMode = [this](unsigned age) {
        auto &s = *impl_;
        if (!s.info.modeLayer) throw Error("Mode overlay was not initialized");
        for (unsigned i : {0u,5u}) {
            auto &panel = s.modeLayers[i];
            panel.options.playbackTicks = age;
            panel.tick = panel.timeline->playFromIndex(panel.name,0,age);
        }
        s.modeSubmitted = true;
    };
    services.openingArea = [this](unsigned i) { return impl_->openingAreas.at(i); };
    services.highlight = [this](unsigned i) {
        if (i >= 3) throw Error("Invalid character highlight");
        impl_->openingHighlight = i;
    };
    services.openingSelect = [this] {
        impl_->openingLabel = "characard_select";
        impl_->postLayers.at(0).tick = 0;
    };
    services.release = [this](unsigned id) {
        if (id == 25) impl_->releaseMemoryLayers();
        if (id == 27 || id == 23 || id == 25 || id == 26 || id == 37) impl_->releaseBackground();
        impl_->releasePost();
    };
}
void OriginalBm2d::bindSceneOverlays(OriginalProcesses::SceneOverlays &owner,
        const OriginalGameTables &tables,OriginalGameData &data,OriginalSystemSound &audio,
        AvsNativeFilesystem &files) {
    if (!owner.menu || !owner.background) throw Error("Missing process 71 owners");
    auto &m = *owner.menu;
    auto &bg = *owner.background;
    auto loadBackground = [this,&tables,&files](unsigned package) {
        auto &s = *impl_;
        auto &graph = *s.menuGraphics;
        const auto &entry = tables.residents.at(package);
        if (package < 3 || package > 5 || entry.storage != 2 || entry.group != 3 || entry.regional)
            throw Error("Invalid menu background package");
        auto archive = s.readTitle(files,package,entry.name);
        if (!archive) throw Error("Missing menu background");
        graph.background = s.makeMusicLayer({package,"bg",93,true,false},archive.get());
        graph.archive = std::move(archive);
        graph.backgroundAge = 0;
    };
    auto apply = [this,&m,&tables,&data](unsigned index) {
        auto &graph = *impl_->menuGraphics;
        // 10167970 restores the row-2 fallback for an out-of-range request.
        if (index > 24) index = 2;
        graph.age = m.ticks = 0;
        graph.leaving = !index && m.callback == 0x101678f0 && graph.row;
        if (!graph.leaving) graph.row = index;
        m.current = m.requested = index;
        m.ready = true;
        if (!graph.leaving) m.callback = 0x101676b0;
        if (!index) {
            m.timerEnabled = m.timerPending = false;
            return;
        }
        const auto &row = tables.menuRows.at(index);
        const auto &title = tables.menuTitles.at(row.title);
        if (title.empty()) throw Error("Missing menu title key");
        graph.round = data.menuRound();
        auto &bar = graph.bar;
        for (auto &movie : bar) {
            movie.tick = 0;
            movie.visible = true;
            movie.level = row.level+1;
            movie.options = {};
        }
        bar[1].level = row.level;
        auto &upper = bar[2].options;
        upper.textureOverrides["menu_title"] = title;
        if (row.round) upper.textureOverrides["menu_round"] = tables.menuRounds.at(graph.round);
        else {
            upper.hiddenObjects.insert("menu_round");
            upper.hiddenObjects.insert("menu_round_line");
        }
        const auto cabinet = data.block(data.owner(OriginalGameData::Kind::cabinet));
        const bool event = word(cabinet.bytes+4) == 1;
        m.configureTimer(row.seconds,row.warning != 0,event);
    };
    owner.start = [this,&m,&bg,loadBackground,apply] {
        auto &s = *impl_;
        if (s.menuGraphics) throw Error("Duplicate process 71");
        s.menuGraphics = std::make_unique<Impl::MenuGraphics>();
        auto &bar = s.menuGraphics->bar;
        // 10167EC0 uses one resident package and three CULComposition links.
        bar[0] = s.makeMusicLayer({6,"menu",91,true,false});
        bar[1] = s.makeMusicLayer({6,"timer",90,false,false});
        bar[2] = s.makeMusicLayer({6,"menu_up",91,false,false});
        bar[3] = s.makeMusicLayer({6,"menu_under",91,false,false});
        bar[2].userParams[0] = 0x80000001u;
        m = {};
        m.managed = m.ready = true;
        m.callback = 0x101676b0;
        m.apply = apply;
        bg = {};
        bg.package = 3;
        bg.load = loadBackground;
        bg.release = [this] {
            impl_->menuGraphics->background = {};
            impl_->menuGraphics->archive.reset();
        };
        bg.enable = [this,&bg](bool enable) {
            auto &graph = *impl_->menuGraphics;
            bg.enabled = enable;
            graph.background.visible = enable && bg.mode < 5;
            graph.backgroundAge = 0;
        };
        bg.initialize = [&bg](unsigned mode,bool enabled,unsigned level) {
            bg.mode = mode;
            bg.level = level;
            bg.enable(enabled);
        };
        loadBackground(3);
        bg.initialize(5,true,93);
    };
    owner.advance = [this,&m,&bg,&audio,apply] {
        auto &g = *impl_->menuGraphics;
        auto &bar = g.bar;
        if (!m.ready && m.callback == 0x10167d80 && !g.leaving) {
            g.age = 0;
            g.leaving = true;
        }
        if (g.leaving && g.age && bar[0].tick+1 == bar[0].frames) {
            g.leaving = false;
            apply(m.requested);
        }
        if (g.row) {
            auto &root = bar[0];
            root.tick = root.timeline->resolveMovieClipFrame(root.name,g.leaving ? "out" : "",g.age);
            root.options.playbackTicks = g.age;
            for (unsigned index : {1,2,3}) {
                auto &layer = bar[index];
                layer.tick = layer.timeline->playFromIndex(layer.name,0,g.age);
                layer.options.playbackTicks = g.age;
            }
            if (!g.leaving && m.advanceTimer()) audio.play(0x5d90);
            const auto value = m.displayedSeconds();
            auto &digits = bar[1].options.textureOverrides;
            digits["timer_01"] = "timer_as_0"+std::to_string(value%10);
            digits["timer_10"] = "timer_as_0"+std::to_string(value/10);
            ++g.age;
            ++m.ticks;
        }
        if (g.background.visible) {
            auto &layer = g.background;
            layer.tick = layer.timeline->resolveMovieClipFrame(layer.name,bg.mode==1 ? "change" : "",g.backgroundAge);
            layer.options.playbackTicks = g.backgroundAge++;
        }
    };
    owner.submit = [this] { impl_->menuGraphics->submitted = true; };
    owner.release = [this,&m,&bg] {
        // 10166400 drops both persistent owners. Do not retain a callback
        // into a retired movie table or a countdown from the previous run.
        impl_->releaseMenu();
        m = {};
        bg = {};
    };
}

void OriginalBm2d::appendMenuBackground(BootFrame &frame) {
    auto &s = *impl_;
    if (!s.menuGraphics || !s.menuGraphics->submitted || !s.menuGraphics->background.visible) return;
    auto &layer = s.menuGraphics->background;
    // 10167300 submits the backing rectangle below the group-3 movie.
    BootFrame back;
    const auto white = s.movieTexture("",false,layer.packageId,layer.source);
    auto corner = [](float x,float y) {
        return FontVertex{x-.5f,y-.5f,0,1,0xffffffffu,0.5f,0.5f};
    };
    back.sprites.push_back({white,{corner(0,0),corner(768,0),corner(0,1360),
                                   corner(768,0),corner(0,1360),corner(768,1360)}});
    s.appendMovie(back,layer,false);
    if (frame.glyphBeforeSprite != SIZE_MAX) frame.glyphBeforeSprite += back.sprites.size();
    frame.sprites.insert(frame.sprites.begin(),back.sprites.begin(),back.sprites.end());
    frame.clearOnly = false;
}

void OriginalBm2d::appendMenuBar(BootFrame &frame) {
    auto &s = *impl_;
    if (!s.menuGraphics || !s.menuGraphics->submitted) return;
    auto &g = *s.menuGraphics;
    g.submitted = false;
    if (!g.row) return;
    auto &bar = g.bar;
    // Re-evaluate the parent marker each frame. The out sequence removes
    // it, which suppresses the child even when its playhead is still live.
    auto attach = [&](unsigned parent,unsigned child,const std::string &marker) {
        auto &root = bar[parent];
        auto &item = bar[child];
        item.visible = false;
        if (!root.visible) return;
        const auto parts = root.timeline->sampleExportedFrame(*root.source,root.name,root.tick);
        for (const auto &part : parts) {
            if (part.instancePath != root.name+"/"+marker) continue;
            item.placement = Impl::composePlacement(root.placement,part.matrix);
            item.opacity = root.opacity*part.multiply[3];
            item.visible = true;
            root.options.hiddenObjects.insert(marker);
            break;
        }
    };
    attach(0,2,"menu_up");
    attach(0,3,"menu_under");
    attach(2,1,"timer");
    for (unsigned i : {0,3,2,1}) s.appendMovie(frame,bar[i],false);
}
void OriginalBm2d::appendMode(BootFrame &frame) {
    auto &s = *impl_;
    if (!s.modeSubmitted) return;
    s.modeSubmitted = false;
    auto &layers = s.modeLayers;
    s.modeAreas = {};
    for (unsigned slot : {1u,2u,3u,6u,7u,8u,9u}) layers[slot].visible = false;
    for (unsigned index : {0u,5u}) {
        auto &parent = layers.at(index);
        const auto parts = parent.timeline->sampleExportedFrame(*parent.source,parent.name,parent.tick);
        for (const auto &part : parts) {
            const auto name = part.instancePath.substr(part.instancePath.rfind('/')+1);
            auto attach = [&](unsigned slot,int offset) {
                auto &button = layers.at(slot);
                button.originX = int(part.matrix.tx);
                button.originY = int(part.matrix.ty)+offset;
                button.visible = part.multiply[3] > 0;
                button.opacity = part.multiply[3];
                if (button.visible) {
                    const auto &m = part.matrix;
                    s.modeAreas.at(slot <= 3 ? slot-1 : slot-3) =
                        {m.a,m.b,m.c,m.d,m.tx,m.ty+offset,part.bounds};
                }
                button.tick = button.timeline->playFromIndex(button.name,0,parent.tick);
                button.options.playbackTicks = parent.options.playbackTicks;
            };
            if (index == 0 && name == "bt_normal") attach(1,0);
            if (index == 0 && s.modeIcons.extraButtons && name == "bt_new") attach(2,0);
            if (index == 0 && s.modeIcons.extraButtons && name == "bt_class") attach(3,0);
            if (index == 5 && name == "mode_info_s_icon")
                for (unsigned i = 0; i < s.modeIcons.count; ++i) attach(6+i,60*int(i));
        }
    }
    for (const char *name : {"bt_normal","bt_new","bt_class"}) layers[0].options.hiddenObjects.insert(name);
    layers[5].options.hiddenObjects.insert("mode_info_s_icon");
    for (unsigned index : {0u,5u,1u,2u,3u,6u,7u,8u,9u,4u}) s.appendMovie(frame,layers[index],false);
    for (const auto &layer : s.postLayers) s.appendMovie(frame,layer,false);
    for (unsigned level : {21u,20u,19u,18u})
        for (const auto &layer : s.unlockLayers)
            if (layer.visible && layer.level == level) s.appendMovie(frame,layer,false);
}
// Process 72 owns the movie instances. Only the current submission is
// borrowed by the compositor, independently of the underlying scene.
struct OriginalBm2d::Impl::ScreenFade final : OriginalProcesses::FadeLayer {
    Impl &bm;
    std::shared_ptr<FadeTextures> textures;
    std::unique_ptr<AfpPackage> packageData;
    std::vector<std::shared_ptr<LogoLayer>> movies;
    bool bound = false;
    ScreenFade(Impl &owner,std::unique_ptr<AfpPackage> source)
        : bm(owner), textures(std::make_shared<FadeTextures>(*owner.device)), packageData(std::move(source)) {
        if (!bm.fadeTextures.expired()) throw Error("Duplicate switch layer");
        bm.fadeTextures = textures;
    }
    void bindMovie(unsigned slot,unsigned package,std::string_view name,int32_t priority) override {
        if (bound || slot != movies.size() || slot >= 11 || package != 2 || name != "switch_00")
            throw Error("Invalid switch movie descriptor");
        // All eleven slots reference the same immutable group-4 timeline.
        auto movie = std::make_shared<LogoLayer>(movies.empty() ?
            bm.makeMusicLayer({2,"switch_00",0,false,false},packageData.get()) : *movies.front());
        movie->userParams[0] = uint32_t(priority);
        movies.push_back(std::move(movie));
    }
    void createLayer(unsigned layer,unsigned option) override {
        if (layer != 10 || option != 3 || movies.size() != 11) throw Error("Invalid switch layer");
        bound = true;
    }
    bool ready() const override { return bound; }
    void play(unsigned slot,float time) override {
        if (time != 0.f) throw Error("Unsupported switch seek");
        movies.at(slot)->playing = false;
    }
    void attribute(unsigned slot,unsigned key,bool value) override {
        if (key != 1) throw Error("Unsupported switch attribute");
        movies.at(slot)->visible = value;
    }
    bool cover(unsigned slot,unsigned age) override {
        auto &movie = *movies.at(slot);
        const auto &timeline = *movie.timeline;
        if (!age) movie.playing = movie.visible = true;
        if (movie.playing) {
            movie.tick = timeline.playFromIndex(movie.name,0,age);
            movie.options.playbackTicks = age;
            if (movie.tick >= timeline.resolveExportedLabelFrame(movie.name,"stop",0))
                play(slot,0.f);
        }
        return movie.tick >= timeline.resolveExportedLabelFrame(movie.name,"cover",0);
    }
    unsigned revealStart = 0;
    bool reveal(unsigned slot,unsigned age) override {
        auto &movie = *movies.at(slot);
        const auto &t = *movie.timeline;
        if (!age) {
            const auto cover = t.resolveExportedLabelFrame(movie.name,"cover",0);
            const auto stop = t.resolveExportedLabelFrame(movie.name,"stop",0);
            revealStart = movie.tick >= cover && movie.tick <= stop ? movie.tick : cover;
            movie.playing = movie.visible = true;
        }
        movie.tick = t.playFromIndex(movie.name,revealStart,age);
        movie.options.playbackTicks = age;
        if (movie.tick+1 < movie.frames) return false;
        movie.visible = movie.playing = false;
        return true;
    }
    void shade(unsigned mode,float alpha) override {
        if (alpha <= 0) return;
        const uint32_t rgb = mode < 2 ? 0u : mode < 4 ? 0xffffffu : 0xf6eb00u;
        bm.fadeColor = (uint32_t(std::clamp(alpha,0.f,1.f)*255.f)<<24)|rgb;
        bm.fadeSubmission = movies.front();
    }
    void begin() override { bm.fadeSubmission.reset(); bm.fadeColor = 0; }
    void end() override {
        for (const auto &movie : movies)
            if (movie->visible) bm.fadeSubmission = movie;
    }
};
std::unique_ptr<OriginalProcesses::FadeLayer> OriginalBm2d::createFade(
        const OriginalGameTables &tables,AvsNativeFilesystem &files) {
    const auto &entry = tables.residents.at(2);
    if (!impl_->residents || entry.group != 4 || entry.storage != 2 || entry.regional)
        throw Error("Invalid group-4 switch package");
    auto package = impl_->readTitle(files,2,entry.name);
    if (!package) throw Error("Cannot mount group-4 switch package");
    return std::make_unique<Impl::ScreenFade>(*impl_,std::move(package));
}
void OriginalBm2d::appendFade(BootFrame &frame) {
    auto &s = *impl_;
    const auto movie = s.fadeSubmission.lock();
    if (!movie) return;
    if (frame.glyphBeforeSprite == SIZE_MAX) frame.glyphBeforeSprite = frame.sprites.size();
    if (s.fadeColor) {
        // 10077100/10077180/10077080 use a full-screen solid primitive.
        const auto sheet = s.movieTexture("",false,2,movie->source);
        auto v = [&](float x,float y) {
            return FontVertex{x-.5f,y-.5f,0,1,s.fadeColor,.5f,.5f};
        };
        frame.sprites.push_back({sheet,{v(0,0),v(768,0),v(0,1360),v(768,0),v(0,1360),v(768,1360)}});
        frame.clearOnly = false;
        s.fadeColor = 0;
    } else s.appendMovie(frame,*movie,false);
    s.fadeSubmission.reset();
}
void OriginalBm2d::appendGuestEnd(BootFrame &frame) {
    auto &s = *impl_;
    if (!s.guestEndSubmitted) return;
    s.guestEndSubmitted = false;
    for (unsigned slot : {0,2}) s.appendMovie(frame,s.postLayers.at(slot),false);
    if (s.gameOverSubmitted) {
        frame.glyphBeforeSprite = frame.sprites.size();
        s.appendMovie(frame,s.postLayers.at(9),false);
        s.gameOverSubmitted = false;
    }
}
void OriginalBm2d::appendResult(BootFrame &frame) {
    auto &s = *impl_;
    for (const auto slot : s.resultActive) {
        if (frame.glyphBeforeSprite == SIZE_MAX && (slot == s.resultOutcome || slot == 17))
            frame.glyphBeforeSprite = frame.sprites.size();
        s.appendMovie(frame,s.postLayers.at(slot),false);
    }
    if (!s.resultActive.empty())
        for (unsigned level : {29u,28u,27u,26u})
            for (const auto &layer : s.unlockLayers)
                if (layer.visible && layer.level == level) s.appendMovie(frame,layer,false);
    s.resultActive.clear();
}
void OriginalBm2d::appendVersus(BootFrame &frame) {
    auto &s = *impl_;
    if (!s.versusSubmitted) return;
    s.versusSubmitted = false;
    for (const auto slot : s.versusActive)
        s.appendMovie(frame,s.postLayers.at(slot),false);
}
void OriginalBm2d::appendMusic(BootFrame &frame) {
    auto &s = *impl_;
    if (!s.musicSubmitted) return;
    s.musicSubmitted = false;
    bool shadows = false;
    for (unsigned i : s.musicActive) {
        const auto &layer = s.postLayers.at(i);
        // 1011EC40 gives the shadow a separate priority of 61 between
        // card_select (62) and card_base (60). Drawing it on the card at
        // level 59 darkens the entire body and caption backgrounds.
        if (!shadows && layer.level < 61) {
            for (const auto slot : s.musicActive) {
                const auto &card = s.postLayers[slot];
                if (card.name == "card") s.appendMovie(frame,card,false,0,true);
            }
            shadows = true;
        }
        s.appendMovie(frame,layer,false);
        const auto first = OriginalProcesses::PostCaution::musicInfoFirst+4;
        if (i >= first && i < first+4) s.appendMovie(frame,s.musicDifficultyEffects[i-first],false);
    }
}
void OriginalBm2d::appendTutorial(BootFrame &frame) {
    auto &s = *impl_;
    if (!s.tutorialSubmitted) return;
    s.tutorialSubmitted = false;
    std::vector<Impl::LogoLayer *> active;
    for (auto &layer : s.tutorialLayers)
        if (layer.visible && layer.opacity > 0) active.push_back(&layer);
    for (auto &pool : s.stageEffects)
        for (auto &effect : pool)
            if (effect.visible) active.push_back(&effect);
    for (auto &movie : s.postLayers)
        if (movie.visible) active.push_back(&movie);
    std::stable_sort(active.begin(),active.end(),[](const auto *a,const auto *b) {
        return a->level > b->level;
    });
    auto sprites = s.tutorialDraws.sprites;
    sprites.insert(sprites.end(),s.stageDigits.begin(),s.stageDigits.end());
    for (const auto &field : s.tutorialField) {
        sprites.push_back(field);
        if (field.package == "gmparts") {
            auto &item = sprites.back();
            item.alpha = s.tutorialLineAlpha;
            if (item.texture.find("_mark_") != std::string::npos) item.alpha *= .5f;
        }
    }
    std::stable_sort(sprites.begin(),sprites.end(),[](const auto &a,const auto &b) {
        return a.layer > b.layer;
    });
    auto next = sprites.begin();
    auto emit = [&](int level) {
        while (next != sprites.end() && next->layer > level)
            s.appendStageSprite(frame,*next++);
    };
    for (auto *layer : active) {
        emit(int(layer->level));
        s.appendMovie(frame,*layer,false);
    }
    emit(-1);
}

void OriginalBm2d::appendOpening(BootFrame &frame) {
    auto &s = *impl_;
    if (s.postLayers.empty() || s.postLayers.front().source || !s.postLayers.front().visible) return;
    auto &layer = s.postLayers.front();
    s.appendMovie(frame,layer,false,69);
    for (auto &entry : s.postLayers) ++entry.tick;
}

void OriginalBm2d::bindCautionGraphics(OriginalProcesses::Caution &c,const OriginalGameTables &tables,
                                       AvsNativeFilesystem &files) {
    c.load = [this,&tables,&files](unsigned row) {
        if ((row != 27 && row != 28) || row >= tables.residents.size()) return false;
        const auto &entry = tables.residents[row];
        if (entry.regional || entry.group != 9 || entry.storage != 2) return false;
        auto &s = *impl_;
        if (row == 27) {
            if (s.cautionPackage) return false;
            s.cautionPackage = s.readTitle(files,row,entry.name);
            return bool(s.cautionPackage);
        }
        if (!s.cautionPackage || s.cautionRegion) return false;
        s.cautionRegion = s.readTitle(files,row,entry.name);
        if (!s.cautionRegion) return false;
        s.cautionPackage->addTextureFallback(*s.cautionRegion);
        return true;
    };
    c.bind = [this] {
        auto &s = *impl_;
        if (!s.cautionPackage || !s.cautionRegion) throw Error("Incomplete caution packages");
        auto &layer = s.caution;
        layer.name = "caution";
        layer.level = 17;
        auto &package = *s.cautionPackage;
        layer.timeline = std::make_unique<AfpTimeline>(package.movieBytes(layer.name),
                                                       package.bitStreamBytes(layer.name));
        const auto &t = *layer.timeline;
        const auto symbol = t.exports.at(layer.name);
        for (const auto &tag : t.root->tags)
            if (tag.sprite && tag.id == symbol) layer.frames = uint32_t(tag.sprite->frames.size());
        if (layer.frames <= 13) throw Error("Caution cue outside export");
    };
    c.cue = [this](unsigned frame) {
        auto &layer = impl_->caution;
        if (!layer.timeline || frame != 13) throw Error("Invalid caution movie cue");
        layer.tick = 0;
        layer.visible = layer.playing = true;
    };
    c.release = [this] { impl_->releaseCaution(); };
}
void OriginalBm2d::appendCaution(BootFrame &frame) {
    auto &s = *impl_;
    if (!s.caution.visible) return;
    s.appendMovie(frame,s.caution,false,27);
    ++s.caution.tick;
}
void OriginalBm2d::bindTitleGraphics(OriginalProcesses::Title &title, const OriginalGameTables &tables,
                                     AvsNativeFilesystem &files, uint32_t language) {
    title.prompt = [this](OriginalProcesses::Title::Prompt value) {
        if (value.layer && (value.layer < 2 || value.layer > 4 || value.cost > 99))
            throw Error("Invalid title prompt");
        impl_->prompt = value;
        impl_->titleLayers[1].playing = value.layer == 2;
    };
    title.applyIndicators = [this](OriginalProcesses::Title::Indicators value) {
        auto &options = impl_->titleLayers[0].options;
        auto set = [&](const std::string &key,const std::string &texture) {
            if (texture.empty()) {
                options.hiddenObjects.insert(key);
                options.textureOverrides.erase(key);
            } else {
                options.hiddenObjects.erase(key);
                options.textureOverrides[key] = texture;
            }
        };
        unsigned slot = 0;
        if (value.phone) {
            set("icon_00","icon_phone");
            ++slot;
            if (value.payment == 0) {
                set("icon_01","icon_paseli");
                ++slot;
            }
        }
        if (value.free) set("icon_0"+std::to_string(slot++),"icon_free");
        for (; slot < 3; ++slot) set("icon_0"+std::to_string(slot),"");
        set("paseli",value.payment == 0 ? "paseli_ok" : value.payment == 1 ? "paseli_ng" : "");
        if (value.epass) options.hiddenObjects.erase("epass_info");
        else options.hiddenObjects.insert("epass_info");
    };
    title.startArea = [this] { return impl_->startArea; };
    title.updateObjects = [this] {
        auto &s = *impl_;
        if (!s.prompt || !s.prompt->layer) {
            s.startArea = {};
            return;
        }
        auto &main = s.titleLayers[0];
        if (s.prompt->layer == 2) {
            const auto loop = main.timeline->resolveExportedLabelFrame(main.name,"loop",0);
            if (main.tick < loop) main.tick = loop;
        } else s.startArea = {};
    };
    title.drawObjects = [this] { impl_->titleSubmitted = true; };
    title.play = [this] {
        auto &layer = impl_->titleLayers[0];
        layer.tick = 0;
        layer.playing = layer.visible = true;
    };
    auto label = [this](const char *name) {
        auto &layer = impl_->titleLayers[0];
        if (!layer.timeline) throw Error("Title timeline unavailable");
        return layer.timeline->resolveExportedLabelFrame(layer.name,name,0);
    };
    title.atBgm = [this,label] { return impl_->titleLayers[0].tick >= label("bgm"); };
    title.atSkip = [this,label] { return impl_->titleLayers[0].tick >= label("skip"); };
    title.skip = [this,label] { impl_->titleLayers[0].tick = label("skip"); };
    title.release = [this] { impl_->releaseTitle(); };
    title.load = [this,&tables,&files,language](unsigned row) {
        auto &s = *impl_;
        if ((row != 49 && row != 50) || row >= tables.residents.size()) return false;
        const auto &r = tables.residents[row];
        if (r.group != 9 || r.storage != 2 || r.regional != unsigned(row == 50)) return false;
        if (row == 49) {
            // The AVS worker must not reset live frame-thread layers or textures.
            if (s.titlePackage || s.titleRegion) return false;
            s.titlePackage = s.readTitle(files,row,r.name);
            return bool(s.titlePackage);
        }
        if (!s.titlePackage || s.titleRegion || language >= 5) return false;
        const auto marker = r.name.find("%s");
        if (marker == std::string::npos) return false;
        // 103765CC selects ka only at index 2. 100A2840 retries index zero.
        auto read = [&](const char *suffix) {
            auto name = r.name;
            name.replace(marker,2,suffix);
            return s.readTitle(files,row,name);
        };
        s.titleRegion = read(language == 2 ? "ka" : "ja");
        if (!s.titleRegion) s.titleRegion = read("ja");
        if (!s.titleRegion) return false;
        s.titlePackage->addTextureFallback(*s.titleRegion);
        return true;
    };
    title.bind = [this](unsigned i, std::string_view name, unsigned level, bool play) {
        auto &s = *impl_;
        if (!s.titlePackage || !s.titleRegion || level != (i == 0 ? 21u : i == 1 ? 19u : 18u))
            throw Error("Invalid title movie binding");
        auto &layer = s.titleLayers.at(i);
        layer = {};
        layer.name = name;
        auto &p = *s.titlePackage;
        layer.timeline = std::make_unique<AfpTimeline>(p.movieBytes(layer.name),p.bitStreamBytes(layer.name));
        layer.playing = play;
        const auto &t = *layer.timeline;
        const auto symbol = t.exports.at(layer.name);
        for (const auto &tag : t.root->tags)
            if (tag.sprite && tag.id == symbol) layer.frames = uint32_t(tag.sprite->frames.size());
        if (!layer.frames) throw Error("Empty title export");
        // Resolve cross-package texture dependencies before publishing the layer.
        const auto first = t.sampleExportedFrame(p, layer.name, 0);
        for (const auto &part : first)
            if (!part.solidColor) (void)p.texture(part.texture);
    };
}

void OriginalBm2d::bindLogoGraphics(OriginalProcesses::Logo &logo, const OriginalGameTables &tables,
                                    AvsNativeFilesystem &files) {
    logo.load = [this,&tables,&files](unsigned row) {
        if (row != 48 || row >= tables.residents.size()) return false;
        const auto &file = tables.residents[row];
        if (file.group != 9 || file.storage != 2 || file.regional) return false;
        auto &s = *impl_;
        s.releaseLogo();
        const auto path = "/data/graphics_rb6/" + file.name;
        const auto target = "/afp48" + path;
        if (files.mount({target,path,"imagefs",""}) <= 0) return false;
        auto &registry = files.registry();
        try {
            s.logoPackage = std::make_unique<AfpPackage>(registry.readImage(target));
        } catch (...) {
            registry.unmount(target);
            throw;
        }
        if (registry.unmount(target) < 0) throw Error("Logo package unmount failed");
        return true;
    };
    logo.bind = [this](unsigned slot, std::string_view name, unsigned level) {
        auto &s = *impl_;
        if (!s.logoPackage || level != 17) throw Error("Invalid logo binding");
        auto &layer = s.logoLayers.at(slot);
        layer = {};
        layer.name = name;
        auto &p = *s.logoPackage;
        layer.timeline = std::make_unique<AfpTimeline>(p.movieBytes(layer.name),p.bitStreamBytes(layer.name));
        const auto &t = *layer.timeline;
        const auto symbol = t.exports.at(layer.name);
        for (const auto &tag : t.root->tags)
            if (tag.sprite && tag.id == symbol) layer.frames = uint32_t(tag.sprite->frames.size());
        if (!layer.frames) throw Error("Empty logo export");
    };
    logo.cueMovie = [this](unsigned slot, bool play) {
        auto &layer = impl_->logoLayers.at(slot);
        layer.tick = 0;
        layer.playing = play;
    };
    logo.visible = [this](unsigned slot, bool value) {
        impl_->logoLayers.at(slot).visible = value;
    };
    logo.exit = [this] { impl_->releaseLogo(); };
}

void OriginalBm2d::advanceTitle() {
    for (auto &layer : impl_->titleLayers)
        if (layer.playing && layer.frames) layer.tick = (layer.tick + 1) % layer.frames;
}

void OriginalBm2d::appendCardIntro(BootFrame &frame) {
    auto &s = *impl_;
    if (s.playersSubmitted) {
        s.playersSubmitted = false;
        s.playerAreas = {};
        s.appendMovie(frame,s.playerMovies[10],false,25);
        s.appendMovie(frame,s.commonMovies[0],false,55);
        s.appendMovie(frame,s.playerMovies[unsigned(s.tutorial)],false,25);
        for (unsigned i : {0u,18u,19u,20u}) ++s.commonMovies[i].tick;
        if (!s.playerEnd) {
            const unsigned first = s.tutorial ? 4 : 2;
            for (unsigned i : {unsigned(s.tutorial),first,first+1,10u}) ++s.playerMovies[i].tick;
        }
    }
    if (!s.cardSubmitted) return;
    s.cardSubmitted = false;
    s.guestArea = {};
    for (auto &layer : s.cardIntro) {
        if (!layer.visible) continue;
        s.appendMovie(frame,layer,false,19);
        if (layer.playing && !s.cardFinished) ++layer.tick;
        if (layer.name == "cmp_a") ++s.cardIntro[2].tick;
    }
}
void OriginalBm2d::appendTitle(BootFrame &frame) {
    auto &s = *impl_;
    s.startArea = {};
    if (!s.titleSubmitted) return;
    s.titleSubmitted = false;
    for (const auto &layer : s.titleLayers) s.appendMovie(frame,layer,true);
}

void OriginalBm2d::appendLogo(BootFrame &frame) {
    auto &s = *impl_;
    for (auto &layer : s.logoLayers) {
        s.appendMovie(frame,layer,false);
        if (layer.visible && layer.playing) ++layer.tick;
    }
}

void OriginalBm2d::appendTouchEffects(BootFrame &frame, const OriginalProcesses::Draw &commands) const {
    using Effect = OriginalProcesses::TouchEffect;
    if (std::none_of(commands.effects.begin(), commands.effects.end(),
                     [](const auto &e) { return e.active && e.alpha > 0; })) return;
    const auto &bank = residents();
    const auto &state = bank.state();
    size_t stream = 0;
    for (const auto id : state.packageIds) {
        const auto &package = bank.package(id);
        for (const auto &movie : package.movies()) {
            const auto handle = state.streamIds.at(stream++);
            if (movie.name != Effect::movie) continue;
            const auto &timeline = bank.timeline(handle);
            const auto symbol = timeline.exports.at(movie.name);
            const auto &tags = timeline.root->tags;
            const auto def = std::find_if(tags.begin(), tags.end(),
                [&](const auto &tag) { return tag.id == symbol && tag.sprite; });
            if (def == tags.end() || def->sprite->frames.empty() || !(timeline.fps > 0))
                throw Error("Invalid eff_hamon timeline");
            const auto &stage = timeline.location;
            const float centerX = (stage[0] + stage[1]) * 0.5f;
            const float centerY = (stage[2] + stage[3]) * 0.5f;
            auto &cache = impl_->rippleFrames;
            for (const auto &effect : commands.effects) {
                if (!effect.active || effect.alpha <= 0) continue;
                const auto tick = uint64_t(double(effect.elapsed) * timeline.fps / 60.0);
                const auto index = uint32_t(tick % def->sprite->frames.size());
                auto it = cache.find(index);
                if (it == cache.end()) {
                    auto commandsForFrame = timeline.sampleExportedFrame(package, movie.name, index);
                    std::vector<Impl::RipplePart> parts;
                    parts.reserve(commandsForFrame.size());
                    for (auto &part : commandsForFrame) {
                        if (part.solidColor || !part.clips.empty() || (part.blend != 0 && part.blend != 8))
                            throw Error("Unsupported eff_hamon layer");
                        auto bitmap = bank.bitmap(part.texture);
                        parts.push_back({std::move(part), bitmap});
                    }
                    it = cache.emplace(index, std::move(parts)).first;
                }
                for (const auto &layer : it->second) {
                    const auto &part = layer.command;
                    const auto &bitmap = layer.bitmap;
                    const auto &m = part.matrix;
                    auto channel = [](float v) { return uint32_t(std::lround(std::clamp(v,0.f,1.f)*255)); };
                    const auto &mul = part.multiply;
                    const auto color = (channel(mul[3]*effect.alpha)<<24) | (channel(mul[0])<<16) |
                                       (channel(mul[1])<<8) | channel(mul[2]);
                    const auto vertex = [&](unsigned right, unsigned bottom) {
                        const float x = part.bounds[right], y = part.bounds[2+bottom];
                        return FontVertex{effect.x + (m.a*x + m.c*y + m.tx - centerX)*effect.scale - 0.5f,
                                          effect.y + (m.b*x + m.d*y + m.ty - centerY)*effect.scale - 0.5f,
                                          0,1,color,bitmap.uv[right],bitmap.uv[2+bottom]};
                    };
                    frame.sprites.push_back({bitmap.sheet,
                        {vertex(0,0),vertex(1,0),vertex(0,1),vertex(1,0),vertex(0,1),vertex(1,1)},
                        part.blend == 8});
                    frame.clearOnly = false;
                }
            }
            return;
        }
    }
    throw Error("Missing resident eff_hamon movie");
}

BootFrame OriginalBm2d::composeGameFrame(const OriginalProcesses::Draw &commands,
                                        AvsArenaSpan render,FrameLayers *layers) {
    if (!render.data || render.size < 760) throw Error("Missing game display record");
    auto frame = commands.boot ? composeBootFrame(commands.labels,commands.dialog)
                               : composeTestFrame(commands.labels,commands.sprites,commands.geometry);
    appendMenuBackground(frame);
    const auto sceneBegin = frame.sprites.size();
    appendLogo(frame);
    appendTitle(frame);
    appendCardIntro(frame);
    appendCaution(frame);
    appendOpening(frame);
    appendMode(frame);
    appendMusic(frame);
    appendVersus(frame);
    appendResult(frame);
    appendGuestEnd(frame);
    appendTutorial(frame);
    const auto menuBegin = frame.sprites.size();
    appendMenuBar(frame);
    if (layers) {
        layers->sceneSprites = menuBegin-sceneBegin;
        layers->menuSprites = frame.sprites.size()-menuBegin;
        layers->cabinetGlyphBegin = frame.cabinetGlyphBegin;
        layers->cabinetGlyphCount = frame.cabinetGlyphBegin == SIZE_MAX ? 0 :
                                     frame.glyphs.size()-frame.cabinetGlyphBegin;
    }
    frame.appendCabinetText();
    const auto touchBegin = frame.sprites.size();
    appendTouchEffects(frame,commands);
    const auto fadeBegin = frame.sprites.size();
    appendFade(frame);
    if (layers) {
        layers->touchSprites = fadeBegin-touchBegin;
        layers->fadeSprites = frame.sprites.size()-fadeBegin;
    }
    frame.clearColor = word(render.data+736);
    return frame;
}
BootFrame OriginalBm2d::composeBootFrame(const std::vector<BootLabel> &lines,
                                         const BootPanel &panel) {
    return impl_->compose(lines, &panel, panel.image.empty() ? 0 : 1, true);
}
BootFrame OriginalBm2d::composeTestFrame(const std::vector<BootLabel> &lines,
                                         const std::vector<BootPanel> &panels,
                                         const TestGeometry &geometry) {
    return impl_->compose(lines, panels.data(), panels.size(), false, geometry);
}
void OriginalBm2d::stop() noexcept {
    impl_->stop();
}
const OriginalBm2d::State &OriginalBm2d::state() const {
    return impl_->info;
}
const AfpHeap &OriginalBm2d::heap(bool utility) const {
    const auto &ptr = utility ? impl_->utility : impl_->afp;
    if (!ptr)
        throw Error("BM2D heap not ready");
    return *ptr;
}
const uint8_t *OriginalBm2d::stream(uint32_t index) const {
    auto &s = *impl_;
    if (index >= s.info.streams)
        throw Error("Invalid AFP stream");
    return s.afp->base() + word(s.afp->view(s.table).data + index * 4);
}
OriginalBm2d::View OriginalBm2d::inspect(Image k) const {
    auto &s = *impl_;
    if (!s.info.reset)
        throw Error("BM2D initial reset is incomplete");
    auto view = [](const auto &v) { return View{v.data(), v.size()}; };
    switch (k) {
    case Image::resources:
        return view(s.resources);
    case Image::spriteA:
        return view(s.spritesA);
    case Image::spriteB:
        return view(s.spritesB);
    case Image::layers:
        return view(s.layers);
    case Image::names:
        return view(s.names);
    case Image::buffers:
        return view(s.draws);
    case Image::slots:
        return {s.blocks[0].get(), 1212};
    case Image::flags:
        return {s.blocks[1].get(), 202};
    case Image::system:
        return view(s.system);
    case Image::render:
        return view(s.render);
    case Image::utilitySystem:
        return {s.utility->view(s.utilitySystem).data, 12};
    case Image::package:
        return {s.utility->view(s.package).data, 72};
    case Image::work:
        return view(s.work);
    }
    throw Error("Unknown BM2D record");
}
} // namespace rb
