#pragma once
#include "rb/OriginalFonts.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <algorithm>
#include <windows.h>

namespace rb::test {
// Host-only comparison adapter: the same private Win32 font lifetime as
// 10075E10. No font file is installed, persisted or broadcast to other apps.
class WindowsFontDevice final : public OriginalFontDevice {
    HDC dc_ = nullptr;
    HFONT font_ = nullptr;
    HGDIOBJ old_ = nullptr;
    TEXTMETRICW metrics_{};
    std::vector<HANDLE> handles_;
    void releaseFont() noexcept {
        if (old_)
            SelectObject(dc_, old_);
        old_ = nullptr;
        if (font_)
            DeleteObject(font_);
        font_ = nullptr;
    }

  public:
    ~WindowsFontDevice() override {
        close();
    }
    bool add(const Bytes &data, const std::vector<OriginalFontFace> &) override {
        DWORD count = 0;
        auto handle = AddFontMemResourceEx(const_cast<uint8_t *>(data.data()), DWORD(data.size()),
                                           nullptr, &count);
        if (!handle)
            return false;
        handles_.push_back(handle);
        return true;
    }
    std::u16string decode932(std::string_view text) override {
        const int n = MultiByteToWideChar(932, 0, text.data(), int(text.size()), nullptr, 0);
        if (!n)
            return {};
        std::wstring out(size_t(n), 0);
        if (MultiByteToWideChar(932, 0, text.data(), int(text.size()), out.data(), n) != n)
            return {};
        return {out.begin(), out.end()};
    }
    bool select(const OriginalFontFace &face, const OriginalFontTables::Style &style) override {
        if (!dc_)
            dc_ = CreateCompatibleDC(nullptr);
        if (!dc_)
            return false;
        releaseFont();
        LOGFONTW lf{};
        lf.lfHeight = -int(style.size);
        lf.lfWeight = 400;
        lf.lfCharSet = style.charset;
        lf.lfOutPrecision = 7;
        lf.lfQuality = 2;
        lf.lfPitchAndFamily = 1;
        if (style.name.size() >= LF_FACESIZE)
            return false;
        std::copy(style.name.begin(), style.name.end(), lf.lfFaceName);
        font_ = CreateFontIndirectW(&lf);
        if (!font_)
            return false;
        old_ = SelectObject(dc_, font_);
        wchar_t actual[128]{};
        if (!old_ || !GetTextMetricsW(dc_, &metrics_) || !GetTextFaceW(dc_, 128, actual))
            return false;
        const std::u16string chosen(actual, actual + std::wcslen(actual));
        return std::find(face.names.begin(), face.names.end(), chosen) != face.names.end();
    }
    std::optional<FontCoverage> glyph(char16_t code) override {
        MAT2 transform{};
        transform.eM11.value = 1;
        transform.eM22.value = 1;
        GLYPHMETRICS gm{};
        const auto n = GetGlyphOutlineW(dc_, code, GGO_GRAY8_BITMAP, &gm, 0, nullptr, &transform);
        if (n == GDI_ERROR)
            return std::nullopt;
        FontCoverage out{0,
                         0,
                         int32_t(gm.gmptGlyphOrigin.x),
                         int32_t(metrics_.tmAscent - gm.gmptGlyphOrigin.y),
                         gm.gmCellIncX,
                         int32_t(metrics_.tmHeight),
                         {}};
        if (!n)
            return out;
        Bytes bytes(n);
        if (GetGlyphOutlineW(dc_, code, GGO_GRAY8_BITMAP, &gm, n, bytes.data(), &transform) != n)
            return std::nullopt;
        const uint32_t pitch = (gm.gmBlackBoxX + 3) & ~3u;
        if (uint64_t(pitch) * gm.gmBlackBoxY > bytes.size())
            throw Error("Unexpected GDI glyph range");
        out.width = gm.gmBlackBoxX;
        out.height = gm.gmBlackBoxY;
        out.coverage.resize(size_t(out.width) * out.height);
        for (uint32_t y = 0; y < out.height; ++y)
            std::memcpy(out.coverage.data() + y * out.width, bytes.data() + y * pitch, out.width);
        return out;
    }
    void close() noexcept override {
        releaseFont();
        if (dc_)
            DeleteDC(dc_);
        dc_ = nullptr;
        for (auto it = handles_.rbegin(); it != handles_.rend(); ++it)
            RemoveFontMemResourceEx(*it);
        handles_.clear();
    }
};
inline std::shared_ptr<OriginalFontDevice> windowsFonts() {
    return std::make_shared<WindowsFontDevice>();
}
} // namespace rb::test
#else
namespace rb::test {
inline std::shared_ptr<OriginalFontDevice> windowsFonts() {
    throw Error("This comparison requires Windows GDI");
}
} // namespace rb::test
#endif
