#include "rb/Assets.hpp"
#include "rb/GamePresentation.hpp"
#include "rb/OriginalAfpMoviePool.hpp"
#include "rb/OriginalCabinet.hpp"
#include "rb/OriginalCabinetInput.hpp"
#include "rb/StageScoreInitialization.hpp"
#include "rb/StageSession.hpp"
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <map>
#include <set>
#include <cstring>
#include <numeric>

namespace {
using namespace rb;
namespace fs = std::filesystem;

void check(bool ok, int line) {
    if (!ok) throw Error("Switch session assertion at line " + std::to_string(line));
}
#define CHECK(value) check(bool(value),__LINE__)

struct Event {
    int tick, grade, reason, direction, cursor;
    int seek = -1, lit = -1;
};

// The two sides have identical one-second segments. Only the local side
// takes manual input. The remote actor never supplies a local press.
std::vector<Event> exercise(unsigned count, const std::string &samples, const fs::path &root = {}) {
    CHECK(count > 0 && count <= 16);
    Chart chart;
    chart.version = 20;
    chart.bpm = 120;
    chart.durationMs = 20000;
    for (int16_t side : {0,1}) {
        ChartObject source;
        source.id = side;
        source.group = -1;
        source.travelMs = 1000;
        source.flags = 16;
        source.attributes[1] = uint8_t(side);
        source.attributes[3] = 4;
        chart.objects.push_back(source);
        for (unsigned i = 0; i < count; ++i)
            chart.extras.push_back({side,0,1000+int(i)*1000,1000,0});
    }
    auto sheet = MusicSheet::load(std::move(chart),{});
    sheet.prepare();
    SessionOptions options;
    options.inputModes = {0,1};
    options.input.supplemental = true;
    options.initialBattle = initializeStageScore(StageScoreInitialization::offline(sheet,1));
    std::map<std::string,std::unique_ptr<AfpPackage>> packages;
    OriginalAfpMoviePool pool;
    std::unique_ptr<GamePresentation> presenter;
    if (!root.empty()) {
        presenter = std::make_unique<GamePresentation>([&](const std::string &name) -> const AfpPackage & {
            auto &package = packages[name];
            if (!package)
                package = std::make_unique<AfpPackage>(readFile((root/"data/graphics_rb6"/(name+".ifs")).string()));
            return *package;
        },pool);
        options.onNoteCreated = [&](int id,const auto &bindings) { presenter->noteCreated(id,bindings); };
        options.onNoteReleased = [&](int id) { presenter->noteReleased(id); };
    }
    std::vector<Event> events;
    int lastSeek = 0;
    bool lit = false;
    options.onJudgment = [&](const SessionJudgmentEvent &e) {
        if (e.side) return;
        const auto &r = e.result.original;
        CHECK(e.kind == 4);
        if (r.reason == 5 || r.reason == 7 || r.reason == 8) {
            lastSeek = e.tick;
            lit = r.reason == 7 || (r.reason == 5 && r.grade != 4);
        }
        events.push_back({e.tick,r.grade,r.reason,e.switchDirection,e.replayCursor});
    };
    options.onPresentationFrame = [&](const SessionSnapshot &s) {
        if (presenter) presenter->advance(s);
        for (const auto &note : s.notes) {
            if (note.side) continue;
            CHECK(note.movieLabelTick == lastSeek && note.held == lit);
            if (!events.empty() && events.back().tick == s.tick) {
                events.back().seek = note.movieLabelTick;
                events.back().lit = note.held;
            }
            if (!presenter) continue;
            // All body instances, including hidden segments, seek in the same pass.
            for (unsigned i = 0; i <= count; ++i) {
                const auto &movie = i == count ? pool.state(29,0) : pool.state(27+i%2,i/2);
                CHECK(movie.labelTick == lastSeek && movie.label == (lit ? "on" : "off"));
            }
            if (s.tick >= 60 && !events.empty() && events.back().tick == s.tick)
                CHECK(!presenter->noteFrame(s).sprites.empty());
        }
    };
    StageSession session(std::move(sheet),options);
    session.advanceToTick(59,{});
    int tick = 60;
    for (const char c : samples) {
        CHECK(c == '0' || c == '1');
        if (c == '1') session.advanceToTick(tick,{{96,1098}});
        else session.advanceToTick(tick,{});
        ++tick;
    }
    session.advanceToTick(1100,{});
    const auto end = session.snapshot();
    CHECK(end.complete && end.notes.empty() && end.processed == int(2*(1+count*5)));
    if (presenter) {
        for (unsigned i = 0; i <= count; ++i) {
            const auto &movie = i == count ? pool.state(29,0) : pool.state(27+i%2,i/2);
            CHECK(!movie.visible);
        }
    }
    return events;
}

void directed() {
    for (unsigned count : {3u,4u}) {
        std::string samples;
        for (unsigned i = 0; i <= count; ++i) samples.append(60,i%2 ? '0' : '1');
        auto events = exercise(count,samples);
        CHECK(events.size() == 1+count*5);
        for (unsigned i = 0; i < events.size(); ++i) {
            const auto &e = events[i];
            CHECK(e.cursor == int(i) && e.direction == int((i/5)%2));
            CHECK(e.reason == (i%5 ? 4 : 5) && e.grade == (i%5 ? 3 : 0));
            if (i+1 < events.size()) CHECK(e.seek == 60*int(i/5+1) && e.lit == 1);
        }
    }
    auto miss = exercise(3,std::string(220,'0'));
    CHECK(miss.front().grade == 4 && miss.front().tick == 70 && miss.front().lit == 0);
    auto drop = exercise(3,"1"+std::string(15,'0')+std::string(44,'1')+std::string(60,'0')+std::string(70,'1'));
    CHECK(std::any_of(drop.begin(),drop.end(),[](const auto &e) { return e.reason == 8 && e.lit == 0; }));
    CHECK(std::any_of(drop.begin(),drop.end(),[](const auto &e) { return e.reason == 7 && e.lit == 1; }));
    std::cout << "PASS Switch press, release, re-entry, interruption and repeated body label seeks\n";
}

// Exercise the full original charts. Only Switch targets are scripted, so
// nearby ordinary objects may legitimately select a press first.
struct Totals {
    unsigned runs = 0, objects = 0, segments = 0, holds = 0, releases = 0;
    unsigned presses = 0, earlyEnds = 0, interrupted = 0, sustainMisses = 0;
    std::array<unsigned,5> boundaryGrades{};
};
struct Edge {
    size_t index;
    bool down;
};
struct Observed {
    unsigned boundaries = 0, sustain = 0, scored = 0;
    size_t expectedBoundaries = 0;
    int previous = -1;
    bool ended = false;
};

void play(const Chart &chart,unsigned difficulty,unsigned level,int side,Totals &totals) {
    SheetOptions so;
    so.localChartSide = side;
    so.difficulty = int(difficulty);
    so.unequalSidesAllowed = true;
    auto sheet = MusicSheet::load(chart,so);
    sheet.prepare();
    std::map<int,std::vector<Edge>> timeline;
    std::map<size_t,Observed> observed;
    for (size_t i = 0; i < sheet.objects.size(); ++i) {
        const auto &o = sheet.objects[i];
        if (o.side || o.attributes[3] != 4) continue;
        auto &expected = observed[i];
        expected.expectedBoundaries = o.extraIndices.size()+1;
        CHECK(!o.extraIndices.empty());
        timeline[o.targetTick()].push_back({i,true});
        bool down = true;
        int tick = o.targetTick();
        for (auto index : o.extraIndices) {
            const auto &part = chart.extras.at(index);
            const auto end = int64_t(part.timeMs)+part.durationMs;
            CHECK(end >= INT32_MIN && end <= INT32_MAX);
            tick = millisecondsToTicks(int32_t(end));
            down = !down;
            timeline[tick].push_back({i,down});
            ++totals.segments;
        }
        if (down) timeline[tick+1].push_back({i,false});
    }
    CHECK(!observed.empty());
    ++totals.runs;
    totals.objects += unsigned(observed.size());
    SessionOptions options;
    options.inputModes = {0,3};
    options.input.supplemental = true;
    options.initialBattle = initializeStageScore(StageScoreInitialization::offline(sheet,level));
    options.onJudgment = [&](const SessionJudgmentEvent &e) {
        if (e.side || e.kind != 4) return;
        auto &o = observed.at(size_t(e.object));
        const auto r = e.result.original;
        CHECK(!o.ended && o.previous < e.tick);
        o.previous = e.tick;
        if (r.reason == 5) {
            CHECK(e.result.scored && e.switchDirection == int(o.boundaries%2));
            ++totals.boundaryGrades.at(size_t(r.grade));
            ++o.boundaries;
            o.ended = o.boundaries == o.expectedBoundaries;
        } else {
            CHECK(r.reason == 4 || r.reason == 7 || r.reason == 8);
            if (r.reason != 4) ++totals.interrupted;
            if (e.result.scored) {
                CHECK(e.result.normalized.reason == 4);
                ++o.sustain;
                ++totals.holds;
                if (r.grade == 4) ++totals.sustainMisses;
            }
        }
        if (e.result.scored) ++o.scored;
        CHECK(e.result.counted == e.result.scored);
        CHECK(uint8_t(e.replayCursor) == uint8_t(o.scored-1));
    };
    StageSession session(std::move(sheet),options);
    CabinetControls controls;
    controls.enableNativeInput();
    controls.setSurfaceActive(true);
    std::array<uint8_t,OriginalCabinet::size> cabinet{};
    OriginalCabinet::defaults({cabinet.data(),cabinet.size()},0);
    std::array<int32_t,8> endpoints{};
    std::memcpy(endpoints.data(),cabinet.data()+212,32);
    const auto calibration = OriginalCabinetInput::Calibration::fromCabinet(endpoints);
    std::set<size_t> pressed;
    std::vector<TouchPoint> points;
    for (const auto &[tick,edges] : timeline) {
        session.advanceToTick(tick-1,points);
        const auto snapshot = session.snapshot();
        for (const auto &edge : edges) {
            if (edge.down) continue;
            if (pressed.erase(edge.index)) {
                CHECK(controls.endContact(uint32_t(edge.index+1)));
                ++totals.releases;
            }
        }
        for (const auto &edge : edges) {
            if (!edge.down) continue;
            const auto &o = observed.at(edge.index);
            if (o.ended) {
                // A competing press in the boundary window may already
                // have completed this object. There is no longer a head.
                CHECK(o.previous < tick && tick-o.previous <= 9);
                ++totals.earlyEnds;
                continue;
            }
            const auto &source = chart.objects.at(edge.index);
            auto head = std::find_if(snapshot.notes.begin(),snapshot.notes.end(),[&](const auto &v) {
                return v.object == source.id;
            });
            CHECK(head != snapshot.notes.end() && !head->side && head->kind == 4);
            CHECK(pressed.insert(edge.index).second);
            CHECK(controls.beginContact(uint32_t(edge.index+1),head->x,head->y));
            ++totals.presses;
        }
        auto sample = controls.sample();
        points.clear();
        for (auto &p : sample.contacts) {
            if (!p.active) continue;
            calibration.apply(p);
            points.push_back({p.x,p.y});
        }
        CHECK(points.size() == pressed.size());
    }
    CHECK(pressed.empty() && !controls.nativeState().contacts);
    controls.retire();
    session.advanceToTick(millisecondsToTicks(chart.durationMs)+661,{});
    const auto last = session.snapshot();
    CHECK(last.complete && last.notes.empty() && last.created == int(chart.objects.size()));
    for (const auto &[index,o] : observed) {
        CHECK(o.ended && o.sustain == unsigned(chart.additionalTicks(index)));
        CHECK(o.scored == o.boundaries+o.sustain);
    }
}

void catalog(const fs::path &root, bool timings) {
    const auto songs = readCatalog(readFile((root/"modules/reflecbeat.dll").string()));
    Totals totals;
    unsigned charts = 0, selected = 0;
    for (size_t i = 0; i < songs.size(); ++i) {
        for (unsigned d = 0; d < 4; ++d) {
            const auto path = root/songs[i].chartPath(d);
            if (!fs::exists(path)) continue;
            ++charts;
            auto chart = Chart::parse(readFile(path.string()));
            if (std::none_of(chart.objects.begin(),chart.objects.end(),
                             [](const auto &o) { return o.attributes[3]==4; })) continue;
            ++selected;
            if (timings) {
                for (size_t j = 0; j < chart.objects.size(); ++j) {
                    const auto &o = chart.objects[j];
                    if (o.attributes[3] != 4) continue;
                    const auto durations = chart.switchDurations(j);
                    std::cout << o.startTick() << ' ' << o.travelTicks() << ' ' << durations.size();
                    size_t part = 0;
                    for (const auto &e : chart.extras)
                        if (e.object == int(j))
                            std::cout << ' ' << e.timeMs << ' ' << e.durationMs << ' ' << durations.at(part++);
                    CHECK(part == durations.size());
                    std::cout << '\n';
                }
                continue;
            }
            for (int side : {0,1}) {
                try { play(chart,d,songs[i].levels[d],side,totals); }
                catch (const std::exception &e) {
                    std::cerr << "song=" << i << " difficulty=" << d << " side=" << side << '\n';
                    throw;
                }
            }
        }
    }
    CHECK(charts == 2309 && selected == 218);
    if (timings) return;
    const auto boundaries = std::accumulate(totals.boundaryGrades.begin(),totals.boundaryGrades.end(),0u);
    std::cout << "charts=" << charts << " switch=" << selected << " runs=" << totals.runs
              << " objects=" << totals.objects << " segments=" << totals.segments
              << " boundaries=" << boundaries << " sustain=" << totals.holds
              << " press=" << totals.presses << " release=" << totals.releases
              << " earlyEnd=" << totals.earlyEnds << " interruptions=" << totals.interrupted
              << " sustainMiss=" << totals.sustainMisses << " boundaryGrades";
    for (auto n : totals.boundaryGrades) std::cout << ' ' << n;
    std::cout << '\n';
    CHECK(totals.runs == 436);
    CHECK(totals.objects == 13602 && totals.segments == 39062);
    CHECK(boundaries == totals.objects+totals.segments && totals.holds == 39432);
    CHECK(totals.presses == totals.releases);
}
} // namespace

int main(int argc, char **argv) {
    try {
        if (argc == 1) directed();
        else if (argc == 3 && std::string(argv[1]) == "--trace") {
            unsigned count;
            std::string samples;
            while (std::cin >> count >> samples) {
                const auto events = exercise(count,samples,argv[2]);
                for (const auto &e : events)
                    std::cout << e.tick << ' ' << e.grade << ' ' << e.reason << ' ' << e.direction
                              << ' ' << e.cursor << ' ' << e.seek << ' ' << e.lit << '\n';
                std::cout << "end\n";
            }
        } else if (argc == 3 && std::string(argv[1]) == "--timings") catalog(argv[2],true);
        else if (argc == 2) catalog(argv[1],false);
        else throw Error("Expected an optional game directory");
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
