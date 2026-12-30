#pragma once
#include "Gameplay.hpp"
#include "LongNoteGraphic.hpp"
#include "MusicSheet.hpp"
#include "NoteGraphic.hpp"
#include "TouchInput.hpp"
#include <memory>
#include <optional>
namespace rb {
struct SessionSnapshot;
struct SessionMovieBinding {
    int32_t slot = -1, poolIndex = -1;
    std::string resource, package = "gmobject";
};
struct JudgmentVisual {
    unsigned lane = 0, movie = 0;
    MotionPoint impact{};
    bool drawImpact = true;
    // 101539E0 and 1015ECD0 choose different origins for the two actors.
    static JudgmentVisual resolve(const FieldGeometry &, unsigned side, bool top, int32_t kind,
                                  int32_t grade, int32_t x, const MotionPosition &);
};
struct SessionJudgmentEvent {
    int32_t tick = 0, object = 0, side = 0, kind = 0, relativeTick = 0;
    SubmittedJudgment result;
    int32_t switchDirection = -1; // recovered note +372 after evaluation
    int8_t replayCursor = -1; // +417 after the original base note mutation
    std::optional<JudgmentVisual> visual;
};
struct SessionActors {
    uint32_t mode = 0;
    std::array<PlayerScore,2> players{};
    std::array<CPUState,2> cpus{};
    BattleScore battle{};
    std::vector<uint8_t> objectFlags; // CMusicSheet2 object +336, indexed by chart position
    bool scoringDisabled = false; // game +177, latched on gauge exhaustion
};
struct SessionOptions {
    BattleScore initialBattle; // supply recovered original 101554C0 configuration
    uint32_t cpuDifficulty = 0, randomSeed = 77;
    std::array<int32_t, 2> inputModes{{0, 3}}; // local manual / opponent CPU
    InputRules input;
    unsigned gaugeMode = 0;
    uint32_t noteDisplay = 0; // 1015B7B0 reads the active row +0x414
    std::function<void(unsigned,unsigned)> onReflection; // side, destination
    std::function<void(int16_t)> onJustReflec; // linked local object, 1008FA90
    std::function<void(const SessionJudgmentEvent &)> onJudgment;     // in-memory observer only
    std::function<void()> onStagePanel; // 10153D20 before the queued effect actors
    std::function<void(const SessionSnapshot &)> onPresentationFrame; // exact 60 Hz, after step
    std::function<void(int32_t, const std::vector<SessionMovieBinding> &)> onNoteCreated;
    std::function<void(int32_t)> onNoteReleased;
    int32_t endTick = 1000; // original minimum completion tick, global 1247930C (10149010)
    bool classicMarkers = false;
};
struct ReflecEffectView {
    uint32_t bodyPool, headPool;
    float angle;
    static ReflecEffectView follow(unsigned side, bool top, MotionVector delta);
};
// 1015CF30 allocates 32 particles per effect actor. Coordinates and
// opacity are integer fields until the BM2D draw call.
struct ReflecTrail {
    struct Particle {
        int32_t x = 0, y = 0, opacity = 0;
        unsigned texture = 7;
    };
    std::array<Particle,32> particles{};
    unsigned index = 0, side = 0, color = 0, phase = 0;
    int32_t x = 0, y = 0;
    bool following = false;
    bool advance(OriginalRandom &);
};
// 10157A60 owns an independent set of 200 exit particles. Slot order
// controls both first-free allocation and the draw order in 100067A0.
struct HoldSpark {
    unsigned slot = 0;
    MotionPoint position;
    MotionVector origin, velocity;
    int32_t age = 0, duration = 0;
    float opacity = 0;
    bool active = false, blue = false;
    void launch(MotionPoint head, MotionPoint tail, int32_t remaining, bool color, OriginalRandom &);
    void advance();
};
struct HoldSparkPool {
    std::array<HoldSpark,200> slots{};
    unsigned extent = 0;
    bool emit(MotionPoint head, MotionPoint tail, int32_t remaining, bool blue, OriginalRandom &);
    void advance();
};
struct SessionNoteView {
    int32_t object = 0, side = 0, kind = 0, x = 0, y = 0, relativeTick = 0;
    float scale = 1, opacity = 1, direction = 0;
    int32_t createdTick = 0, lifetimeTicks = 0, movieLabelTick = 0;
    bool held = false, special = false;
    std::optional<ReflecEffectView> reflec; // released by 10159A20 before the note fades
    NoteGraphicDraws graphic;
    LongGraphicDraws longGraphic;
    // Full original allocation set, including currently hidden AFP instances.
    // Head slots are -1/-2; long presenter slots match LongGraphicDraw.slot.
    std::vector<SessionMovieBinding> movieBindings;
};
struct SessionSnapshot {
    // Animation, event and sound ages advance every callback. Chart time
    // can repeat once when the audio cursor trails the simulation.
    int32_t tick = -150, chartTick = -150, created = 0, processed = 0;
    bool complete = false;
    bool holdSoundActive = false;
    int32_t rivalSoundKind = 6;
    uint32_t rivalSoundCursor = 0;
    std::array<PlayerScore, 2> players;
    BattleScore battle;
    std::vector<SessionNoteView> notes;
    NoteEffectQueue effects;
    std::vector<ReflecTrail> trails;
    std::vector<HoldSpark> holdSparks;
    std::vector<std::string> unsupportedPresentation;
    std::string failure;
};
class StageSession {
  public:
    StageSession(MusicSheet, SessionOptions);
    // The caller owns the actor state and shared game random stream through teardown.
    StageSession(MusicSheet, SessionOptions, SessionActors &, OriginalRandom &);
    // Already associated by the cabinet touch owner. Consume exactly one logic tick.
    void advanceLiveTick(int32_t chartTick, std::array<int32_t,2> modes, TouchState &,
                         bool advanceChart = true);
    ~StageSession();
    StageSession(StageSession &&) noexcept;
    StageSession &operator=(StageSession &&) noexcept;
    void advanceToTick(int32_t, const std::vector<TouchPoint> &);
    SessionSnapshot snapshot() const;
    void cancelTouches();

  private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
} // namespace rb
