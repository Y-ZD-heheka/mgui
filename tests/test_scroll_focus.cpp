// ScrollView horizontal scrolling / thumb dragging, Tab focus traversal,
// Dialog Enter/Esc and Button::trigger (feature 1). No GL needed.
#include "mgui/widgets/components.hpp"
#include "mgui/widgets/controls.hpp"

#include <gtest/gtest.h>

using namespace mgui;
using namespace mgui::widgets;

namespace {

MouseEvent mouse(MouseEventType type, float x, float y) {
    MouseEvent ev;
    ev.type = type;
    ev.button = MouseButton::Left;
    ev.pos = {x, y};
    return ev;
}

KeyEvent key(Key k, uint8_t mods = ModNone) {
    KeyEvent ev;
    ev.key = k;
    ev.down = true;
    ev.mods = mods;
    return ev;
}

MouseEvent wheel(float delta, float x = 150.0f, float y = 50.0f) {
    MouseEvent ev;
    ev.type = MouseEventType::Scroll;
    ev.button = MouseButton::Left;
    ev.pos = {x, y};
    ev.scroll_delta = delta;
    return ev;
}

} // namespace

// ---------------------------------------------------------------------------
// ScrollView: scroll-offset re-clamping after content/viewport changes
// ---------------------------------------------------------------------------

TEST(ScrollViewClampTest, ContentShrinkResetsScrollAndChildren) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* sv = root.add_child<ScrollView>();
    sv->set_bounds(0, 0, 300, 100);
    sv->set_content_height(500);
    auto* child = sv->add_child<TextBox>();
    child->set_bounds(0, 0, 300, 500);

    // Wheel up 10 notches: scroll_ reaches 400 (max_scroll = 500 - 100)
    // and the children are shifted to -400 by the applied deltas.
    for (int i = 0; i < 10; ++i) {
        EXPECT_TRUE(root.dispatch_mouse(wheel(-1.0f)));
    }
    ASSERT_FLOAT_EQ(sv->scroll_offset(), 400.0f);
    ASSERT_FLOAT_EQ(child->bounds().y, -400.0f);

    // Content shrinks below the viewport: the stale offset must be clamped
    // to zero (children back to y = 0, not stranded at -400) on the next
    // update, instead of lingering off screen with the thumb gone.
    sv->set_content_height(50);
    sv->on_update(1.0f / 60.0f);
    EXPECT_FLOAT_EQ(sv->scroll_offset(), 0.0f);
    EXPECT_FLOAT_EQ(child->bounds().y, 0.0f);
}

TEST(ScrollViewClampTest, ViewportGrownPastContentResetsScroll) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 800);
    auto* sv = root.add_child<ScrollView>();
    sv->set_bounds(0, 0, 300, 100);
    sv->set_content_height(500);
    auto* child = sv->add_child<TextBox>();
    child->set_bounds(0, 0, 300, 500);

    sv->set_scroll_y(300);
    ASSERT_FLOAT_EQ(sv->scroll_offset(), 300.0f);
    ASSERT_FLOAT_EQ(child->bounds().y, -300.0f);

    // Viewport grows past the content: max_scroll <= 0, offset clamps to 0.
    sv->set_bounds(0, 0, 300, 600);
    sv->on_update(1.0f / 60.0f);
    EXPECT_FLOAT_EQ(sv->scroll_offset(), 0.0f);
    EXPECT_FLOAT_EQ(child->bounds().y, 0.0f);
}

TEST(ScrollViewClampTest, WheelStillScrollsAfterClampFix) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* sv = root.add_child<ScrollView>();
    sv->set_bounds(0, 0, 300, 100);
    sv->set_content_height(500); // max_scroll = 400

    // No regression: wheel events still move the offset within [0, 400].
    EXPECT_TRUE(root.dispatch_mouse(wheel(-1.0f))); // up 40
    EXPECT_FLOAT_EQ(sv->scroll_offset(), 40.0f);
    for (int i = 0; i < 20; ++i) root.dispatch_mouse(wheel(-1.0f));
    EXPECT_FLOAT_EQ(sv->scroll_offset(), 400.0f); // clamped at max
    EXPECT_TRUE(root.dispatch_mouse(wheel(1.0f))); // back down
    EXPECT_FLOAT_EQ(sv->scroll_offset(), 360.0f);
    for (int i = 0; i < 20; ++i) root.dispatch_mouse(wheel(1.0f));
    EXPECT_FLOAT_EQ(sv->scroll_offset(), 0.0f); // clamped at 0

    // Content fits the viewport now: no stale offset, wheel not consumed.
    sv->set_content_height(50);
    sv->on_update(1.0f / 60.0f);
    EXPECT_FLOAT_EQ(sv->scroll_offset(), 0.0f);
    EXPECT_FALSE(root.dispatch_mouse(wheel(-1.0f)));
}

TEST(ScrollViewClampTest, WheelAliveImmediatelyAfterClamp) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* sv = root.add_child<ScrollView>();
    sv->set_bounds(0, 0, 300, 100);
    sv->set_content_height(500);

    // Scroll to the bottom, shrink the content (clamped to 0 on update),
    // then grow it again: the wheel must work immediately afterwards --
    // the "wheel dead" state from the audit is gone.
    for (int i = 0; i < 10; ++i) root.dispatch_mouse(wheel(-1.0f));
    ASSERT_FLOAT_EQ(sv->scroll_offset(), 400.0f);

    sv->set_content_height(50);
    sv->on_update(1.0f / 60.0f);
    ASSERT_FLOAT_EQ(sv->scroll_offset(), 0.0f);

    sv->set_content_height(500);
    sv->on_update(1.0f / 60.0f);
    EXPECT_TRUE(root.dispatch_mouse(wheel(-1.0f)));
    EXPECT_FLOAT_EQ(sv->scroll_offset(), 40.0f); // changed from 0

    // A wheel event on a since-shrunk content clears the stale offset on
    // its own, even without an intervening update frame.
    for (int i = 0; i < 10; ++i) root.dispatch_mouse(wheel(-1.0f));
    ASSERT_FLOAT_EQ(sv->scroll_offset(), 400.0f);
    sv->set_content_height(50); // stale scroll_ = 400, no update yet
    ASSERT_FLOAT_EQ(sv->scroll_offset(), 400.0f);
    EXPECT_FALSE(root.dispatch_mouse(wheel(-1.0f))); // nothing to scroll
    EXPECT_FLOAT_EQ(sv->scroll_offset(), 0.0f);      // stale offset cleared
}

// ---------------------------------------------------------------------------
// ScrollView: horizontal clamping
// ---------------------------------------------------------------------------

TEST(ScrollViewHorizontalTest, SetContentWidthClamps) {
    ScrollView sv;
    sv.set_bounds(0, 0, 300, 200);
    sv.set_content_width(1000);

    sv.set_scroll_x(2000); // clamped to content_width - bounds.w = 700
    EXPECT_FLOAT_EQ(sv.scroll_x(), 700.0f);

    sv.set_scroll_x(-5);
    EXPECT_FLOAT_EQ(sv.scroll_x(), 0.0f);

    sv.set_scroll_x(123.5f);
    EXPECT_FLOAT_EQ(sv.scroll_x(), 123.5f);
}

// ---------------------------------------------------------------------------
// ScrollView: thumb dragging (capture keeps the drag alive, as for Slider)
// ---------------------------------------------------------------------------

TEST(ScrollViewDragTest, VerticalThumbDrag) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* sv = root.add_child<ScrollView>();
    sv->set_bounds(0, 0, 300, 300);
    sv->set_content_height(600);
    // Thumb: ratio 0.5 -> h = 150, travel = 150; drawn at x = 300-8, w = 4.

    // Down on the thumb (padded hit area covers x 290..298).
    root.dispatch_mouse(mouse(MouseEventType::Down, 294, 10));
    EXPECT_FLOAT_EQ(sv->scroll_offset(), 0.0f);

    // Drag +100px: scroll grows by 100/150 * max_scroll(300) = 200.
    root.dispatch_mouse(mouse(MouseEventType::Move, 294, 110));
    EXPECT_NEAR(sv->scroll_offset(), 200.0f, 0.001f);

    // Release ends the drag.
    root.dispatch_mouse(mouse(MouseEventType::Up, 294, 110));
    root.dispatch_mouse(mouse(MouseEventType::Move, 294, 200));
    EXPECT_NEAR(sv->scroll_offset(), 200.0f, 0.001f);
}

TEST(ScrollViewDragTest, HorizontalThumbDrag) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* sv = root.add_child<ScrollView>();
    sv->set_bounds(0, 0, 300, 300);
    sv->set_content_width(600);
    // Thumb: w = 150, travel = 150; drawn at y = 300-8, h = 4.

    root.dispatch_mouse(mouse(MouseEventType::Down, 10, 294));
    EXPECT_FLOAT_EQ(sv->scroll_x(), 0.0f);

    root.dispatch_mouse(mouse(MouseEventType::Move, 110, 294));
    EXPECT_NEAR(sv->scroll_x(), 200.0f, 0.001f);

    root.dispatch_mouse(mouse(MouseEventType::Up, 110, 294));
    root.dispatch_mouse(mouse(MouseEventType::Move, 200, 294));
    EXPECT_NEAR(sv->scroll_x(), 200.0f, 0.001f);
}

// ---------------------------------------------------------------------------
// Tab focus traversal
// ---------------------------------------------------------------------------

TEST(TabFocusTest, ForwardBackwardWrap) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* button = root.add_child<Button>("b", nullptr);
    button->set_bounds(0, 0, 100, 30);
    auto* box = root.add_child<TextBox>();
    box->set_bounds(0, 40, 100, 30);
    auto* check = root.add_child<Checkbox>("c", false, nullptr);
    check->set_bounds(0, 80, 100, 24);

    // Forward: none -> button -> textbox -> checkbox -> wrap to button.
    EXPECT_TRUE(root.dispatch_key(key(Key::Tab)));
    EXPECT_EQ(root.focused_widget(), button);
    EXPECT_TRUE(root.dispatch_key(key(Key::Tab)));
    EXPECT_EQ(root.focused_widget(), box);
    EXPECT_TRUE(root.dispatch_key(key(Key::Tab)));
    EXPECT_EQ(root.focused_widget(), check);
    EXPECT_TRUE(root.dispatch_key(key(Key::Tab)));
    EXPECT_EQ(root.focused_widget(), button);

    // Backward (Shift+Tab): button -> checkbox -> textbox -> button.
    EXPECT_TRUE(root.dispatch_key(key(Key::Tab, ModShift)));
    EXPECT_EQ(root.focused_widget(), check);
    EXPECT_TRUE(root.dispatch_key(key(Key::Tab, ModShift)));
    EXPECT_EQ(root.focused_widget(), box);
    EXPECT_TRUE(root.dispatch_key(key(Key::Tab, ModShift)));
    EXPECT_EQ(root.focused_widget(), button);
}

TEST(TabFocusTest, SkipsHiddenAndDisabled) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* hidden = root.add_child<Button>("hidden", nullptr);
    hidden->set_bounds(0, 0, 100, 30);
    hidden->visible = false;
    auto* box = root.add_child<TextBox>();
    box->set_bounds(0, 40, 100, 30);
    auto* disabled = root.add_child<Checkbox>("off", false, nullptr);
    disabled->set_bounds(0, 80, 100, 24);
    disabled->enabled = false;

    // Only the textbox is in the ring; Tab cycles on it alone.
    EXPECT_TRUE(root.dispatch_key(key(Key::Tab)));
    EXPECT_EQ(root.focused_widget(), box);
    EXPECT_TRUE(root.dispatch_key(key(Key::Tab)));
    EXPECT_EQ(root.focused_widget(), box);
}

TEST(TabFocusTest, ModalStaysInside) {
    WidgetRoot root;
    root.set_bounds(0, 0, 800, 600);
    auto* outside = root.add_child<Button>("outside", nullptr);
    outside->set_bounds(0, 0, 100, 30);

    auto* dialog = root.add_child<Dialog>("modal");
    dialog->set_bounds(0, 0, 800, 600);
    dialog->visible = true;
    auto* ok = dialog->panel()->add_child<Button>("OK", nullptr);
    auto* cancel = dialog->panel()->add_child<Button>("Cancel", nullptr);
    root.open_modal(dialog);

    // Tab ring is confined to the dialog subtree and wraps within it.
    EXPECT_TRUE(root.dispatch_key(key(Key::Tab)));
    EXPECT_EQ(root.focused_widget(), ok);
    EXPECT_TRUE(root.dispatch_key(key(Key::Tab)));
    EXPECT_EQ(root.focused_widget(), cancel);
    EXPECT_TRUE(root.dispatch_key(key(Key::Tab)));
    EXPECT_EQ(root.focused_widget(), ok);
    EXPECT_NE(root.focused_widget(), outside);
}

// ---------------------------------------------------------------------------
// Dialog Enter / Esc
// ---------------------------------------------------------------------------

TEST(DialogKeyTest, EnterTriggersDefault) {
    WidgetRoot root;
    root.set_bounds(0, 0, 800, 600);
    int hits = 0;
    auto* dialog = root.add_child<Dialog>("confirm");
    dialog->set_bounds(0, 0, 800, 600);
    dialog->visible = true;
    auto* ok = dialog->panel()->add_child<Button>("OK", [&] { hits++; });
    dialog->set_default_button(ok);
    root.open_modal(dialog);

    EXPECT_TRUE(root.dispatch_key(key(Key::Enter)));
    EXPECT_EQ(hits, 1);

    // No default button set: Enter is not consumed here (fresh dialog).
    auto* plain = root.add_child<Dialog>("plain");
    plain->set_bounds(0, 0, 800, 600);
    plain->visible = true;
    root.open_modal(plain);
    EXPECT_FALSE(root.dispatch_key(key(Key::Enter)));
}

TEST(DialogKeyTest, EscTriggersCancelOrCloses) {
    WidgetRoot root;
    root.set_bounds(0, 0, 800, 600);

    // With a cancel button: its callback fires.
    {
        int hits = 0;
        auto* dialog = root.add_child<Dialog>("d1");
        dialog->set_bounds(0, 0, 800, 600);
        dialog->visible = true;
        auto* cancel = dialog->panel()->add_child<Button>("Cancel", [&] { hits++; });
        dialog->set_cancel_button(cancel);
        root.open_modal(dialog);

        EXPECT_TRUE(root.dispatch_key(key(Key::Escape)));
        EXPECT_EQ(hits, 1);
        // The modal stays open; the callback decides what to do.
        EXPECT_EQ(root.modal(), dialog);
    }

    // Without one: Esc closes the modal and hides the dialog.
    {
        auto* dialog = root.add_child<Dialog>("d2");
        dialog->set_bounds(0, 0, 800, 600);
        dialog->visible = true;
        root.open_modal(dialog);

        EXPECT_TRUE(root.dispatch_key(key(Key::Escape)));
        EXPECT_EQ(root.modal(), nullptr);
        EXPECT_FALSE(dialog->visible);
    }
}

// ---------------------------------------------------------------------------
// Button::trigger
// ---------------------------------------------------------------------------

TEST(ButtonTriggerTest, TriggerFiresClick) {
    int hits = 0;
    Button button("go", [&] { hits++; });
    button.set_bounds(0, 0, 100, 30);

    button.trigger();
    EXPECT_EQ(hits, 1);
    // The press animation replays and then settles.
    EXPECT_TRUE(button.is_animating());
    for (int i = 0; i < 300; ++i) button.on_update(1.0f / 60.0f);
    EXPECT_FALSE(button.is_animating());

    // Disabled buttons do not fire.
    button.enabled = false;
    button.trigger();
    EXPECT_EQ(hits, 1);
}