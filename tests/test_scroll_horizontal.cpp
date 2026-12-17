// ScrollView horizontal wheel scrolling: Shift+wheel drives set_scroll_x
// (mirroring the vertical wheel semantics), plain wheel stays vertical,
// offsets clamp to [0, content_width - bounds.w] and re-clamp via the
// on_update mechanism after content shrinks. No GL needed.
#include "mgui/widgets/components.hpp"
#include "mgui/widgets/controls.hpp"

#include <gtest/gtest.h>

using namespace mgui;
using namespace mgui::widgets;

namespace {

MouseEvent wheel(float delta, float x = 150.0f, float y = 50.0f,
                 uint8_t mods = ModNone) {
    MouseEvent ev;
    ev.type = MouseEventType::Scroll;
    ev.button = MouseButton::Left;
    ev.pos = {x, y};
    ev.scroll_delta = delta;
    ev.mods = mods;
    return ev;
}

} // namespace

// ---------------------------------------------------------------------------
// Shift+wheel horizontal scrolling
// ---------------------------------------------------------------------------

TEST(ScrollViewShiftWheelTest, ShiftWheelScrollsHorizontally) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* sv = root.add_child<ScrollView>();
    sv->set_bounds(0, 0, 300, 300);
    sv->set_content_width(600); // max scroll_x = 300

    // scroll_delta < 0 (wheel toward user) -> right/down: scroll_x grows.
    EXPECT_TRUE(root.dispatch_mouse(wheel(-1.0f, 150.0f, 150.0f, ModShift)));
    EXPECT_FLOAT_EQ(sv->scroll_x(), 40.0f);

    // scroll_delta > 0 (wheel away) -> left/up: scroll_x shrinks.
    EXPECT_TRUE(root.dispatch_mouse(wheel(1.0f, 150.0f, 150.0f, ModShift)));
    EXPECT_FLOAT_EQ(sv->scroll_x(), 0.0f);
}

TEST(ScrollViewShiftWheelTest, PlainWheelStillVertical) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* sv = root.add_child<ScrollView>();
    sv->set_bounds(0, 0, 300, 300);
    sv->set_content_height(600);
    sv->set_content_width(600);

    // No modifiers: vertical path unchanged, horizontal offset untouched.
    EXPECT_TRUE(root.dispatch_mouse(wheel(-1.0f)));
    EXPECT_FLOAT_EQ(sv->scroll_offset(), 40.0f);
    EXPECT_FLOAT_EQ(sv->scroll_x(), 0.0f);

    EXPECT_TRUE(root.dispatch_mouse(wheel(1.0f)));
    EXPECT_FLOAT_EQ(sv->scroll_offset(), 0.0f);
    EXPECT_FLOAT_EQ(sv->scroll_x(), 0.0f);
}

// ---------------------------------------------------------------------------
// Clamping and interaction with the on_update re-clamp (3f4a37c mechanism)
// ---------------------------------------------------------------------------

TEST(ScrollViewShiftWheelTest, ShiftWheelClampsToContentWidth) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* sv = root.add_child<ScrollView>();
    sv->set_bounds(0, 0, 300, 300);
    sv->set_content_width(340); // max scroll_x = 40

    // Wheel far right: clamped at 40, not beyond.
    for (int i = 0; i < 5; ++i)
        root.dispatch_mouse(wheel(-1.0f, 150.0f, 150.0f, ModShift));
    EXPECT_FLOAT_EQ(sv->scroll_x(), 40.0f);

    // Wheel far left: clamped at 0, not below.
    for (int i = 0; i < 5; ++i)
        root.dispatch_mouse(wheel(1.0f, 150.0f, 150.0f, ModShift));
    EXPECT_FLOAT_EQ(sv->scroll_x(), 0.0f);
}

TEST(ScrollViewShiftWheelTest, ContentShrinkReclampsHorizontalWheelScroll) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* sv = root.add_child<ScrollView>();
    sv->set_bounds(0, 0, 300, 300);
    sv->set_content_width(600); // max scroll_x = 300
    auto* child = sv->add_child<TextBox>();
    child->set_bounds(0, 0, 600, 50);

    // Shift+wheel right: offset 120, child shifted by the applied delta.
    root.dispatch_mouse(wheel(-1.0f, 150.0f, 150.0f, ModShift));
    root.dispatch_mouse(wheel(-1.0f, 150.0f, 150.0f, ModShift));
    root.dispatch_mouse(wheel(-1.0f, 150.0f, 150.0f, ModShift));
    ASSERT_FLOAT_EQ(sv->scroll_x(), 120.0f);
    ASSERT_FLOAT_EQ(child->bounds().x, -120.0f);

    // Content shrinks below the viewport: the on_update re-clamp pulls
    // scroll_x back to 0 and shifts the children back (same mechanism as
    // the vertical re-clamp).
    sv->set_content_width(100);
    sv->on_update(1.0f / 60.0f);
    EXPECT_FLOAT_EQ(sv->scroll_x(), 0.0f);
    EXPECT_FLOAT_EQ(child->bounds().x, 0.0f);
}

TEST(ScrollViewShiftWheelTest, NoContentWidthNoSideEffects) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* sv = root.add_child<ScrollView>();
    sv->set_bounds(0, 0, 300, 300);
    // No content_width: nothing to scroll horizontally.

    EXPECT_FALSE(root.dispatch_mouse(wheel(-1.0f, 150.0f, 150.0f, ModShift)));
    EXPECT_FLOAT_EQ(sv->scroll_x(), 0.0f);
    EXPECT_FLOAT_EQ(sv->scroll_offset(), 0.0f);

    EXPECT_FALSE(root.dispatch_mouse(wheel(1.0f, 150.0f, 150.0f, ModShift)));
    EXPECT_FLOAT_EQ(sv->scroll_x(), 0.0f);
    EXPECT_FLOAT_EQ(sv->scroll_offset(), 0.0f);
}