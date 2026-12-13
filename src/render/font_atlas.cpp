#include "mgui/render/font_atlas.hpp"

#include <windows.h>

#include <algorithm>
#include <cstring>

namespace mgui::render {

namespace {
constexpr int kCols = 16;
constexpr int kRows = (FontAtlas::kGlyphCount + kCols - 1) / kCols;
constexpr int kPad = 3; // padding inside each glyph cell
} // namespace

bool FontAtlas::bake(const wchar_t* face, int pixel_size) {
    if (pixel_size <= 0) return false;
    pixel_size_ = pixel_size;

    HDC screen_dc = GetDC(nullptr);
    if (!screen_dc) return false;
    HDC dc = CreateCompatibleDC(screen_dc);
    if (!dc) {
        ReleaseDC(nullptr, screen_dc);
        return false;
    }

    HFONT font = CreateFontW(
        -pixel_size, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, FF_DONTCARE, face);
    if (!font) {
        DeleteDC(dc);
        ReleaseDC(nullptr, screen_dc);
        return false;
    }

    HFONT old_font = static_cast<HFONT>(SelectObject(dc, font));

    TEXTMETRICW tm = {};
    GetTextMetricsW(dc, &tm);

    // Cell must hold ascent + descent + padding on both sides.
    int content_h = tm.tmAscent + tm.tmDescent;
    cell_ = ((content_h + 2 * kPad) + 3) & ~3; // round up to multiple of 4
    atlas_w_ = kCols * cell_;
    atlas_h_ = kRows * cell_;

    // Top-down 32bpp DIB section to render into.
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = atlas_w_;
    bmi.bmiHeader.biHeight = -atlas_h_; // negative => top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        SelectObject(dc, old_font);
        DeleteObject(font);
        DeleteDC(dc);
        ReleaseDC(nullptr, screen_dc);
        return false;
    }
    HBITMAP old_bmp = static_cast<HBITMAP>(SelectObject(dc, dib));

    std::memset(bits, 0, static_cast<size_t>(atlas_w_) * atlas_h_ * 4);
    SetTextColor(dc, RGB(255, 255, 255));
    SetBkMode(dc, TRANSPARENT);

    // Per-glyph advances (TrueType ABC widths; fall back to extent width).
    std::vector<float> advances(FontAtlas::kGlyphCount, static_cast<float>(pixel_size));
    ABC abc[FontAtlas::kGlyphCount] = {};
    if (GetCharABCWidthsW(dc, kFirstChar, kLastChar, abc)) {
        for (int i = 0; i < FontAtlas::kGlyphCount; ++i) {
            advances[i] = static_cast<float>(abc[i].abcA + abc[i].abcB + abc[i].abcC);
        }
    } else {
        for (int i = 0; i < FontAtlas::kGlyphCount; ++i) {
            wchar_t ch = static_cast<wchar_t>(kFirstChar + i);
            SIZE sz = {};
            if (GetTextExtentPoint32W(dc, &ch, 1, &sz)) {
                advances[i] = static_cast<float>(sz.cx);
            }
        }
    }

    const float baseline_offset = static_cast<float>(kPad + tm.tmAscent);

    glyphs_.assign(FontAtlas::kGlyphCount, GlyphInfo{});
    for (int i = 0; i < FontAtlas::kGlyphCount; ++i) {
        int col = i % kCols;
        int row = i / kCols;
        int cx = col * cell_;
        int cy = row * cell_;

        wchar_t ch = static_cast<wchar_t>(kFirstChar + i);
        TextOutW(dc, cx + kPad, cy + kPad, &ch, 1);

        GlyphInfo& g = glyphs_[i];
        g.advance = advances[i];
        g.baseline_offset = baseline_offset;
        g.cell_w = static_cast<float>(cell_);
        g.cell_h = static_cast<float>(cell_);
        // Half-pixel inset so bilinear filtering never samples neighbors.
        const float inv_w = 1.0f / static_cast<float>(atlas_w_);
        const float inv_h = 1.0f / static_cast<float>(atlas_h_);
        g.u0 = (static_cast<float>(cx) + 0.5f) * inv_w;
        g.v0 = (static_cast<float>(cy) + 0.5f) * inv_h;
        g.u1 = (static_cast<float>(cx + cell_) - 0.5f) * inv_w;
        g.v1 = (static_cast<float>(cy + cell_) - 0.5f) * inv_h;
    }

    // Extract coverage (white text on black => red channel is coverage).
    rgba_.resize(static_cast<size_t>(atlas_w_) * atlas_h_ * 4);
    const uint8_t* src = static_cast<const uint8_t*>(bits);
    for (size_t p = 0; p < rgba_.size(); p += 4) {
        rgba_[p + 0] = 255;
        rgba_[p + 1] = 255;
        rgba_[p + 2] = 255;
        rgba_[p + 3] = src[p + 0];
    }

    SelectObject(dc, old_bmp);
    SelectObject(dc, old_font);
    DeleteObject(dib);
    DeleteObject(font);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen_dc);
    return true;
}

} // namespace mgui::render