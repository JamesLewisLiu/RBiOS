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
        CHECK(geometry.triangles.size() == (48u + 76u) * 6u);
        CHECK(geometry.triangles[0].color == 0x7f7f7f7fu);
        CHECK(sprites.size() == 2 && sprites[0].image == "t_white" && sprites[0].level == 17);
        CHECK(sprites[0].x == 0 && sprites[0].y == 1360);
        CHECK(sprites[1].x == 767 && sprites[1].y == 0);
        display.exit();
        CHECK(layer == 0);
        std::cout << "PASS touch panel grid, coordinates, marker order and lifecycle\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
