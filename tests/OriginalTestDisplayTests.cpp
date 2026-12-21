#include "rb/OriginalProcesses.hpp"
#include "rb/OriginalTestDisplay.hpp"
#include "rb/OriginalCabinetInput.hpp"
#include <iostream>
#include <stdexcept>

namespace {
void check(bool value, int line) {
    if (!value) throw std::runtime_error("touch display assertion at line " + std::to_string(line));
}
#define CHECK(x) check(bool(x), __LINE__)
}
int main() {
    try {
        rb::OriginalTestContent content;
        unsigned layer = 0;
        rb::OriginalTestDisplay display(rb::OriginalTestDisplay::touchPanel, content,
                                        [&](uint32_t id) { layer = id; });
        display.initialize();
        CHECK(layer == 42);
        rb::OriginalCabinetInput::Frame frame;
        frame.contacts[0] = {7, true, false, false, 0, 1360, false};
        frame.contacts[1] = {8, true, false, false, 767, 0, false};
        std::vector<rb::BootLabel> labels;
        std::vector<rb::BootPanel> sprites;
        rb::TestGeometry geometry;
        display.draw(frame, labels, sprites, geometry);
        CHECK(labels.size() == 1 && labels[0].text == "TOUCH THE PANEL TO CHECK.");
        CHECK(geometry.triangles.empty() && geometry.lines.size() == 992);
        CHECK(geometry.lines[0].color == 0x7f7f7f7fu && geometry.lines[1].x == 16);
        CHECK(geometry.lines[988].y == 1368 && sprites.empty());
        uint32_t last = 0;
        frame.contacts[0].pressed = frame.contacts[1].pressed = true;
        CHECK(!display.update(frame, last) && last == 7);
        display.draw(frame, labels, sprites, geometry);
        CHECK(sprites.empty());
        frame.contacts[0].pressed = false;
        frame.contacts[0].x = 13;
        CHECK(!display.update(frame, last) && last == 7);
        display.draw(frame, labels, sprites, geometry);
        CHECK(sprites.size() == 1 && sprites[0].image == "t_white" && sprites[0].level == 17);
        CHECK(sprites[0].x == 13 && sprites[0].y == 1360);
        frame.contacts[0].active = false;
        CHECK(!display.update(frame, last) && display.trackedContact() == UINT32_MAX && last == 7);
        CHECK(!display.update(frame, last) && last == 8);
        display.exit();
        CHECK(layer == 0);
        display.initialize();
        CHECK(display.trackedContact() == UINT32_MAX);
        frame.contacts[0] = {9, true, true, false, 20, 20, false};
        CHECK(!display.update(frame, last) && last == 9);
        display.exit();
        CHECK(display.trackedContact() == UINT32_MAX);
        std::cout << "PASS touch panel grid, coordinates, marker order and lifecycle\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
