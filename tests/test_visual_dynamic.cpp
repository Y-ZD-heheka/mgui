// In-process dynamic visual checks (no GL): every widget is drawn through
// RenderContext into a plain Frame (same atlas()/draw pattern as
// test_list_view.cpp) and the emitted quad stream is asserted against
// order / geometry / color / count / lazy-render / behavior invariants for
// the dark, light and high-contrast themes. Suites are named Vis* so
// `ctest -R ^Vis` selects them.
#include "mgui/widgets/components.hpp"
#include "mgui/widgets/image_view.hpp"
#include "mgui/widgets/layouts.hpp"
#include "mgui/widgets/list_view.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

using namespace mgui;
using namespace mgui::widgets;

namespace {

constexpr size_t kNotFound = static_cast<size_t>(-1);
constexpr float kEps = 0.01f;

// Baked once per process; glyph metrics are stable (same as test_list_view).
const render::FontAtlas& atlas() {
    static render::FontAtlas a;
    static bool baked = false;
    if (!baked) {
        baked = a.bake(L"Segoe UI", 18);
    }
    return a;
}

struct ThemeCase {
    const char* name;
    Theme theme;
};

std::vector<ThemeCase> all_themes() {
    return {
        {"dark", Theme::dark()},
        {"light", Theme::light()},
        {"high_contrast", Theme::high_contrast()},
    };
}

bool same_color(render::Color a, render::Color b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

bool rect_eq(const RectF& a, const RectF& b) {
    return std::fabs(a.x - b.x) <= kEps && std::fabs(a.y - b.y) <= kEps &&
           std::fabs(a.w - b.w) <= kEps && std::fabs(a.h - b.h) <= kEps;
}

bool quad_eq(const render::Quad& a, const render::Quad& b) {
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h &&
           same_color(a.color, b.color) && same_color(a.color2, b.color2) &&
           a.grad == b.grad && a.texture == b.texture &&
           a.texture_id == b.texture_id && a.u0 == b.u0 && a.v0 == b.v0 &&
           a.u1 == b.u1 && a.v1 == b.v1 && a.radius == b.radius &&
           a.clip_x == b.clip_x && a.clip_y == b.clip_y &&
           a.clip_w == b.clip_w && a.clip_h == b.clip_h;
}

bool frames_equal(const render::Frame& a, const render::Frame& b) {
    if (a.quads.size() != b.quads.size()) return false;
    for (size_t i = 0; i < a.quads.size(); ++i) {
        if (!quad_eq(a.quads[i], b.quads[i])) return false;
    }
    return true;
}

// Hamming-style diff: size mismatch plus per-index mismatches.
size_t frame_diff(const render::Frame& a, const render::Frame& b) {
    size_t d = a.quads.size() > b.quads.size() ? a.quads.size() - b.quads.size()
                                               : b.quads.size() - a.quads.size();
    const size_t n = std::min(a.quads.size(), b.quads.size());
    for (size_t i = 0; i < n; ++i) {
        if (!quad_eq(a.quads[i], b.quads[i])) ++d;
    }
    return d;
}

render::Frame draw_root(WidgetRoot& root, const Theme& t, float w = 800.0f,
                        float h = 600.0f) {
    render::Frame frame;
    render::RenderContext rc(atlas());
    root.set_bounds(0, 0, w, h);
    rc.begin_frame(frame, w, h);
    root.draw_tree(rc, t, false);
    rc.end_frame();
    return frame;
}

// Runs update() until nothing animates. The first update is unconditional:
// hover/open tween targets are derived from state inside on_update, so a
// freshly dispatched event has no in-flight tween until then.
void settle(WidgetRoot& root, int max_steps = 600) {
    root.update(1.0f / 60.0f);
    for (int i = 0; i < max_steps && root.any_animating(); ++i) {
        root.update(1.0f / 60.0f);
    }
}

MouseEvent mouse(MouseEventType type, float x, float y) {
    MouseEvent ev;
    ev.type = type;
    ev.button = MouseButton::Left;
    ev.pos = {x, y};
    return ev;
}

MouseEvent wheel(float scroll_delta, float x, float y) {
    MouseEvent ev = mouse(MouseEventType::Scroll, x, y);
    ev.scroll_delta = scroll_delta;
    return ev;
}

KeyEvent key(Key k, uint8_t mods = ModNone) {
    KeyEvent ev;
    ev.key = k;
    ev.down = true;
    ev.mods = mods;
    return ev;
}

template <typename Pred>
size_t find_quad(const render::Frame& f, Pred p) {
    for (size_t i = 0; i < f.quads.size(); ++i) {
        if (p(f.quads[i])) return i;
    }
    return kNotFound;
}

template <typename Pred>
size_t count_quads(const render::Frame& f, Pred p) {
    size_t n = 0;
    for (const auto& q : f.quads) {
        if (p(q)) ++n;
    }
    return n;
}

// Geometry invariant: no negative extents, no NaN/Inf coordinates.
void expect_clean_geometry(const render::Frame& f) {
    for (size_t i = 0; i < f.quads.size(); ++i) {
        const render::Quad& q = f.quads[i];
        SCOPED_TRACE("quad " + std::to_string(i));
        EXPECT_TRUE(std::isfinite(q.x) && std::isfinite(q.y) &&
                    std::isfinite(q.w) && std::isfinite(q.h));
        EXPECT_GE(q.w, 0.0f);
        EXPECT_GE(q.h, 0.0f);
        EXPECT_GE(q.radius, 0.0f);
        if (q.clip_w > 0.0f) {
            EXPECT_GE(q.clip_h, 0.0f);
        }
    }
}

// Blend parameter t such that c == lerp_color(start, end, t), measured on
// the channel with the largest |end-start| spread. Quantization (lerp_color
// truncates toward zero) keeps this monotone non-decreasing as the
// underlying tween progresses.
float blend_t(render::Color c, render::Color start, render::Color end) {
    const int dr[3] = {end.r - start.r, end.g - start.g, end.b - start.b};
    const int cc[3] = {c.r - start.r, c.g - start.g, c.b - start.b};
    int ch = 0;
    float best = -1.0f;
    for (int i = 0; i < 3; ++i) {
        if (std::fabs(static_cast<float>(dr[i])) > best) {
            best = std::fabs(static_cast<float>(dr[i]));
            ch = i;
        }
    }
    if (best <= 0.0f) return 0.0f;
    return cc[ch] / static_cast<float>(dr[ch]);
}

// Worst-case overshoot of blend_t caused by lerp_color's 8-bit truncation:
// one quantization step on the measured channel.
float blend_quant_eps(render::Color start, render::Color end) {
    const int d = std::max({std::abs(end.r - start.r),
                            std::abs(end.g - start.g),
                            std::abs(end.b - start.b)});
    return d > 0 ? 1.0f / static_cast<float>(d) : 0.0f;
}

const render::Quad& quad_at(const render::Frame& f, size_t i) {
    EXPECT_LT(i, f.quads.size());
    static const render::Quad kInvalid;
    return i < f.quads.size() ? f.quads[i] : kInvalid;
}

Widget* find_visible_overlay(Widget& root) {
    Widget* found = nullptr;
    root.for_each_descendant([&](Widget& w) {
        if (!found && w.overlay && w.visible) found = &w;
    });
    return found;
}

} // namespace

// ===========================================================================
// Theme-level invariants (the color contracts widgets rely on)
// ===========================================================================

TEST(VisThemeInvariants, DarkThemeColorContract) {
    const Theme t = Theme::dark();
    EXPECT_TRUE(same_color(t.caret, t.text));
    EXPECT_TRUE(same_color(t.button_grad_top, t.accent));
    EXPECT_TRUE(same_color(t.button_grad_bottom,
                           lerp_color(t.accent, render::Color{0, 0, 0, 255},
                                      0.12f)));
    EXPECT_TRUE(same_color(t.progress_fill, t.accent));
    EXPECT_TRUE(same_color(t.progress_fill_end, t.accent_hover));
    EXPECT_TRUE(same_color(t.menu_hover, t.control_hover));
    EXPECT_TRUE(same_color(t.focus_ring, t.accent));
}

TEST(VisThemeInvariants, LightThemeColorContract) {
    const Theme t = Theme::light();
    EXPECT_TRUE(same_color(t.caret, t.text));
    EXPECT_TRUE(same_color(t.button_grad_top, t.accent));
    EXPECT_TRUE(same_color(t.button_grad_bottom,
                           lerp_color(t.accent, render::Color{0, 0, 0, 255},
                                      0.12f)));
    EXPECT_TRUE(same_color(t.progress_fill, t.accent));
    EXPECT_TRUE(same_color(t.progress_fill_end, t.accent_hover));
    EXPECT_TRUE(same_color(t.menu_hover, t.control_hover));
    EXPECT_TRUE(same_color(t.focus_ring, t.accent));
}

TEST(VisThemeInvariants, HighContrastThemeColorContract) {
    const Theme t = Theme::high_contrast();
    EXPECT_TRUE(same_color(t.caret, t.text));
    EXPECT_TRUE(same_color(t.button_grad_top, t.accent));
    EXPECT_TRUE(same_color(t.button_grad_bottom,
                           lerp_color(t.accent, render::Color{0, 0, 0, 255},
                                      0.12f)));
    EXPECT_TRUE(same_color(t.progress_fill, t.accent));
    EXPECT_TRUE(same_color(t.progress_fill_end, t.accent_hover));
    EXPECT_TRUE(same_color(t.menu_hover, t.control_hover));
    EXPECT_TRUE(same_color(t.background, render::Color{0, 0, 0, 255}));
    EXPECT_TRUE(same_color(t.text, render::Color{255, 255, 255, 255}));
}

// ===========================================================================
// Button
// ===========================================================================

TEST(VisButton, IdleGradientUsesThemeColors) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* b = root.add_child<Button>("Go", nullptr);
        b->set_bounds(20, 20, 120, 40);
        render::Frame f = draw_root(root, t);
        ASSERT_FALSE(f.quads.empty());
        const render::Quad& q = quad_at(f, 0);
        EXPECT_EQ(q.grad, render::GradientDir::Vertical);
        EXPECT_TRUE(same_color(q.color, t.button_grad_top));
        EXPECT_TRUE(same_color(q.color2, t.button_grad_bottom));
        EXPECT_FLOAT_EQ(q.x, 20.0f);
        EXPECT_FLOAT_EQ(q.y, 20.0f);
        EXPECT_FLOAT_EQ(q.w, 120.0f);
        EXPECT_FLOAT_EQ(q.h, 40.0f);
        EXPECT_FLOAT_EQ(q.radius, t.radius_small);
        expect_clean_geometry(f);
    }
}

TEST(VisButton, IdleFrameIsStable) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* b = root.add_child<Button>("Stable", nullptr);
        b->set_bounds(0, 0, 100, 40);
        render::Frame f1 = draw_root(root, tc.theme);
        render::Frame f2 = draw_root(root, tc.theme);
        ASSERT_FALSE(f1.quads.empty());
        EXPECT_TRUE(frames_equal(f1, f2));
        expect_clean_geometry(f1);
    }
}

TEST(VisButton, PressPeaksThenConvergesBackToIdle) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* b = root.add_child<Button>("OK", nullptr);
        b->set_bounds(0, 0, 100, 40);
        root.set_focus(b); // keep the focus ring constant across captures
        render::Frame idle = draw_root(root, t);

        root.dispatch_mouse(mouse(MouseEventType::Down, 50, 20));
        for (int i = 0; i < 3; ++i) root.update(1.0f / 60.0f);
        render::Frame pressed = draw_root(root, t);
        // The press tween moved the gradient toward accent_pressed.
        EXPECT_GT(frame_diff(idle, pressed), 0u);
        // Geometry is unchanged mid-animation (no transforms in this renderer).
        EXPECT_FLOAT_EQ(quad_at(pressed, 0).x, 0.0f);
        EXPECT_FLOAT_EQ(quad_at(pressed, 0).w, 100.0f);

        root.dispatch_mouse(mouse(MouseEventType::Up, 50, 20));
        settle(root);
        EXPECT_FALSE(b->is_animating());
        render::Frame back = draw_root(root, t);
        EXPECT_TRUE(frames_equal(idle, back));
    }
}

TEST(VisButton, HoverFadeMonotonicAndConverges) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        root.set_bounds(0, 0, 800, 600); // dispatch needs real root bounds
        auto* b = root.add_child<Button>("Hover", nullptr);
        b->set_bounds(0, 0, 100, 40);

        root.dispatch_mouse(mouse(MouseEventType::Move, 50, 20));
        float prev_t = -1.0f;
        for (int i = 0; i < 400; ++i) {
            root.update(1.0f / 120.0f); // arms the hover tween target
            render::Frame f = draw_root(root, t);
            ASSERT_FALSE(f.quads.empty());
            // top = lerp(button_grad_top, accent_hover, hover*0.7)
            const float tt = blend_t(quad_at(f, 0).color, t.button_grad_top,
                                     t.accent_hover);
            EXPECT_GE(tt, prev_t - 1e-4f) << "step " << i;
            EXPECT_LE(tt, 0.7f + blend_quant_eps(t.button_grad_top,
                                                 t.accent_hover) + 1e-3f);
            prev_t = tt;
            if (!root.any_animating()) break;
        }
        settle(root);
        EXPECT_FALSE(b->is_animating());
        render::Frame f = draw_root(root, t);
        const render::Color top_expected =
            lerp_color(t.button_grad_top, t.accent_hover, 0.7f);
        const render::Color bottom_expected =
            lerp_color(lerp_color(t.button_grad_bottom, t.accent_hover, 0.7f),
                       top_expected, 0.5f);
        EXPECT_TRUE(same_color(quad_at(f, 0).color, top_expected));
        EXPECT_TRUE(same_color(quad_at(f, 0).color2, bottom_expected));
    }
}

TEST(VisButton, DisabledBlendMatchesThemeFormula) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* b = root.add_child<Button>("Off", nullptr);
        b->set_bounds(0, 0, 100, 40);
        b->enabled = false;
        render::Frame f = draw_root(root, t);
        EXPECT_TRUE(same_color(quad_at(f, 0).color,
                               disabled_blend(t, t.button_grad_top)));
        EXPECT_TRUE(same_color(quad_at(f, 0).color2,
                               disabled_blend(t, t.button_grad_bottom)));
        expect_clean_geometry(f);
    }
}

// ===========================================================================
// Checkbox
// ===========================================================================

TEST(VisCheckbox, CheckedFillIsAccentWithInnerMark) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* cb = root.add_child<Checkbox>("opt", true, nullptr);
        cb->set_bounds(0, 0, 200, 30); // box = min(h, 20) = 20, by = 5
        render::Frame f = draw_root(root, t);

        const size_t fill = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.w == 20.0f &&
                   q.h == 20.0f && same_color(q.color, t.accent);
        });
        ASSERT_NE(fill, kNotFound) << "accent fill quad missing";
        EXPECT_FLOAT_EQ(quad_at(f, fill).y, 5.0f);
        EXPECT_FLOAT_EQ(quad_at(f, fill).radius, t.radius_tiny);

        const float inset = 20.0f * 0.28f;
        const size_t mark = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid &&
                   same_color(q.color, t.button_fg) &&
                   std::fabs(q.w - (20.0f - 2 * inset)) < kEps;
        });
        EXPECT_NE(mark, kNotFound) << "inner mark quad missing";
        expect_clean_geometry(f);
    }
}

TEST(VisCheckbox, UncheckedOutlineIsPanelBorder) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* cb = root.add_child<Checkbox>("opt", false, nullptr);
        cb->set_bounds(0, 0, 200, 30);
        render::Frame f = draw_root(root, t);
        const size_t bars = count_quads(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid &&
                   same_color(q.color, t.panel_border) &&
                   ((q.w == 20.0f && q.h == t.border_width) ||
                    (q.w == t.border_width && q.h == 20.0f));
        });
        EXPECT_EQ(bars, 4u);
        expect_clean_geometry(f);
    }
}

TEST(VisCheckbox, ClickTogglesFrameAndRevertsToIdentical) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* cb = root.add_child<Checkbox>("opt", false, nullptr);
        cb->set_bounds(0, 0, 200, 30);
        root.set_focus(cb);
        render::Frame f0 = draw_root(root, t);

        root.dispatch_mouse(mouse(MouseEventType::Down, 10, 15));
        root.dispatch_mouse(mouse(MouseEventType::Up, 10, 15));
        EXPECT_TRUE(cb->checked());
        settle(root);
        render::Frame f1 = draw_root(root, t);
        EXPECT_GT(frame_diff(f0, f1), 0u);

        cb->set_checked(false);
        settle(root);
        render::Frame f2 = draw_root(root, t);
        EXPECT_TRUE(frames_equal(f0, f2));
    }
}

TEST(VisCheckbox, HoverFadeMonotonicAndConverges) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        root.set_bounds(0, 0, 800, 600); // dispatch needs real root bounds
        auto* cb = root.add_child<Checkbox>("opt", false, nullptr);
        cb->set_bounds(0, 0, 200, 30);

        root.dispatch_mouse(mouse(MouseEventType::Move, 10, 15));
        float prev_t = -1.0f;
        for (int i = 0; i < 400; ++i) {
            root.update(1.0f / 120.0f); // arms the hover tween target
            render::Frame f = draw_root(root, t);
            const size_t idx = find_quad(f, [&](const render::Quad& q) {
                return q.texture == render::TextureSlot::Solid &&
                       q.w == 20.0f && q.h == 20.0f;
            });
            ASSERT_NE(idx, kNotFound);
            const float tt = blend_t(quad_at(f, idx).color, t.control_bg,
                                     t.control_hover);
            EXPECT_GE(tt, prev_t - 1e-4f) << "step " << i;
            EXPECT_LE(tt, 0.7f + blend_quant_eps(t.control_bg, t.control_hover) +
                           1e-3f);
            prev_t = tt;
            if (!root.any_animating()) break;
        }
        settle(root);
        render::Frame f = draw_root(root, t);
        const size_t idx = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.w == 20.0f &&
                   q.h == 20.0f;
        });
        ASSERT_NE(idx, kNotFound);
        EXPECT_TRUE(same_color(quad_at(f, idx).color,
                               lerp_color(t.control_bg, t.control_hover,
                                          0.7f)));
    }
}

TEST(VisCheckbox, IdleFrameIsStable) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* cb = root.add_child<Checkbox>("opt", true, nullptr);
        cb->set_bounds(0, 0, 200, 30);
        render::Frame f1 = draw_root(root, tc.theme);
        render::Frame f2 = draw_root(root, tc.theme);
        EXPECT_TRUE(frames_equal(f1, f2));
        expect_clean_geometry(f1);
    }
}

// ===========================================================================
// Slider
// ===========================================================================

TEST(VisSlider, TrackAndThumbUseThemeColors) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* s = root.add_child<Slider>(0.5f, nullptr);
        s->set_bounds(0, 0, 200, 30);
        render::Frame f = draw_root(root, t);

        const size_t track = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.w == 200.0f &&
                   q.h == t.track_height && same_color(q.color, t.slider_track);
        });
        ASSERT_NE(track, kNotFound) << "track quad missing";
        EXPECT_FLOAT_EQ(quad_at(f, track).y, 15.0f - t.track_height * 0.5f);

        const size_t thumb = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid &&
                   q.w == t.thumb_radius * 2.0f &&
                   q.h == t.thumb_radius * 2.0f &&
                   same_color(q.color, t.thumb);
        });
        ASSERT_NE(thumb, kNotFound) << "thumb quad missing";
        EXPECT_FLOAT_EQ(quad_at(f, thumb).x, 100.0f - t.thumb_radius);
        expect_clean_geometry(f);
    }
}

TEST(VisSlider, ThumbStaysOnTrackForAllValues) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* s = root.add_child<Slider>(0.0f, nullptr);
        s->set_bounds(20, 20, 200, 30); // track spans x in [20, 220]
        for (const float v : {0.0f, 0.25f, 0.5f, 1.0f}) {
            s->set_value(v);
            render::Frame f = draw_root(root, t);
            const size_t thumb = find_quad(f, [&](const render::Quad& q) {
                return q.texture == render::TextureSlot::Solid &&
                       q.w == t.thumb_radius * 2.0f &&
                       q.h == t.thumb_radius * 2.0f;
            });
            ASSERT_NE(thumb, kNotFound);
            const render::Quad& q = quad_at(f, thumb);
            const float cx = q.x + q.w * 0.5f;
            // Thumb center rides the track; the round thumb may overhang the
            // track ends by exactly its radius.
            EXPECT_GE(cx, 20.0f - kEps);
            EXPECT_LE(cx, 220.0f + kEps);
            EXPECT_GE(q.x, 20.0f - t.thumb_radius - kEps);
            EXPECT_LE(q.x + q.w, 220.0f + t.thumb_radius + kEps);
            // Vertically centered on the track.
            EXPECT_FLOAT_EQ(q.y + q.h * 0.5f, 35.0f);
            expect_clean_geometry(f);
        }
    }
}

TEST(VisSlider, FillGradientUsesThemeColorsAndValueWidth) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* s = root.add_child<Slider>(0.5f, nullptr);
        s->set_bounds(0, 0, 200, 30);
        render::Frame f = draw_root(root, t);
        const size_t fill = find_quad(f, [](const render::Quad& q) {
            return q.grad == render::GradientDir::Horizontal;
        });
        ASSERT_NE(fill, kNotFound) << "fill gradient missing";
        EXPECT_TRUE(same_color(quad_at(f, fill).color, t.progress_fill));
        EXPECT_TRUE(same_color(quad_at(f, fill).color2, t.progress_fill_end));
        EXPECT_FLOAT_EQ(quad_at(f, fill).w, 100.0f);
        EXPECT_FLOAT_EQ(quad_at(f, fill).h, t.track_height);
        expect_clean_geometry(f);
    }
}

TEST(VisSlider, ZeroValueEmitsNoFillQuad) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* s = root.add_child<Slider>(0.0f, nullptr);
        s->set_bounds(0, 0, 200, 30);
        render::Frame f = draw_root(root, tc.theme);
        EXPECT_EQ(count_quads(f, [](const render::Quad& q) {
                      return q.grad == render::GradientDir::Horizontal;
                  }), 0u);
        expect_clean_geometry(f);
    }
}

TEST(VisSlider, DragSetsValueAndRevertDiffConvergesToZero) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        root.motion_scale = 0.0f; // instant transitions: deterministic diff
        auto* s = root.add_child<Slider>(0.0f, nullptr);
        s->set_bounds(0, 0, 200, 30);
        root.set_focus(s);
        render::Frame f0 = draw_root(root, t);

        root.dispatch_mouse(mouse(MouseEventType::Down, 150, 15));
        EXPECT_NEAR(s->value(), 0.75f, 0.01f);
        root.update(1.0f / 60.0f);
        render::Frame f1 = draw_root(root, t);
        EXPECT_GT(frame_diff(f0, f1), 0u); // injected input changed the frame

        root.dispatch_mouse(mouse(MouseEventType::Up, 150, 15));
        s->set_value(0.0f); // undo
        root.update(1.0f / 60.0f);
        render::Frame f2 = draw_root(root, t);
        EXPECT_EQ(frame_diff(f0, f2), 0u); // converged back to zero
    }
}

TEST(VisSlider, KeyboardStepChangesFillAndReverts) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* s = root.add_child<Slider>(0.0f, nullptr);
        s->set_bounds(0, 0, 200, 30);
        root.set_focus(s);
        render::Frame f0 = draw_root(root, t);

        EXPECT_TRUE(root.dispatch_key(key(Key::Right)));
        EXPECT_NEAR(s->value(), 0.05f, 1e-4f);
        render::Frame f1 = draw_root(root, t);
        EXPECT_GT(frame_diff(f0, f1), 0u);

        EXPECT_TRUE(root.dispatch_key(key(Key::Home)));
        EXPECT_FLOAT_EQ(s->value(), 0.0f);
        render::Frame f2 = draw_root(root, t);
        EXPECT_TRUE(frames_equal(f0, f2));
    }
}

// ===========================================================================
// Label
// ===========================================================================

TEST(VisLabel, GlyphsUseThemeTextColor) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* l = root.add_child<Label>("Hello");
        l->set_bounds(10, 10, 300, 30);
        render::Frame f = draw_root(root, t);
        ASSERT_FALSE(f.quads.empty());
        for (const auto& q : f.quads) {
            EXPECT_EQ(q.texture, render::TextureSlot::Atlas);
            EXPECT_TRUE(same_color(q.color, t.text));
        }
        expect_clean_geometry(f);
    }
}

TEST(VisLabel, IdleFrameIsStable) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* l = root.add_child<Label>("stable text");
        l->set_bounds(0, 0, 300, 30);
        render::Frame f1 = draw_root(root, tc.theme);
        render::Frame f2 = draw_root(root, tc.theme);
        ASSERT_FALSE(f1.quads.empty());
        EXPECT_TRUE(frames_equal(f1, f2));
        expect_clean_geometry(f1);
    }
}

TEST(VisLabel, AlignmentShiftsGlyphBlock) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* l = root.add_child<Label>("align me", TextAlign::Left);
        l->set_bounds(0, 0, 300, 30);
        render::Frame fl = draw_root(root, tc.theme);
        l->set_align(TextAlign::Right);
        render::Frame fr = draw_root(root, tc.theme);
        ASSERT_EQ(fl.quads.size(), fr.quads.size());
        ASSERT_FALSE(fl.quads.empty());
        EXPECT_FLOAT_EQ(fl.quads.front().x, 0.0f); // left: pen at bounds.x
        // Right-aligned: the pen starts exactly at bounds.right - text width
        // (glyph cells overhang the advance width, so quad rights are not
        // the anchor; the first pen position is).
        render::Frame probe;
        render::RenderContext rc(atlas());
        rc.begin_frame(probe, 300, 30);
        const float tw = rc.text_width("align me");
        rc.end_frame();
        ASSERT_GT(tw, 0.0f);
        EXPECT_NEAR(fr.quads.front().x, 300.0f - tw, kEps);
        EXPECT_GT(fr.quads.front().x, 0.0f); // clearly not left-anchored
    }
}

TEST(VisLabel, ThemeSwapRecolorsGlyphs) {
    WidgetRoot root;
    auto* l = root.add_child<Label>("swap");
    l->set_bounds(0, 0, 300, 30);
    const Theme dark = Theme::dark();
    const Theme light = Theme::light();
    render::Frame fd = draw_root(root, dark);
    render::Frame fl = draw_root(root, light);
    ASSERT_FALSE(fd.quads.empty());
    for (const auto& q : fd.quads) EXPECT_TRUE(same_color(q.color, dark.text));
    for (const auto& q : fl.quads) EXPECT_TRUE(same_color(q.color, light.text));
    EXPECT_NE(dark.text.r, light.text.r); // sanity: themes actually differ
}

// ===========================================================================
// ProgressBar
// ===========================================================================

TEST(VisProgressBar, TrackAndFillUseThemeColors) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* p = root.add_child<ProgressBar>(0.6f);
        p->set_bounds(0, 0, 200, 20);
        render::Frame f = draw_root(root, t);

        const size_t track = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.w == 200.0f &&
                   q.h == 20.0f && same_color(q.color, t.slider_track);
        });
        ASSERT_NE(track, kNotFound);
        EXPECT_FLOAT_EQ(quad_at(f, track).radius, t.radius_small);

        const size_t fill = find_quad(f, [](const render::Quad& q) {
            return q.grad == render::GradientDir::Horizontal;
        });
        ASSERT_NE(fill, kNotFound);
        EXPECT_TRUE(same_color(quad_at(f, fill).color, t.progress_fill));
        EXPECT_TRUE(same_color(quad_at(f, fill).color2, t.progress_fill_end));
        EXPECT_FLOAT_EQ(quad_at(f, fill).w, 120.0f);
        expect_clean_geometry(f);
    }
}

TEST(VisProgressBar, ZeroValueEmitsNoFill) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* p = root.add_child<ProgressBar>(0.0f);
        p->set_bounds(0, 0, 200, 20);
        render::Frame f = draw_root(root, tc.theme);
        EXPECT_EQ(count_quads(f, [](const render::Quad& q) {
                      return q.grad == render::GradientDir::Horizontal;
                  }), 0u);
        EXPECT_EQ(f.quads.size(), 1u); // track only
    }
}

TEST(VisProgressBar, FullValueSpansBounds) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* p = root.add_child<ProgressBar>(1.0f);
        p->set_bounds(10, 10, 150, 20);
        render::Frame f = draw_root(root, tc.theme);
        const size_t fill = find_quad(f, [](const render::Quad& q) {
            return q.grad == render::GradientDir::Horizontal;
        });
        ASSERT_NE(fill, kNotFound);
        EXPECT_FLOAT_EQ(quad_at(f, fill).x, 10.0f);
        EXPECT_FLOAT_EQ(quad_at(f, fill).w, 150.0f);
        expect_clean_geometry(f);
    }
}

TEST(VisProgressBar, IdleFrameIsStable) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* p = root.add_child<ProgressBar>(0.42f);
        p->set_bounds(0, 0, 200, 20);
        render::Frame f1 = draw_root(root, tc.theme);
        render::Frame f2 = draw_root(root, tc.theme);
        EXPECT_TRUE(frames_equal(f1, f2));
        expect_clean_geometry(f1);
    }
}

// ===========================================================================
// Panel
// ===========================================================================

TEST(VisPanel, ShadowStackSitsBelowBody) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* p = root.add_child<Panel>();
        p->set_bounds(100, 100, 200, 150);
        render::Frame f = draw_root(root, t);

        // Shadow quads first: layer i expands by (i+1)*spread, offset down.
        size_t last_shadow = kNotFound;
        for (int i = 0; i < t.shadow_layers; ++i) {
            const float spread = (i + 1) * t.shadow_spread;
            const size_t idx = find_quad(f, [&](const render::Quad& q) {
                return q.texture == render::TextureSlot::Solid &&
                       same_color(q.color, render::Color(
                           t.shadow.r, t.shadow.g, t.shadow.b,
                           t.shadow_alpha[i])) &&
                       std::fabs(q.x - (100.0f - spread)) < kEps &&
                       std::fabs(q.y - (100.0f - spread + t.shadow_offset_y)) <
                           kEps;
            });
            ASSERT_NE(idx, kNotFound) << "shadow layer " << i << " missing";
            last_shadow = idx;
        }

        const size_t border = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid &&
                   same_color(q.color, t.panel_border) && q.w == 202.0f &&
                   q.h == 152.0f;
        });
        ASSERT_NE(border, kNotFound);
        EXPECT_GT(border, last_shadow); // shadow under border

        const size_t body = find_quad(f, [](const render::Quad& q) {
            return q.grad == render::GradientDir::Vertical && q.w == 200.0f;
        });
        ASSERT_NE(body, kNotFound);
        EXPECT_GT(body, border); // shadow < border < body
        expect_clean_geometry(f);
    }
}

TEST(VisPanel, BodyGradientUsesThemeColors) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* p = root.add_child<Panel>();
        p->set_bounds(0, 0, 200, 100);
        render::Frame f = draw_root(root, t);
        const size_t body = find_quad(f, [](const render::Quad& q) {
            return q.grad == render::GradientDir::Vertical && q.w == 200.0f &&
                   q.h == 100.0f;
        });
        ASSERT_NE(body, kNotFound);
        EXPECT_TRUE(same_color(quad_at(f, body).color, t.panel));
        EXPECT_TRUE(same_color(quad_at(f, body).color2,
                               lerp_color(t.panel, t.background, 0.3f)));
        EXPECT_FLOAT_EQ(quad_at(f, body).radius, t.radius);
        expect_clean_geometry(f);
    }
}

TEST(VisPanel, ChildrenAreDrawnClippedToPanel) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* p = root.add_child<Panel>();
        p->set_bounds(100, 100, 200, 150);
        auto* b = p->add_child<Button>("in", nullptr);
        b->set_bounds(10, 10, 80, 30);
        render::Frame f = draw_root(root, t);

        const size_t btn = find_quad(f, [&](const render::Quad& q) {
            return q.grad == render::GradientDir::Vertical &&
                   same_color(q.color, t.button_grad_top);
        });
        ASSERT_NE(btn, kNotFound) << "button body not drawn inside panel";
        const render::Quad& q = quad_at(f, btn);
        // Clipped by the panel: clip rect equals the panel bounds.
        EXPECT_GT(q.clip_w, 0.0f);
        EXPECT_FLOAT_EQ(q.clip_x, 100.0f);
        EXPECT_FLOAT_EQ(q.clip_y, 100.0f);
        EXPECT_FLOAT_EQ(q.clip_w, 200.0f);
        EXPECT_FLOAT_EQ(q.clip_h, 150.0f);
        expect_clean_geometry(f);
    }
}

TEST(VisPanel, IdleFrameIsStable) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* p = root.add_child<Panel>("title");
        p->set_bounds(20, 20, 200, 100);
        render::Frame f1 = draw_root(root, tc.theme);
        render::Frame f2 = draw_root(root, tc.theme);
        ASSERT_FALSE(f1.quads.empty());
        EXPECT_TRUE(frames_equal(f1, f2));
        expect_clean_geometry(f1);
    }
}

// ===========================================================================
// StackLayout
// ===========================================================================

TEST(VisStack, VerticalLayoutGeometry) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* s = root.add_child<Stack>();
        s->set_bounds(0, 0, 200, 200);
        s->set_padding(10.0f);
        s->set_spacing(5.0f);
        s->set_child_extent(30.0f);
        for (int i = 0; i < 3; ++i) s->add_child<Label>("row");
        s->layout_children();
        render::Frame f = draw_root(root, tc.theme);
        ASSERT_EQ(s->children().size(), 3u);
        EXPECT_TRUE(rect_eq(s->children()[0]->bounds(), RectF(10, 10, 180, 30)));
        EXPECT_TRUE(rect_eq(s->children()[1]->bounds(), RectF(10, 45, 180, 30)));
        EXPECT_TRUE(rect_eq(s->children()[2]->bounds(), RectF(10, 80, 180, 30)));
        EXPECT_FALSE(f.quads.empty());
        expect_clean_geometry(f);
    }
}

TEST(VisStack, HorizontalLayoutGeometry) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* s = root.add_child<Stack>(Stack::Direction::Horizontal);
        s->set_bounds(0, 0, 200, 100);
        s->set_padding(10.0f);
        s->set_spacing(5.0f);
        s->set_child_extent(30.0f);
        for (int i = 0; i < 3; ++i) s->add_child<Label>("col");
        s->layout_children();
        EXPECT_TRUE(rect_eq(s->children()[0]->bounds(), RectF(10, 10, 30, 80)));
        EXPECT_TRUE(rect_eq(s->children()[1]->bounds(), RectF(45, 10, 30, 80)));
        EXPECT_TRUE(rect_eq(s->children()[2]->bounds(), RectF(80, 10, 30, 80)));
        render::Frame f = draw_root(root, tc.theme);
        expect_clean_geometry(f);
    }
}

TEST(VisStack, AutoSizeSplitsMainAxisEvenly) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* s = root.add_child<Stack>();
        s->set_bounds(0, 0, 200, 200);
        s->set_padding(10.0f);
        s->set_spacing(5.0f);
        s->set_auto_size(true);
        for (int i = 0; i < 3; ++i) s->add_child<Label>("x");
        s->layout_children();
        // extent = (200 - 20 - 2*5) / 3
        const float extent = (200.0f - 20.0f - 10.0f) / 3.0f;
        for (size_t i = 0; i < s->children().size(); ++i) {
            EXPECT_NEAR(s->children()[i]->bounds().h, extent, kEps);
            EXPECT_NEAR(s->children()[i]->bounds().y,
                        10.0f + i * (extent + 5.0f), kEps);
        }
        expect_clean_geometry(draw_root(root, tc.theme));
    }
}

TEST(VisStack, ChildrenRenderStablyAcrossThemes) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* s = root.add_child<Stack>();
        s->set_bounds(0, 0, 200, 200);
        s->set_padding(10.0f);
        s->set_child_extent(36.0f);
        s->add_child<Button>("a", nullptr);
        s->add_child<Checkbox>("b", true, nullptr);
        s->layout_children();
        render::Frame f1 = draw_root(root, tc.theme);
        render::Frame f2 = draw_root(root, tc.theme);
        ASSERT_FALSE(f1.quads.empty());
        EXPECT_TRUE(frames_equal(f1, f2));
        expect_clean_geometry(f1);
    }
}

// ===========================================================================
// Separator
// ===========================================================================

TEST(VisSeparator, HorizontalRuleIsOnePanelBorderQuad) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* sep = root.add_child<Separator>();
        sep->set_bounds(0, 0, 200, 20);
        render::Frame f = draw_root(root, t);
        ASSERT_EQ(f.quads.size(), 1u);
        const render::Quad& q = quad_at(f, 0);
        EXPECT_FLOAT_EQ(q.x, 0.0f);
        EXPECT_FLOAT_EQ(q.y, 9.5f); // center_y - 0.5
        EXPECT_FLOAT_EQ(q.w, 200.0f);
        EXPECT_FLOAT_EQ(q.h, 1.0f);
        EXPECT_TRUE(same_color(q.color, t.panel_border));
        expect_clean_geometry(f);
    }
}

TEST(VisSeparator, VerticalRuleIsOnePanelBorderQuad) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* sep = root.add_child<Separator>(Separator::Dir::Vertical);
        sep->set_bounds(0, 0, 20, 200);
        render::Frame f = draw_root(root, t);
        ASSERT_EQ(f.quads.size(), 1u);
        const render::Quad& q = quad_at(f, 0);
        EXPECT_FLOAT_EQ(q.x, 9.5f);
        EXPECT_FLOAT_EQ(q.y, 0.0f);
        EXPECT_FLOAT_EQ(q.w, 1.0f);
        EXPECT_FLOAT_EQ(q.h, 200.0f);
        EXPECT_TRUE(same_color(q.color, t.panel_border));
        expect_clean_geometry(f);
    }
}

TEST(VisSeparator, RuleInsideBoundsAndStable) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* sep = root.add_child<Separator>();
        sep->set_bounds(50, 60, 300, 40);
        render::Frame f1 = draw_root(root, tc.theme);
        render::Frame f2 = draw_root(root, tc.theme);
        ASSERT_EQ(f1.quads.size(), 1u);
        EXPECT_GE(quad_at(f1, 0).y, 60.0f);
        EXPECT_LE(quad_at(f1, 0).y + quad_at(f1, 0).h, 100.0f);
        EXPECT_TRUE(frames_equal(f1, f2));
    }
}

// ===========================================================================
// TextBox
// ===========================================================================

TEST(VisTextBox, CaretColorIsThemeCaret) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        EXPECT_TRUE(same_color(t.caret, t.text)) << "theme invariant";
        WidgetRoot root;
        auto* tb = root.add_child<TextBox>("type here");
        tb->set_bounds(0, 0, 200, 30);
        root.set_focus(tb);
        render::Frame f = draw_root(root, t);
        const size_t caret = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.w == 1.5f &&
                   same_color(q.color, t.caret);
        });
        ASSERT_NE(caret, kNotFound) << "caret quad missing while focused";
        EXPECT_FLOAT_EQ(quad_at(f, caret).x, 8.0f); // empty text: caret at pad
        expect_clean_geometry(f);
    }
}

TEST(VisTextBox, CaretBlinksAtHalfSecondPeriod) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* tb = root.add_child<TextBox>();
        tb->set_bounds(0, 0, 200, 30);
        root.set_focus(tb);

        auto caret_visible = [&](const render::Frame& f) {
            return find_quad(f, [&](const render::Quad& q) {
                       return q.texture == render::TextureSlot::Solid &&
                              q.w == 1.5f && same_color(q.color, t.caret);
                   }) != kNotFound;
        };

        EXPECT_TRUE(caret_visible(draw_root(root, t))); // starts on
        std::vector<int> toggle_steps;
        bool prev = true;
        for (int i = 1; i <= 120; ++i) { // 1.2 s at dt = 0.01
            root.update(0.01f);
            const bool now = caret_visible(draw_root(root, t));
            if (now != prev) {
                toggle_steps.push_back(i);
                prev = now;
            }
        }
        // Period 0.53 s -> two flips inside 1.2 s, each ~53 steps apart.
        ASSERT_EQ(toggle_steps.size(), 2u);
        EXPECT_GE(toggle_steps[0], 50);
        EXPECT_LE(toggle_steps[0], 57);
        EXPECT_GE(toggle_steps[1] - toggle_steps[0], 50);
        EXPECT_LE(toggle_steps[1] - toggle_steps[0], 57);
        EXPECT_TRUE(prev); // back on after the second flip
    }
}

TEST(VisTextBox, FocusSwitchesBackgroundToControlHover) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* tb = root.add_child<TextBox>();
        tb->set_bounds(0, 0, 200, 30);

        render::Frame unfocused = draw_root(root, t);
        const size_t bg_unfocused = find_quad(unfocused, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.w == 200.0f &&
                   q.h == 30.0f && same_color(q.color, t.control_bg);
        });
        ASSERT_NE(bg_unfocused, kNotFound);

        root.set_focus(tb);
        render::Frame focused = draw_root(root, t);
        const size_t bg_focused = find_quad(focused, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.w == 200.0f &&
                   q.h == 30.0f && same_color(q.color, t.control_hover);
        });
        ASSERT_NE(bg_focused, kNotFound);
        expect_clean_geometry(unfocused);
        expect_clean_geometry(focused);
    }
}

TEST(VisTextBox, TypingThenBackspaceRevertDiffConvergesToZero) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* tb = root.add_child<TextBox>();
        tb->set_bounds(0, 0, 200, 30);
        root.set_focus(tb);
        render::Frame f0 = draw_root(root, t);

        EXPECT_TRUE(root.dispatch_char('a'));
        EXPECT_EQ(tb->text(), "a");
        render::Frame f1 = draw_root(root, t);
        EXPECT_GT(frame_diff(f0, f1), 0u); // injected char changed the frame

        EXPECT_TRUE(root.dispatch_key(key(Key::Backspace))); // undo
        EXPECT_TRUE(tb->text().empty());
        render::Frame f2 = draw_root(root, t);
        EXPECT_EQ(frame_diff(f0, f2), 0u);
    }
}

TEST(VisTextBox, SelectionHighlightUsesThemeSelectionBg) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* tb = root.add_child<TextBox>();
        tb->set_bounds(0, 0, 200, 30);
        tb->set_text("abc");
        root.set_focus(tb);
        EXPECT_TRUE(root.dispatch_key(key(Key::A, ModCtrl)));
        EXPECT_TRUE(tb->has_selection());
        render::Frame f = draw_root(root, t);
        const size_t sel = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid &&
                   same_color(q.color, t.selection_bg);
        });
        ASSERT_NE(sel, kNotFound) << "selection highlight missing";
        EXPECT_GT(quad_at(f, sel).w, 0.0f);
        EXPECT_GE(quad_at(f, sel).x, 0.0f);
        EXPECT_LE(quad_at(f, sel).x + quad_at(f, sel).w, 200.0f);
        expect_clean_geometry(f);
    }
}

TEST(VisTextBox, PlaceholderUsesTextDim) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* tb = root.add_child<TextBox>("placeholder");
        tb->set_bounds(0, 0, 200, 30); // unfocused + empty -> placeholder
        render::Frame f = draw_root(root, t);
        size_t glyphs = 0;
        for (const auto& q : f.quads) {
            if (q.texture != render::TextureSlot::Atlas) continue;
            ++glyphs;
            EXPECT_TRUE(same_color(q.color, t.text_dim));
        }
        EXPECT_GT(glyphs, 0u);
        expect_clean_geometry(f);
    }
}

TEST(VisTextBox, IdleFramesStableWithoutInvalidate) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* tb = root.add_child<TextBox>();
        tb->set_bounds(0, 0, 200, 30);
        tb->set_text("cached");
        int invalidates = 0;
        root.invalidate = [&invalidates] { ++invalidates; };
        render::Frame f1 = draw_root(root, tc.theme);
        render::Frame f2 = draw_root(root, tc.theme);
        render::Frame f3 = draw_root(root, tc.theme);
        EXPECT_TRUE(frames_equal(f1, f2));
        EXPECT_TRUE(frames_equal(f2, f3));
        EXPECT_EQ(invalidates, 0); // lazy rendering: draws request nothing
        EXPECT_FALSE(root.any_animating());
    }
}

// ===========================================================================
// RadioButton
// ===========================================================================

TEST(VisRadioButton, CheckedRingAndDotAreAccent) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* r = root.add_child<RadioButton>("opt", "g", true);
        r->set_bounds(0, 0, 200, 30); // box = min(h, 18) = 18
        render::Frame f = draw_root(root, t);
        const size_t ring = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.w == 18.0f &&
                   q.h == 18.0f && same_color(q.color, t.accent);
        });
        ASSERT_NE(ring, kNotFound) << "accent ring missing";
        EXPECT_FLOAT_EQ(quad_at(f, ring).radius, 9.0f);
        const float dot = 18.0f * 0.42f;
        const size_t dot_quad = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid &&
                   std::fabs(q.w - dot) < kEps &&
                   same_color(q.color, t.accent);
        });
        EXPECT_NE(dot_quad, kNotFound) << "accent dot missing";
        expect_clean_geometry(f);
    }
}

TEST(VisRadioButton, UncheckedRingIsPanelBorder) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* r = root.add_child<RadioButton>("opt", "g", false);
        r->set_bounds(0, 0, 200, 30);
        render::Frame f = draw_root(root, tc.theme);
        const size_t ring = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.w == 18.0f &&
                   q.h == 18.0f &&
                   same_color(q.color, tc.theme.panel_border);
        });
        ASSERT_NE(ring, kNotFound);
        EXPECT_EQ(count_quads(f, [&](const render::Quad& q) {
                      return q.texture == render::TextureSlot::Solid &&
                             std::fabs(q.w - 18.0f * 0.42f) < kEps;
                  }), 0u); // no dot while unchecked
        expect_clean_geometry(f);
    }
}

TEST(VisRadioButton, ClickSelectsExclusivelyAndRevertsToIdenticalFrame) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* r0 = root.add_child<RadioButton>("zero", "g", true);
        r0->set_bounds(0, 0, 200, 30);
        auto* r1 = root.add_child<RadioButton>("one", "g", false);
        r1->set_bounds(0, 50, 200, 30);
        root.set_focus(r0);
        render::Frame f0 = draw_root(root, t);

        root.dispatch_mouse(mouse(MouseEventType::Down, 10, 65));
        root.dispatch_mouse(mouse(MouseEventType::Up, 10, 65));
        EXPECT_TRUE(r1->checked());
        EXPECT_FALSE(r0->checked());
        settle(root);
        render::Frame f1 = draw_root(root, t);
        EXPECT_GT(frame_diff(f0, f1), 0u);

        // Undo: re-check r0 (auto-unchecks r1) and restore focus.
        root.set_focus(r0);
        r0->set_checked(true);
        settle(root);
        render::Frame f2 = draw_root(root, t);
        EXPECT_TRUE(frames_equal(f0, f2));
    }
}

TEST(VisRadioButton, HoverFadeMonotonicAndConverges) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        root.set_bounds(0, 0, 800, 600); // dispatch needs real root bounds
        auto* r = root.add_child<RadioButton>("opt", "g", false);
        r->set_bounds(0, 0, 200, 30); // inner disc: 14x14 at inset 2

        root.dispatch_mouse(mouse(MouseEventType::Move, 10, 15));
        float prev_t = -1.0f;
        for (int i = 0; i < 400; ++i) {
            root.update(1.0f / 120.0f); // arms the hover tween target
            render::Frame f = draw_root(root, t);
            const size_t idx = find_quad(f, [&](const render::Quad& q) {
                return q.texture == render::TextureSlot::Solid && q.w == 14.0f &&
                       q.h == 14.0f;
            });
            ASSERT_NE(idx, kNotFound);
            const float tt = blend_t(quad_at(f, idx).color, t.background,
                                     t.control_hover);
            EXPECT_GE(tt, prev_t - 1e-4f) << "step " << i;
            EXPECT_LE(tt, 0.7f + blend_quant_eps(t.background, t.control_hover) +
                           1e-3f);
            prev_t = tt;
            if (!root.any_animating()) break;
        }
        settle(root);
        render::Frame f = draw_root(root, t);
        const size_t idx = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.w == 14.0f &&
                   q.h == 14.0f;
        });
        ASSERT_NE(idx, kNotFound);
        EXPECT_TRUE(same_color(quad_at(f, idx).color,
                               lerp_color(t.background, t.control_hover,
                                          0.7f)));
    }
}

// ===========================================================================
// ToggleSwitch
// ===========================================================================

TEST(VisToggleSwitch, TrackFollowsKnobState) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* sw = root.add_child<ToggleSwitch>(false);
        sw->set_bounds(0, 0, 100, 30); // track 44x22 at y=4
        render::Frame f_off = draw_root(root, t);
        const size_t track_off = find_quad(f_off, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.w == 44.0f &&
                   q.h == 22.0f;
        });
        ASSERT_NE(track_off, kNotFound);
        EXPECT_TRUE(same_color(quad_at(f_off, track_off).color, t.control_bg));

        sw->set_on(true);
        settle(root);
        render::Frame f_on = draw_root(root, t);
        const size_t track_on = find_quad(f_on, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.h == 22.0f &&
                   q.w == 44.0f;
        });
        ASSERT_NE(track_on, kNotFound);
        EXPECT_TRUE(same_color(quad_at(f_on, track_on).color, t.accent));
        expect_clean_geometry(f_off);
        expect_clean_geometry(f_on);
    }
}

TEST(VisToggleSwitch, KnobStaysInsideTrack) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* sw = root.add_child<ToggleSwitch>(true);
        sw->set_bounds(0, 0, 100, 30);
        for (const bool state : {true, false}) {
            sw->set_on(state);
            settle(root);
            render::Frame f = draw_root(root, t);
            const size_t track = find_quad(f, [&](const render::Quad& q) {
                return q.texture == render::TextureSlot::Solid && q.w == 44.0f &&
                       q.h == 22.0f;
            });
            const size_t knob = find_quad(f, [&](const render::Quad& q) {
                return q.texture == render::TextureSlot::Solid && q.w == 16.0f &&
                       q.h == 16.0f;
            });
            ASSERT_NE(track, kNotFound);
            ASSERT_NE(knob, kNotFound);
            const render::Quad& tr = quad_at(f, track);
            const render::Quad& kn = quad_at(f, knob);
            EXPECT_GE(kn.x, tr.x);
            EXPECT_LE(kn.x + kn.w, tr.x + tr.w);
            EXPECT_GE(kn.y, tr.y);
            EXPECT_LE(kn.y + kn.h, tr.y + tr.h);
            expect_clean_geometry(f);
        }
    }
}

TEST(VisToggleSwitch, ClickAnimationConvergesToOnState) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* sw = root.add_child<ToggleSwitch>(false);
        sw->set_bounds(0, 0, 100, 30);
        render::Frame f0 = draw_root(root, t);

        root.dispatch_mouse(mouse(MouseEventType::Up, 20, 15));
        EXPECT_TRUE(sw->on());
        EXPECT_TRUE(sw->is_animating());
        for (int i = 0; i < 3; ++i) root.update(1.0f / 60.0f);
        render::Frame f_mid = draw_root(root, t);
        EXPECT_GT(frame_diff(f0, f_mid), 0u); // knob in flight

        settle(root);
        EXPECT_FALSE(sw->is_animating());
        render::Frame f1 = draw_root(root, t);
        render::Frame f2 = draw_root(root, t);
        EXPECT_TRUE(frames_equal(f1, f2)); // converged and stable
        EXPECT_GT(frame_diff(f0, f1), 0u);
        const size_t track = find_quad(f1, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.w == 44.0f &&
                   q.h == 22.0f && same_color(q.color, t.accent);
        });
        EXPECT_NE(track, kNotFound) << "converged track is not accent";
    }
}

TEST(VisToggleSwitch, IdleFrameIsStable) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* sw = root.add_child<ToggleSwitch>(true);
        sw->set_bounds(0, 0, 100, 30);
        render::Frame f1 = draw_root(root, tc.theme);
        render::Frame f2 = draw_root(root, tc.theme);
        EXPECT_TRUE(frames_equal(f1, f2));
        expect_clean_geometry(f1);
    }
}

// ===========================================================================
// ComboBox + popup
// ===========================================================================

TEST(VisComboBox, PopupDrawsAfterRegularTree) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* combo = root.add_child<ComboBox>(
            std::vector<std::string>{"alpha", "beta", "gamma"});
        combo->set_bounds(50, 50, 160, 36);
        auto* marker = root.add_child<Label>("marker");
        marker->set_bounds(50, 500, 300, 30); // far below the popup

        combo->open(true);
        render::Frame f = draw_root(root, t);

        size_t popup_first = kNotFound;
        size_t marker_last = kNotFound;
        size_t popup_count = 0;
        for (size_t i = 0; i < f.quads.size(); ++i) {
            const render::Quad& q = f.quads[i];
            if (q.y >= 86.5f && q.y <= 200.0f) { // popup band (y 87..191)
                if (popup_first == kNotFound) popup_first = i;
                ++popup_count;
            }
            if (q.y > 400.0f) marker_last = i; // marker glyphs only
        }
        ASSERT_GT(popup_count, 0u) << "popup emitted no quads";
        ASSERT_NE(marker_last, kNotFound) << "marker label not drawn";
        // Order invariant: the regular tree (marker glyphs) comes first,
        // the overlay popup strictly after.
        EXPECT_LT(marker_last, popup_first);
        expect_clean_geometry(f);
    }
}

TEST(VisComboBox, SelectedRowUsesAccent) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* combo = root.add_child<ComboBox>(
            std::vector<std::string>{"alpha", "beta", "gamma"});
        combo->set_bounds(50, 50, 160, 36);
        combo->set_selected(1);
        combo->open(true);
        render::Frame f = draw_root(root, t);
        // Row 1: y = 50 + 36 + 4 + 28 = 118... rows start at popup.y + 4:
        // row 0 = 94, row 1 = 122.
        const size_t row = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid &&
                   same_color(q.color, t.accent) &&
                   q.h == ComboBox::kRowHeight &&
                   std::fabs(q.y - 122.0f) < kEps;
        });
        ASSERT_NE(row, kNotFound) << "selected row accent missing";
        EXPECT_FLOAT_EQ(quad_at(f, row).x, 52.0f);
        EXPECT_GT(quad_at(f, row).w, 0.0f);
        expect_clean_geometry(f);
    }
}

TEST(VisComboBox, RowHoverFadeInMonotonicAndConverges) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* combo = root.add_child<ComboBox>(
            std::vector<std::string>{"alpha", "beta", "gamma"});
        combo->set_bounds(50, 50, 160, 36);
        combo->open(true);
        draw_root(root, t); // lay out the popup

        // Hover row 1 (y 122..150).
        root.dispatch_mouse(mouse(MouseEventType::Move, 60, 136));
        float prev_t = -1.0f;
        bool saw_hover = false;
        for (int i = 0; i < 400; ++i) {
            root.update(1.0f / 120.0f); // arms the row tween target
            render::Frame f = draw_root(root, t);
            const size_t idx = find_quad(f, [&](const render::Quad& q) {
                return q.texture == render::TextureSlot::Solid &&
                       q.h == ComboBox::kRowHeight &&
                       std::fabs(q.y - 122.0f) < kEps && q.w > 100.0f &&
                       !same_color(q.color, t.accent);
            });
            if (idx == kNotFound) continue;
            saw_hover = true;
            const float tt = blend_t(quad_at(f, idx).color, t.panel,
                                     t.control_hover);
            EXPECT_GE(tt, prev_t - 1e-4f) << "step " << i;
            EXPECT_LE(tt, 1.0f + 1e-3f);
            prev_t = tt;
            if (!root.any_animating()) break;
        }
        ASSERT_TRUE(saw_hover) << "row hover quad never emitted";
        settle(root);
        render::Frame f = draw_root(root, t);
        const size_t idx = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid &&
                   q.h == ComboBox::kRowHeight &&
                   std::fabs(q.y - 122.0f) < kEps && q.w > 100.0f &&
                   !same_color(q.color, t.accent);
        });
        ASSERT_NE(idx, kNotFound);
        EXPECT_TRUE(same_color(quad_at(f, idx).color, t.control_hover));
    }
}

TEST(VisComboBox, PopupBodyMatchesPopupBounds) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* combo = root.add_child<ComboBox>(
            std::vector<std::string>{"alpha", "beta", "gamma"});
        combo->set_bounds(50, 50, 160, 36);
        combo->open(true);
        render::Frame f = draw_root(root, t);

        Widget* popup = find_visible_overlay(root);
        ASSERT_NE(popup, nullptr);
        const RectF pb = popup->absolute_bounds();
        EXPECT_FLOAT_EQ(pb.x, 50.0f);
        EXPECT_FLOAT_EQ(pb.y, 90.0f); // 50 + 36 + 4
        EXPECT_FLOAT_EQ(pb.h, 3 * ComboBox::kRowHeight + 8.0f);

        const size_t body = find_quad(f, [&](const render::Quad& q) {
            return q.grad == render::GradientDir::Vertical &&
                   same_color(q.color, t.panel);
        });
        ASSERT_NE(body, kNotFound) << "popup body gradient missing";
        // Overlay quad stays exactly on the popup bounds (no spill).
        EXPECT_FLOAT_EQ(quad_at(f, body).x, pb.x);
        EXPECT_FLOAT_EQ(quad_at(f, body).y, pb.y);
        EXPECT_FLOAT_EQ(quad_at(f, body).w, pb.w);
        EXPECT_FLOAT_EQ(quad_at(f, body).h, pb.h);
        expect_clean_geometry(f);
    }
}

TEST(VisComboBox, OpenThenCloseReturnsToIdenticalFrame) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* combo = root.add_child<ComboBox>(
            std::vector<std::string>{"alpha", "beta"});
        combo->set_bounds(50, 50, 160, 36);
        // The opening click focuses the combo (focusable): keep the focus
        // ring constant across all captures.
        root.set_focus(combo);
        render::Frame f0 = draw_root(root, t);

        root.dispatch_mouse(mouse(MouseEventType::Down, 100, 60));
        EXPECT_TRUE(combo->is_open());
        render::Frame f1 = draw_root(root, t);
        EXPECT_GT(frame_diff(f0, f1), 0u);

        root.dispatch_mouse(mouse(MouseEventType::Down, 700, 550)); // outside
        EXPECT_FALSE(combo->is_open());
        // The outside click cleared focus (standard dropdown behavior);
        // restore it so the comparison isolates the open/close visuals.
        root.set_focus(combo);
        settle(root);
        render::Frame f2 = draw_root(root, t);
        EXPECT_TRUE(frames_equal(f0, f2));
    }
}

TEST(VisComboBox, HeaderOutlineAndArrowUseThemeColors) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* combo = root.add_child<ComboBox>(
            std::vector<std::string>{"alpha"});
        combo->set_bounds(50, 50, 160, 36);
        render::Frame f = draw_root(root, t);

        const size_t bg = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.w == 160.0f &&
                   q.h == 36.0f && same_color(q.color, t.control_bg);
        });
        EXPECT_NE(bg, kNotFound) << "closed header bg missing";

        // Closed outline: panel_border bars around the header.
        const size_t outline = count_quads(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid &&
                   same_color(q.color, t.panel_border) &&
                   q.h == t.border_width && q.w == 160.0f;
        });
        EXPECT_GE(outline, 2u);

        // Down arrow: three shrinking text_dim bars (10/6/2 px wide, 2 tall).
        const size_t arrows = count_quads(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid &&
                   same_color(q.color, t.text_dim) && q.h == 2.0f &&
                   (q.w == 10.0f || q.w == 6.0f || q.w == 2.0f);
        });
        EXPECT_EQ(arrows, 3u);
        expect_clean_geometry(f);
    }
}

// ===========================================================================
// Tabs
// ===========================================================================

TEST(VisTabs, ActiveTabIsAccentInactiveIsControlBg) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* tabs = root.add_child<Tabs>(
            std::vector<std::string>{"one", "two"});
        tabs->set_bounds(0, 0, 400, 300);
        tabs->add_child<Label>("page1");
        tabs->add_child<Label>("page2");
        render::Frame f = draw_root(root, t);

        render::Frame probe;
        render::RenderContext rc(atlas());
        rc.begin_frame(probe, 400, 300);
        const float w0 = rc.text_width("one") + 24.0f;
        const float w1 = rc.text_width("two") + 24.0f;
        rc.end_frame();

        const size_t active = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.h == 26.0f &&
                   std::fabs(q.w - w0) < kEps &&
                   std::fabs(q.x - 4.0f) < kEps &&
                   same_color(q.color, t.accent);
        });
        ASSERT_NE(active, kNotFound) << "active tab accent missing";
        EXPECT_FLOAT_EQ(quad_at(f, active).y, 4.0f);
        EXPECT_LE(quad_at(f, active).y + quad_at(f, active).h, Tabs::kBarHeight);

        const size_t inactive = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.h == 26.0f &&
                   std::fabs(q.w - w1) < kEps &&
                   std::fabs(q.x - (4.0f + w0 + 4.0f)) < kEps &&
                   same_color(q.color, t.control_bg);
        });
        EXPECT_NE(inactive, kNotFound) << "inactive tab bg missing";
        expect_clean_geometry(f);
    }
}

TEST(VisTabs, PageSwitchHidesPreviousPageAndReverts) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* tabs = root.add_child<Tabs>(
            std::vector<std::string>{"one", "two"});
        tabs->set_bounds(0, 0, 400, 300);
        // Page 0 carries a button: its gradient quad marks the page's quads.
        auto* p1 = tabs->add_child<Button>("page1btn", nullptr);
        p1->set_bounds(10, 44, 100, 30);
        tabs->add_child<Widget>(); // empty page 1
        render::Frame f0 = draw_root(root, t);

        ASSERT_NE(find_quad(f0, [&](const render::Quad& q) {
                      return q.grad == render::GradientDir::Vertical &&
                             same_color(q.color, t.button_grad_top);
                  }), kNotFound);

        tabs->set_active(1);
        render::Frame f1 = draw_root(root, t);
        EXPECT_GT(frame_diff(f0, f1), 0u);
        // The hidden page's button is no longer drawn.
        EXPECT_EQ(count_quads(f1, [&](const render::Quad& q) {
                      return q.grad == render::GradientDir::Vertical &&
                             same_color(q.color, t.button_grad_top);
                  }), 0u);

        tabs->set_active(0);
        render::Frame f2 = draw_root(root, t);
        EXPECT_TRUE(frames_equal(f0, f2));
        expect_clean_geometry(f1);
    }
}

TEST(VisTabs, PressReplayFlashesThenDecaysToIdle) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* tabs = root.add_child<Tabs>(
            std::vector<std::string>{"one", "two"});
        tabs->set_bounds(0, 0, 400, 300);
        tabs->add_child<Widget>();
        tabs->add_child<Widget>();
        draw_root(root, t); // cache tab widths

        render::Frame probe;
        render::RenderContext rc(atlas());
        rc.begin_frame(probe, 400, 300);
        const float w0 = rc.text_width("one") + 24.0f;
        const float w1 = rc.text_width("two") + 24.0f;
        rc.end_frame();

        // Click tab 1: press replay snaps to 1, page switches.
        root.dispatch_mouse(
            mouse(MouseEventType::Down, 4.0f + w0 + 4.0f + w1 * 0.5f, 17.0f));
        EXPECT_EQ(tabs->active(), 1u);
        render::Frame f_press = draw_root(root, t);
        const size_t flash = find_quad(f_press, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.h == 26.0f &&
                   same_color(q.color, t.accent_pressed);
        });
        ASSERT_NE(flash, kNotFound) << "press flash (accent_pressed) missing";

        settle(root);
        EXPECT_FALSE(tabs->is_animating());
        render::Frame f_idle = draw_root(root, t);
        render::Frame f_idle2 = draw_root(root, t);
        EXPECT_TRUE(frames_equal(f_idle, f_idle2));
        const size_t settled = find_quad(f_idle, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.h == 26.0f &&
                   std::fabs(q.w - w1) < kEps && same_color(q.color, t.accent);
        });
        EXPECT_NE(settled, kNotFound) << "settled active tab is not accent";
        expect_clean_geometry(f_press);
    }
}

TEST(VisTabs, IdleFrameIsStable) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* tabs = root.add_child<Tabs>(
            std::vector<std::string>{"a", "b", "c"});
        tabs->set_bounds(0, 0, 400, 300);
        for (int i = 0; i < 3; ++i) tabs->add_child<Widget>();
        render::Frame f1 = draw_root(root, tc.theme);
        render::Frame f2 = draw_root(root, tc.theme);
        EXPECT_TRUE(frames_equal(f1, f2));
        expect_clean_geometry(f1);
    }
}

// ===========================================================================
// MenuBar + popup
// ===========================================================================

TEST(VisMenuBar, DropdownDrawsAfterRegularTree) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* bar = root.add_child<MenuBar>();
        bar->set_bounds(0, 0, 400, MenuBar::kBarHeight);
        bar->add_menu("File", {{"New", nullptr}, {"Quit", nullptr}});
        auto* marker = root.add_child<Label>("marker");
        marker->set_bounds(50, 500, 300, 30);

        render::Frame f_closed = draw_root(root, t);
        const size_t bar_body = find_quad(f_closed, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.w == 400.0f &&
                   q.h == MenuBar::kBarHeight && same_color(q.color, t.panel);
        });
        ASSERT_NE(bar_body, kNotFound);

        root.dispatch_mouse(mouse(MouseEventType::Down, 20, 16));
        ASSERT_TRUE(bar->has_open_menu());
        render::Frame f_open = draw_root(root, t); // lays out the popup

        Widget* popup = find_visible_overlay(root);
        ASSERT_NE(popup, nullptr);
        const RectF pb = popup->absolute_bounds();

        size_t popup_body = kNotFound;
        size_t marker_last = kNotFound;
        for (size_t i = 0; i < f_open.quads.size(); ++i) {
            const render::Quad& q = f_open.quads[i];
            if (q.grad == render::GradientDir::Vertical &&
                same_color(q.color, t.panel) &&
                std::fabs(q.x - pb.x) < kEps && std::fabs(q.y - pb.y) < kEps) {
                popup_body = i;
            }
            if (q.y > 400.0f) marker_last = i;
        }
        ASSERT_NE(popup_body, kNotFound) << "popup body missing";
        ASSERT_NE(marker_last, kNotFound);
        // Order: regular tree (bar + marker) first, overlay popup after.
        EXPECT_LT(bar_body, popup_body);
        EXPECT_LT(marker_last, popup_body);
        expect_clean_geometry(f_open);
    }
}

TEST(VisMenuBar, OpenHighlightFadesMonotonicallyToMenuHover) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* bar = root.add_child<MenuBar>();
        bar->set_bounds(0, 0, 400, MenuBar::kBarHeight);
        bar->add_menu("File", {{"New", nullptr}});
        draw_root(root, t); // cache menu widths

        root.dispatch_mouse(mouse(MouseEventType::Down, 20, 16));
        ASSERT_TRUE(bar->has_open_menu());

        float prev_t = -1.0f;
        bool saw = false;
        for (int i = 0; i < 400; ++i) {
            root.update(1.0f / 120.0f); // arms the open_t_ target
            render::Frame f = draw_root(root, t);
            const size_t idx = find_quad(f, [&](const render::Quad& q) {
                return q.texture == render::TextureSlot::Solid &&
                       q.h == MenuBar::kBarHeight - 6.0f && q.y == 3.0f;
            });
            if (idx == kNotFound) continue;
            saw = true;
            const float tt = blend_t(quad_at(f, idx).color, t.panel,
                                     t.menu_hover);
            EXPECT_GE(tt, prev_t - 1e-4f) << "step " << i;
            prev_t = tt;
            if (!root.any_animating()) break;
        }
        ASSERT_TRUE(saw) << "open highlight never emitted";
        settle(root);
        render::Frame f = draw_root(root, t);
        const size_t idx = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid &&
                   q.h == MenuBar::kBarHeight - 6.0f && q.y == 3.0f;
        });
        ASSERT_NE(idx, kNotFound);
        EXPECT_TRUE(same_color(quad_at(f, idx).color, t.menu_hover));
    }
}

TEST(VisMenuBar, ItemClickFiresActionClosesAndRevertsToIdenticalFrame) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        int action_hits = 0;
        auto* bar = root.add_child<MenuBar>();
        bar->set_bounds(0, 0, 400, MenuBar::kBarHeight);
        bar->add_menu("File", {{"New", nullptr},
                               {"Quit", [&action_hits] { ++action_hits; }}});
        render::Frame f0 = draw_root(root, t);

        root.dispatch_mouse(mouse(MouseEventType::Down, 20, 16));
        ASSERT_TRUE(bar->has_open_menu());
        render::Frame f_open = draw_root(root, t); // lays out the popup
        EXPECT_GT(frame_diff(f0, f_open), 0u);

        Widget* popup = find_visible_overlay(root);
        ASSERT_NE(popup, nullptr);
        const RectF pb = popup->absolute_bounds();
        // Click the second row (Quit).
        root.dispatch_mouse(mouse(MouseEventType::Up, pb.x + 20.0f,
                                  pb.y + 4.0f + MenuBar::kItemHeight * 1.5f));
        EXPECT_EQ(action_hits, 1);
        EXPECT_FALSE(bar->has_open_menu());

        settle(root);
        render::Frame f2 = draw_root(root, t);
        EXPECT_TRUE(frames_equal(f0, f2));
        expect_clean_geometry(f_open);
    }
}

TEST(VisMenuBar, PopupGeometryMatchesMeasuredLayout) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        root.set_bounds(0, 0, 800, 600); // dispatch needs real root bounds
        auto* bar = root.add_child<MenuBar>();
        bar->set_bounds(0, 0, 400, MenuBar::kBarHeight);
        bar->add_menu("File", {{"New", nullptr}, {"Quit", nullptr}});

        root.dispatch_mouse(mouse(MouseEventType::Down, 20, 16));
        render::Frame f = draw_root(root, t);

        Widget* popup = find_visible_overlay(root);
        ASSERT_NE(popup, nullptr);
        const RectF pb = popup->absolute_bounds();
        EXPECT_FLOAT_EQ(pb.x, 8.0f); // theme.padding_small
        EXPECT_FLOAT_EQ(pb.y, MenuBar::kBarHeight);
        EXPECT_FLOAT_EQ(pb.h, 2 * MenuBar::kItemHeight + 8.0f);
        EXPECT_GT(pb.w, 48.0f);

        // Body quad sits exactly on the popup bounds; popup-region quads
        // (incl. shadow margin) never spill past bounds + 10px.
        const size_t body = find_quad(f, [&](const render::Quad& q) {
            return q.grad == render::GradientDir::Vertical &&
                   same_color(q.color, t.panel) &&
                   std::fabs(q.x - pb.x) < kEps &&
                   std::fabs(q.y - pb.y) < kEps;
        });
        ASSERT_NE(body, kNotFound);
        for (const auto& q : f.quads) {
            if (q.y >= pb.y - 10.0f && q.y <= pb.bottom() + 10.0f &&
                q.x >= pb.x - 10.0f && q.x <= pb.right() + 10.0f) {
                EXPECT_GE(q.x, pb.x - 10.0f);
                EXPECT_LE(q.x + q.w, pb.right() + 10.0f);
                EXPECT_GE(q.y, pb.y - 10.0f);
                EXPECT_LE(q.y + q.h, pb.bottom() + 10.0f);
            }
        }
        expect_clean_geometry(f);
    }
}

// ===========================================================================
// Dialog
// ===========================================================================

TEST(VisDialog, ScrimCoversFrameAndDrawsAfterRegularTree) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* b = root.add_child<Button>("Go", nullptr);
        b->set_bounds(0, 0, 100, 40);
        auto* dialog = root.add_child<Dialog>("Confirm");
        dialog->set_bounds(0, 0, 400, 300);
        dialog->visible = false;

        render::Frame f_closed = draw_root(root, t, 400, 300);
        ASSERT_FALSE(f_closed.quads.empty());
        const size_t regular_count = f_closed.quads.size();

        root.open_modal(dialog);
        dialog->visible = true;
        render::Frame f_open = draw_root(root, t, 400, 300);

        const size_t scrim = find_quad(f_open, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.x == 0.0f &&
                   q.y == 0.0f && q.w == 400.0f && q.h == 300.0f &&
                   same_color(q.color, t.scrim);
        });
        ASSERT_NE(scrim, kNotFound) << "full-frame scrim missing";
        // Order invariant: every regular-tree quad precedes the scrim, and
        // the regular prefix is unchanged by opening the dialog.
        EXPECT_EQ(scrim, regular_count);
        for (size_t i = 0; i < regular_count; ++i) {
            ASSERT_TRUE(quad_eq(f_open.quads[i], f_closed.quads[i]))
                << "regular tree changed at quad " << i;
        }
        expect_clean_geometry(f_open);
    }
}

TEST(VisDialog, ScrimBelowPanelBelowTooltip) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* dialog = root.add_child<Dialog>("Confirm");
        dialog->set_bounds(0, 0, 800, 600);
        dialog->set_panel_size(200, 100);
        dialog->panel()->tooltip = "tip";
        root.open_modal(dialog);
        draw_root(root, t, 800, 600); // lay out the panel

        // Hover inside the modal subtree so the tooltip dwell runs.
        root.dispatch_mouse(mouse(MouseEventType::Move, 400, 300));
        for (int i = 0; i < 6; ++i) root.update(0.1f);
        ASSERT_NE(root.tooltip_widget(), nullptr);

        render::Frame f = draw_root(root, t, 800, 600);
        const size_t scrim = find_quad(f, [&](const render::Quad& q) {
            return q.w == 800.0f && q.h == 600.0f &&
                   same_color(q.color, t.scrim);
        });
        const size_t panel_body = find_quad(f, [&](const render::Quad& q) {
            return q.grad == render::GradientDir::Vertical &&
                   same_color(q.color, t.panel);
        });
        const size_t bubble = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.h == 26.0f &&
                   same_color(q.color, t.tooltip_bg);
        });
        ASSERT_NE(scrim, kNotFound);
        ASSERT_NE(panel_body, kNotFound);
        ASSERT_NE(bubble, kNotFound);
        // Order invariant: scrim < panel body < tooltip bubble.
        EXPECT_LT(scrim, panel_body);
        EXPECT_LT(panel_body, bubble);
        // Everything after the bubble is tooltip text only.
        for (size_t i = bubble + 1; i < f.quads.size(); ++i) {
            EXPECT_EQ(f.quads[i].texture, render::TextureSlot::Atlas);
            EXPECT_TRUE(same_color(f.quads[i].color, t.tooltip_text));
        }
        expect_clean_geometry(f);
    }
}

TEST(VisDialog, ModalBlocksTooltipFromWidgetsBehind) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* behind = root.add_child<Label>("behind");
        behind->set_bounds(10, 10, 100, 30);
        behind->tooltip = "should never show";

        auto* dialog = root.add_child<Dialog>("Modal");
        dialog->set_bounds(0, 0, 800, 600);
        root.open_modal(dialog);

        root.dispatch_mouse(mouse(MouseEventType::Move, 50, 25));
        for (int i = 0; i < 10; ++i) root.update(0.1f);
        EXPECT_EQ(root.tooltip_widget(), nullptr);
        Widget* hov = root.hovered_widget();
        EXPECT_NE(hov, nullptr);
        // The hover target is inside the modal, never the widget behind it.
        bool in_modal = false;
        for (Widget* w = hov; w; w = w->parent) {
            if (w == dialog) in_modal = true;
        }
        EXPECT_TRUE(in_modal);
    }
}

TEST(VisDialog, EscapeClosesModalAndLeavesNoFocusResidue) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* dialog = root.add_child<Dialog>("Confirm");
        dialog->set_bounds(0, 0, 400, 300);
        dialog->set_panel_size(200, 100);
        auto* ok = dialog->panel()->add_child<Button>("OK", nullptr);
        ok->set_bounds(60, 40, 80, 30);
        root.open_modal(dialog);
        draw_root(root, tc.theme, 400, 300);
        root.set_focus(ok);
        ASSERT_EQ(root.focused_widget(), ok);

        EXPECT_TRUE(root.dispatch_key(key(Key::Escape)));
        EXPECT_EQ(root.modal(), nullptr);
        EXPECT_FALSE(dialog->visible);
        // Focus must not linger inside the hidden dialog.
        EXPECT_EQ(root.focused_widget(), nullptr);
    }
}

TEST(VisDialog, EnterTriggersDefaultButtonWithPressReplay) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        int hits = 0;
        auto* dialog = root.add_child<Dialog>("Confirm");
        dialog->set_bounds(0, 0, 400, 300);
        auto* ok = dialog->panel()->add_child<Button>("OK", [&hits] { ++hits; });
        ok->set_bounds(60, 40, 80, 30);
        dialog->set_default_button(ok);
        root.open_modal(dialog);

        EXPECT_TRUE(root.dispatch_key(key(Key::Enter)));
        EXPECT_EQ(hits, 1);
        EXPECT_TRUE(ok->is_animating()); // press replay in flight
        settle(root);
        EXPECT_FALSE(ok->is_animating());
        expect_clean_geometry(draw_root(root, tc.theme, 400, 300));
    }
}

TEST(VisDialog, PanelIsCenteredAndDrawnAtCenteredBounds) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* dialog = root.add_child<Dialog>("Confirm");
        dialog->set_bounds(0, 0, 400, 300);
        dialog->set_panel_size(200, 100);
        render::Frame f = draw_root(root, t, 400, 300);

        EXPECT_TRUE(rect_eq(dialog->panel()->bounds(), RectF(100, 100, 200, 100)));
        const size_t body = find_quad(f, [&](const render::Quad& q) {
            return q.grad == render::GradientDir::Vertical &&
                   same_color(q.color, t.panel) && q.w == 200.0f &&
                   q.h == 100.0f;
        });
        ASSERT_NE(body, kNotFound);
        EXPECT_FLOAT_EQ(quad_at(f, body).x, 100.0f);
        EXPECT_FLOAT_EQ(quad_at(f, body).y, 100.0f);
        expect_clean_geometry(f);
    }
}

// ===========================================================================
// ScrollView
// ===========================================================================

TEST(VisScrollView, ThumbDrawnAfterClippedChildren) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* sv = root.add_child<ScrollView>();
        sv->set_bounds(0, 0, 200, 300);
        sv->set_content_height(900.0f);
        auto* child = sv->add_child<Button>("content", nullptr);
        child->set_bounds(0, 0, 180, 40);

        render::Frame f = draw_root(root, t);
        const size_t thumb = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.w == 4.0f &&
                   q.h > 30.0f && same_color(q.color, t.thumb);
        });
        ASSERT_NE(thumb, kNotFound) << "vertical thumb missing";
        EXPECT_FLOAT_EQ(quad_at(f, thumb).clip_w, 0.0f); // drawn after pop_clip

        // Order invariant: every clipped (row/content) quad precedes the
        // thumb; the thumb is the last emitted quad.
        size_t last_clipped = kNotFound;
        for (size_t i = 0; i < f.quads.size(); ++i) {
            if (f.quads[i].clip_w > 0.0f) last_clipped = i;
        }
        ASSERT_NE(last_clipped, kNotFound) << "no clipped content quads";
        EXPECT_LT(last_clipped, thumb);
        expect_clean_geometry(f);
    }
}

TEST(VisScrollView, ThumbStaysInsideBoundsAtAllScrolls) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* sv = root.add_child<ScrollView>();
        sv->set_bounds(0, 0, 200, 300);
        sv->set_content_height(900.0f);
        sv->add_child<Label>("content");
        draw_root(root, t);

        // Wheel steps are 40px; targets are multiples of 40 within
        // max_scroll = 600. Notches are relative to the current offset.
        const float thumb_h = 100.0f; // max(30, 300 * 300/900)
        for (const float target : {0.0f, 280.0f, 560.0f}) {
            const int notches =
                static_cast<int>((target - sv->scroll_offset()) / 40.0f);
            for (int i = 0; i < notches; ++i) {
                root.dispatch_mouse(wheel(-1.0f, 100, 150));
            }
            EXPECT_NEAR(sv->scroll_offset(), target, kEps);
            render::Frame f = draw_root(root, t);
            const size_t thumb = find_quad(f, [&](const render::Quad& q) {
                return q.texture == render::TextureSlot::Solid && q.w == 4.0f &&
                       q.h > 30.0f;
            });
            ASSERT_NE(thumb, kNotFound);
            const render::Quad& q = quad_at(f, thumb);
            EXPECT_FLOAT_EQ(q.x, 192.0f); // r.right - 8
            EXPECT_NEAR(q.h, thumb_h, kEps);
            EXPECT_GE(q.y, 0.0f - kEps);
            EXPECT_LE(q.y + q.h, 300.0f + kEps); // inside the track
            const float expected_y = (target / 600.0f) * (300.0f - thumb_h);
            EXPECT_NEAR(q.y, expected_y, kEps);
        }
    }
}

TEST(VisScrollView, WheelScrollDiffNonzeroAndRevertConvergesToZero) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* sv = root.add_child<ScrollView>();
        sv->set_bounds(0, 0, 200, 300);
        sv->set_content_height(900.0f);
        auto* child = sv->add_child<Label>("row content");
        child->set_bounds(0, 0, 180, 30);
        render::Frame f0 = draw_root(root, t);

        for (int i = 0; i < 3; ++i) {
            root.dispatch_mouse(wheel(-1.0f, 100, 150));
        }
        EXPECT_GT(sv->scroll_offset(), 0.0f);
        render::Frame f1 = draw_root(root, t);
        EXPECT_GT(frame_diff(f0, f1), 0u); // input moved the content

        for (int i = 0; i < 3; ++i) {
            root.dispatch_mouse(wheel(1.0f, 100, 150));
        }
        EXPECT_FLOAT_EQ(sv->scroll_offset(), 0.0f);
        render::Frame f2 = draw_root(root, t);
        EXPECT_EQ(frame_diff(f0, f2), 0u); // undo converged back to zero
    }
}

TEST(VisScrollView, ThumbColorIsThemeThumbWhenIdle) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* sv = root.add_child<ScrollView>();
        sv->set_bounds(0, 0, 200, 300);
        sv->set_content_height(900.0f);
        render::Frame f = draw_root(root, t);
        const size_t thumb = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.w == 4.0f &&
                   q.h > 30.0f;
        });
        ASSERT_NE(thumb, kNotFound);
        EXPECT_TRUE(same_color(quad_at(f, thumb).color, t.thumb));
        EXPECT_FLOAT_EQ(quad_at(f, thumb).radius, t.track_height * 0.5f);
    }
}

TEST(VisScrollView, HorizontalThumbGeometry) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* sv = root.add_child<ScrollView>();
        sv->set_bounds(0, 0, 200, 300);
        sv->set_content_width(600.0f);
        sv->add_child<Label>("wide content");
        draw_root(root, t);

        sv->set_scroll_x(200.0f);
        render::Frame f = draw_root(root, t);
        const size_t thumb = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.h == 4.0f &&
                   q.w > 30.0f;
        });
        ASSERT_NE(thumb, kNotFound) << "horizontal thumb missing";
        const render::Quad& q = quad_at(f, thumb);
        // thumb_w = max(30, 200 * 200/600); travel = 200 - thumb_w.
        const float thumb_w = std::max(30.0f, 200.0f * 200.0f / 600.0f);
        EXPECT_NEAR(q.w, thumb_w, kEps);
        EXPECT_FLOAT_EQ(q.y, 292.0f); // r.bottom - 8
        EXPECT_NEAR(q.x, (200.0f / 400.0f) * (200.0f - thumb_w), kEps);
        EXPECT_GE(q.x, 0.0f - kEps);
        EXPECT_LE(q.x + q.w, 200.0f + kEps);
        expect_clean_geometry(f);
    }
}

// ===========================================================================
// ListView + thumb
// ===========================================================================

TEST(VisListView, ThumbDrawnAfterRowClipAndInsideBounds) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* list = root.add_child<ListView>();
        list->set_bounds(0, 0, 200, 140);
        std::vector<std::string> items;
        for (int i = 0; i < 20; ++i) items.push_back("row" + std::to_string(i));
        list->set_items(std::move(items));

        render::Frame f = draw_root(root, t);
        const size_t thumb = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.w == 4.0f &&
                   q.h > 30.0f && same_color(q.color, t.thumb);
        });
        ASSERT_NE(thumb, kNotFound) << "list thumb missing";
        EXPECT_FLOAT_EQ(quad_at(f, thumb).clip_w, 0.0f);

        // Row text quads are clipped; the thumb comes after all of them.
        size_t last_clipped = kNotFound;
        for (size_t i = 0; i < f.quads.size(); ++i) {
            if (f.quads[i].clip_w > 0.0f) last_clipped = i;
        }
        ASSERT_NE(last_clipped, kNotFound);
        EXPECT_LT(last_clipped, thumb);
        EXPECT_FLOAT_EQ(quad_at(f, thumb).x, 192.0f);
        EXPECT_GE(quad_at(f, thumb).y, 0.0f - kEps);
        EXPECT_LE(quad_at(f, thumb).y + quad_at(f, thumb).h, 140.0f + kEps);
        expect_clean_geometry(f);
    }
}

TEST(VisListView, RowHoverFadeInIsMonotonicAndConverges) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* list = root.add_child<ListView>();
        list->set_bounds(0, 0, 200, 140);
        list->set_items({"r0", "r1", "r2"});
        draw_root(root, t);

        // Hover row 1 (y 28..56).
        root.dispatch_mouse(mouse(MouseEventType::Move, 50, 40));
        float prev_t = -1.0f;
        bool saw = false;
        for (int i = 0; i < 400; ++i) {
            root.update(1.0f / 120.0f); // arms the row tween target
            render::Frame f = draw_root(root, t);
            const size_t idx = find_quad(f, [&](const render::Quad& q) {
                return q.texture == render::TextureSlot::Solid &&
                       q.w == 196.0f && q.h == ListView::kDefaultRowHeight &&
                       std::fabs(q.y - 28.0f) < kEps;
            });
            if (idx == kNotFound) continue;
            saw = true;
            const float tt = blend_t(quad_at(f, idx).color, t.control_bg,
                                     t.control_hover);
            EXPECT_GE(tt, prev_t - 1e-4f) << "step " << i;
            EXPECT_LE(tt, 1.0f + 1e-3f);
            prev_t = tt;
            if (!root.any_animating()) break;
        }
        ASSERT_TRUE(saw) << "row hover quad never emitted";
        settle(root);
        EXPECT_FALSE(list->is_animating());
        render::Frame f = draw_root(root, t);
        const size_t idx = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid &&
                   q.w == 196.0f && q.h == ListView::kDefaultRowHeight &&
                   std::fabs(q.y - 28.0f) < kEps;
        });
        ASSERT_NE(idx, kNotFound);
        EXPECT_TRUE(same_color(quad_at(f, idx).color, t.control_hover));
    }
}

TEST(VisListView, SelectedRowHighlightIsAccent) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* list = root.add_child<ListView>();
        list->set_bounds(0, 0, 200, 140);
        list->set_items({"r0", "r1", "r2"});
        list->set_selected(2);
        render::Frame f = draw_root(root, t);
        const size_t row = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid &&
                   same_color(q.color, t.accent) &&
                   std::fabs(q.y - 56.0f) < kEps && q.w == 196.0f;
        });
        ASSERT_NE(row, kNotFound) << "selection accent missing";
        expect_clean_geometry(f);
    }
}

TEST(VisListView, ScrollDiffNonzeroAndRevertConvergesToZero) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* list = root.add_child<ListView>();
        list->set_bounds(0, 0, 200, 140);
        std::vector<std::string> items;
        for (int i = 0; i < 50; ++i) items.push_back("row" + std::to_string(i));
        list->set_items(std::move(items));
        render::Frame f0 = draw_root(root, tc.theme);
        EXPECT_FALSE(f0.quads.empty());

        for (int i = 0; i < 5; ++i) {
            root.dispatch_mouse(wheel(-1.0f, 100, 70));
        }
        EXPECT_GT(list->scroll_offset(), 0.0f);
        render::Frame f1 = draw_root(root, tc.theme);
        EXPECT_GT(frame_diff(f0, f1), 0u);

        for (int i = 0; i < 5; ++i) {
            root.dispatch_mouse(wheel(1.0f, 100, 70));
        }
        EXPECT_FLOAT_EQ(list->scroll_offset(), 0.0f);
        render::Frame f2 = draw_root(root, tc.theme);
        EXPECT_EQ(frame_diff(f0, f2), 0u);
    }
}

TEST(VisListView, ThumbTracksScrollOffset) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* list = root.add_child<ListView>();
        list->set_bounds(0, 0, 200, 140);
        std::vector<std::string> items;
        for (int i = 0; i < 20; ++i) items.push_back("row" + std::to_string(i));
        list->set_items(std::move(items));
        draw_root(root, t);

        list->scroll_to(10);
        // scroll = 10*28 + 28 - 140 = 168; max = 420; thumb_h = 35, travel 105.
        EXPECT_NEAR(list->scroll_offset(), 168.0f, kEps);
        render::Frame f = draw_root(root, t);
        const size_t thumb = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.w == 4.0f &&
                   q.h > 30.0f;
        });
        ASSERT_NE(thumb, kNotFound);
        EXPECT_NEAR(quad_at(f, thumb).h, 35.0f, kEps);
        EXPECT_NEAR(quad_at(f, thumb).y, (168.0f / 420.0f) * 105.0f, kEps);
        expect_clean_geometry(f);
    }
}

TEST(VisListView, IdleFrameIsStableAcrossThemes) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* list = root.add_child<ListView>();
        list->set_bounds(0, 0, 200, 140);
        list->set_items({"a", "b", "c", "d"});
        render::Frame f1 = draw_root(root, tc.theme);
        render::Frame f2 = draw_root(root, tc.theme);
        EXPECT_TRUE(frames_equal(f1, f2));
        expect_clean_geometry(f1);
    }
}

// ===========================================================================
// ImageView
// ===========================================================================

TEST(VisImageView, PlaceholderIsSliderTrackRounded) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* iv = root.add_child<ImageView>();
        iv->set_bounds(0, 0, 120, 80);
        render::Frame f = draw_root(root, t);
        ASSERT_EQ(f.quads.size(), 1u);
        const render::Quad& q = quad_at(f, 0);
        EXPECT_TRUE(same_color(q.color, t.slider_track));
        EXPECT_FLOAT_EQ(q.radius, t.radius_small);
        EXPECT_FLOAT_EQ(q.w, 120.0f);
        EXPECT_FLOAT_EQ(q.h, 80.0f);
        expect_clean_geometry(f);
    }
}

TEST(VisImageView, UniformFitPreservesAspectAndCenters) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* iv = root.add_child<ImageView>();
        iv->set_bounds(0, 0, 200, 200);
        iv->set_texture(7, 100, 50);
        iv->set_fit(ImageView::Fit::Uniform);
        render::Frame f = draw_root(root, tc.theme);
        const size_t img = find_quad(f, [](const render::Quad& q) {
            return q.texture == render::TextureSlot::Image;
        });
        ASSERT_NE(img, kNotFound) << "image quad missing";
        const render::Quad& q = quad_at(f, img);
        EXPECT_EQ(q.texture_id, 7u);
        // scale = min(200/100, 200/50) = 2 -> 200x100 centered vertically.
        EXPECT_FLOAT_EQ(q.x, 0.0f);
        EXPECT_FLOAT_EQ(q.y, 50.0f);
        EXPECT_FLOAT_EQ(q.w, 200.0f);
        EXPECT_FLOAT_EQ(q.h, 100.0f);
        EXPECT_FLOAT_EQ(q.u0, 0.0f);
        EXPECT_FLOAT_EQ(q.u1, 1.0f);
        expect_clean_geometry(f);
    }
}

TEST(VisImageView, CenterFitClampsAndAdjustsUVs) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* iv = root.add_child<ImageView>();
        iv->set_bounds(0, 0, 100, 100);
        iv->set_texture(7, 300, 300);
        iv->set_fit(ImageView::Fit::Center);
        render::Frame f = draw_root(root, tc.theme);
        const size_t img = find_quad(f, [](const render::Quad& q) {
            return q.texture == render::TextureSlot::Image;
        });
        ASSERT_NE(img, kNotFound);
        const render::Quad& q = quad_at(f, img);
        EXPECT_FLOAT_EQ(q.w, 100.0f);
        EXPECT_FLOAT_EQ(q.h, 100.0f);
        // Native origin at (-100, -100): the visible window maps to 1/3..2/3.
        EXPECT_FLOAT_EQ(q.u0, 1.0f / 3.0f);
        EXPECT_FLOAT_EQ(q.v0, 1.0f / 3.0f);
        EXPECT_FLOAT_EQ(q.u1, 2.0f / 3.0f);
        EXPECT_FLOAT_EQ(q.v1, 2.0f / 3.0f);
        expect_clean_geometry(f);
    }
}

TEST(VisImageView, TintFlowsToQuadColor) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* iv = root.add_child<ImageView>();
        iv->set_bounds(0, 0, 100, 100);
        iv->set_texture(3, 50, 50);
        const render::Color tint{10, 20, 30, 200};
        iv->set_tint(tint);
        render::Frame f = draw_root(root, tc.theme);
        const size_t img = find_quad(f, [](const render::Quad& q) {
            return q.texture == render::TextureSlot::Image;
        });
        ASSERT_NE(img, kNotFound);
        EXPECT_TRUE(same_color(quad_at(f, img).color, tint));
        EXPECT_EQ(quad_at(f, img).texture_id, 3u);
    }
}

// ===========================================================================
// GridLayout
// ===========================================================================

TEST(VisGridLayout, CellsFillGridWithoutOverlap) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* g = root.add_child<GridLayout>(2, 2);
        g->set_bounds(0, 0, 208, 108); // padding 8, spacing 8 -> cells 92x42
        g->set_padding(8.0f);
        g->set_spacing(8.0f, 8.0f);
        for (int i = 0; i < 4; ++i) g->add_child<Label>("cell");
        render::Frame f = draw_root(root, tc.theme);

        const RectF expected[4] = {
            RectF(8, 8, 92, 42), RectF(108, 8, 92, 42),
            RectF(8, 58, 92, 42), RectF(108, 58, 92, 42),
        };
        for (size_t i = 0; i < 4; ++i) {
            EXPECT_TRUE(rect_eq(g->children()[i]->bounds(), expected[i]))
                << "cell " << i;
        }
        // Pairwise disjoint and inside the grid.
        for (size_t i = 0; i < 4; ++i) {
            for (size_t j = i + 1; j < 4; ++j) {
                EXPECT_LE(g->children()[i]->bounds()
                              .intersected(g->children()[j]->bounds())
                              .w, kEps);
            }
            const RectF b = g->children()[i]->bounds();
            EXPECT_GE(b.x, 0.0f);
            EXPECT_GE(b.y, 0.0f);
            EXPECT_LE(b.right(), 208.0f);
            EXPECT_LE(b.bottom(), 108.0f);
        }
        expect_clean_geometry(f);
    }
}

TEST(VisGridLayout, ColumnWeightsResizeTracks) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* g = root.add_child<GridLayout>(1, 2);
        g->set_bounds(0, 0, 208, 50);
        g->set_padding(8.0f);
        g->set_spacing(8.0f, 8.0f);
        g->add_child<Label>("a");
        g->add_child<Label>("b");
        g->set_col_weight(0, 3.0f);
        draw_root(root, tc.theme);
        // avail = 208 - 16 - 8 = 184 -> col0 = 138, col1 = 46.
        EXPECT_NEAR(g->children()[0]->bounds().w, 138.0f, kEps);
        EXPECT_NEAR(g->children()[1]->bounds().w, 46.0f, kEps);
        EXPECT_NEAR(g->children()[0]->bounds().x, 8.0f, kEps);
        EXPECT_NEAR(g->children()[1]->bounds().x, 8.0f + 138.0f + 8.0f, kEps);
    }
}

TEST(VisGridLayout, ExplicitSpanCoversTracksPlusSpacing) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* g = root.add_child<GridLayout>(1, 2);
        g->set_bounds(0, 0, 200, 50);
        g->set_padding(8.0f);
        g->set_spacing(8.0f, 8.0f);
        auto* wide = g->add_child<Label>("wide");
        g->add_child<Label>("narrow");
        g->place(wide, 0, 0, 1, 2);
        draw_root(root, tc.theme);
        // Track avail = 200 - 16 - 8 = 176 -> 88 + 88; the span covers
        // both tracks plus the inner spacing: 88 + 8 + 88 = 184.
        EXPECT_NEAR(wide->bounds().x, 8.0f, kEps);
        EXPECT_NEAR(wide->bounds().w, 184.0f, kEps);
        EXPECT_NEAR(wide->bounds().y, 8.0f, kEps);
        expect_clean_geometry(draw_root(root, tc.theme));
    }
}

// ===========================================================================
// FlowLayout
// ===========================================================================

TEST(VisFlowLayout, ChildrenWrapToNewRow) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* fl = root.add_child<FlowLayout>();
        fl->set_bounds(0, 0, 300, 200);
        fl->set_padding(8.0f);
        fl->set_spacing(8.0f);
        fl->set_child_height(32.0f);
        for (int i = 0; i < 3; ++i) {
            fl->add_child<Label>("item");
            fl->set_child_width(static_cast<size_t>(i), 100.0f);
        }
        render::Frame f = draw_root(root, tc.theme);
        // Row 1: x = 8, 116; third wraps (224 + 100 > 300 - 8).
        EXPECT_TRUE(rect_eq(fl->children()[0]->bounds(), RectF(8, 8, 100, 32)));
        EXPECT_TRUE(rect_eq(fl->children()[1]->bounds(), RectF(116, 8, 100, 32)));
        EXPECT_TRUE(rect_eq(fl->children()[2]->bounds(), RectF(8, 48, 100, 32)));
        expect_clean_geometry(f);
    }
}

TEST(VisFlowLayout, ChildrenInsideBoundsAndStable) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* fl = root.add_child<FlowLayout>();
        fl->set_bounds(0, 0, 300, 200);
        fl->set_child_height(32.0f);
        for (int i = 0; i < 5; ++i) {
            fl->add_child<Label>("i");
            fl->set_child_width(static_cast<size_t>(i), 80.0f);
        }
        render::Frame f1 = draw_root(root, tc.theme);
        render::Frame f2 = draw_root(root, tc.theme);
        EXPECT_TRUE(frames_equal(f1, f2));
        for (const auto& c : fl->children()) {
            const RectF b = c->bounds();
            EXPECT_GE(b.x, 0.0f);
            EXPECT_GE(b.y, 0.0f);
            EXPECT_LE(b.right(), 300.0f);
            EXPECT_LE(b.bottom(), 200.0f);
        }
        expect_clean_geometry(f1);
    }
}

// ===========================================================================
// FormLayout
// ===========================================================================

TEST(VisFormLayout, LabelColumnAlignedFieldsRightOfIt) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* form = root.add_child<FormLayout>();
        form->set_bounds(0, 0, 400, 200);
        form->set_label_width(100.0f);
        form->set_padding(8.0f);
        // spacing defaults to 10, row_h 32.
        Widget* field0 = nullptr;
        Widget* field1 = nullptr;
        {
            std::unique_ptr<Widget> label = std::make_unique<Label>("Name");
            auto field = std::make_unique<TextBox>();
            field0 = field.get();
            form->add_row(std::move(label), std::move(field));
        }
        {
            std::unique_ptr<Widget> label = std::make_unique<Label>("Email");
            auto field = std::make_unique<TextBox>();
            field1 = field.get();
            form->add_row(std::move(label), std::move(field));
        }
        render::Frame f = draw_root(root, tc.theme);

        // Labels share the column; fields start at padding + label + spacing.
        EXPECT_FLOAT_EQ(field0->bounds().x, 118.0f);
        EXPECT_FLOAT_EQ(field1->bounds().x, 118.0f);
        EXPECT_FLOAT_EQ(field0->bounds().y, 8.0f);
        EXPECT_FLOAT_EQ(field1->bounds().y, 50.0f);
        EXPECT_FLOAT_EQ(field0->bounds().w, 400.0f - 118.0f - 8.0f);
        // Label widgets are the even-indexed children.
        EXPECT_FLOAT_EQ(form->children()[0]->bounds().x, 8.0f);
        EXPECT_FLOAT_EQ(form->children()[2]->bounds().x, 8.0f);
        expect_clean_geometry(f);
    }
}

TEST(VisFormLayout, RowsStackWithoutOverlapAndStable) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* form = root.add_child<FormLayout>();
        form->set_bounds(0, 0, 400, 300);
        form->set_label_width(80.0f);
        for (int i = 0; i < 3; ++i) {
            form->add_row(std::make_unique<Label>("l"),
                          std::make_unique<Label>("f"));
        }
        render::Frame f1 = draw_root(root, tc.theme);
        render::Frame f2 = draw_root(root, tc.theme);
        EXPECT_TRUE(frames_equal(f1, f2));
        // Rows do not overlap vertically.
        for (size_t r = 0; r + 1 < form->row_count(); ++r) {
            const RectF a = form->children()[r * 2]->bounds();
            const RectF b = form->children()[(r + 1) * 2]->bounds();
            EXPECT_LE(a.bottom(), b.y + kEps);
        }
        expect_clean_geometry(f1);
    }
}

// ===========================================================================
// AnchorLayout
// ===========================================================================

TEST(VisAnchorLayout, RightBottomAnchorPositionsChild) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* al = root.add_child<AnchorLayout>();
        al->set_bounds(0, 0, 400, 300);
        auto* c = al->add_child<Label>("corner");
        c->set_bounds(0, 0, 50, 40);
        AnchorSpec spec;
        spec.align_x = AlignH::Right;
        spec.align_y = AlignV::Bottom;
        spec.margin = 10.0f;
        al->set_anchor(c, spec);
        render::Frame f = draw_root(root, tc.theme);
        EXPECT_TRUE(rect_eq(c->bounds(), RectF(340, 250, 50, 40)));
        expect_clean_geometry(f);
    }
}

TEST(VisAnchorLayout, StretchAndCenterRespectMargins) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* al = root.add_child<AnchorLayout>();
        al->set_bounds(0, 0, 400, 300);
        auto* c = al->add_child<Label>("bar");
        c->set_bounds(0, 0, 0, 40);
        AnchorSpec spec;
        spec.align_x = AlignH::Center;
        spec.align_y = AlignV::Center;
        spec.stretch_x = true;
        spec.margin = 20.0f;
        al->set_anchor(c, spec);
        render::Frame f = draw_root(root, tc.theme);
        // stretch_x: w = 400 - 2*20 = 360 at x = 20; centered vertically.
        EXPECT_TRUE(rect_eq(c->bounds(), RectF(20, 130, 360, 40)));
        expect_clean_geometry(f);
    }
}

// ===========================================================================
// SplitPane
// ===========================================================================

TEST(VisSplitPane, HandleSitsInPaneGap) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* sp = root.add_child<SplitPane>();
        sp->set_bounds(0, 0, 400, 300);
        for (int i = 0; i < 3; ++i) sp->add_child<Panel>();
        render::Frame f = draw_root(root, t); // lays out

        // Handle bars: 8px wide, full cross extent.
        std::vector<const render::Quad*> bars;
        for (const auto& q : f.quads) {
            if (q.texture == render::TextureSlot::Solid && q.w == 8.0f &&
                q.h == 300.0f) {
                bars.push_back(&q);
            }
        }
        ASSERT_EQ(bars.size(), 2u);

        // avail = 400 - 2*8 = 384 -> each pane 128.
        const float pane = (400.0f - 16.0f) / 3.0f;
        for (size_t h = 0; h + 1 < sp->children().size(); ++h) {
            const RectF left = sp->children()[h]->bounds();
            const RectF right = sp->children()[h + 1]->bounds();
            EXPECT_NEAR(left.right(), (h + 1) * pane + h * 8.0f, kEps);
            // The handle bar fills exactly the gap between the panes.
            const render::Quad& bq = *bars[h];
            EXPECT_GE(bq.x, left.right() - kEps);
            EXPECT_LE(bq.x + bq.w, right.x + kEps);
            EXPECT_NEAR(bq.x, left.right(), kEps);
        }
        expect_clean_geometry(f);
    }
}

TEST(VisSplitPane, GripLineStaysInsideHandle) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* sp = root.add_child<SplitPane>();
        sp->set_bounds(0, 0, 400, 300);
        sp->add_child<Panel>();
        sp->add_child<Panel>();
        render::Frame f = draw_root(root, t);
        const size_t bar = find_quad(f, [](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.w == 8.0f &&
                   q.h == 300.0f;
        });
        const size_t grip = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.w == 2.0f &&
                   same_color(q.color, tc.theme.text_dim);
        });
        ASSERT_NE(bar, kNotFound);
        ASSERT_NE(grip, kNotFound);
        const render::Quad& b = quad_at(f, bar);
        const render::Quad& g = quad_at(f, grip);
        EXPECT_GE(g.x, b.x);
        EXPECT_LE(g.x + g.w, b.x + b.w);
        EXPECT_GE(g.y, b.y);
        EXPECT_LE(g.y + g.h, b.y + b.h);
        expect_clean_geometry(f);
    }
}

TEST(VisSplitPane, DragMovesHandleAndRevertDiffConvergesToZero) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        root.motion_scale = 0.0f;
        auto* sp = root.add_child<SplitPane>();
        sp->set_bounds(0, 0, 400, 300);
        sp->add_child<Panel>();
        sp->add_child<Panel>();
        render::Frame f0 = draw_root(root, t);
        const std::vector<float> orig_sizes = sp->sizes();
        ASSERT_EQ(orig_sizes.size(), 2u);

        // Grab the handle (between the two 197px panes) and drag +40px.
        const float handle_x = orig_sizes[0] + 3.0f;
        root.dispatch_mouse(mouse(MouseEventType::Down, handle_x, 150.0f));
        root.dispatch_mouse(
            mouse(MouseEventType::Move, handle_x + 40.0f, 150.0f));
        root.dispatch_mouse(mouse(MouseEventType::Up, handle_x + 40.0f, 150.0f));
        EXPECT_NEAR(sp->sizes()[0], orig_sizes[0] + 40.0f, kEps);
        render::Frame f1 = draw_root(root, t);
        EXPECT_GT(frame_diff(f0, f1), 0u); // injected drag changed the frame

        // Undo: restore the original sizes and move the mouse away.
        sp->set_sizes(orig_sizes);
        sp->layout_children();
        root.dispatch_mouse(mouse(MouseEventType::Move, 700.0f, 550.0f));
        settle(root);
        render::Frame f2 = draw_root(root, t);
        EXPECT_EQ(frame_diff(f0, f2), 0u);
    }
}

TEST(VisSplitPane, HandleColorIdleHoverDragStates) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* sp = root.add_child<SplitPane>();
        sp->set_bounds(0, 0, 400, 300);
        sp->add_child<Panel>();
        sp->add_child<Panel>();
        draw_root(root, t);
        const float handle_x = sp->sizes()[0] + 3.0f;

        auto bar_color = [&](const render::Frame& f) {
            const size_t bar = find_quad(f, [](const render::Quad& q) {
                return q.texture == render::TextureSlot::Solid &&
                       q.w == 8.0f && q.h == 300.0f;
            });
            EXPECT_NE(bar, kNotFound);
            return bar == kNotFound ? render::Color{} : quad_at(f, bar).color;
        };

        render::Frame f_idle = draw_root(root, t);
        EXPECT_TRUE(same_color(bar_color(f_idle), t.control_bg));

        root.dispatch_mouse(mouse(MouseEventType::Move, handle_x, 150.0f));
        settle(root);
        render::Frame f_hover = draw_root(root, t);
        EXPECT_TRUE(same_color(bar_color(f_hover), t.control_hover));

        root.dispatch_mouse(mouse(MouseEventType::Down, handle_x, 150.0f));
        render::Frame f_drag = draw_root(root, t);
        EXPECT_TRUE(same_color(bar_color(f_drag), t.accent));

        root.dispatch_mouse(mouse(MouseEventType::Up, handle_x, 150.0f));
        settle(root);
        render::Frame f_after = draw_root(root, t);
        EXPECT_TRUE(same_color(bar_color(f_after), t.control_hover));
        expect_clean_geometry(f_drag);
    }
}

TEST(VisSplitPane, VerticalOrientationBarsSpanWidth) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* sp = root.add_child<SplitPane>(SplitPane::Orientation::Vertical);
        sp->set_bounds(0, 0, 300, 400);
        sp->add_child<Panel>();
        sp->add_child<Panel>();
        render::Frame f = draw_root(root, t);
        const size_t bar = find_quad(f, [](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.w == 300.0f &&
                   q.h == 8.0f;
        });
        ASSERT_NE(bar, kNotFound) << "vertical handle bar missing";
        const float pane = (400.0f - 8.0f) / 2.0f;
        EXPECT_NEAR(quad_at(f, bar).y, pane, kEps);
        EXPECT_NEAR(sp->children()[1]->bounds().y,
                    sp->children()[0]->bounds().bottom() + 8.0f, kEps);
        expect_clean_geometry(f);
    }
}

// ===========================================================================
// DockPanel
// ===========================================================================

TEST(VisDockPanel, DockedStripsTakeFixedExtentsAndLastChildFills) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* dock = root.add_child<DockPanel>();
        dock->set_bounds(0, 0, 400, 300);
        auto* left = dock->add_child<Panel>();
        auto* top = dock->add_child<Panel>();
        auto* fill = dock->add_child<Panel>();
        dock->set_dock(left, DockPanel::Dock::Left);
        dock->set_dock_extent(left, 80.0f);
        dock->set_dock(top, DockPanel::Dock::Top);
        dock->set_dock_extent(top, 50.0f);
        render::Frame f = draw_root(root, tc.theme);

        EXPECT_TRUE(rect_eq(left->bounds(), RectF(0, 0, 80, 300)));
        EXPECT_TRUE(rect_eq(top->bounds(), RectF(80, 0, 320, 50)));
        EXPECT_TRUE(rect_eq(fill->bounds(), RectF(80, 50, 320, 250)));
        expect_clean_geometry(f);
    }
}

TEST(VisDockPanel, LayoutIsStableAndChildrenInside) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* dock = root.add_child<DockPanel>();
        dock->set_bounds(0, 0, 400, 300);
        auto* left = dock->add_child<Panel>();
        dock->add_child<Panel>();
        dock->set_dock(left, DockPanel::Dock::Left);
        dock->set_dock_extent(left, 100.0f);
        render::Frame f1 = draw_root(root, tc.theme);
        render::Frame f2 = draw_root(root, tc.theme);
        EXPECT_TRUE(frames_equal(f1, f2));
        for (const auto& c : dock->children()) {
            const RectF b = c->bounds();
            EXPECT_GE(b.x, 0.0f);
            EXPECT_GE(b.y, 0.0f);
            EXPECT_LE(b.right(), 400.0f);
            EXPECT_LE(b.bottom(), 300.0f);
        }
        expect_clean_geometry(f1);
    }
}

// ===========================================================================
// Cross-cutting: composite scene, overlay order, lazy rendering, timing
// ===========================================================================

namespace {

void build_composite_scene(WidgetRoot& root) {
    root.set_bounds(0, 0, 800, 600);

    auto* button = root.add_child<Button>("Btn", nullptr);
    button->set_bounds(10, 40, 100, 36);
    auto* check = root.add_child<Checkbox>("Chk", true, nullptr);
    check->set_bounds(120, 40, 120, 30);
    auto* slider = root.add_child<Slider>(0.4f, nullptr);
    slider->set_bounds(10, 80, 200, 30);
    auto* progress = root.add_child<ProgressBar>(0.7f);
    progress->set_bounds(10, 120, 200, 16);
    auto* panel = root.add_child<Panel>("pnl");
    panel->set_bounds(240, 80, 200, 120);
    panel->add_child<Label>("inside");
    auto* stack = root.add_child<Stack>();
    stack->set_bounds(460, 80, 150, 120);
    stack->set_child_extent(30.0f);
    stack->add_child<Label>("s1");
    stack->add_child<Label>("s2");
    stack->layout_children();
    auto* sep = root.add_child<Separator>();
    sep->set_bounds(10, 150, 400, 10);
    auto* text = root.add_child<TextBox>();
    text->set_bounds(10, 170, 200, 30);
    auto* radio0 = root.add_child<RadioButton>("r0", "g", true);
    radio0->set_bounds(240, 220, 150, 24);
    auto* radio1 = root.add_child<RadioButton>("r1", "g", false);
    radio1->set_bounds(240, 250, 150, 24);
    auto* toggle = root.add_child<ToggleSwitch>(true);
    toggle->set_bounds(420, 220, 100, 30);
    auto* combo = root.add_child<ComboBox>(std::vector<std::string>{"a", "b"});
    combo->set_bounds(10, 220, 160, 32);
    auto* tabs = root.add_child<Tabs>(std::vector<std::string>{"t1", "t2"});
    tabs->set_bounds(460, 220, 300, 200);
    tabs->add_child<Label>("page");
    auto* bar = root.add_child<MenuBar>();
    bar->set_bounds(0, 0, 800, MenuBar::kBarHeight);
    bar->add_menu("File", {{"New", nullptr}});
    auto* scroll = root.add_child<ScrollView>();
    scroll->set_bounds(10, 300, 200, 150);
    scroll->set_content_height(600.0f);
    scroll->add_child<Label>("scrolled");
    auto* list = root.add_child<ListView>();
    list->set_bounds(240, 300, 200, 150);
    list->set_items({"x", "y", "z"});
    auto* image = root.add_child<ImageView>();
    image->set_bounds(460, 440, 100, 80);
    auto* grid = root.add_child<GridLayout>(1, 2);
    grid->set_bounds(10, 470, 200, 60);
    grid->add_child<Label>("g1");
    grid->add_child<Label>("g2");
    auto* split = root.add_child<SplitPane>();
    split->set_bounds(240, 470, 200, 60);
    split->add_child<Panel>();
    split->add_child<Panel>();
    auto* dock = root.add_child<DockPanel>();
    dock->set_bounds(460, 540, 300, 60);
    auto* dleft = dock->add_child<Panel>();
    dock->add_child<Panel>();
    dock->set_dock(dleft, DockPanel::Dock::Left);
    dock->set_dock_extent(dleft, 60.0f);
    auto* lbl = root.add_child<Label>("bottom");
    lbl->set_bounds(10, 550, 200, 30);
}

} // namespace

TEST(VisFrame, CompositeSceneHasCleanGeometryInAllThemes) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        build_composite_scene(root);
        render::Frame f1 = draw_root(root, tc.theme);
        render::Frame f2 = draw_root(root, tc.theme);
        ASSERT_FALSE(f1.quads.empty());
        EXPECT_TRUE(frames_equal(f1, f2)); // idle: deterministic
        expect_clean_geometry(f1);
    }
}

TEST(VisFrame, OverlayDrawsAfterRegularTreeAndTooltipLast) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* button = root.add_child<Button>("Go", nullptr);
        button->set_bounds(0, 0, 100, 40);
        auto* combo = root.add_child<ComboBox>(
            std::vector<std::string>{"alpha", "beta"});
        combo->set_bounds(600, 400, 160, 36);
        combo->tooltip = "tip";
        combo->open(true);
        draw_root(root, t); // lay out the popup

        // Hover the combo header so the tooltip shows after the dwell.
        root.dispatch_mouse(mouse(MouseEventType::Move, 650, 410));
        for (int i = 0; i < 6; ++i) root.update(0.1f);
        ASSERT_NE(root.tooltip_widget(), nullptr);

        render::Frame f = draw_root(root, t);
        const size_t button_body = find_quad(f, [&](const render::Quad& q) {
            return q.grad == render::GradientDir::Vertical &&
                   same_color(q.color, t.button_grad_top);
        });
        const size_t popup_body = find_quad(f, [&](const render::Quad& q) {
            return q.grad == render::GradientDir::Vertical &&
                   same_color(q.color, t.panel);
        });
        const size_t bubble = find_quad(f, [&](const render::Quad& q) {
            return q.texture == render::TextureSlot::Solid && q.h == 26.0f &&
                   same_color(q.color, t.tooltip_bg);
        });
        ASSERT_NE(button_body, kNotFound);
        ASSERT_NE(popup_body, kNotFound);
        ASSERT_NE(bubble, kNotFound);
        // Order invariants: regular tree < overlay popup < tooltip bubble.
        EXPECT_LT(button_body, popup_body);
        EXPECT_LT(popup_body, bubble);
        // After the bubble only tooltip text remains.
        for (size_t i = bubble + 1; i < f.quads.size(); ++i) {
            EXPECT_EQ(f.quads[i].texture, render::TextureSlot::Atlas);
            EXPECT_TRUE(same_color(f.quads[i].color, t.tooltip_text));
        }
        expect_clean_geometry(f);
    }
}

TEST(VisFrame, LazyRenderingNoRebuildWithoutInvalidateOrAnimation) {
    for (const ThemeCase& tc : all_themes()) {
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        build_composite_scene(root);
        int invalidates = 0;
        root.invalidate = [&invalidates] { ++invalidates; };
        // Settle anything in flight first, then pure draws must be free.
        settle(root);
        ASSERT_FALSE(root.any_animating());
        render::Frame f1 = draw_root(root, tc.theme);
        for (int i = 0; i < 5; ++i) {
            render::Frame f = draw_root(root, tc.theme);
            EXPECT_TRUE(frames_equal(f1, f));
        }
        EXPECT_EQ(invalidates, 0); // no rebuild requested
    }
}

TEST(VisFrame, ButtonPressInjectDiffNonzeroUndoConvergesToZero) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        root.motion_scale = 0.0f; // instant transitions: exact convergence
        auto* b = root.add_child<Button>("OK", nullptr);
        b->set_bounds(0, 0, 100, 40);
        root.set_focus(b);
        render::Frame f0 = draw_root(root, t);

        root.dispatch_mouse(mouse(MouseEventType::Down, 50, 20));
        root.update(1.0f / 60.0f);
        render::Frame f1 = draw_root(root, t);
        EXPECT_GT(frame_diff(f0, f1), 0u);

        root.dispatch_mouse(mouse(MouseEventType::Up, 50, 20));
        root.update(1.0f / 60.0f);
        render::Frame f2 = draw_root(root, t);
        EXPECT_EQ(frame_diff(f0, f2), 0u);
    }
}

TEST(VisFrame, SliderDragInjectDiffNonzeroUndoConvergesToZero) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        root.motion_scale = 0.0f;
        auto* s = root.add_child<Slider>(0.0f, nullptr);
        s->set_bounds(0, 0, 200, 30);
        root.set_focus(s);
        render::Frame f0 = draw_root(root, t);

        root.dispatch_mouse(mouse(MouseEventType::Down, 100, 15));
        root.update(1.0f / 60.0f);
        render::Frame f1 = draw_root(root, t);
        EXPECT_GT(frame_diff(f0, f1), 0u);

        root.dispatch_mouse(mouse(MouseEventType::Up, 100, 15));
        s->set_value(0.0f);
        root.update(1.0f / 60.0f);
        render::Frame f2 = draw_root(root, t);
        EXPECT_EQ(frame_diff(f0, f2), 0u);
    }
}

TEST(VisFrame, TextBoxTypeInjectDiffNonzeroUndoConvergesToZero) {
    for (const ThemeCase& tc : all_themes()) {
        const Theme t = tc.theme;
        SCOPED_TRACE(tc.name);
        WidgetRoot root;
        auto* tb = root.add_child<TextBox>();
        tb->set_bounds(0, 0, 200, 30);
        root.set_focus(tb);
        render::Frame f0 = draw_root(root, t);

        root.dispatch_char('x');
        render::Frame f1 = draw_root(root, t);
        EXPECT_GT(frame_diff(f0, f1), 0u);

        root.dispatch_key(key(Key::Backspace));
        render::Frame f2 = draw_root(root, t);
        EXPECT_EQ(frame_diff(f0, f2), 0u);
    }
}