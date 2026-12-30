#pragma once
#include "rb/OriginalCabinetInput.hpp"
#include "rb/StageSession.hpp"
#include <algorithm>
#include <map>
#include <set>

namespace rb::test {
// Supply fingers only. The cabinet and note owners retain control of
// contact matching, competing hit regions, judgments and scoring.
class SwitchGestures {
    struct Edge {
        int id;
        bool down;
    };
    std::map<int,std::vector<Edge>> timeline;
    std::set<int> held;
    std::map<int,int> finished;

  public:
    unsigned objects = 0, segments = 0, presses = 0, releases = 0, earlyEnds = 0;

    void prepare(const MusicSheet &sheet) {
        for (const auto &o : sheet.objects) {
            if (o.side || o.attributes[3] != 4) continue;
            if (o.extraIndices.empty() || o.source.id < 0) throw Error("Invalid Switch gesture source");
            ++objects;
            bool down = true;
            int tick = o.targetTick();
            timeline[tick].push_back({o.source.id,down});
            for (auto index : o.extraIndices) {
                const auto &part = sheet.chart.extras.at(index);
                const auto end = int64_t(part.timeMs)+part.durationMs;
                if (end < INT32_MIN || end > INT32_MAX) throw Error("Invalid Switch end time");
                tick = millisecondsToTicks(int32_t(end));
                down = !down;
                timeline[tick].push_back({o.source.id,down});
                ++segments;
            }
            if (down) timeline[tick+1].push_back({o.source.id,false});
        }
    }
    void complete(int id,int tick) { finished.emplace(id,tick); }
    const auto &edges() const { return timeline; }
    bool idle() const { return held.empty(); }
    void sample(CabinetControls &port,const SessionSnapshot &snapshot) {
        const auto tick = snapshot.tick+1;
        const auto row = timeline.find(tick);
        if (row == timeline.end()) return;
        for (const auto &edge : row->second) {
            if (!edge.down && held.erase(edge.id)) {
                if (!port.endContact(40000+edge.id)) throw Error("Missing Switch release");
                ++releases;
            }
        }
        for (const auto &edge : row->second) {
            if (!edge.down) continue;
            const auto done = finished.find(edge.id);
            if (done != finished.end()) {
                if (done->second >= tick || tick-done->second > 9) throw Error("Invalid early Switch end");
                ++earlyEnds;
                continue;
            }
            auto head = std::find_if(snapshot.notes.begin(),snapshot.notes.end(),[&](const auto &v) {
                return v.object == edge.id;
            });
            if (head == snapshot.notes.end() || head->side || head->kind != 4)
                throw Error("Missing visible Switch head");
            if (!held.insert(edge.id).second || !port.beginContact(40000+edge.id,head->x,head->y))
                throw Error("Switch press refused");
            ++presses;
        }
    }
};
} // namespace rb::test
