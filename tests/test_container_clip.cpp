// Six-container draw clipping: Stack, GridLayout, FlowLayout, FormLayout,
// AnchorLayout and DockPanel must push_clip their own bounds before drawing
// children (same contract Panel/SplitPane/ScrollView already had), so
// overflowing children -- more slots than fit, fixed extents in a short or
// narrow container -- never paint over sibling UI. Clipping is metadata on
// each Quad (clip_x/clip_y/clip_w/clip_h; clip_w < 0 = empty clip region),
// so the checks are quad-stream assertions on the visible region of every
// emitted quad (same pattern as test_vis.cpp / test_visual_dynamic.cpp:
// draw through RenderContext into a Frame, no GL).

#include "mgui/widgets/controls.hpp"
#include "mgui/widgets/layouts.hpp"
#include "mgui/render/render_context.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <optional>
#include <string>

using namespace mgui;
using namespace mgui::widgets;

namespace {

constexpr float kEps = 0.01f;

// Baked once per process; glyph metrics are stable (same as test_vis).
const render::FontAtlas& atlas() {
    static render::FontAtlas a;
    static bool baked = false;
    if (!baked) baked = a.bake(L"Segoe UI", 18);
    return a;
}

render::Frame draw_frame(WidgetRoot& root, float w, float h) {
    render::Frame frame;
    render::RenderContext rc(atlas());
    root.set_bounds(0, 0, w, h);
    rc.begin_frame(frame, w, h);
    root.draw_tree(rc, Theme{}, false);
    rc.end_frame();
    return frame;
}

// Axis-aligned pixel box.
struct Box {
    float l, t, r, b;
};

// The region of a quad that actually reaches the screen after the active
// clip stack is applied: nullopt when nothing of the quad survives (empty
// clip region, clip_w < 0, or the quad misses the clip rect entirely), the
// quad-rect/clip-rect intersection otherwise. clip_w == 0 means the quad
// was emitted with no clipping at all.
std::optional<Box> visible_box(const render::Quad& q) {
    if (q.clip_w < 0.0f) return std::nullopt;
    Box b{q.x, q.y, q.x + q.w, q.y + q.h};
    if (q.clip_w > 0.0f) {
        b.l = std::max(b.l, q.clip_x);
        b.t = std::max(b.t, q.clip_y);
        b.r = std::min(b.r, q.clip_x + q.clip_w);
        b.b = std::min(b.b, q.clip_y + q.clip_h);
    }
    if (b.r - b.l <= 0.0f || b.b - b.t <= 0.0f) return std::nullopt;
    return b;
}

// Fails when any quad's visible region extends outside `bounds`.
void expect_nothing_outside(const render::Frame& f, const Box& bounds,
                            const std::string& what) {
    size_t violations = 0;
    for (const auto& q : f.quads) {
        const std::optional<Box> v = visible_box(q);
        if (!v) continue; // nothing of this quad reaches the screen
        if (v->l < bounds.l - kEps || v->t < bounds.t - kEps ||
            v->r > bounds.r + kEps || v->b > bounds.b + kEps) {
            ++violations;
        }
    }
    EXPECT_EQ(violations, 0u)
        << what << ": " << violations << " quads visible outside bounds";
}

// Quads with a non-empty visible region (i.e. pixels that reach the screen).
size_t count_visible(const render::Frame& f) {
    size_t n = 0;
    for (const auto& q : f.quads) {
        if (visible_box(q)) ++n;
    }
    return n;
}

// True when the quad's visible region equals its full rect (nothing of it
// was clipped away).
bool fully_visible(const render::Quad& q) {
    const std::optional<Box> v = visible_box(q);
    return v && std::fabs(v->l - q.x) <= kEps &&
           std::fabs(v->t - q.y) <= kEps &&
           std::fabs(v->r - (q.x + q.w)) <= kEps &&
           std::fabs(v->b - (q.y + q.h)) <= kEps;
}

size_t atlas_quad_count(const render::Frame& f) {
    size_t n = 0;
    for (const auto& q : f.quads) {
        if (q.texture == render::TextureSlot::Atlas) ++n;
    }
    return n;
}

// Every label emits exactly one Atlas quad per character, so the frame's
// atlas-quad count is the sum of the labels' text lengths -- as long as the
// text is not ellipsized (Label::draw ellipsizes to the child's own width;
// every text below is narrower than its child, with ~9px glyph advances at
// the baked 18px atlas size).
constexpr const char* kA = "aaaa";        // 4 glyphs,  ~36px
constexpr const char* kMid = "aaaaaaaaaaaaaaa";  // 15 glyphs, ~135px
constexpr const char* kWide = "aaaaaaaaaaa";     // 11 glyphs,  ~99px
constexpr const char* kLong =
    "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"; // 30 glyphs, ~270px

} // namespace

// ---------------------------------------------------------------------------
// (1) Stack: probe P4 replica -- 6 children of 36px + 8px spacing in a
// 100px-tall container. Before the fix quads were emitted at y >= 100 and
// painted over whatever sat below.
// ---------------------------------------------------------------------------

TEST(ContainerClip, StackOverflowClippedVertical) {
    WidgetRoot root;
    Stack* stack = root.add_child<Stack>(); // Vertical, extent 36, spacing 8
    stack->set_bounds(0, 0, 200, 100);
    for (int i = 0; i < 6; ++i) stack->add_child<Label>(kA);

    const render::Frame f = draw_frame(root, 200, 400);

    // Children land at y = 0, 44, 88, 132, 176, 220 (h = 36): children 3-5
    // are entirely below the container, child 2 straddles y = 100. Nothing
    // may be visible outside the container bounds.
    expect_nothing_outside(f, {0, 0, 200, 100}, "Stack overflow");

    // Clipping must not drop draw commands: all 6 labels still emit their
    // glyph quads (the renderer skips the clipped ones).
    EXPECT_EQ(atlas_quad_count(f), 24u);

    // Visible glyphs: children 0 and 1 fully (8 quads) plus child 2's
    // partially visible row (4 quads). Children 3-5 contribute nothing.
    EXPECT_EQ(count_visible(f), 12u);
}

TEST(ContainerClip, StackFitsDrawsAllChildren) {
    WidgetRoot root;
    Stack* stack = root.add_child<Stack>();
    stack->set_bounds(0, 0, 200, 300); // 6*36 + 5*8 = 256 fits
    for (int i = 0; i < 6; ++i) stack->add_child<Label>(kA);

    const render::Frame f = draw_frame(root, 200, 400);

    EXPECT_EQ(atlas_quad_count(f), 24u);
    for (const auto& q : f.quads) {
        EXPECT_TRUE(fully_visible(q))
            << "quad at (" << q.x << "," << q.y << ") clipped while fitting";
    }
}

// ---------------------------------------------------------------------------
// (2) GridLayout: 3 children in a 1x2 grid on a 50px-tall container. The
// third child overflows the full grid to a legacy position below bounds.
// ---------------------------------------------------------------------------

TEST(ContainerClip, GridOverflowClipped) {
    WidgetRoot root;
    GridLayout* grid = root.add_child<GridLayout>(1, 2);
    grid->set_bounds(0, 0, 200, 50);
    for (int i = 0; i < 3; ++i) grid->add_child<Label>(kA);

    const render::Frame f = draw_frame(root, 200, 400);

    // Children 0/1 fill the single row (y 8..42); child 2 falls back to the
    // legacy overflow row at y = 50..84, entirely below the container.
    expect_nothing_outside(f, {0, 0, 200, 50}, "GridLayout overflow");
    EXPECT_EQ(atlas_quad_count(f), 12u); // all three labels still emitted
    EXPECT_EQ(count_visible(f), 8u);     // only the two in-grid children
}

TEST(ContainerClip, GridFitsDrawsAllChildren) {
    WidgetRoot root;
    GridLayout* grid = root.add_child<GridLayout>(1, 2);
    grid->set_bounds(0, 0, 200, 50);
    grid->add_child<Label>(kA);
    grid->add_child<Label>("bbbb");

    const render::Frame f = draw_frame(root, 200, 400);

    EXPECT_EQ(atlas_quad_count(f), 8u);
    for (const auto& q : f.quads) {
        EXPECT_TRUE(fully_visible(q));
    }
}

// ---------------------------------------------------------------------------
// (3) FlowLayout: a child whose glyphs run past the right edge of a 100px
// container clips horizontally.
// ---------------------------------------------------------------------------

TEST(ContainerClip, FlowOverflowClippedHorizontal) {
    WidgetRoot root;
    FlowLayout* flow = root.add_child<FlowLayout>();
    flow->set_bounds(0, 0, 100, 200);
    Label* wide = flow->add_child<Label>(kWide);
    wide->set_bounds(0, 0, 150, 32); // preferred width 150 > container 100
    Label* second = flow->add_child<Label>(kA);
    second->set_bounds(0, 0, 50, 32);

    const render::Frame f = draw_frame(root, 200, 400);

    // Child 0 sits at x = 8 with w = 150; its glyphs run to x ~ 107, past
    // the container edge, and only x < 100 may reach the screen. Child 1
    // wraps to the next row.
    expect_nothing_outside(f, {0, 0, 100, 200}, "FlowLayout overflow");
    EXPECT_EQ(atlas_quad_count(f), 15u); // 11 + 4 glyphs, all still emitted

    // Some glyphs of the wide child must cross x = 100 geometrically yet
    // contribute nothing beyond it.
    bool crosses = false;
    for (const auto& q : f.quads) {
        if (q.x + q.w > 100.0f + kEps) crosses = true;
    }
    EXPECT_TRUE(crosses);
}

TEST(ContainerClip, FlowFitsDrawsAllChildren) {
    WidgetRoot root;
    FlowLayout* flow = root.add_child<FlowLayout>();
    flow->set_bounds(0, 0, 300, 100);
    Label* a = flow->add_child<Label>(kA);
    a->set_bounds(0, 0, 80, 32);
    Label* b = flow->add_child<Label>("bbbb");
    b->set_bounds(0, 0, 80, 32);

    const render::Frame f = draw_frame(root, 300, 400);

    EXPECT_EQ(atlas_quad_count(f), 8u);
    for (const auto& q : f.quads) {
        EXPECT_TRUE(fully_visible(q));
    }
}

// ---------------------------------------------------------------------------
// FormLayout: rows past the bottom of a short container clip.
// ---------------------------------------------------------------------------

TEST(ContainerClip, FormOverflowClipped) {
    WidgetRoot root;
    FormLayout* form = root.add_child<FormLayout>();
    form->set_bounds(0, 0, 200, 40);
    form->set_label_width(40);
    // row_h = 32, spacing = 10: rows land at y = 8 and y = 50; the second
    // row starts below the container bottom and must be clipped away.
    form->add_row(std::make_unique<Label>(kA),
                  std::make_unique<Label>("bbbb"));
    form->add_row(std::make_unique<Label>("cccc"),
                  std::make_unique<Label>("dddd"));

    const render::Frame f = draw_frame(root, 200, 400);

    expect_nothing_outside(f, {0, 0, 200, 40}, "FormLayout overflow");
    EXPECT_EQ(atlas_quad_count(f), 16u); // all four labels still emitted
    EXPECT_EQ(count_visible(f), 8u);     // only the first row's 8 glyphs
}

TEST(ContainerClip, FormFitsDrawsAllChildren) {
    WidgetRoot root;
    FormLayout* form = root.add_child<FormLayout>();
    form->set_bounds(0, 0, 200, 100);
    form->set_label_width(40);
    form->add_row(std::make_unique<Label>(kA),
                  std::make_unique<Label>("bbbb"));
    form->add_row(std::make_unique<Label>("cccc"),
                  std::make_unique<Label>("dddd"));

    const render::Frame f = draw_frame(root, 200, 400);

    EXPECT_EQ(atlas_quad_count(f), 16u);
    for (const auto& q : f.quads) {
        EXPECT_TRUE(fully_visible(q));
    }
}

// ---------------------------------------------------------------------------
// AnchorLayout: a fixed-size child larger than the container clips both axes.
// ---------------------------------------------------------------------------

TEST(ContainerClip, AnchorOverflowClipped) {
    WidgetRoot root;
    AnchorLayout* anchors = root.add_child<AnchorLayout>();
    anchors->set_bounds(0, 0, 100, 50);
    Label* big = anchors->add_child<Label>(kMid);
    big->set_bounds(0, 0, 200, 100); // larger than the container in both axes
    anchors->set_anchor(big, AnchorSpec{}); // top-left, no stretch

    const render::Frame f = draw_frame(root, 200, 400);

    expect_nothing_outside(f, {0, 0, 100, 50}, "AnchorLayout overflow");
    EXPECT_EQ(atlas_quad_count(f), 15u); // all glyphs still emitted
    // The 15th glyph (x ~ 126..135) crosses the right edge and must not be
    // visible; only the x < 100 window may reach the screen.
    EXPECT_LT(count_visible(f), 15u);
}

TEST(ContainerClip, AnchorFitsDrawsAllChildren) {
    WidgetRoot root;
    AnchorLayout* anchors = root.add_child<AnchorLayout>();
    anchors->set_bounds(0, 0, 200, 100);
    Label* small = anchors->add_child<Label>(kA);
    small->set_bounds(0, 0, 50, 20);
    AnchorSpec spec;
    spec.margin = 10.0f; // keep the child (and its glyph overhang) inside
    anchors->set_anchor(small, spec);

    const render::Frame f = draw_frame(root, 200, 400);

    EXPECT_EQ(atlas_quad_count(f), 4u);
    for (const auto& q : f.quads) {
        EXPECT_TRUE(fully_visible(q))
            << "quad x=" << q.x << " y=" << q.y << " w=" << q.w << " h=" << q.h
            << " clip=(" << q.clip_x << "," << q.clip_y << "," << q.clip_w
            << "," << q.clip_h << ")";
    }
}

// ---------------------------------------------------------------------------
// DockPanel: a docked strip whose fixed extent exceeds the container clips.
// ---------------------------------------------------------------------------

TEST(ContainerClip, DockOverflowClipped) {
    WidgetRoot root;
    DockPanel* dock = root.add_child<DockPanel>();
    dock->set_bounds(0, 0, 100, 50);
    Label* strip = dock->add_child<Label>(kLong);
    dock->set_dock(strip, DockPanel::Dock::Left);
    dock->set_dock_extent(strip, 400); // strip wider than the container
    dock->add_child<Label>("bbbb");    // fill child (gets the leftover, 0 wide)

    const render::Frame f = draw_frame(root, 200, 400);

    // The strip spans x = 0..400 and its glyphs run past x = 100; only
    // x < 100 may reach the screen.
    expect_nothing_outside(f, {0, 0, 100, 50}, "DockPanel overflow");
    EXPECT_EQ(atlas_quad_count(f), 30u); // strip glyphs still emitted
    bool crosses = false;
    for (const auto& q : f.quads) {
        if (q.x + q.w > 100.0f + kEps) crosses = true;
    }
    EXPECT_TRUE(crosses);
}

TEST(ContainerClip, DockFitsDrawsAllChildren) {
    WidgetRoot root;
    DockPanel* dock = root.add_child<DockPanel>();
    dock->set_bounds(0, 0, 200, 100);
    Label* strip = dock->add_child<Label>(kA);
    dock->set_dock(strip, DockPanel::Dock::Left);
    dock->set_dock_extent(strip, 50);
    dock->add_child<Label>("bbbb"); // fill: x = 50..200

    const render::Frame f = draw_frame(root, 200, 400);

    EXPECT_EQ(atlas_quad_count(f), 8u);
    for (const auto& q : f.quads) {
        EXPECT_TRUE(fully_visible(q));
    }
}