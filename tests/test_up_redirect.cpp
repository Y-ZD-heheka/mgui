// Up-event redirect to an unrelated overlay must not strand the capture
// widget mid-drag.
//
// dispatch_mouse routes an Up that lands on a visible overlay the capture
// widget is not part of to that overlay (press on a combo, release over its
// freshly opened dropdown row). Before the fix the capture widget never saw
// the Up at all: Slider::dragging_, SplitPane::dragging_handle_ and
// Button::pressing_ stayed stuck, so later button-less moves over the
// capture widget drove it anyway (phantom input) and the button kept its
// pressed visual. The fix bubbles the Up through the capture chain first,
// then still delivers it to the overlay.
//
// Note on scene construction: the outside-click close loop (widgets.cpp
// dispatch_mouse) closes an open ComboBox/MenuBar on any non-Move event
// outside it, so "popup open, then Down on the slider" cannot keep the
// popup alive -- the slider's own Down closes it. The phantom state is
// therefore reproduced by starting the drag first and opening the popup
// mid-drag (programmatic open, the established test pattern from
// HiddenAncestorOverlayTest), which leaves capture_ on the slider while a
// visible overlay sits under the release point.
#include "mgui/widgets/components.hpp"
#include "mgui/widgets/controls.hpp"
#include "mgui/widgets/layouts.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <vector>

using namespace mgui;
using namespace mgui::widgets;

namespace {

// Baked once per process; glyph metrics are stable.
const render::FontAtlas& atlas() {
    static render::FontAtlas a;
    static bool baked = false;
    if (!baked) {
        baked = a.bake(L"Segoe UI", 18);
    }
    return a;
}

void draw_all(WidgetRoot& root) {
    render::Frame frame;
    render::RenderContext rc(atlas());
    root.set_bounds(0, 0, 800, 600);
    rc.begin_frame(frame, 800, 600);
    root.draw_tree(rc, Theme{}, false);
    rc.end_frame();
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
// (1) Phantom-input regression: capture on a slider, popup opened mid-drag,
// release over the popup (redirected) -- the slider must not keep dragging.
// ---------------------------------------------------------------------------

TEST(UpRedirectTest, PhantomInputAfterRedirectedUp) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);

    // Combo header (20,20,160,30); once opened its popup hangs below at
    // abs (20, 54, w, 3*28+8) = y 54..146 -- overlapping the slider below.
    const std::vector<std::string> items{"alpha", "beta", "gamma"};
    size_t picked = 99;
    auto* combo = root.add_child<ComboBox>(
        items, [&](size_t i, const std::string&) { picked = i; });
    combo->set_bounds(20, 20, 160, 30);

    // Slider directly under the popup band: (20,60,160,20).
    auto* slider = root.add_child<Slider>(0.0f, nullptr);
    slider->set_bounds(20, 60, 160, 20);

    // Drag the slider: Down captures it (value 0.5 at x=100).
    root.dispatch_mouse(mouse(MouseEventType::Down, 100, 70));
    ASSERT_NEAR(slider->value(), 0.5f, 0.001f);

    // The popup opens mid-drag (see file-header note on why it cannot be
    // open before the Down) and is laid out by the next draw.
    combo->open(true);
    ASSERT_TRUE(combo->is_open());
    draw_all(root);

    // Move into the popup band: the capture keeps driving the slider
    // (x=140 -> 0.75).
    root.dispatch_mouse(mouse(MouseEventType::Move, 140, 90));
    ASSERT_NEAR(slider->value(), 0.75f, 0.001f);

    // Release over the popup (redirected off the capture): the popup row
    // must still consume it (row 1 = "beta"), AND the slider must clear
    // its drag state.
    root.dispatch_mouse(mouse(MouseEventType::Up, 140, 90));
    EXPECT_EQ(picked, 1u) << "popup row must still consume the redirected Up";
    EXPECT_EQ(combo->value(), "beta");
    EXPECT_FALSE(combo->is_open());
    EXPECT_NEAR(slider->value(), 0.75f, 0.001f);

    // Button-less move over the slider: with the stuck dragging_ (pre-fix)
    // this drove set_from_x and changed the value (phantom input, 0.25 at
    // x=60); the value must stay put.
    root.dispatch_mouse(mouse(MouseEventType::Move, 60, 70));
    EXPECT_NEAR(slider->value(), 0.75f, 0.001f)
        << "phantom input: slider still dragging after redirected Up";

    // And a fresh drag must work again (drag state fully released).
    root.dispatch_mouse(mouse(MouseEventType::Down, 60, 70));
    EXPECT_NEAR(slider->value(), 0.25f, 0.001f);
}

// ---------------------------------------------------------------------------
// (2) Slider drag semantics without any overlay: unchanged.
// ---------------------------------------------------------------------------

TEST(UpRedirectTest, SliderDragWithoutOverlayUnchanged) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* slider = root.add_child<Slider>(0.0f, nullptr);
    slider->set_bounds(20, 20, 160, 20);

    root.dispatch_mouse(mouse(MouseEventType::Down, 60, 30));
    EXPECT_NEAR(slider->value(), 0.25f, 0.001f);
    root.dispatch_mouse(mouse(MouseEventType::Move, 140, 30));
    EXPECT_NEAR(slider->value(), 0.75f, 0.001f);
    root.dispatch_mouse(mouse(MouseEventType::Up, 140, 30));

    // After the release, button-less moves must not move the value.
    root.dispatch_mouse(mouse(MouseEventType::Move, 40, 30));
    EXPECT_NEAR(slider->value(), 0.75f, 0.001f);

    // A new drag still works.
    root.dispatch_mouse(mouse(MouseEventType::Down, 40, 30));
    EXPECT_NEAR(slider->value(), 0.125f, 0.001f);
    root.dispatch_mouse(mouse(MouseEventType::Up, 40, 30));
}

// ---------------------------------------------------------------------------
// (3) Intent scenario preserved: press on the combo header, release over its
// own popup row -- the row consumes the Up and selects (the redirect path
// must not change who ends up picking).
// ---------------------------------------------------------------------------

TEST(UpRedirectTest, ComboHeaderPressPopupRowReleaseSelects) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    size_t picked = 99;
    const std::vector<std::string> items{"alpha", "beta", "gamma"};
    auto* combo = root.add_child<ComboBox>(
        items, [&](size_t i, const std::string&) { picked = i; });
    combo->set_bounds(20, 20, 160, 30);

    // Press on the closed header: opens the popup, capture = combo.
    root.dispatch_mouse(mouse(MouseEventType::Down, 100, 35));
    ASSERT_TRUE(combo->is_open());

    // Draw lays out the popup, then release over the second row.
    draw_all(root);
    const float row_y = 20 + 30 + 4 + ComboBox::kRowHeight * 1.5f;
    root.dispatch_mouse(mouse(MouseEventType::Up, 100, row_y));
    EXPECT_EQ(picked, 1u);
    EXPECT_EQ(combo->value(), "beta");
    EXPECT_FALSE(combo->is_open());
}

// ---------------------------------------------------------------------------
// (4) SplitPane sibling guard: dragging the handle and releasing over an
// unrelated overlay must clear dragging_handle_ -- no phantom resize on
// later button-less moves.
// ---------------------------------------------------------------------------

TEST(UpRedirectTest, SplitPaneHandleRedirectedUpStopsDrag) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);

    // Pane (0,0,200,100), even split 96/96, handle 0 at x 96..104.
    auto* pane = root.add_child<SplitPane>();
    pane->set_bounds(0, 0, 200, 100);
    pane->add_child<Label>("a");
    pane->add_child<Label>("b");
    pane->layout_children();
    ASSERT_FLOAT_EQ(pane->sizes()[0], 96.0f);

    // Unrelated overlay: combo whose popup hangs at abs (250, 54, ...).
    const std::vector<std::string> items{"one", "two", "three"};
    auto* combo = root.add_child<ComboBox>(items);
    combo->set_bounds(250, 20, 120, 30);

    // Grab the handle (drag starts, capture = pane).
    root.dispatch_mouse(mouse(MouseEventType::Down, 100, 50));

    // Popup opens mid-drag (same construction note as test 1) and is drawn.
    combo->open(true);
    draw_all(root);

    // Drag to the popup band: the handle resize follows (extent clamps to
    // the 192px pair total at x=300).
    root.dispatch_mouse(mouse(MouseEventType::Move, 300, 90));
    const std::vector<float> sizes_after_drag = pane->sizes();
    ASSERT_FLOAT_EQ(sizes_after_drag[0], 192.0f);

    // Release over the popup (redirected off the capture).
    root.dispatch_mouse(mouse(MouseEventType::Up, 300, 90));
    const std::vector<float> sizes_after_up = pane->sizes();
    ASSERT_FLOAT_EQ(sizes_after_up[0], 192.0f);

    // Button-less move over the handle: with the stuck dragging_handle_
    // (pre-fix) this recomputed the extent from the stale grab (96 at
    // x=100) and resized; sizes must not move.
    root.dispatch_mouse(mouse(MouseEventType::Move, 100, 50));
    EXPECT_FLOAT_EQ(pane->sizes()[0], sizes_after_up[0])
        << "phantom resize: SplitPane still dragging after redirected Up";
    EXPECT_FLOAT_EQ(pane->sizes()[1], sizes_after_up[1]);
}