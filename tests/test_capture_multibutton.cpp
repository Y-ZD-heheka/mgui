// Per-button capture bookkeeping: an interleaved right-button press during a
// left drag must not clobber the left capture.
//
// dispatch_mouse used to keep no record of WHICH button owned capture_: any
// Down overwrote it (the context-menu routing assigned capture_ = raw
// unconditionally; the generic Down path re-assigned or cleared it, even on
// empty space) and any Up cleared it. A right-click during a left drag on a
// Slider/SplitPane/Button therefore destroyed the left capture before the
// left release arrived: the captured widget never saw its own Up, its drag
// state (Slider::dragging_, SplitPane::dragging_handle_, Button::pressing_)
// stayed stuck, and later button-less hover moves over the stuck widget kept
// driving it -- phantom input. The fix records the capturing button and lets
// only that button's Down/Up touch the capture.
//
// Regression note: the left release below is placed OFF the captured widget
// on purpose. A release landing on the widget itself is delivered by the
// plain hit-test path (target = raw) even with the broken routing, which
// would rescue the stuck state and hide the bug; the off-widget release is
// where the pre-fix phantom input shows.
//
// "Button-less" moves keep the default Left button: the event stream cannot
// distinguish them from a left-held move (same convention as
// test_up_redirect.cpp); the drag-state assertions do not rely on the
// difference.
#include "mgui/widgets/components.hpp"
#include "mgui/widgets/controls.hpp"
#include "mgui/widgets/context_menu.hpp"
#include "mgui/widgets/layouts.hpp"

#include <gtest/gtest.h>

#include <vector>

using namespace mgui;
using namespace mgui::widgets;

namespace {

MouseEvent mouse(MouseEventType type, float x, float y,
                 MouseButton button = MouseButton::Left) {
    MouseEvent ev;
    ev.type = type;
    ev.button = button;
    ev.pos = {x, y};
    return ev;
}

} // namespace

// ---------------------------------------------------------------------------
// (1) Phantom-input regression: left-drag a slider, interleave a right-click
// on empty space, release the left button off the slider -- the slider must
// end its drag on its own Up, and later button-less moves must not drive it.
// ---------------------------------------------------------------------------

TEST(CaptureMultibuttonTest, SliderLeftDragPhantomInputAfterRightClick) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);

    // Slider (20,60,160,20): value == (x-20)/160 across the track.
    auto* slider = root.add_child<Slider>(0.0f, nullptr);
    slider->set_bounds(20, 60, 160, 20);

    // Left press + drag: the slider captures and follows (0.5 -> 0.75).
    ASSERT_TRUE(root.dispatch_mouse(mouse(MouseEventType::Down, 100, 70)));
    ASSERT_NEAR(slider->value(), 0.5f, 0.001f);
    root.dispatch_mouse(mouse(MouseEventType::Move, 140, 70));
    ASSERT_NEAR(slider->value(), 0.75f, 0.001f);

    // Right-click on empty space (300,300) mid-drag: no context menu is
    // attached anywhere, so nothing may open; the left capture must survive
    // (pre-fix the generic Down path cleared it here).
    root.dispatch_mouse(
        mouse(MouseEventType::Down, 300, 300, MouseButton::Right));
    root.dispatch_mouse(
        mouse(MouseEventType::Up, 300, 300, MouseButton::Right));

    // The left drag is still alive: a further left move drives the slider
    // (the right Up is not a left release -- 0.25 at x=60).
    root.dispatch_mouse(mouse(MouseEventType::Move, 60, 70));
    ASSERT_NEAR(slider->value(), 0.25f, 0.001f);

    // Left release OFF the slider (see file-header note): capture must
    // route it to the slider so dragging_ clears on the widget's own Up.
    root.dispatch_mouse(mouse(MouseEventType::Up, 300, 300));

    // Button-less move over the slider: pre-fix the stuck dragging_ made
    // this phantom-move rewrite the value (0.75 at x=140); it must hold.
    root.dispatch_mouse(mouse(MouseEventType::Move, 140, 70));
    EXPECT_NEAR(slider->value(), 0.25f, 0.001f)
        << "phantom input: slider still dragging after its own Up";

    // A fresh drag works again (drag state fully released).
    root.dispatch_mouse(mouse(MouseEventType::Down, 60, 70));
    root.dispatch_mouse(mouse(MouseEventType::Move, 140, 70));
    EXPECT_NEAR(slider->value(), 0.75f, 0.001f);
    root.dispatch_mouse(mouse(MouseEventType::Up, 140, 70));
}

// ---------------------------------------------------------------------------
// (2) SplitPane, same family: left-drag the handle, interleave a right-click
// on empty space, release off the pane -- no phantom resize on later
// button-less moves.
//
// Note: SplitPane::on_mouse clears dragging_handle_ on ANY Up (layouts.cpp
// is outside this work package's scope), so the handle drag here ends at the
// first Up regardless of button. The acceptance property -- the drag state
// is released before the button-less move, so nothing phantom-resizes --
// holds either way.
// ---------------------------------------------------------------------------

TEST(CaptureMultibuttonTest,
     SplitPaneHandleDragNoPhantomResizeAfterRightClick) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);

    // Pane (0,0,200,100), even split 96/96 (handle 8px wide at x 96..104).
    auto* pane = root.add_child<SplitPane>();
    pane->set_bounds(0, 0, 200, 100);
    pane->add_child<Label>("a");
    pane->add_child<Label>("b");
    pane->layout_children();
    ASSERT_FLOAT_EQ(pane->sizes()[0], 96.0f);

    // Grab the handle and resize to 146/46: the pane captures the drag.
    ASSERT_TRUE(root.dispatch_mouse(mouse(MouseEventType::Down, 100, 50)));
    root.dispatch_mouse(mouse(MouseEventType::Move, 150, 50));
    const std::vector<float> after_drag = pane->sizes();
    ASSERT_FLOAT_EQ(after_drag[0], 146.0f);
    ASSERT_FLOAT_EQ(after_drag[1], 46.0f);

    // Right-click on empty space mid-drag, then the left release off the
    // pane (see file-header note).
    root.dispatch_mouse(
        mouse(MouseEventType::Down, 300, 250, MouseButton::Right));
    root.dispatch_mouse(
        mouse(MouseEventType::Up, 300, 250, MouseButton::Right));
    root.dispatch_mouse(mouse(MouseEventType::Up, 300, 250));

    // Button-less move over the handle band: pre-fix dragging_handle_ was
    // stuck and this recomputed the extent from the stale grab (116 at
    // x=120); the sizes must not move.
    root.dispatch_mouse(mouse(MouseEventType::Move, 120, 50));
    EXPECT_FLOAT_EQ(pane->sizes()[0], after_drag[0])
        << "phantom resize: SplitPane still dragging the handle";
    EXPECT_FLOAT_EQ(pane->sizes()[1], after_drag[1]);
}

// ---------------------------------------------------------------------------
// (3) Routing preserved: a pure right-click (no capture in flight) on a
// widget with an attached ContextMenu still opens it and is consumed (the
// da8bfa9 routing); the trailing right release leaves the menu open.
// ---------------------------------------------------------------------------

TEST(CaptureMultibuttonTest, PureRightDownStillOpensAttachedContextMenu) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);

    auto* menu = root.add_child<ContextMenu>();
    int hits = 0;
    menu->set_items({{"Act", [&hits] { hits++; }}});

    auto* host = root.add_child<Widget>();
    host->set_bounds(0, 0, 400, 300);
    host->set_context_menu(menu);

    EXPECT_TRUE(root.dispatch_mouse(
        mouse(MouseEventType::Down, 100, 80, MouseButton::Right)));
    EXPECT_TRUE(menu->is_open());
    EXPECT_EQ(hits, 0);
    // Plenty of room: the popup origin is exactly the click point (no draw
    // pass needed -- same assertion pattern as the integration test).
    const RectF pb = menu->popup_bounds();
    EXPECT_FLOAT_EQ(pb.x, 100.0f);
    EXPECT_FLOAT_EQ(pb.y, 80.0f);

    // The trailing right release ends the right-owned capture; ContextMenu
    // ignores Ups, so the menu stays open.
    root.dispatch_mouse(mouse(MouseEventType::Up, 100, 80, MouseButton::Right));
    EXPECT_TRUE(menu->is_open());
}

// ---------------------------------------------------------------------------
// (4) Right-click on empty space during a left drag: opens no menu (none is
// attached to anything) and -- unlike pre-fix -- does not clear the capture.
// Proven end-to-end: the left release off the slider ends the drag, and a
// later button-less move does not drive it.
// ---------------------------------------------------------------------------

TEST(CaptureMultibuttonTest,
     RightDownOnEmptyDuringLeftDragOpensNothingKeepsCapture) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);

    // A menu exists in the tree but is attached to nothing, and the slider
    // has none either: a right-click on empty space hits no widget, so the
    // routing (which walks up from the hit widget) can find no menu.
    auto* menu = root.add_child<ContextMenu>();
    menu->set_items({{"Act", [] {}}});

    auto* slider = root.add_child<Slider>(0.0f, nullptr);
    slider->set_bounds(20, 60, 160, 20);

    // Left drag in progress: capture on the slider (value 0.5 at x=100).
    ASSERT_TRUE(root.dispatch_mouse(mouse(MouseEventType::Down, 100, 70)));
    ASSERT_NEAR(slider->value(), 0.5f, 0.001f);

    // Right-click on empty space: no menu may open, before or after its Up.
    root.dispatch_mouse(
        mouse(MouseEventType::Down, 350, 350, MouseButton::Right));
    EXPECT_FALSE(menu->is_open());
    root.dispatch_mouse(
        mouse(MouseEventType::Up, 350, 350, MouseButton::Right));
    EXPECT_FALSE(menu->is_open());

    // Left release off the slider: with the capture intact (post-fix) the
    // slider receives its own Up and ends the drag. Pre-fix the right-click
    // had already cleared the capture, the slider never saw the release,
    // and the stuck dragging_ turned the next move into phantom input.
    root.dispatch_mouse(mouse(MouseEventType::Up, 350, 350));

    root.dispatch_mouse(mouse(MouseEventType::Move, 60, 70));
    EXPECT_NEAR(slider->value(), 0.5f, 0.001f)
        << "phantom input: capture was stolen by the right-click";

    // A fresh drag still works.
    root.dispatch_mouse(mouse(MouseEventType::Down, 140, 70));
    EXPECT_NEAR(slider->value(), 0.75f, 0.001f);
    root.dispatch_mouse(mouse(MouseEventType::Up, 140, 70));
}

// ---------------------------------------------------------------------------
// (5) Fix-description parenthetical: a right-click on a ContextMenu host
// during a left drag opens the menu (routing preserved) but does not steal
// the capture -- the left drag keeps being driven.
//
// The right-click lands on a DIFFERENT widget than the captured slider:
// pre-fix the routing re-assigned capture_ to that host, so the next move
// went to the host and the slider froze. (The open menu covers the client
// as a click-catcher, which would mask the stuck state afterwards -- hence
// the mid-drag move assertion as the discriminator.)
// ---------------------------------------------------------------------------

TEST(CaptureMultibuttonTest,
     RightDownOnMenuHostDuringLeftDragOpensMenuWithoutStealingCapture) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);

    auto* menu = root.add_child<ContextMenu>();
    menu->set_items({{"Act", [] {}}});

    // Host with the menu, away from the slider.
    auto* host = root.add_child<Widget>();
    host->set_bounds(220, 200, 120, 120);
    host->set_context_menu(menu);

    auto* slider = root.add_child<Slider>(0.0f, nullptr);
    slider->set_bounds(20, 60, 160, 20);

    // Left drag in progress (0.5 at x=100).
    ASSERT_TRUE(root.dispatch_mouse(mouse(MouseEventType::Down, 100, 70)));
    ASSERT_NEAR(slider->value(), 0.5f, 0.001f);

    // Right-click on the host mid-drag: the menu opens and the event is
    // consumed, but the left capture must stay on the slider.
    ASSERT_TRUE(root.dispatch_mouse(
        mouse(MouseEventType::Down, 280, 260, MouseButton::Right)));
    EXPECT_TRUE(menu->is_open());

    // The left drag continues: a move over the slider still drives it
    // (0.75 at x=140). Pre-fix the capture had moved to the host, so this
    // move went nowhere and the value froze.
    root.dispatch_mouse(mouse(MouseEventType::Move, 140, 70));
    EXPECT_NEAR(slider->value(), 0.75f, 0.001f)
        << "right-click on a menu host stole the left capture";

    // Complete the gesture: right Up (the menu ignores Ups, stays open),
    // then the left release ends the drag; a button-less move over the
    // (now click-catching) menu no longer moves the slider.
    root.dispatch_mouse(
        mouse(MouseEventType::Up, 280, 260, MouseButton::Right));
    EXPECT_TRUE(menu->is_open());
    root.dispatch_mouse(mouse(MouseEventType::Up, 140, 70));
    root.dispatch_mouse(mouse(MouseEventType::Move, 60, 70));
    EXPECT_NEAR(slider->value(), 0.75f, 0.001f);
}