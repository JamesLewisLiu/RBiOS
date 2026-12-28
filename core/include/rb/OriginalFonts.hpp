#pragma once
#include "rb/Binary.hpp"
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>

namespace rb {
struct BootLabel;
struct FontVertex {
    float x, y, z, rhw;
    uint32_t color;
    float u, v;
};
static_assert(sizeof(FontVertex) == 28);
class AvsMountRegistry;
class Bm2dDevice;
class Bm2dMemory;
struct OriginalFontTables {
    struct Style {
        std::u16string name;
        uint32_t size = 0, outline = 0, color = 0xffffffffu;
        int32_t selector = -1;
        uint8_t charset = 128;
    };
    struct Phrase {
        uint32_t style;
        std::u16string text;
    };
    std::array<std::string, 4> files;
    std::array<Style, 20> styles;
    std::u16string initial;
    std::array<std::u16string, 3> fixed;
    std::array<std::string, 2> encoded;
    std::vector<Phrase> phrases;
    static OriginalFontTables read(const Bytes &pe);
};

// The original uses localized Windows family names. Link those names to a
// specific PostScript face before requesting any rasterization on Apple.
struct OriginalFontFace {
    std::u16string postScript;
    std::vector<std::u16string> names;
    static std::vector<OriginalFontFace> read(const Bytes &font);
};
struct FontCoverage {
    uint32_t width = 0, height = 0;
    int32_t originX = 0, top = 0, advance = 0, lineHeight = 0;
    Bytes coverage; // tightly packed rows, 0..64 like GGO_GRAY8_BITMAP
};
class OriginalFontDevice {
  public:
    virtual ~OriginalFontDevice() = default;
    virtual bool add(const Bytes &, const std::vector<OriginalFontFace> &) = 0;
    virtual std::u16string decode932(std::string_view) = 0;
    virtual bool select(const OriginalFontFace &, const OriginalFontTables::Style &) = 0;
    virtual std::optional<FontCoverage> glyph(char16_t) = 0;
    virtual void close() noexcept = 0;
};
class OriginalFonts {
  public:
    static constexpr unsigned side = 4096, capacity = 30000, buckets = 10007,
                              textureId = uint32_t(-99);
    struct Glyph {
        uint8_t style, active;
        uint16_t reserved;
        int32_t x, y, width, height, originX, top, advance, lineHeight;
        char16_t code;
        uint16_t padding;
    };
    struct Rect {
        int32_t style, x, y, width, height;
    };
    static_assert(sizeof(Glyph) == 40 && sizeof(Rect) == 20);
    enum class Part { owner, files, workspace, atlas, initial, styles, regional };
    using Before = std::function<void(Part)>;
    using Cancel = std::function<void()>;
    enum class Failure { none, open, read, registerFile, atlas, initial, style, upload };
    struct State {
        bool entered = false, atlas = false, loaded = false, uploaded = false;
        Failure failure = Failure::none;
        uint32_t fileCount = 0, bytes = 0, faceCount = 0, styleCount = 0, regionalCalls = 0,
                 regionalFailures = 0;
        uint32_t requests = 0, hits = 0, glyphs = 0, rectangles = 0, missing = 0, highestRow = 0;
        std::array<uint32_t, 32> counts{};
    };
    OriginalFonts();
    ~OriginalFonts();
    OriginalFonts(const OriginalFonts &) = delete;
    OriginalFonts &operator=(const OriginalFonts &) = delete;
    const State &state() const;
    const Glyph *lookup(uint8_t style, char16_t code) const;
    const Glyph &record(uint32_t index) const;
    const Rect &rectangle(uint32_t index) const;
    const std::vector<uint32_t> &pixels() const;
    std::u16string decode932(std::string_view) const;
    void beginFrame();
    std::vector<FontVertex> compose(const std::vector<BootLabel> &, uint8_t *flags,
                                    size_t *cabinetBegin = nullptr);
    // 10026170 and 10026730 use this scan order, including strict edge tests.
    static std::optional<std::array<int32_t, 2>> locate(const Rect *, uint32_t used, int32_t w,
                                                        int32_t h);
    static void paint(uint32_t *pixels, uint32_t pitch, const FontCoverage &, uint32_t border,
                      uint32_t shade);

  private:
    friend class OriginalBm2d;
    struct Impl;
    std::unique_ptr<Impl> impl_;
    void start(const OriginalFontTables &, AvsMountRegistry &, std::shared_ptr<OriginalFontDevice>,
               Bm2dMemory &, Bm2dDevice &, uint8_t *texture, uint8_t *work, const Before &,
               const Cancel &);
};
} // namespace rb
