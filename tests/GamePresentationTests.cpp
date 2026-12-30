#include "rb/GamePresentation.hpp"
#include "rb/OriginalAfpMoviePool.hpp"
#include <cstring>
#include "rb/StageScoreInitialization.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <set>
using namespace rb;
namespace {
void checkReflecMovies(const std::filesystem::path &root) {
    AfpPackage objects(readFile((root/"data/graphics_rb6/gmobject.ifs").string()));
    OriginalAfpMoviePool pool;
    GamePresentation presenter([&](const std::string &name) -> const AfpPackage & {
        if (name != "gmobject") throw Error("Unexpected Just Reflec package");
        return objects;
    },pool,{1,0,0,0});
    SessionSnapshot frame;
    unsigned frames = 0, draws = 0;
    for (unsigned side : {0u,1u}) {
        for (bool top : {false,true}) {
            const unsigned body = 17+side+2*top, head = 21+side;
            const std::string texture = top ? "ef_jr_b_00" : "ef_jr_a_00";
            presenter.noteCreated(1,{});
            frame.notes.resize(1);
            auto &note = frame.notes.front();
            note.object = 1;
            note.side = int(side);
            note.x = 256;
            note.y = 512;
            note.reflec = ReflecEffectView::follow(side,top,{0,-1});
            const int start = frame.tick;
            for (int elapsed = 0; elapsed < 125; ++elapsed,++frame.tick) {
                presenter.advance(frame);
                const auto result = presenter.noteFrame(frame);
                if (!result.unresolved.empty() || result.sprites.size() != 5)
                    throw Error("Just Reflec display list mismatch");
                if (elapsed%124 == 0 && result.sprites[0].texture != texture)
                    throw Error("Just Reflec animation did not restart");
                for (const auto &sprite : result.sprites)
                    if (sprite.layer != 36 || sprite.blend != 8 || sprite.package != "gmobject")
                        throw Error("Just Reflec layer mismatch");
                for (auto id : {body,head}) {
                    const auto &state = pool.state(id,0);
                    if (!state.visible || !state.layerPlaying || state.labelTick != start)
                        throw Error("Incorrect Just Reflec playback clock");
                }
                ++frames;
                draws += unsigned(result.sprites.size());
            }
            note.reflec.reset();
            presenter.advance(frame);
            if (!presenter.noteFrame(frame).sprites.empty())
                throw Error("Just Reflec movie survived judgment");
            for (auto id : {body,head}) {
                const auto slot = pool.acquire(id);
                if (!slot || *slot || pool.state(id,*slot).visible)
                    throw Error("Just Reflec movie was not returned on judgment");
                pool.release(id,*slot);
            }
            presenter.noteReleased(1);
            ++frame.tick;
        }
    }
    // A detached trail stays on layer 63 without either of the launch movies.
    frame.notes.clear();
    frame.trails.emplace_back();
    auto &trail = frame.trails.front();
    trail.index = 5;
    trail.particles[31] = {320,500,80,4};
    std::vector<SpriteDraw> sprites(192);
    presenter.advance(frame);
    const auto residual = presenter.noteFrame(frame,&sprites);
    if (residual.sprites.size() != 1 || residual.sprites[0].blend != 8 ||
        residual.sprites[0].layer != 63 || residual.sprites[0].alpha != .8f ||
        sprites[191].name != "eff_just_blue_01" || sprites[191].x != 320 || sprites[191].y != 500)
        throw Error("Incorrect detached Just Reflec sprite");
    frame.trails.clear();
    ++frame.tick;
    presenter.advance(frame);
    if (!presenter.noteFrame(frame,&sprites).sprites.empty() || sprites[191].alpha)
        throw Error("Stale Just Reflec particle after drain");
    ++frame.tick;
    // 1015B9D0 emits centered red and blue additive particles at 25%.
    frame.holdSparks.resize(3);
    for (unsigned i = 0; i < 3; ++i) {
        auto &p = frame.holdSparks[i];
        p.slot = i;
        p.position = {i == 2 ? INT32_MIN : 120+int(i)*256,720};
        p.blue = i != 0;
        p.opacity = .25f;
        p.active = true;
    }
    presenter.advance(frame);
    const auto sparks = presenter.noteFrame(frame);
    if (sparks.sprites.size() != 2) throw Error("Unexpected hold spark count");
    for (unsigned i = 0; i < 2; ++i) {
        const auto &d = sparks.sprites[i];
        if (d.layer != 63 || d.blend != 8 || d.alpha != .25f ||
            d.texture != (i ? "eff_just_blue_00" : "eff_just_red_00") ||
            (d.quad[0].x+d.quad[3].x)*.5f != frame.holdSparks[i].position.x ||
            (d.quad[0].y+d.quad[3].y)*.5f != 720)
            throw Error("Incorrect hold spark texture or transform");
    }
    frame.holdSparks.clear();
    ++frame.tick;
    // Six effect actors share five movies of each type. The seventh
    // request cannot attach an actor or start playing later on its own.
    frame.notes.resize(7);
    for (unsigned i = 0; i < frame.notes.size(); ++i) {
        auto &note = frame.notes[i];
        presenter.noteCreated(int(i),{});
        note.object = int(i);
        note.reflec = ReflecEffectView::follow(0,false,{0,-1});
    }
    presenter.advance(frame);
    const auto full = presenter.noteFrame(frame);
    if (full.sprites.size() != 25 || full.unresolved.size() != 3)
        throw Error("Just Reflec pool limit mismatch");
    ++frame.tick;
    presenter.noteReleased(0);
    frame.notes.erase(frame.notes.begin());
    presenter.advance(frame);
    if (presenter.noteFrame(frame).sprites.size() != 20)
        throw Error("A rejected Just Reflec restarted on a later frame");
    for (const auto &note : frame.notes) presenter.noteReleased(note.object);
    std::cout << "PASS Just Reflec movies " << frames << " frames, " << draws << " draws\n";
}
} // namespace
int main(int argc, char **argv) {
    try {
        if (argc == 3 && std::string(argv[1]) == "--reflec-movies") {
            checkReflecMovies(argv[2]);
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--reflec-trail") {
            OriginalRandom rng;
            ReflecTrail trail;
            unsigned frames;
            while (std::cin >> frames >> trail.color >> rng.words[0] >> rng.words[1]
                            >> rng.words[2] >> rng.words[3]) {
                for (unsigned tick = 0; tick < frames+30; ++tick) {
                    trail.following = tick < frames;
                    trail.x = 128+int(tick);
                    trail.y = 1100-int(tick)*5;
                    const auto active = trail.advance(rng);
                    std::cout << active << ' ' << trail.phase;
                    for (auto word : rng.words) std::cout << ' ' << word;
                    for (unsigned i = 0; i < trail.particles.size(); ++i) {
                        const auto &p = trail.particles[i];
                        if (p.opacity)
                            std::cout << ' ' << i << ' ' << p.x << ' ' << p.y << ' '
                                      << p.texture << ' ' << p.opacity;
                    }
                    std::cout << '\n';
                }
                trail = {};
            }
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--reflec-motion") {
            unsigned side, top;
            MotionVector delta;
            while (std::cin >> side >> top >> delta.x >> delta.y) {
                const auto view = ReflecEffectView::follow(side,top == 1,delta);
                uint32_t bits;
                std::memcpy(&bits,&view.angle,sizeof(bits));
                std::cout << view.bodyPool << ' ' << view.headPool << ' ' << bits << '\n';
            }
            return 0;
        }
        auto rng = OriginalRandom::seeded(19);
        auto reference = rng;
        ReflecTrail trail;
        trail.following = true;
        trail.x = 300;
        trail.y = 500;
        trail.color = 1;
        if (!trail.advance(rng) || rng.words != reference.words)
            throw Error("Early Just Reflec particle");
        for (int i = 0; i < 3; ++i) reference.next();
        if (!trail.advance(rng) || rng.words != reference.words || trail.particles[0].opacity != 80 ||
            trail.particles[0].texture < 3 || trail.particles[0].texture > 5)
            throw Error("Incorrect Just Reflec particle launch");
        trail.following = false;
        for (int i = 1; i <= 27; ++i)
            if (trail.advance(rng) != (i < 27) || trail.particles[0].opacity != std::max(0,80-3*i) ||
                rng.words != reference.words)
                throw Error("Incorrect Just Reflec particle fade");
        const auto straight = ReflecEffectView::follow(1,false,{0,-3});
        const auto top = ReflecEffectView::follow(0,true,{0,1});
        if (straight.bodyPool != 18 || straight.headPool != 22 || straight.angle != 0 ||
            top.bodyPool != 19 || top.headPool != 21 || std::abs(top.angle-3.14159265f) > 1e-6f)
            throw Error("Just Reflec motion or layer selection mismatch");
        auto q = originalSpriteQuad(92, 312, 384, 900, 0, 1, .5f, .5f, 0);
        if (q[0].x != 338 || q[0].y != 1056 || q[2].y != 900)
            throw Error("original body alignment");
        q = originalSpriteQuad(72, 72, 100, 200, 0, 2, 1, .5f, .5f);
        if (q[0].x != 28 || q[0].y != 236 || q[3].x != 172 || q[3].y != 164)
            throw Error("original nonuniform quad");
        GamePresentation invalid("no-resources-required", 0);
        invalid.noteCreated(1, {});
        invalid.noteReleased(1);
        bool rejected = false;
        try {
            invalid.noteReleased(1);
        } catch (const Error &) {
            rejected = true;
        }
        if (!rejected)
            throw Error("presenter accepted duplicate release");
        if (argc > 1) {
            const std::filesystem::path root = argv[1];
            auto songs = readCatalog(readFile((root / "modules/reflecbeat.dll").string()));
            unsigned limit = argc > 2 ? unsigned(std::stoul(argv[2])) : 3, charts = 0;
            const std::string filter = argc > 3 ? argv[3] : "";
            const unsigned stride = argc > 4 ? unsigned(std::stoul(argv[4])) : 30;
            if (!limit || !stride)
                throw Error("presentation audit limit/stride must be positive");
            uint64_t frames = 0, draws = 0;
            std::array<uint64_t, 5> kinds{};
            std::set<std::string> resources, unresolved;
            const auto report = [&] {
                std::cout << "Presentation: " << charts << " songs, " << frames
                          << " sampled frames, " << draws << " draws, " << resources.size()
                          << " original bitmaps\n";
                std::cout << "Object kinds:";
                for (auto n : kinds)
                    std::cout << ' ' << n;
                std::cout << '\n';
                for (const auto &s : unresolved)
                    std::cout << "UNRESOLVED " << s << '\n';
            };
            for (const auto &song : songs)
                for (unsigned d = 0; d < 4; ++d) {
                    const auto path = root / song.chartPath(d);
                    if (!std::filesystem::exists(path))
                        continue;
                    if (path.filename().string().find(filter) == std::string::npos ||
                        song.levels[d] <= 0 || song.levels[d] >= 128)
                        continue;
                    SheetOptions so;
                    so.difficulty = int(d);
                    so.unequalSidesAllowed = true;
                    auto sheet = MusicSheet::load(Chart::parse(readFile(path.string())), so);
                    sheet.prepare();
                    for (const auto &o : sheet.objects)
                        if (o.attributes[3] >= 0 && o.attributes[3] < int(kinds.size()))
                            ++kinds[unsigned(o.attributes[3])];
                    GamePresentation presenter(root.string(), d);
                    const auto prepared = presenter.prepareStageBitmaps();
                    if (prepared.empty()) throw Error("stage preparation did not load original textures");
                    uint64_t preparedBytes = 0;
                    for (const auto &entry : prepared) {
                        const auto &image = presenter.bitmap(entry.first, entry.second);
                        preparedBytes += image.bgra.size();
                    }
                    if (preparedBytes > 128 * 1024 * 1024)
                        throw Error("prepared original textures exceed memory budget");
                    std::cout << "Prepared " << prepared.size() << " original textures / " << preparedBytes << " decoded bytes\n";
                    SessionOptions options;
                    options.inputModes = {1, 3};
                    options.initialBattle = initializeStageScore(
                        StageScoreInitialization::offline(sheet, song.levels[d]));
                    options.onNoteCreated = [&](int32_t id, const auto &bindings) {
                        presenter.noteCreated(id, bindings);
                    };
                    options.onNoteReleased = [&](int32_t id) { presenter.noteReleased(id); };
                    options.onPresentationFrame = [&](const SessionSnapshot &s) {
                        presenter.advance(s);
                        if (s.tick == -150 || s.tick % int32_t(stride) == 0) {
                            auto frame = presenter.frame(s);
                            unsigned labels = 0;
                            for (const auto &draw : frame.sprites)
                                if (draw.identity.rfind("stage-label:", 0) == 0) {
                                    if (draw.package != "gmparts" || draw.layer != 76)
                                        throw Error("original score label package/layer mismatch");
                                    ++labels;
                                }
                            if (labels != 2)
                                throw Error("original score labels missing from integrated frame");
                            ++frames;
                            draws += frame.sprites.size();
                            for (const auto &draw : frame.sprites) {
                                const auto &b = presenter.bitmap(draw.package, draw.texture);
                                if (b.bgra.empty())
                                    throw Error("presenter bitmap empty");
                                resources.insert(draw.package + "/" + draw.texture);
                            }
                            unresolved.insert(frame.unresolved.begin(), frame.unresolved.end());
                        }
                    };
                    const auto end = millisecondsToTicks(sheet.chart.durationMs) + 661;
                    StageSession stage(std::move(sheet), options);
                    stage.advanceToTick(end, {});
                    if (!stage.snapshot().complete)
                        throw Error("presentation stage did not complete");
                    std::cout << path.filename().string() << " presentation passed\n";
                    if (++charts >= limit) {
                        report();
                        return 0;
                    }
                }
            if (!charts)
                throw Error("no original charts matched presentation audit");
            report();
            return 0;
        }
        std::cout << "PASS GamePresentation alignment, nonuniform scale and lifecycle checks\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
