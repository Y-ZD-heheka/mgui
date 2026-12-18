#include "mgui/widgets/controls.hpp"
#include "mgui/render/render_context.hpp"

#include <gtest/gtest.h>

#include <cmath>

using namespace mgui;
using namespace mgui::widgets;
using namespace mgui::render;

// ---------------------------------------------------------------------------
// Tree & geometry
// ---------------------------------------------------------------------------

TEST(WidgetTreeTest, AddChildSetsParentAndNesting) {
    WidgetRoot root;
    auto* panel = root.add_child<Panel>("p");
    auto* button = panel->add_child<Button>("b", [] {});

    EXPECT_EQ(button->parent, panel);
    EXPECT_EQ(panel->parent, &root);
    EXPECT_EQ(root.children().size(), 1u);
    EXPECT_EQ(panel->children().size(), 1u);
}

TEST(WidgetTreeTest, AbsoluteBoundsAccumulatesParents) {
    WidgetRoot root;
    root.set_bounds(0, 0, 800, 600);
    auto* panel = root.add_child<Panel>();
    panel->set_bounds(10, 20, 400, 300);
    auto* button = panel->add_child<Button>();
    button->set_bounds(5, 6, 100, 40);

    RectF abs_b = button->absolute_bounds();
    EXPECT_FLOAT_EQ(abs_b.x, 15.0f);
    EXPECT_FLOAT_EQ(abs_b.y, 26.0f);
    EXPECT_FLOAT_EQ(abs_b.w, 100.0f);
}

TEST(WidgetTreeTest, HitTestRespectsVisibility) {
    WidgetRoot root;
    root.set_bounds(0, 0, 100, 100);
    auto* a = root.add_child<Label>("a");
    a->set_bounds(0, 0, 50, 50);
    auto* b = root.add_child<Label>("b");
    b->set_bounds(10, 10, 20, 20);

    EXPECT_TRUE(a->hit_test({25, 25}));
    EXPECT_TRUE(b->hit_test({15, 15}));
    EXPECT_FALSE(a->hit_test({75, 75}));

    b->visible = false;
    // find_at skips invisible widgets
    EXPECT_EQ(root.find_at({15, 15}), a);
}

// ---------------------------------------------------------------------------
// Event dispatch
// ---------------------------------------------------------------------------

TEST(WidgetDispatchTest, ButtonClickInsideFiresCallback) {
    WidgetRoot root;
    root.set_bounds(0, 0, 200, 200);
    int clicks = 0;
    auto* button = root.add_child<Button>("ok", [&clicks] { clicks++; });
    button->set_bounds(10, 10, 100, 40);

    MouseEvent down;
    down.type = MouseEventType::Down;
    down.button = MouseButton::Left;
    down.pos = {50, 30};
    EXPECT_TRUE(root.dispatch_mouse(down));

    MouseEvent up = down;
    up.type = MouseEventType::Up;
    EXPECT_TRUE(root.dispatch_mouse(up));

    EXPECT_EQ(clicks, 1);
}

TEST(WidgetDispatchTest, ButtonReleaseOutsideDoesNotFire) {
    WidgetRoot root;
    root.set_bounds(0, 0, 200, 200);
    int clicks = 0;
    auto* button = root.add_child<Button>("ok", [&clicks] { clicks++; });
    button->set_bounds(10, 10, 100, 40);

    MouseEvent down;
    down.type = MouseEventType::Down;
    down.button = MouseButton::Left;
    down.pos = {50, 30};
    root.dispatch_mouse(down);

    MouseEvent up;
    up.type = MouseEventType::Up;
    up.button = MouseButton::Left;
    up.pos = {180, 180}; // outside
    root.dispatch_mouse(up);

    EXPECT_EQ(clicks, 0);
}

TEST(WidgetDispatchTest, TopmostWidgetWinsHitTest) {
    WidgetRoot root;
    root.set_bounds(0, 0, 200, 200);
    int back_hits = 0, front_hits = 0;
    auto* back = root.add_child<Button>("back", [&back_hits] { back_hits++; });
    back->set_bounds(0, 0, 100, 100);
    auto* front = root.add_child<Button>("front", [&front_hits] { front_hits++; });
    front->set_bounds(50, 50, 100, 100); // overlaps, drawn later => on top

    MouseEvent down;
    down.type = MouseEventType::Down;
    down.pos = {75, 75};
    root.dispatch_mouse(down);
    MouseEvent up = down;
    up.type = MouseEventType::Up;
    root.dispatch_mouse(up);

    EXPECT_EQ(front_hits, 1);
    EXPECT_EQ(back_hits, 0);
}

TEST(WidgetDispatchTest, SliderDragUpdatesValue) {
    WidgetRoot root;
    root.set_bounds(0, 0, 200, 100);
    float last = -1;
    auto* slider = root.add_child<Slider>(0.0f, [&](float v) { last = v; });
    slider->set_bounds(0, 40, 200, 20);

    MouseEvent down;
    down.type = MouseEventType::Down;
    down.button = MouseButton::Left;
    down.pos = {50, 50};
    root.dispatch_mouse(down);
    EXPECT_NEAR(last, 0.25f, 0.001f);

    // Drag outside the slider bounds: capture keeps it updating.
    MouseEvent move;
    move.type = MouseEventType::Move;
    move.pos = {150, 50};
    root.dispatch_mouse(move);
    EXPECT_NEAR(last, 0.75f, 0.001f);

    MouseEvent up = move;
    up.type = MouseEventType::Up;
    root.dispatch_mouse(up);
    EXPECT_NEAR(slider->value(), 0.75f, 0.001f);
}

TEST(WidgetDispatchTest, SliderKeyboard) {
    WidgetRoot root;
    root.set_bounds(0, 0, 200, 100);
    auto* slider = root.add_child<Slider>(0.5f, nullptr);
    slider->set_bounds(0, 40, 200, 20);

    KeyEvent right;
    right.key = Key::Right;
    right.down = true;
    root.set_focus(slider);
    EXPECT_TRUE(root.dispatch_key(right));
    EXPECT_NEAR(slider->value(), 0.55f, 0.001f);

    KeyEvent home;
    home.key = Key::Home;
    home.down = true;
    root.dispatch_key(home);
    EXPECT_NEAR(slider->value(), 0.0f, 0.001f);
}

TEST(WidgetDispatchTest, CheckboxToggles) {
    WidgetRoot root;
    root.set_bounds(0, 0, 200, 100);
    bool last = false;
    int changes = 0;
    auto* cb = root.add_child<Checkbox>("label", false, [&](bool v) {
        last = v;
        changes++;
    });
    cb->set_bounds(10, 10, 120, 24);

    MouseEvent down;
    down.type = MouseEventType::Down;
    down.pos = {20, 20};
    root.dispatch_mouse(down);
    MouseEvent up = down;
    up.type = MouseEventType::Up;
    root.dispatch_mouse(up);

    EXPECT_TRUE(last);
    EXPECT_EQ(changes, 1);
    EXPECT_TRUE(cb->checked());
}

TEST(WidgetDispatchTest, HoverTracking) {
    WidgetRoot root;
    root.set_bounds(0, 0, 200, 100);
    auto* a = root.add_child<Button>("a", [] {});
    a->set_bounds(0, 0, 100, 100);
    auto* b = root.add_child<Button>("b", [] {});
    b->set_bounds(100, 0, 100, 100);

    MouseEvent move;
    move.type = MouseEventType::Move;
    move.pos = {150, 50};
    root.dispatch_mouse(move);
    EXPECT_FALSE(a->hovered);
    EXPECT_TRUE(b->hovered);

    move.pos = {50, 50};
    root.dispatch_mouse(move);
    EXPECT_TRUE(a->hovered);
    EXPECT_FALSE(b->hovered);
}

// ---------------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------------

TEST(StackLayoutTest, VerticalFixedExtent) {
    Stack stack(Stack::Direction::Vertical);
    stack.set_bounds(0, 0, 300, 200);
    stack.set_padding(10);
    stack.set_spacing(5);
    stack.set_child_extent(40);

    auto* c1 = stack.add_child<Label>("1");
    auto* c2 = stack.add_child<Label>("2");
    auto* c3 = stack.add_child<Label>("3");
    stack.layout_children();

    EXPECT_EQ(c1->bounds().x, 10.0f);
    EXPECT_EQ(c1->bounds().y, 10.0f);
    EXPECT_EQ(c1->bounds().w, 280.0f); // 300 - 2*10
    EXPECT_EQ(c1->bounds().h, 40.0f);

    EXPECT_EQ(c2->bounds().y, 55.0f); // 10 + 40 + 5
    EXPECT_EQ(c3->bounds().y, 100.0f);
}

TEST(StackLayoutTest, HorizontalAutoSplit) {
    Stack stack(Stack::Direction::Horizontal);
    stack.set_bounds(0, 0, 210, 50);
    stack.set_padding(0);
    stack.set_spacing(10);
    stack.set_auto_size(true);

    auto* a = stack.add_child<Label>("a");
    auto* b = stack.add_child<Label>("b");
    auto* c = stack.add_child<Label>("c");
    stack.layout_children();

    // 3 children, 2 gaps of 10 => each (210 - 20) / 3 = 63.33
    EXPECT_NEAR(a->bounds().w, 63.333f, 0.01f);
    EXPECT_NEAR(b->bounds().x, 73.333f, 0.01f);
    EXPECT_NEAR(c->bounds().x, 146.667f, 0.01f);
    EXPECT_EQ(a->bounds().h, 50.0f);
}

// ---------------------------------------------------------------------------
// Animation
// ---------------------------------------------------------------------------

TEST(TweenTest, ConvergesToTarget) {
    Tween t;
    t.target = 1.0f;
    for (int i = 0; i < 600; ++i) t.update(1.0f / 60.0f);
    EXPECT_TRUE(t.settled());
    EXPECT_FLOAT_EQ(t.value, 1.0f);
}

TEST(ButtonAnimationTest, PressStateAnimates) {
    WidgetRoot root;
    root.set_bounds(0, 0, 200, 200);
    auto* button = root.add_child<Button>("b", [] {});
    button->set_bounds(0, 0, 100, 40);

    MouseEvent down;
    down.type = MouseEventType::Down;
    down.pos = {50, 20};
    root.dispatch_mouse(down);
    EXPECT_TRUE(button->is_animating());

    // Run the animation to completion.
    for (int i = 0; i < 300; ++i) root.update(1.0f / 60.0f);
    EXPECT_FALSE(button->is_animating());
}

// ---------------------------------------------------------------------------
// Drawing (no GL needed: RenderContext builds a plain frame)
// ---------------------------------------------------------------------------

TEST(RenderContextTest, LabelEmitsTextQuads) {
    FontAtlas atlas;
    ASSERT_TRUE(atlas.bake(L"Segoe UI", 18));

    Frame frame;
    RenderContext rc(atlas);
    rc.begin_frame(frame, 400, 100);
    rc.solid_rect(0, 0, 400, 100, {10, 20, 30, 255});

    Label label("Hello", TextAlign::Left);
    label.set_bounds(10, 10, 200, 30);
    Theme theme;
    label.draw(rc, theme);
    rc.end_frame();

    // 1 background quad + 5 glyph quads for "Hello"
    EXPECT_EQ(frame.quads.size(), 6u);
    EXPECT_EQ(frame.quads[0].texture, TextureSlot::Solid);
    for (size_t i = 1; i < frame.quads.size(); ++i) {
        EXPECT_EQ(frame.quads[i].texture, TextureSlot::Atlas);
    }
}

TEST(RenderContextTest, ClipIntersection) {
    FontAtlas atlas;
    ASSERT_TRUE(atlas.bake(L"Segoe UI", 18));

    Frame frame;
    RenderContext rc(atlas);
    rc.begin_frame(frame, 400, 400);
    rc.push_clip(10, 10, 100, 100);
    rc.push_clip(50, 50, 200, 200);
    rc.solid_rect(0, 0, 400, 400, {255, 255, 255, 255});
    rc.end_frame();

    ASSERT_EQ(frame.quads.size(), 1u);
    // Intersection: [50,110] x [50,110] -> 60x60
    EXPECT_FLOAT_EQ(frame.quads[0].clip_x, 50.0f);
    EXPECT_FLOAT_EQ(frame.quads[0].clip_y, 50.0f);
    EXPECT_FLOAT_EQ(frame.quads[0].clip_w, 60.0f);
    EXPECT_FLOAT_EQ(frame.quads[0].clip_h, 60.0f);
}

TEST(DumpTreeTest, ContainsClassNames) {
    WidgetRoot root;
    root.set_id("root");
    auto* button = root.add_child<Button>("go", [] {});
    button->set_id("ok");
    button->set_bounds(1, 2, 3, 4);

    std::string dump = root.dump_tree();
    EXPECT_NE(dump.find("WidgetRoot"), std::string::npos);
    EXPECT_NE(dump.find("Button #ok"), std::string::npos);
    EXPECT_NE(dump.find("[1,2 3x4]"), std::string::npos);
}

// ---------------------------------------------------------------------------
// Theme state effects: focus ring, hover/press tweens, shadows, disabled
// ---------------------------------------------------------------------------

namespace {

// Baked once per process; glyph metrics are stable.
const FontAtlas& theme_atlas() {
    static FontAtlas a;
    static bool baked = false;
    if (!baked) {
        baked = a.bake(L"Segoe UI", 18);
    }
    return a;
}

bool color_eq(Color a, Color b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

// A focus-ring bar: focus_ring color with focus_ring_width thickness. The
// button body also uses the accent-family color, so thickness disambiguates.
bool is_ring_bar(const Quad& q, const Theme& t) {
    return color_eq(q.color, t.focus_ring) &&
           (std::abs(q.w - t.focus_ring_width) < 0.01f ||
            std::abs(q.h - t.focus_ring_width) < 0.01f);
}

Frame draw_tree_frame(WidgetRoot& root, float w, float h, const Theme& t) {
    Frame frame;
    RenderContext rc(theme_atlas());
    root.set_bounds(0, 0, w, h);
    rc.begin_frame(frame, w, h);
    root.draw_tree(rc, t, false);
    rc.end_frame();
    return frame;
}

} // namespace

TEST(FocusRingTest, DrawsRingAfterChildrenOnlyWhenFocused) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 200);
    auto* btn = root.add_child<Button>("b", [] {});
    btn->set_bounds(50, 50, 100, 40);
    auto* lbl = btn->add_child<Label>("x");
    lbl->set_bounds(10, 10, 20, 20); // button-local

    const Theme theme;

    // Unfocused: no ring bars anywhere.
    Frame f0 = draw_tree_frame(root, 400, 200, theme);
    for (const auto& q : f0.quads) {
        EXPECT_FALSE(is_ring_bar(q, theme)) << "unexpected focus ring";
    }

    root.set_focus(btn);
    Frame f1 = draw_tree_frame(root, 400, 200, theme);

    int ring_count = 0;
    size_t first_ring = static_cast<size_t>(-1);
    size_t last_glyph = 0;
    float min_x = 1e9f, min_y = 1e9f, max_r = -1e9f, max_b = -1e9f;
    for (size_t i = 0; i < f1.quads.size(); ++i) {
        const auto& q = f1.quads[i];
        if (q.texture == TextureSlot::Atlas) last_glyph = i;
        if (is_ring_bar(q, theme)) {
            ++ring_count;
            first_ring = std::min(first_ring, i);
            min_x = std::min(min_x, q.x);
            min_y = std::min(min_y, q.y);
            max_r = std::max(max_r, q.x + q.w);
            max_b = std::max(max_b, q.y + q.h);
        }
    }
    ASSERT_EQ(ring_count, 4);
    // E3 order fix: the ring is emitted after the child's glyphs.
    ASSERT_LT(last_glyph, first_ring);
    // Ring surrounds the bounds expanded by focus_ring_width on each side.
    EXPECT_FLOAT_EQ(min_x, 48.0f);
    EXPECT_FLOAT_EQ(min_y, 48.0f);
    EXPECT_FLOAT_EQ(max_r, 152.0f);
    EXPECT_FLOAT_EQ(max_b, 92.0f);
}

TEST(ButtonAnimationTest, HoverTweenAnimatesAndKeepsRootTicking) {
    WidgetRoot root;
    root.set_bounds(0, 0, 200, 200);
    auto* button = root.add_child<Button>("b", [] {});
    button->set_bounds(0, 0, 100, 40);

    MouseEvent move;
    move.type = MouseEventType::Move;
    move.pos = {50, 20};
    root.dispatch_mouse(move);
    root.update(1.0f / 60.0f);

    // Regression: is_animating() used to watch activation_ only, so a
    // still-settling hover_t_ stopped lazy rendering mid-fade.
    EXPECT_TRUE(button->is_animating());
    EXPECT_TRUE(root.any_animating());

    // The drawn body color eases monotonically toward the hover target.
    const Theme theme;
    float prev_r = -1.0f;
    float last_r = 0.0f;
    for (int i = 0; i < 10; ++i) {
        Frame frame = draw_tree_frame(root, 200, 200, theme);
        ASSERT_FALSE(frame.quads.empty());
        const float r = static_cast<float>(frame.quads[0].color.r);
        EXPECT_GE(r, prev_r); // monotonic approach
        prev_r = r;
        last_r = r;
        root.update(1.0f / 60.0f);
    }
    const float idle_r = static_cast<float>(theme.button_grad_top.r);
    const float hover_r = static_cast<float>(
        lerp_color(theme.button_grad_top, theme.accent_hover, 0.7f).r);
    EXPECT_GT(last_r, idle_r);
    EXPECT_LE(last_r, hover_r + 0.01f);

    // Converges and stops animating.
    for (int i = 0; i < 300; ++i) root.update(1.0f / 60.0f);
    EXPECT_FALSE(button->is_animating());
    EXPECT_FALSE(root.any_animating());
}

TEST(ButtonAnimationTest, PressApproachesAccentPressedAndReleases) {
    WidgetRoot root;
    root.set_bounds(0, 0, 200, 200);
    auto* button = root.add_child<Button>("b", [] {});
    button->set_bounds(0, 0, 100, 40);
    const Theme theme;

    auto draw_bg = [&]() -> Color {
        Frame frame = draw_tree_frame(root, 200, 200, theme);
        return frame.quads.empty() ? Color{} : frame.quads[0].color;
    };

    // No Move was dispatched, so hover stays 0 and the idle body is the
    // gradient top color.
    const Color idle = theme.button_grad_top;

    MouseEvent down;
    down.type = MouseEventType::Down;
    down.button = MouseButton::Left;
    down.pos = {50, 20};
    root.dispatch_mouse(down);
    root.update(1.0f / 60.0f);
    // Press-in (speed 30) already moves a visible amount in one frame.
    EXPECT_LT(draw_bg().r, idle.r);

    for (int i = 0; i < 300; ++i) root.update(1.0f / 60.0f);
    EXPECT_TRUE(color_eq(draw_bg(), theme.accent_pressed));

    MouseEvent up = down;
    up.type = MouseEventType::Up;
    root.dispatch_mouse(up);
    for (int i = 0; i < 300; ++i) root.update(1.0f / 60.0f);
    EXPECT_TRUE(color_eq(draw_bg(), idle));
}

TEST(ButtonAnimationTest, TriggerSnapsToPressedFirstFrame) {
    Button button("go", [] {});
    button.set_bounds(0, 0, 100, 40);
    button.trigger();

    // Before any update, activation_.value == 1: the body is fully pressed.
    Frame frame;
    RenderContext rc(theme_atlas());
    rc.begin_frame(frame, 200, 100);
    button.draw(rc, Theme{});
    rc.end_frame();
    ASSERT_FALSE(frame.quads.empty());
    EXPECT_TRUE(color_eq(frame.quads[0].color, Theme{}.accent_pressed));
}

TEST(PanelShadowTest, StackedShadowQuadsBeforeBody) {
    Panel panel("t");
    panel.set_bounds(20, 20, 100, 60);
    const Theme theme;

    Frame frame;
    RenderContext rc(theme_atlas());
    rc.begin_frame(frame, 300, 200);
    panel.draw(rc, theme);
    rc.end_frame();

    ASSERT_GE(frame.quads.size(),
              static_cast<size_t>(theme.shadow_layers) + 2u);
    // E6: the first shadow_layers quads expand outward with per-layer alpha.
    for (int i = 0; i < theme.shadow_layers; ++i) {
        const auto& q = frame.quads[i];
        const float spread = static_cast<float>(i + 1) * theme.shadow_spread;
        EXPECT_EQ(q.texture, TextureSlot::Solid);
        EXPECT_EQ(q.color.r, theme.shadow.r);
        EXPECT_EQ(q.color.g, theme.shadow.g);
        EXPECT_EQ(q.color.b, theme.shadow.b);
        EXPECT_EQ(q.color.a, theme.shadow_alpha[i]);
        EXPECT_FLOAT_EQ(q.x, 20.0f - spread);
        EXPECT_FLOAT_EQ(q.y, 20.0f - spread + theme.shadow_offset_y);
        EXPECT_FLOAT_EQ(q.w, 100.0f + 2 * spread);
        EXPECT_FLOAT_EQ(q.h, 60.0f + 2 * spread);
        EXPECT_FLOAT_EQ(q.radius, theme.radius + spread);
    }
    // Border rim, then the body: a vertical gradient starting at panel.
    const auto& rim = frame.quads[theme.shadow_layers];
    EXPECT_TRUE(color_eq(rim.color, theme.panel_border));
    const auto& body = frame.quads[theme.shadow_layers + 1];
    EXPECT_TRUE(color_eq(body.color, theme.panel));
    EXPECT_EQ(body.grad, GradientDir::Vertical);
    EXPECT_FLOAT_EQ(body.x, 20.0f);
    EXPECT_FLOAT_EQ(body.y, 20.0f);
}

TEST(DisabledStyleTest, CheckboxLabelUsesTextDim) {
    const Theme theme;
    auto glyph_colors = [&](bool enabled) {
        Checkbox cb("off", false, nullptr);
        cb.set_bounds(0, 0, 120, 24);
        cb.enabled = enabled;
        Frame frame;
        RenderContext rc(theme_atlas());
        rc.begin_frame(frame, 200, 100);
        cb.draw(rc, theme);
        rc.end_frame();
        std::vector<Color> glyphs;
        for (const auto& q : frame.quads) {
            if (q.texture == TextureSlot::Atlas) glyphs.push_back(q.color);
        }
        return glyphs;
    };

    const auto on = glyph_colors(true);
    const auto off = glyph_colors(false);
    ASSERT_EQ(on.size(), 3u); // "off" = 3 glyph quads
    ASSERT_EQ(off.size(), 3u);
    for (size_t i = 0; i < on.size(); ++i) {
        EXPECT_TRUE(color_eq(on[i], theme.text));
        EXPECT_TRUE(color_eq(off[i], theme.text_dim));
    }
}

// ---------------------------------------------------------------------------
// Stack auto-relayout: draw lays children out without a manual call, picks
// up resize / add_child / visibility flips, hidden children take no space.
// ---------------------------------------------------------------------------

TEST(StackAutoRelayoutTest, StackRelayoutsOnResizeAndAddChild) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* stack = root.add_child<Stack>();
    stack->set_bounds(10, 10, 300, 200);
    stack->set_padding(10);
    stack->set_spacing(5);
    stack->set_child_extent(40);
    auto* a = stack->add_child<Label>("a");
    auto* b = stack->add_child<Label>("b");

    // First draw lays the children out -- no manual layout_children() call.
    draw_tree_frame(root, 400, 400, Theme{});
    EXPECT_FLOAT_EQ(a->bounds().x, 10.0f);
    EXPECT_FLOAT_EQ(a->bounds().y, 10.0f);
    EXPECT_FLOAT_EQ(a->bounds().w, 280.0f); // 300 - 2*10
    EXPECT_FLOAT_EQ(a->bounds().h, 40.0f);
    EXPECT_FLOAT_EQ(b->bounds().y, 55.0f); // 10 + 40 + 5

    // Resize plus a runtime add_child: the next draw picks both up.
    stack->set_bounds(10, 10, 300, 300);
    auto* c = stack->add_child<Label>("c");
    draw_tree_frame(root, 400, 400, Theme{});
    EXPECT_FLOAT_EQ(c->bounds().y, 100.0f); // 10 + 2*(40 + 5)
    EXPECT_FLOAT_EQ(c->bounds().w, 280.0f);

    // A hidden child takes no space: the later children close the gap.
    a->visible = false;
    draw_tree_frame(root, 400, 400, Theme{});
    EXPECT_FLOAT_EQ(b->bounds().y, 10.0f);
    EXPECT_FLOAT_EQ(c->bounds().y, 55.0f);

    // Showing it again restores the layout on the next draw.
    a->visible = true;
    draw_tree_frame(root, 400, 400, Theme{});
    EXPECT_FLOAT_EQ(a->bounds().y, 10.0f);
    EXPECT_FLOAT_EQ(b->bounds().y, 55.0f);
    EXPECT_FLOAT_EQ(c->bounds().y, 100.0f);

    // auto_size splits among the VISIBLE children only: a hidden child must
    // neither shrink the extent nor add a phantom spacing slot.
    WidgetRoot root2;
    root2.set_bounds(0, 0, 200, 200);
    auto* s2 = root2.add_child<Stack>();
    s2->set_bounds(0, 0, 200, 200);
    s2->set_padding(10);
    s2->set_spacing(5);
    s2->set_auto_size(true);
    auto* x = s2->add_child<Label>("x");
    auto* y = s2->add_child<Label>("y");
    auto* z = s2->add_child<Label>("z");
    y->visible = false;
    draw_tree_frame(root2, 200, 200, Theme{});
    // 2 visible children: extent = (200 - 20 - 5) / 2 = 87.5
    EXPECT_NEAR(x->bounds().y, 10.0f, 0.01f);
    EXPECT_NEAR(x->bounds().h, 87.5f, 0.01f);
    EXPECT_NEAR(z->bounds().y, 102.5f, 0.01f); // 10 + 87.5 + 5
    EXPECT_NEAR(z->bounds().h, 87.5f, 0.01f);
}

// ---------------------------------------------------------------------------
// CJK / non-ASCII measurement: text_width() must equal the pen advance
// text() applies (the old per-byte billing charged a 3-byte codepoint
// three times). The atlas now covers common CJK + kana, so covered CJK
// codepoints bill their real glyph advance and draw glyph quads; only
// codepoints outside the coverage set bill half the pixel size.
// ---------------------------------------------------------------------------

TEST(CJKTextTest, CJKTextWidthMatchesPenAdvance) {
    const FontAtlas& a = theme_atlas();
    ASSERT_TRUE(a.valid());

    Frame frame;
    RenderContext rc(a);
    rc.begin_frame(frame, 400, 100);
    // 'A' + U+4E2D (CJK, 3 UTF-8 bytes, inside the atlas coverage) + 'A'.
    const std::string s = "A中A";
    const float base_x = 10.0f;
    rc.text(s, base_x, 50.0f, {255, 255, 255, 255});
    rc.end_frame();

    // Pen model: codepoints inside the atlas coverage (FontAtlas::covers --
    // ASCII, kana, common CJK) bill their glyph advance, anything else half
    // the pixel size.
    const float half = 0.5f * a.pixel_size();
    const float adv_a = a.glyph('A').advance;
    const float adv_zhong = a.glyph(0x4E2D).advance; // 中
    ASSERT_TRUE(a.covers(0x4E2D));
    EXPECT_FLOAT_EQ(rc.text_width(s), adv_a + adv_zhong + adv_a);
    EXPECT_FLOAT_EQ(rc.text_width("A"), adv_a);
    EXPECT_FLOAT_EQ(rc.text_width("中"), adv_zhong);
    // 你好世界 all in the common subset.
    ASSERT_TRUE(a.covers(0x4F60) && a.covers(0x597D) && a.covers(0x4E16) &&
                a.covers(0x754C));
    EXPECT_FLOAT_EQ(rc.text_width("你好世界"),
                    a.glyph(0x4F60).advance + a.glyph(0x597D).advance +
                        a.glyph(0x4E16).advance + a.glyph(0x754C).advance);
    // Uncovered codepoints (U+2603 snowman) still bill half a pixel size.
    EXPECT_FLOAT_EQ(rc.text_width("\xE2\x98\x83"), half);
    // ASCII regression: per-character billing == the old per-byte one.
    EXPECT_FLOAT_EQ(rc.text_width("Hello"),
                    a.glyph('H').advance + a.glyph('e').advance +
                        a.glyph('l').advance + a.glyph('l').advance +
                        a.glyph('o').advance);

    // Measured width == drawn width: the emitted glyph quads show where the
    // pen actually landed. "A中A" now emits three glyph quads (the CJK
    // codepoint is covered and draws); each sits at the measured prefix
    // width of the text before it.
    std::vector<const Quad*> glyphs;
    for (const auto& q : frame.quads) {
        if (q.texture == TextureSlot::Atlas) glyphs.push_back(&q);
    }
    ASSERT_EQ(glyphs.size(), 3u);
    EXPECT_FLOAT_EQ(glyphs[0]->x, base_x);
    EXPECT_FLOAT_EQ(glyphs[1]->x, base_x + adv_a);
    EXPECT_FLOAT_EQ(glyphs[2]->x, base_x + adv_a + adv_zhong);
    EXPECT_FLOAT_EQ(rc.text_width("A中"), glyphs[2]->x - base_x);
    // The full pen advance (last glyph start + its advance) == text_width.
    EXPECT_FLOAT_EQ(rc.text_width(s), (glyphs[2]->x - base_x) + adv_a);

    // Label's atlas-based measurement uses the same per-codepoint model.
    Label lbl("A中A");
    EXPECT_FLOAT_EQ(lbl.text_width_for(a), rc.text_width(s));
}