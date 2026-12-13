#include "mgui/render/font_atlas.hpp"

#include <gtest/gtest.h>

#include <cmath>

using namespace mgui::render;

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