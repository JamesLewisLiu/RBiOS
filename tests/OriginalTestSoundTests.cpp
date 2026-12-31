#include "rb/OriginalTestSound.hpp"
#include "rb/Assets.hpp"
#include "OriginalDisplayRecorder.hpp"
#include "TestMainRig.hpp"
#include <algorithm>
#include <cstring>
#include <iostream>

namespace {
using namespace rb;
using Page = OriginalTestSound;
#define CHECK(x) do { if (!(x)) throw Error("SOUND OPTIONS test at " + std::to_string(__LINE__)); } while (false)
uint32_t word(const uint8_t *p) {
    uint32_t v;
    std::memcpy(&v,p,4);
    return v;
}
struct Rig {
    OriginalTestContent::Sound content;
    OriginalControlTable controls;
    std::array<uint8_t,OriginalCabinet::size> cabinet{};
    std::array<uint8_t,Page::sceneSize> scene{};
    std::array<uint8_t,Page::callbackSize> callback{};
    unsigned writes = 0, checks = 0;
    bool allow = true;
    Page::Services services;
    std::unique_ptr<Page> page;
    Rig() {
        content.title = "Sound";
        content.masks = {15,3,15,19,28};
        content.question = "Save changes?";
        content.saving = "Saving";
        content.unchanged = "No modification";
        content.yes = "Yes";
        content.no = "No";
        content.slash = "/";
        for (unsigned i=0; i<content.percent.size(); ++i)
            content.percent[i] = std::to_string(10*i)+"%";
        for (unsigned i=0; i<5; ++i) controls.buttons[i] = {"tile",int32_t(64*i),700};
        services.save = [&](const OriginalCabinet::SoundRecord &record) {
            ++writes;
            CHECK(!std::memcmp(scene.data()+140,record.data(),12));
            CHECK(!std::memcmp(scene.data()+128,cabinet.data()+200,12));
            return allow;
        };
        services.canReport = [&] { ++checks; return false; };
    }
    void reset(uint32_t a = 5, uint32_t b = 12, uint32_t c = 17, int d = 1, int e = 1) {
        page.reset();
        const uint32_t values[] = {a,b,c};
        std::memcpy(cabinet.data()+200,values,12);
        scene.fill(0);
        callback.fill(0);
        services.direction = {d,e};
        writes = checks = 0;
        page = std::make_unique<Page>(content,controls,AvsArenaSpan{cabinet.data(),cabinet.size()},services);
        page->initialize(scene.data(),callback.data());
    }
    bool step(uint32_t p=0, uint32_t h=0, uint32_t r=0) {
        OriginalCabinetInput::Frame input;
        const auto physical = [](uint32_t keys) {
            return ((keys & 32)<<10) | ((keys & 64)<<8);
        };
        input.cabinet = {physical(p),physical(h),physical(r)};
        input.touch = {p & 31,h & 31,r & 31};
        return page->update(input);
    }
    void press(unsigned mask) { CHECK(!step(mask,mask,mask)); }
    OriginalProcesses::Draw draw() {
        OriginalProcesses::Draw result;
        page->draw(result);
        return result;
    }
    void snapshot(bool done) {
        const auto *c = callback.data();
        std::cout << word(scene.data()+156);
        for (auto offset : {8,32,40,44}) std::cout << ' ' << word(c+offset);
        std::cout << ' ' << unsigned(c[48]) << ' ' << word(c+52) << ' ' << word(c+56);
        for (auto offset : {140,144,148,92,96}) std::cout << ' ' << word(scene.data()+offset);
        for (auto offset : {200,204,208}) std::cout << ' ' << word(cabinet.data()+offset);
        std::cout << ' ' << writes << ' ' << checks << ' ' << done;
        std::cout << '\n';
    }
    void batch() {
        const auto frame = draw();
        const auto byte = [](uint8_t b) {
            const char *digits = "0123456789abcdef";
            std::cout << digits[b>>4] << digits[b&15];
        };
        const auto number = [&](uint32_t n) {
            for (int i=0; i<4; ++i) byte(uint8_t(n>>(8*i)));
        };
        const auto text = [&](const std::string &s) {
            for (auto ch : s) byte(uint8_t(ch));
            byte(0);
        };
        for (const auto &label : frame.labels) {
            number(label.x); number(label.y); number(label.color);
            number(label.centered); text(label.text);
        }
        for (const auto &sprite : frame.sprites) {
            number(sprite.x); number(sprite.y); number(sprite.level); text(sprite.image);
        }
        std::cout << '\n';
    }
};
void compare(const Bytes &module, bool drawing) {
    Rig rig;
    rig.content = OriginalTestContent::read(module).sound;
    rig.controls = OriginalControlTable::read(module);
    std::string command;
    while (std::cin >> command) {
        uint32_t a,b,c;
        CHECK(std::cin >> a >> b >> c);
        if (command == "reset") {
            int d,e;
            CHECK(std::cin >> d >> e);
            rig.reset(a,b,c,d,e);
        } else {
            CHECK(command == "step" && rig.page);
            const bool done = rig.step(a,b,c);
            if (drawing) rig.batch();
            else rig.snapshot(done);
            if (done) rig.page.reset();
        }
    }
}
void decisions() {
    Rig r;
    r.reset();
    CHECK(!r.step());
    CHECK(r.draw().sprites.size() == 4);
    r.press(8);
    r.press(1);
    r.press(16);
    CHECK(!r.step() && r.scene[92] && r.scene[96] && r.draw().sprites.size()==3);
    r.press(16);
    CHECK(!r.step() && r.draw().labels.front().text == r.content.unchanged);
    for (unsigned i=0; i<120; ++i) CHECK(!r.step());
    CHECK(r.step() && !r.writes && r.cabinet[200] == 5);
    r.reset();
    r.press(8);
    r.press(1);
    r.press(16);
    CHECK(!r.step());
    r.press(4);
    r.press(16);
    CHECK(!r.writes && r.cabinet[200] == 5);
    CHECK(!r.step() && r.writes==1 && r.checks==1 && r.cabinet[200]==6);
    for (unsigned i=0; i<121; ++i) CHECK(!r.step());
    CHECK(r.step() && r.writes==1);
    for (unsigned failure=0; failure<3; ++failure) {
        r.reset();
        r.allow = false;
        if (failure==1) r.services.save = [](const auto &) -> bool { throw Error("Read only"); };
        if (failure==2) r.services.save = {};
        r.press(8);
        r.press(1);
        r.press(1);
        r.press(16);
        CHECK(!r.page->saveFailed() && !r.writes);
        CHECK(!r.step() && r.page->saveFailed() && !r.checks && r.cabinet[200]==5);
        CHECK(r.draw().labels.front().text.find("rb_sound.xml") != std::string::npos);
        for (unsigned i=0; i<121; ++i) CHECK(!r.step());
        CHECK(r.step() && r.cabinet[200] == 5);
    }
    Rig pending;
    unsigned requests = 0, polls = 0;
    pending.services.canReport = [] { return true; };
    pending.services.startReport = [&] { ++requests; return true; };
    pending.services.reportPending = [&] { return ++polls < 3; };
    pending.reset();
    pending.press(1);
    pending.press(1);
    pending.press(16);
    CHECK(!pending.step() && pending.writes == 1 && !requests);
    CHECK(!pending.step() && requests == 1 && polls == 0);
    for (unsigned i=0; i<3; ++i) CHECK(!pending.step());
    CHECK(polls == 3 && pending.callback[44] == 4);
    for (unsigned i=0; i<121; ++i) CHECK(!pending.step());
    CHECK(pending.step() && pending.writes == 1 && requests == 1);
}
} // namespace
int main(int argc, char **argv) {
    try {
        if (argc == 3) {
            const std::string mode = argv[1];
            CHECK(mode=="--batch" || mode=="--draw");
            compare(rb::readFile(argv[2]),mode=="--draw");
            return 0;
        }
        CHECK(argc==1);
        decisions();
        rb::test::DisplayRecorder gpu(3);
        gpu.order = "WGDPTB";
        gpu.data = rb::OriginalDeviceSetup::prepare(true,0);
        const auto result = rb::test::TestMainRig::temporary(
            std::filesystem::absolute(argv[0]).parent_path() / "test-sound-rig",gpu,
            std::make_shared<rb::test::RecordingFonts>(),{},true,true);
        CHECK(result.frames==14 && result.buttons==44 && result.glyphs && gpu.sheets.empty());
        std::cout << "PASS SOUND OPTIONS prompt, discard, save, error visibility and timed return\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
