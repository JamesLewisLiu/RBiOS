#pragma once
#include "rb/Binary.hpp"
#include "rb/CPU.hpp"
#include "rb/MusicSheet.hpp"
#include "rb/Score.hpp"
#include "rb/StageSession.hpp"
#include "rb/OriginalAfpMoviePool.hpp"
#include "rb/OriginalCabinet.hpp"
#include "rb/OriginalCabinetInput.hpp"
#include "rb/OriginalFonts.hpp"
#include "rb/OriginalProcesses.hpp"
#include "rb/OriginalSystemSound.hpp"
#include "rb/OriginalTestMenu.hpp"
#include "rb/OriginalWordFilter.hpp"
#include <array>
#include <functional>
#include <memory>
#include <optional>

namespace rb {
// Shared 101650E0 actors, timing and movie pools. The scene supplies
// the live chart and the stage-type-specific frame options.
struct OriginalStageController : SessionActors {
    unsigned song = 0, difficulty = 0;
    bool goodOff = false;
    uint32_t speed = 0, timingMode = 0;
    struct FramePlayer {
        std::string portrait;
        std::array<int32_t,2> offset{};
        std::array<std::string,4> text; // area, name, shop and title in CP932
    };
    std::array<FramePlayer,2> framePlayers{};
    unsigned framePackage = 92, backgroundPackage = 98;
    uint32_t backgroundLevel = 100, gaugeOption = 0;
    float objectScale = 1;
    uint32_t noteOption = 0, noteDisplay = 0, lifeOption = 0, stageParameter = 0;
    bool centerTop = false, hideOpponentTop = false, topAssist = false;
    uint32_t frameOption = 0;
    std::string frameTitle, songTitle;
    static std::u16string decodeLabel(const std::string &);
    std::array<uint8_t,2> enabled{}, initialEnabled{};
    std::array<uint32_t,4> movieSettings{};
    std::array<int32_t,53> routeTable{};
    std::array<uint32_t,5> routeState{};
    std::array<int32_t,8> normalWindow{}, alternateWindow{};
    uint32_t stageStamp = 0, controllerMode = 0, displayOption = 0;
    std::unique_ptr<OriginalAfpMoviePool> movies;
    std::array<std::shared_ptr<const AfpTimeline>,37> timelines{};
    void setupStage(uint32_t fallback);
    void resetScore(OriginalRandom &);
    float rate = 0;
};

// Only immutable inputs from the hash-checked module, never an executable image.
struct OriginalGameTables {
    static constexpr size_t songs = 945;
    struct Resident {
        std::string name;
        uint32_t regional, group, storage;
    };
    std::vector<Resident> residents;
    OriginalSoundTable sounds;
    OriginalWordFilter::Removals wordRemovals;
    OriginalFontTables fonts;
    OriginalProcessTable processes;
    OriginalBootText bootText;
    OriginalProcesses::CardFonts cardFonts;
    // 10286508, one six-word row per original CMenuBar selection.
    struct MenuRow {
        unsigned title = 0, round = 0, seconds = 0, option = 0, level = 0, warning = 0;
    };
    std::array<MenuRow,25> menuRows{};
    std::array<std::string,12> menuTitles{};
    std::array<std::string,5> menuRounds{};
    OriginalControlTable controls;
    OriginalTestContent test;
    struct PlayerPanel {
        std::array<std::string,112> titles;
        std::string guest;
        struct Stats { int32_t hp = 0, hit = 0; };
        std::array<Stats,99> stats{};
        std::array<int32_t,99> experience{};
        std::array<std::array<Stats,34>,4> equipment{};
        std::array<Stats,10> bonuses{};
        std::array<uint32_t,86> properties{};
        std::array<std::array<float,4>,17> colors{};
    } playerPanel;
    struct GuestUnlock {
        uint32_t phase, minimum, song, mask;
    };
    std::vector<GuestUnlock> guestUnlocks;
    using AwardRule = std::array<uint32_t,4>;
    std::array<AwardRule,4> groupAwards{};
    std::array<AwardRule,3> collectionAwards{};
    std::array<AwardRule,7> characterAwards{};
    std::array<uint32_t,112> titleSides{};
    uint32_t modeTitleCount = 0;
    struct UnlockSong {
        std::string name, artist;
        std::array<std::string,4> jacket;
        std::string previewStem, chartStem;
        std::array<uint8_t,4> audioSuffix{};
        int32_t timing = 0;
    };
    std::vector<UnlockSong> unlockSongs;
    std::array<std::string,86> unlockCharacters{};
    std::string friendPlayerName;
    std::array<std::vector<std::string>,15> unlockIcons;
    std::array<std::string,2> unlockTitleFormats{};
    std::array<std::string,83> modeInfoNames, modeSmallNames;
    std::array<std::string,3> tutorialText;
    std::array<std::array<int32_t,2>,86> portraitCenters{};
    std::array<std::string,55> areaLabels{};
    std::array<std::string,2> tutorialLabels{};
    std::string tutorialSongTitle;
    uint32_t tutorialCharacter = 0;
    int32_t tutorialTiming = 0;
    struct Opponent {
        std::array<std::string,3> text;
        uint32_t character = 0;
    };
    std::array<Opponent,22> opponents{};
    std::array<uint32_t,22> cpuLevels{};
    struct SongRule {
        uint32_t id = 0, category = 0;
        std::array<uint8_t, 4> levels{};
        bool fourth = false;
        uint8_t groups = 0;
        int32_t sortKey = 0; // +448, signed tie break in both hit chart passes
        std::string licenseStem{};
        uint32_t availability = 0; // Catalog +8, also used by 1008C740.
        uint32_t series = 0, releasedAt = 0;
        bool countsForScore = false; // +468, 100AD270
        int32_t artistSortKey = 0;
        std::array<int32_t,4> skillRates{};
        int16_t minimumBpm = 0, maximumBpm = 0;
        int32_t titleImage = -1, artistImage = -1;
    };
    struct SelectionRule {
        int32_t month = 0;
        uint32_t type = 0;
    };
    std::array<SelectionRule,348> selectionRules{};
    std::array<uint32_t,21> composerSongs{}, composerDifficulties{};
    std::array<std::array<int32_t,3>,7> selectionLimits{};
    struct Shop {
        std::array<uint32_t, 9> fields{};
        std::string label;
    } shop;
    struct Rank {
        uint32_t song, current, previous, priorPosition;
    };
    struct Value {
        uint16_t song, key;
        uint8_t mode, slot;
        uint32_t value;
    };
    struct Chart {
        uint16_t song;
        uint8_t mode;
        std::array<int16_t, 9> numbers;
        std::array<uint8_t, 16> label;
    };
    std::array<std::string, 5> names;
    std::array<uint32_t, 15> itemCounts{};
    std::array<SongRule, songs> catalog{};
    std::vector<Value> values;
    std::vector<std::pair<uint16_t, uint16_t>> aliases;
    std::vector<Chart> charts;
    std::vector<std::pair<uint32_t, uint32_t>> sessionItems;
    static OriginalGameTables read(const Bytes &module);
};

// 100907A0 publishes every owner before it dispatches the first initializer.
// Payloads keep the original field offsets. Links are native block references,
// not emulated Windows pointers. No part of this storage is persisted.
class OriginalGameData {
  public:
    enum class Kind : uint32_t {
        common,
        phase,
        stageResult,
        account,
        item,
        announcement,
        playerInfo,
        playerConfig,
        musicInfo,
        musicRecord,
        cabinet,
        playLog,
        hitChart,
        shopScores,
        shopDaily,
        itemShop,
        classCheck,
        playerParam,
        episode,
        continuation,
        topRanker,
        rivalScore,
        loginBonus,
        myList,
        shareBox,
        rivalRanking,
        rankPoints,
        justCollection,
        charaCard,
        quest,
        pickUpFriend,
        ghost,
        generalEvent,
        count
    };
    static constexpr size_t count = size_t(Kind::count);
    using Rankings = std::array<OriginalGameTables::Rank, OriginalGameTables::songs>;
    enum class Auxiliary { first, tree, third, fourth, count };
    using BeforeAuxiliary = std::function<void(Auxiliary)>;
    struct Progress {
        uint32_t owners = 0, initialized = 0, allocations = 0, bytes = 0;
        uint32_t itemCount = 0, availableCharts = 0;
        uint32_t hitChartRows = 0, auxiliaries = 0;
        bool locationRead = false, shopBound = false;
        OriginalCabinet::State cabinet;
    };
    struct Reference {
        uint32_t field, target, offset;
    };
    struct View {
        const uint8_t *bytes;
        uint32_t size;
        const std::vector<Reference> &links;
    };
    using Allocate = std::function<std::unique_ptr<uint8_t[]>(size_t)>;
    using Clock = std::function<uint64_t()>; // AVS selector 1 in milliseconds
    using Location = std::function<std::optional<std::string>()>;
    using Before = std::function<void(Kind)>;
    explicit OriginalGameData(Allocate);
    ~OriginalGameData();
    OriginalGameData(const OriginalGameData &) = delete;
    OriginalGameData &operator=(const OriginalGameData &) = delete;
    void construct(const OriginalGameTables &, uint32_t region, const Clock &);
    void initialize(const OriginalGameTables &, const Clock &, const Location &,
                    const Before & = {}, const OriginalCabinet::Services * = nullptr);
    // Continue the virtual dispatch after both cabinet callbacks. The
    // application's stream, not an independently seeded chart RNG, advances.
    void finish(const OriginalGameTables &, OriginalRandom &, const Before & = {},
                const BeforeAuxiliary & = {});
    // 100B31C0, in Chart::numbers order, before narrowing to table widths.
    static std::array<int32_t,9> chartStatistics(const SheetCounts &);
    // Boot state 12 calls 100B34C0. Supply counts after MusicSheet::prepare()
    // for the catalog position and difficulty, or nullopt for an unavailable sheet.
    using ChartStats = std::function<std::optional<SheetCounts>(unsigned song, unsigned difficulty)>;
    struct ChartRepairResult {
        unsigned eligible = 0, repaired = 0;
        struct Request { unsigned song, difficulty; };
        std::vector<Request> uncovered;
    };
    [[nodiscard]] ChartRepairResult repairCharts(const OriginalGameTables &, const ChartStats & = {});
    // 10090650: dispatch +40, not the cold +0 table. No cabinet or log reload.
    void resetSession(const OriginalGameTables &, const Clock &, const Location &,
                      const Before & = {});
    void prepareCardSummary();
    void prepareMode(const OriginalGameTables &);
    struct Battle {
        // 1247C580 is copied as seventy words, including the filter at +0xf8.
        std::array<uint8_t,0x118> setup{};
        std::array<uint32_t,6> opponents{};
        // Each stage retains the two 1008FE30 note buffers for repeat plays.
        std::array<std::array<Bytes,2>,6> notes{};
        std::array<std::vector<OriginalProcesses::PostCaution::Unlock>,6> awards{};
        bool skillUp = false, totalUp = false;
        uint32_t opponentCount = 0, round = 0;
        std::array<uint8_t,348> selectionFlags{};
        std::array<uint8_t,OriginalGameTables::songs> songs{};
        std::array<std::array<uint8_t,4>,OriginalGameTables::songs> charts{};
        bool active = false;
    };
    const Battle &battle() const;
    void finishGuestPlay(const Clock &);
    uint32_t guestDuration() const;
    void beginBattle(const OriginalGameTables &,bool local);
    void beforeBattleScene(const OriginalGameTables &,unsigned scene);
    unsigned nextBattleScene(unsigned previous);
    OriginalProcesses::PostCaution::MusicSelectEntry enterMusicSelect(
        const OriginalGameTables &,const Clock &);
    bool prepareMusicSelect();
    bool finishMusicSelect(const OriginalGameTables &,bool networkFlag);
    void musicPanelRecords(uint8_t *owner,size_t length) const;
    OriginalProcesses::PostCaution::Recommendations friendRecommendations() const;
    OriginalProcesses::PostCaution::MemoryWindow musicMemory(const OriginalGameTables &,bool enabled);
    OriginalProcesses::PostCaution::MusicChoice initialMusicChoice(const OriginalGameTables &);
    void setMusicLevelDisplay(bool);
    uint32_t confirmMusic(unsigned song,unsigned difficulty,unsigned reason);
    void setSingleBattleDifficulty(unsigned difficulty);
    OriginalProcesses::PostCaution::VersusSetup versusSetup(const OriginalGameTables &) const;
    void prepareStageNotes(const Clock &);
    void finishVersus(const OriginalProcesses::PostCaution::VersusFrame &,OriginalRandom &);
    std::array<unsigned,14> stagePackages() const;
    OriginalProcesses::PostCaution::ResultMusic resultMusic(const OriginalGameTables &) const;
    OriginalProcesses::PostCaution::ResultPlayer resultPlayer(
        const OriginalGameTables &,unsigned side,bool showOutcome) const;
    float prepareResultSkill(const OriginalGameTables &,AvsArenaSpan scene);
    void loadStageResultPackages(const std::function<bool(unsigned)> &) const;
    OriginalProcesses::PostCaution::StageRequest stageRequest(const OriginalGameTables &,const Clock &) const;
    std::shared_ptr<OriginalStageController> startBattleController(
        const OriginalGameTables &,const MusicSheet &,OriginalRandom &) const;
    std::vector<OriginalProcesses::PostCaution::Unlock> resultAwards(const OriginalGameTables &);
    void resultGradeItems(const OriginalGameTables &,const Clock &);
    void collectStageUnlocks(const OriginalGameTables &,const Clock &);
    void updateStageRecord(const OriginalStageController &,const Clock &);
    const std::array<uint32_t,256> &updateGuestStageCounters(
        const OriginalGameTables &,const OriginalStageController &,const Clock &);
    void writeStageResult(const OriginalStageController &,std::array<uint32_t,2>,
                          OriginalProcesses::PostCaution::StageRecording,const Clock &);
    void prepareBattleStage(const OriginalGameTables &,const Clock &,OriginalRandom &,
                            const OriginalProcesses::PostCaution::StageChoice &,uint32_t side,uint32_t area);
    OriginalProcesses::PostCaution::SelectedMusic describeMusic(
        const OriginalGameTables &,unsigned song,unsigned difficulty,bool levels) const;
    void changeMusicDifficulty(const OriginalGameTables &,const Clock &,
                               AvsArenaSpan catalog,AvsArenaSpan folder,unsigned difficulty);
    std::vector<OriginalProcesses::PostCaution::FriendRow> musicFriends(
        const OriginalGameTables &,const Clock &) const;
    void buildMusicFolder(const OriginalGameTables &,const Clock &,
                          AvsArenaSpan catalog,AvsArenaSpan folder,unsigned category = 34,bool refresh = false) const;
    OriginalProcesses::PostCaution::SelectedMusic restoreMusicFolder(
        const OriginalGameTables &,const Clock &,AvsArenaSpan catalog,AvsArenaSpan folder);
    void equipModeItem(const OriginalGameTables &,unsigned group,unsigned id);
    // 1008B1B0 replaces the auxiliary item_ctrl list only on nonempty input.
    void loadItemControl(const Property &);
    std::vector<OriginalProcesses::PostCaution::Unlock> collectModeUnlocks(
        const OriginalGameTables &,const Clock &);
    uint32_t modeTitleLimit() const;
    bool modeInfoSeen(unsigned) const;
    void markModeInfo(unsigned);
    int takeStageHint(const OriginalGameTables &);
    void chooseOpeningCharacter(const OriginalGameTables &,unsigned);
    std::shared_ptr<TutorialController> startTutorialController(
        const OriginalGameTables &,const MusicSheet &,OriginalRandom &) const;
    uint32_t prepareTutorialStage(const OriginalGameTables &,const Clock &,OriginalRandom &,uint32_t area);
    void setAlternateMode(bool enabled);
    void resetContinuation();
    void refreshCoinOptions(uint32_t seconds,const OriginalCabinet::Services &);
    unsigned menuRound() const;
    void cancelCardSession();
    void completeGuestSession(bool tutorialOrPartner);
    void recordGuestRegion(uint32_t code);
    static uint32_t guestRegion(unsigned region, std::string_view country, std::string_view area);
    void beginGuestSession(const OriginalGameTables &, uint16_t start, uint16_t extra,
                           bool premium, const Clock &);
    void prepareGuestStart(const OriginalGameTables &, uint32_t result);
    OriginalProcesses::CardSummary cardSummary(const OriginalGameTables &, bool signedIn,
        const std::function<std::u16string(std::string_view)> &decode,
        int32_t rankingIndex = -1, int32_t eventValue = -1) const;
    const Rankings &rankings() const;
    const OriginalGameTables::Shop &shop() const;
    size_t auxiliary(Auxiliary) const;
    Progress progress() const;
    View block(size_t) const;
    size_t owner(Kind) const;
    const std::array<int32_t, 16> &playfield() const;
    uint32_t chartState(uint32_t song, uint32_t difficulty) const;
    OriginalCabinet::TestAccess testCabinet();

  private:
    static void assignSessionLevels(uint8_t *music,const uint8_t *records,
                                    int32_t grade,const OriginalGameTables &);
    static uint32_t populateHitChart(AvsArenaSpan, Rankings &, const OriginalGameTables &,
                                     OriginalRandom &);
    std::shared_ptr<OriginalStageController> startStageController(
        const OriginalGameTables &,const MusicSheet &,OriginalRandom &,bool tutorial) const;
    void stagePlayers(uint8_t *row,const OriginalGameTables &,OriginalRandom &,uint32_t area,
                      unsigned opponent);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rb
