#include "rb/Assets.hpp"
#include "rb/StageOrder.hpp"
#include "rb/StageScoreInitialization.hpp"
#include "rb/StageSession.hpp"
#include "rb/StageSound.hpp"
#include <algorithm>
#include <filesystem>
#include <cstring>
#include <iostream>
#include <numeric>
using namespace rb;
namespace {
void checkReflec(int32_t meter, int32_t attribute, int32_t dx, int32_t dy, bool release,
                 bool accepted, unsigned display = 0) {
    Chart chart;
    chart.version = 20;
    chart.bpm = 120;
    chart.durationMs = 20000;
    ChartObject parent, child;
    parent.travelMs = child.travelMs = 1000;
    parent.group = -1;
    parent.flags = 0x30;
    parent.links = {1};
    child.id = 1;
    child.startMs = 1000;
    child.attributes[0] = uint8_t(attribute);
    child.attributes[1] = 1;
    chart.objects = {parent,child};
    auto sheet = MusicSheet::load(chart,{});
    sheet.prepare();
    SessionActors actors;
    actors.battle = initializeStageScore(StageScoreInitialization::offline(sheet,1));
    actors.players[0].justReflec = meter;
    actors.players[0].totalEvents = actors.players[1].totalEvents = 1;
    auto rng = OriginalRandom::seeded(7);
    unsigned recorded = 0;
    SessionOptions options;
    options.noteDisplay = display;
    unsigned reflections = 0;
    options.onReflection = [&](unsigned side, unsigned destination) {
        if (side != 1 || destination > 34) throw Error("Unexpected linked reflection");
        ++reflections;
    };
    options.onJustReflec = [&](int16_t group) {
        if (group != 0) throw Error("Wrong initiating Just Reflec note");
        ++recorded;
    };
    StageSession session(sheet,options,actors,rng);
    TouchInput input;
    const auto config = TouchInputConfig::stage(options.input.field);
    const auto step = [&](int tick, const std::vector<TouchPoint> &points) {
        input.advance(points,config);
        session.advanceLiveTick(tick,{0,1},input.state);
    };
    for (int tick = -150; tick < 60; ++tick) step(tick,{});
    const auto head = session.snapshot().notes.at(0);
    step(60,{{head.x,head.y}});
    step(61,{{head.x+dx/2,head.y+dy/2}});
    step(62,{{head.x+dx,head.y+dy}});
    if (recorded || actors.players[0].justReflec != meter+5 || actors.battle.score[0] != 56)
        throw Error("Unexpected pre-flick values " + std::to_string(actors.players[0].justReflec)
                    + " / " + std::to_string(actors.battle.score[0]) + " / " + std::to_string(recorded));
    const TouchPoint other{head.x+260,head.y};
    input.state.lastSelectedId = 1;
    if (release) step(63,{other});
    else step(63,{other,{head.x+dx,head.y+dy}});
    const auto frame = session.snapshot();
    const auto target = std::find_if(frame.notes.begin(),frame.notes.end(),
                                     [](const auto &n) { return n.object == 1; });
    if (target == frame.notes.end() || target->special != accepted ||
        bool(target->reflec) != accepted ||
        frame.players[0].displayedJustReflec != meter+5-10*accepted)
        throw Error("Unexpected age-three Just Reflec state");
    step(64,{{other.x,other.y-35}});
    if (recorded != unsigned(accepted) || actors.players[0].usedJustReflec != int(accepted) ||
        actors.players[0].justReflec != meter+5-100*accepted ||
        actors.battle.score[0] != 56+10*accepted || actors.players[1].usedJustReflec)
        throw Error("Incorrect Just Reflec charge or recording");
    if (accepted && dx == 48 && dy == -12) {
        if (target->graphic.sprites.empty() != (display == 1))
            throw Error("Opponent visibility did not follow the stage setting");
        for (int tick = 65; tick <= 151; ++tick) step(tick,{});
        if (reflections != (display == 1 ? 0u : 2u) || actors.players[1].counts[0] != 1)
            throw Error("Opponent display setting changed reflection or scoring");
    }
}
void checkSupplementalHold(bool enabled,bool secondFinger,unsigned display = 0) {
    Chart chart;
    chart.version = 20;
    chart.bpm = 120;
    chart.durationMs = 20000;
    for (unsigned side = 0; side < 2; ++side) {
        ChartObject note;
        note.id = int16_t(side);
        note.group = -1;
        note.travelMs = 1000;
        note.attributes[1] = uint8_t(side);
        note.attributes[3] = 1;
        note.parameters[0] = 1000;
        note.flags = 0x10;
        chart.objects.push_back(note);
    }
    auto sheet = MusicSheet::load(chart,{});
    sheet.prepare();
    SessionOptions options;
    options.inputModes = {0,1};
    options.input.supplemental = enabled;
    options.noteDisplay = display;
    std::array<unsigned,2> launches{};
    options.onPresentationFrame = [&](const SessionSnapshot &frame) {
        for (const auto &spark : frame.holdSparks)
            if (spark.age == 1) ++launches[spark.blue];
    };
    options.initialBattle = initializeStageScore(StageScoreInitialization::offline(sheet,1));
    int first = -1, broken = -1, final = -1;
    unsigned kept = 0;
    options.onJudgment = [&](const SessionJudgmentEvent &e) {
        if (e.side) return;
        const auto &result = e.result.original;
        if (result.reason == 3 && result.grade == 0) first = e.tick;
        if (result.reason == 8) broken = e.tick;
        if (result.reason == 4 && result.grade == 3) ++kept;
        if (result.reason == 6) final = result.grade;
    };
    StageSession session(sheet,options);
    session.advanceToTick(59,{});
    const auto head = session.snapshot();
    const auto local = std::find_if(head.notes.begin(),head.notes.end(),
                                    [](const auto &note) { return !note.side && note.relativeTick == 0; });
    if (local == head.notes.end()) throw Error("Missing hold head");
    session.advanceToTick(60,{{local->x,local->y}});
    // The first point is too far away horizontally. The second is
    // beyond slot reuse distance but inside the hold's query rectangle.
    std::vector<TouchPoint> pair;
    if (secondFinger) {
        const int sign = local->x < 384 ? 1 : -1;
        pair = {{local->x+sign*300,local->y},{local->x+sign*80,local->y+64}};
        const auto config = TouchInputConfig::stage(options.input.field);
        if (config.nearLineMask(pair.data(),pair.size()) != 2)
            throw Error("Hold fixture must filter the second point");
    }
    session.advanceToTick(129,pair);
    session.advanceToTick(1000,{});
    const auto end = session.snapshot();
    const bool covered = enabled && secondFinger;
    if (!end.holdSparks.empty() || !launches[0] || bool(launches[1]) != (display != 1))
        throw Error("Hold spark visibility or teardown mismatch");
    if (covered && !display && launches[0] != launches[1])
        throw Error("Local and automatic hold clocks diverged");
    if (!end.complete || end.processed != 12 || first != 60 || broken != (covered ? -1 : 66) ||
        kept != (covered ? 4u : 0u) || final != (covered ? 3 : 4) ||
        end.battle.score[0] != (covered ? 61 : 14))
        throw Error("Supplemental hold coverage or release timing diverged");
}
} // namespace
int main(int argc, char **argv) {
    try {
        if (argc > 1 && std::string(argv[1]) == "--hold-sparks") {
            auto bits = [](float value) {
                uint32_t raw;
                std::memcpy(&raw,&value,4);
                return raw;
            };
            OriginalRandom random;
            unsigned ticks;
            while (std::cin >> ticks >> random.words[0] >> random.words[1] >> random.words[2] >> random.words[3]) {
                HoldSparkPool pool;
                for (unsigned tick = 0; tick < ticks; ++tick) {
                    unsigned count;
                    if (!(std::cin >> count)) throw Error("Missing spark frame");
                    for (unsigned i = 0; i < count; ++i) {
                        MotionPoint head, tail;
                        int remaining, color;
                        if (!(std::cin >> head.x >> head.y >> tail.x >> tail.y >> remaining >> color))
                            throw Error("Missing spark request");
                        pool.emit(head,tail,remaining,color != 0,random);
                    }
                    pool.advance();
                    for (auto w : random.words) std::cout << w << ' ';
                    for (unsigned i = 0; i < pool.extent; ++i) {
                        const auto &p = pool.slots[i];
                        if (!p.active) continue;
                        std::cout << i << ' ' << p.position.x << ' ' << p.position.y << ' '
                                  << bits(p.origin.x) << ' ' << bits(p.origin.y) << ' '
                                  << p.age << ' ' << p.duration << ' ' << bits(p.opacity) << ' '
                                  << bits(p.velocity.x) << ' ' << bits(p.velocity.y) << ' ' << p.blue << ' ';
                    }
                    std::cout << '\n';
                }
            }
            return 0;
        }
        if (argc > 1 && std::string(argv[1]) == "--hit-effects") {
            FieldGeometry field;
            int side, top, kind, grade, x;
            MotionPosition motion;
            while (std::cin >> field.left >> field.right >> field.topOffset >> field.bottomOffset
                            >> side >> top >> kind >> grade >> x >> motion.position.x >> motion.position.y
                            >> motion.delta.x >> motion.delta.y) {
                const auto hit = JudgmentVisual::resolve(field,unsigned(side),top != 0,kind,grade,x,motion);
                std::cout << hit.lane << ' ' << (hit.drawImpact ? int(hit.movie) : -1) << ' '
                          << (hit.drawImpact ? hit.impact.x : 0) << ' '
                          << (hit.drawImpact ? hit.impact.y : 0) << '\n';
            }
            return 0;
        }
        if (argc > 1 && std::string(argv[1]) == "--reflec") {
            TouchState state;
            int32_t x, y, phase;
            while (std::cin >> x >> y >> phase) {
                state.contacts[0] = {true, 3, 550, 620, 2};
                state.contacts[14] = {phase != 0, 7, x, y, uint8_t(phase)};
                state.contacts[14].initial = {384,680};
                const auto flick = state.justReflec(7);
                std::cout << (flick ? flick->direction : -1) << ' '
                          << (flick ? flick->kind : -1) << '\n';
            }
            return 0;
        }
        if (argc > 1 && std::string(argv[1]) == "--sort") {
            size_t n;
            while (std::cin >> n) {
                std::vector<StageOrderEntry> entries(n);
                for (size_t i = 0; i < n; ++i) {
                    entries[i].identity = uint32_t(i);
                    std::cin >> entries[i].active >> entries[i].relativeTick;
                }
                sortStageOrder(entries);
                for (auto &e : entries)
                    std::cout << e.identity << ' ';
                std::cout << '\n';
            }
            return 0;
        }
        if (argc < 2) {
            {
                HoldSparkPool sparks;
                auto rng = OriginalRandom::seeded(1701), reference = rng;
                for (unsigned i = 0; i < 200; ++i) {
                    if (!sparks.emit({100,300},{20,450},i ? 50 : 2,i%2 != 0,rng))
                        throw Error("Hold spark pool exhausted early");
                    for (int j = 0; j < 4; ++j) reference.next();
                }
                if (sparks.emit({0,0},{20,10},20,false,rng) || rng.words != reference.words)
                    throw Error("Full hold pool consumed RNG");
                sparks.advance();
                if (!sparks.slots[0].active || sparks.slots[1].opacity != .25f ||
                    !sparks.slots[1].blue || sparks.slots[1].duration != 25)
                    throw Error("Hold spark launch mismatch");
                sparks.advance();
                if (sparks.slots[0].active || !sparks.emit({0,0},{1,1},0,true,rng) ||
                    !sparks.slots[0].active || rng.words != reference.words)
                    throw Error("Hold spark slot reuse mismatch");
                for (int tick = 2; tick < 25; ++tick) sparks.advance();
                if (sparks.extent || rng.words != reference.words)
                    throw Error("Hold sparks did not drain");
            }
            MotionPosition motion;
            motion.position = {400.875f,1090.125f};
            motion.delta = {8.5f,-7.75f};
            const auto just = JudgmentVisual::resolve({},0,false,0,0,400,motion);
            const auto keep = JudgmentVisual::resolve({},1,true,1,3,512,motion);
            const auto miss = JudgmentVisual::resolve({},1,true,0,4,512,motion);
            const auto damage = JudgmentVisual::resolve({},0,false,3,4,255,motion);
            if (just.lane != 1 || just.movie != 5 || just.impact.x != 392 || just.impact.y != 1097 ||
                keep.lane != 5 || keep.movie != 11 || keep.impact.x != 400 || keep.impact.y != 1090 ||
                miss.lane != 2 || miss.drawImpact || damage.lane || damage.movie != 8 ||
                damage.impact.y != FieldGeometry{}.y(0))
                throw Error("Judgment position or effect selection mismatch");
            checkReflec(95,0,0,-40,true,true);
            checkReflec(95,0,48,-12,false,true);
            checkReflec(95,0,48,-12,false,true,1);
            checkReflec(95,0,48,-12,false,true,2);
            checkReflec(95,0,-30,40,true,true);
            checkReflec(94,0,0,-60,false,false);
            checkReflec(95,1,0,-60,false,false);
            checkReflec(95,0,0,-39,false,false);
            checkReflec(95,0,0,49,true,false);
            checkReflec(95,0,50,10,true,false);
            checkSupplementalHold(true,true);
            checkSupplementalHold(true,true,1);
            checkSupplementalHold(false,true);
            checkSupplementalHold(true,false);
            Chart chart;
            chart.version = 20;
            chart.bpm = 120;
            chart.durationMs = 20000;
            for (unsigned side = 0; side < 2; ++side) {
                ChartObject n;
                n.id = int16_t(side);
                n.group = -1;
                n.startMs = 0;
                n.travelMs = 1000;
                n.flags = 0x10;
                n.attributes[1] = uint8_t(side);
                n.parameters[1] = 0;
                chart.objects.push_back(n);
            }
            SheetOptions so;
            so.unequalSidesAllowed = true;
            auto sheet = MusicSheet::load(chart, so);
            sheet.prepare();
            SessionOptions options;
            options.inputModes = {1, 3};
            options.cpuDifficulty = 16;
            options.initialBattle =
                initializeStageScore(StageScoreInitialization::offline(sheet, 1));
            StageSession a(sheet, options), b(sheet, options);
            a.advanceToTick(1000, {});
            for (int t = -150; t <= 1000; ++t) {
                b.advanceToTick(t, {});
                if (t == 30)
                    b.cancelTouches();
            }
            auto x = a.snapshot(), y = b.snapshot();
            if (!x.complete || x.tick != 1000 || x.created != 2 || x.processed != 2 ||
                !x.notes.empty())
                throw Error("synthetic original stage lifecycle failed");
            for (unsigned side = 0; side < 2; ++side) {
                if (x.players[side].counts[0] != 1 || x.players[side].maxCombo != 1 ||
                    x.battle.score[side] != 56)
                    throw Error("synthetic original score failed");
                if (x.players[side].counts != y.players[side].counts ||
                    x.battle.score[side] != y.battle.score[side])
                    throw Error("stage step size changed deterministic score");
            }
            // A live scene supplies score totals and the already advanced random stream.
            SessionActors actors;
            actors.mode = 6;
            actors.battle = options.initialBattle;
            actors.players[0].totalEvents = actors.players[1].totalEvents = 1;
            auto stream = OriginalRandom::seeded(137);
            const auto words = stream.words;
            StageSession live(sheet,options,actors,stream);
            TouchState contacts{};
            if (stream.words != words) throw Error("Live session reseeded CPU");
            bool skippedTickRejected = false;
            try { live.advanceLiveTick(-149,{1,1},contacts); }
            catch (const Error &) { skippedTickRejected = true; }
            if (!skippedTickRejected) throw Error("Live clock accepted a skipped tick");
            for (int tick = -150; tick <= 1001; ++tick)
                live.advanceLiveTick(tick,{1,1},contacts);
            if (actors.players[0].counts[0] != 1 || actors.players[1].counts[0] != 1 ||
                actors.battle.score[0] != live.snapshot().battle.score[0] || live.snapshot().tick != 1001)
                throw Error("Live actor state diverged after the last note");
            // Hold the chart on the very first source tick. Actor ages
            // and panel callbacks advance, but neither source can relaunch.
            SessionActors waiting;
            waiting.battle = options.initialBattle;
            waiting.players[0].totalEvents = waiting.players[1].totalEvents = 1;
            unsigned launched = 0;
            SessionOptions timed = options;
            timed.onNoteCreated = [&](int32_t,const auto &) { ++launched; };
            StageSession correction(sheet,timed,waiting,stream);
            for (int tick = -150; tick < 0; ++tick)
                correction.advanceLiveTick(tick,{1,1},contacts);
            correction.advanceLiveTick(0,{1,1},contacts,false);
            correction.advanceLiveTick(0,{1,1},contacts);
            const auto held = correction.snapshot();
            if (held.tick != 1 || held.chartTick != 0 || launched != 2 ||
                held.created != 2 || held.notes.size() != 2 || held.notes[0].lifetimeTicks != 1)
                throw Error("Repeated chart tick changed launch order or animation age");
            bool repeatRejected = false;
            try { correction.advanceLiveTick(0,{1,1},contacts); }
            catch (const Error &) { repeatRejected = true; }
            if (!repeatRejected) throw Error("Unrequested repeated tick was accepted");
            StageSoundQueue sounds;
            std::vector<int32_t> played;
            unsigned observedTicks = 0;
            options.onJudgment = [&](const SessionJudgmentEvent &event) {
                sounds.submit(event.tick, event.side, event.kind, event.result.original.grade,
                              event.result.original.reason, event.switchDirection);
            };
            options.onPresentationFrame = [&](const SessionSnapshot &snapshot) {
                ++observedTicks;
                sounds.submitRival(snapshot.tick,snapshot.rivalSoundKind);
                for (const auto &cue : sounds.drain(snapshot.tick)) played.push_back(cue.id);
            };
            // The local press wins at tick 60. Later opponent cues have
            // no matching CPU judgments and must still play once each.
            auto soundSheet = sheet;
            soundSheet.rivalSounds = {{60,0},{64,3},{67,1}};
            StageSession audible(soundSheet, options);
            audible.advanceToTick(1000, {});
            if (observedTicks != 1151 || played != std::vector<int32_t>{10192,14992,13552} ||
                audible.snapshot().rivalSoundCursor != 3)
                throw Error("Batched local/rival sound arbitration mismatch");
            bool rejected = false;
            try {
                b.advanceToTick(999, {});
            } catch (const Error &) {
                rejected = true;
            }
            if (!rejected)
                throw Error("backwards clock accepted");
            std::cout << "StageSession: lifecycle, deterministic score, cancellation and clock "
                         "checks passed; score="
                      << x.battle.score[0] << ',' << x.battle.score[1] << '\n';
            return 0;
        }
        auto root = std::filesystem::path(argv[1]);
        auto catalog = readCatalog(readFile((root / "modules/reflecbeat.dll").string()));
        int limit = argc > 2 ? std::stoi(argv[2]) : 3, tested = 0;
        for (const auto &song : catalog)
            for (unsigned difficulty = 0; difficulty < 4; ++difficulty) {
                auto path = root / song.chartPath(difficulty);
                if (argc > 4 && path.filename().string() != argv[4])
                    continue;
                if (!std::filesystem::exists(path))
                    continue;
                for (int mode : {1, 0}) {
                    SheetOptions so;
                    so.localChartSide = argc > 3 ? std::stoi(argv[3]) : 0;
                    so.difficulty = int(difficulty);
                    so.unequalSidesAllowed = true;
                    auto sheet = MusicSheet::load(Chart::parse(readFile(path.string())), so);
                    sheet.prepare();
                    SessionOptions options;
                    options.initialBattle = initializeStageScore(
                        StageScoreInitialization::offline(sheet, song.levels[difficulty]));
                    options.inputModes = {mode, 3};
                    std::vector<int> received(sheet.objects.size());
                    options.onJudgment = [&](const SessionJudgmentEvent &e) {
                        if (e.result.scored)
                            ++received[size_t(e.object)];
                    };
                    int expected = int(sheet.objects.size()),
                        maxTick = millisecondsToTicks(sheet.chart.durationMs) + 661;
                    auto counts = sheet.counts.total;
                    auto originalObjects = sheet.objects;
                    try {
                        StageSession stage(std::move(sheet), options);
                        stage.advanceToTick(maxTick, {});
                        auto out = stage.snapshot();
                        std::cout << path.filename().string() << " mode=" << mode
                                  << " tick=" << out.tick << " complete=" << out.complete
                                  << " created=" << out.created << '/' << expected
                                  << " processed=" << out.processed
                                  << " active=" << out.notes.size() << " expected=" << counts[0]
                                  << ',' << counts[1] << " counts=";
                        for (auto &p : out.players)
                            std::cout << std::accumulate(p.counts.begin(), p.counts.end(), 0)
                                      << ',';
                        std::cout << '\n';
                        if (argc > 4)
                            for (size_t i = 0; i < received.size(); ++i) {
                                auto original = Chart::parse(readFile(path.string()));
                                const auto &n = original.objects[i];
                                int expectedEvents = 1 + original.additionalTicks(i);
                                if (n.attributes[3] == 4)
                                    expectedEvents += int(original.switchDurations(i).size());
                                if (received[i] != expectedEvents)
                                    std::cout << "OBJECT " << i << " kind=" << int(n.attributes[3])
                                              << " side=" << int(n.attributes[1])
                                              << " start=" << n.startMs << " travel=" << n.travelMs
                                              << " duration=" << n.parameters[0]
                                              << " flags=" << n.flags << " received=" << received[i]
                                              << " expected=" << expectedEvents << '\n';
                            }
                        if (mode == 1 && std::accumulate(out.players[0].counts.begin(),
                                                         out.players[0].counts.end(),
                                                         0) != counts[unsigned(so.localChartSide)])
                            throw Error("automatic local event count mismatch");
                        const int cpuCount = std::accumulate(out.players[1].counts.begin(),
                                                             out.players[1].counts.end(), 0);
                        int shortMissedHeads = 0;
                        for (size_t i = 0; i < originalObjects.size(); ++i) {
                            const auto &n = originalObjects[i];
                            if (n.side == 1 && n.attributes[3] == 1 && n.duration > 0 &&
                                n.duration <= 11 && received[i] == 1)
                                ++shortMissedHeads;
                        }
                        if (cpuCount != counts[unsigned(1 - so.localChartSide)] - shortMissedHeads)
                            throw Error("unexplained CPU event count mismatch");
                        if (!out.complete || out.created != expected || !out.notes.empty())
                            throw Error("stage did not drain original chart");
                    } catch (const std::exception &e) {
                        throw Error(path.filename().string() + " mode=" + std::to_string(mode) +
                                    ": " + e.what());
                    }
                }
                if (++tested >= limit) {
                    std::cout << "StageSession audited " << tested << " charts x2 modes\n";
                    return 0;
                }
            }
        return tested ? 0 : 1;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
