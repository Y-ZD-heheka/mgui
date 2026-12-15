// Keyboard activation & full-keyboard operation for focusable controls:
// Button/Checkbox/RadioButton/ToggleSwitch fire on Enter/Space key-down,
// ComboBox and MenuBar open/navigate/commit/close entirely from the
// keyboard. No GL needed (pure event/state assertions).
#include "mgui/widgets/components.hpp"
#include "mgui/widgets/controls.hpp"

#include <gtest/gtest.h>

#include <vector>

using namespace mgui;
using namespace mgui::widgets;

namespace {

KeyEvent key(Key k, bool down = true, uint8_t mods = ModNone) {
    KeyEvent ev;
    ev.key = k;
    ev.down = down;
    ev.mods = mods;
    return ev;
}

} // namespace

// ---------------------------------------------------------------------------
// Button: Enter/Space fire the click callback exactly once per key-down.
// ---------------------------------------------------------------------------

TEST(ButtonTest, EnterAndSpaceFireClickOnce) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    int clicks = 0;
    auto* button = root.add_child<Button>("go", [&clicks] { clicks++; });
    button->set_bounds(0, 0, 100, 30);
    root.set_focus(button);
    ASSERT_EQ(root.focused_widget(), button);

    // Enter (down) fires exactly once; the key-up half must not re-fire.
    EXPECT_TRUE(root.dispatch_key(key(Key::Enter)));
    EXPECT_EQ(clicks, 1);
    EXPECT_FALSE(root.dispatch_key(key(Key::Enter, false)));
    EXPECT_EQ(clicks, 1);

    // Space (down) fires exactly once; key-up does not.
    EXPECT_TRUE(root.dispatch_key(key(Key::Space)));
    EXPECT_EQ(clicks, 2);
    EXPECT_FALSE(root.dispatch_key(key(Key::Space, false)));
    EXPECT_EQ(clicks, 2);

    // The keyboard trigger replays the press animation (same path as
    // Button::trigger), then settles.
    EXPECT_TRUE(button->is_animating());
    for (int i = 0; i < 300; ++i) button->on_update(1.0f / 60.0f);
    EXPECT_FALSE(button->is_animating());

    // Unrelated keys keep bubbling (not consumed, no click).
    EXPECT_FALSE(root.dispatch_key(key(Key::Left)));
    EXPECT_EQ(clicks, 2);

    // A disabled button fires nothing and consumes nothing.
    button->enabled = false;
    EXPECT_FALSE(root.dispatch_key(key(Key::Enter)));
    EXPECT_EQ(clicks, 2);
}

// ---------------------------------------------------------------------------
// Checkbox: Space/Enter toggle checked on key-down.
// ---------------------------------------------------------------------------

TEST(CheckboxTest, SpaceTogglesChecked) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    bool last = false;
    int changes = 0;
    auto* box = root.add_child<Checkbox>("opt", false, [&](bool v) {
        last = v;
        changes++;
    });
    box->set_bounds(0, 0, 120, 24);
    root.set_focus(box);
    ASSERT_EQ(root.focused_widget(), box);

    EXPECT_FALSE(box->checked());
    EXPECT_TRUE(root.dispatch_key(key(Key::Space)));
    EXPECT_TRUE(box->checked());
    EXPECT_TRUE(last);
    EXPECT_EQ(changes, 1);

    // Enter toggles back (and notifies).
    EXPECT_TRUE(root.dispatch_key(key(Key::Enter)));
    EXPECT_FALSE(box->checked());
    EXPECT_FALSE(last);
    EXPECT_EQ(changes, 2);

    // Key-up does not toggle.
    EXPECT_FALSE(root.dispatch_key(key(Key::Space, false)));
    EXPECT_FALSE(box->checked());
    EXPECT_EQ(changes, 2);

    // Unrelated keys keep bubbling.
    EXPECT_FALSE(root.dispatch_key(key(Key::Down)));
    EXPECT_EQ(changes, 2);
}

// ---------------------------------------------------------------------------
// RadioButton: Space/Enter select; group exclusivity holds tree-wide.
// ---------------------------------------------------------------------------

TEST(RadioButtonTest, SpaceSelectsAndEnforcesGroupExclusivity) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* a = root.add_child<RadioButton>("a", "g1");
    a->set_bounds(0, 0, 100, 24);
    auto* b = root.add_child<RadioButton>("b", "g1");
    b->set_bounds(0, 40, 100, 24);
    auto* other = root.add_child<RadioButton>("o", "g2");
    other->set_bounds(0, 80, 100, 24);

    a->set_checked(true);
    root.set_focus(b);
    ASSERT_EQ(root.focused_widget(), b);

    // Space selects b and unchecks a (same group); the other group is
    // untouched.
    EXPECT_TRUE(root.dispatch_key(key(Key::Space)));
    EXPECT_TRUE(b->checked());
    EXPECT_FALSE(a->checked());
    EXPECT_FALSE(other->checked());

    // Key-up does nothing.
    EXPECT_FALSE(root.dispatch_key(key(Key::Space, false)));
    EXPECT_TRUE(b->checked());

    // Enter re-selects the focused button (already checked: state kept,
    // key still consumed).
    EXPECT_TRUE(root.dispatch_key(key(Key::Enter)));
    EXPECT_TRUE(b->checked());
    EXPECT_FALSE(a->checked());

    // A different group's button selects independently: b stays checked.
    root.set_focus(other);
    EXPECT_TRUE(root.dispatch_key(key(Key::Space)));
    EXPECT_TRUE(other->checked());
    EXPECT_TRUE(b->checked());
}

// ---------------------------------------------------------------------------
// ToggleSwitch: Space/Enter toggle on key-down.
// ---------------------------------------------------------------------------

TEST(ToggleSwitchTest, SpaceAndEnterToggle) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    bool last = false;
    int changes = 0;
    auto* sw = root.add_child<ToggleSwitch>(false, [&](bool v) {
        last = v;
        changes++;
    });
    sw->set_bounds(0, 0, 60, 28);
    root.set_focus(sw);
    ASSERT_EQ(root.focused_widget(), sw);

    EXPECT_TRUE(root.dispatch_key(key(Key::Space)));
    EXPECT_TRUE(sw->on());
    EXPECT_TRUE(last);
    EXPECT_EQ(changes, 1);

    EXPECT_TRUE(root.dispatch_key(key(Key::Enter)));
    EXPECT_FALSE(sw->on());
    EXPECT_FALSE(last);
    EXPECT_EQ(changes, 2);

    // Key-up does not toggle.
    EXPECT_FALSE(root.dispatch_key(key(Key::Space, false)));
    EXPECT_FALSE(sw->on());
    EXPECT_EQ(changes, 2);

    // Unrelated keys keep bubbling.
    EXPECT_FALSE(root.dispatch_key(key(Key::Left)));
    EXPECT_EQ(changes, 2);
}

// ---------------------------------------------------------------------------
// ComboBox: full keyboard operation — open, navigate, commit, escape.
// ---------------------------------------------------------------------------

TEST(ComboBoxTest, KeyboardOpenNavigateCommitEscape) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    const std::vector<std::string> items{"alpha", "beta", "gamma"};
    size_t picked = 99;
    int picks = 0;
    auto* combo = root.add_child<ComboBox>(
        items, [&](size_t i, const std::string&) {
            picked = i;
            picks++;
        });
    combo->set_bounds(20, 20, 160, 30);
    root.set_focus(combo);
    ASSERT_EQ(root.focused_widget(), combo);

    // Closed: Up is not an opener and keeps bubbling; Down opens.
    EXPECT_FALSE(root.dispatch_key(key(Key::Up)));
    EXPECT_FALSE(combo->is_open());
    EXPECT_TRUE(root.dispatch_key(key(Key::Down)));
    EXPECT_TRUE(combo->is_open());
    // The highlight starts on the selected row.
    EXPECT_EQ(combo->highlighted(), combo->selected());

    // Down/Up move the highlight, clamped at both ends; navigating never
    // touches the selection.
    EXPECT_TRUE(root.dispatch_key(key(Key::Down)));
    EXPECT_EQ(combo->highlighted(), 1u);
    EXPECT_TRUE(root.dispatch_key(key(Key::Down)));
    EXPECT_EQ(combo->highlighted(), 2u);
    EXPECT_TRUE(root.dispatch_key(key(Key::Down))); // clamp at the last row
    EXPECT_EQ(combo->highlighted(), 2u);
    EXPECT_TRUE(root.dispatch_key(key(Key::Up)));
    EXPECT_EQ(combo->highlighted(), 1u);
    EXPECT_EQ(combo->selected(), 0u);
    EXPECT_EQ(picks, 0);

    // Enter commits the highlighted row and closes.
    EXPECT_TRUE(root.dispatch_key(key(Key::Enter)));
    EXPECT_FALSE(combo->is_open());
    EXPECT_EQ(combo->selected(), 1u);
    EXPECT_EQ(combo->value(), "beta");
    EXPECT_EQ(picked, 1u);
    EXPECT_EQ(picks, 1);

    // Space opens again (the highlight resets to the selected row); move
    // to gamma, Escape closes without changing the selection.
    EXPECT_TRUE(root.dispatch_key(key(Key::Space)));
    EXPECT_TRUE(combo->is_open());
    EXPECT_EQ(combo->highlighted(), 1u);
    EXPECT_TRUE(root.dispatch_key(key(Key::Down)));
    EXPECT_EQ(combo->highlighted(), 2u);
    EXPECT_TRUE(root.dispatch_key(key(Key::Escape)));
    EXPECT_FALSE(combo->is_open());
    EXPECT_EQ(combo->selected(), 1u);
    EXPECT_EQ(picks, 1);

    // Enter also opens from closed; committing the unchanged row closes
    // without notifying.
    EXPECT_TRUE(root.dispatch_key(key(Key::Enter)));
    EXPECT_TRUE(combo->is_open());
    EXPECT_TRUE(root.dispatch_key(key(Key::Enter)));
    EXPECT_FALSE(combo->is_open());
    EXPECT_EQ(combo->selected(), 1u);
    EXPECT_EQ(picks, 1);
}

// ---------------------------------------------------------------------------
// MenuBar: full keyboard operation — open, navigate, activate, escape.
// ---------------------------------------------------------------------------

TEST(MenuBarTest, KeyboardOpenNavigateActivateEscape) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    int new_hits = 0;
    int quit_hits = 0;
    auto* bar = root.add_child<MenuBar>();
    bar->set_bounds(0, 0, 400, MenuBar::kBarHeight);
    bar->add_menu("File", {
        {"New", [&new_hits] { new_hits++; }},
        {"Open", nullptr},
        {"Quit", [&quit_hits] { quit_hits++; }},
    });
    root.set_focus(bar);
    ASSERT_EQ(root.focused_widget(), bar);

    // Closed: Escape has no menu to close and keeps bubbling; Down opens
    // the first menu with the highlight on item 0.
    EXPECT_FALSE(root.dispatch_key(key(Key::Escape)));
    EXPECT_FALSE(bar->has_open_menu());
    EXPECT_TRUE(root.dispatch_key(key(Key::Down)));
    EXPECT_TRUE(bar->has_open_menu());
    EXPECT_EQ(bar->highlighted(), 0u);

    // Down/Up move the highlighted item, clamped at both ends.
    EXPECT_TRUE(root.dispatch_key(key(Key::Down)));
    EXPECT_EQ(bar->highlighted(), 1u);
    EXPECT_TRUE(root.dispatch_key(key(Key::Up)));
    EXPECT_EQ(bar->highlighted(), 0u);
    EXPECT_TRUE(root.dispatch_key(key(Key::Up))); // clamp at the first item
    EXPECT_EQ(bar->highlighted(), 0u);

    // Enter activates the highlighted item and closes the menu.
    EXPECT_TRUE(root.dispatch_key(key(Key::Enter)));
    EXPECT_FALSE(bar->has_open_menu());
    EXPECT_EQ(new_hits, 1);

    // Space reopens; move to Quit, Space activates it (and only it).
    EXPECT_TRUE(root.dispatch_key(key(Key::Space)));
    EXPECT_TRUE(bar->has_open_menu());
    EXPECT_TRUE(root.dispatch_key(key(Key::Down)));
    EXPECT_TRUE(root.dispatch_key(key(Key::Down)));
    EXPECT_EQ(bar->highlighted(), 2u);
    EXPECT_TRUE(root.dispatch_key(key(Key::Space)));
    EXPECT_FALSE(bar->has_open_menu());
    EXPECT_EQ(quit_hits, 1);
    EXPECT_EQ(new_hits, 1);

    // Reopen, move, Escape closes without activating anything.
    EXPECT_TRUE(root.dispatch_key(key(Key::Enter))); // opens from closed
    EXPECT_TRUE(bar->has_open_menu());
    EXPECT_TRUE(root.dispatch_key(key(Key::Down)));
    EXPECT_EQ(bar->highlighted(), 1u);
    EXPECT_TRUE(root.dispatch_key(key(Key::Escape)));
    EXPECT_FALSE(bar->has_open_menu());
    EXPECT_EQ(new_hits, 1);
    EXPECT_EQ(quit_hits, 1);

    // Reopening resets the highlight to the first item.
    EXPECT_TRUE(root.dispatch_key(key(Key::Down)));
    EXPECT_TRUE(bar->has_open_menu());
    EXPECT_EQ(bar->highlighted(), 0u);
}

// ---------------------------------------------------------------------------
// MenuBar: an empty menu (add_menu("X", {}) is legal) must survive the
// keyboard commit path. Regression: Enter/Space dereferenced
// m.items[kb_row_] with kb_row_ == 0 on an empty vector and crashed; the
// mouse path already guarded (Popup::on_mouse: index >= size -> no action).
// ---------------------------------------------------------------------------

TEST(MenuBarTest, EmptyMenuEnterAndSpaceCloseSafely) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* bar = root.add_child<MenuBar>();
    bar->set_bounds(0, 0, 400, MenuBar::kBarHeight);
    bar->add_menu("Empty", {});
    root.set_focus(bar);
    ASSERT_EQ(root.focused_widget(), bar);

    // Down opens the (empty) menu; arrow keys clamp without moving.
    EXPECT_TRUE(root.dispatch_key(key(Key::Down)));
    EXPECT_TRUE(bar->has_open_menu());
    EXPECT_TRUE(root.dispatch_key(key(Key::Down)));
    EXPECT_TRUE(root.dispatch_key(key(Key::Up)));
    EXPECT_EQ(bar->highlighted(), 0u);

    // Enter commits: there is no row to activate, but the menu closes and
    // the key is consumed. Before the fix this sequence crashed.
    EXPECT_TRUE(root.dispatch_key(key(Key::Enter)));
    EXPECT_FALSE(bar->has_open_menu());

    // Space re-opens and commits the empty menu just as safely.
    EXPECT_TRUE(root.dispatch_key(key(Key::Space)));
    EXPECT_TRUE(bar->has_open_menu());
    EXPECT_TRUE(root.dispatch_key(key(Key::Space)));
    EXPECT_FALSE(bar->has_open_menu());

    // Escape still closes a re-opened empty menu.
    EXPECT_TRUE(root.dispatch_key(key(Key::Down)));
    EXPECT_TRUE(bar->has_open_menu());
    EXPECT_TRUE(root.dispatch_key(key(Key::Escape)));
    EXPECT_FALSE(bar->has_open_menu());
}

// Switching between an empty and a populated menu (a mouse click on the bar
// title is the only switch path): Enter on the empty one stays safe, Enter
// on the populated one still activates its item.
TEST(MenuBarTest, MixedEmptyAndPopulatedMenusKeyboardCommit) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    int save_hits = 0;
    auto* bar = root.add_child<MenuBar>();
    bar->set_bounds(0, 0, 400, MenuBar::kBarHeight);
    bar->add_menu("Empty", {});
    bar->add_menu("Edit", {{"Save", [&save_hits] { save_hits++; }}});
    root.set_focus(bar);
    ASSERT_EQ(root.focused_widget(), bar);

    // Before the first draw the hit bands fall back to the per-codepoint
    // estimate (8px/codepoint + 16, content origin 8): "Empty" spans
    // [8, 64), "Edit" [64, 112).
    auto click_bar = [&root](float x) {
        MouseEvent ev;
        ev.type = MouseEventType::Down;
        ev.button = MouseButton::Left;
        ev.pos = {x, 16.0f};
        return root.dispatch_mouse(ev);
    };

    // Keyboard opens menu 0 (the empty one); Enter closes it safely.
    EXPECT_TRUE(root.dispatch_key(key(Key::Down)));
    EXPECT_TRUE(bar->has_open_menu());
    EXPECT_TRUE(root.dispatch_key(key(Key::Enter)));
    EXPECT_FALSE(bar->has_open_menu());

    // Mouse-switch to menu 1 (populated): Enter activates its item.
    EXPECT_TRUE(click_bar(70.0f));
    EXPECT_TRUE(bar->has_open_menu());
    EXPECT_TRUE(root.dispatch_key(key(Key::Enter)));
    EXPECT_FALSE(bar->has_open_menu());
    EXPECT_EQ(save_hits, 1);

    // Switch back to the empty menu: Enter is safe again.
    EXPECT_TRUE(click_bar(20.0f));
    EXPECT_TRUE(bar->has_open_menu());
    EXPECT_TRUE(root.dispatch_key(key(Key::Enter)));
    EXPECT_FALSE(bar->has_open_menu());
    EXPECT_EQ(save_hits, 1); // untouched
}

TEST(MenuBarTest, JoinsTabFocusRing) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* bar = root.add_child<MenuBar>();
    bar->set_bounds(0, 0, 400, MenuBar::kBarHeight);
    bar->add_menu("File", {{"New", nullptr}});
    auto* button = root.add_child<Button>("go", nullptr);
    button->set_bounds(0, 40, 100, 30);

    // Pre-order: the bar joins the focus ring before the button.
    EXPECT_TRUE(bar->focusable);
    EXPECT_TRUE(root.dispatch_key(key(Key::Tab)));
    EXPECT_EQ(root.focused_widget(), bar);
    EXPECT_TRUE(root.dispatch_key(key(Key::Tab)));
    EXPECT_EQ(root.focused_widget(), button);
}