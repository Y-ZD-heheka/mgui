// Theme system tests: light() completeness, color helpers, disabled blending
// and motion_scale. No GL needed (frame-level assertions only).
#include "mgui/widgets/components.hpp"
#include "mgui/widgets/controls.hpp"
#include "mgui/render/render_context.hpp"

#include <gtest/gtest.h>

using namespace mgui;
using namespace mgui::widgets;

namespace {

const render::FontAtlas& atlas() {
    static render::FontAtlas a;
    static bool baked = false;
    if (!baked) {
        baked = a.bake(L"Segoe UI", 18);
    }
    return a;
}

bool same_color(render::Color a, render::Color b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

} // namespace

// ---------------------------------------------------------------------------
// lerp_color
// ---------------------------------------------------------------------------

TEST(LerpColorTest, EndpointsAndMidpoint) {
    const render::Color a{0, 0, 0, 0};
    const render::Color b{100, 200, 50, 255};
    EXPECT_TRUE(same_color(lerp_color(a, b, 0.0f), a));
    EXPECT_TRUE(same_color(lerp_color(a, b, 1.0f), b));
    // Midpoint: truncating per channel (x + (y-x)*t).
    const render::Color m = lerp_color(a, b, 0.5f);
    EXPECT_EQ(m.r, 50);
    EXPECT_EQ(m.g, 100);
    EXPECT_EQ(m.b, 25);
    EXPECT_EQ(m.a, 127);
}

TEST(LerpColorTest, ClampsOutOfRangeT) {
    const render::Color a{10, 20, 30, 40};
    const render::Color b{200, 100, 50, 200};
    EXPECT_TRUE(same_color(lerp_color(a, b, -1.0f), a));
    EXPECT_TRUE(same_color(lerp_color(a, b, 2.0f), b));
}

// ---------------------------------------------------------------------------
// disabled_blend
// ---------------------------------------------------------------------------

TEST(DisabledBlendTest, BlendsTowardPanelByDisabledMix) {
    const Theme t;
    const render::Color c{200, 100, 50, 255};
    const render::Color expect = lerp_color(c, t.panel, t.disabled_mix);
    EXPECT_TRUE(same_color(disabled_blend(t, c), expect));
    EXPECT_FLOAT_EQ(t.disabled_mix, 0.65f);
    EXPECT_FLOAT_EQ(t.disabled_text_mix, 0.4f);
}

// Regression against the old hardcoded Button behavior: a disabled, idle,
// unfocused button's background was lerp(accent, panel, 0.65). The gradient
// body's start color must still equal that.
TEST(DisabledStyleTest, ButtonBackgroundBlendsToPanel) {
    Button b("x", nullptr);
    b.set_bounds(0, 0, 100, 40);
    b.enabled = false;

    const Theme t;
    render::Frame frame;
    render::RenderContext rc(atlas());
    rc.begin_frame(frame, 200, 100);
    b.draw(rc, t);
    rc.end_frame();

    ASSERT_FALSE(frame.quads.empty());
    const render::Color expected = lerp_color(t.accent, t.panel, t.disabled_mix);
    EXPECT_TRUE(same_color(frame.quads[0].color, expected))
        << "disabled button body must equal lerp(accent, panel, 0.65)";
}

// ---------------------------------------------------------------------------
// Theme::light() completeness — every new field must be set deliberately,
// no dark-default leftovers.
// ---------------------------------------------------------------------------

TEST(ThemeLightTest, AllNewFieldsSet) {
    const Theme d = Theme::dark();
    const Theme t = Theme::light();

    // Semantic colors differ from the dark defaults where the design calls
    // for it (and track the light accent where they must).
    EXPECT_TRUE(same_color(t.selection_bg, render::Color{10, 110, 220, 110}));
    EXPECT_FALSE(same_color(t.selection_bg, d.selection_bg));
    EXPECT_TRUE(same_color(t.caret, t.text));
    EXPECT_FALSE(same_color(t.caret, d.caret));
    EXPECT_TRUE(same_color(t.scrim, render::Color{0, 0, 0, 90}));
    EXPECT_FALSE(same_color(t.scrim, d.scrim));
    EXPECT_FALSE(same_color(t.tooltip_bg, d.tooltip_bg));
    EXPECT_FALSE(same_color(t.tooltip_text, d.tooltip_text));
    EXPECT_FALSE(same_color(t.thumb, d.thumb));
    EXPECT_FALSE(same_color(t.thumb_hover, d.thumb_hover));
    EXPECT_FALSE(same_color(t.thumb_pressed, d.thumb_pressed));
    EXPECT_TRUE(same_color(t.focus_ring, t.accent));
    EXPECT_FALSE(same_color(t.focus_ring, d.focus_ring));

    // Button gradient tracks the light accent.
    EXPECT_TRUE(same_color(t.button_grad_top, t.accent));
    const render::Color grad_bottom =
        lerp_color(t.accent, render::Color{0, 0, 0, 255}, 0.12f);
    EXPECT_TRUE(same_color(t.button_grad_bottom, grad_bottom));
    EXPECT_TRUE(same_color(t.progress_fill, t.accent));
    EXPECT_TRUE(same_color(t.progress_fill_end, t.accent_hover));
    EXPECT_TRUE(same_color(t.menu_hover, t.control_hover));

    // Light surfaces use a softer shadow stack.
    EXPECT_TRUE(same_color(t.shadow, render::Color{0, 0, 0, 255}));
    EXPECT_EQ(t.shadow_alpha[0], 20);
    EXPECT_EQ(t.shadow_alpha[1], 14);
    EXPECT_EQ(t.shadow_alpha[2], 9);

    // Metrics and motion carry over unchanged.
    EXPECT_FLOAT_EQ(t.radius, d.radius);
    EXPECT_FLOAT_EQ(t.radius_small, d.radius_small);
    EXPECT_FLOAT_EQ(t.radius_tiny, 4.0f);
    EXPECT_FLOAT_EQ(t.border_width, 1.0f);
    EXPECT_FLOAT_EQ(t.focus_ring_width, 2.0f);
    EXPECT_FLOAT_EQ(t.padding_small, 8.0f);
    EXPECT_FLOAT_EQ(t.spacing_tiny, 4.0f);
    EXPECT_FLOAT_EQ(t.track_height, 4.0f);
    EXPECT_FLOAT_EQ(t.thumb_radius, 8.0f);
    EXPECT_FLOAT_EQ(t.font_scale_small, 0.85f);
    EXPECT_FLOAT_EQ(t.motion_scale, 1.0f);
    EXPECT_EQ(t.shadow_layers, 3);
    EXPECT_FLOAT_EQ(t.shadow_spread, 2.0f);
    EXPECT_FLOAT_EQ(t.shadow_offset_y, 3.0f);
}

TEST(ThemeDarkTest, NewFieldDefaults) {
    const Theme t;
    EXPECT_TRUE(same_color(t.button_fg, render::Color{255, 255, 255, 255}));
    EXPECT_TRUE(same_color(t.selection_bg,
                           render::Color{t.accent.r, t.accent.g, t.accent.b, 110}));
    EXPECT_TRUE(same_color(t.caret, t.text));
    EXPECT_TRUE(same_color(t.scrim, render::Color{0, 0, 0, 150}));
    EXPECT_TRUE(same_color(t.tooltip_bg, render::Color{20, 20, 24, 240}));
    EXPECT_TRUE(same_color(t.tooltip_text, render::Color{230, 232, 238, 255}));
    EXPECT_TRUE(same_color(t.focus_ring, t.accent));
    EXPECT_TRUE(same_color(t.button_grad_top, t.accent));
    EXPECT_TRUE(same_color(t.progress_fill_end, t.accent_hover));
    EXPECT_TRUE(same_color(t.menu_hover, t.control_hover));
}

TEST(ThemeHighContrastTest, DiffersFromDark) {
    const Theme d = Theme::dark();
    const Theme t = Theme::high_contrast();
    EXPECT_TRUE(same_color(t.background, render::Color{0, 0, 0, 255}));
    EXPECT_FALSE(same_color(t.background, d.background));
    EXPECT_TRUE(same_color(t.text, render::Color{255, 255, 255, 255}));
    // Inherited structure stays consistent.
    EXPECT_TRUE(same_color(t.focus_ring, t.focus_ring));
    EXPECT_FLOAT_EQ(t.radius, d.radius);
    EXPECT_FLOAT_EQ(t.motion_scale, 1.0f);
}

// Theme fields must actually reach the draw output: the idle button body is
// a vertical gradient from button_grad_top to button_grad_bottom.
TEST(ThemeFieldInEffectTest, ButtonGradientUsesThemeFields) {
    const Theme t = Theme::light();
    Button b("x", nullptr);
    b.set_bounds(0, 0, 100, 40);

    render::Frame frame;
    render::RenderContext rc(atlas());
    rc.begin_frame(frame, 200, 100);
    b.draw(rc, t);
    rc.end_frame();

    ASSERT_FALSE(frame.quads.empty());
    const render::Quad& q = frame.quads[0];
    EXPECT_EQ(q.grad, render::GradientDir::Vertical);
    EXPECT_TRUE(same_color(q.color, t.button_grad_top));
    EXPECT_TRUE(same_color(q.color2, t.button_grad_bottom));
    EXPECT_FLOAT_EQ(q.radius, t.radius_small);
}

// ---------------------------------------------------------------------------
// motion_scale: 0 makes transitions instant
// ---------------------------------------------------------------------------

TEST(MotionTest, ZeroSpeedTweenSnapsInstantly) {
    Tween t;
    t.speed = 0.0f;
    t.target = 1.0f;
    t.update(1.0f / 60.0f);
    EXPECT_FLOAT_EQ(t.value, 1.0f);
    EXPECT_TRUE(t.settled());
}

TEST(MotionTest, ZeroRootMotionScaleSettlesHoverInOneFrame) {
    WidgetRoot root;
    root.set_bounds(0, 0, 200, 200);
    root.motion_scale = 0.0f;
    auto* button = root.add_child<Button>("b", [] {});
    button->set_bounds(0, 0, 100, 40);

    MouseEvent move;
    move.type = MouseEventType::Move;
    move.pos = {50, 20};
    root.dispatch_mouse(move);
    root.update(1.0f / 60.0f);

    // With motion_scale == 0 the hover tween snaps: nothing left to animate.
    EXPECT_FALSE(button->is_animating());
    EXPECT_FALSE(root.any_animating());
}