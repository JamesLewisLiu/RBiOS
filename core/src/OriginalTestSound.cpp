#include "rb/OriginalTestSound.hpp"
#include "rb/OriginalSystemSound.hpp"
#include <algorithm>
#include <cstring>

namespace rb {
namespace {
constexpr uint32_t handlers[] = {0x100d2290, 0x100d2130, 0x100d1fd0, 0x100d1ea0, 0x100d1d70,
                                 0, 0x100d19a0, 0x100d2990, 0x100d26a0};
constexpr unsigned groups[] = {0,1,1,2,2,0,3,3,3};
uint32_t word(const uint8_t *p) {
    uint32_t v;
    std::memcpy(&v,p,sizeof(v));
    return v;
}
void put(uint8_t *p, uint32_t v) { std::memcpy(p,&v,sizeof(v)); }
int level(const uint8_t *p, int limit = 30) {
    return std::clamp(int(int32_t(word(p))),0,limit);
}
} // namespace

OriginalTestSound::OriginalTestSound(const OriginalTestContent::Sound &content,
                                     const OriginalControlTable &controls, AvsArenaSpan record,
                                     Services &services)
    : content_(content), controls_(controls), services_(services) {
    if (!record.data || record.size != OriginalCabinet::size || content.title.empty() ||
        content.masks != std::array<uint8_t,5>{15,3,15,19,28})
        throw Error("Missing SOUND OPTIONS binding");
    cabinet_ = record.data+200;
}
OriginalTestSound::~OriginalTestSound() {
    try { exit(); } catch (...) {}
}
void OriginalTestSound::initialize(uint8_t *scene, uint8_t *callback) {
    if (scene_ || !scene || !callback) throw Error("Invalid SOUND OPTIONS owner");
    scene_ = scene;
    callback_ = callback;
    // 100D2570. The scene keeps the original and editable copies separate.
    std::memcpy(scene_+128,cabinet_,12);
    std::memcpy(scene_+140,cabinet_,12);
    put(scene_+100,2);
    put(scene_+104,1);
    put(callback_+8,handlers[0]);
    callback_[49] = 1;
    applyLevels();
}
void OriginalTestSound::exit() {
    if (!scene_) return;
    auto *audio = services_.audio;
    const bool preview = word(callback_+8) == handlers[0];
    const bool checking = group_ < 3;
    scene_ = callback_ = nullptr;
    if (audio) {
        if (checking) audio->stopSceneVoices();
        if (preview) audio->setAttractVolume(0,false);
        audio->setTestLevels(level(cabinet_+4),level(cabinet_+8));
    }
}
void OriginalTestSound::applyLevels() {
    if (auto *audio = services_.audio)
        audio->setTestLevels(level(scene_+144),level(scene_+148));
}
void OriginalTestSound::advance(uint32_t step) {
    put(callback_+44,step);
    callback_[48] = 1;
}
bool OriginalTestSound::navigate(uint32_t repeat) {
    const unsigned delta = repeat & 0x42 ? 1 : repeat & 1 ? 8 : 0;
    if (!delta) return false;
    // 100D1880 / 100D1910. Only the selection, help and controls change
    // immediately. The current handler still owns this draw.
    auto row = word(scene_+156);
    do { row = (row+delta)%9; } while (!handlers[row]);
    put(scene_+156,row);
    put(callback_+32,handlers[row]);
    advance(0);
    group_ = groups[row];
    return true;
}
void OriginalTestSound::playCheck(bool phase) {
    // 100D2130 / 100D1FD0. The first pass stops the previous preview.
    // The step timer includes zero, and each new step is deferred one pass.
    auto *audio = services_.audio;
    const auto step = word(callback_+40), ticks = word(callback_+56);
    if (!step) {
        if (audio) audio->stopSceneVoices();
        soundIndex_ = 0;
        advance(1);
        return;
    }
    if (!ticks) {
        if (audio) {
            audio->stopSceneVoices();
            if (phase) audio->playTestPhase(soundIndex_);
            else audio->playTestScale(soundIndex_);
        }
        soundIndex_ = (soundIndex_+1) % (phase ? 2 : 8);
    }
    if (ticks >= (phase ? 120u : 45u)) advance(step == 1 ? 2 : 1);
}
void OriginalTestSound::changeLevel(unsigned index, Masks keys) {
    auto *audio = services_.audio;
    if (!scene_[160]) {
        if (audio) audio->playTestPreview();
        scene_[160] = 1;
    }
    auto &direction = services_.direction[index];
    auto *field = scene_+144+4*index;
    auto value = int64_t(int32_t(word(field)));
    const bool moved = navigate(keys.repeated);
    if (!moved) {
        // The SERVICE down edge flips polarity. Only later repeats move it.
        if (keys.pressed & 32) direction = -direction;
        else if (keys.repeated & 4) --value;
        else if (keys.repeated & 8) ++value;
        else if (keys.repeated & 32) value += direction;
    }
    const auto adjusted = uint32_t(std::clamp<int64_t>(value,0,30));
    if (word(field) != adjusted) {
        put(field,adjusted);
        applyLevels();
    }
    if (moved && group_ != 2) {
        if (audio) audio->stopSceneVoices();
        scene_[160] = 0;
    }
}
void OriginalTestSound::save() {
    OriginalCabinet::SoundRecord record;
    std::memcpy(record.data(),scene_+140,record.size());
    // Report an unavailable or failed file replacement in the existing
    // saving interval. A failed write must not publish a lasting new level.
    try {
        saveFailed_ = !services_.save || !services_.save(record);
    } catch (const std::exception &) {
        saveFailed_ = true;
    }
    if (!saveFailed_) std::memcpy(cabinet_,record.data(),record.size());
}
bool OriginalTestSound::finish(bool direct, Masks keys) {
    // 100D2990 uses steps 0..5. 100D26A0 inserts a comparison and an
    // unsaved-changes decision, with a separate timed discard at step 7.
    const auto step = word(callback_+40);
    if (!step) {
        if (!navigate(keys.repeated) && (keys.pressed & 0x30)) {
            if (direct) notice_ = Notice::saving;
            advance(1);
        }
        return false;
    }
    if (!direct && step == 1) {
        if (!std::memcmp(scene_+128,scene_+140,12)) advance(8);
        else {
            group_ = 4;
            put(scene_+92,1);
            put(scene_+96,1);
            advance(2);
        }
        return false;
    }
    if (!direct && step == 2) {
        if (!word(scene_+92)) {
            if (word(scene_+96)) advance(7);
            else {
                notice_ = Notice::saving;
                advance(3);
            }
        }
        return false;
    }
    if (step == (direct ? 5u : 8u)) return true;
    notice_ = step == 7 ? Notice::unchanged : Notice::saving;
    const uint32_t writeStep = direct ? 1 : 3;
    if (step == writeStep) {
        save();
        const bool report = !saveFailed_ && services_.canReport && services_.canReport();
        advance(report ? step+1 : writeStep+3);
    } else if (step == writeStep+1) {
        if (!services_.startReport) reportUnavailable_ = true;
        const bool pending = services_.startReport && services_.startReport();
        advance(pending ? step+1 : writeStep+3);
    } else if (step == writeStep+2) {
        if (!services_.reportPending) throw Error("Missing SOUND OPTIONS report owner");
        if (!services_.reportPending()) advance(writeStep+3);
    } else if (word(callback_+56) >= 120) {
        advance(direct ? 5 : 8);
    }
    return false;
}
bool OriginalTestSound::update(const OriginalCabinetInput::Frame &frame) {
    if (!scene_) throw Error("Inactive SOUND OPTIONS update");
    notice_ = Notice::none;
    const auto keys = buttons_.update(frame,controls_,content_.masks[group_]);
    if (word(scene_+92)) {
        if (keys.repeated & 0x4c) put(scene_+96,!word(scene_+96));
        else if (keys.pressed & 0x30) put(scene_+92,0);
    }
    put(scene_+52,word(scene_+52)+1);
    // 1000DEC0 first applies the queued handler, then the queued step.
    auto *c = callback_;
    if (word(c+32)) {
        put(c+16,word(c+8));
        put(c+8,word(c+32));
        put(c+32,0);
        put(c+52,0);
        put(c+60,0);
    }
    if (c[48]) {
        put(c+40,word(c+44));
        c[48] = 0;
        put(c+56,0);
        put(c+64,0);
    }
    auto *audio = services_.audio;
    bool leave = false;
    const auto fn = word(c+8);
    if (fn == handlers[0]) {
        auto *field = scene_+140;
        const auto value = level(field,10);
        if (!word(c+52) && audio) {
            audio->setAttractVolume(value,true);
            audio->playTestPreview();
        }
        if (navigate(keys.repeated)) {
            if (audio) {
                audio->setAttractVolume(0,false);
                audio->stopSceneVoices();
            }
        } else if (keys.repeated & 0x2c) {
            const int adjusted = std::clamp(value + (keys.repeated & 0x28 ? 1 : -1),0,10);
            put(field,uint32_t(adjusted));
            if (audio) audio->setAttractVolume(adjusted,true);
        }
    } else if (fn == handlers[1] || fn == handlers[2]) {
        playCheck(fn == handlers[2]);
        if (navigate(keys.repeated)) {
            if (audio) audio->stopSceneVoices();
            if (fn == handlers[2]) scene_[160] = 0;
        }
    } else if (fn == handlers[3] || fn == handlers[4]) {
        changeLevel(fn == handlers[4],keys);
    } else if (fn == handlers[6]) {
        if (!navigate(keys.repeated) && (keys.pressed & 0x30)) {
            put(scene_+140,10);
            put(scene_+144,20);
            put(scene_+148,20);
            applyLevels();
        }
    } else if (fn == handlers[7] || fn == handlers[8]) {
        leave = finish(fn == handlers[7],keys);
    } else throw Error("Unknown SOUND OPTIONS callback");
    put(c+52,word(c+52)+1);
    put(c+56,word(c+56)+1);
    return leave;
}
void OriginalTestSound::draw(OriginalProcesses::Draw &out) const {
    if (!scene_) throw Error("Inactive SOUND OPTIONS draw");
    constexpr auto white = UINT32_MAX, red = 0xffff0000u, green = 0xff00ff00u;
    const auto label = [&](int x, int y, uint32_t color, const std::string &text, bool center = false) {
        out.labels.push_back({x,y,color,text,center});
    };
    // Callbacks emit the status message before the common TEST drawing pass.
    if (notice_ != Notice::none) {
        if (saveFailed_) label(384,1190,red,"Cannot save rb_sound.xml. Settings unchanged.",true);
        else if (reportUnavailable_) label(384,1190,red,"Saved locally. Cabinet reporting unavailable.",true);
        else if (notice_ == Notice::saving) label(384,1190,red,content_.saving,true);
        else label(384,1190,white,content_.unchanged,true);
    }
    label(384,16,white,content_.title,true);
    int y = 1218;
    for (const auto &line : content_.help[group_]) {
        label(384,y,white,line,true);
        y += 18;
    }
    if (word(scene_+92)) {
        const bool no = word(scene_+96) != 0;
        label(384,1176,white,content_.question,true);
        label(386,1194,white,content_.slash);
        label(355,1194,no ? white : red,content_.yes);
        label(400,1194,no ? red : white,content_.no);
    }
    for (unsigned i=0; i<controls_.buttons.size(); ++i) {
        if (!(content_.masks[group_] & (1u<<i))) continue;
        const auto &b = controls_.buttons[i];
        out.sprites.push_back({b.sprite,b.x,b.y,17});
    }
    for (unsigned i=0; i<content_.rows.size(); ++i)
        label(70,70+int(i)*18,word(scene_+156) == i ? red : white,content_.rows[i]);
    const auto fn = word(callback_+8), step = word(callback_+40);
    if (step == 1 || step == 2) {
        if (fn == handlers[1]) label(460,88,white,content_.scale[step-1]);
        if (fn == handlers[2]) label(460,106,white,content_.phase[step-1]);
    }
    const auto attract = level(scene_+140,10);
    label(460,70,word(scene_+140) == 10 ? green : red,content_.percent[attract]);
    for (unsigned i=0; i<2; ++i) {
        const auto value = int32_t(word(scene_+144+4*i));
        auto text = std::to_string(value);
        if (text.size() < 2) text.insert(0,1,' ');
        label(460,124+int(i)*18,value == 20 ? green : red,text);
    }
}
} // namespace rb
