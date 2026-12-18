// Widget tree structural changes: remove_child / insert_child / z-order
// (raise/lower) and the container-cache consistency they require
// (GridLayout placements_, FlowLayout child_ws_, SplitPane
// sizes_/min_extents_/stretches_/collapsible_, DockPanel docks_/extents_,
// AnchorLayout anchors_, FormLayout rows_).
//
// Acceptance coverage:
//  (1) remove_child on a Stack: size shrinks, remaining children repack
//      with no hole, the removed widget is detached and unhittable;
//  (2) SplitPane/GridLayout: caches shift (not tail-truncate) so entries
//      stay aligned with the remaining children -- no out-of-bounds, no
//      misalignment;
//  (3) insert_child(0) takes effect in traversal/draw order;
//  (4) raise/lower reorder hit tests and draw order by z.

#include "mgui/widgets/controls.hpp"
#include "mgui/widgets/layouts.hpp"
#include "mgui/widgets/widget.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

using namespace mgui;
using namespace mgui::widgets;

namespace {

const render::FontAtlas& atlas() {
    static render::FontAtlas a;
    static bool baked = false;
    if (!baked) baked = a.bake(L"Segoe UI", 18);
    return a;
}

render::Color col(uint8_t r, uint8_t g, uint8_t b) {
    return render::Color{r, g, b, 255};
}

bool color_eq(const render::Color& a, const render::Color& b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

// Spy widget: draws exactly one solid quad in its unique color, so the
// frame's quad order reveals the children's draw (z) order.
class Spy : public Widget {
public:
    explicit Spy(render::Color c) : color_(c) {}
    void draw(render::RenderContext& rc, const Theme& theme) override {
        (void)theme;
        const RectF r = absolute_bounds();
        rc.solid_rect(r.x, r.y, r.w, r.h, color_, 0.0f);
    }
    std::string class_name() const override { return "Spy"; }

private:
    render::Color color_;
};

// One full draw pass; returns the recorded frame (quad order = draw order).
render::Frame draw_frame(WidgetRoot& root, float w, float h) {
    render::Frame frame;
    render::RenderContext rc(atlas());
    root.set_bounds(0, 0, w, h);
    rc.begin_frame(frame, w, h);
    root.draw_tree(rc, Theme{}, false);
    rc.end_frame();
    return frame;
}

// Index of the first quad with the given color (draw-order assertions).
size_t first_quad_of(const render::Frame& f, const render::Color& c) {
    for (size_t i = 0; i < f.quads.size(); ++i) {
        if (color_eq(f.quads[i].color, c)) return i;
    }
    return static_cast<size_t>(-1);
}

} // namespace

// ---------------------------------------------------------------------------
// (1) remove_child: shrink, repack, detach, hit test
// ---------------------------------------------------------------------------

TEST(WidgetTreeTest, RemoveMiddleChildShrinksStackAndPacksRemaining) {
    WidgetRoot root;
    root.set_bounds(0, 0, 200, 300);
    auto* stack = root.add_child<Stack>();
    stack->set_bounds(0, 0, 200, 300);
    stack->set_padding(0.0f);
    stack->set_spacing(0.0f);
    stack->set_child_extent(40.0f);
    auto* a = stack->add_child<Widget>();
    auto* b = stack->add_child<Widget>();
    auto* c = stack->add_child<Widget>();
    stack->layout_children();
    ASSERT_FLOAT_EQ(a->bounds().y, 0.0f);
    ASSERT_FLOAT_EQ(b->bounds().y, 40.0f);
    ASSERT_FLOAT_EQ(c->bounds().y, 80.0f);
    // Baseline: b is hittable at its own position.
    ASSERT_EQ(root.find_interactive({50.0f, 60.0f}), b);

    std::unique_ptr<Widget> removed = stack->remove_child(1);
    ASSERT_NE(removed, nullptr);
    EXPECT_EQ(removed.get(), b);        // ownership transferred to caller
    EXPECT_EQ(b->parent, nullptr);      // detached from the tree
    EXPECT_EQ(stack->children().size(), 2u);
    EXPECT_EQ(stack->children()[0].get(), a);
    EXPECT_EQ(stack->children()[1].get(), c);

    // Relayout: the remaining children repack -- no hole where `b` was.
    stack->layout_children();
    EXPECT_FLOAT_EQ(a->bounds().y, 0.0f);
    EXPECT_FLOAT_EQ(c->bounds().y, 40.0f); // was 80 before the removal

    // The removed widget is no longer reachable through hit tests.
    EXPECT_NE(root.find_interactive({50.0f, 60.0f}), b);
    EXPECT_EQ(root.find_interactive({50.0f, 60.0f}), c);
}

TEST(WidgetTreeTest, RemoveChildOverloadsValidateArguments) {
    Widget host;
    Widget stranger;
    auto* a = host.add_child<Widget>();
    EXPECT_EQ(host.remove_child(static_cast<size_t>(99)), nullptr);
    EXPECT_EQ(host.remove_child(&stranger), nullptr); // not a child
    EXPECT_EQ(host.remove_child(static_cast<Widget*>(nullptr)), nullptr);
    EXPECT_EQ(host.children().size(), 1u);

    auto w = host.remove_child(a); // pointer overload
    ASSERT_NE(w, nullptr);
    EXPECT_EQ(w.get(), a);
    EXPECT_EQ(a->parent, nullptr);
    EXPECT_EQ(host.children().size(), 0u);
}

TEST(WidgetTreeTest, OnChildRemovedHookFiresWithRemovedWidget) {
    struct HookHost : Widget {
        int removed_calls = 0;
        Widget* last_removed = nullptr;
        void on_child_removed(Widget* child) override {
            ++removed_calls;
            last_removed = child;
        }
    };
    HookHost host;
    auto* a = host.add_child<Widget>();
    auto* b = host.add_child<Widget>();
    EXPECT_EQ(host.removed_calls, 0);

    auto gone = host.remove_child(a);
    EXPECT_EQ(host.removed_calls, 1);
    EXPECT_EQ(host.last_removed, a);
    EXPECT_EQ(gone.get(), a);

    // A failed removal must not fire the hook.
    auto missing = host.remove_child(static_cast<size_t>(9));
    EXPECT_EQ(missing, nullptr);
    EXPECT_EQ(host.removed_calls, 1);
    EXPECT_EQ(host.children().size(), 1u);
    EXPECT_EQ(host.children()[0].get(), b);
}

TEST(WidgetTreeTest, RemoveChildDropsRootFocusReference) {
    WidgetRoot root;
    root.set_bounds(0, 0, 200, 200);
    auto* f = root.add_child<Widget>();
    f->focusable = true;
    root.set_focus(f);
    ASSERT_EQ(root.focused_widget(), f);

    auto gone = root.remove_child(f);
    ASSERT_NE(gone, nullptr);
    // The root must not keep a dangling focused_ pointer to a removed
    // widget (it would keep receiving key events).
    EXPECT_EQ(root.focused_widget(), nullptr);
    EXPECT_FALSE(f->focused);
}

// ---------------------------------------------------------------------------
// (2) SplitPane / GridLayout: cache alignment after removal
// ---------------------------------------------------------------------------

TEST(SplitPaneTreeTest, RemoveFirstChildShiftsMinExtentWithItsPane) {
    SplitPane pane(SplitPane::Orientation::Horizontal);
    pane.set_bounds(0, 0, 316, 100);
    pane.set_handle_width(8.0f);
    auto* p0 = pane.add_child<Widget>();
    auto* p1 = pane.add_child<Widget>();
    auto* p2 = pane.add_child<Widget>();
    pane.set_sizes({100.0f, 100.0f, 100.0f});
    pane.layout_children();
    // Pin a 200px floor on the MIDDLE pane; the shrink solve keeps it.
    pane.set_collapsible(1, false);
    pane.set_min_extent(1, 200.0f);
    pane.layout_children();
    ASSERT_EQ(pane.sizes().size(), 3u);
    ASSERT_GE(pane.sizes()[1], 200.0f); // floor applies to the middle pane

    auto gone = pane.remove_child(p0);
    ASSERT_NE(gone, nullptr);
    EXPECT_EQ(gone.get(), p0);
    pane.layout_children();

    // The per-child caches must have SHIFTED (dropped entry 0), not
    // truncated the tail: the 200px floor now belongs to remaining pane
    // p1, which sits at index 0. Tail truncation would leave the floor on
    // the wrong entry and sizes()[0] would come out around 79.
    ASSERT_EQ(pane.sizes().size(), 2u);
    EXPECT_GE(pane.sizes()[0], 200.0f);
    EXPECT_LT(pane.sizes()[1], 200.0f);
    // Invariants: every pane's laid-out extent equals its cache entry,
    // the panes fill the pane width with no overlap or out-of-bounds.
    EXPECT_EQ(pane.children()[0].get(), p1);
    EXPECT_EQ(pane.children()[1].get(), p2);
    EXPECT_FLOAT_EQ(p1->bounds().w, pane.sizes()[0]);
    EXPECT_FLOAT_EQ(p2->bounds().w, pane.sizes()[1]);
    EXPECT_FLOAT_EQ(p1->bounds().x, 0.0f);
    EXPECT_FLOAT_EQ(p2->bounds().x, pane.sizes()[0] + 8.0f);
    EXPECT_FLOAT_EQ(pane.sizes()[0] + pane.sizes()[1] + 8.0f, 316.0f);
}

TEST(SplitPaneTreeTest, RemoveMiddleChildShiftsSizesEntries) {
    SplitPane pane(SplitPane::Orientation::Horizontal);
    pane.set_bounds(0, 0, 316, 100);
    pane.set_handle_width(8.0f);
    auto* p0 = pane.add_child<Widget>();
    auto* p1 = pane.add_child<Widget>();
    auto* p2 = pane.add_child<Widget>();
    pane.set_sizes({50.0f, 100.0f, 150.0f});
    pane.layout_children();
    ASSERT_EQ(pane.sizes().size(), 3u);
    ASSERT_FLOAT_EQ(pane.sizes()[0], 50.0f);
    ASSERT_FLOAT_EQ(pane.sizes()[1], 100.0f);
    ASSERT_FLOAT_EQ(pane.sizes()[2], 150.0f);

    auto gone = pane.remove_child(1); // middle pane
    ASSERT_NE(gone, nullptr);
    EXPECT_EQ(gone.get(), p1);
    pane.layout_children();

    // Correct shift drops entry 1 -> [50, 150] -> surplus split -> [104,
    // 204]. Tail truncation would keep [50, 100] -> [129, 179] instead.
    ASSERT_EQ(pane.sizes().size(), 2u);
    EXPECT_FLOAT_EQ(pane.sizes()[0], 104.0f);
    EXPECT_FLOAT_EQ(pane.sizes()[1], 204.0f);
    EXPECT_EQ(pane.children()[0].get(), p0);
    EXPECT_EQ(pane.children()[1].get(), p2);
    EXPECT_FLOAT_EQ(p2->bounds().w, 204.0f);
    EXPECT_FLOAT_EQ(p2->bounds().x, 112.0f); // 104 + 8 handle
    EXPECT_FLOAT_EQ(pane.sizes()[0] + pane.sizes()[1] + 8.0f, 316.0f);
}

TEST(SplitPaneTreeTest, InsertChildShiftsSizeEntries) {
    SplitPane pane(SplitPane::Orientation::Horizontal);
    pane.set_bounds(0, 0, 316, 100);
    pane.set_handle_width(8.0f);
    auto* p0 = pane.add_child<Widget>();
    auto* p1 = pane.add_child<Widget>();
    auto* p2 = pane.add_child<Widget>();
    pane.set_sizes({50.0f, 100.0f, 150.0f});
    pane.layout_children();

    auto* x = pane.insert_child(1, std::make_unique<Widget>());
    ASSERT_NE(x, nullptr);
    pane.layout_children();

    // The new pane gets the "unset" (0) entry at index 1; the old entries
    // keep their relative order behind it. A naive tail-resize would put
    // p2 last with size 0 instead.
    ASSERT_EQ(pane.sizes().size(), 4u);
    EXPECT_EQ(pane.children()[0].get(), p0);
    EXPECT_EQ(pane.children()[1].get(), x);
    EXPECT_EQ(pane.children()[2].get(), p1);
    EXPECT_EQ(pane.children()[3].get(), p2);
    EXPECT_LT(pane.sizes()[1], 5.0f);      // x: unset -> ~0
    EXPECT_GT(pane.sizes()[2], pane.sizes()[1]);
    EXPECT_GT(pane.sizes()[3], pane.sizes()[2]); // p2 stays the widest
    EXPECT_FLOAT_EQ(p1->bounds().w, pane.sizes()[2]);
    EXPECT_FLOAT_EQ(p2->bounds().w, pane.sizes()[3]);
    float sum = 0.0f;
    for (float s : pane.sizes()) sum += s;
    // fills the pane (3 handles); loose tolerance -- the shrink solve
    // distributes 292px by fractional weights.
    EXPECT_NEAR(sum + 3.0f * 8.0f, 316.0f, 0.05f);
}

TEST(SplitPaneTreeTest, RaiseMovesPaneAndItsCacheEntryTogether) {
    SplitPane pane(SplitPane::Orientation::Horizontal);
    pane.set_bounds(0, 0, 316, 100);
    pane.set_handle_width(8.0f);
    auto* p0 = pane.add_child<Widget>();
    auto* p1 = pane.add_child<Widget>();
    auto* p2 = pane.add_child<Widget>();
    pane.set_sizes({50.0f, 100.0f, 150.0f});
    pane.layout_children();

    pane.raise_child(p0); // z-order: p0 becomes the last (rightmost) pane
    pane.layout_children();

    ASSERT_EQ(pane.children().size(), 3u);
    EXPECT_EQ(pane.children()[0].get(), p1);
    EXPECT_EQ(pane.children()[1].get(), p2);
    EXPECT_EQ(pane.children()[2].get(), p0);
    // The size entries followed the panes: [100, 150, 50], sum still fills.
    ASSERT_EQ(pane.sizes().size(), 3u);
    EXPECT_FLOAT_EQ(pane.sizes()[0], 100.0f);
    EXPECT_FLOAT_EQ(pane.sizes()[1], 150.0f);
    EXPECT_FLOAT_EQ(pane.sizes()[2], 50.0f);
    EXPECT_FLOAT_EQ(p1->bounds().w, 100.0f);
    EXPECT_FLOAT_EQ(p2->bounds().w, 150.0f);
    EXPECT_FLOAT_EQ(p0->bounds().w, 50.0f);
    EXPECT_FLOAT_EQ(p0->bounds().x, 266.0f); // 100 + 8 + 150 + 8
    EXPECT_FLOAT_EQ(
        pane.sizes()[0] + pane.sizes()[1] + pane.sizes()[2] + 16.0f, 316.0f);
}

TEST(GridLayoutTreeTest, RemoveChildShiftsExplicitPlacements) {
    GridLayout grid(2, 2);
    grid.set_bounds(0, 0, 200, 100);
    grid.set_padding(0.0f);
    grid.set_spacing(0.0f, 0.0f);
    auto* c0 = grid.add_child<Widget>();
    auto* c1 = grid.add_child<Widget>();
    auto* c2 = grid.add_child<Widget>();
    grid.place(c1, 1, 0); // explicit: bottom-left cell
    grid.layout_children();
    // Auto placement fills (0,0) and (0,1); c1 sits at (1,0).
    ASSERT_FLOAT_EQ(c0->bounds().x, 0.0f);
    ASSERT_FLOAT_EQ(c0->bounds().y, 0.0f);
    ASSERT_FLOAT_EQ(c1->bounds().y, 50.0f);
    ASSERT_FLOAT_EQ(c2->bounds().x, 100.0f);

    auto gone = grid.remove_child(static_cast<size_t>(0)); // c0, the first auto child
    ASSERT_NE(gone, nullptr);
    grid.layout_children();

    // placements_ shifted: c1 KEEPS its explicit (1,0) cell and c2 takes
    // the first free auto cell (0,0). Without the shift c1 would land at
    // (0,0) and c2 would inherit the explicit cell at (1,0).
    ASSERT_EQ(grid.children().size(), 2u);
    EXPECT_EQ(grid.children()[0].get(), c1);
    EXPECT_FLOAT_EQ(c1->bounds().x, 0.0f);
    EXPECT_FLOAT_EQ(c1->bounds().y, 50.0f);
    EXPECT_FLOAT_EQ(c1->bounds().w, 100.0f);
    EXPECT_FLOAT_EQ(c1->bounds().h, 50.0f);
    EXPECT_EQ(grid.children()[1].get(), c2);
    EXPECT_FLOAT_EQ(c2->bounds().x, 0.0f);
    EXPECT_FLOAT_EQ(c2->bounds().y, 0.0f);
}

// ---------------------------------------------------------------------------
// Pointer-keyed caches: removal must not leave dangling references
// ---------------------------------------------------------------------------

TEST(WidgetTreeTest, FormLayoutPrunesRowsOfRemovedChildren) {
    FormLayout form;
    form.set_bounds(0, 0, 300, 200);
    form.set_label_width(100.0f);
    form.add_row(std::make_unique<Widget>(), std::make_unique<Widget>());
    form.add_row(std::make_unique<Widget>(), std::make_unique<Widget>());
    form.layout_children();
    ASSERT_EQ(form.row_count(), 2u);
    Widget* field1 = form.children()[3].get(); // second row's field

    // Remove AND destroy the field (ownership dropped): rows_ would hold a
    // dangling pointer otherwise, and the next layout dereferences it.
    form.remove_child(field1);

    form.layout_children(); // must not touch the destroyed widget
    EXPECT_EQ(form.row_count(), 1u);
    // The surviving row is still laid out at the expected position.
    Widget* label0 = form.children()[0].get();
    EXPECT_FLOAT_EQ(label0->bounds().x, 8.0f);
    EXPECT_FLOAT_EQ(label0->bounds().y, 8.0f);
    Widget* field0 = form.children()[1].get();
    EXPECT_FLOAT_EQ(field0->bounds().x, 118.0f); // 8 + 100 + 10 spacing
}

TEST(WidgetTreeTest, AnchorLayoutPrunesRemovedChildren) {
    AnchorLayout al;
    al.set_bounds(0, 0, 200, 100);
    auto* a = al.add_child<Widget>();
    a->set_bounds(0, 0, 50, 50);
    al.set_anchor(a, AnchorSpec{});
    auto* b = al.add_child<Widget>();
    b->set_bounds(10, 10, 20, 20);
    al.set_anchor(b, AnchorSpec{});
    al.layout_children();
    ASSERT_FLOAT_EQ(a->bounds().x, 0.0f);
    ASSERT_FLOAT_EQ(b->bounds().x, 0.0f);

    al.remove_child(a); // destroyed immediately: anchors_ must not dangle
    al.layout_children();
    EXPECT_EQ(al.children().size(), 1u);
    // The surviving anchored child is still laid out.
    EXPECT_FLOAT_EQ(b->bounds().w, 20.0f);
    EXPECT_FLOAT_EQ(b->bounds().h, 20.0f);
}

TEST(WidgetTreeTest, DockPanelPrunesRemovedDockRegistrations) {
    DockPanel dock;
    dock.set_bounds(0, 0, 300, 200);
    auto* strip = dock.add_child<Widget>();
    dock.set_dock(strip, DockPanel::Dock::Left);
    dock.set_dock_extent(strip, 50.0f);
    auto* fill = dock.add_child<Widget>();
    dock.layout_children();
    ASSERT_FLOAT_EQ(strip->bounds().w, 50.0f);
    ASSERT_FLOAT_EQ(fill->bounds().x, 50.0f);

    dock.remove_child(strip); // destroyed: docks_/extents_ must be pruned
    dock.layout_children();
    EXPECT_EQ(dock.children().size(), 1u);
    // The fill child now starts at the left edge (no stale strip extent).
    EXPECT_FLOAT_EQ(fill->bounds().x, 0.0f);
    EXPECT_FLOAT_EQ(fill->bounds().w, 300.0f);
}

// ---------------------------------------------------------------------------
// (3) insert_child: traversal / draw order
// ---------------------------------------------------------------------------

TEST(WidgetTreeTest, InsertChildAtZeroAffectsTraversalAndDrawOrder) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    const render::Color ca = col(200, 0, 0);
    const render::Color cb = col(0, 200, 0);
    const render::Color cc = col(0, 0, 200);
    auto* a = root.add_child<Spy>(ca);
    a->set_bounds(0, 0, 100, 100);
    auto* b = root.add_child<Spy>(cb);
    b->set_bounds(0, 0, 100, 100);

    auto* c = root.insert_child(0, std::make_unique<Spy>(cc));
    ASSERT_NE(c, nullptr);
    c->set_bounds(0, 0, 100, 100);

    // children() / traversal order: the inserted child comes first.
    ASSERT_EQ(root.children().size(), 3u);
    EXPECT_EQ(root.children()[0].get(), c);
    std::vector<Widget*> visited;
    root.for_each_descendant([&](Widget& w) { visited.push_back(&w); });
    ASSERT_EQ(visited.size(), 3u);
    EXPECT_EQ(visited[0], c);
    EXPECT_EQ(visited[1], a);
    EXPECT_EQ(visited[2], b);

    // Draw order follows children(): c paints first (bottom), b last.
    render::Frame f = draw_frame(root, 400, 300);
    const size_t ic = first_quad_of(f, cc);
    const size_t ia = first_quad_of(f, ca);
    const size_t ib = first_quad_of(f, cb);
    ASSERT_NE(ic, static_cast<size_t>(-1));
    ASSERT_NE(ia, static_cast<size_t>(-1));
    ASSERT_NE(ib, static_cast<size_t>(-1));
    EXPECT_LT(ic, ia);
    EXPECT_LT(ia, ib);

    // Hit test: the topmost (last-drawn) sibling wins the overlap.
    EXPECT_EQ(root.find_interactive({50.0f, 50.0f}), b);

    // Out-of-range insert clamps to the end.
    auto* d = root.insert_child(99, std::make_unique<Spy>(col(0, 200, 200)));
    ASSERT_NE(d, nullptr);
    ASSERT_EQ(root.children().size(), 4u);
    EXPECT_EQ(root.children()[3].get(), d);
}

// ---------------------------------------------------------------------------
// (4) raise / lower: z-order drives hit test and draw order
// ---------------------------------------------------------------------------

TEST(WidgetTreeTest, RaiseLowerReorderHitTestAndDrawOrder) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    const render::Color ca = col(200, 0, 0);
    const render::Color cb = col(0, 200, 0);
    auto* a = root.add_child<Spy>(ca);
    a->set_bounds(0, 0, 100, 100);
    auto* b = root.add_child<Spy>(cb);
    b->set_bounds(0, 0, 100, 100);

    // Initial order [a, b]: b wins the hit test and is drawn last.
    EXPECT_EQ(root.find_interactive({50.0f, 50.0f}), b);
    render::Frame f0 = draw_frame(root, 400, 300);
    EXPECT_LT(first_quad_of(f0, ca), first_quad_of(f0, cb));

    // Raise a: it becomes the topmost sibling.
    root.raise_child(a);
    EXPECT_EQ(root.children()[0].get(), b);
    EXPECT_EQ(root.children()[1].get(), a);
    EXPECT_EQ(root.find_interactive({50.0f, 50.0f}), a);
    render::Frame f1 = draw_frame(root, 400, 300);
    EXPECT_LT(first_quad_of(f1, cb), first_quad_of(f1, ca));

    // Raise is a no-op when already topmost.
    root.raise_child(a);
    EXPECT_EQ(root.children()[1].get(), a);

    // Lower a: back to the bottom, b on top again.
    root.lower_child(a);
    EXPECT_EQ(root.children()[0].get(), a);
    EXPECT_EQ(root.children()[1].get(), b);
    EXPECT_EQ(root.find_interactive({50.0f, 50.0f}), b);
    render::Frame f2 = draw_frame(root, 400, 300);
    EXPECT_LT(first_quad_of(f2, ca), first_quad_of(f2, cb));

    // Lower is a no-op when already bottommost; strangers are ignored.
    root.lower_child(a);
    EXPECT_EQ(root.children()[0].get(), a);
    Widget stranger;
    root.raise_child(&stranger);
    root.lower_child(&stranger);
    EXPECT_EQ(root.children().size(), 2u);
}