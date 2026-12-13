// Bitmap font atlas baked with GDI at startup. No external font files or
// third-party rasterizer needed: glyphs are rendered once into an RGBA
// texture (coverage in the alpha channel) and reused by the renderer.
//
// Covers ASCII 32..126. Immutable after bake(); safe to read from any thread.
#pragma once

#include <cstdint>
#include <vector>

namespace mgui::render {

struct GlyphInfo {
    float u0 = 0, v0 = 0, u1 = 0, v1 = 0; // atlas UVs of the glyph cell
    float advance = 0;                    // pen advance in pixels
    float baseline_offset = 0;            // cell-top to baseline, pixels
    float cell_w = 0, cell_h = 0;         // cell size in pixels
};

class FontAtlas {
public:
    static constexpr int kFirstChar = 32;
    static constexpr int kLastChar = 126;
    static constexpr int kGlyphCount = kLastChar - kFirstChar + 1; // 95

    // Bakes `pixel_size`-pixel glyphs of `face` (e.g. L"Segoe UI") into an
    // atlas. Returns false if GDI setup fails.
    bool bake(const wchar_t* face, int pixel_size);

    bool valid() const { return !rgba_.empty(); }

    const GlyphInfo& glyph(char32_t codepoint) const {
        if (codepoint < kFirstChar || codepoint > kLastChar) {
            return glyphs_[0]; // space fallback
        }
        return glyphs_[codepoint - kFirstChar];
    }

    int atlas_width() const { return atlas_w_; }
    int atlas_height() const { return atlas_h_; }
    const std::vector<uint8_t>& pixels() const { return rgba_; } // RGBA8, top-down
    float pixel_size() const { return static_cast<float>(pixel_size_); }

private:
    std::vector<GlyphInfo> glyphs_;
    std::vector<uint8_t> rgba_;
    int atlas_w_ = 0;
    int atlas_h_ = 0;
    int pixel_size_ = 0;
    int cell_ = 0;
};

} // namespace mgui::render