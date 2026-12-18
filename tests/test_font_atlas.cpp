#include "mgui/render/font_atlas.hpp"
#include "mgui/render/render_context.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <string>

using namespace mgui::render;

namespace {

// C++23 makes u8"" a char8_t[]; RenderContext speaks std::string_view.
std::string u8str(const char8_t* s) {
    return std::string(reinterpret_cast<const char*>(s));
}

// True if at least one pixel inside the glyph's atlas cell has non-zero
// alpha (i.e. the glyph was actually rasterized, not left blank).
bool cell_has_ink(const FontAtlas& atlas, char32_t cp) {
    const GlyphInfo& g = atlas.glyph(cp);
    const int aw = atlas.atlas_width();
    const int ah = atlas.atlas_height();
    const int x0 = std::max(0, static_cast<int>(g.u0 * aw));
    const int y0 = std::max(0, static_cast<int>(g.v0 * ah));
    const int x1 = std::min(aw, static_cast<int>(g.u1 * aw));
    const int y1 = std::min(ah, static_cast<int>(g.v1 * ah));
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            const size_t p = (static_cast<size_t>(y) * aw + x) * 4 + 3;
            if (atlas.pixels()[p] != 0) return true;
        }
    }
    return false;
}

} // namespace

TEST(FontAtlasTest, BakesValidAtlas) {
    FontAtlas atlas;
    ASSERT_TRUE(atlas.bake(L"Segoe UI", 18));
    ASSERT_TRUE(atlas.valid());

    EXPECT_GT(atlas.atlas_width(), 0);
    EXPECT_GT(atlas.atlas_height(), 0);
    EXPECT_EQ(atlas.pixels().size(),
              static_cast<size_t>(atlas.atlas_width()) * atlas.atlas_height() * 4);

    // Some ink must exist: at least one non-zero alpha pixel.
    bool any_ink = false;
    for (size_t p = 3; p < atlas.pixels().size(); p += 4) {
        if (atlas.pixels()[p] != 0) {
            any_ink = true;
            break;
        }
    }
    EXPECT_TRUE(any_ink);
}

TEST(FontAtlasTest, GlyphMetricsAreSane) {
    FontAtlas atlas;
    ASSERT_TRUE(atlas.bake(L"Segoe UI", 18));

    const GlyphInfo& sp = atlas.glyph(' ');
    EXPECT_GT(sp.advance, 0.0f);
    EXPECT_GT(sp.baseline_offset, 0.0f);
    EXPECT_LT(sp.baseline_offset, sp.cell_h);

    // Letters have positive advances; 'W' wider than 'i' for a
    // proportional font.
    EXPECT_GT(atlas.glyph('W').advance, atlas.glyph('i').advance);

    // UVs inside [0,1] and ordered.
    const GlyphInfo& a = atlas.glyph('a');
    EXPECT_GE(a.u0, 0.0f);
    EXPECT_LE(a.u1, 1.0f);
    EXPECT_LT(a.u0, a.u1);
    EXPECT_LT(a.v0, a.v1);

    // Out-of-range codepoints fall back to space without crashing.
    EXPECT_GT(atlas.glyph(0x2603).advance, 0.0f); // snowman -> fallback
}

TEST(FontAtlasTest, ReBakeReplacesState) {
    FontAtlas atlas;
    ASSERT_TRUE(atlas.bake(L"Segoe UI", 18));
    ASSERT_TRUE(atlas.bake(L"Consolas", 24));
    // Monospace: all advances equal.
    EXPECT_FLOAT_EQ(atlas.glyph('M').advance, atlas.glyph('i').advance);
}

TEST(FontAtlasTest, CoversCjkAndKanaButNotUncovered) {
    FontAtlas atlas;
    ASSERT_TRUE(atlas.bake(L"Segoe UI", 18));

    // ASCII, Hiragana, Katakana and the common CJK subset are covered.
    EXPECT_TRUE(atlas.covers('A'));
    EXPECT_TRUE(atlas.covers(0x3042)); // あ (Hiragana)
    EXPECT_TRUE(atlas.covers(0x30A2)); // ア (Katakana)
    EXPECT_TRUE(atlas.covers(0x4E2D)); // 中 (CJK common subset)

    // Out-of-set codepoints are not covered (snowman, emoji plane).
    EXPECT_FALSE(atlas.covers(0x2603));
    EXPECT_FALSE(atlas.covers(0x1F600));

    // An unbaked atlas covers nothing.
    FontAtlas unbaked;
    EXPECT_FALSE(unbaked.covers('A'));
    EXPECT_FALSE(unbaked.covers(0x4E2D));
}

TEST(FontAtlasTest, CjkAndKanaGlyphsAreRealNotFallback) {
    FontAtlas atlas;
    ASSERT_TRUE(atlas.bake(L"Segoe UI", 18));

    const GlyphInfo space = atlas.glyph(' ');
    for (char32_t cp : {char32_t(0x4E2D), char32_t(0x3042)}) {
        SCOPED_TRACE(::testing::Message() << "codepoint U+" << std::hex
                     << std::uppercase << static_cast<unsigned>(cp));
        EXPECT_TRUE(atlas.covers(cp));

        const GlyphInfo& g = atlas.glyph(cp);
        // Not the space fallback cell.
        EXPECT_FALSE(g.u0 == space.u0 && g.v0 == space.v0 &&
                     g.u1 == space.u1 && g.v1 == space.v1);
        // Rasterized: some ink inside the cell.
        EXPECT_TRUE(cell_has_ink(atlas, cp));
        // Real advance.
        EXPECT_GT(g.advance, 0.0f);
        EXPECT_LT(g.baseline_offset, g.cell_h);
    }
}

TEST(FontAtlasTest, SameSetBakesValidAtMultipleSizes) {
    // The same codepoint set bakes cleanly at two pixel sizes; each atlas
    // reports the size it was baked with.
    FontAtlas small;
    ASSERT_TRUE(small.bake(L"Segoe UI", 16));
    ASSERT_TRUE(small.valid());
    EXPECT_FLOAT_EQ(small.pixel_size(), 16.0f);
    EXPECT_TRUE(small.covers(0x4E2D));
    EXPECT_TRUE(cell_has_ink(small, 0x4E2D));
    EXPECT_GT(small.glyph(0x3042).advance, 0.0f);

    FontAtlas large;
    ASSERT_TRUE(large.bake(L"Segoe UI", 36));
    ASSERT_TRUE(large.valid());
    EXPECT_FLOAT_EQ(large.pixel_size(), 36.0f);
    EXPECT_TRUE(large.covers(0x4E2D));
    EXPECT_TRUE(cell_has_ink(large, 0x4E2D));
    EXPECT_GT(large.glyph(0x3042).advance, 0.0f);

    // Larger size => larger cells and advances.
    EXPECT_GT(large.atlas_width(), small.atlas_width());
    EXPECT_GT(large.glyph(0x4E2D).advance, small.glyph(0x4E2D).advance);
}

TEST(FontAtlasCacheTest, KeepsOneAtlasPerSize) {
    FontAtlasCache cache;
    const FontAtlas* a16 = cache.ensure(L"Segoe UI", 16);
    ASSERT_NE(a16, nullptr);
    const FontAtlas* a36 = cache.ensure(L"Segoe UI", 36);
    ASSERT_NE(a36, nullptr);

    // Re-ensure returns the same instance (no re-bake).
    EXPECT_EQ(cache.ensure(L"Segoe UI", 16), a16);
    EXPECT_NE(a16, a36);
    EXPECT_FLOAT_EQ(a16->pixel_size(), 16.0f);
    EXPECT_FLOAT_EQ(a36->pixel_size(), 36.0f);
    EXPECT_TRUE(a16->covers(0x4E2D));
    EXPECT_TRUE(a36->covers(0x4E2D));

    EXPECT_EQ(cache.find(36), a36);
    EXPECT_EQ(cache.find(999), nullptr);

    const std::vector<int> sizes = cache.sizes();
    ASSERT_EQ(sizes.size(), 2u);
    EXPECT_EQ(sizes[0], 16);
    EXPECT_EQ(sizes[1], 36);

    // Invalid size fails without poisoning the cache.
    EXPECT_EQ(cache.ensure(L"Segoe UI", 0), nullptr);
    EXPECT_EQ(cache.find(0), nullptr);
}

TEST(FontAtlasCjkRenderContextTest, MeasuresAndDrawsCjkCodepoints) {
    FontAtlas atlas;
    ASSERT_TRUE(atlas.bake(L"Segoe UI", 18));
    RenderContext rc(atlas);

    // CJK codepoints now bill their glyph advance (previously they were
    // skipped/half-billed because the atlas was ASCII-only).
    const float want = atlas.glyph(0x4E2D).advance + atlas.glyph(0x6587).advance;
    EXPECT_NEAR(rc.text_width(u8str(u8"中文"), 1.0f), want, 0.001f);

    // Uncovered codepoints still bill half a pixel size.
    EXPECT_NEAR(rc.text_width(u8str(u8"\xE2\x98\x83"), 1.0f), // U+2603
                atlas.pixel_size() * 0.5f, 0.001f);
}