#include "rb/OriginalTestFlow.hpp"
#include <cstring>
#include <utility>

namespace rb {
namespace {
void put(uint8_t *p, uint32_t value) {
    std::memcpy(p, &value, 4);
}
uint32_t word(const uint8_t *p) {
    uint32_t value;
    std::memcpy(&value, p, 4);
    return value;
}
} // namespace
OriginalTestFlow::OriginalTestFlow(OriginalTestBindings bindings) : bindings_(std::move(bindings)) {
    if (!bindings_.main || !bindings_.resetData || !bindings_.resetNetwork || !bindings_.ticks ||
        !bindings_.gates || !bindings_.transferActive || !bindings_.render.data ||
        bindings_.render.size < 760)
        throw Error("Incomplete TEST flow service bindings");
}
std::unique_ptr<OriginalTestSound> OriginalTestFlow::createSound(const OriginalTestMain &main) {
    if (!display_.active || !bindings_.content)
        throw Error("Missing TEST sound content");
    return std::make_unique<OriginalTestSound>(bindings_.content->sound,main.controls(),
                                               main.cabinetRecord(),bindings_.sound);
}
void OriginalTestFlow::enter(uint8_t *scene) {
    if (display_.active)
        throw Error("Duplicate TEST flow entry");
    // 100EBD60. The session owner rejects an outstanding player before
    // resetting the offline records. No card or auth action is synthesized.
    put(scene + 44, 0);
    bindings_.resetData();
    bindings_.resetNetwork();
    auto *render = bindings_.render.data;
    // 100EBCC0 -> 10096190(20). No live secondary display or optional
    // effect owner has been constructed on this path.
    display_ = {};
    display_.clearColor = 0xff000000u;
    put(render + 736, display_.clearColor);
    display_.mode = 20;
    display_.enabled = true;
    display_.started = display_.previous = bindings_.ticks();
    std::memset(render + 744, 0, 16);
    display_.active = true;
}
void OriginalTestFlow::step(uint8_t *scene, uint8_t *sequence, OriginalProcessMail &mail,
                            uint32_t result) {
    if (!display_.active)
        throw Error("Inactive TEST flow");
    // 1006ABF0 -> 1006AC90. The parent runs twice before the first
    // request. A queued child is not initialized in the requesting pass.
    switch (word(scene + 44)) {
    case 0:
        put(scene + 44, 1);
        return;
    case 1:
        put(scene + 48, OriginalTestMain::processId); // 100EBBE0
        mail.push(id, sequence, OriginalTestMain::processId, 0, false);
        put(scene + 44, 2);
        return;
    case 2:
        // 100EBBB0: only child 67 normally loops to the main page.
        if (!result)
            result =
                word(scene + 48) == 67 ? OriginalTestMain::processId : OriginalProcessMail::empty;
        put(scene + 48, result);
        if (result != OriginalProcessMail::empty) {
            mail.push(id, sequence, result, word(scene + 52), false);
            put(scene + 52, 0);
            return;
        }
        [[fallthrough]];
    case 3:
        mail.pop(id, sequence, 0);
    }
}
std::unique_ptr<OriginalTestMain> OriginalTestFlow::createMain() const {
    if (!display_.active)
        throw Error("TEST page without its flow");
    auto page = bindings_.main();
    if (!page)
        throw Error("Missing TEST page owner");
    return page;
}
std::unique_ptr<OriginalTestDisplay> OriginalTestFlow::createDisplay(uint32_t id) const {
    if (!display_.active || !bindings_.content)
        throw Error("Missing display check bindings");
    return std::make_unique<OriginalTestDisplay>(id, *bindings_.content, bindings_.checkLayers);
}
void OriginalTestFlow::leave() {
    // 100EBC50. No TEST subpage in the bound set requests a resident reload.
    display_.clearColor = UINT32_MAX;
    put(bindings_.render.data + 736, display_.clearColor);
    display_.active = false;
}
} // namespace rb
