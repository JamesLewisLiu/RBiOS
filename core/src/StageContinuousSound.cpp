#include "rb/StageContinuousSound.hpp"
namespace rb {
void StageContinuousSound::observe(int32_t side, int32_t kind, bool held, bool enabled) {
    if (enabled && side == 0 && (kind == 1 || kind == 4) && held) desired_ = true;
}
LoopChange StageContinuousSound::transition(bool current, bool desired, bool typeFour,
                                            int32_t attractVolume) {
    if (current == desired) return LoopChange::none;
    if (!desired) return LoopChange::stop;
    // 10163DCE suppresses only the start. The manager still stores
    // the requested ID in +100 until all local holds have ended.
    return typeFour && !attractVolume ? LoopChange::none : LoopChange::start;
}
LoopChange StageContinuousSound::endFrame(bool typeFour, int32_t attractVolume) {
    const auto change = transition(active_,desired_,typeFour,attractVolume);
    active_ = desired_;
    return change;
}
const StageSoundCue &StageContinuousSound::resource() {
    static const StageSoundCue cue{14672, "sys_shot_default1_long_loop",
        "data/sound/sys_sd_rb6/sys_shot_default1_long_loop.sd9"};
    return cue;
}
} // namespace rb
