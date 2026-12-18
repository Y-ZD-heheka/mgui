// Bitmap font atlas baked with GDI at startup. No external font files or
// third-party rasterizer needed: glyphs are rendered once into an RGBA
// texture (coverage in the alpha channel) and reused by the renderer.
//
// Coverage: ASCII 32..126, Hiragana U+3041..U+3096, Katakana
// U+30A1..U+30FF, plus a curated common-subset list of CJK Unified
// Ideographs (see font_atlas.cpp). The set is a sparse, sorted table --
// query it with covers()/glyph(), never with a contiguous range check.
// Immutable after bake(); safe to read from any thread.
#pragma once

#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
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
    // ASCII baseline (kept for callers/tests that still speak in terms of
    // the legacy range; the full coverage set is larger -- use covers()).
    static constexpr int kFirstChar = 32;
    static constexpr int kLastChar = 126;

    // Bakes `pixel_size`-pixel glyphs of `face` (e.g. L"Segoe UI") into an
    // atlas covering the full codepoint set. Returns false if GDI setup
    // fails. Re-baking replaces all state (any pixel size is accepted).
    bool bake(const wchar_t* face, int pixel_size);

    bool valid() const { return !rgba_.empty(); }

    // True iff `cp` has a real baked glyph (ASCII, kana, or the common CJK
    // subset). False for unbaked atlases and uncovered codepoints.
    bool covers(char32_t cp) const;

    // Glyph for `cp`; uncovered codepoints fall back to the space glyph
    // (index 0), so callers never crash or draw garbage.
    const GlyphInfo& glyph(char32_t cp) const {
        static constexpr GlyphInfo kEmpty{};
        if (!covers(cp)) return glyphs_.empty() ? kEmpty : glyphs_[0];
        const auto it = lower_bound(cp);
        return glyphs_[static_cast<size_t>(it - codepoints_.begin())];
    }

    int atlas_width() const { return atlas_w_; }
    int atlas_height() const { return atlas_h_; }
    const std::vector<uint8_t>& pixels() const { return rgba_; } // RGBA8, top-down
    float pixel_size() const { return static_cast<float>(pixel_size_); }

private:
    std::vector<char32_t>::const_iterator lower_bound(char32_t cp) const {
        return std::lower_bound(codepoints_.begin(), codepoints_.end(), cp);
    }

    std::vector<char32_t> codepoints_; // sorted, unique coverage set
    std::vector<GlyphInfo> glyphs_;    // parallel to codepoints_; [0]=space
    std::vector<uint8_t> rgba_;
    int atlas_w_ = 0;
    int atlas_h_ = 0;
    int pixel_size_ = 0;
    int cell_ = 0;
};

// Keeps one baked FontAtlas per pixel size so widgets that need several
// text sizes (labels, headings, captions) can share a single bake pass
// per size instead of re-baking one atlas back and forth. Baking happens
// on the caller's thread (the UI thread); reads afterwards are immutable.
class FontAtlasCache {
public:
    // Returns the atlas for `pixel_size`, baking it on first use. Returns
    // nullptr if the bake fails (invalid size or GDI error).
    const FontAtlas* ensure(const wchar_t* face, int pixel_size);

    // Existing atlas for `pixel_size`, or nullptr if not baked yet.
    const FontAtlas* find(int pixel_size) const;

    // All baked pixel sizes, ascending.
    std::vector<int> sizes() const;

private:
    std::map<int, std::unique_ptr<FontAtlas>> atlases_;
};

} // namespace mgui::render