// Tabs keyboard navigation & focus traversal: Left/Right move the
// highlighted tab (wrapping at both ends), Enter/Space commit the
// highlighted page as active, unfocused/disabled Tabs let keys bubble, and
// the tab bar joins the Tab focus ring. No GL needed (pure event/state
// assertions).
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
// (1) Left/Right move the highlighted tab with wrap-around; the highlight
// starts at the active page and arrows never switch pages by themselves.
// ---------------------------------------------------------------------------

TEST(TabsKeyboardTest, ArrowsMoveHighlightWithWrap) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* tabs = root.add_child<Tabs>(
        std::vector<std::string>{"one", "two", "three"});
    tabs->set_bounds(0, 0, 400, 300);
    for (const char* t : {"page1", "page2", "page3"}) {
        tabs->add_child<Label>(t);
    }

    root.set_focus(tabs);
    ASSERT_EQ(root.focused_widget(), tabs);
    ASSERT_TRUE(tabs->focusable);

    // The highlight starts at the active page.
    EXPECT_EQ(tabs->highlighted(), 0u);
    EXPECT_EQ(tabs->active(), 0u);

    // Right moves the highlight forward; only key-down is consumed.
    EXPECT_TRUE(root.dispatch_key(key(Key::Right)));
    EXPECT_EQ(tabs->highlighted(), 1u);
    EXPECT_FALSE(root.dispatch_key(key(Key::Right, false)));
    EXPECT_EQ(tabs->highlighted(), 1u);

    // Consecutive Rights reach the last tab and wrap back to 0.
    EXPECT_TRUE(root.dispatch_key(key(Key::Right)));
    EXPECT_EQ(tabs->highlighted(), 2u);
    EXPECT_TRUE(root.dispatch_key(key(Key::Right)));
    EXPECT_EQ(tabs->highlighted(), 0u);

    // Left moves in reverse and wraps backwards.
    EXPECT_TRUE(root.dispatch_key(key(Key::Left)));
    EXPECT_EQ(tabs->highlighted(), 2u);
    EXPECT_TRUE(root.dispatch_key(key(Key::Left)));
    EXPECT_EQ(tabs->highlighted(), 1u);

    // Arrow keys never switch pages by themselves.
    EXPECT_EQ(tabs->active(), 0u);

    // Unrelated keys keep bubbling (not consumed, highlight untouched).
    EXPECT_FALSE(root.dispatch_key(key(Key::Up)));
    EXPECT_FALSE(root.dispatch_key(key(Key::Home)));
    EXPECT_EQ(tabs->highlighted(), 1u);
}

// ---------------------------------------------------------------------------
// (2) Enter/Space commit the highlighted page as active end-to-end via
// dispatch: active() changes and layout_pages runs (page visibility flips
// through the existing set_active semantics).
// ---------------------------------------------------------------------------

TEST(TabsKeyboardTest, EnterAndSpaceCommitHighlightedPage) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* tabs = root.add_child<Tabs>(
        std::vector<std::string>{"one", "two", "three"});
    tabs->set_bounds(0, 0, 400, 300);
    auto* p1 = tabs->add_child<Label>("page1");
    auto* p2 = tabs->add_child<Label>("page2");
    auto* p3 = tabs->add_child<Label>("page3");
    tabs->layout_pages(); // first layout: only the active page is visible

    root.set_focus(tabs);
    ASSERT_TRUE(p1->visible);
    EXPECT_FALSE(p2->visible);
    EXPECT_FALSE(p3->visible);

    // Enter commits the highlighted page through set_active/layout_pages.
    EXPECT_TRUE(root.dispatch_key(key(Key::Right))); // highlight -> 1
    EXPECT_EQ(tabs->highlighted(), 1u);
    EXPECT_TRUE(root.dispatch_key(key(Key::Enter)));
    EXPECT_EQ(tabs->active(), 1u);
    EXPECT_EQ(tabs->highlighted(), 1u);
    EXPECT_FALSE(p1->visible); // layout_pages ran: old page hidden
    EXPECT_TRUE(p2->visible);
    EXPECT_FALSE(p3->visible);

    // Space commits too.
    EXPECT_TRUE(root.dispatch_key(key(Key::Right))); // highlight -> 2
    EXPECT_TRUE(root.dispatch_key(key(Key::Space)));
    EXPECT_EQ(tabs->active(), 2u);
    EXPECT_FALSE(p2->visible);
    EXPECT_TRUE(p3->visible);

    // Committing the already-active page is a consumed no-op.
    EXPECT_TRUE(root.dispatch_key(key(Key::Enter)));
    EXPECT_EQ(tabs->active(), 2u);

    // The key-up halves do not re-commit.
    EXPECT_FALSE(root.dispatch_key(key(Key::Enter, false)));
    EXPECT_FALSE(root.dispatch_key(key(Key::Space, false)));
    EXPECT_EQ(tabs->active(), 2u);
}

// ---------------------------------------------------------------------------
// (3) Unfocused Tabs consume nothing: on_key returns false directly, and
// through dispatch the event bubbles past Tabs up to the root.
// ---------------------------------------------------------------------------

TEST(TabsKeyboardTest, UnfocusedTabsLetKeysBubble) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* tabs = root.add_child<Tabs>(
        std::vector<std::string>{"one", "two"});
    tabs->set_bounds(0, 0, 400, 300);
    // A focusable control inside page 0: with it focused, keys bubble
    // through the unfocused Tabs up to the root. A plain Label (marked
    // focusable) consumes no keys, so anything dispatched below must come
    // back unconsumed.
    auto* inner = tabs->add_child<Label>("inner");
    inner->focusable = true;
    inner->set_bounds(0, Tabs::kBarHeight, 100, 30);
    tabs->add_child<Widget>(); // page 1
    tabs->layout_pages();

    // Direct call: an unfocused Tabs consumes nothing.
    EXPECT_FALSE(tabs->on_key(key(Key::Right)));
    EXPECT_FALSE(tabs->on_key(key(Key::Enter)));
    EXPECT_FALSE(tabs->on_key(key(Key::Space)));
    EXPECT_EQ(tabs->active(), 0u);
    EXPECT_EQ(tabs->highlighted(), 0u);

    // End-to-end: focus the inner button; Left/Right/Enter bubble
    // button -> Tabs -> root and are consumed by nobody.
    root.set_focus(inner);
    ASSERT_EQ(root.focused_widget(), inner);
    EXPECT_FALSE(root.dispatch_key(key(Key::Left)));
    EXPECT_FALSE(root.dispatch_key(key(Key::Right)));
    EXPECT_FALSE(root.dispatch_key(key(Key::Enter)));
    EXPECT_EQ(tabs->active(), 0u);
    EXPECT_EQ(tabs->highlighted(), 0u);
}

// ---------------------------------------------------------------------------
// (4) A disabled Tabs ignores Left/Right/Enter/Space entirely: nothing is
// consumed and active()/highlighted() never change.
// ---------------------------------------------------------------------------

TEST(TabsKeyboardTest, DisabledTabsIgnoreKeys) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* tabs = root.add_child<Tabs>(
        std::vector<std::string>{"one", "two", "three"});
    tabs->set_bounds(0, 0, 400, 300);
    tabs->add_child<Label>("page1");
    tabs->add_child<Label>("page2");
    tabs->add_child<Label>("page3");
    tabs->layout_pages();

    root.set_focus(tabs);
    tabs->enabled = false;

    // Direct call: a disabled Tabs consumes nothing.
    EXPECT_FALSE(tabs->on_key(key(Key::Right)));
    EXPECT_FALSE(tabs->on_key(key(Key::Enter)));

    // Through dispatch the keys bubble to the root unconsumed, and the
    // active page and highlight stay put.
    EXPECT_FALSE(root.dispatch_key(key(Key::Right)));
    EXPECT_FALSE(root.dispatch_key(key(Key::Left)));
    EXPECT_FALSE(root.dispatch_key(key(Key::Enter)));
    EXPECT_FALSE(root.dispatch_key(key(Key::Space)));
    EXPECT_EQ(tabs->active(), 0u);
    EXPECT_EQ(tabs->highlighted(), 0u);
}

// ---------------------------------------------------------------------------
// (5) Tab traversal: the tab bar joins the focus ring alongside other
// focusable controls; Tab/Shift+Tab reach it and wrap in both directions.
// ---------------------------------------------------------------------------

TEST(TabsKeyboardTest, TabsJoinTabRing) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* tabs = root.add_child<Tabs>(
        std::vector<std::string>{"one", "two"});
    tabs->set_bounds(0, 0, 400, 200);
    tabs->add_child<Label>("page1"); // pages are not focusable
    tabs->add_child<Label>("page2");
    auto* button = root.add_child<Button>("go", nullptr);
    button->set_bounds(0, 220, 100, 30);

    ASSERT_TRUE(tabs->focusable);

    // Pre-order: Tabs joins the ring before the Button.
    EXPECT_TRUE(root.dispatch_key(key(Key::Tab)));
    EXPECT_EQ(root.focused_widget(), tabs);
    EXPECT_TRUE(root.dispatch_key(key(Key::Tab)));
    EXPECT_EQ(root.focused_widget(), button);

    // Shift+Tab walks back to Tabs and wraps around in both directions.
    EXPECT_TRUE(root.dispatch_key(key(Key::Tab, ModShift)));
    EXPECT_EQ(root.focused_widget(), tabs);
    EXPECT_TRUE(root.dispatch_key(key(Key::Tab, ModShift)));
    EXPECT_EQ(root.focused_widget(), button);

    // With Tabs focused, arrow keys now operate it (ring -> keyboard handoff).
    EXPECT_TRUE(root.dispatch_key(key(Key::Tab)));
    ASSERT_EQ(root.focused_widget(), tabs);
    EXPECT_TRUE(root.dispatch_key(key(Key::Right)));
    EXPECT_EQ(tabs->highlighted(), 1u);
    EXPECT_TRUE(root.dispatch_key(key(Key::Enter)));
    EXPECT_EQ(tabs->active(), 1u);
}