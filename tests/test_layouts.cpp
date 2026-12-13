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