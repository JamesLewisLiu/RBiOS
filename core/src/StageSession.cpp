#include "rb/StageSession.hpp"
#include "rb/ScoreDisplay.hpp"
#include "rb/NoteFrame.hpp"
#include "rb/Route.hpp"
#include "rb/StageOrder.hpp"
#include "rb/StageContinuousSound.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <sstream>
namespace rb {
namespace {
int launchX(int lane, int wide) {
    switch (lane) {
    case 0:
        return wide == 1 ? 32 : 96;
    case 1:
        return wide == 1 ? 128 : 192;
    case 2:
        return wide == 1 ? 224 : 288;
    case 3:
        return 384;
    case 4:
        return wide == 1 ? 544 : 480;
    case 5:
        return wide == 1 ? 640 : 576;
    case 6:
        return wide == 1 ? 736 : 672;
    default:
        return 0;
    }
}
int pathKind(int reason, const SheetObject &o) {
    int result = reason == 0 || reason == 6 ? 1
                 : reason == 1              ? 5
                 : reason == 10             ? 2
                 : reason == 11             ? 6
                 : reason == 12             ? 7
                                            : 4;
    return result == 7 && o.attributes[0] > 0 ? 6 : result;
}
} // namespace
JudgmentVisual JudgmentVisual::resolve(const FieldGeometry &field, unsigned side, bool top,
                                         int32_t kind, int32_t grade, int32_t x,
                                         const MotionPosition &motion) {
    if (side > 1 || unsigned(grade) > 4) throw Error("Invalid judgment visual");
    JudgmentVisual result;
    result.lane = unsigned(field.region(x,top && grade != 4));
    result.drawImpact = !top || grade != 4;
    // 10165540 selects four consecutive effects for each receiving side.
    result.movie = 5 + 4*side + (grade == 4 ? 3 : kind == 3 ? 1 : grade == 3 ? 2 : 0);
    // 101588A0 subtracts the last displacement except on long notes.
    auto point = motion.position;
    if (kind != 1) {
        point.x -= motion.delta.x;
        point.y -= motion.delta.y;
    }
    result.impact = {int32_t(point.x), grade == 4 ? field.y(side) : int32_t(point.y)};
    return result;
}
ReflecEffectView ReflecEffectView::follow(unsigned side, bool top, MotionVector delta) {
    // 1015CB90 and 1015CCD0. The effect uses the opposite reference
    // vector to the note head at 1015A100, with two separate float stores.
    const float vertical = float(std::atan2(1.0, 0.0));
    const float travel = float(std::atan2(-double(delta.y), double(delta.x)));
    return {17u + side + (top ? 2u : 0u), 21u + side, vertical - travel};
}
bool ReflecTrail::advance(OriginalRandom &random) {
    // 1015CCD0 advances existing particles before considering a new one.
    // 1015C790 hides the sprite on the same tick its opacity reaches zero.
    Particle *free = nullptr;
    bool visible = false;
    for (auto &p : particles) {
        if (p.opacity) p.opacity = std::max(0,p.opacity-3);
        if (p.opacity) visible = true;
        else if (!free) free = &p;
    }
    if (!following) return visible;
    if (++phase == 2) {
        phase = 0;
        if (free) {
            // 1015CAB0 -> 1015C920 consumes three inclusive 10065880
            // draws in order from the shared game stream.
            auto pick = [&](unsigned count) { return int((random.next() & 0x7fffffffu) % count); };
            const auto texture = 3*color + unsigned(pick(3));
            free->texture = texture <= 5 ? texture : 0;
            free->x = x + (pick(37) - 18);
            free->y = y + (pick(37) - 18);
            free->opacity = 80;
        }
    }
    return true;
}
void HoldSpark::launch(MotionPoint head, MotionPoint tail, int32_t remaining,
                       bool color, OriginalRandom &random) {
    // 1015BB70 rounds the trigonometric results and each stored component
    // to binary32. Rotation products stay at the original x87 precision.
    const auto angle = random.range(0.f,3.1415927410125732f);
    const auto x = head.x + int32_t(double(float(std::cos(double(angle))))*18.);
    const auto y = head.y + int32_t(double(float(std::sin(double(angle))))*18.);
    const float dx = float(tail.x-x), dy = float(tail.y-y);
    const float square = float(double(dx)*dx + double(dy)*dy);
    const float length = float(std::sqrt(double(square)));
    const auto cap = random.range(80.f,150.f);
    // A coincident endpoint produces an invalid x87 quotient. Keep the
    // SSE conversion sentinel offscreen and consume the remaining draws.
    const float factor = length > 0 ? std::min(length,cap)/length :
                                     std::numeric_limits<float>::quiet_NaN();
    const float vx = dx*factor, vy = dy*factor;
    auto offset = random.range(.3141592741012573f,.7853981852531433f);
    if (random.range(0.f,100.f) < 50.f) offset = -offset;
    const float c = float(std::cos(double(offset))), s = float(std::sin(double(offset)));
    const float rx = float(double(c)*vx - double(s)*vy);
    const float ry = float(double(s)*vx + double(c)*vy);
    duration = std::min(25,remaining);
    age = 0;
    opacity = 0;
    blue = color;
    active = true;
    origin = {float(double(x)+rx),float(double(y)+ry)};
    velocity = {-rx/float(duration),-ry/float(duration)};
}
void HoldSpark::advance() {
    if (!active) return;
    opacity = .25f;
    const auto coordinate = [&](float start,float step) {
        const float value = float(double(step)*age + start);
        if (!(value >= -2147483648.f && value < 2147483648.f)) return int32_t(INT32_MIN);
        return int32_t(value);
    };
    position = {coordinate(origin.x,velocity.x),coordinate(origin.y,velocity.y)};
    if (++age >= duration) active = false;
}
bool HoldSparkPool::emit(MotionPoint head, MotionPoint tail, int32_t remaining,
                         bool blue, OriginalRandom &random) {
    for (unsigned i = 0; i < slots.size(); ++i) {
        auto &spark = slots[i];
        if (spark.active) continue;
        extent = std::max(extent,i+1);
        spark.slot = i;
        // 101589B0 reserves before checking remaining time. An empty
        // request retires in the following update without consuming RNG.
        spark.active = true;
        if (remaining > 0) spark.launch(head,tail,remaining,blue,random);
        return true;
    }
    return false;
}
void HoldSparkPool::advance() {
    for (unsigned i = 0; i < extent; ++i) slots[i].advance();
    while (extent && !slots[extent-1].active) --extent;
}
struct StageSession::Impl {
    struct Slot {
        size_t object = 0;
        RuntimeNote note;
        NoteFrame frame;
        MotionPosition position;
        MotionTimeline motion;
        BuiltRoute route;
        RouteInput routeInput;
        ChartRouteConfig config;
        NoteGraphic graphic;
        LongNoteGraphicStyle longStyle;
        LongNoteGraphicState longState;
        SwitchLongGraphicState switchState;
        LongGraphicDraws longDraws;
        std::vector<SessionMovieBinding> movieBindings;
        int layer = 40;
        int32_t createdTick = 0, graphicLabelTick = 0;
        bool graphicHeld = false, attachedReflec = false;

        // 1015A7C0 is shared by initial chain creation and Just Reflec.
        void copyMotion(const Slot &previous, bool ready) {
            config = previous.config;
            routeInput = previous.routeInput;
            route = previous.route;
            const auto point = (note.flags & 0x10) ? config.start
                                                   : MotionPoint{previous.frame.x,previous.frame.y};
            note.touch.x = frame.x = point.x;
            note.touch.y = frame.y = point.y;
            position.position = {float(point.x),float(point.y)};
            position.rounded = point;
            motion = MotionTimeline::initialize(route.route,note.judgment.relativeTick,
                                                route.route.intermediateCount);
            position.delta = motion.velocity;
            frame.copiedPath = true;
            frame.pathReady = ready;
        }
    };
    struct Effect {
        Slot *owner = nullptr;
        ReflecTrail trail;
        bool active = false;
    };
    std::array<Effect,6> effects{};
    HoldSparkPool holdSparks;
    MusicSheet sheet;
    uint32_t rivalSoundCursor = 0;
    int32_t rivalSoundKind = 6;
    SessionOptions options;
    std::vector<std::unique_ptr<Slot>> pool;
    std::vector<Slot *> order;
    SessionActors local;
    OriginalRandom localRandom{};
    SessionActors &actors;
    std::array<PlayerScore, 2> &players;
    std::array<StageScoreState, 2> scoring;
    BattleScore &battle;
    OriginalRandom &random;
    bool live = false;
    TouchInput touch;
    StageContinuousSound continuousSound;
    int32_t tick = -151, chartTick = -151, nextChartTick = -150, createdCount = 0;
    size_t initialCursor = 0;
    bool dirty = true, complete = false;
    std::string failure;
    Impl(MusicSheet s, SessionOptions o, SessionActors *prepared = nullptr, OriginalRandom *stream = nullptr)
        : sheet(std::move(s)), options(std::move(o)),
          actors(prepared ? *prepared : local), players(actors.players), battle(actors.battle),
          random(stream ? *stream : localRandom), live(prepared != nullptr) {
        actors.objectFlags.assign(sheet.objects.size(),0);
        if (!live) {
            battle = options.initialBattle;
            random = OriginalRandom::seeded(options.randomSeed);
        }
        if (options.endTick <= 0)
            throw Error("invalid original minimum completion tick");
        for (unsigned side = 0; side < 2; ++side) {
            unsigned chartSide = side == 0 ? unsigned(sheet.options.localChartSide)
                                           : unsigned(1 - sheet.options.localChartSide);
            scoring[side].difficulty = unsigned(sheet.options.difficulty);
            scoring[side].stageModeSix = actors.mode == 6;
            scoring[side].gaugeMode = options.gaugeMode;
            scoring[side].clearOption = int32_t(options.gaugeMode);
            if (live) continue;
            auto &p = players[side];
            p.side = int(side);
            p.chartSide = int(chartSide);
            p.totalEvents = sheet.counts.total[chartSide];
            p.extraEvents = sheet.counts.longTicks[chartSide];
            p.totalJustReflec = sheet.counts.justReflec[chartSide];
            p.reset();
        }
        if (!live)
            actors.cpus[1].initialize(unsigned(sheet.counts.objects[unsigned(1-sheet.options.localChartSide)]),
                                      options.cpuDifficulty, random);
        for (unsigned i = 0; i < 256; ++i) {
            pool.push_back(std::make_unique<Slot>());
            order.push_back(pool.back().get());
        }
    }
    Slot *lookup(int16_t id) {
        for (auto *s : order)
            if (s->frame.active && sheet.objects[s->object].source.id == id)
                return s;
        return nullptr;
    }
    void rebuild(Slot &s) {
        const auto &o = sheet.objects[s.object];
        s.routeInput.side = o.oppositeSide;
        s.routeInput.kind = o.attributes[3];
        s.routeInput.widthMode = o.widthMode;
        s.routeInput.suppressWallReflection = o.attributes[2] == 1;
        s.route = buildRoute(s.routeInput, options.input.field);
        s.motion = MotionTimeline::initialize(s.route.route, s.note.judgment.relativeTick,
                                              s.route.route.intermediateCount);
        s.position.delta = s.motion.velocity;
    }
    void initializePresentation(Slot &s, const NoteGraphicInput &graphic) {
        auto &bindings = s.movieBindings;
        const auto bind = [&](int slot, int pool, std::string resource,
                              std::string package = "gmobject") {
            bindings.push_back({slot, pool, std::move(resource), std::move(package)});
        };
        // 10155F10 allocates both switch-head movies, even while hidden.
        if (s.graphic.style == 7 || s.graphic.style == 8) {
            bind(-1, graphic.side ? 25 : 23, "swich_on");
            bind(-2, graphic.side ? 26 : 24, "swich_off");
        } else if (!s.graphic.movieOn.empty()) {
            bind(-1, s.graphic.style == 5 ? 31 : 32, s.graphic.movieOn);
        }
        // 10158F20 only creates local long/switch body components.
        if (s.note.side)
            return;
        if (s.note.judgment.kind == 1) {
            s.longStyle = selectLongNoteGraphic(graphic.color, graphic.top, graphic.side,
                                                graphic.presentationFlags);
            s.longState.active = true;
            s.longState.bodyVisible = false; // 1015BDE0; 1015A5E0 enables it later
            bind(1, graphic.side ? 16 : 15, s.longStyle.tailEffect); // 1015C1A0 allocation order
            bind(0, 30, "exp_loop", "gmexp_effect");
        } else if (s.note.judgment.kind == 4) {
            s.switchState.active = true;
            s.switchState.color = graphic.color;
            s.switchState.clipY = options.input.field.y(4); // default global12477E34 = 1098
            const auto &object = sheet.objects[s.object];
            int64_t previous = int64_t(object.start) + object.travel;
            const auto count = std::min(size_t(16), object.extraIndices.size());
            for (size_t i = 0; i < count; ++i) {
                const auto &extra = sheet.chart.extras.at(object.extraIndices[i]);
                // 101569E0 uses the sum of separately truncated extra tick fields.
                const int64_t end = int64_t(millisecondsToTicks(extra.timeMs)) +
                                    millisecondsToTicks(extra.durationMs);
                const int64_t duration = end - previous;
                if (duration < INT32_MIN || duration > INT32_MAX)
                    throw Error("original switch graphic duration overflow");
                SwitchGraphicSegment segment;
                segment.duration = int32_t(duration);
                segment.special = (extra.value & 1) != 0;
                segment.secondarySpecial = (extra.value & 2) != 0;
                // 10156950 collection belongs to replay association; current session is offline.
                s.switchState.segments.push_back(segment);
                bind(int(i), i % 2 ? 28 : 27, i % 2 ? "swich_long_body_off" : "swich_long_body_on");
                bind(16 + int(i), i % 2 ? 23 : 24, i % 2 ? "swich_on" : "swich_off");
                bind(32 + int(i), 33, "eff_justcollection");
                previous = end;
            }
            bind(48, 29, "long_tail_bg_switch");
        }
    }
    void updatePresentation(Slot &s) {
        if (s.longState.active) {
            const auto &f = s.frame;
            if (f.holdTrail) {
                s.longState.bodyVisible = true;
                updateLongNoteGraphic(s.longState, {f.x, f.y}, {f.endpointX, f.endpointY}, 1);
            } else
                updateLongNoteGraphicDirection(s.longState, {f.x, f.y}, s.position.delta);
            s.longState.tailScale = f.scale;
            s.longState.alpha = f.opacity;
            s.longDraws = drawLongNoteGraphic(s.longStyle, s.longState);
        } else if (s.switchState.active) {
            const auto &f = s.frame;
            auto &g = s.switchState;
            g.head = {f.x, f.y};
            g.trail = {f.trailX, f.trailY};
            g.velocity = s.position.delta;
            g.trailTicks = f.trailTicks;
            g.secondaryTrailTicks = f.secondaryTrailTicks;
            g.scale = f.scale*options.input.touchScale;
            g.alpha = f.opacity;
            g.held = s.note.judgment.held;
            updateSwitchLongGraphic(g);
            s.longDraws = drawSwitchLongGraphic(g);
        }
    }
    void presentationJudgment(Slot &s, const JudgmentResult &r) {
        // 10159E10 seeks all Switch body clips and the tail background
        // even when a successful boundary leaves the held bit unchanged.
        // KEEP (4) advances the replay cursor without seeking the movie.
        if (s.switchState.active && (r.reason == 5 || r.reason == 7 || r.reason == 8))
            s.graphicLabelTick = tick;
        if (!s.longState.active)
            return;
        // Original 10159E10 invokes BF30/BEE0 from the unnormalized reason.
        if ((r.reason == 3 && r.grade != 4) || r.reason == 7)
            s.longState.headEffect = s.longState.tailEffect = true;
        else if (r.reason == 8)
            s.longState.headEffect = s.longState.tailEffect = false;
    }
    Slot &create(size_t index, ChartRouteConfig config) {
        if (index >= sheet.objects.size())
            throw Error("stage link outside original sheet");
        Slot *slot = nullptr;
        for (auto *s : order)
            if (!s->frame.active) {
                slot = s;
                break;
            }
        if (!slot)
            throw Error("original 256-note pool exhausted");
        *slot = Slot{};
        auto &s = *slot;
        auto &n = s.note;
        auto &f = s.frame;
        const auto &o = sheet.objects[index];
        s.object = index;
        s.config = config;
        s.graphicLabelTick = tick;
        n.chartIndex = o.index;
        n.side = o.side;
        n.flags = o.source.flags;
        n.judgment.kind = o.attributes[3];
        n.judgment.style = 6;
        n.judgment.switchDirection = -1;
        n.judgment.contactId = config.specialCounter;
        n.judgment.switchCount = int(o.extraIndices.size());
        n.switchDurations = sheet.chart.switchDurations(index);
        n.touch.phase = 9999;
        n.touch.region = o.attributes[2];
        n.touch.side = o.side;
        n.touch.wide = o.wide;
        n.touch.widthMode = o.widthMode;
        n.touch.initialTiming = o.source.parameters[0];
        n.touch.fieldBottom = options.input.field.bottom;
        auto normal = timingWindows(options.input.timingMode, false),
             alt = timingWindows(options.input.timingMode, true);
        n.touch.windowStart = normal[7];
        n.touch.windowEnd = normal[0];
        n.touch.switchWindowStart = alt[7];
        int selector = o.attributes[2] == 1 ? (o.side ? 7 : 6) : (o.side ? 5 : 4);
        int line = options.input.field.y(unsigned(selector));
        n.touch.boundaryY = line - 108;
        n.touch.extendedBottom = line + 108;
        NoteInitialization init;
        s.createdTick = tick;
        init.tick = chartTick;
        init.chartStartTick = o.start;
        init.chartTravelTicks = o.travel;
        init.pathMode = config.side;
        init.pathDelay = config.pathKind;
        init.durationTicks =
            (o.attributes[3] == 1 || o.attributes[3] == 4) ? o.longDuration(sheet.chart) : 0;
        init.previousId = (o.source.flags & 8) ? int16_t(o.previous) : -1;
        initializeNote(n, f, init, [&](int16_t id) -> RuntimeNote * {
            auto *p = lookup(id);
            return p ? &p->note : nullptr;
        });
        f.x = config.start.x;
        f.y = config.start.y;
        s.position.rounded = config.start;
        s.position.position = {float(f.x), float(f.y)};
        if ((o.source.flags & 8) && o.previous != -1) {
            auto *previous = lookup(int16_t(o.previous));
            if (!previous)
                throw Error("original linked note has no active predecessor");
            s.copyMotion(*previous,false);
        } else {
            RouteSeedConfig seed;
            seed.start = config.start;
            seed.pathClass = config.pathClass;
            seed.side = config.side;
            seed.destination = config.destination;
            seed.direction = config.direction;
            s.routeInput = initializeRoute(seed, options.input.field);
            rebuild(s);
        }
        f.pathReady = s.config.pathKind == 6 || s.config.pathKind == 4;
        f.active = true;
        selectInitialState(n, f);
        if (n.flags & 0x10) {
            f.scale = .69999999f;
            f.opacity = 0;
        }
        NoteGraphicInput graphic;
        graphic.color = o.attributes[1];
        graphic.top = o.attributes[2];
        graphic.kind = o.attributes[3];
        graphic.side = o.side;
        graphic.special = int(o.source.links.size());
        graphic.destination = uint32_t(o.destination);
        graphic.routeFlags = uint32_t(o.directionFlags);
        graphic.widthMode = o.widthMode;
        graphic.flags = o.source.flags;
        s.graphic = selectNoteGraphic(graphic);
        initializePresentation(s, graphic);
        n.touch.x = f.x;
        n.touch.y = f.y;
        // 1015E750 marks both direct and judgment-linked launches.
        actors.objectFlags[index] = 1;
        ++createdCount;
        dirty = true;
        if (options.onNoteCreated)
            options.onNoteCreated(o.source.id, s.movieBindings);
        return s;
    }
    void launchSources() {
        while (initialCursor < sheet.initialObjects.size()) {
            auto index = sheet.initialObjects[initialCursor];
            const auto &o = sheet.objects[index];
            if (o.start < chartTick)
                throw Error("original source note launch tick was skipped");
            if (o.start > chartTick)
                break;
            ChartRouteConfig c;
            c.start = {launchX(o.launchLane, o.widthMode),
                       options.input.field.y(o.oppositeSide ? 3 : 2)};
            c.destination = o.routeDestination;
            c.side = o.side;
            c.noteVariant = o.attributes[2];
            c.parameter = 6;
            c.direction = -1;
            create(index, c);
            ++initialCursor;
        }
    }
    void launchLinks(Slot &parent, const SubmittedJudgment &r) {
        if (!r.scored)
            return;
        const auto links = sheet.objects[parent.object].source.links;
        for (auto link : links) {
            if (link == -1)
                break;
            if (link < 0 || size_t(link) >= actors.objectFlags.size())
                throw Error("original stage linked target invalid");
            if (actors.objectFlags[size_t(link)])
                continue;
            const auto &o = sheet.objects[size_t(link)];
            ChartRouteInput in;
            in.noteVariant = o.attributes[2];
            in.side = o.side;
            in.destination = o.routeDestination;
            in.direction = o.routeDirection;
            in.pathKind = pathKind(r.normalized.reason, o);
            in.parameter = r.original.grade;
            in.specialCounter = touch.state.lastSelectedId;
            in.previousTarget = parent.route.route.points[4];
            create(size_t(link), configureChartRoute(in));
        }
    }
    void attachReflec(Slot &s, const SheetObject &o) {
        // 10153BA0 cannot reuse an actor whose final particles are fading.
        for (unsigned i = 0; i < effects.size(); ++i) {
            auto &effect = effects[i];
            if (effect.active) continue;
            effect.active = s.attachedReflec = true;
            effect.owner = &s;
            effect.trail = {};
            effect.trail.index = i;
            effect.trail.side = unsigned(o.side);
            effect.trail.color = o.attributes[1];
            effect.trail.following = true;
            return;
        }
    }
    void updateReflecs() {
        for (auto &effect : effects) {
            if (!effect.active) continue;
            auto &trail = effect.trail;
            if (auto *s = effect.owner) {
                if (!s->frame.active || s->note.judgment.ended) {
                    effect.owner = nullptr;
                    s->attachedReflec = trail.following = false;
                } else {
                    trail.x = s->frame.x;
                    trail.y = s->frame.y;
                }
            }
            effect.active = trail.advance(random);
        }
    }
    void specialRoute(Slot &s, int32_t kind) {
        // 100A3340 and 1015A970 share the redirect for local and CPU launches.
        s.config.pathClass = kind == 2 ? 0 : 2 - (s.config.noteVariant != 0);
        s.config.overrideKind = kind;
        redirectRoute(s.routeInput, s.config, {s.frame.x, s.frame.y}, options.input.field);
        rebuild(s);
        s.position.suppressOnce = true;
        s.frame.pathReady = true;
        s.note.special = true;
        const auto &o = sheet.objects[s.object];
        // 1015A160 -> 10164DC0. Offline players share score effect 5.
        const auto sender = unsigned(o.oppositeSide);
        players[sender].consumeJustReflec();
        battle.applyEffect(5, sender, 0, 0, actors.mode == 6);
        attachReflec(s,o);
        // 10160620 upgrades the initiating local note. Sheet +12 is
        // the signed group from PLY +10, expanded by 1014A230.
        if (o.side && options.onJustReflec) options.onJustReflec(o.source.group);
        // 1015A7C0 copies each immediately preceding actor and writes
        // integer coordinates back to the new motion position.
        auto *previous = &s;
        for (auto *n = s.note.next; n; n = n->next) {
            Slot *linked = nullptr;
            for (auto *candidate : order)
                if (&candidate->note == n) {
                    linked = candidate;
                    break;
                }
            if (!linked)
                throw Error("active linked route missing from pool");
            linked->copyMotion(*previous,true);
            previous = linked;
        }
    }
    void sortNotes() {
        std::vector<StageOrderEntry> entries;
        for (size_t i = 0; i < order.size(); ++i)
            entries.push_back(
                {uint32_t(i), order[i]->frame.active, order[i]->note.judgment.relativeTick});
        sortStageOrder(entries);
        auto before = order;
        for (size_t i = 0; i < order.size(); ++i)
            order[i] = before[entries[i].identity];
        std::array<std::array<int, 2>, 2> counter{{{{0, 3}}, {{0, 3}}}};
        for (auto *s : order)
            if (s->frame.active) {
                auto &count = counter[s->note.touch.region == 1 ? 1 : 0][unsigned(s->note.side)];
                s->layer = std::clamp(count + (s->note.touch.region != 1) + 39, 39, 60);
                ++count;
            }
        dirty = false;
    }
    float bpmAt(int32_t at) const {
        float bpm = sheet.chart.bpm;
        // 0x1014A230 imports command type 3, wire offset +16, into the
        // ordered tempo list queried by 0x10148E80.
        for (const auto &command : sheet.chart.commands)
            if (command.type == 3) {
                if (millisecondsToTicks(command.timeMs) > at)
                    break;
                static_assert(sizeof(bpm) == sizeof(command.fields[2]));
                std::memcpy(&bpm, &command.fields[2], sizeof(bpm));
                if (!std::isfinite(bpm) || bpm <= 0)
                    throw Error("invalid original tempo command");
            }
        return bpm;
    }
    void updateDisplay() {
        for (auto &player : players) player.updateDisplay();
        updateScoreDisplay(battle);
    }
    void step(const std::vector<TouchPoint> &points, bool advanceChart = true) {
        ++tick;
        chartTick = nextChartTick;
        if (advanceChart) ++nextChartTick;
        const bool retiring = live && players[0].retired;
        continuousSound.beginFrame();
        if (!live) touch.advance(points, TouchInputConfig::stage(options.input.field));
        if (dirty)
            sortNotes();
        // 0x1015FC60: actor state update precedes judgments and source launches;
        // 0x101577D0/1015AC00 are the separate frame-end pass.
        for (auto *s : order)
            if (s->frame.active) {
                const auto &o = sheet.objects[s->object];
                NoteFrameContext c;
                c.tick = chartTick;
                c.chartStartTick = o.start;
                c.bpm = bpmAt(o.targetTick());
                c.field = options.input.field;
                c.noteDisplay = options.noteDisplay;
                const auto currentPath = [&] {
                    return NotePathState{s->config.pathKind,int(s->route.route.intermediateCount),
                                         s->config.overrideKind,s->routeInput.intermediates};
                };
                c.path = currentPath();
                const bool eligible = s->config.parameter == 0 && o.attributes[0] == 0;
                const auto redirect = [&](int32_t kind) {
                    specialRoute(*s, kind);
                    c.path = currentPath();
                };
                c.tryLocalReflec = [&] {
                    // 1015A9F0 uses note +216, even if another finger has since scored.
                    if (!eligible || players[unsigned(o.oppositeSide)].justReflec < 100)
                        return false;
                    const auto flick = touch.state.justReflec(s->note.judgment.contactId);
                    if (!flick) return false;
                    s->config.direction = flick->direction;
                    redirect(flick->kind);
                    return true;
                };
                c.specialRouteAvailable = [&] {
                    return eligible && s->config.pathKind >= 7 && s->config.pathKind <= 9;
                };
                c.buildSpecialRoute = [&] { redirect(s->config.pathKind == 9 ? 1 : 0); };
                c.initializeTopTimeline = [&] {
                    s->motion =
                        MotionTimeline::initialize(s->route.route, s->note.judgment.relativeTick,
                                                   s->route.route.intermediateCount);
                };
                c.holdPresentation = [this,s] {
                    if (options.noteDisplay == 1 && s->note.side == 1) return;
                    const auto &f = s->frame;
                    holdSparks.emit({f.x,f.y},{f.endpointX,f.endpointY},s->note.touch.phase,
                                    sheet.objects[s->object].attributes[1] != 0,random);
                };
                advanceNoteState(s->note, s->frame, s->position, s->motion, c);
                if (c.reflectionDestination >= 0 && options.onReflection)
                    options.onReflection(unsigned(s->note.side),unsigned(c.reflectionDestination));
            }
        // 1015FC60 calls the reserve actor update between note motion
        // and judgment dispatch. New particles advance on their birth tick.
        holdSparks.advance();
        for (size_t i = 0; i < order.size(); ++i) {
            auto *s = order[i];
            if (!s->frame.active)
                break;
            auto rules = options.input;
            rules.mode = options.inputModes[unsigned(s->note.side)];
            auto &score = scoring[unsigned(s->note.side)];
            score.scoringDisabled = retiring || actors.scoringDisabled;
            auto *cpu = rules.mode == 3 && (live || s->note.side) ? &actors.cpus[unsigned(s->note.side)] : nullptr;
            auto result = evaluateNote(s->note,touch.state,rules,battle,players[unsigned(s->note.side)],
                                       score,cpu,&random);
            continuousSound.observe(s->note.side, s->note.judgment.kind, s->note.judgment.held);
            if (result) {
                presentationJudgment(*s, result->original);
                if (options.onJudgment) {
                    const auto &n = s->note;
                    SessionJudgmentEvent event{tick,int32_t(s->object),n.side,n.judgment.kind,
                                               n.judgment.relativeTick,*result,n.judgment.switchDirection,
                                               n.judgment.replayCursor,{}};
                    if (result->scored && (result->original.grade != 4 || n.specialPenalty))
                        event.visual = JudgmentVisual::resolve(rules.field,unsigned(n.side),
                            n.touch.region == 1,n.judgment.kind,result->original.grade,s->frame.x,s->position);
                    options.onJudgment(event);
                }
                launchLinks(*s, *result);
                dirty = dirty || score.dirty;
                score.dirty = false;
            }
            if (s->graphicHeld != s->note.judgment.held) {
                s->graphicHeld = s->note.judgment.held;
                s->graphicLabelTick = tick;
            }
        }
        continuousSound.endFrame();
        launchSources();
        for (auto *s : order)
            if (s->frame.active) {
                // 1015AC00 exports current geometry before motion/frame counters advance.
                updatePresentation(*s);
                if (s->frame.phase != NotePhase::exit)
                    s->motion.advance();
                const bool expired = finishNoteFrame(s->note, s->frame);
                // 1015AC00 chooses swich_on/off by original note+372.
                if (s->note.judgment.kind == 4) {
                    if (s->note.judgment.switchDirection == 0)
                        s->graphic.style = 7;
                    else if (s->note.judgment.switchDirection == 1)
                        s->graphic.style = 8;
                }
                if (expired) {
                    if (options.onNoteReleased)
                        options.onNoteReleased(sheet.objects[s->object].source.id);
                    if (s->note.previous)
                        s->note.previous->next = nullptr;
                    if (s->note.next) {
                        s->note.next->previous = nullptr;
                        s->note.next->touch.inputBlocked = true;
                    }
                    s->note.previous = s->note.next = nullptr;
                    s->frame.active = false;
                    dirty = true;
                }
            }
        if (options.onStagePanel) options.onStagePanel();
        updateReflecs();
        // 1015FC60 calls virtual +96 before 10163CE0, independently
        // of whether a CPU note was judged or stage audio is muted.
        rivalSoundKind = retiring ? 6 : sheet.takeRivalSound(chartTick,rivalSoundCursor);
        bool any = false;
        for (auto *s : order)
            any = any || s->frame.active;
        // A live scene evaluates its remaining presentation and peer
        // conditions after the clock increment. Offline audits drain all actors.
        const bool stage = live && actors.mode != 6;
        const auto clock = stage ? nextChartTick : chartTick;
        complete = clock >= options.endTick &&
                   ((createdCount >= int(sheet.objects.size()) && (stage || !any)) ||
                    clock >= millisecondsToTicks(sheet.chart.durationMs) + 660);
    }
};
StageSession::StageSession(MusicSheet s, SessionOptions o)
    : impl(std::make_unique<Impl>(std::move(s), std::move(o))) {}
StageSession::StageSession(MusicSheet sheet,SessionOptions options,SessionActors &actors,OriginalRandom &stream)
    : impl(std::make_unique<Impl>(std::move(sheet),std::move(options),&actors,&stream)) {}
void StageSession::advanceLiveTick(int32_t chartTick, std::array<int32_t,2> modes, TouchState &contacts,
                                   bool advanceChart) {
    // Keep delivering the original ticks while the panel or peer is
    // pending. The scene owner closes the live session at 1015EA10.
    if (!impl->live || chartTick != impl->nextChartTick)
        throw Error("Unexpected live stage tick");
    impl->options.inputModes = modes;
    impl->touch.state = contacts;
    impl->step({},advanceChart);
    // 1015FB80 retains the chart and panel callbacks but omits 10164FC0.
    if (!impl->players[0].retired) impl->updateDisplay();
    contacts = impl->touch.state;
    if (impl->options.onPresentationFrame) impl->options.onPresentationFrame(snapshot());
}
StageSession::~StageSession() = default;
StageSession::StageSession(StageSession &&) noexcept = default;
StageSession &StageSession::operator=(StageSession &&) noexcept = default;
void StageSession::advanceToTick(int32_t target, const std::vector<TouchPoint> &points) {
    if (impl->live) throw Error("Live sessions require associated input");
    if (!impl->failure.empty())
        throw Error(impl->failure);
    if (target < impl->tick)
        throw Error("original stage clock cannot move backwards");
    try {
        while (impl->tick < target && !impl->complete) {
            impl->step(points);
            impl->updateDisplay(); // Original manager update follows actor updates.
            if (impl->options.onPresentationFrame)
                impl->options.onPresentationFrame(snapshot());
        }
    } catch (const std::exception &e) {
        std::ostringstream message;
        message << "tick " << impl->tick << ": " << e.what();
        impl->failure = message.str();
        throw Error(impl->failure);
    }
}
void StageSession::cancelTouches() {
    impl->touch.reset();
}
SessionSnapshot StageSession::snapshot() const {
    SessionSnapshot out;
    out.tick = impl->tick;
    out.chartTick = impl->chartTick;
    out.complete = impl->complete;
    out.holdSoundActive = impl->continuousSound.active();
    out.rivalSoundKind = impl->rivalSoundKind;
    out.rivalSoundCursor = impl->rivalSoundCursor;
    out.created = impl->createdCount;
    out.players = impl->players;
    out.battle = impl->battle;
    out.effects.classic = impl->options.classicMarkers;
    for (const auto &effect : impl->effects)
        if (effect.active) out.trails.push_back(effect.trail);
    for (unsigned i = 0; i < impl->holdSparks.extent; ++i) {
        const auto &spark = impl->holdSparks.slots[i];
        if (spark.active) out.holdSparks.push_back(spark);
    }
    out.failure = impl->failure;
    out.processed = impl->scoring[0].processed + impl->scoring[1].processed;
    for (auto *s : impl->order)
        if (s->frame.active) {
            SessionNoteView v;
            v.object = impl->sheet.objects[s->object].source.id;
            v.side = s->note.side;
            v.kind = s->note.judgment.kind;
            v.x = s->frame.x;
            v.y = s->frame.y;
            v.relativeTick = s->note.judgment.relativeTick;
            v.createdTick = s->createdTick;
            v.movieLabelTick = s->graphicLabelTick;
            v.lifetimeTicks = impl->tick - v.createdTick;
            v.scale = s->frame.scale;
            v.opacity = s->frame.opacity;
            v.held = s->note.judgment.held;
            v.special = s->note.special;
            v.longGraphic = s->longDraws;
            v.movieBindings = s->movieBindings;
            const float direction = float(double(float(std::atan2(-1.0, 0.0))) -
                                          double(float(std::atan2(-double(s->position.delta.y),
                                                                  double(s->position.delta.x)))));
            v.direction = direction;
            const auto scale = impl->options.input.touchScale;
            // 10159520 keeps the opponent actor alive but omits its head draw.
            if (!v.side || impl->options.noteDisplay != 1)
                v.graphic = drawNoteGraphic(s->graphic, v.x, v.y, direction, v.scale, v.opacity,
                                            scale, s->layer, v.held);
            const auto &source = impl->sheet.objects[s->object];
            // 1015AC00 clears the two marker flags on the Switch head
            // once the first boundary has selected a segment.
            if (v.kind == 4 && s->note.judgment.segmentIndex >= 0)
                v.graphic.needsSpecialOverlay = false;
            const auto color = unsigned(source.attributes[1]);
            if (v.graphic.needsSpecialOverlay)
                out.effects.head(s->graphic.secondaryOverlay ? 1+color : 0,v.x,v.y,
                                 v.scale*scale,v.opacity,v.relativeTick);
            // 10158A60 publishes both endpoints and the product of their opacities.
            if ((!v.side || !impl->options.noteDisplay) && s->note.next &&
                (s->note.flags & 8) && source.next >= 0) {
                const auto *next = impl->lookup(int16_t(source.next));
                if (next && s->note.next == &next->note)
                    out.effects.chain(color,v.x,v.y,next->frame.x,next->frame.y,
                                      v.opacity*next->frame.opacity);
            }
            if (!v.graphic.movie.empty())
                out.unsupportedPresentation.push_back("AFP movie: " + v.graphic.movie);
            if (s->attachedReflec) {
                v.reflec = ReflecEffectView::follow(unsigned(v.side), source.attributes[2] == 1,
                                                     s->position.delta);
            }
            out.notes.push_back(std::move(v));
        }
    // The note pool draws the head actors before the secondary actor list.
    for (const auto &note : out.notes)
        for (const auto &part : note.longGraphic.overlays)
            out.effects.marker(unsigned(part.category),part.x,part.y,part.scale,part.alpha);
    std::sort(out.unsupportedPresentation.begin(), out.unsupportedPresentation.end());
    out.unsupportedPresentation.erase(
        std::unique(out.unsupportedPresentation.begin(), out.unsupportedPresentation.end()),
        out.unsupportedPresentation.end());
    return out;
}
} // namespace rb
