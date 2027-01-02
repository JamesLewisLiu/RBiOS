#pragma once
#include "rb/AvsArena.hpp"
#include "rb/Binary.hpp"
#include "rb/Motion.hpp"
#include "rb/OriginalCabinetInput.hpp"
#include "rb/OriginalDeviceBoot.hpp"
#include "rb/OriginalEntryIdentity.hpp"
#include "rb/OriginalPhotoService.hpp"
#include "rb/OriginalTestDisplay.hpp"
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>

namespace rb {
class AvsTasks;
class OriginalSystemSound;
class OriginalGameData;
struct OriginalGameTables;
class OriginalGameNetwork;
struct MusicSheet;
struct OriginalStageController;
using TutorialController = OriginalStageController;
struct SessionOptions;
struct OriginalRandom;
struct BattleScore;
class AvsMountRegistry;
struct OriginalTestBindings;
namespace test {
struct ProcessRig;
}
struct OriginalBootText {
    struct Dialog {
        std::array<std::string, 2> title, description;
        std::string number, sprite;
        std::array<std::array<int32_t, 2>, 3> offsets{};
    } usb, security;
    struct ServiceDialog {
        Dialog base; // number is the prefix before the signed %04d detail.
        std::array<std::array<std::string,2>,2> footer{};
        std::array<std::array<int32_t,2>,2> footerOffsets{};
    };
    std::array<ServiceDialog,3> device{}; // CErrorStatus rows 4 through 6
    std::array<ServiceDialog,19> service{}; // CErrorStatus rows 7 through 25
    std::string title, separator;
    std::array<std::string, 7> captions;
    std::array<std::string, 8> status;
    std::array<std::string, 6> animation;
    std::array<uint32_t, 4> volumeIds{};
    std::array<uint8_t,128> volumeCurve{};
    std::array<std::string,4> photoMessages{};
    static OriginalBootText read(const Bytes &);
};
struct BootLabel {
    int32_t x, y;
    uint32_t color;
    std::string text;
    bool centered = false;
    uint8_t style = 2;
    bool formatted = false;
    // 10129060 binds the original AFP caption width, in logical pixels.
    unsigned captionWidth = 0, captionAge = 0;
    std::u16string wideText{}; // Predecoded original regional strings.
    bool rightAligned = false; // 100265E0, horizontal alignment 2
    bool cabinetLayer = false;
    bool middle = false; // Vertical center for a type-5 card text anchor.
};
struct BootPanel {
    std::string image;
    int32_t x = 0, y = 0;
    uint32_t level = 0;
    uint8_t alpha = 255;
};
struct BootCheck {
    int32_t id = 0, status = 0, detail = 0;
    std::array<char, 256> message{};
};
static_assert(sizeof(BootCheck) == 268);
struct OriginalProcessTable {
    static constexpr uint32_t end = 0x7fffffff, bootFactory = 0x10001120;
    static constexpr uint32_t testFlowFactory = 0x10001400, mainTestFactory = 0x10002280;
    static constexpr uint32_t screenFactory = 0x10002620, colorFactory = 0x100027a0, touchFactory = 0x10002480;
    struct Row {
        uint32_t id, level, factory;
    };
    std::vector<Row> rows;
    static OriginalProcessTable read(const Bytes &module);
    bool valid() const;
};

// The CRT constructs these labels before the font color globals are ready.
// The two virtual calls after Boot/Font initialize and then show the rows.
class OriginalErrorStatus {
  public:
    static constexpr size_t labels = 10, stride = 1116;
    using Image = std::array<uint8_t, 32 + labels * stride>;
    OriginalErrorStatus();
    void initialize(uint32_t layer);
    void visible(bool value);
    using Decode = std::function<std::u16string(std::string_view)>;
    void usbError(const OriginalBootText::Dialog &, bool alternate, const Decode &, unsigned code = 1);
    BootPanel draw(const OriginalBootText::Dialog &, std::vector<BootLabel> &);
    BootPanel devicePanel(const OriginalBootText &,uint32_t row,bool alternate,
                          const Decode &,std::vector<BootLabel> &);
    BootPanel servicePanel(const OriginalBootText &,uint32_t code,int32_t detail,bool waiting,
                           bool alternate,bool mode3,float alpha,const Decode &,std::vector<BootLabel> &);
    const Image &image() const {
        return bytes_;
    }

  private:
    BootPanel drawPanel(const OriginalBootText::ServiceDialog &,uint32_t row,int32_t detail,
                        bool alternate,bool mode3,float alpha,const Decode &,std::vector<BootLabel> &);
    Image bytes_{};
    std::array<std::string, 3> text_;
    std::array<std::string, 2> footer_;
};

// The performance counter and the wrapping millisecond tick are separate
// clocks in CApp. This history is not the fixed-step simulation delta.
struct OriginalFrameClock {
    std::array<double, 30> seconds{};
    uint64_t frequency = 0, previous = 0, samples = 0;
    uint32_t index = 0, deadline = 0;
    void reset(uint64_t counterFrequency);
    void arm(uint32_t milliseconds) {
        deadline = milliseconds + 16u;
    }
    void sample(uint64_t counter);
};

class OriginalProcesses {
  public:
    // The AFP backend owns the movie handles and the layer until destruction.
    struct FadeLayer {
        virtual ~FadeLayer() = default;
        static float opacity(unsigned mode,unsigned duration,unsigned age);
        virtual void bindMovie(unsigned slot, unsigned package, std::string_view name, int32_t priority) = 0;
        virtual void createLayer(unsigned layer, unsigned option) = 0;
        virtual bool ready() const = 0;
        virtual void play(unsigned slot, float time) = 0;
        virtual void attribute(unsigned slot, unsigned key, bool value) = 0;
        virtual bool cover(unsigned, unsigned) { throw Error("Missing screen cover timeline"); }
        virtual bool reveal(unsigned, unsigned) { throw Error("Missing switch reveal timeline"); }
        virtual void shade(unsigned,float) { throw Error("Missing fade layer"); }
        virtual void begin() = 0;
        virtual void end() = 0;
    };
    struct AppSelection {
        bool startupTest = false, enable28 = false; // 10A57F52, 103706C4
        uint32_t mode = 0, cabinet248 = 0;
        std::optional<uint32_t> ownerState; // 12477E60 +4 when present
        uint32_t ownerCode = 0; // 12477E60 +16, cleared by 10187BC0
        int32_t ownerDetail = 0;
        bool machineNotice() const;
        std::function<int32_t()> gameStatus;
        bool serviceNotice() const;
        bool attractNotice(unsigned region) const;
        uint32_t first();
        bool testRequested = false, testEnabled = false; // 10A57F64, 10A57F53
        bool route12 = false, route27 = false; // 12477DD1, 10A71068 +112
        bool sessionFlag = false; // 10A7105C +24
        int32_t sessionCount = 0; // +32
        std::function<void()> afterTest, before27;
        std::function<bool()> checkAF000, checkA08F0;
        uint32_t next(uint32_t child, bool entered28);
    };
    struct Scene4 {
        uint32_t counterA = 0, counterB = 0, state = 0;
        bool flag13 = false, flag18 = false, childFlag = false;
        int32_t volume = 0;
        bool eventMode = false, freePlay = false;
        std::function<void()> reset, initializeData;
        std::function<void(int, bool)> sound;
        std::function<bool()> checkA5E60;
        std::function<std::optional<int32_t>()> startCoins;
        uint32_t first() const;
        static uint32_t next(uint32_t child);
        void bind(OriginalGameData &,const OriginalGameTables &,OriginalSystemSound &,
                  AppSelection &,unsigned region,std::function<uint64_t()> clock,
                  std::function<std::optional<std::string>()> location,
                  std::function<std::optional<int32_t>()> credits);
    };
    struct ServiceNotice {
        AvsTasks *tasks = nullptr;
        AvsArenaSpan render{};
        OriginalErrorStatus::Decode decode;
        std::function<void()> prepare, release;
        std::function<bool()> alternate;
        std::function<std::array<uint32_t,2>()> primitives;
        void bind(OriginalGameData &,OriginalSystemSound &,class OriginalBm2d &,AvsTasks &,
                  AvsArenaSpan,std::function<void(unsigned,double)> timing);
    };
    struct NetworkUpdate {
        bool alternateRoute = false; // 124A3F24
        std::function<bool()> begin98D00, begin97FE0, pendingAFFF0;
        std::function<int32_t()> status9F1B0;
        struct Result {
            uint8_t enabled;
            std::array<char,25> name;
            uint8_t option, hour, minute;
            static Result read(AvsArenaSpan);
        };
        std::function<AvsArenaSpan()> resultOwner;
        std::function<void(std::string_view)> setShopName;
        std::function<void(unsigned)> applyMinutes;
        std::function<void()> disabledResult;
        std::function<bool()> begin9A260, begin9A0D0;
        std::function<int32_t()> followupStatus;
        bool completed9A0D0 = false;
        int32_t cursor = 0, batchSize = 0; // 124A3F28 and 10A71050 +16
        uint16_t rangeStart = 0, rangeEnd = 0;
        std::function<void()> reset81010, finish811F0;
        std::function<bool(uint16_t, uint16_t)> begin99E70;
        bool requestFinal = false; // 10A71050 +5
        std::function<bool()> begin98290;
        AvsMountRegistry *files = nullptr;
        AvsArenaSpan render{};
        uint32_t lastUpdateSeconds = 0;
        std::function<uint64_t()> milliseconds;
        AvsTasks *tasks = nullptr; // Must outlive the dispatcher.
        std::function<void()> exit;
    };
    struct CardFonts {
        std::array<std::array<uint32_t,5>,2> styles{};
        std::array<std::u16string,2> initial, cardError;
        std::array<std::array<std::u16string,2>,3> intro;
        struct MenuText {
            unsigned pool = 0;
            std::array<std::u16string,2> text;
        };
        std::array<MenuText,75> menu{};
        static constexpr std::array<unsigned,26> menuIds{7,8,9,10,12,13,15,16,17,18,19,20,21,23,33,35,40,43,44,52,56,57,58,59,60,74};
        uint32_t style(unsigned pool, uint32_t language) const;
    };
    // Process 71 owns both optional objects across child scene changes.
    struct SceneOverlays {
        struct Menu {
            unsigned current = 0, requested = 0, callback = 0, ticks = 0;
            int32_t countdown = -1;
            bool ready = false, timerEnabled = false, timerPending = false;
            std::function<void(unsigned)> apply;
            bool managed = false, warning = false;
            void configureTimer(unsigned seconds,bool beep,bool eventMode);
            bool advanceTimer();
            unsigned displayedSeconds() const;
        };
        struct Background {
            unsigned mode = 5, package = UINT32_MAX, level = 93;
            bool enabled = true;
            std::function<void()> release;
            std::function<void(unsigned)> load;
            std::function<void(unsigned,bool,unsigned)> initialize;
            std::function<void(bool)> enable;
        };
        Menu *menu = nullptr;
        Background *background = nullptr;
        std::function<void()> start, advance, submit, release;
        void hide();
        void enterCard();
        void selectBackground();
    };
    struct StartArea {
        float a=1, b=0, c=0, d=1, tx=0, ty=0;
        std::array<float,4> bounds{};
        std::optional<uint32_t> press(const CabinetControls::Contacts &) const;
    };
    struct CardSummary {
        std::array<uint32_t,4> charts{}, cleared{}, fullCombo{}, wear{};
        std::array<uint32_t,5> previous{}, current{};
        std::array<std::u16string,3> labels;
        std::array<std::string,3> encoded;
        std::array<float,4> color{1,1,1,1};
        uint32_t grade = 0, character = 0, property = 0, rank = 0, level = 0;
        uint32_t hp = 0, hit = 0, gauge = 0, skill = 0, rankingScore = 0;
        int32_t playerClass = -1, rankingIndex = -1, eventValue = -1;
        bool missingCharacter = false;
        std::string portraitKey() const;
        std::string classKey() const;
        std::array<std::string,5> wearKeys() const;
        std::array<uint32_t,2> gradeSelection() const;
    };
    struct CardEntry {
        struct IntroMovie { const char *name; unsigned level; bool play; };
        static constexpr std::array<IntroMovie,3> movies{{
            {"cmp_a",26,true},{"cmp_b",26,true},{"bt_guest",22,false}
        }};
        static constexpr std::array<IntroMovie,11> newMovies{{
            {"cmp_c",26,true},{"cmp_d",26,true},{"cmp_e",26,true},{"cmp_f",26,true},{"cmp_g",26,true},
            {"bt_cancel",22,false},{"bt_signup",22,false},{"bt_takeover",22,false},
            {"bt_yes",22,false},{"bt_no",22,false},{"bt_skip",22,false}
        }};
        static constexpr std::array<IntroMovie,6> secondMovies{{
            {"cmp_h",26,true},{"cmp_e",26,true},{"cmp_i",26,true},
            {"bt_cancel",22,false},{"bt_yes",22,false},{"bt_no",22,false}
        }};
        static constexpr std::array<IntroMovie,7> nameMovies{{
            {"name",27,true},{"bt_sorta",24,true},{"bt_sortb",24,true},
            {"bt_sortc",24,true},{"bt_sortd",24,true},{"bt_deside",24,true},{"bt_eff",23,false}
        }};
        uint32_t region = 0;
        static constexpr std::array<IntroMovie,11> playerMovies{{
            {"cmp_player",26,true},{"cmp_tuto",26,true},{"bt_player_sel",24,true},
            {"bt_player_sel",24,true},{"bt_yes",24,true},{"bt_no",24,true},
            {"bt_eff",23,false},{"bt_eff",23,false},{"bt_eff",23,false},
            {"bt_eff",23,false},{"bg",28,true}
        }};
        static constexpr std::array<IntroMovie,7> rivalMovies{{
            {"cmp_matching",26,true},{"matching",24,false},{"bt_cancel",23,true},
            {"bt_eff",22,false},{"kyotai_1p",25,true},{"kyotai_2p",25,true},{"bg",27,true}
        }};
        static constexpr std::array<IntroMovie,21> startMovies{{
            {"bg",27,true},{"single_base",26,true},{"double_base",26,true},{"triple_base",26,true},
            {"cmp_info",26,true},{"cmp_status",26,true},{"bt_start",24,false},{"bt_start",24,false},
            {"bt_start",24,false},{"bt_paseli",24,false},{"bt_paseli",24,false},
            {"start_bt_text_00",23,true},{"start_bt_text_01",23,true},
            {"start_bt_text_02",23,true},{"start_bt_text_03",23,true},
            {"start_bt_text_00",23,true},{"start_bt_text_01",23,true},
            {"start_bt_text_02",23,true},{"start_bt_text_03",23,true},
            {"cancel",26,true},{"bt_cancel",22,false}
        }};
        static constexpr std::array<IntroMovie,23> commonMovies{{
            {"playdata_in",28,true},{"playdata_score_bt",25,true},{"playdata_next_bt",25,true},
            {"bt_rank",25,true},{"bt_rank",25,true},{"eff_bt",24,false},{"eff_bt",24,false},
            {"score_card",27,true},{"score_card",27,true},{"score_card",27,true},{"score_card",27,true},
            {"score_card",27,true},{"score_card",27,true},{"score_card",27,true},{"score_card",27,true},
            {"connect_base",22,true},{"connecting",21,false},{"connect_failed",21,false},
            {"characard",27,true},{"pastel",26,true},{"pastel",27,true},
            {"pastel_lvgauge",26,true},{"pastel_lvup",25,true}
        }};
        std::function<void()> bindCommonMovies;
        std::function<void()> bindCommonGrade;
        std::function<void()> bindStartMovies;
        std::function<void(unsigned,const std::string &)> hideStartObject;
        std::function<int32_t(const std::string &)> price;
        std::function<void(bool)> bindMatchMovies;
        std::function<void()> bindNameMovies;
        std::function<void()> bindSecondMovies;
        std::function<void(bool,unsigned,const std::string &)> hideMenuObject;
        std::function<void()> bindNewMovies;
        std::function<void(unsigned,uint32_t)> setNewMovieParam;
        std::function<void()> bindIntro;
        AvsArenaSpan render{};
        std::function<void()> stopIntroSound, playIntroSound, drawIntro;
        std::function<void(unsigned,std::string_view,BootLabel,std::vector<BootLabel> &)> drawIntroLabel;
        std::function<void(unsigned)> cueIntro;
        std::function<StartArea()> guestArea;
        std::function<void()> introOut;
        std::function<bool()> introFinished;
        std::function<void(int32_t)> playCommand;
        struct CardResult {
            std::array<char,17> identifier{};
            std::array<bool,3> flags{};
        };
        std::function<bool(std::string_view,uint32_t)> beginCard;
        std::function<int32_t()> cardStatus;
        std::function<CardResult()> cardResult;
        std::function<void()> hideIntro;
        std::string_view sessionCard;
        uint32_t sessionType = 0;
        std::function<void()> prepareSummary;
        std::function<CardSummary(bool)> summary;
        std::function<void(unsigned,unsigned)> selectGrade;
        std::function<void(const CardSummary &)> showSummary;
        enum class PlayerPanel { count, tutorial };
        std::function<void(PlayerPanel,bool)> playerCue;
        std::function<void(uint32_t)> prepareGuestStart;
        std::function<void(uint16_t,uint16_t,bool)> beginGuestSession;
        std::function<void()> guestRegion;
        std::function<void(bool)> completeGuest;
        uint32_t displayMode = 0, followingScene = 0;
        uint64_t displayStarted = 0;
        double displaySpeed = 1;
        bool tutorialSelected = false;
        std::function<void()> resetMatching, releaseSessionOwner, stopSessionAudio, cancelSession;
        std::function<void(const uint8_t *)> cancelMember;
        std::function<std::optional<bool>(std::string_view)> canConsume;
        std::function<bool(std::string_view)> postCoin;
        std::function<int32_t()> slotState;
        std::function<void()> cancelSlot;
        bool freePlay = false;
        std::function<void(bool)> beginMatching;
        std::function<bool()> playersFinished;
        std::function<StartArea(unsigned)> playerArea;
        using Counters = std::array<uint32_t,18>;
        std::function<void(std::vector<BootLabel> &,const Counters &)> drawPlayers;
        std::function<void()> beginGuest;
        std::function<int32_t()> guestStatus;
        std::function<uint32_t()> guestResult;
        static uint32_t guestCost(uint32_t eventMode, uint16_t freePlay,
                                  uint32_t ratio, uint32_t multiplier);
        std::function<void(bool)> timer;
        std::function<uint32_t()> skippedResult;
        bool cardPresent = false; // 10A74364 +0x10
        bool bypassed = false, eventMode = false;
        const CardFonts *fonts = nullptr;
        uint32_t language = 0;
        static constexpr std::array<unsigned,12> rows{19,20,55,56,23,24,7,8,25,26,11,68};
        AvsTasks *tasks = nullptr;
        std::function<void(unsigned,double)> timing;
        std::function<uint64_t()> milliseconds;
        std::function<void(uint32_t)> configureCoin;
        const uint8_t *continuation = nullptr; // Borrowed 44-byte game data owner.
        size_t continuationBytes = 0;
        std::function<bool(unsigned)> load;
        std::function<void()> release;
    };
    struct Title {
        struct Prompt {
            unsigned layer = 0, cost = 0;
            static Prompt select(int32_t credits, uint32_t timeState, int32_t cost);
            static int32_t price(unsigned startIndex,unsigned conversion,int32_t credits,int32_t coins,
                                 bool eventMode,bool freePlay);
        };
        struct Indicators {
            bool epass = false, phone = false, free = false;
            unsigned payment = 2;
            static Indicators select(bool allowed,unsigned region,unsigned closing,bool freeFirst,
                                     bool eventMode,bool freePlay,int32_t wallet);
        };
        std::function<Indicators()> indicators;
        std::function<void(Indicators)> applyIndicators;
        std::function<void(Prompt)> prompt;
        std::function<int32_t()> startCost;
        AvsArenaSpan render{};
        OriginalRandom *random = nullptr;
        std::function<void()> play, skip, touchSound, stopSound, updateObjects, drawObjects;
        std::function<bool()> atBgm, atSkip, coinActive, fadeDone;
        using StartArea = OriginalProcesses::StartArea;
        struct StartButton {
            enum class State : uint8_t { outside = 1, held = 2, moved = 3, cancelled = 4,
                                         pressed = 5, doublePressed = 6, idle = 7 };
            State state = State::idle;
            std::optional<uint32_t> captured;
            int32_t age = -1, x = 0, y = 0;
            void update(const StartArea &, const CabinetControls::Contacts &);
            bool ready() const { return state == State::pressed || state == State::doublePressed; }
        };
        std::function<StartArea()> startArea;
        std::function<void(unsigned)> sound;
        std::function<void(unsigned,double)> timing;
        AvsTasks *tasks = nullptr;
        std::function<bool(unsigned)> load;
        std::function<void(unsigned,std::string_view,unsigned,bool)> bind;
        std::function<void()> release;
    };
    struct License {
        using Pages = std::vector<std::vector<BootLabel>>;
        static Pages read(class AvsNativeFilesystem &, const struct OriginalGameTables &,
                          const std::function<uint32_t(uint32_t)> &category, bool extra);
        std::function<Pages()> load;
        std::function<bool()> checkA5DF0;
        bool skip = false;
    };
    struct Logo {
        AvsTasks *tasks = nullptr;
        uint32_t region = 0, variant = 0;
        std::function<bool(unsigned)> load;
        std::function<void(unsigned, std::string_view, unsigned)> bind;
        std::function<void(unsigned, bool)> visible;
        std::function<void(unsigned, bool)> cueMovie; // reset to frame 1, optionally play
        std::function<void(unsigned, unsigned)> fade;
        std::function<void()> prepare, finishWarning, exit;
        std::function<bool()> checkA5EF0, checkA5FF0, checkA5FA0;
        std::function<void()> advanceServices;
        std::function<uint32_t()> timeState;
    };
    struct PostCaution {
        AvsTasks *tasks = nullptr;
        AvsArenaSpan render{};
        static constexpr std::array<unsigned,11> mode{29,30,17,18,15,16,9,13,14,10,62};
        static constexpr std::array<unsigned,2> opening{69,70};
        static constexpr std::array<unsigned,14> tutorial{53,54,34,33,10,38,39,11,36,53,54,92,98,101};
        std::function<bool(unsigned)> load;
        std::function<bool(unsigned)> loadCharacter;
        std::function<unsigned()> character;
        std::function<std::array<unsigned,4>()> modePhases;
        std::function<bool(unsigned)> hasModeInfo;
        std::function<std::string(unsigned)> smallModeInfo;
        std::function<bool()> networkMode, alternate;
        std::function<void(bool)> bindMode;
        struct ModeIcons {
            std::array<std::string,4> labels{};
            std::array<bool,4> seen{};
            unsigned count = 0;
            bool extraButtons = true;
        };
        std::function<uint32_t(const ModeIcons &)> bindModeOverlay;
        struct ModeInfoFrame {
            enum class Phase { opening, changing, closing };
            Phase phase = Phase::opening;
            unsigned slot = 0, id = 0, age = 0;
        };
        struct ModeInfoResult {
            std::array<StartArea,5> controls{};
            bool changed = false, ended = false;
        };
        std::function<ModeInfoResult(const ModeInfoFrame &)> updateModeInfo;
        std::function<void(unsigned)> markModeInfo;
        std::function<void()> hideModeInfo;
        std::function<void()> prepareMode, resetModeSession;
        // 1006ABF0 owns the mode flow. Its child 25 has a separate lifetime.
        std::function<void(bool)> beginBattle;
        std::function<void(unsigned)> beforeBattleScene;
        std::function<unsigned(unsigned)> nextBattleScene;
        std::function<void()> endLocalBattle;
        struct MusicSelectEntry {
            bool firstTimer = false, online = false;
            uint32_t parameter = 0;
        };
        std::function<MusicSelectEntry()> enterMusicSelect;
        std::function<bool()> prepareMusicSelect, finishMusicSelect;
        std::function<void()> loadSmallJackets;
        static constexpr unsigned musicPanelCount = 60;
        struct MusicPanelMovie {
            unsigned package;
            const char *name;
            unsigned level;
            bool play, visible;
        };
        // 100B7E50 and the 16 descriptors passed to 10066D20 at 100B8352.
        static constexpr std::array<unsigned,5> versusPackages{38,39,10,11,68};
        static constexpr std::array<unsigned,4> cardOutPackages{21,22,57,58};
        static constexpr std::array<MusicPanelMovie,10> cardOutMovies{{
            {21,"bg",21,true,false},{21,"base",20,true,false},
            {21,"base_guest",20,true,false},{21,"saving",20,true,false},
            {21,"con",20,true,false},{21,"bt",19,true,false},
            {21,"bt",19,true,false},{21,"bt_yes",18,false,false},
            {21,"bt_no",18,false,false},{57,"gameover",17,true,false}
        }};
        struct EndLabel { uint32_t style; std::u16string text; };
        std::function<bool()> cardOutSignedIn;
        std::function<void()> finishGuestPlay, startEndMusic, stopEndAudio, resetGuest, postCoinEnd;
        std::function<void()> recordGuestDuration;
        std::function<int32_t()> gameOverVoice;
        std::function<void(unsigned)> drawGameOver;
        std::function<void(unsigned,std::vector<BootLabel> &)> drawGuestEnd;
        std::function<std::array<EndLabel,4>()> cardOutText;
        // 100C348A -> 10066D20, unfiltered normal and local guests.
        static constexpr std::array<MusicPanelMovie,25> resultMovies{{
            {40,"result",40,true,false},{40,"music_main",39,true,false},
            {40,"bpm_00",37,true,false},{40,"bpm_01",37,true,false},
            {40,"result_next_bt",37,true,false},{40,"result_next_bt_on",36,false,false},
            {40,"result_next_bt_off",36,false,false},{40,"playshare_bt",21,true,false},
            {40,"mylist_bt",37,true,false},{40,"music_main_dif",37,true,false},
            {40,"main_dif_select_eff",35,false,false},{0,"wait",24,true,false},
            {40,"clear_01",37,false,false},{40,"failed_01",37,false,false},
            {40,"clear_00",33,true,false},{40,"failed_00",33,true,false},
            {66,"extra",17,true,false},{40,"characard_rankup",33,true,false},
            {40,"characard_rankup_00",24,true,false},{40,"clear_reflesia",33,true,false},
            {40,"clear_reflesia_00",32,true,false},{40,"failed_reflesia",33,true,false},
            {40,"clear_extra",33,true,false},{40,"failed_extra",33,true,false},
            {40,"failed_ghost",33,true,false}
        }};
        struct ResultBinding { unsigned parent, child; const char *marker; };
        using ResultBindings = std::array<ResultBinding,8>;
        struct ResultMusic {
            bool variableBpm;
            unsigned difficulty, level;
            std::string jacket;
            unsigned song, characterLevel;
            int low, high;
        };
        struct ResultPlayer {
            unsigned index = 0, color = 0, grade = 0, character = 0, opponent = 0;
            int outcome = -1;
            bool record = false, skillUp = false, totalUp = false;
            std::array<float,4> tint{};
            std::array<int32_t,23> goals{};
            std::string portrait, badge;
            std::array<std::string,4> labels;
            std::array<float,4> labelColor{};
        };
        std::function<ResultPlayer(unsigned)> resultPlayer;
        std::function<void(const ResultPlayer &)> bindResultPlayer;
        struct ResultPlayerLabels {
            std::array<std::u16string,4> text;
            StartArea area;
        };
        std::function<ResultPlayerLabels(const ResultPlayer &)> bindResultPlayerLabels;
        struct ResultControls {
            std::array<std::u16string,2> captions{};
            std::array<StartArea,3> buttons{};
            float space = 0;
        };
        std::function<ResultControls(const ResultMusic &,const std::array<std::string,19> &)> bindResultControls;
        std::function<ResultMusic()> resultMusic;
        std::function<void(const ResultBindings &)> bindResultMovies;
        std::function<void(const ResultMusic &,const std::array<std::string,19> &)> bindResultImages;
        static constexpr std::array<MusicPanelMovie,16> versusMovies{{
            {38,"gmvs",24,true,true},{38,"main",24,true,false},
            {38,"main_dif",23,true,false},{38,"main_dif_select_eff",22,false,false},
            {38,"main_skip_bt",23,false,false},{38,"hspeed_bt_plus",23,true,false},
            {38,"hspeed_bt_minus",23,true,false},{38,"color_select",23,false,false},
            {38,"justcol_bt_01",23,true,false},{38,"justcol_bt_00",23,true,false},
            {38,"record_info",18,true,false},{38,"record_stone_s",22,false,false},
            {38,"record_change_bt",21,true,false},{0,"connect_base",20,true,false},
            {0,"connecting",19,false,false},{0,"connect_failed",19,false,false}
        }};
        struct VersusPlayer {
            unsigned character = 0, grade = 0, rank = UINT32_MAX, color = 0;
            std::array<unsigned,4> wear{};
            std::string name, shop, area, title;
        };
        struct VersusSetup {
            unsigned song = 0, difficulty = 0, level = 0, side = 0;
            std::array<VersusPlayer,2> players{};
            std::vector<unsigned> stamps;
        };
        struct VersusLayout {
            std::array<StartArea,8> controls{};
            StartArea stamp{};
            float captionSpace = 0;
            std::array<std::u16string,2> captions;
            std::string jacket;
        };
        struct VersusFrame {
            unsigned age = 0, speed = 0, color = 0, just = 0, side = 0;
            bool goodOff = false, skip = false, ready = false;
            std::array<unsigned,5> buttonAges{};
            int stampOffset = 0, stampIndex = -1;
            unsigned stampAge = 0;
        };
        std::function<VersusSetup(AvsArenaSpan)> prepareVersus;
        std::function<VersusLayout(const VersusSetup &)> bindVersus;
        std::function<void(const VersusFrame &,std::vector<BootLabel> &)> drawVersus;
        std::function<void()> prepareStageNotes;
        std::function<void(const VersusFrame &)> finishVersus;
        std::function<void()> stopVersusSound;
        std::function<void()> fadeVersusSound;
        std::function<std::array<unsigned,14>()> stagePackages;
        std::function<void(const std::function<bool(unsigned)> &)> loadStageResultPackages;
        struct StageRequest {
            unsigned index = 0, song = 0, difficulty = 0, side = 0, type = 0, round = 0;
            uint32_t stamp = 0, speed = 0, firstOption = 0, secondOption = 0, scoreOption = 0;
            int32_t timing = 0;
            bool goodOff = false, localGhost = false, rivalGhost = false;
            std::string chartPath, audioPath;
            std::array<uint8_t,76> recording{};
            FieldGeometry geometry() const;
        };
        // 1008FE30 owns one 76-byte header and a separate array of
        // four-byte entries. The x86 link at +64 stays process-relative.
        struct StageRecording {
            AvsArenaSpan header, notes;
            void append(int16_t id,int8_t cursor,int grade,int reason) const;
            void markJust(int16_t id) const;
        };
        std::function<void(const OriginalStageController &,std::array<uint32_t,2>,StageRecording)> writeStageResult;
        std::function<StageRequest()> stageRequest;
        std::function<bool()> supplementalTouch;
        std::function<int()> stageHint;
        std::function<StartArea(unsigned,unsigned,bool)> stageHintFrame;
        std::function<void(const OriginalStageController &)> drawStageScore;
        std::function<bool(const std::string &)> requestStageMusic;
        std::function<void()> restoreStageBank;
        std::function<float(AvsArenaSpan)> prepareResultSkill;
        float resultSkill = 0;
        bool stageResultReady = false; // 10A710D4
        std::function<std::shared_ptr<MusicSheet>(const StageRequest &)> loadStageSheet;
        std::function<std::shared_ptr<OriginalStageController>(const MusicSheet &)> stageController;
        static std::shared_ptr<MusicSheet> readStageSheet(AvsMountRegistry &,const StageRequest &);
        void bindStageFiles(AvsMountRegistry &,OriginalSystemSound &,std::function<void()> cancel = {});
        // 1011EC40 uses level 57, 101237A0 uses the next level.
        static constexpr std::array<MusicPanelMovie,8> musicPanelMovies{{
            {42,"card",59,true,true},{42,"card_select",62,false,true},
            {42,"card_base_b",60,false,false},{42,"card_base_m",60,false,false},
            {42,"card_base_h",60,false,false},{42,"card_base_wh",60,false,false},
            {44,"match_card_clear_03",58,false,false},{44,"match_card_clear_04",58,false,false}
        }};
        struct MusicPanelLayout {
            float space = 0;
            int32_t stepX = 0, stepY = 0, left = 0, top = 0;
        };
        std::function<MusicPanelLayout()> bindMusicPanels;
        // 10121930 uses main from the first eleven scene exports. Layer
        // numbers stay one-based after the 60 view sets and card_all.
        static constexpr unsigned musicInfoFirst = 12+musicPanelCount*8+1;
        static constexpr std::array<MusicPanelMovie,10> musicInfoMovies{{
            {42,"bpm_00",55,true,false},{42,"bpm_01",55,true,false},
            {42,"main_decide_bt",55,false,true},{42,"main_decide_bt_cmp",54,false,true},
            {42,"main_change_bt",55,false,true},{42,"main_dif",55,false,false},
            {42,"main_dif",55,false,false},{42,"main_dif",54,false,false},
            {42,"main_dif",55,false,false},{42,"detail_score",45,true,false}
        }};
        struct MusicAttachment {
            unsigned parent;
            const char *marker;
            unsigned movie;
        };
        static constexpr std::array<MusicAttachment,8> musicAttachments{{
            {3,"main_decide_bt",musicInfoFirst+2},{musicInfoFirst+2,"main_decide_bt_cmp",musicInfoFirst+3},
            {3,"main_change_bt",musicInfoFirst+4},{3,"main_dif_b",musicInfoFirst+5},
            {3,"main_dif_m",musicInfoFirst+6},{3,"main_dif_h",musicInfoFirst+7},
            {3,"main_dif_wh",musicInfoFirst+8},{3,"bpm",musicInfoFirst}
        }};
        struct MusicInfoLayout {
            std::array<StartArea,7> controls{};
            std::array<bool,8> attached{};
        };
        std::function<MusicInfoLayout(bool)> bindMusicInfo;
        struct FriendRow {
            uint32_t source = 0, character = 0, rank = 0, points = 0, stamp = 0;
            std::string name;
        };
        struct FriendLayout {
            int32_t x = 0, y = 0, height = 0;
        };
        std::function<std::vector<FriendRow>()> musicFriends;
        // 10084700 and 10084660 keep source offsets when a range has gaps.
        struct Recommendation {
            uint32_t source = 0, id = 0, character = 0, skill = 0;
            int32_t grade = -1;
            bool linked = false;
            std::string name;
        };
        using Recommendations = std::array<std::vector<Recommendation>,2>;
        static constexpr unsigned recommendationFirst = musicInfoFirst+musicInfoMovies.size()+8*3;
        static constexpr std::array<int,4> recommendationClip{48,456,672,418};
        static constexpr std::array<MusicPanelMovie,6> recommendationMovies{{
            {76,"friend_select",32,true,false},{76,"friend_close_bt",30,true,false},
            {76,"friend_close_bt_cmp",29,false,false},{76,"friend_change_bt",30,true,false},
            {76,"friend_change_bt_cmp",29,false,false},{76,"no_friend",29,true,false}
        }};
        static int recommendationX(unsigned count,unsigned slot) {
            return int(slot)*176+(count <= 3 ? 246+(1-int(count))*88 : 10);
        }
        static int recommendationRange(unsigned count) {
            return count <= 3 ? 0 : int(count)*176-recommendationClip[2]+20;
        }
        struct RecommendationLayout {
            std::array<StartArea,2> actions{};
            std::array<StartArea,10> buttons{};
            std::array<std::u16string,10> labels{};
        };
        std::function<Recommendations()> friendRecommendations;
        std::function<RecommendationLayout(const Recommendations &)> bindRecommendations;
        static constexpr std::array<const char *,8> jumpMovies{
            "jump_name","jump_name","jump_clear","jump_level","jump_rank","jump_skillpoint",
            "jump_name","jump_genre"
        };
        static constexpr std::array<const char *,8> sortTitles{
            "sort_bt_title_musicname","sort_bt_title_artistname","sort_bt_title_clear","sort_bt_title_level",
            "sort_bt_title_rank","sort_bt_title_skillpoint","sort_bt_title_skillrate","sort_bt_title_genre"
        };
        static constexpr std::array<unsigned,6> genreImages{0,2,3,4,5,6};
        std::function<void()> bindSortJump, bindGenreWindow;
        std::function<uint32_t()> bindSortWindow;
        static constexpr std::array<MusicPanelMovie,9> rivalWaitMovies{{
            {44,"match_info_go",27,true,false},{44,"match_info_go_00",25,true,false},
            {44,"match_info_go_01",25,true,false},{44,"match_info_go_03",25,true,false},
            {0,"wait",25,true,false},{44,"match_info",27,false,false},
            {44,"match_info_00",26,false,false},{44,"match_info_01",26,false,false},
            {44,"match_info_02",26,false,false}
        }};
        std::function<std::array<int32_t,4>()> bindRivalWait;
        struct ComposerCard {
            uint32_t song = 0, difficulty = 0, level = 0;
            std::string jacket;
            bool cleared = false;
        };
        struct MemoryWindow {
            bool enabled = false, event = false, local = false;
            unsigned page = 0;
            std::array<ComposerCard,21> cards{};
        };
        struct MemoryLayers {
            uint32_t list = 0, plate = 0;
            StartArea swipe{};
            std::array<StartArea,4> buttons{};
            std::array<StartArea,21> cards{};
        };
        static constexpr std::array<MusicPanelMovie,6> memoryMovies{{
            {82,"goast",41,true,false},{82,"goast_bt_00",40,true,false},
            {82,"goast_bt_01",40,true,false},{82,"goast_bt_02",40,true,false},
            {82,"goast_close_bt",40,true,false},{82,"goast_close_bt_cmp",39,false,false}
        }};
        static constexpr std::array<MusicPanelMovie,9> composerMovies{{
            {90,"hunt",43,true,false},{90,"com_base_00",42,true,false},
            {90,"com_base_01",42,true,false},{90,"com_bt_00",40,true,false},
            {90,"com_bt_01",40,true,false},{90,"hunt_bt",40,true,false},
            {90,"hunt_bt",40,true,false},{90,"hunt_close_bt_cmp",39,false,false},
            {90,"hunt_deside_bt_cmp",39,false,false}
        }};
        static constexpr std::array<MusicPanelMovie,3> optionMovies{{
            {42,"under",18,true,false},{42,"under_bt_00",18,false,false},
            {42,"under_bt_01",18,false,false}
        }};
        static const char *friendSwitchImage(unsigned sort) {
            return sort == 1 ? "friend_switch_text_skill" :
                   sort == 2 ? "friend_switch_text_music" : "friend_switch_text_totalscore";
        }
        struct MusicChoice {
            unsigned song = 0, difficulty = 0;
            uint32_t score = 0, stamp = 0;
        };
        std::function<MemoryWindow(bool)> musicMemory;
        std::function<MemoryLayers(const MemoryWindow &,unsigned)> bindMusicMemory;
        std::function<void(bool)> beginMusicSession;
        std::function<bool(bool)> pollMusicSession;
        std::function<MusicChoice()> initialMusicChoice;
        struct SelectedMusic {
            unsigned song = 0, difficulty = 0, sort = 7, category = 34;
            int32_t index = -1;
            uint32_t columns = 0;
            float scroll = 0, extent = 0;
            bool levels = true;
            uint32_t score = 0, stamp = 0;
            std::array<bool,4> available{};
            std::array<int32_t,4> values{};
        };
        std::function<SelectedMusic(AvsArenaSpan,AvsArenaSpan)> restoreMusicFolder;
        struct SongLabels {
            std::array<std::u16string,2> text;
            std::string jacket;
            int32_t low = 0, high = 0;
            std::array<bool,2> useText{true,true};
        };
        static std::string categoryImage(unsigned category);
        static std::string difficultyImage(unsigned part,unsigned difficulty);
        static std::string bpmImage(int tempo,unsigned place);
        std::function<SongLabels(const SelectedMusic &)> bindSelectedMusic;
        struct MusicEntry {
            uint32_t style = 0;
            bool preview = false, guide = false;
            bool longTimer = false, local = false, identified = false;
        };
        struct MusicCard {
            unsigned view = 0, song = 0, difficulty = 0, level = 0;
            int32_t x = 0, y = 0;
            uint32_t rank = 7, clear = 4;
            bool selected = false, enabled = false, touched = false, animatedBase = false;
            unsigned captionAge = 0;
        };
        struct MusicFriend {
            FriendRow player;
            uint32_t score = 0;
            int32_t x = 0, y = 0;
        };
        struct GenrePose {
            std::array<StartArea,6> areas{};
            unsigned frame = 0;
            bool ended = false;
        };
        struct MusicFrame {
            unsigned age = 0, effectFrame = 0, gridFrame = 0, sort = 0, friendsBy = 0;
            unsigned song = 0, difficulty = 0, captionAge = 0;
            bool genreVisible = false, interactive = false;
            uint32_t method = 0, substate = 0;
            int genrePressed = -1;
            GenrePose genre{};
            unsigned genreAge = 0, optionAge = 0;
            bool optionVisible = false;
            std::array<unsigned,6> genreTouchAge{};
            int32_t scrollX = 0;
            bool gridMoving = false, levels = false;
            std::array<bool,15> groups{};
            std::array<int32_t,4> numbers{};
            std::vector<MusicFriend> friends;
            std::vector<MusicCard> cards;
        };
        struct MusicGrid {
            unsigned frame = 0, change = 0;
            std::array<bool,9> markers{};
        };
        struct Preview {
            struct State {
                uint32_t queued = 0, loading = 0, playing = 0, failed = 0;
                bool stopping = false;
            };
            std::function<bool()> busy, play;
            std::function<bool(unsigned)> request;
            std::function<void()> stop;
            void update(AvsArenaSpan owner,State &) const;
            void complete(State &) const;
            void release(State &) const;
        } preview;
        std::function<MusicEntry()> musicEntry;
        std::function<GenrePose(bool,unsigned)> genrePose;
        std::function<StartArea()> musicSortArea;
        std::function<std::array<StartArea,2>(unsigned)> musicOptionAreas;
        std::function<uint32_t(unsigned,unsigned,unsigned)> confirmMusic;
        struct StageChoice {
            unsigned song = 0, difficulty = 0;
            uint32_t filter = UINT32_MAX, parameter = UINT32_MAX;
            std::array<uint8_t,31> groups{};
        };
        std::function<bool()> matchingAvailable, finishLocalSelection;
        std::function<void()> submitLocalSelection;
        std::function<void(bool,unsigned)> singleBattleEvent;
        std::function<void(const StageChoice &)> prepareBattleStage;
        std::function<SelectedMusic(unsigned,unsigned,bool)> describeMusic;
        std::function<void(AvsArenaSpan,AvsArenaSpan,unsigned)> changeMusicDifficulty;
        std::function<void(bool)> changeMusicDisplay;
        std::function<bool(unsigned,unsigned)> musicBaseAnimated;
        std::function<MusicGrid(unsigned)> musicGrid;
        std::function<std::array<StartArea,15>(unsigned)> musicJumpAreas;
        std::function<void(const MusicFrame &,std::vector<BootLabel> &)> drawMusic;
        std::function<FriendLayout()> bindFriendCards;
        std::function<void(uint8_t *,size_t)> musicPanelRecords;
        std::function<void(AvsArenaSpan,AvsArenaSpan)> buildMusicFolder;
        static constexpr std::array<unsigned,21> musicSelect{
            42,43,6,44,45,17,18,64,65,71,72,46,47,68,11,76,77,82,83,90,91
        };
        struct Unlock {
            uint32_t group, id, parameter, extra, flags;
        };
        unsigned region = 0;
        struct UnlockFrame {
            Unlock row{};
            unsigned movie = 0, age = 0;
            bool change = false, closing = false;
            uint32_t equippedAt = UINT32_MAX, revealedAt = UINT32_MAX;
        };
        struct UnlockResult {
            StartArea equip;
            bool ended = false, coverEnded = false;
        };
        static unsigned unlockMovie(const Unlock &);
        std::function<UnlockResult(const UnlockFrame &)> updateUnlock;
        std::function<void()> hideUnlock;
        std::function<void(std::vector<BootLabel> &)> drawUnlockLabels;
        std::function<void(unsigned,unsigned)> equipModeItem;
        std::function<std::vector<Unlock>()> collectUnlocks;
        std::function<bool()> beginModeChoice;
        std::function<void(unsigned)> submitModeChoice;
        std::function<std::optional<unsigned>()> takeModeChoice;
        std::function<StartArea(unsigned)> modeArea;
        std::function<void(unsigned)> confirmMode;
        std::function<bool(unsigned)> modeInfoSeen;
        std::function<void(unsigned)> updateMode;
        static constexpr std::array<CardEntry::IntroMovie,20> unlockMovies{{
            {"open_00",21,true},{"open_01",21,true},{"reflesia_open_03",21,true},
            {"open_02",21,true},{"open_03",21,true},{"reflesia_open_00",21,true},
            {"reflesia_open_01",21,true},{"open_04",21,true},{"reflesia_open_02",19,true},
            {"item_set_bt",20,true},{"item_set",18,true},
            {"reflesia_music_cover_00",20,true},{"reflesia_music_cover_01",20,true},
            {"reflesia_music_cover_02",20,true},{"reflesia_music_cover_03",20,true},
            {"reflesia_music_cover_04",20,true},{"reflesia_music_cover_05",20,true},
            {"reflesia_music_cover_06",20,true},{"reflesia_music_cover_07",20,true},
            {"reflesia_music_cover_08",20,true}
        }};
        std::function<void()> bindUnlocks;
        std::function<void(unsigned)> bindResultUnlocks;
        std::function<std::vector<Unlock>()> resultAwards;
        std::function<uint32_t()> bindResultPlate;
        std::function<void()> startResultSound, resetResultSession, leaveResult;
        std::function<bool()> resultExtra;
        std::function<void(bool,unsigned,bool)> resultContinueFrame;
        std::function<bool(unsigned,bool)> advanceResultOutcome;
        struct ResultDigit {
            std::string texture;
            int32_t offset = 0;
            float alpha = 1;
        };
        struct ResultCounter {
            std::string marker;
            std::array<ResultDigit,4> digits{};
            unsigned count = 0;
        };
        using ResultNumbers = std::array<std::array<ResultCounter,23>,2>;
        std::function<void(unsigned,const ResultNumbers &,std::vector<BootLabel> &)> drawResult;
        std::function<void()> resultGradeItems;
        std::function<float()> captionSpace;
        std::function<void(unsigned)> bind, release;
        std::function<void()> openingSelect;
        struct TutorialClock {
            int32_t tick = -150, end = 0, timingOption = 0;
            float bpm = 0, previousBpm = 0, rate = 1, previousRate = 1;
            int32_t lastTick = -1;
            int32_t drift = 0, correctionFrames = 0;
            bool sampled = false;
            void increment() { lastTick = tick++; }
        } tutorialClock;
        bool stepRetirement(uint32_t age, OriginalStageController &) const; // 1015FB80
        struct SoundSelection {
            uint8_t typeFour, alternate;
            std::array<uint32_t,12> ids;
            uint32_t level;
        };
        static SoundSelection selectSounds(const uint8_t *stages,size_t length);
        std::function<SoundSelection()> tutorialSounds;
        std::function<uint32_t()> tutorialTicks;
        std::function<void(TutorialController &)> bindTutorialMovies;
        struct TutorialLayer {
            unsigned package;
            const char *name;
            unsigned level;
            bool visible;
        };
        static constexpr std::array<TutorialLayer,6> tutorialLayers{{
            {34,"gmbase_00",76,true},{34,"gmparts",21,true},
            {53,"top_obj",24,false},{53,"switch_obj",24,false},
            {53,"just_reflec",24,false},{53,"skip_bt",24,false}
        }};
        static constexpr std::array<TutorialLayer,2> damageLayers{{
            {34,"damage_eff_you",70,false},{34,"damage_eff_rival",70,false}
        }};
        static constexpr std::array<TutorialLayer,19> comboLayers{{
            {36,"fullcombo_text_you",19,false},{36,"fullcombo_text_rival",19,false},
            {36,"exp_fullcombo_you",25,false},{36,"exp_fullcombo_rival",25,false},
            {36,"exc_text_you",19,false},{36,"exc_text_rival",19,false},
            {36,"exp_exc_you",25,false},{36,"exp_exc_rival",25,false},
            {36,"black",26,false},
            {36,"fullcombo_line_red",19,false},{36,"fullcombo_line_blue",19,false},
            {36,"fullcombo_line_yellow",19,false},{36,"fullcombo_line_green",19,false},
            {36,"fullcombo_line_purple",19,false},
            {36,"fullcombo_line_red",19,false},{36,"fullcombo_line_blue",19,false},
            {36,"fullcombo_line_yellow",19,false},{36,"fullcombo_line_green",19,false},
            {36,"fullcombo_line_purple",19,false}
        }};
        std::function<void()> bindTutorialPanel, bindTutorialReady, bindTutorialCombo;
        std::function<void(unsigned)> bindTutorialDamage;
        std::function<void(unsigned,const FieldGeometry &)> bindStageLines;
        std::function<void(const TutorialController &)> bindTutorialFrame;
        std::function<float()> tutorialCaptionSpace;
        std::function<void(unsigned)> bindTutorialBackground;
        std::function<void(unsigned)> bindTutorialScore;
        std::function<uint32_t()> bindTutorialGauges;
        std::function<void(unsigned,unsigned)> bindTutorialJR;
        std::function<void(const std::string &,const std::string &)> bindGaugePart;
        std::function<void()> bindShutter;
        std::function<uint32_t(uint32_t)> updateShutter;
        OriginalRandom *tutorialRandom = nullptr;
        std::function<void()> stopTutorialStream;
        void bindModeSession(OriginalGameData &,const OriginalGameTables &,OriginalGameNetwork &,
                             OriginalSystemSound &,OriginalRandom &,std::function<uint64_t()>,
                             std::function<void(std::string_view)>,std::function<uint32_t()> area,
                             std::function<std::optional<std::string>()> location,
                             std::function<void(uint32_t)> duration);
        void bindTutorialAudio(OriginalSystemSound &,std::function<void()> cancel = {});
        std::function<bool()> playTutorialStream;
        std::function<void(unsigned,double)> displayTiming;
        std::function<uint32_t()> tutorialStreamMs;
        std::function<void(SessionOptions &,TutorialController &)> bindTutorialSession;
        struct TimelineFrame {
            uint32_t current = 0, autoOff = 0;
            StartArea endButton;
        };
        std::function<TimelineFrame(uint32_t,float)> tutorialTimeline;
        std::function<void()> finishTutorial;
        std::function<void(std::vector<BootLabel> &)> drawTutorialLabels;
        std::function<void(bool)> cleanupTutorial;
        std::function<void(bool)> tutorialHoldSound;
        unsigned tutorialDestination = 23;
        std::function<void(unsigned,unsigned)> resetTutorialMovies;
        std::function<void(unsigned,bool)> activateTutorialLayers;
        struct DangerFrame {
            static constexpr uint32_t idle = 0x1014c2a0, fadeIn = 0x1014c120, fadeOut = 0x1014cce0;
            uint32_t pending = 0;
            bool visible = false;
            float opacity = 0;
            static DangerFrame sample(uint32_t method, uint32_t age, uint32_t mode, const BattleScore &);
        };
        std::function<void(unsigned,unsigned,const DangerFrame &)> updateTutorialDisplay;
        std::function<bool(bool)> tutorialCompletion;
        std::function<bool()> tutorialMovieEnded, tutorialPromptsDone;
        struct ReadyFrame { uint32_t index, count; };
        std::function<ReadyFrame(unsigned)> advanceReady;
        struct StageEffectFrame {
            unsigned movie, slot, elapsed;
            int32_t x, y;
        };
        enum class StageFlash { localDamage, rivalDamage, bigbang };
        std::function<void(StageFlash)> stageFlash;
        std::function<bool(const StageEffectFrame &)> updateStageEffect;
        struct GaugeFrame {
            std::array<int32_t,10> jr{};
            int32_t clear = 0;
            std::array<bool,4> rateVisible{true,true,true,true};
        };
        std::function<unsigned(const GaugeFrame &)> updateTutorialGauges;
        std::function<void()> hideTutorialLongSprites, startTutorialReady;
        // CStageCombo, 1014EA80 and 1014F140. The two sides share
        // the darkening layer, the panel timer and the cue latch.
        struct ComboPanel {
            std::array<int32_t,2> kind{{-1,-1}};
            std::array<uint32_t,19> elapsed{};
            uint32_t playing = 0, waiting = 0, age = 0;
            bool active = false, finished = false, announced = false;
            void award(unsigned side, int32_t medal, bool limitRival);
            void advance(uint32_t ended, OriginalRandom &,const std::function<void(int32_t)> &play);
        };
        std::function<uint32_t(const ComboPanel &)> updateStageCombo;
        struct StageEnd {
            int32_t tick, minimum, duration, launched, objects;
            bool retired, comboActive, comboDone, waitForPeer, peerDone;
            bool ready() const; // 1015EA10
        };
        using ComboLines = std::array<MotionPoint,10>;
        static ComboLines comboLines(const MusicSheet &,const FieldGeometry & = {});
        std::function<void(const ComboLines &)> positionComboLines;
        std::function<uint32_t()> createTutorialSpark;
        std::function<uint32_t(unsigned)> createTutorialLongSprite;
        std::function<uint32_t()> createTutorialLayer;
        std::function<void(unsigned,unsigned,int,int)> bindTutorialChip;
        std::function<std::shared_ptr<TutorialController>(const MusicSheet &)> tutorialController;
        std::function<void(uint32_t)> primeTutorialEffect;
        std::function<void(uint32_t,int16_t)> setTutorialLevel;
        int32_t tutorialTiming = 0;
        std::function<uint32_t()> prepareTutorial;
        std::function<bool()> requestTutorialMusic;
        std::function<std::shared_ptr<MusicSheet>(uint32_t)> tutorialSheet;
        static std::shared_ptr<MusicSheet> readTutorial(AvsMountRegistry &,uint32_t seed);
        std::function<void(unsigned)> highlight, choose;
        std::function<StartArea(unsigned)> openingArea;
        bool eventMode = false;
        std::function<void(int32_t)> play;
        std::function<void(unsigned)> displayMode;
    };
    struct Caution {
        AvsTasks *tasks = nullptr;
        AvsArenaSpan render{};
        std::function<bool(unsigned)> load;
        std::function<void()> bind, release;
        std::function<void(unsigned)> cue;
        std::function<void(unsigned)> setDisplayMode, incrementCounter;
        std::function<bool()> extraCounter;
    };
    struct ClosingWatch {
        uint32_t deadline = 0, state = 0;
        bool active = false, enabled = false, testing = false;
        void configure(uint32_t seconds,uint32_t offset,uint32_t minutes,bool on);
        int32_t sample(uint32_t seconds,uint32_t offset);
    };
    // The view borrows the 196-byte CPhotoWindow owner allocated by process 73.
    struct PhotoWindow {
        static constexpr unsigned size = 196;
        struct Inputs {
            bool enabled = false, allowShare = false, signedIn = false;
            unsigned region = 0;
            int32_t remaining = 0;
            bool eligible() const { return enabled && signedIn && region == 0; }
        };
        explicit PhotoWindow(AvsArenaSpan);
        void initialize();
        void enterResult(const Inputs &);
        void leaveResult();
        bool available() const;
        void press();
        void beginSave();
        void finishSave(bool success);
        unsigned advance(const Inputs &);
        void draw(const OriginalBootText &,std::vector<BootLabel> &) const;
        bool captureRequested() const { return image[188] != 0; }
      private:
        uint8_t *image;
        void schedule(uint32_t method);
    };
    struct AppServices;
    struct Application {
        ClosingWatch shop;
        uint32_t creditMode = 2, started = 0;
        bool prepared = false, configured = false, coinBlocked = true;
        bool coinActive = false, panelHeld = false, panelPressed = false, readerActive = false;
        bool fadeDone = true;
        unsigned fadeMode = 8, pendingFadeTicks = 0;
        void bindAttract(AppServices &,NetworkUpdate &,OriginalGameData &,const OriginalGameTables &,
                         OriginalBm2d &,OriginalSystemSound &,AvsNativeFilesystem &,AvsTasks &,
                         OriginalRandom &,unsigned region,unsigned language,AvsArenaSpan,
                         std::function<uint64_t()> clock,std::function<void(unsigned,double)> timing);
        std::function<void(std::string_view)> event;
        std::function<void()> coinSound;
        std::function<PhotoWindow::Inputs()> photoInputs;
        std::function<void(unsigned)> photoCue;
        std::function<uint32_t()> ratio;
        std::function<void()> refreshClock;
        std::function<std::array<int32_t,2>()> slotBalance;
        std::function<int32_t()> walletAvailability;
        std::function<std::array<bool,2>()> creditSettings;
        static std::string creditText(bool eventMode,bool freePlay,unsigned conversion,
                                      int32_t credits,int32_t coins);
        void drawCredits(std::vector<BootLabel> &) const;
        void bind(AppServices &,OriginalGameData &,const OriginalGameTables &,
                  OriginalGameNetwork &,OriginalSystemSound &,AvsArenaSpan display,
                  unsigned region,std::function<uint64_t(unsigned)> clock,
                  std::function<std::optional<std::string>()> location,
                  std::function<void(unsigned)> clearDeadline,
                  std::function<void(std::string_view)> post,
                  std::function<void(unsigned,double)> timing);
        void resetCoin(uint8_t *coin);
        void gate(uint8_t *coin,bool allow);
        void sampleCoin(uint8_t *coin,bool pulse,bool service);
    };
    struct AppServices {
        Application *runtime = nullptr;
        Caution *caution = nullptr;
        PostCaution *postCaution = nullptr;
        CardEntry *cardEntry = nullptr;
        SceneOverlays *overlays = nullptr;
        Title *title = nullptr;
        Logo *logo = nullptr;
        License *license = nullptr;
        FieldGeometry field{};
        bool effectsEnabled = true;
        bool multiTouch = false; // 10061C10, mode 1
        std::array<int32_t,8> calibration{}; // Cabinet +212
        std::function<void()> prepare, configure;
        std::function<void(uint32_t)> enter;
        AppSelection *selection = nullptr;
        Scene4 *scene4 = nullptr;
        NetworkUpdate *networkUpdate = nullptr;
        ServiceNotice *notice = nullptr;
        const OriginalPhotoService::Context *photoService = nullptr;
        using AuxiliaryCallback = std::function<void(uint32_t, uint8_t *, size_t)>;
        AuxiliaryCallback auxiliaryInit, auxiliaryUpdate, auxiliaryDraw, auxiliaryExit;
    };
    struct BootServices {
        std::function<void()> startUpdate;
        std::function<void(unsigned)> resetDeadline;
        std::function<std::array<uint32_t, 2>()> createPrimitives;
        std::function<bool()> startDevice = {};
        std::function<OriginalDeviceBoot::State()> collectDevice = {};
        std::function<void(OriginalErrorStatus &)> showUsbError = {};
        std::function<void(OriginalErrorStatus &)> showSecurityError = {};
        const OriginalControlTable *controlTable = nullptr;
        uint32_t regionSetting = 0, pressed = 0;
        std::function<std::unique_ptr<FadeLayer>()> createFade = {};
        AppServices app = {};
        OriginalErrorStatus::Decode bootErrorDecode = {};
        bool bootErrorAlternate = false;
    };
    enum class Part { errors, show, dispatcher, access, mail, validate, admit, bootScene, bind };
    using Before = std::function<void(Part)>;
    using Allocate = std::function<std::unique_ptr<uint8_t[]>(size_t)>;
    struct State {
        struct LampRequest {
            uint32_t group, poleMask;
            std::array<uint8_t, 3> rgb;
        };
        // At most seven requests on a mode change and five on exit.
        std::array<LampRequest, 12> lampRequests{};
        uint32_t lampRequestCount = 0;
        uint32_t photoWindowTicks = 0;
        bool photoCaptureRequested = false, photoCaptureUnavailable = false;
        uint32_t photoServiceTicks = 0;
        unsigned fadeMode = 8;
        float fadeOpacity = 0;
        OriginalPhotoService::State photoService{};
        OriginalCabinetInput::Masks ioKeys;
        bool errorReady = false, errorVisible = false, tableValid = false, admitted = false;
        uint32_t registrations = 0, layers = 0, slots = 0, mailboxes = 0, messages = 0;
        uint32_t allocations = 0, bytes = 0, active = 0;
        uint32_t bootLayer = UINT32_MAX, bootSlot = UINT32_MAX, bootFlags = 0;
        uint32_t currentScene = OriginalProcessTable::end,
                 previousScene = OriginalProcessTable::end;
        uint32_t routed = 0, testUpdates = 0, testDraws = 0, testReturns = 0;
        bool testRequested = false, testActive = false;
        uint32_t displayCheck = 0, lastContact = 0;
        bool supplementalTouch = false;
        unsigned supplementalPoints = 0;
        uint32_t ioPage = 0, unavailableOutputRequests = 0;
        bool ioWatch = false, physicalIoUnavailable = false;
        uint32_t sceneUpdates = 0, sceneDraws = 0, step = 0, stepTicks = 0, progressTicks = 0;
        bool callbackBound = false, deviceTaskRequested = false;
        bool errorHandler = false, waitingForInput = false;
        uint32_t errorNumber = 0, handlerTicks = 0, dialogDraws = 0;
        uint32_t errorPressed = 0;
        OriginalControlTable::Route errorRoute = OriginalControlTable::Route::none;
        OriginalDeviceBoot::State device;
    };
    struct View {
        const uint8_t *data;
        uint32_t size;
    };
    struct TouchEffect {
        static constexpr std::string_view movie = "eff_hamon";
        static constexpr unsigned package = 0, layer = 9;
        uint32_t contact = UINT32_MAX;
        int32_t x = 0, y = 0;
        float alpha = 0, scale = 0.3f;
        bool active = false, tracking = false;
        uint32_t elapsed = 0;
    };
    struct Draw {
        std::array<TouchEffect,15> effects{};
        std::vector<BootLabel> labels;
        std::vector<BootPanel> sprites;
        BootPanel dialog;
        TestGeometry geometry;
        bool boot = false;
    };
    OriginalProcesses();
    ~OriginalProcesses();
    OriginalProcesses(const OriginalProcesses &) = delete;
    OriginalProcesses &operator=(const OriginalProcesses &) = delete;
    void start(const OriginalProcessTable &, Allocate, const Before &before = {});
    void bindTest(OriginalTestBindings);
    void stop() noexcept;
    const State &state() const;
    const OriginalErrorStatus &errors() const;
    View block(uint32_t index) const;
    View bootScene() const;
    View sequence() const;
    bool contains(uint32_t id) const;
    bool update(const BootServices &, const OriginalCabinetInput::Frame & = {});
    Draw draw(const OriginalBootText &, const OriginalEntryIdentity &);
    BootPanel panel() const;
    void finishFrame();
    void sampleStageClock(); // 10169898, after the completed display submission
    const std::array<BootCheck, 7> &checks() const;

  private:
    friend struct test::ProcessRig;
    bool returnProcess(uint32_t id, uint32_t argument);
    void prepare(const OriginalProcessTable &, Allocate, const Before &);
    bool admit(uint32_t id, const Before &);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rb
