#include "mgui/widgets/layouts.hpp"

#include "mgui/widgets/components.hpp"

#include <gtest/gtest.h>

#include <memory>

using namespace mgui;
using namespace mgui::widgets;

namespace {
const render::FontAtlas& atlas() {
    static render::FontAtlas a;
    static bool baked = false;
    if (!baked) baked = a.bake(L"Segoe UI", 18);
    return a;
}

MouseEvent mouse(MouseEventType type, float x, float y) {
    MouseEvent ev;
    ev.type = type;
    ev.button = MouseButton::Left;
    ev.pos = {x, y};
    return ev;
}

// One full draw pass over the tree (headless RenderContext, same pattern as
// test_list_view.cpp / test_components.cpp). Container draw() runs
// relayout_if_needed, so this is what exercises deferred relayouts.
void draw_all(WidgetRoot& root, float w = 800, float h = 600) {
    render::Frame frame;
    render::RenderContext rc(atlas());
    root.set_bounds(0, 0, w, h);
    rc.begin_frame(frame, w, h);
    root.draw_tree(rc, Theme{}, false);
    rc.end_frame();
}
} // namespace

// ---------------------------------------------------------------------------
// GridLayout
// ---------------------------------------------------------------------------

TEST(GridLayoutTest, EqualCellsRowMajor) {
    GridLayout grid(2, 2);
    grid.set_bounds(0, 0, 200, 100);
    grid.set_padding(0);
    grid.set_spacing(0, 0);
    for (int i = 0; i < 4; ++i) grid.add_child<Label>("c");

    grid.layout_children();
    EXPECT_EQ(grid.children()[0]->bounds().x, 0.0f);
    EXPECT_EQ(grid.children()[0]->bounds().y, 0.0f);
    EXPECT_FLOAT_EQ(grid.children()[0]->bounds().w, 100.0f);
    EXPECT_FLOAT_EQ(grid.children()[0]->bounds().h, 50.0f);
    EXPECT_EQ(grid.children()[1]->bounds().x, 100.0f);
    EXPECT_EQ(grid.children()[2]->bounds().y, 50.0f);
    EXPECT_EQ(grid.children()[3]->bounds().x, 100.0f);
    EXPECT_EQ(grid.children()[3]->bounds().y, 50.0f);
}

TEST(GridLayoutTest, SpacingAndPadding) {
    GridLayout grid(1, 3);
    grid.set_bounds(0, 0, 300, 40);
    grid.set_padding(10);
    grid.set_spacing(10, 0);
    for (int i = 0; i < 3; ++i) grid.add_child<Label>("c");
    grid.layout_children();

    // avail = 300-20 = 280; cells = (280 - 2*10) / 3
    const float cell = (300.0f - 20.0f - 20.0f) / 3.0f;
    EXPECT_FLOAT_EQ(grid.children()[0]->bounds().x, 10.0f);
    EXPECT_FLOAT_EQ(grid.children()[1]->bounds().x, 10.0f + cell + 10.0f);
    EXPECT_FLOAT_EQ(grid.children()[1]->bounds().w, cell);
}

// ---------------------------------------------------------------------------
// FlowLayout
// ---------------------------------------------------------------------------

TEST(FlowLayoutTest, WrapsAtContainerWidth) {
    FlowLayout flow;
    flow.set_bounds(0, 0, 130, 200);
    flow.set_padding(0);
    flow.set_spacing(0);
    flow.set_child_height(20);
    auto* a = flow.add_child<Label>("a");
    a->set_bounds(0, 0, 60, 20);
    auto* b = flow.add_child<Label>("b");
    b->set_bounds(0, 0, 60, 20);
    auto* c = flow.add_child<Label>("c");
    c->set_bounds(0, 0, 60, 20);

    flow.layout_children();
    // a and b fit on row 1 (60+60 <= 130); c wraps to row 2.
    EXPECT_EQ(a->bounds().x, 0.0f);
    EXPECT_EQ(a->bounds().y, 0.0f);
    EXPECT_EQ(b->bounds().x, 60.0f);
    EXPECT_EQ(b->bounds().y, 0.0f);
    EXPECT_EQ(c->bounds().x, 0.0f);
    EXPECT_EQ(c->bounds().y, 20.0f);
}

// ---------------------------------------------------------------------------
// FormLayout
// ---------------------------------------------------------------------------

TEST(FormLayoutTest, FixedLabelColumn) {
    FormLayout form;
    form.set_bounds(0, 0, 400, 100);
    form.set_padding(0);
    form.set_label_width(100);
    form.add_row(std::make_unique<Label>("Name"),
                 std::make_unique<TextBox>());
    form.add_row(std::make_unique<Label>("Email"),
                 std::make_unique<TextBox>());

    form.layout_children();
    EXPECT_EQ(form.children()[0]->bounds().x, 0.0f);
    EXPECT_FLOAT_EQ(form.children()[0]->bounds().w, 100.0f);
    // field starts after label column + spacing (10).
    EXPECT_FLOAT_EQ(form.children()[1]->bounds().x, 110.0f);
    EXPECT_EQ(form.children()[2]->bounds().y, 32.0f + 10.0f);
}

TEST(FormLayoutTest, AutoMeasuresLabelsWithAtlas) {
    FormLayout form;
    form.set_bounds(0, 0, 400, 100);
    form.set_padding(0);
    form.set_atlas(&atlas());
    form.add_row(std::make_unique<Label>("i"), std::make_unique<Label>("f1"));
    form.add_row(std::make_unique<Label>("WWWWWWWW"), std::make_unique<Label>("f2"));

    form.layout_children();
    // The label column is sized for the widest label ("WWWWWWWW" + 8 slack).
    Label probe("WWWWWWWW");
    const float wide_text = probe.text_width_for(atlas());
    EXPECT_FLOAT_EQ(form.children()[1]->bounds().x, wide_text + 8.0f + 10.0f);
    // Fields align at the same x in both rows.
    EXPECT_FLOAT_EQ(form.children()[1]->bounds().x,
                    form.children()[3]->bounds().x);
}

// ---------------------------------------------------------------------------
// AnchorLayout
// ---------------------------------------------------------------------------

TEST(AnchorLayoutTest, StretchAndAlign) {
    AnchorLayout anchors;
    anchors.set_bounds(0, 0, 200, 100);

    auto* fill = anchors.add_child<Label>("fill");
    fill->set_bounds(0, 0, 50, 20);
    anchors.set_anchor(fill, AnchorSpec{.stretch_x = true, .stretch_y = true});

    auto* right = anchors.add_child<Label>("right");
    right->set_bounds(0, 0, 50, 20);
    anchors.set_anchor(right, AnchorSpec{.align_x = AlignH::Right,
                                         .align_y = AlignV::Center});

    auto* centered = anchors.add_child<Label>("centered");
    centered->set_bounds(0, 0, 50, 20);
    anchors.set_anchor(centered, AnchorSpec{.align_x = AlignH::Center,
                                            .align_y = AlignV::Center});

    anchors.layout_children();
    EXPECT_FLOAT_EQ(fill->bounds().w, 200.0f);
    EXPECT_FLOAT_EQ(fill->bounds().h, 100.0f);

    EXPECT_FLOAT_EQ(right->bounds().x, 150.0f);
    EXPECT_FLOAT_EQ(right->bounds().y, 40.0f);

    EXPECT_FLOAT_EQ(centered->bounds().x, 75.0f);
    EXPECT_FLOAT_EQ(centered->bounds().y, 40.0f);
}

TEST(AnchorLayoutTest, MarginsApplyToStretchedChild) {
    AnchorLayout anchors;
    anchors.set_bounds(0, 0, 200, 100);
    auto* fill = anchors.add_child<Label>("fill");
    fill->set_bounds(0, 0, 10, 10);
    anchors.set_anchor(fill, AnchorSpec{
        .stretch_x = true, .stretch_y = true, .margin = 10.0f});
    anchors.layout_children();
    EXPECT_FLOAT_EQ(fill->bounds().x, 10.0f);
    EXPECT_FLOAT_EQ(fill->bounds().y, 10.0f);
    EXPECT_FLOAT_EQ(fill->bounds().w, 180.0f);
    EXPECT_FLOAT_EQ(fill->bounds().h, 80.0f);
}

// ---------------------------------------------------------------------------
// GridLayout: track weights + span placement
// ---------------------------------------------------------------------------

TEST(GridLayoutTest, TrackWeightsProduceNonEqualColumns) {
    GridLayout grid(1, 2);
    grid.set_bounds(0, 0, 400, 50);
    grid.set_padding(0);
    grid.set_spacing(0, 0);
    grid.set_col_weight(0, 1.0f);
    grid.set_col_weight(1, 3.0f);
    auto* sidebar = grid.add_child<Label>("side");
    auto* content = grid.add_child<Label>("content");
    grid.layout_children();

    EXPECT_FLOAT_EQ(sidebar->bounds().w, 100.0f);
    EXPECT_FLOAT_EQ(content->bounds().w, 300.0f);
    EXPECT_FLOAT_EQ(content->bounds().x, 100.0f);
    // Rows stay full height.
    EXPECT_FLOAT_EQ(sidebar->bounds().h, 50.0f);
}

TEST(GridLayoutTest, MinTrackClampsAndShrinksOthers) {
    GridLayout grid(1, 2);
    grid.set_bounds(0, 0, 300, 40);
    grid.set_padding(0);
    grid.set_spacing(0, 0);
    // Equal weights would give 150/150; the 200px floor pins column 0.
    grid.set_col_min(0, 200.0f);
    auto* a = grid.add_child<Label>("a");
    auto* b = grid.add_child<Label>("b");
    grid.layout_children();

    EXPECT_FLOAT_EQ(a->bounds().w, 200.0f);
    EXPECT_FLOAT_EQ(b->bounds().w, 100.0f);
    EXPECT_FLOAT_EQ(b->bounds().x, 200.0f);
}

TEST(GridLayoutTest, SpanCoversMultipleCells) {
    GridLayout grid(2, 2);
    grid.set_bounds(0, 0, 200, 100);
    grid.set_padding(0);
    grid.set_spacing(0, 0);
    auto* header = grid.add_child<Label>("header");
    auto* c1 = grid.add_child<Label>("c1");
    auto* c2 = grid.add_child<Label>("c2");
    grid.place(header, 0, 0, 1, 2); // header spans the top row
    grid.layout_children();

    EXPECT_FLOAT_EQ(header->bounds().x, 0.0f);
    EXPECT_FLOAT_EQ(header->bounds().y, 0.0f);
    EXPECT_FLOAT_EQ(header->bounds().w, 200.0f);
    EXPECT_FLOAT_EQ(header->bounds().h, 50.0f);
    // Auto placement skips the occupied top row.
    EXPECT_FLOAT_EQ(c1->bounds().x, 0.0f);
    EXPECT_FLOAT_EQ(c1->bounds().y, 50.0f);
    EXPECT_FLOAT_EQ(c2->bounds().x, 100.0f);
    EXPECT_FLOAT_EQ(c2->bounds().y, 50.0f);
}

TEST(GridLayoutTest, FullGridSpanCoversEverything) {
    GridLayout grid(2, 2);
    grid.set_bounds(0, 0, 200, 100);
    grid.set_padding(0);
    grid.set_spacing(0, 0);
    auto* all = grid.add_child<Label>("all");
    grid.place(all, 0, 0, 2, 2);
    grid.layout_children();
    EXPECT_FLOAT_EQ(all->bounds().w, 200.0f);
    EXPECT_FLOAT_EQ(all->bounds().h, 100.0f);
}

TEST(GridLayoutTest, AutoPlacementSkipsExplicitlyOccupiedCells) {
    GridLayout grid(2, 2);
    grid.set_bounds(0, 0, 200, 100);
    grid.set_padding(0);
    grid.set_spacing(0, 0);
    auto* c0 = grid.add_child<Label>("c0");
    auto* c1 = grid.add_child<Label>("c1");
    auto* c2 = grid.add_child<Label>("c2");
    grid.place(c1, 0, 1); // occupies top-right
    grid.layout_children();

    // Row-major scan: c0 takes (0,0), c2 takes (1,0).
    EXPECT_FLOAT_EQ(c0->bounds().x, 0.0f);
    EXPECT_FLOAT_EQ(c0->bounds().y, 0.0f);
    EXPECT_FLOAT_EQ(c2->bounds().x, 0.0f);
    EXPECT_FLOAT_EQ(c2->bounds().y, 50.0f);
    EXPECT_FLOAT_EQ(c1->bounds().x, 100.0f);
}

TEST(GridLayoutTest, SpanWithSpacingSumsTracksAndInnerSpacing) {
    GridLayout grid(1, 3);
    grid.set_bounds(0, 0, 320, 40);
    grid.set_padding(0);
    grid.set_spacing(10, 0);
    auto* wide = grid.add_child<Label>("wide");
    grid.place(wide, 0, 0, 1, 2); // spans columns 0-1
    grid.layout_children();

    // Each column = (320 - 2*10) / 3 = 100; span = 100 + 10 + 100.
    EXPECT_FLOAT_EQ(wide->bounds().w, 210.0f);
}

// ---------------------------------------------------------------------------
// SplitPane: layout math
// ---------------------------------------------------------------------------

TEST(SplitPaneTest, EvenSplitWithoutSizes) {
    SplitPane pane;
    pane.set_bounds(0, 0, 200, 100);
    auto* a = pane.add_child<Label>("a");
    auto* b = pane.add_child<Label>("b");
    pane.layout_children();

    // avail = 200 - 8 (handle) = 192; even split 96/96.
    EXPECT_FLOAT_EQ(a->bounds().w, 96.0f);
    EXPECT_FLOAT_EQ(a->bounds().h, 100.0f);
    EXPECT_FLOAT_EQ(b->bounds().x, 96.0f + 8.0f);
    EXPECT_FLOAT_EQ(b->bounds().w, 96.0f);
    EXPECT_EQ(pane.sizes().size(), 2u);
    EXPECT_FLOAT_EQ(pane.sizes()[0], 96.0f);
}

TEST(SplitPaneTest, SetSizesHonoredAndExposed) {
    SplitPane pane;
    pane.set_bounds(0, 0, 200, 100);
    pane.add_child<Label>("a");
    pane.add_child<Label>("b");
    // 60 + 8 (handle) + 132 = 200 exactly: no proportional shrink.
    pane.set_sizes({60.0f, 132.0f});
    pane.layout_children();

    EXPECT_FLOAT_EQ(pane.children()[0]->bounds().w, 60.0f);
    EXPECT_FLOAT_EQ(pane.children()[1]->bounds().x, 68.0f);
    EXPECT_FLOAT_EQ(pane.children()[1]->bounds().w, 132.0f);
    // Persistence round trip.
    EXPECT_FLOAT_EQ(pane.sizes()[0], 60.0f);
    EXPECT_FLOAT_EQ(pane.sizes()[1], 132.0f);
}

TEST(SplitPaneTest, SurplusDistributedByStretchFactor) {
    SplitPane pane;
    pane.set_bounds(0, 0, 200, 100);
    pane.add_child<Label>("a");
    pane.add_child<Label>("b");
    // Stretch first: set_sizes triggers a relayout immediately.
    pane.set_stretch(1, 3.0f); // child b takes 3/4 of the surplus
    pane.set_sizes({50.0f, 50.0f});
    pane.layout_children();

    // surplus = 192 - 100 = 92; a += 23, b += 69.
    EXPECT_FLOAT_EQ(pane.children()[0]->bounds().w, 73.0f);
    EXPECT_FLOAT_EQ(pane.children()[1]->bounds().w, 119.0f);
    EXPECT_FLOAT_EQ(pane.children()[1]->bounds().x, 81.0f);
}

TEST(SplitPaneTest, OversizedSizesShrinkProportionally) {
    SplitPane pane;
    pane.set_bounds(0, 0, 200, 100);
    pane.add_child<Label>("a");
    pane.add_child<Label>("b");
    pane.set_sizes({150.0f, 150.0f});
    pane.layout_children();

    EXPECT_FLOAT_EQ(pane.children()[0]->bounds().w, 96.0f);
    EXPECT_FLOAT_EQ(pane.children()[1]->bounds().w, 96.0f);
}

TEST(SplitPaneTest, VerticalOrientationStacksChildren) {
    SplitPane pane(SplitPane::Orientation::Vertical);
    pane.set_bounds(0, 0, 100, 200);
    auto* top = pane.add_child<Label>("top");
    auto* bottom = pane.add_child<Label>("bottom");
    pane.layout_children();

    // avail = 200 - 8 = 192; even split along y.
    EXPECT_FLOAT_EQ(top->bounds().h, 96.0f);
    EXPECT_FLOAT_EQ(top->bounds().w, 100.0f);
    EXPECT_FLOAT_EQ(bottom->bounds().y, 104.0f);
    EXPECT_FLOAT_EQ(bottom->bounds().h, 96.0f);
}

// ---------------------------------------------------------------------------
// SplitPane: handle drag interaction (synthetic MouseEvents via WidgetRoot)
// ---------------------------------------------------------------------------

TEST(SplitPaneTest, DragHandleRedistributesOneForOne) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* pane = root.add_child<SplitPane>();
    pane->set_bounds(0, 0, 200, 100);
    auto* a = pane->add_child<Label>("a");
    auto* b = pane->add_child<Label>("b");
    pane->layout_children();

    int moved_index = -1;
    int moved_count = 0;
    pane->set_on_moved([&](size_t index) {
        moved_index = static_cast<int>(index);
        ++moved_count;
    });

    // Handle 0 sits at x = [96, 104].
    root.dispatch_mouse(mouse(MouseEventType::Down, 100, 50));
    root.dispatch_mouse(mouse(MouseEventType::Move, 150, 50));
    root.dispatch_mouse(mouse(MouseEventType::Up, 150, 50));

    // +50px: a grows to 146, b shrinks to 46 one-for-one.
    EXPECT_FLOAT_EQ(a->bounds().w, 146.0f);
    EXPECT_FLOAT_EQ(b->bounds().w, 46.0f);
    EXPECT_FLOAT_EQ(b->bounds().x, 154.0f);
    EXPECT_EQ(moved_index, 0);
    EXPECT_GE(moved_count, 1);

    // After release, further moves do not drag.
    root.dispatch_mouse(mouse(MouseEventType::Move, 20, 50));
    EXPECT_FLOAT_EQ(a->bounds().w, 146.0f);
}

TEST(SplitPaneTest, DragClampedByMinExtentWhenNotCollapsible) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* pane = root.add_child<SplitPane>();
    pane->set_bounds(0, 0, 200, 100);
    pane->add_child<Label>("a");
    pane->add_child<Label>("b");
    pane->layout_children();
    pane->set_min_extent(0, 80.0f);
    pane->set_collapsible(0, false);

    // Drag far left: the 80px floor stops the handle.
    root.dispatch_mouse(mouse(MouseEventType::Down, 100, 50));
    root.dispatch_mouse(mouse(MouseEventType::Move, 5, 50));
    root.dispatch_mouse(mouse(MouseEventType::Up, 5, 50));

    EXPECT_FLOAT_EQ(pane->children()[0]->bounds().w, 80.0f);
    EXPECT_FLOAT_EQ(pane->children()[1]->bounds().w, 112.0f);
    EXPECT_FLOAT_EQ(pane->children()[1]->bounds().x, 88.0f);
}

TEST(SplitPaneTest, CollapsiblePaneDragsToZero) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* pane = root.add_child<SplitPane>();
    pane->set_bounds(0, 0, 200, 100);
    pane->add_child<Label>("a");
    pane->add_child<Label>("b");
    pane->layout_children();

    // Grab at x=100; dragging to x=0 pushes the handle 100px left, past
    // pane a's full 96px extent.
    root.dispatch_mouse(mouse(MouseEventType::Down, 100, 50));
    root.dispatch_mouse(mouse(MouseEventType::Move, 0, 50));
    root.dispatch_mouse(mouse(MouseEventType::Up, 0, 50));

    // Default collapsible: pane a collapses to 0, b takes everything.
    EXPECT_FLOAT_EQ(pane->children()[0]->bounds().w, 0.0f);
    EXPECT_FLOAT_EQ(pane->children()[1]->bounds().x, 8.0f);
    EXPECT_FLOAT_EQ(pane->children()[1]->bounds().w, 192.0f);
}

TEST(SplitPaneTest, DragOutsideHandleDoesNotStart) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* pane = root.add_child<SplitPane>();
    pane->set_bounds(0, 0, 200, 100);
    auto* a = pane->add_child<Label>("a");
    pane->add_child<Label>("b");
    pane->layout_children();

    // Press on child a (not the handle): no drag, bounds unchanged.
    root.dispatch_mouse(mouse(MouseEventType::Down, 30, 50));
    root.dispatch_mouse(mouse(MouseEventType::Move, 180, 50));
    root.dispatch_mouse(mouse(MouseEventType::Up, 180, 50));
    EXPECT_FLOAT_EQ(a->bounds().w, 96.0f);
}

TEST(SplitPaneTest, CursorHintOverHandle) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);

    auto* hpane = root.add_child<SplitPane>();
    hpane->set_bounds(0, 0, 200, 100);
    hpane->add_child<Label>("a");
    hpane->add_child<Label>("b");
    hpane->layout_children();

    auto* vpane = root.add_child<SplitPane>(SplitPane::Orientation::Vertical);
    vpane->set_bounds(250, 0, 100, 100);
    vpane->add_child<Label>("c");
    vpane->add_child<Label>("d");
    vpane->layout_children();

    EXPECT_EQ(hpane->cursor_hint(), CursorHint::Arrow);
    // Hover over the vertical handle bar (x in [96, 104]).
    root.dispatch_mouse(mouse(MouseEventType::Move, 100, 50));
    EXPECT_EQ(hpane->cursor_hint(), CursorHint::ResizeEW);

    // The hover band is padded +2px like the grab band: x=94 lies outside
    // the bar but inside the padded band, so the resize cursor must show.
    root.dispatch_mouse(mouse(MouseEventType::Move, 94, 50));
    EXPECT_EQ(hpane->cursor_hint(), CursorHint::ResizeEW);
    // Just outside the padded band the arrow returns.
    root.dispatch_mouse(mouse(MouseEventType::Move, 90, 50));
    EXPECT_EQ(hpane->cursor_hint(), CursorHint::Arrow);

    root.dispatch_mouse(mouse(MouseEventType::Move, 300, 50));
    EXPECT_EQ(vpane->cursor_hint(), CursorHint::ResizeNS);
}

// ---------------------------------------------------------------------------
// DockPanel
// ---------------------------------------------------------------------------

TEST(DockPanelTest, ShellLayoutTopBottomFill) {
    DockPanel dock;
    dock.set_bounds(0, 0, 400, 300);
    auto* menu = dock.add_child<Label>("menu");
    auto* status = dock.add_child<Label>("status");
    auto* content = dock.add_child<Label>("content");
    dock.set_dock(menu, DockPanel::Dock::Top);
    dock.set_dock_extent(menu, 30.0f);
    dock.set_dock(status, DockPanel::Dock::Bottom);
    dock.set_dock_extent(status, 24.0f);
    dock.layout_children();

    EXPECT_FLOAT_EQ(menu->bounds().x, 0.0f);
    EXPECT_FLOAT_EQ(menu->bounds().y, 0.0f);
    EXPECT_FLOAT_EQ(menu->bounds().w, 400.0f);
    EXPECT_FLOAT_EQ(menu->bounds().h, 30.0f);

    EXPECT_FLOAT_EQ(status->bounds().y, 276.0f);
    EXPECT_FLOAT_EQ(status->bounds().w, 400.0f);
    EXPECT_FLOAT_EQ(status->bounds().h, 24.0f);

    // Unregistered last child fills the remainder.
    EXPECT_FLOAT_EQ(content->bounds().x, 0.0f);
    EXPECT_FLOAT_EQ(content->bounds().y, 30.0f);
    EXPECT_FLOAT_EQ(content->bounds().w, 400.0f);
    EXPECT_FLOAT_EQ(content->bounds().h, 246.0f);
}

TEST(DockPanelTest, LeftDockConsumesWidthBeforeFill) {
    DockPanel dock;
    dock.set_bounds(0, 0, 400, 300);
    auto* sidebar = dock.add_child<Label>("side");
    auto* content = dock.add_child<Label>("content");
    dock.set_dock(sidebar, DockPanel::Dock::Left);
    dock.set_dock_extent(sidebar, 100.0f);
    dock.layout_children();

    EXPECT_FLOAT_EQ(sidebar->bounds().w, 100.0f);
    EXPECT_FLOAT_EQ(sidebar->bounds().h, 300.0f);
    EXPECT_FLOAT_EQ(content->bounds().x, 100.0f);
    EXPECT_FLOAT_EQ(content->bounds().w, 300.0f);
}

TEST(DockPanelTest, MultipleChildrenSameEdgeConsumeInOrder) {
    DockPanel dock;
    dock.set_bounds(0, 0, 400, 300);
    auto* l1 = dock.add_child<Label>("l1");
    auto* l2 = dock.add_child<Label>("l2");
    auto* fill = dock.add_child<Label>("fill");
    dock.set_dock(l1, DockPanel::Dock::Left);
    dock.set_dock_extent(l1, 50.0f);
    dock.set_dock(l2, DockPanel::Dock::Left);
    dock.set_dock_extent(l2, 60.0f);
    dock.layout_children();

    EXPECT_FLOAT_EQ(l1->bounds().x, 0.0f);
    EXPECT_FLOAT_EQ(l1->bounds().w, 50.0f);
    EXPECT_FLOAT_EQ(l2->bounds().x, 50.0f);
    EXPECT_FLOAT_EQ(l2->bounds().w, 60.0f);
    EXPECT_FLOAT_EQ(fill->bounds().x, 110.0f);
    EXPECT_FLOAT_EQ(fill->bounds().w, 290.0f);
}

TEST(DockPanelTest, DefaultExtentComesFromChildBounds) {
    DockPanel dock;
    dock.set_bounds(0, 0, 400, 300);
    auto* sidebar = dock.add_child<Label>("side");
    sidebar->set_bounds(0, 0, 120, 40); // app-provided preferred width
    auto* content = dock.add_child<Label>("content");
    dock.set_dock(sidebar, DockPanel::Dock::Left);
    dock.layout_children();

    EXPECT_FLOAT_EQ(sidebar->bounds().w, 120.0f);
    EXPECT_FLOAT_EQ(content->bounds().x, 120.0f);
}

TEST(DockPanelTest, LastChildFillDisabledDocksLastChild) {
    DockPanel dock;
    dock.set_bounds(0, 0, 400, 300);
    dock.set_last_child_fill(false);
    auto* first = dock.add_child<Label>("first");
    auto* last = dock.add_child<Label>("last");
    dock.set_dock(first, DockPanel::Dock::Top);
    dock.set_dock_extent(first, 30.0f);
    dock.set_dock(last, DockPanel::Dock::Top);
    dock.set_dock_extent(last, 20.0f);
    dock.layout_children();

    EXPECT_FLOAT_EQ(first->bounds().h, 30.0f);
    EXPECT_FLOAT_EQ(last->bounds().y, 30.0f);
    EXPECT_FLOAT_EQ(last->bounds().h, 20.0f);
}

TEST(DockPanelTest, SpacingSeparatesDockFromFill) {
    DockPanel dock;
    dock.set_bounds(0, 0, 400, 300);
    dock.set_spacing(8.0f);
    auto* menu = dock.add_child<Label>("menu");
    auto* content = dock.add_child<Label>("content");
    dock.set_dock(menu, DockPanel::Dock::Top);
    dock.set_dock_extent(menu, 30.0f);
    dock.layout_children();

    EXPECT_FLOAT_EQ(menu->bounds().h, 30.0f);
    EXPECT_FLOAT_EQ(content->bounds().y, 38.0f);
    EXPECT_FLOAT_EQ(content->bounds().h, 262.0f);
}

// ---------------------------------------------------------------------------
// Regression: DockPanel must lay children out in LOCAL coordinates even when
// the panel itself sits at a non-origin position (nested placement).
// ---------------------------------------------------------------------------

TEST(DockPanel, OffOriginChildrenUseLocalCoords) {
    DockPanel dock;
    dock.set_bounds(10, 20, 400, 300); // nested placement: offset origin
    auto* menu = dock.add_child<Label>("menu");
    auto* content = dock.add_child<Label>("content");
    dock.set_dock(menu, DockPanel::Dock::Top);
    dock.set_dock_extent(menu, 30.0f);
    dock.layout_children();

    // Children live in the panel's local space: the dock layout starts at
    // the local origin (0, 0), not at the panel's own (10, 20) offset.
    EXPECT_FLOAT_EQ(menu->bounds().x, 0.0f);
    EXPECT_FLOAT_EQ(menu->bounds().y, 0.0f);
    EXPECT_FLOAT_EQ(menu->bounds().w, 400.0f);
    EXPECT_FLOAT_EQ(menu->bounds().h, 30.0f);

    EXPECT_FLOAT_EQ(content->bounds().x, 0.0f);
    EXPECT_FLOAT_EQ(content->bounds().y, 30.0f);
    EXPECT_FLOAT_EQ(content->bounds().w, 400.0f);
    EXPECT_FLOAT_EQ(content->bounds().h, 270.0f);

    // Absolute coordinates fold the panel offset in exactly once.
    EXPECT_FLOAT_EQ(menu->absolute_bounds().x, 10.0f);
    EXPECT_FLOAT_EQ(menu->absolute_bounds().y, 20.0f);
    EXPECT_FLOAT_EQ(content->absolute_bounds().x, 10.0f);
    EXPECT_FLOAT_EQ(content->absolute_bounds().y, 50.0f);
}

// ---------------------------------------------------------------------------
// Regression: spacing on Right/Bottom docks must sit between the strip and
// the fill region, mirroring Left/Top (previously the gap landed on the
// wrong side: 0px strip<->fill plus a dead band on the opposite side).
// ---------------------------------------------------------------------------

TEST(DockPanel, RightAndBottomSpacingSymmetric) {
    DockPanel dock;
    dock.set_bounds(0, 0, 400, 300);
    dock.set_spacing(8.0f);
    auto* menu = dock.add_child<Label>("menu");       // Top strip
    auto* status = dock.add_child<Label>("status");   // Bottom strip
    auto* side = dock.add_child<Label>("side");       // Right strip
    auto* content = dock.add_child<Label>("content"); // fill (last child)
    dock.set_dock(menu, DockPanel::Dock::Top);
    dock.set_dock_extent(menu, 30.0f);
    dock.set_dock(status, DockPanel::Dock::Bottom);
    dock.set_dock_extent(status, 24.0f);
    dock.set_dock(side, DockPanel::Dock::Right);
    dock.set_dock_extent(side, 100.0f);
    dock.layout_children();

    EXPECT_FLOAT_EQ(menu->bounds().y, 0.0f);
    EXPECT_FLOAT_EQ(menu->bounds().h, 30.0f);
    EXPECT_FLOAT_EQ(status->bounds().y, 276.0f); // 300 - 24, hugs bottom
    EXPECT_FLOAT_EQ(status->bounds().h, 24.0f);
    EXPECT_FLOAT_EQ(side->bounds().x, 300.0f); // 400 - 100, hugs right
    EXPECT_FLOAT_EQ(side->bounds().w, 100.0f);

    // The fill region keeps a full `spacing` gap to every strip: top,
    // bottom and right alike.
    EXPECT_FLOAT_EQ(content->bounds().x, 0.0f);
    EXPECT_FLOAT_EQ(content->bounds().y, 38.0f);   // 30 + 8
    EXPECT_FLOAT_EQ(content->bounds().w, 292.0f);  // 400 - 100 - 8
    EXPECT_FLOAT_EQ(content->bounds().h, 230.0f);  // 300 - 30 - 24 - 2*8
    EXPECT_FLOAT_EQ(content->bounds().y - menu->bounds().bottom(), 8.0f);
    EXPECT_FLOAT_EQ(status->bounds().y - content->bounds().bottom(), 8.0f);
    EXPECT_FLOAT_EQ(side->bounds().x - content->bounds().right(), 8.0f);
}

// ---------------------------------------------------------------------------
// Structural changes after the first layout pass (add_child / add_owned /
// place / set_child_width) must not be silently ignored: the next draw has
// to relayout even when the container's bounds did not change.
// ---------------------------------------------------------------------------

TEST(StructuralChanges, AddChildAfterLayoutTriggersRelayout) {
    // FormLayout: add_row after the first layout picks up on the next draw.
    {
        WidgetRoot root;
        root.set_bounds(0, 0, 400, 300);
        auto* form = root.add_child<FormLayout>();
        form->set_bounds(0, 0, 400, 300);
        form->set_padding(0);
        form->set_label_width(100);
        form->add_row(std::make_unique<Label>("Name"),
                      std::make_unique<TextBox>());
        form->layout_children(); // first layout pass

        form->add_row(std::make_unique<Label>("Email"),
                      std::make_unique<TextBox>());
        ASSERT_EQ(form->row_count(), 2u);
        // The new widgets have no bounds until a relayout runs.
        EXPECT_FLOAT_EQ(form->children()[2]->bounds().w, 0.0f);

        draw_all(root); // next draw must pick up the structural change

        EXPECT_FLOAT_EQ(form->children()[2]->bounds().x, 0.0f);
        EXPECT_FLOAT_EQ(form->children()[2]->bounds().y, 42.0f); // 32 + 10
        EXPECT_FLOAT_EQ(form->children()[2]->bounds().w, 100.0f);
        EXPECT_FLOAT_EQ(form->children()[3]->bounds().x, 110.0f);
        EXPECT_FLOAT_EQ(form->children()[3]->bounds().w, 290.0f);
        EXPECT_FLOAT_EQ(form->children()[3]->bounds().h, 32.0f);
    }

    // GridLayout: add_child + place after the first layout re-divides tracks.
    {
        WidgetRoot root;
        root.set_bounds(0, 0, 400, 300);
        auto* grid = root.add_child<GridLayout>(1, 2);
        grid->set_bounds(0, 0, 400, 100);
        grid->set_padding(0);
        grid->set_spacing(0, 0);
        auto* a = grid->add_child<Label>("a");
        grid->layout_children();
        // Sanity: 2 equal tracks -> a sits in column 0 at half width.
        EXPECT_FLOAT_EQ(a->bounds().w, 200.0f);

        auto* b = grid->add_child<Label>("b");
        grid->place(b, 0, 1);
        draw_all(root);

        // b was picked up by the relayout and fills column 1.
        EXPECT_FLOAT_EQ(a->bounds().w, 200.0f);
        EXPECT_FLOAT_EQ(b->bounds().x, 200.0f);
        EXPECT_FLOAT_EQ(b->bounds().w, 200.0f);
        EXPECT_FLOAT_EQ(b->bounds().h, 100.0f);
    }

    // FlowLayout: add_child + set_child_width; no mutator forces a relayout
    // eagerly here, only the next draw does.
    {
        WidgetRoot root;
        root.set_bounds(0, 0, 400, 300);
        auto* flow = root.add_child<FlowLayout>();
        flow->set_bounds(0, 0, 400, 100);
        flow->set_padding(0);
        flow->set_spacing(0);
        auto* a = flow->add_child<Label>("a");
        a->set_bounds(0, 0, 100, 20);
        flow->layout_children();
        EXPECT_FLOAT_EQ(a->bounds().x, 0.0f);

        auto* b = flow->add_child<Label>("b");
        b->set_bounds(0, 0, 120, 20);
        flow->set_child_width(1, 120.0f);

        draw_all(root);

        EXPECT_FLOAT_EQ(b->bounds().x, 100.0f); // sits right after a
        EXPECT_FLOAT_EQ(b->bounds().w, 120.0f);
    }
}

// ---------------------------------------------------------------------------
// Hidden children are excluded from layout: later children close the gap
// instead of leaving a hole (draw/hit test already skip invisible children).
// ---------------------------------------------------------------------------

TEST(StructuralChanges, HiddenChildExcludedFromLayout) {
    // Stack: hiding the middle child lets later children close the gap.
    {
        Stack stack;
        stack.set_bounds(0, 0, 100, 200);
        stack.set_padding(0);
        stack.set_spacing(0);
        stack.set_child_extent(40);
        auto* a = stack.add_child<Label>("a");
        auto* b = stack.add_child<Label>("b");
        auto* c = stack.add_child<Label>("c");
        stack.layout_children();
        // Sanity: vertical stack with 40px extents -> a(0) b(40) c(80).
        EXPECT_FLOAT_EQ(a->bounds().y, 0.0f);
        EXPECT_FLOAT_EQ(b->bounds().y, 40.0f);
        EXPECT_FLOAT_EQ(c->bounds().y, 80.0f);

        b->visible = false;
        stack.layout_children();

        // c closes the gap: it sits directly below a.
        EXPECT_FLOAT_EQ(a->bounds().y, 0.0f);
        EXPECT_FLOAT_EQ(c->bounds().y, 40.0f);
    }

    // GridLayout: hiding the middle child leaves no hole; the children after
    // it take the freed cells.
    {
        GridLayout grid(2, 2);
        grid.set_bounds(0, 0, 200, 100);
        grid.set_padding(0);
        grid.set_spacing(0, 0);
        auto* a = grid.add_child<Label>("a");
        auto* b = grid.add_child<Label>("b");
        auto* c = grid.add_child<Label>("c");
        auto* d = grid.add_child<Label>("d");
        grid.layout_children();
        // Sanity: row-major 2x2 pack puts c on the second row (0, 50).
        EXPECT_FLOAT_EQ(c->bounds().x, 0.0f);
        EXPECT_FLOAT_EQ(c->bounds().y, 50.0f);

        b->visible = false;
        grid.layout_children();

        // a keeps (0,0); c and d close the gap left by the hidden b.
        EXPECT_FLOAT_EQ(a->bounds().x, 0.0f);
        EXPECT_FLOAT_EQ(a->bounds().y, 0.0f);
        EXPECT_FLOAT_EQ(c->bounds().x, 100.0f);
        EXPECT_FLOAT_EQ(c->bounds().y, 0.0f);
        EXPECT_FLOAT_EQ(d->bounds().x, 0.0f);
        EXPECT_FLOAT_EQ(d->bounds().y, 50.0f);
        EXPECT_FLOAT_EQ(c->bounds().w, 100.0f);
        EXPECT_FLOAT_EQ(d->bounds().h, 50.0f);
    }

    // FlowLayout: same exclusion — the hidden child consumes no space.
    {
        FlowLayout flow;
        flow.set_bounds(0, 0, 200, 100);
        flow.set_padding(0);
        flow.set_spacing(0);
        auto* a = flow.add_child<Label>("a");
        a->set_bounds(0, 0, 60, 20);
        auto* b = flow.add_child<Label>("b");
        b->set_bounds(0, 0, 60, 20);
        auto* c = flow.add_child<Label>("c");
        c->set_bounds(0, 0, 60, 20);
        flow.layout_children();
        EXPECT_FLOAT_EQ(c->bounds().x, 120.0f); // sanity: all on one row

        b->visible = false;
        flow.layout_children();

        // a then c sit flush; no gap where b used to be.
        EXPECT_FLOAT_EQ(a->bounds().x, 0.0f);
        EXPECT_FLOAT_EQ(c->bounds().x, 60.0f);
    }
}

// ---------------------------------------------------------------------------
// Regression: minimum extents must hold on every layout path (even split,
// surplus, shrink) while sizes stay non-negative and the sum never exceeds
// the available space. A 200px floor inside a 100px pane (avail = 92 after
// the 8px handle) overflows: the floors are squeezed proportionally instead
// of overflowing the pane (which used to push handles outside the bounds).
// ---------------------------------------------------------------------------

TEST(SplitPane, MinBeyondAvailableSpaceStaysNonNegativeAndFits) {
    SplitPane pane;
    pane.set_bounds(0, 0, 100, 100);
    auto* a = pane.add_child<Label>("a");
    auto* b = pane.add_child<Label>("b");
    pane.set_min_extent(0, 200.0f);
    pane.set_collapsible(0, false);
    pane.layout_children();

    const float avail = 100.0f - 8.0f; // handle width
    ASSERT_EQ(pane.sizes().size(), 2u);
    float sum = 0.0f;
    for (float s : pane.sizes()) {
        EXPECT_GE(s, 0.0f);
        sum += s;
    }
    EXPECT_LE(sum, avail + 1e-3f);
    // min 200 > avail: the floored pane keeps a non-negative squeezed share.
    EXPECT_GE(pane.sizes()[0], 0.0f);
    EXPECT_FLOAT_EQ(pane.sizes()[0], avail);
    EXPECT_FLOAT_EQ(pane.sizes()[1], 0.0f);
    EXPECT_GE(a->bounds().w, 0.0f);
    EXPECT_GE(b->bounds().w, 0.0f);

    // Feasible-min companion: with room to spare the floor is honored
    // exactly and the sibling absorbs the remainder.
    SplitPane big;
    big.set_bounds(0, 0, 200, 100);
    big.add_child<Label>("a");
    big.add_child<Label>("b");
    big.set_min_extent(0, 150.0f);
    big.set_collapsible(0, false);
    big.layout_children();
    EXPECT_FLOAT_EQ(big.sizes()[0], 150.0f);
    EXPECT_FLOAT_EQ(big.sizes()[1], 42.0f); // 192 - 150
}

// ---------------------------------------------------------------------------
// Regression: dragging the handle of a pane whose minimum overflowed the
// available space must never drive either side negative (the old unclamped
// lo could exceed pair_total - min(i+1), making the sibling's extent — and
// its hit area — permanently negative).
// ---------------------------------------------------------------------------

TEST(SplitPane, DragToExtremeWithOverflowingMinNeverGoesNegative) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* pane = root.add_child<SplitPane>();
    pane->set_bounds(0, 0, 100, 100);
    pane->add_child<Label>("a");
    pane->add_child<Label>("b");
    pane->set_min_extent(0, 200.0f);
    pane->set_collapsible(0, false);
    pane->layout_children();
    // Squeezed layout: a takes the full 92px, the handle sits at [92, 100].
    ASSERT_FLOAT_EQ(pane->sizes()[0], 92.0f);

    // Grab the handle and drag it as far left as possible.
    root.dispatch_mouse(mouse(MouseEventType::Down, 96, 50));
    root.dispatch_mouse(mouse(MouseEventType::Move, 0, 50));
    root.dispatch_mouse(mouse(MouseEventType::Up, 0, 50));

    for (float s : pane->sizes()) EXPECT_GE(s, 0.0f);
    EXPECT_GE(pane->children()[0]->bounds().w, 0.0f);
    EXPECT_GE(pane->children()[1]->bounds().w, 0.0f);
    // Both children remain hittable through the normal hit test.
    EXPECT_TRUE(pane->children()[0]->hit_test({10.0f, 50.0f}));
    // The floored pane holds at least its (squeezed) extent.
    EXPECT_FLOAT_EQ(pane->sizes()[0], 92.0f);
}

// ---------------------------------------------------------------------------
// Regression: after set_sizes on an over-wide request with an overflowing
// min, the handle must land INSIDE the pane bounds so a grab point exists
// (x=99 of a 100px pane must start a drag).
// ---------------------------------------------------------------------------

TEST(SplitPane, HandleStaysGrabableAfterOversizedSetSizes) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* pane = root.add_child<SplitPane>();
    pane->set_bounds(0, 0, 100, 100);
    pane->add_child<Label>("a");
    pane->add_child<Label>("b");
    pane->set_min_extent(0, 200.0f);
    pane->set_collapsible(0, false);
    pane->set_sizes({200.0f, 0.0f});

    // Sizes squeezed into the pane; nothing negative, nothing overflowing.
    ASSERT_EQ(pane->sizes().size(), 2u);
    float sum = 0.0f;
    for (float s : pane->sizes()) {
        EXPECT_GE(s, 0.0f);
        sum += s;
    }
    EXPECT_LE(sum, 92.0f + 1e-3f);

    // The handle (now at x ~= 92) must be grabbable at x=99: a Down there
    // starts a drag, which the resize cursor reports.
    EXPECT_EQ(pane->cursor_hint(), CursorHint::Arrow);
    root.dispatch_mouse(mouse(MouseEventType::Down, 99, 50));
    EXPECT_EQ(pane->cursor_hint(), CursorHint::ResizeEW);
    root.dispatch_mouse(mouse(MouseEventType::Up, 99, 50));
    EXPECT_EQ(pane->cursor_hint(), CursorHint::Arrow);
}

// ---------------------------------------------------------------------------
// Regression: set_min_extent must trigger a relayout by itself (same eager
// contract as set_collapsible), without any bounds change in between.
// ---------------------------------------------------------------------------

TEST(SplitPane, SetMinExtentRelayoutsImmediately) {
    SplitPane pane;
    pane.set_bounds(0, 0, 200, 100);
    pane.add_child<Label>("a");
    pane.add_child<Label>("b");
    pane.layout_children(); // even 96/96 split
    pane.set_collapsible(0, false); // floor active, but min is still 0
    ASSERT_FLOAT_EQ(pane.children()[0]->bounds().w, 96.0f);

    // Bounds unchanged: the new min must re-divide the panes right away.
    pane.set_min_extent(0, 150.0f);

    EXPECT_FLOAT_EQ(pane.sizes()[0], 150.0f);
    EXPECT_FLOAT_EQ(pane.sizes()[1], 42.0f);
    EXPECT_FLOAT_EQ(pane.children()[0]->bounds().w, 150.0f);
    EXPECT_FLOAT_EQ(pane.children()[1]->bounds().x, 158.0f); // 150 + handle
    EXPECT_FLOAT_EQ(pane.children()[1]->bounds().w, 42.0f);
}

// ---------------------------------------------------------------------------
// Regression: SplitPane::set_sizes must apply immediately even when the
// bounds did not change since the last layout.
// ---------------------------------------------------------------------------

TEST(SplitPane, SetSizesAfterLayoutAppliesImmediately) {
    SplitPane pane;
    pane.set_bounds(0, 0, 200, 100);
    pane.add_child<Label>("a");
    pane.add_child<Label>("b");
    pane.layout_children(); // first layout: even 96/96 split
    ASSERT_EQ(pane.sizes().size(), 2u);
    EXPECT_FLOAT_EQ(pane.sizes()[0], 96.0f);

    // Bounds unchanged: set_sizes must still take effect right away.
    pane.set_sizes({60.0f, 132.0f});

    EXPECT_FLOAT_EQ(pane.children()[0]->bounds().w, 60.0f);
    EXPECT_FLOAT_EQ(pane.children()[1]->bounds().x, 68.0f);
    EXPECT_FLOAT_EQ(pane.children()[1]->bounds().w, 132.0f);
    // sizes() and the rendered bounds agree.
    EXPECT_FLOAT_EQ(pane.sizes()[0], 60.0f);
    EXPECT_FLOAT_EQ(pane.sizes()[1], 132.0f);
    EXPECT_FLOAT_EQ(pane.children()[0]->bounds().w, pane.sizes()[0]);
    EXPECT_FLOAT_EQ(pane.children()[1]->bounds().w, pane.sizes()[1]);
}

// ---------------------------------------------------------------------------
// Regression (audit probes P1/P9): `visible` is a raw field with no change
// hook, so flipping a child's visibility used to leave the cached layout
// stale until an unrelated bounds/structural change forced a relayout —
// hidden children left dead holes (GridLayout, probe P1) / dead bands
// (DockPanel, probe P9). The five cached-layout containers now compare the
// live child visibility mask on every relayout_if_needed (i.e. every draw)
// and relayout on any flip. None of these tests call layout_children
// manually: the draw pass alone must pick the change up.
// ---------------------------------------------------------------------------

TEST(VisibilityInvalidation, GridLayoutHideMiddleChildClosesGapOnDraw) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* grid = root.add_child<GridLayout>(3, 1);
    grid->set_bounds(0, 0, 100, 120);
    grid->set_padding(0);
    grid->set_spacing(0, 0);
    auto* a = grid->add_child<Label>("a");
    auto* b = grid->add_child<Label>("b");
    auto* c = grid->add_child<Label>("c");
    draw_all(root); // first pass: three 40px rows -> a(0) b(40) c(80)
    ASSERT_FLOAT_EQ(a->bounds().y, 0.0f);
    ASSERT_FLOAT_EQ(b->bounds().y, 40.0f);
    ASSERT_FLOAT_EQ(c->bounds().y, 80.0f);

    // Raw field flip, no manual layout_children (probe P1 scenario).
    b->visible = false;
    draw_all(root);

    // The hidden child must not leave a dead hole: c moves up into its row.
    EXPECT_FLOAT_EQ(a->bounds().y, 0.0f);
    EXPECT_FLOAT_EQ(c->bounds().y, 40.0f);

    // Re-showing restores the three-child arrangement on the next draw.
    b->visible = true;
    draw_all(root);
    EXPECT_FLOAT_EQ(a->bounds().y, 0.0f);
    EXPECT_FLOAT_EQ(b->bounds().y, 40.0f);
    EXPECT_FLOAT_EQ(c->bounds().y, 80.0f);
}

TEST(VisibilityInvalidation, DockPanelHideStatusBarExtendsMainOnDraw) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* dock = root.add_child<DockPanel>();
    dock->set_bounds(0, 0, 400, 300);
    auto* status = dock->add_child<Label>("status");
    auto* main = dock->add_child<Label>("main"); // last child -> fills
    dock->set_dock(status, DockPanel::Dock::Bottom);
    dock->set_dock_extent(status, 24.0f);
    draw_all(root);
    ASSERT_FLOAT_EQ(status->bounds().y, 276.0f);
    ASSERT_FLOAT_EQ(status->bounds().h, 24.0f);
    ASSERT_FLOAT_EQ(main->bounds().h, 276.0f);

    // Raw field flip (probe P9 scenario): hiding the 24px strip must let
    // the fill child eat the released band on the next draw — no dead band.
    status->visible = false;
    draw_all(root);
    EXPECT_FLOAT_EQ(main->bounds().y, 0.0f);
    EXPECT_FLOAT_EQ(main->bounds().h, 300.0f);

    // Re-showing restores the strip and shrinks main back.
    status->visible = true;
    draw_all(root);
    EXPECT_FLOAT_EQ(status->bounds().y, 276.0f);
    EXPECT_FLOAT_EQ(main->bounds().h, 276.0f);
}

TEST(VisibilityInvalidation, FlowLayoutHideChildClosesGapOnDraw) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* flow = root.add_child<FlowLayout>();
    flow->set_bounds(0, 0, 200, 100);
    flow->set_padding(0);
    flow->set_spacing(0);
    auto* a = flow->add_child<Label>("a");
    a->set_bounds(0, 0, 60, 20);
    auto* b = flow->add_child<Label>("b");
    b->set_bounds(0, 0, 60, 20);
    auto* c = flow->add_child<Label>("c");
    c->set_bounds(0, 0, 60, 20);
    draw_all(root);
    ASSERT_FLOAT_EQ(a->bounds().x, 0.0f);
    ASSERT_FLOAT_EQ(b->bounds().x, 60.0f);
    ASSERT_FLOAT_EQ(c->bounds().x, 120.0f);

    b->visible = false;
    draw_all(root);
    // The hidden child consumes no space: c closes the gap left behind.
    EXPECT_FLOAT_EQ(a->bounds().x, 0.0f);
    EXPECT_FLOAT_EQ(c->bounds().x, 60.0f);

    b->visible = true;
    draw_all(root);
    EXPECT_FLOAT_EQ(b->bounds().x, 60.0f);
    EXPECT_FLOAT_EQ(c->bounds().x, 120.0f);
}

TEST(VisibilityInvalidation, FormLayoutHideRowClosesGapOnDraw) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* form = root.add_child<FormLayout>();
    form->set_bounds(0, 0, 400, 200);
    form->set_padding(0);
    form->set_label_width(100);
    form->add_row(std::make_unique<Label>("Name"),
                  std::make_unique<TextBox>());
    form->add_row(std::make_unique<Label>("Email"),
                  std::make_unique<TextBox>());
    form->add_row(std::make_unique<Label>("Phone"),
                  std::make_unique<TextBox>());
    draw_all(root);
    auto* mid_label = form->children()[2].get(); // row 1's label
    auto* last_label = form->children()[4].get(); // row 2's label
    ASSERT_FLOAT_EQ(mid_label->bounds().y, 42.0f);  // 32 + 10 spacing
    ASSERT_FLOAT_EQ(last_label->bounds().y, 84.0f); // two rows down

    // Hiding either half of a row drops the whole row: row 2 moves up.
    mid_label->visible = false;
    draw_all(root);
    EXPECT_FLOAT_EQ(last_label->bounds().y, 42.0f);

    mid_label->visible = true;
    draw_all(root);
    EXPECT_FLOAT_EQ(mid_label->bounds().y, 42.0f);
    EXPECT_FLOAT_EQ(last_label->bounds().y, 84.0f);
}

TEST(VisibilityInvalidation, AnchorLayoutReshowAfterHiddenResizeRelayouts) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* anchors = root.add_child<AnchorLayout>();
    anchors->set_bounds(0, 0, 200, 100);
    auto* fill = anchors->add_child<Label>("fill");
    fill->set_bounds(0, 0, 50, 20);
    anchors->set_anchor(fill, AnchorSpec{.stretch_x = true});
    draw_all(root);
    ASSERT_FLOAT_EQ(fill->bounds().w, 200.0f);

    // Hide, resize while hidden (the skipped child keeps its stale stretch
    // width), then re-show: the re-show must relayout instead of keeping
    // the pre-hide width — the bounds check alone cannot catch it because
    // the resize pass already consumed the bounds change while the child
    // was hidden.
    fill->visible = false;
    draw_all(root);
    anchors->set_bounds(0, 0, 300, 100);
    draw_all(root);
    fill->visible = true;
    draw_all(root);
    EXPECT_FLOAT_EQ(fill->bounds().w, 300.0f);
}

TEST(VisibilityInvalidation, DrawDoesNotRelayoutWhenVisibilityUnchanged) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* grid = root.add_child<GridLayout>(1, 2);
    grid->set_bounds(0, 0, 200, 40);
    grid->set_padding(0);
    grid->set_spacing(0, 0);
    auto* a = grid->add_child<Label>("a");
    grid->add_child<Label>("b");
    draw_all(root);
    ASSERT_FLOAT_EQ(a->bounds().x, 0.0f);

    // App-side manual nudge with visibility and container bounds unchanged:
    // the cached layout stays valid, so the next draw must NOT relayout and
    // snap the child back (no extra relayouts when nothing changed).
    a->set_bounds(7.0f, 0.0f, 100.0f, 40.0f);
    draw_all(root);
    EXPECT_FLOAT_EQ(a->bounds().x, 7.0f);
    EXPECT_FLOAT_EQ(a->bounds().w, 100.0f);
}