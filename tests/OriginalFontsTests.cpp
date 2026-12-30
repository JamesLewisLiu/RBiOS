#include "FontFixture.hpp"
#include "OriginalDisplayRecorder.hpp"
#include "WindowsFontDevice.hpp"
#include "rb/Assets.hpp"
#include "rb/AvsMountRegistry.hpp"
#include "rb/AvsThreadLocal.hpp"
#include <algorithm>
#include <iomanip>
#include <iostream>
#include <set>
#include <tuple>

namespace {
using namespace rb;
namespace fs = std::filesystem;
using Fixture = test::FontFixture;
using Fonts = OriginalFonts;
void require(bool v, int line) {
    if (!v)
        throw Error("Game font check failed at line " + std::to_string(line));
}
#define CHECK(v) require(bool(v), __LINE__)
template <typename F> void rejects(F fn) {
    try {
        fn();
    } catch (const Error &) {
        return;
    }
    CHECK(false);
}
struct Thread {
    AvsDescriptors d{32};
    AvsMutexes m{d, 8};
    Thread() {
        auto id = reinterpret_cast<uintptr_t>(this);
        AvsThreadLocal::bind(id);
        m.registerCurrentThread(id);
    }
    ~Thread() {
        m.unregisterCurrentThread();
        AvsThreadLocal::unbind(reinterpret_cast<uintptr_t>(this));
    }
};
struct Rig {
    Thread thread;
    AvsMountRegistry registry;
    test::DisplayRecorder gpu{3};
    OriginalBm2d bm;
    explicit Rig(const fs::path &root) {
        registry.registerReadOnlyDefaultFilesystem();
        CHECK(registry.mount({"/", fs::canonical(root).string(), "fs", "posix=0"}) > 0);
        gpu.order = "WGDPTB";
        gpu.data = OriginalDeviceSetup::prepare(true, 0);
        bm.start(thread.d, thread.m, gpu, {});
    }
    void cleanup() {
        bm.stop();
        bm.stop();
        CHECK(registry.unmount("/") == 0 && gpu.sheets.empty() && gpu.uploaded == gpu.released);
    }
};
struct Temporary {
    fs::path root;
    explicit Temporary(fs::path dir) : root(std::move(dir)) {
        CHECK(fs::create_directory(root));
        Fixture::install(root);
    }
    ~Temporary() {
        Fixture::remove(root);
        std::error_code e;
        fs::remove(root, e);
    }
};
std::string fingerprint(const void *p, size_t length) {
    LegacyMd5 hash;
    hash.update(static_cast<const uint8_t *>(p), length);
    std::ostringstream out;
    out << std::hex << std::setfill('0');
    for (auto b : hash.finish())
        out << std::setw(2) << unsigned(b);
    return out.str();
}
void checkImage(Rig &rig) {
    auto &font = rig.bm.fonts();
    const auto &s = font.state();
    CHECK(s.entered && s.atlas && s.loaded && s.uploaded && s.styleCount == 15 &&
          s.regionalCalls == 267);
    CHECK(s.glyphs + s.hits + s.missing == s.requests && s.glyphs < Fonts::capacity);
    CHECK(s.highestRow < 4096 && s.rectangles <= s.glyphs);
    const auto &gpu = rig.gpu.sheets.at(Fonts::textureId);
    CHECK(gpu.size() == 4096u * 4096u * 4 &&
          !std::memcmp(gpu.data(), font.pixels().data(), gpu.size()));
    for (uint32_t i = 1; i <= s.glyphs; ++i) {
        const auto &g = font.record(i);
        CHECK(font.lookup(g.style, g.code) == &g && g.active);
        if (g.x == -1)
            CHECK(g.y == -1 && g.width == -1 && g.height == -1);
        else
            CHECK(g.x >= 0 && g.y >= 0 && g.x + g.width < 4096 && g.y + g.height < 4096);
    }
    for (uint32_t i = 1; i < s.rectangles; ++i) {
        const auto &a = font.rectangle(i - 1), &b = font.rectangle(i);
        CHECK(std::tie(a.y, a.x) < std::tie(b.y, b.x));
    }
    rejects([&] { font.record(s.glyphs + 1); });
    rejects([&] { font.rectangle(s.rectangles); });
}
void inspect(const fs::path &root) {
    const auto module = readFile((root / "modules/reflecbeat.dll").string());
    auto t = OriginalFontTables::read(module);
    CHECK(t.phrases.size() == 267);
    {
        Rig rig(root);
        rig.bm.startFonts(t, rig.registry, test::windowsFonts());
        checkImage(rig);
        auto &f = rig.bm.fonts();
        const auto &s = f.state();
        CHECK(s.bytes == 12040048 && s.faceCount == 10 && s.fileCount == 4 && !s.regionalFailures);
        CHECK(s.requests == 85111 && s.glyphs == 27523 && s.missing == 0);
        Bytes keys;
        for (uint32_t i = 1; i <= s.glyphs; ++i) {
            const auto &g = f.record(i);
            keys.insert(keys.end(), {g.style, uint8_t(g.code), uint8_t(g.code >> 8)});
        }
        std::cout << "host " << s.fileCount << ' ' << s.faceCount << ' ' << s.bytes << ' '
                  << s.requests << ' ' << s.glyphs << ' ' << s.rectangles << ' ' << s.highestRow
                  << ' ' << s.hits << ' ' << assetMD5(keys) << '\n';
        OriginalProcesses processes;
        processes.start(OriginalProcessTable::read(module),
                        [](size_t n) { return std::make_unique<uint8_t[]>(n); });
        OriginalProcesses::BootServices services{[] {}, [](unsigned) {},
                                                 [] { return std::array<uint32_t, 2>{1, 2}; }};
        const auto text = OriginalBootText::read(module);
        CHECK(processes.update(services));
        OriginalEntryIdentity id;
        id.apply({'M', 'B', 'R', 'J', 'A', 'A', '2', '0', '1', '9', '1', '2', '1', '1', '0', '0'});
        const auto lines = processes.draw(text, id).labels;
        std::array<uint8_t, 202> flags{};
        f.beginFrame();
        const auto vertices = f.compose(lines, flags.data());
        CHECK(vertices.size() == 960 && flags[0] == 160 && !flags[1]);
        std::cout << "geometry "
                  << fingerprint(vertices.data(), vertices.size() * sizeof(FontVertex)) << '\n';
        processes.finishFrame();
        // Join the deterministic unavailable-device fixture on the first
        // polling pass. The independent worker test uses actual AVS tasks.
        services.startDevice = [] { return true; };
        services.collectDevice = [] {
            OriginalDeviceBoot::State result;
            result.joined = result.workerError = true;
            result.status = result.detail = 3;
            return result;
        };
        services.showUsbError = [&](OriginalErrorStatus &errors) {
            errors.usbError(text.usb, false, [&](std::string_view v) { return f.decode932(v); });
        };
        std::vector<BootLabel> errorLines;
        for (unsigned tick = 1; tick < 80 && !processes.state().waitingForInput; ++tick) {
            CHECK(processes.update(services));
            errorLines = processes.draw(text, id).labels;
            processes.finishFrame();
        }
        CHECK(errorLines.size() == 33 && processes.state().waitingForInput);
        f.beginFrame();
        const auto popup = f.compose(errorLines, flags.data());
        CHECK(!popup.empty() && popup.size() % 6 == 0);
        std::cout << "dialog " << popup.size() << ' '
                  << fingerprint(popup.data(), popup.size() * sizeof(FontVertex)) << '\n';
        // No atlas pixels cross the test pipe. Only the metrics used by the
        // two instruction comparisons are required.
        std::set<uint32_t> characters;
        for (const auto &batch : {&lines, static_cast<const std::vector<BootLabel> *>(&errorLines)})
            for (const auto &line : *batch)
                if (!line.text.empty()) {
                    const auto codes = f.decode932(line.text);
                    characters.insert(codes.begin(), codes.end());
                }
        for (auto c : characters) {
            auto *g = f.lookup(2, char16_t(c));
            if (g)
                std::cout << "metric " << c << ' ' << g->x << ' ' << g->y << ' ' << g->width << ' '
                          << g->height << ' ' << g->originX << ' ' << g->top << ' ' << g->advance
                          << ' ' << g->lineHeight << '\n';
        }
        rig.cleanup();
    }
    // The instruction harness narrows each raster call to this small probe,
    // retaining the original style, charset, sizes, ordering and full atlas.
    t.initial = u" ABBA";
    t.fixed.fill(t.initial);
    t.encoded.fill(" ABBA");
    for (auto &item : t.phrases)
        item.text = t.initial;
    Rig rig(root);
    rig.bm.startFonts(t, rig.registry, std::make_shared<test::RecordingFonts>());
    checkImage(rig);
    const auto &font = rig.bm.fonts();
    const auto &s = font.state();
    auto work = rig.bm.inspect(OriginalBm2d::Image::work);
    std::cout << "probe " << s.glyphs << ' ' << s.rectangles << ' '
              << fingerprint(&font.record(1), s.glyphs * sizeof(Fonts::Glyph)) << ' '
              << fingerprint(&font.rectangle(0), s.rectangles * sizeof(Fonts::Rect)) << ' '
              << fingerprint(work.data, work.bytes) << ' '
              << fingerprint(font.pixels().data(), font.pixels().size() * 4) << '\n';
    rig.cleanup();
}
void synthetic(const fs::path &root) {
    const auto table = Fixture::table();
    {
        auto mixed = table;
        mixed.files[0] = "/data/fonts/MIXED.TTC";
        const auto lower = root/"data/fonts/mixed.ttc";
        fs::copy_file(root/table.files[0].substr(1),lower);
        Rig rig(root);
        rig.bm.startFonts(mixed,rig.registry,std::make_shared<test::RecordingFonts>());
        CHECK(rig.bm.fonts().state().uploaded);
        rig.bm.fonts().beginFrame();
        rig.cleanup();
        fs::remove(lower);
    }
    {
        Rig rig(root);
        size_t entries = 0;
        auto device = std::make_shared<test::RecordingFonts>();
        rig.bm.startFonts(table, rig.registry, device,
                          [&](auto p) { CHECK(size_t(p) == entries++); });
        const auto &f = rig.bm.fonts();
        const auto &s = f.state();
        CHECK(entries == 7 && device->selections == 282 && s.fileCount == 4 && s.faceCount == 4);
        CHECK(s.requests == 565 && s.glyphs == 37 && s.hits == 528 && !s.missing &&
              !s.regionalFailures);
        CHECK(s.rectangles == 36 && s.counts[0] == 3 && s.counts[3] == 2 && !s.counts[15]);
        CHECK(f.lookup(0, u' ')->x == -1 && f.lookup(0, u'A')->width == 3 &&
              f.lookup(3, u'B')->width == 5);
        CHECK(!f.lookup(6, u'x') && f.lookup(3, u'A')->advance == 7);
        auto &batch = rig.bm.fonts();
        std::array<uint8_t, 202> flags{};
        rejects([&] { batch.compose({}, flags.data()); });
        batch.beginFrame();
        const auto vertices = batch.compose({{7, 13, 0xff0080ff, "A?B"}}, flags.data());
        CHECK(vertices.size() == 12 && vertices[0].x == 8 && vertices[0].y == 15 &&
              vertices[6].x == 13);
        CHECK(vertices[0].color == 0xff0080ff && flags[0] == 2);
        CHECK(vertices[5].x == 11 && vertices[5].y == 17 &&
              vertices[1].u - vertices[0].u == 3.f / 4096.f);
        batch.beginFrame();
        const auto mixed = batch.compose(
            {{22, 50, 0xffffffff, "AB", false, 3}, {7, 13, 0xffffffff, "A"}}, flags.data());
        CHECK(mixed.size() == 18 && mixed[6].x - mixed[0].x == 7);
        CHECK(mixed[7].u - mixed[6].u == 5.f / 4096.f);
        CHECK(mixed[12].u == vertices[0].u && mixed[12].v == vertices[0].v);
        batch.beginFrame();
        const auto centered = batch.compose(
            {{384, 16, 0xffffffff, "A?B", true}, {384, 34, 0xffffffff, "A", true}}, flags.data());
        CHECK(centered.size() == 18 && centered[0].x == 380 && centered[6].x == 385 &&
              centered[12].x == 383);
        batch.beginFrame();
        auto caption = [&](unsigned width,unsigned age) {
            return batch.compose({{10,20,0xffffffff,"AAAA",false,2,false,width,age}},flags.data());
        };
        const auto squeezed = caption(10,0);
        CHECK(squeezed.size() == 24 && squeezed[5].x-squeezed[0].x == 1.5f);
        CHECK(squeezed[5].y-squeezed[0].y == 2.f && squeezed.back().x <= 20);
        batch.beginFrame();
        const auto paused = caption(8,119);
        batch.beginFrame();
        const auto moving = caption(8,120);
        CHECK(!paused.empty() && !moving.empty() && moving[0].x == paused[0].x-1);
        CHECK(paused.back().x == 18 && paused.back().u < moving.back().u);
        batch.beginFrame();
        const auto clipped = caption(8,121);
        CHECK(clipped[0].x == 10 && clipped[0].u > moving[0].u);
        for (const auto &point : clipped) CHECK(point.x >= 10 && point.x <= 18);
        auto stageCaption = [&](unsigned width,unsigned age) {
            batch.beginFrame();
            return batch.compose({{384,20,0xffffffff,"AAAA",true,2,false,width,age}},flags.data());
        };
        const auto shortTitle = stageCaption(40,0);
        CHECK(shortTitle.size() == 24 && shortTitle.front().x == 375);
        const auto fitTitle = stageCaption(10,0);
        CHECK(fitTitle.size() == 24 && fitTitle.front().x == 380 && fitTitle.back().x <= 389);
        const auto still = stageCaption(8,119), scroll = stageCaption(8,120);
        CHECK(!still.empty() && !scroll.empty() && scroll.front().x == still.front().x-1);
        for (const auto &point : scroll) CHECK(point.x >= 380 && point.x <= 388);
        batch.beginFrame();
        const auto formatted = batch.compose(
            {{384, 16, 0x80ffffff, "<color=2b6F07ff>A</color>B", true, 2, true}}, flags.data());
        CHECK(formatted.size() == 12 && formatted[0].color == 0x802b6f07 &&
              formatted[6].color == 0x80ffffff && formatted[0].x == centered[0].x);
        batch.beginFrame();
        CHECK(batch.compose({}, flags.data()).empty() && !flags[0]);
        batch.beginFrame();
        rejects([&] { batch.compose({{0, 0, 0, std::string(3000, 'A')}}, flags.data()); });
        checkImage(rig);
        rejects([&] { rig.bm.startFonts(table, rig.registry, device); });
        rig.cleanup();
        CHECK(device->releases == 1);
    }
    for (unsigned n : {1, 4, 7, 23}) {
        Rig rig(root);
        auto device = std::make_shared<test::RecordingFonts>();
        device->stopAt = n;
        rig.bm.startFonts(table, rig.registry, device);
        const auto &s = rig.bm.fonts().state();
        if (n <= 4)
            CHECK(s.failure == Fonts::Failure::registerFile && !s.atlas && s.fileCount == n - 1);
        else if (n == 7)
            CHECK(s.atlas && !s.loaded && s.failure == Fonts::Failure::style);
        else
            CHECK(s.loaded && s.regionalFailures == 1 && s.regionalCalls == 267);
        rig.cleanup();
        CHECK(device->releases == 1);
    }
    for (int n = 0; n < 7; ++n) {
        Rig rig(root);
        auto device = std::make_shared<test::RecordingFonts>();
        rejects([&] {
            rig.bm.startFonts(table, rig.registry, device, [&](auto part) {
                if (int(part) == n)
                    throw Error("Cancel");
            });
        });
        CHECK(device->releases == 1 && rig.gpu.sheets.empty());
        rig.cleanup();
    }
#ifdef _WIN32
    {
        Rig rig(root);
        rig.bm.startFonts(table, rig.registry, test::windowsFonts());
        checkImage(rig);
        CHECK(rig.bm.fonts().state().glyphs == 37);
        rig.cleanup();
    }
#endif
}
void tables() {
    const auto data = Fixture::font(0);
    CHECK(Fixture::sum(data) == 0xb1b0afba);
    const auto faces = OriginalFontFace::read(data);
    CHECK(faces.size() == 1 && faces[0].postScript == u"RBTestFaceA-Regular");
    const auto collection = OriginalFontFace::read(Fixture::collection());
    CHECK(collection.size() == 2 && collection[1].postScript == u"RBTestFaceB-Regular");
    auto copy = data;
    copy.resize(64);
    rejects([&] { OriginalFontFace::read(copy); });
    copy = data;
    Fixture::word(copy, 20, UINT32_MAX);
    rejects([&] { OriginalFontFace::read(copy); });
    copy = data;
    Fixture::word(copy, 0, 0x74746366);
    Fixture::word(copy, 8, 0);
    rejects([&] { OriginalFontFace::read(copy); });
    CHECK(!Fonts::locate(nullptr, 0, 4095, 1));
    Fonts::Rect row{0, 0, 0, 4094, 10};
    const auto xy = Fonts::locate(&row, 1, 4, 6);
    CHECK(xy && (*xy)[0] == 0 && (*xy)[1] == 11);
    std::array<uint32_t, 9> pixels{};
    FontCoverage mask{1, 1, 0, 0, 1, 1, {64}};
    Fonts::paint(pixels.data(), 3, mask, 1, 0xff000000);
    const uint32_t a = 255u * 255u * 64u / 0x40bfu;
    CHECK(pixels[0] == (a << 24) && pixels[4] == a * 0x01010101u);
    mask.coverage[0] = 65;
    rejects([&] { Fonts::paint(pixels.data(), 3, mask, 1, 0xff000000); });
}
void packing() {
    uint32_t n;
    int w, h;
    while (std::cin >> n >> w >> h) {
        CHECK(n <= 30000);
        std::vector<Fonts::Rect> data(n);
        for (auto &r : data)
            CHECK(std::cin >> r.x >> r.y >> r.width >> r.height);
        const auto point = Fonts::locate(data.data(), n, w, h);
        if (point)
            std::cout << (*point)[0] << ' ' << (*point)[1] << '\n';
        else
            std::cout << "-1 -1\n";
    }
}
} // namespace
int main(int argc, char **argv) {
    try {
        if (argc == 3 && std::string(argv[1]) == "--inspect") {
            inspect(fs::canonical(argv[2]));
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--packing") {
            packing();
            return 0;
        }
        CHECK(argc == 1);
        tables();
        Temporary temporary(fs::absolute(argv[0]).parent_path() / "generated-font-tests");
        synthetic(temporary.root);
        std::cout << "PASS private font loading, glyph packing, atlas coverage, cache, failure and "
                     "release\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
