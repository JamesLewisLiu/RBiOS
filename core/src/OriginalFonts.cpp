#include "rb/OriginalFonts.hpp"
#include "rb/AvsMountRegistry.hpp"
#include "rb/OriginalBm2d.hpp"
#include "rb/OriginalProcesses.hpp"
#include <algorithm>
#include <new>
#include <tuple>

namespace rb {
namespace {
template <typename T> void put(uint8_t *p, T value) {
    std::memcpy(p, &value, sizeof(value));
}
void rgba(uint8_t *p, uint32_t color) {
    for (unsigned i = 0; i < 4; ++i) {
        const auto shift = i == 3 ? 24 : 16 - 8 * i;
        put(p + 4 * i, float((color >> shift) & 255) / 255.f);
    }
}
uint32_t bucket(uint32_t style, char16_t code) {
    return (257 * style + code) % OriginalFonts::buckets;
}
bool ordered(const OriginalFonts::Rect &a, const OriginalFonts::Rect &b) {
    return std::tie(a.y, a.x) < std::tie(b.y, b.x);
}
} // namespace

std::optional<std::array<int32_t, 2>> OriginalFonts::locate(const Rect *rects, uint32_t used,
                                                            int32_t w, int32_t h) {
    // 10026170 scans a list ordered by y, then x. On overlap advance to
    // one pixel beyond that record; wrap to the highest visited bottom.
    if (w < 0 || h < 0 || w >= int(side) - 1 || h >= int(side) - 1 || used > capacity ||
        (!rects && used))
        return {};
    const int width = w + 1, height = h + 1, limit = int(side) - width;
    int x = 0, y = 0, bottom = 0;
    uint32_t k = 0;
    while (y < int(side) - height) {
        while (x < limit) {
            while (k < used) {
                const auto &r = rects[k];
                if (r.x < x + width && r.x + r.width + 1 > x && r.y < y + height &&
                    r.y + r.height + 1 > y)
                    break;
                ++k;
            }
            if (k == used)
                return std::array<int32_t, 2>{x, y};
            const auto &r = rects[k];
            x = r.x + r.width + 1;
            y = std::max(y, r.y);
            bottom = std::max(bottom, r.y + r.height + 1);
        }
        while (k + 1 < used && rects[k + 1].x > int(side) / 2) {
            const auto &r = rects[++k];
            bottom = std::max(bottom, r.y + r.height + 1);
        }
        x = 0;
        y = bottom;
    }
    return {};
}
void OriginalFonts::paint(uint32_t *pixels, uint32_t pitch, const FontCoverage &glyph,
                          uint32_t border, uint32_t shade) {
    // Cold styles use zero or one outline pixel, never synthetic bold fonts.
    if (!pixels || border > 1 || glyph.width > side - 2 * border ||
        glyph.height > side - 2 * border || pitch < glyph.width + 2 * border ||
        glyph.coverage.size() != size_t(glyph.width) * glyph.height)
        throw Error("Invalid game glyph bitmap");
    const auto w = glyph.width + 2 * border, h = glyph.height + 2 * border;
    auto alpha = [](uint32_t color, uint8_t mask) {
        if (mask > 64)
            throw Error("Invalid gray8 coverage");
        return 255u * (color >> 24) * mask / 0x40bfu;
    };
    const auto rgb = shade & 0xffffffu;
    for (uint32_t y = 0; y < h; ++y)
        std::fill_n(pixels + pitch * y, w, 0u);
    for (uint32_t y = 0; y < glyph.height; ++y)
        for (uint32_t x = 0; x < glyph.width; ++x) {
            auto a = alpha(shade, glyph.coverage[y * glyph.width + x]);
            pixels[(y + border) * pitch + x + border] = rgb | (a << 24);
        }
    if (!border)
        return;
    // The original uses the low byte as scratch until the entire maximum
    // filter is computed. The center pixel is not one of its eight inputs.
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x) {
            uint32_t highest = 0;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    if ((dx || dy) && x + dx < w && y + dy < h)
                        highest = std::max(highest, pixels[(y + dy) * pitch + x + dx] >> 24);
            auto &dst = pixels[y * pitch + x];
            dst = (dst & 0xffffff00u) | highest;
        }
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x) {
            auto &dst = pixels[y * pitch + x];
            dst = rgb | (((shade >> 24) * (dst & 255) / 255) << 24);
        }
    for (uint32_t y = 0; y < glyph.height; ++y)
        for (uint32_t x = 0; x < glyph.width; ++x) {
            const auto a = alpha(UINT32_MAX, glyph.coverage[y * glyph.width + x]);
            auto &dst = pixels[(y + border) * pitch + x + border];
            uint32_t mixed = std::min(255u, (dst >> 24) + a) << 24;
            for (unsigned shift = 0; shift < 24; shift += 8)
                mixed |= ((255 * a + (255 - a) * ((dst >> shift) & 255)) / 255) << shift;
            dst = mixed;
        }
}
struct OriginalFonts::Impl {
    State info;
    Bm2dDevice *gpu = nullptr;
    std::shared_ptr<OriginalFontDevice> device;
    std::vector<OriginalFontFace> faces;
    std::array<uint8_t, 80> owner{};
    uint8_t *work = nullptr, *texture = nullptr;
    std::array<Bm2dMemory::Block, 5> blocks;
    std::vector<uint32_t> pixels;
    Glyph *glyphs = nullptr;
    Rect *rects = nullptr;
    std::array<std::unique_ptr<uint32_t[]>, 2> lookupWork;
    std::unique_ptr<uint32_t[]> ids, heads, next, prev;
    uint32_t cursor = 1, drawCursor = 0;
    ~Impl() {
        if (info.atlas) {
            gpu->bmReleaseSheet(textureId);
            std::memset(texture, 0, 28);
        }
        if (device)
            device->close();
        if (work)
            std::memset(work, 0, 0x1180);
    }
    std::string failureDetail;
    bool files(const OriginalFontTables &table, AvsMountRegistry &registry, const Cancel &cancel) {
        for (const auto &path : table.files) {
            if (cancel)
                cancel();
            std::unique_ptr<AvsMountedFile> file;
            failureDetail = path;
            auto status = registry.open(path, file, 1, 0644);
            // The four DLL names use mixed case. The shipped directory
            // uses lowercase filenames, including on case-sensitive iPads.
            if (status == int32_t(0x80070002u) || status == int32_t(0x8007007cu)) {
                auto lower = path;
                for (size_t i = lower.find_last_of('/')+1; i < lower.size(); ++i)
                    if (lower[i] >= 'A' && lower[i] <= 'Z') lower[i] += 'a'-'A';
                if (lower != path) status = registry.open(lower,file,1,0644);
            }
            if (status < 0) {
                failureDetail += " (AVS " + std::to_string(status) + ")";
                info.failure = Failure::open;
                return false;
            }
            AvsFileStat stat;
            if (!file->stat(stat) || !stat.size || stat.size > 32 * 1024 * 1024) {
                info.failure = Failure::read;
                return false;
            }
            Bytes data(size_t(stat.size));
            if (file->read(data.data(), uint32_t(data.size())) != int32_t(data.size())) {
                info.failure = Failure::read;
                return false;
            }
            file->close();
            std::vector<OriginalFontFace> input;
            try {
                input = OriginalFontFace::read(data);
            } catch (const Error &) {
                info.failure = Failure::registerFile;
                return false;
            }
            if (!device->add(data, input)) {
                info.failure = Failure::registerFile;
                return false;
            }
            faces.insert(faces.end(), input.begin(), input.end());
            ++info.fileCount;
            info.faceCount += uint32_t(input.size());
            info.bytes += uint32_t(data.size());
        }
        return true;
    }
    bool atlas() {
        pixels.resize(side * side);
        if (!gpu->bmUploadSheet(textureId, side, side,
                                reinterpret_cast<const uint8_t *>(pixels.data())))
            return false;
        info.atlas = true;
        put(texture, textureId);
        put(texture + 4, uint16_t(side));
        put(texture + 6, uint16_t(side));
        put(texture + 8, textureId);
        put(texture + 12, 3u);
        put(texture + 16, 3u);
        put(texture + 20, 1u);
        put(texture + 24, 1u);
        return true;
    }
    void allocate(Bm2dMemory &memory) {
        // 100286E0. Keep all five BM2D blocks in the same allocator as the
        // existing slot owner. Index zero of the glyph pool is the null link.
        auto block = [&](unsigned id, uint32_t bytes) {
            blocks[id] = memory.allocate(bytes);
            std::memset(blocks[id].get(), 0, bytes);
            return blocks[id].get();
        };
        block(0, 168 * 3000);
        auto *states = block(1, 24 * 3000);
        for (unsigned i = 0; i < 3000; ++i)
            put(states + i * 24 + 20, 0x80000000u);
        auto *g = block(2, sizeof(Glyph) * capacity);
        glyphs = (::new (g) std::array<Glyph, capacity>{})->data();
        auto *r = block(3, sizeof(Rect) * capacity);
        rects = (::new (r) std::array<Rect, capacity>{})->data();
        for (auto &p : lookupWork)
            p = std::make_unique<uint32_t[]>(101);
        ids = std::make_unique<uint32_t[]>(3000);
        block(4, 168 * 3000);
        heads = std::make_unique<uint32_t[]>(buckets);
        next = std::make_unique<uint32_t[]>(capacity);
        prev = std::make_unique<uint32_t[]>(capacity);
    }
    const Glyph *lookup(uint8_t style, char16_t code) const {
        if (!heads)
            return nullptr;
        for (auto k = heads[bucket(style, code)]; k; k = next[k]) {
            const auto &g = glyphs[k];
            if (g.active && g.style == style && g.code == code)
                return &g;
        }
        return nullptr;
    }
    bool insert(uint8_t id, char16_t c, const OriginalFontTables::Style &style,
                const FontCoverage &mask) {
        if (cursor >= capacity)
            return false;
        const auto border = style.outline;
        if (border > 1 || mask.width > side || mask.height > side)
            return false;
        const auto k = cursor;
        auto &g = glyphs[k];
        g = {id, 1, 0, -1, -1, -1, -1, mask.originX, mask.top, mask.advance, mask.lineHeight, c, 0};
        if (mask.width && mask.height) {
            g.width = int32_t(mask.width + 2 * border);
            g.height = int32_t(mask.height + 2 * border);
            const auto point = locate(rects, info.rectangles, g.width, g.height);
            if (!point)
                return false;
            g.x = (*point)[0];
            g.y = (*point)[1];
            // The source checks y at row boundaries. A collision can also
            // raise y within a row; never let an edge case overrun the atlas.
            if (g.x < 0 || g.y < 0 || g.x + g.width > int(side) || g.y + g.height > int(side))
                return false;
            paint(pixels.data() + g.y * side + g.x, side, mask, border, style.color);
            g.advance += 2 * int32_t(border);
            g.lineHeight += 2 * int32_t(border);
            const Rect rect{id, g.x, g.y, g.width, g.height};
            auto *end = rects + info.rectangles;
            auto *at = std::upper_bound(rects, end, rect, ordered);
            std::move_backward(at, end, end + 1);
            *at = rect;
            ++info.rectangles;
            info.highestRow = std::max(info.highestRow, uint32_t(g.y + g.height));
        }
        auto &head = heads[bucket(id, c)];
        next[k] = head;
        prev[k] = 0;
        if (head)
            prev[head] = k;
        head = k;
        ++cursor;
        ++info.glyphs;
        ++info.counts[id];
        return true;
    }
    bool preload(uint32_t index, const OriginalFontTables::Style &style, std::u16string_view text,
                 const Cancel &cancel) {
        failureDetail = "style " + std::to_string(index);
        if (index >= 32 || style.name.size() >= 32)
            return false;
        auto found = std::find_if(faces.begin(), faces.end(), [&](const auto &face) {
            return std::find(face.names.begin(), face.names.end(), style.name) != face.names.end();
        });
        if (found == faces.end() || !device->select(*found, style))
            return false;
        for (char16_t code : text) {
            if (!code)
                break;
            if ((info.requests++ & 255u) == 0 && cancel)
                cancel();
            if (lookup(uint8_t(index), code)) {
                ++info.hits;
                continue;
            }
            const auto bitmap = device->glyph(code);
            if (!bitmap) {
                ++info.missing;
                continue;
            }
            if (!insert(uint8_t(index), code, style, *bitmap)) {
                failureDetail += " atlas packing at glyph " + std::to_string(info.glyphs);
                return false;
            }
        }
        // 10028A70 publishes the style only after processing its full string.
        auto *p = work + index * 140;
        put(p, style.size);
        put(p + 4, 0u);
        put(p + 8, style.outline);
        rgba(p + 12, 0xffffffffu);
        rgba(p + 28, style.color);
        std::memcpy(p + 44, style.name.c_str(), (style.name.size() + 1) * sizeof(char16_t));
        return true;
    }
    void start(const OriginalFontTables &table, AvsMountRegistry &registry, Bm2dMemory &memory,
               const Before &before, const Cancel &cancel) {
        const auto enter = [&](Part part) {
            if (before)
                before(part);
        };
        enter(Part::owner);
        info.entered = true;
        put(owner.data(), 2u);
        rgba(owner.data() + 12, UINT32_MAX);
        put(owner.data() + 36, 1.f);
        put(owner.data() + 40, 1.f);
        enter(Part::files);
        if (!device)
            throw Error("Game font adapter unavailable");
        if (!files(table, registry, cancel))
            return;
        enter(Part::workspace);
        enter(Part::atlas);
        if (!atlas()) {
            info.failure = Failure::atlas;
            return;
        }
        allocate(memory);
        enter(Part::initial);
        if (!preload(0, table.styles[0], table.initial, cancel)) {
            info.failure = Failure::initial;
            return;
        }
        ++info.styleCount;
        enter(Part::styles);
        std::array<std::u16string, 2> converted;
        for (uint32_t id = 1; id < table.styles.size(); ++id) {
            const auto &style = table.styles[id];
            if (style.selector == -1)
                continue;
            const auto selector = uint32_t(style.selector);
            if (selector >= 5)
                throw Error("Invalid game font character selector");
            if (selector >= 3 && converted[selector - 3].empty()) {
                converted[selector - 3] = device->decode932(table.encoded[selector - 3]);
                if (converted[selector - 3].empty() && !table.encoded[selector - 3].empty())
                    throw Error("Game font encoding unavailable");
            }
            const auto &text = selector < 3 ? table.fixed[selector] : converted[selector - 3];
            if (!preload(id, style, text, cancel)) {
                info.failure = Failure::style;
                return;
            }
            ++info.styleCount;
        }
        enter(Part::regional);
        for (const auto &phrase : table.phrases) {
            ++info.regionalCalls;
            if (!preload(phrase.style, table.styles.at(phrase.style), phrase.text, cancel))
                ++info.regionalFailures;
        }
        // Coalesce UnlockRect traffic before the first draw. No scene can
        // sample the texture during the synchronous startup preload loop.
        info.uploaded = gpu->bmUpdateSheet(textureId, side, side,
                                           reinterpret_cast<const uint8_t *>(pixels.data()));
        if (!info.uploaded) {
            info.failure = Failure::upload;
            return;
        }
        info.loaded = true;
    }
};
OriginalFonts::OriginalFonts() : impl_(std::make_unique<Impl>()) {}
OriginalFonts::~OriginalFonts() = default;
void OriginalFonts::start(const OriginalFontTables &t, AvsMountRegistry &vfs,
                          std::shared_ptr<OriginalFontDevice> d, Bm2dMemory &memory,
                          Bm2dDevice &gpu, uint8_t *texture, uint8_t *work, const Before &before,
                          const Cancel &cancel) {
    auto &s = *impl_;
    s.gpu = &gpu;
    s.device = std::move(d);
    s.work = work;
    s.texture = texture;
    s.start(t, vfs, memory, before, cancel);
}
const OriginalFonts::State &OriginalFonts::state() const {
    return impl_->info;
}
const OriginalFonts::Glyph *OriginalFonts::lookup(uint8_t style, char16_t code) const {
    return impl_->lookup(style, code);
}
const OriginalFonts::Glyph &OriginalFonts::record(uint32_t index) const {
    if (!index || index > impl_->info.glyphs)
        throw Error("Game font record index");
    return impl_->glyphs[index];
}
const OriginalFonts::Rect &OriginalFonts::rectangle(uint32_t index) const {
    if (index >= impl_->info.rectangles)
        throw Error("Game font rectangle index");
    return impl_->rects[index];
}
const std::vector<uint32_t> &OriginalFonts::pixels() const {
    return impl_->pixels;
}
std::u16string OriginalFonts::decode932(std::string_view text) const {
    if (!impl_->device)
        throw Error("Unbound game font device");
    return impl_->device->decode932(text);
}
void OriginalFonts::beginFrame() {
    auto &s = *impl_;
    if (!s.info.uploaded) {
        static constexpr const char *steps[] = {"not initialized","file open","file read",
            "face registration","Metal allocation","initial preload","style preload","Metal upload"};
        const auto failure = s.info.failure;
        const bool gpu = failure == Failure::atlas || failure == Failure::upload;
        throw Error(std::string("Font atlas failed during ") + steps[unsigned(failure)] +
                    (gpu ? " (4096x4096)" : " " + s.failureDetail) +
                    ". Files " + std::to_string(s.info.fileCount) +
                    ", glyphs " + std::to_string(s.info.glyphs));
    }
    std::memset(s.blocks[0].get(), 0, 168 * 3000);
    for (auto &links : s.lookupWork)
        std::fill_n(links.get(), 101, 0u);
    s.drawCursor = 1;
}
std::vector<FontVertex> OriginalFonts::compose(const std::vector<BootLabel> &labels,
                                               uint8_t *flags,size_t *cabinetBegin) {
    auto &s = *impl_;
    if (s.drawCursor != 1 || !flags)
        throw Error("Missing font frame reset");
    // 10075ED0 -> 10027BF0 -> 10026E30, cold CTxt defaults: style 2,
    // unit scale, left/top anchor, no gradient, level 0, no clip rectangle.
    put(s.owner.data(), 2u);
    put(s.owner.data() + 4, 0u);
    put(s.owner.data() + 8, 0u);
    auto &first = s.lookupWork[0][0], &last = s.lookupWork[1][0];
    for (const auto &label : labels) {
        if (label.text.empty() && label.wideText.empty())
            continue;
        auto codes = label.wideText.empty() ? s.device->decode932(label.text) : label.wideText;
        if (codes.empty())
            throw Error("Invalid game label encoding");
        put(s.owner.data(), uint32_t(label.style));
        rgba(s.owner.data() + 12, label.color);
        auto color = label.color;
        float pen = float(label.x);
        int lineY = label.y, lineHeight = 0;
        float scaleX = 1.f;
        const auto leftEdge = pen-(label.centered ? float(label.captionWidth/2) : 0.f);
        const auto rightEdge = leftEdge+float(label.captionWidth);
        if (label.captionWidth) {
            if (label.formatted || label.rightAligned) throw Error("Invalid song caption alignment");
            // 10129060 measures the original string before duplicating it.
            // A caption up to twice the box width scales in X only.
            unsigned advance = 0;
            for (size_t i = 0; i < codes.size(); ++i) {
                const auto c = codes[i];
                if (c == u'<' && i+1 < codes.size() && codes[i+1] == u'<') ++i;
                if (const auto *g = s.lookup(label.style,c)) advance += unsigned(std::max(0,g->advance));
            }
            if (advance > 2*label.captionWidth) {
                // 10129020 waits 120 ticks. The wrap frame resets both
                // counters, including the pause at the start of each cycle.
                const auto *space = s.lookup(label.style,u' ');
                const unsigned period = advance+4*unsigned(space ? std::max(0,space->advance) : 0);
                const auto tick = label.captionAge%(period+119);
                pen = leftEdge;
                if (tick >= 120) pen -= float(tick-119);
                codes += u"    "+codes;
            } else if (advance > label.captionWidth) {
                pen = leftEdge;
                scaleX = float(label.captionWidth)/float(advance);
            } else if (label.centered) {
                pen -= float(advance/2);
            }
        }
        const auto start = s.drawCursor;
        auto lineStart = start;
        auto alignLine = [&] {
            if (label.captionWidth || (!label.centered && !label.rightAligned)) return;
            const auto shift = int32_t((double(pen)-label.x)*(label.rightAligned ? -1. : -0.5));
            for (uint32_t k = lineStart; k < s.drawCursor; ++k) {
                for (unsigned v = 0; v < 6; ++v) {
                    auto *point = s.blocks[0].get()+168*k+v*sizeof(FontVertex);
                    float x;
                    std::memcpy(&x,point,sizeof(x));
                    put(point,x+float(shift));
                }
            }
            lineStart = s.drawCursor;
        };
        if (cabinetBegin && label.cabinetLayer && *cabinetBegin == SIZE_MAX)
            *cabinetBegin = 6u*(start-1);
        for (size_t i = 0; i < codes.size(); ++i) {
            const auto c = codes[i];
            // Only the PE's formatted captions interpret color runs. Ordinary
            // labels (including user names) keep literal angle brackets.
            if (label.formatted && c == u'<') {
                if (codes.compare(i,8,u"</color>") == 0) {
                    color = label.color;
                    i += 7;
                    continue;
                }
                if (i+15 < codes.size() && codes.compare(i,7,u"<color=") == 0 && codes[i+15] == u'>') {
                    uint32_t value = 0;
                    for (size_t j = i+7; j < i+15; ++j) {
                        const auto h = codes[j];
                        if (h >= u'0' && h <= u'9') value = (value<<4) | (h-u'0');
                        else if (h >= u'a' && h <= u'f') value = (value<<4) | (h-u'a'+10);
                        else if (h >= u'A' && h <= u'F') value = (value<<4) | (h-u'A'+10);
                        else throw Error("Invalid caption color");
                    }
                    color = (value>>8) | (((value&255)*(label.color>>24)/255)<<24);
                    i += 15;
                    continue;
                }
            }
            // 10026E30 consumes a doubled '<' as one literal character.
            if (c == u'<' && i + 1 < codes.size() && codes[i + 1] == u'<')
                ++i;
            if (c == u'\n') {
                alignLine();
                lineY += lineHeight;
                pen = float(label.x);
                continue;
            }
            const auto *g = s.lookup(label.style, c);
            if (!g)
                continue;
            lineHeight = g->lineHeight;
            if (g->width > 0 && g->height > 0) {
                const float x = float(int(double(pen) + g->originX*scaleX + 0.5));
                const float y = float(int(double(lineY) + g->top + 0.5));
                if (label.captionWidth && (x >= rightEdge || x+g->width*scaleX <= leftEdge)) {
                    pen += float(g->advance)*scaleX;
                    continue;
                }
                if (s.drawCursor >= 3000)
                    throw Error("Boot font display buffer overflow");
                const auto k = s.drawCursor++;
                // 10026390. Pixel centers are already encoded in UVs, not XY.
                auto vertex = [&](int dx, int dy) {
                    const float sx = x+dx*scaleX;
                    const float clipped = label.captionWidth ? std::clamp(sx,leftEdge,rightEdge) : sx;
                    const float sourceX = dx+(clipped-sx)/scaleX;
                    return FontVertex{clipped,
                                      y + dy,
                                      0.f,
                                      1.f,
                                      color,
                                      (g->x + sourceX + 0.5f) / side,
                                      (g->y + dy + 0.5f) / side};
                };
                const auto tl = vertex(0, 0), tr = vertex(g->width, 0), bl = vertex(0, g->height);
                const FontVertex quad[] = {tl, tr, bl, tr, bl, vertex(g->width, g->height)};
                static_assert(sizeof(quad) == 168);
                std::memcpy(s.blocks[0].get() + 168 * k, quad, sizeof(quad));
                auto *draw = s.blocks[1].get() + 24 * k;
                std::memset(draw, 0, 24);
                put(draw + 8, 768u);
                put(draw + 12, 1360u);
                if (last)
                    s.ids[last] = k;
                else
                    first = k;
                s.ids[k] = 0;
                last = k;
            }
            pen += float(g->advance)*scaleX;
        }
        alignLine();
        if (label.middle) {
            const auto shift = float((lineY-label.y+lineHeight)/2);
            for (uint32_t k = start; k < s.drawCursor; ++k) {
                for (unsigned v = 0; v < 6; ++v) {
                    auto *point = s.blocks[0].get()+168*k+v*sizeof(FontVertex)+sizeof(float);
                    float y;
                    std::memcpy(&y,point,sizeof(y));
                    put(point,y-shift);
                }
            }
        }
    }
    // 10025C80 uses the linked draw order. All boot labels share one state.
    uint32_t count = 0;
    for (auto k = first; k; k = s.ids[k]) {
        std::memcpy(s.blocks[4].get() + 168 * count++, s.blocks[0].get() + 168 * k, 168);
    }
    put(flags, uint16_t(count));
    std::vector<FontVertex> result(6 * count);
    if (count)
        std::memcpy(result.data(), s.blocks[4].get(), count * 168);
    s.drawCursor = 0;
    return result;
}
} // namespace rb
