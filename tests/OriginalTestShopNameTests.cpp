#include "rb/OriginalTestNetwork.hpp"
#include "rb/OriginalTestShopName.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <initializer_list>
#include <iostream>
#include <optional>
#include <string>

namespace {
using namespace rb;
using Page = OriginalTestShopName;
using Parent = OriginalTestNetwork;
using Frame = OriginalCabinetInput::Frame;
using Name = std::array<char, 25>;
constexpr unsigned up = 1, down = 2, left = 4, right = 8, enter = 16, service = 32, testKey = 64;
constexpr uint32_t menu = 0x100d3400, picker = 0x100d3650, warning = 0x100d3370, red = 0xffff0000u;
static_assert(Page::id == 50 && Page::factory == 0x10003070 && Page::tag == 0x10291484);
static_assert(Page::sceneSize == 1000 && Page::callbackSize == 72);
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x))                                                                                  \
            throw Error("SHOP NAME test at " + std::to_string(__LINE__) + " failed " #x);          \
    } while (false)

uint32_t word(const uint8_t *p) {
    uint32_t n;
    std::memcpy(&n, p, sizeof(n));
    return n;
}

Frame keys(unsigned pressed, unsigned held, unsigned repeated) {
    const auto switches = [](unsigned bits) {
        return ((bits & service) << 10) | ((bits & testKey) << 8);
    };
    Frame input;
    input.touch = {pressed & 31, held & 31, repeated & 31};
    input.cabinet = {switches(pressed), switches(held), switches(repeated)};
    return input;
}

struct Rig {
    OriginalTestShopNameContent content;
    OriginalTestNetworkContent network;
    OriginalControlTable controls;
    Parent::Services services;
    Name name{};
    std::array<uint8_t, OriginalCabinet::size> cabinet{};
    std::array<uint8_t, Parent::sceneSize> owner{};
    std::array<uint8_t, Parent::callbackSize> parentCallback{};
    std::array<uint8_t, Page::sceneSize> scene{};
    std::array<uint8_t, Page::callbackSize> callback{};
    std::optional<Parent> parent;
    std::optional<Page> page;
    Parent::Record opening{};
    unsigned frames = 0;

    // Generated content exercises a two-row picker with just two cells on the last row.
    Rig() {
        content.title = "Parent";
        content.subtitle = "Name";
        content.help = {"Move", "Choose", "Confirm"};
        content.mask = 31;
        content.underline = "\x81\x51";
        content.invalidName = "Name required";
        for (unsigned i = 0; i < 50; ++i) {
            const bool blank = i == 38 || i == 39;
            if (!blank)
                content.pages[i] = {char(0x82), char(0x9f + i)};
            content.rows[i / 5] += blank ? "  " : content.pages[i];
        }
        for (unsigned i = 0; i < 26; ++i)
            content.pages[0] += {char(0x82), char(0x60 + i)};
        content.pages[50] = "\x82\x4f\x82\x50";
        content.pages[51] = "\x81\x41\x81\x42";
        for (unsigned i = 10; i < 15; ++i)
            content.rows[i] = std::to_string(i);
        network.title = "Options";
        network.resumed = "Returned";
        network.mask = 19;
        network.promptMask = 28;
        network.rows[1] = {50, "Name"};
        for (unsigned i = 0; i < controls.buttons.size(); ++i)
            controls.buttons[i] = {std::to_string(i), int32_t(64 * i), 700};
        services.shopName = &name;
    }
    void reset(const Name &initial = {}) {
        CHECK(!page && initial.back() == 0);
        opening.fill(0);
        opening[0] = 1;
        std::memcpy(opening.data() + 4, initial.data(), initial.size());
        opening[29] = 0xaa;
        opening[31] = 0xbb;
        std::memcpy(cabinet.data() + 248, opening.data(), opening.size());
        owner.fill(0);
        parentCallback.fill(0);
        parent.emplace(network, controls, AvsArenaSpan{cabinet.data(), cabinet.size()}, services);
        parent->initialize(owner.data(), parentCallback.data());
        name.fill('!');
        CHECK(parent->update(keys(0, down, down), false).action == OriginalTestAction::none);
        const auto request = parent->update(keys(enter, enter, enter), false);
        CHECK(request.action == OriginalTestAction::enterScene && request.scene == Page::id &&
              !request.requestEventMode && word(owner.data() + 196) == 1 && name == initial);

        frames = 0;
        scene.fill(0);
        callback.fill(0);
        scene[996] = 23;
        callback[0] = 17;
        page.emplace(content, controls, name);
        page->initialize(scene.data(), callback.data());
        CHECK(word(scene.data() + 996) == 23 && word(callback.data()) == 17);
        CHECK(word(callback.data() + 8) == menu && callback[49] == 1 && !callback[48]);
        CHECK(!word(scene.data() + 52) && !row() && !column());
        CHECK(content.pages[0].size() <= 840);
        CHECK(!std::memcmp(scene.data() + 152, content.pages[0].c_str(),
                           content.pages[0].size() + 1));
    }
    uint32_t slot() const {
        return word(scene.data() + 128);
    }
    uint32_t column() const {
        return word(scene.data() + 132);
    }
    uint32_t row() const {
        return word(scene.data() + 136);
    }
    uint32_t x() const {
        return word(scene.data() + 140);
    }
    uint32_t y() const {
        return word(scene.data() + 144);
    }
    uint32_t queued() const {
        return word(callback.data() + 32);
    }

    bool update(const Frame &input, bool resume = false) {
        const auto decision = page->update(input, resume);
        ++frames;
        CHECK(word(scene.data() + 52) == frames && slot() < 12 && !name.back());
        CHECK(word(scene.data() + 996) == 23 && word(callback.data()) == 17);
        CHECK(!decision.scene && !decision.requestEventMode &&
              decision.action != OriginalTestAction::enterScene);
        CHECK(!std::memcmp(owner.data() + 160, opening.data(), opening.size()));
        return decision.action == OriginalTestAction::exit;
    }
    void tap(unsigned key) {
        CHECK(!update(keys(key, key, key)));
    }
    OriginalProcesses::Draw draw() const {
        OriginalProcesses::Draw out;
        page->draw(out);
        return out;
    }
    void finish(OriginalProcesses::Draw &out) {
        CHECK(row() == 14 && name.front());
        const auto edited = name;
        page->exit();
        page.reset();
        CHECK(parent->update({}, true).action == OriginalTestAction::none);
        CHECK(name == edited && word(owner.data() + 196) == 1);
        CHECK(!std::memcmp(cabinet.data() + 248, opening.data(), opening.size()));
        CHECK(!std::memcmp(owner.data() + 128, opening.data(), opening.size()));
        // 100D4030 copies through the first NUL only. Old bytes after it survive a deletion.
        auto expected = opening;
        const auto end = std::find(edited.begin(), edited.end(), '\0');
        CHECK(end != edited.end());
        std::copy(edited.begin(), end + 1, expected.begin() + 4);
        CHECK(!std::memcmp(owner.data() + 160, expected.data(), expected.size()));
        parent->draw(out);
        parent->exit();
        parent.reset();
    }
};

void navigation() {
    Rig r;
    r.reset();
    const auto frame = r.draw();
    CHECK(frame.sprites.size() == 5 && frame.labels.size() == 84 + 27);
    CHECK(frame.labels[5].color == red && frame.labels[60].color == UINT32_MAX);
    CHECK(frame.labels[87].text.empty() && frame.labels[88].text == r.content.underline);
    CHECK(frame.labels[87].color == red && frame.labels[88].color == red);
    r.tap(testKey);
    CHECK(!r.update(keys(right, right, 0)) && !r.column() && !r.row());
    r.tap(left);
    CHECK(r.column() == 4);
    for (unsigned row : {1, 2, 3, 4, 5, 6, 8}) {
        CHECK(!r.update(keys(0, down, down)) && r.row() == row);
    }
    r.tap(up);
    CHECK(r.row() == 6);
    r.tap(right);
    r.tap(down);
    r.tap(left);
    CHECK(r.row() == 7 && r.column() == 2);
    r.tap(right);
    CHECK(!r.column());
    for (unsigned i = 0; i < 7; ++i)
        r.tap(up);

    CHECK(!r.update(keys(0, service, service)) && !r.queued());
    r.tap(service);
    CHECK(r.queued() == picker && r.draw().labels[60].color == UINT32_MAX);
    r.tap(left);
    CHECK(r.x() == 24 && !r.y() && !r.queued() && r.draw().labels[84].color == red);
    r.tap(down);
    CHECK(!r.y());
    r.tap(right);
    r.tap(down);
    CHECK(!r.x() && r.y() == 1);
    r.tap(left);
    CHECK(r.x() == 1 && r.y() == 1);
    r.tap(right);
    CHECK(!r.x());
    CHECK(!r.update(keys(enter, left, left)));
    CHECK(r.queued() == menu && !r.x() && !r.y() && r.slot() == 1);
    CHECK(std::string(r.name.data()) == "\x82\x79" && r.draw().labels[60].color == red);
    r.tap(up);
    CHECK(r.row() == 14 && r.update(keys(service, service, service)));
    OriginalProcesses::Draw returned;
    r.finish(returned);
    CHECK(returned.labels.front().text == r.network.resumed);
    CHECK(std::any_of(returned.labels.begin(), returned.labels.end(), [](const auto &label) {
        return label.x == 460 && label.y == 90 && label.text == "\x82\x79" && label.color == red;
    }));
}

void editing() {
    Rig r;
    r.reset();
    CHECK(!r.update(keys(service, service | up, up)) && r.queued() == warning);
    for (unsigned tick = 1; tick <= 61; ++tick) {
        r.tap(enter);
        CHECK(word(r.callback.data() + 8) == warning && word(r.callback.data() + 56) == tick);
        CHECK(r.row() == 14 && r.queued() == (tick == 61 ? menu : 0));
        const auto frame = r.draw();
        CHECK(frame.labels.front().text == r.content.invalidName && frame.labels.front().centered);
    }
    r.tap(up);
    r.tap(service);
    CHECK(r.row() == 13 && !r.slot() && !r.name.front());
    r.tap(up);
    r.tap(enter);
    CHECK(r.slot() == 1 && std::string(r.name.data()) == "\x81\x40");
    r.tap(up);
    r.tap(enter);
    r.tap(service);
    r.tap(up);
    r.tap(service);
    r.tap(enter);
    CHECK(std::string(r.name.data()) == "\x81\x40\x81\x41\x82\x4f");
    r.tap(down);
    r.tap(down);
    for (unsigned i = 3; i < 12; ++i)
        r.tap(service);
    CHECK(r.slot() == 11 && r.name[22] && !r.name[24]);
    r.tap(down);
    r.tap(enter);
    CHECK(r.slot() == 11 && !r.name[22] && !r.name[23]);
    r.tap(enter);
    CHECK(r.slot() == 10 && !r.name[20] && !r.name[21]);
    CHECK(r.update(keys(enter, down, down)));
    OriginalProcesses::Draw out;
    r.finish(out);

    Name full{};
    for (unsigned i = 0; i < 12; ++i)
        std::memcpy(full.data() + 2 * i, "\x82\xa0", 2);
    r.reset(full);
    CHECK(r.slot() == 11);
    r.tap(enter);
    r.tap(enter);
    CHECK(!std::memcmp(r.name.data(), full.data(), 22));
    CHECK(r.slot() == 11 && std::string(r.name.data() + 22) == "\x82\x9f");
    r.tap(up);
    CHECK(r.update(keys(enter, enter, enter)));
    r.finish(out);
}

void contacts() {
    Rig r;
    r.reset();
    Frame input;
    auto &point = input.contacts[0];
    point = {0, true, true, true, 96, 732};
    CHECK(!r.update(input) && !r.row());
    point.claimed = false;
    CHECK(!r.update(input) && r.row() == 1);
    point.pressed = false;
    for (unsigned age = 1; age < 24; ++age)
        CHECK(!r.update(input) && r.row() == 1);
    CHECK(!r.update(input) && r.row() == 2);
    point = {7, true, true, false, 288, 732};
    CHECK(!r.update(input) && r.queued() == picker);
    point.pressed = false;
    CHECK(!r.update(input) && !r.slot());
    point = {};
    CHECK(!r.update(input));
    r.tap(service);
    CHECK(r.slot() == 1 && std::string(r.name.data()) == r.content.pages[10]);
    for (int i = 0; i < 3; ++i)
        r.tap(up);
    CHECK(r.update(keys(enter, enter, enter)));
    OriginalProcesses::Draw out;
    r.finish(out);
}

void boundaries() {
    // The largest real list has 402 choices. Exercise all 840 bytes plus the NUL.
    Rig r;
    auto &choices = r.content.pages[0];
    choices.clear();
    for (unsigned i = 0; i < 419; ++i)
        choices += "\x82\x9f";
    choices += "\x82\xa0";
    r.reset();
    CHECK(!r.scene[992] && r.draw().labels.size() == 84 + 420);
    r.tap(enter);
    for (int i = 0; i < 17; ++i)
        r.tap(down);
    r.tap(left);
    CHECK(r.y() == 16 && r.x() == 19 && !word(r.scene.data() + 148));
    r.tap(enter);
    CHECK(std::string(r.name.data()) == "\x82\xa0");
    r.tap(up);
    CHECK(r.update(keys(service, service, service)));
    OriginalProcesses::Draw out;
    r.finish(out);

    // Malformed input is a native guard. Never pass it to the original strlen loops.
    const auto rejected = [&] {
        Page page(r.content, r.controls, r.name);
        try {
            page.initialize(r.scene.data(), r.callback.data());
        } catch (const Error &) {
            return true;
        }
        page.exit();
        return false;
    };
    choices += "\x82\xa2";
    CHECK(rejected());
    choices.resize(3);
    CHECK(rejected());
    choices.resize(2);
    r.name.fill('X');
    CHECK(rejected());
}

// The batch format keeps CP932 byte strings intact and groups labels before sprites,
// including a final draw of scene 48 after each successful return.
std::string hex(const void *data, size_t size) {
    constexpr char digits[] = "0123456789abcdef";
    const auto *bytes = static_cast<const uint8_t *>(data);
    std::string result;
    result.reserve(2 * size);
    for (size_t i = 0; i < size; ++i) {
        result += digits[bytes[i] >> 4];
        result += digits[bytes[i] & 15];
    }
    return result;
}

void snapshot(Rig &r, bool pop) {
    const auto *s = r.scene.data(), *c = r.callback.data();
    for (int offset : {52, 72, 76, 80, 84, 88, 92, 96, 100, 104, 128, 132, 136, 140, 144, 148})
        std::cout << word(s + offset) << ' ';
    for (int offset : {8, 16, 32, 40, 44, 52, 56})
        std::cout << word(c + offset) << ' ';
    const auto *end = std::find(s + 152, s + 993, 0);
    CHECK(end != s + 993);
    std::cout << unsigned(c[48]) << ' ' << unsigned(c[49]) << ' ' << pop << ' '
              << hex(r.name.data(), r.name.size()) << ' ' << hex(s + 152, end - (s + 152) + 1)
              << ' ';
    auto frame = r.draw();
    if (pop)
        r.finish(frame);
    std::cout << hex(r.owner.data() + 160, 32) << ' ';
    std::string records;
    const auto record = [&](std::initializer_list<uint32_t> fields, const std::string &text) {
        for (auto n : fields)
            for (unsigned i = 0; i < 4; ++i)
                records += char(n >> (8 * i));
        records.append(text.c_str(), text.size() + 1);
    };
    for (const auto &label : frame.labels) {
        CHECK(label.style == 2);
        record({uint32_t(label.x), uint32_t(label.y), label.color, label.centered}, label.text);
    }
    for (const auto &sprite : frame.sprites)
        record({uint32_t(sprite.x), uint32_t(sprite.y), sprite.level}, sprite.image);
    std::cout << hex(records.data(), records.size()) << '\n';
}

void batch(const Bytes &module) {
    Rig r;
    r.content = Page::read(module);
    r.network = Parent::read(module);
    r.controls = OriginalControlTable::read(module);
    std::string command;
    while (std::cin >> command) {
        if (command == "reset") {
            Name initial{};
            std::string text;
            CHECK((std::cin >> text) && text.size() == 2 * initial.size());
            for (size_t i = 0; i < initial.size(); ++i)
                initial[i] = char(std::stoul(text.substr(2 * i, 2), nullptr, 16));
            CHECK(text == hex(initial.data(), initial.size()));
            r.reset(initial);
            snapshot(r, false);
        } else {
            unsigned pressed, held, repeated, resume;
            CHECK(command == "step" && r.page &&
                  (std::cin >> pressed >> held >> repeated >> resume));
            snapshot(r, r.update(keys(pressed, held, repeated), resume != 0));
        }
    }
    CHECK(!r.page);
}
} // namespace

int main(int argc, char **argv) {
    try {
        if (argc == 3 && std::string(argv[1]) == "--batch") {
            batch(rb::readFile(argv[2]));
            return 0;
        }
        CHECK(argc == 1);
        navigation();
        editing();
        contacts();
        boundaries();
        std::cout << "PASS SHOP NAME choices, editing, warning, touch and return to parent\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
