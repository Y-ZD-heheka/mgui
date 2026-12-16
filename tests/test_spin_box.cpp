// Tests for SpinBox: step buttons, keyboard stepping, clamping, change-only
// notification, disabled state, defaults and self-correcting configuration.
#include "mgui/widgets/spin_box.hpp"
#include "mgui/widgets/controls.hpp"

#include <gtest/gtest.h>

#include <vector>

using namespace mgui;
using namespace mgui::widgets;

namespace {

// One full left click (Down+Up) at the center of `r`, through the root
// dispatcher like a real user event.
void click(WidgetRoot& root, const RectF& r) {
    MouseEvent down;
    down.type = MouseEventType::Down;
    down.button = MouseButton::Left;
    down.pos = {r.center_x(), r.center_y()};
    root.dispatch_mouse(down);
    MouseEvent up = down;
    up.type = MouseEventType::Up;
    root.dispatch_mouse(up);
}

KeyEvent key_down(Key k) {
    KeyEvent ev;
    ev.key = k;
    ev.down = true;
    return ev;
}

} // namespace

// ---------------------------------------------------------------------------
// (1) + button steps by `step`, notifies each new value, clamps at max
// ---------------------------------------------------------------------------
TEST(SpinBoxTest, PlusButtonStepsAndClampsAtMax) {
    WidgetRoot root;
    root.set_bounds(0, 0, 200, 100);
    auto* spin = root.add_child<SpinBox>();
    spin->set_bounds(0, 0, 120, 30);
    spin->set_min(0.0f);
    spin->set_max(10.0f);
    spin->set_step(0.5f);
    std::vector<float> changes;
    spin->set_on_change([&](float v) { changes.push_back(v); });

    for (int i = 0; i < 3; ++i) click(root, spin->plus_button_rect());
    EXPECT_FLOAT_EQ(spin->value(), 1.5f);
    ASSERT_EQ(changes.size(), 3u);
    EXPECT_FLOAT_EQ(changes[0], 0.5f);
    EXPECT_FLOAT_EQ(changes[1], 1.0f);
    EXPECT_FLOAT_EQ(changes[2], 1.5f);

    // Hammer + far past max: value stays 10 and no further callbacks.
    for (int i = 0; i < 30; ++i) click(root, spin->plus_button_rect());
    EXPECT_FLOAT_EQ(spin->value(), 10.0f);
    // 1.5 -> 10.0 is exactly 17 more steps; nothing after max.
    ASSERT_EQ(changes.size(), 20u);
    EXPECT_FLOAT_EQ(changes.back(), 10.0f);
}

// ---------------------------------------------------------------------------
// (2) − button clamps at min without extra notifications
// ---------------------------------------------------------------------------
TEST(SpinBoxTest, MinusButtonClampsAtMin) {
    WidgetRoot root;
    root.set_bounds(0, 0, 200, 100);
    auto* spin = root.add_child<SpinBox>();
    spin->set_bounds(0, 0, 120, 30);
    spin->set_min(0.0f);
    spin->set_max(10.0f);
    spin->set_step(0.5f);
    spin->set_value(1.0f);
    std::vector<float> changes;
    spin->set_on_change([&](float v) { changes.push_back(v); });

    click(root, spin->minus_button_rect());
    click(root, spin->minus_button_rect());
    EXPECT_FLOAT_EQ(spin->value(), 0.0f);
    ASSERT_EQ(changes.size(), 2u);
    EXPECT_FLOAT_EQ(changes[0], 0.5f);
    EXPECT_FLOAT_EQ(changes[1], 0.0f);

    // Further − clicks at min: no value change, no callbacks.
    for (int i = 0; i < 5; ++i) click(root, spin->minus_button_rect());
    EXPECT_FLOAT_EQ(spin->value(), 0.0f);
    EXPECT_EQ(changes.size(), 2u);
}

// ---------------------------------------------------------------------------
// (3) Focused keyboard: Up/Down = step, PageUp/PageDown = 10*step, clamped
// ---------------------------------------------------------------------------
TEST(SpinBoxTest, KeyboardStepsWhenFocused) {
    WidgetRoot root;
    root.set_bounds(0, 0, 200, 100);
    auto* spin = root.add_child<SpinBox>();
    spin->set_bounds(0, 0, 120, 30);
    spin->set_min(0.0f);
    spin->set_max(10.0f);
    spin->set_step(0.5f);
    spin->set_value(5.0f);
    std::vector<float> changes;
    spin->set_on_change([&](float v) { changes.push_back(v); });
    root.set_focus(spin);

    EXPECT_TRUE(root.dispatch_key(key_down(Key::Down)));
    EXPECT_FLOAT_EQ(spin->value(), 4.5f);
    EXPECT_TRUE(root.dispatch_key(key_down(Key::Up)));
    EXPECT_FLOAT_EQ(spin->value(), 5.0f);

    // PageDown = 10 * step = 5.0: lands exactly on min.
    EXPECT_TRUE(root.dispatch_key(key_down(Key::PageDown)));
    EXPECT_FLOAT_EQ(spin->value(), 0.0f);
    // At min: clamped, silent.
    root.dispatch_key(key_down(Key::PageDown));
    EXPECT_FLOAT_EQ(spin->value(), 0.0f);
    EXPECT_EQ(changes.size(), 3u); // 4.5, 5.0, 0.0

    // PageUp from min clamps toward max and notifies.
    EXPECT_TRUE(root.dispatch_key(key_down(Key::PageUp)));
    EXPECT_FLOAT_EQ(spin->value(), 5.0f);
    EXPECT_EQ(changes.size(), 4u);

    // Key-up events are never consumed.
    KeyEvent up_ev = key_down(Key::Up);
    up_ev.down = false;
    EXPECT_FALSE(spin->on_key(up_ev));
}

TEST(SpinBoxTest, FocusableJoinsTabRing) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    root.add_child<Button>("btn", [] {})->set_bounds(0, 0, 80, 30);
    auto* spin = root.add_child<SpinBox>();
    spin->set_bounds(100, 0, 120, 30);

    EXPECT_TRUE(spin->focusable);
    root.move_focus(false); // no focus yet -> first candidate
    EXPECT_EQ(root.focused_widget(), root.children()[0].get());
    root.move_focus(false); // -> SpinBox
    EXPECT_EQ(root.focused_widget(), spin);
}

// ---------------------------------------------------------------------------
// (4) Unfocused: on_key does not consume
// ---------------------------------------------------------------------------
TEST(SpinBoxTest, UnfocusedDoesNotConsumeKeys) {
    WidgetRoot root;
    root.set_bounds(0, 0, 200, 100);
    auto* spin = root.add_child<SpinBox>();
    spin->set_bounds(0, 0, 120, 30);
    spin->set_value(5.0f);

    EXPECT_FALSE(spin->focused);
    EXPECT_FALSE(spin->on_key(key_down(Key::Up)));
    EXPECT_FALSE(spin->on_key(key_down(Key::Down)));
    EXPECT_FALSE(spin->on_key(key_down(Key::PageUp)));
    EXPECT_FALSE(spin->on_key(key_down(Key::PageDown)));
    EXPECT_FLOAT_EQ(spin->value(), 5.0f);

    // Nothing focused anywhere: the root dispatcher consumes nothing either.
    EXPECT_FALSE(root.dispatch_key(key_down(Key::Down)));
    EXPECT_FLOAT_EQ(spin->value(), 5.0f);
}

// ---------------------------------------------------------------------------
// (5) Disabled: buttons and keyboard are inert
// ---------------------------------------------------------------------------
TEST(SpinBoxTest, DisabledIgnoresInput) {
    WidgetRoot root;
    root.set_bounds(0, 0, 200, 100);
    auto* spin = root.add_child<SpinBox>();
    spin->set_bounds(0, 0, 120, 30);
    spin->set_min(0.0f);
    spin->set_max(10.0f);
    spin->set_step(0.5f);
    spin->set_value(5.0f);
    int change_count = 0;
    spin->set_on_change([&](float) { change_count++; });
    spin->enabled = false;

    click(root, spin->plus_button_rect());
    click(root, spin->minus_button_rect());
    EXPECT_FLOAT_EQ(spin->value(), 5.0f);

    root.set_focus(spin); // even if focused by other means
    EXPECT_FALSE(spin->on_key(key_down(Key::Up)));
    EXPECT_FALSE(spin->on_key(key_down(Key::Down)));
    EXPECT_FALSE(root.dispatch_key(key_down(Key::PageUp)));
    EXPECT_FLOAT_EQ(spin->value(), 5.0f);
    EXPECT_EQ(change_count, 0);
}

// ---------------------------------------------------------------------------
// (6) Defaults: 0..100, step 1; consistent behavior + self-correction
// ---------------------------------------------------------------------------
TEST(SpinBoxTest, DefaultsAreSaneAndConsistent) {
    SpinBox standalone; // no min/max/step/value set
    EXPECT_FLOAT_EQ(standalone.min_value(), 0.0f);
    EXPECT_FLOAT_EQ(standalone.max_value(), 100.0f);
    EXPECT_FLOAT_EQ(standalone.step(), 1.0f);
    EXPECT_FLOAT_EQ(standalone.value(), 0.0f);
    EXPECT_TRUE(standalone.focusable);

    WidgetRoot root;
    root.set_bounds(0, 0, 200, 100);
    auto* spin = root.add_child<SpinBox>();
    spin->set_bounds(0, 0, 120, 30);
    std::vector<float> changes;
    spin->set_on_change([&](float v) { changes.push_back(v); });

    click(root, spin->plus_button_rect());
    click(root, spin->plus_button_rect());
    EXPECT_FLOAT_EQ(spin->value(), 2.0f);
    ASSERT_EQ(changes.size(), 2u);
    EXPECT_FLOAT_EQ(changes[1], 2.0f);

    // Out-of-range configuration self-corrects.
    spin->set_max(1.0f); // max below min? no: min 0, so max just drops to 1
    EXPECT_FLOAT_EQ(spin->max_value(), 1.0f);
    EXPECT_FLOAT_EQ(spin->value(), 1.0f); // value re-clamped silently
    spin->set_min(50.0f); // min > max: min is pulled back to max
    EXPECT_FLOAT_EQ(spin->min_value(), 1.0f);
    spin->set_max(-5.0f); // max < min: max is pushed up to min
    EXPECT_FLOAT_EQ(spin->max_value(), 1.0f);
    EXPECT_EQ(changes.size(), 2u); // range setters never notify

    spin->set_step(-2.0f); // non-positive step falls back to the default
    EXPECT_FLOAT_EQ(spin->step(), 1.0f);
}

// ---------------------------------------------------------------------------
// Readout formatting follows the step's decimals
// ---------------------------------------------------------------------------
TEST(SpinBoxTest, FormattedValueUsesStepDecimals) {
    SpinBox spin;
    EXPECT_EQ(spin.formatted_value(), "0"); // default step 1 -> integer

    spin.set_step(0.5f);
    spin.set_value(1.5f);
    EXPECT_EQ(spin.formatted_value(), "1.5");

    spin.set_step(0.25f);
    spin.set_value(1.25f);
    EXPECT_EQ(spin.formatted_value(), "1.25");

    spin.set_step(1.0f);
    EXPECT_EQ(spin.formatted_value(), "1"); // decimals follow the NEW step
}