#pragma once
#include <cstdint>
#include <vector>
namespace rb {
struct StageOrderEntry {
    uint32_t identity = 0;
    bool active = false;
    int32_t relativeTick = 0;
};
// 10157900 plus the shipped CRT 100302D0/10030240. Equal active ticks
// compare as -1 in the original, so a host std::sort cannot reproduce ties.
void sortStageOrder(std::vector<StageOrderEntry> &);
struct RivalSoundEvent {
    int32_t tick = INT32_MAX, kind = 0;
};
// 10149370 compares ticks only. The last equal tick wins in 10149230.
void sortRivalSounds(std::vector<RivalSoundEvent> &);
} // namespace rb
