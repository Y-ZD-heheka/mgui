// Keyboard/char dispatch must honor the enabled gate the same way mouse
// dispatch does (widgets.cpp bubbles skip disabled widgets): a focused
// TextBox disabled after gaining focus must not edit its text via arrows/
// Backspace/Delete or character input, a disabled focused control must not
// consume keys (events bubble past it to its parent), and enabled controls
// plus Tab navigation must behave exactly as before. No GL needed.
#include "mgui/widgets/components.hpp"
#include "mgui/widgets/controls.hpp"

#include <gtest/gtest.h>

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

// Spy widget that records (and optionally consumes) key/char events so the
// bubble path can be observed directly.
class SpyWidget : public Widget {
public:
    bool consume_key = true;
    bool consume_char = true;
    int key_hits = 0;
    int char_hits = 0;

    bool on_key(const KeyEvent& /*ev*/) override {
        if (!consume_key) return false;
        key_hits++;
        return true;
    }
    bool on_char(uint32_t /*codepoint*/) override {
        if (!consume_char) return false;
        char_hits++;
        return true;
    }
};

} // namespace

// ---------------------------------------------------------------------------
// (1) A TextBox focused then disabled receives no keys/chars: text unchanged.
// ---------------------------------------------------------------------------

TEST(DisabledInputTest, DisabledFocusedTextBoxIgnoresKeysAndChars) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* box = root.add_child<TextBox>("");
    box->set_bounds(0, 0, 200, 30);
    box->set_text("abc");
    root.set_focus(box);
    ASSERT_EQ(root.focused_widget(), box);

    // Sanity before disabling: editing works while enabled.
    EXPECT_TRUE(box->on_key(key(Key::Home)));
    EXPECT_TRUE(box->on_key(key(Key::Backspace))); // no-op at caret 0
    EXPECT_EQ(box->text(), "abc");
    EXPECT_TRUE(box->on_char('z'));
    EXPECT_EQ(box->text(), "zabc");

    // Disable while focused.
    box->enabled = false;

    // Arrow keys and Home/End must not move the caret through dispatch.
    for (Key k : {Key::Left, Key::Right, Key::Home, Key::End, Key::Down,
                  Key::Up}) {
        EXPECT_FALSE(root.dispatch_key(key(k))) << "key " << static_cast<int>(k);
    }
    EXPECT_EQ(box->caret(), 1u); // untouched since 'z' insert

    // Backspace/Delete must not delete anything.
    EXPECT_FALSE(root.dispatch_key(key(Key::Backspace)));
    EXPECT_FALSE(root.dispatch_key(key(Key::Delete)));
    EXPECT_EQ(box->text(), "zabc");

    // Characters must not be inserted.
    EXPECT_FALSE(root.dispatch_key(key(Key::End)));
    EXPECT_FALSE(root.dispatch_char('x'));
    EXPECT_FALSE(root.dispatch_char('1'));
    EXPECT_EQ(box->text(), "zabc");

    // Key-up events stay inert too.
    EXPECT_FALSE(root.dispatch_key(key(Key::Backspace, false)));
    EXPECT_EQ(box->text(), "zabc");
}

// ---------------------------------------------------------------------------
// (2) A disabled focused control consumes nothing: the key bubbles past it
//     to its parent instead (same gating as dispatch_mouse).
// ---------------------------------------------------------------------------

TEST(DisabledInputTest, DisabledFocusedControlDoesNotConsumeKeys) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* parent = root.add_child<SpyWidget>();
    parent->set_bounds(0, 0, 400, 300);
    auto* child = parent->add_child<SpyWidget>();
    child->set_bounds(0, 0, 100, 30);
    child->enabled = false;
    root.set_focus(child);
    ASSERT_EQ(root.focused_widget(), child);

    // Key: child is skipped, parent consumes.
    EXPECT_TRUE(root.dispatch_key(key(Key::Space)));
    EXPECT_EQ(child->key_hits, 0);
    EXPECT_EQ(parent->key_hits, 1);

    // Char: same skip past the disabled child.
    EXPECT_TRUE(root.dispatch_char('q'));
    EXPECT_EQ(child->char_hits, 0);
    EXPECT_EQ(parent->char_hits, 1);

    // With the parent not consuming either, the event reaches the root and
    // is reported unconsumed -- the disabled child still never sees it.
    parent->consume_key = false;
    parent->consume_char = false;
    EXPECT_FALSE(root.dispatch_key(key(Key::Enter)));
    EXPECT_FALSE(root.dispatch_char('w'));
    EXPECT_EQ(child->key_hits, 0);
    EXPECT_EQ(child->char_hits, 0);
}

// ---------------------------------------------------------------------------
// (3) Enabled controls are unaffected: a focused TextBox edits normally.
// ---------------------------------------------------------------------------

TEST(DisabledInputTest, EnabledFocusedTextBoxStillEdits) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* box = root.add_child<TextBox>("");
    box->set_bounds(0, 0, 200, 30);
    root.set_focus(box);
    ASSERT_EQ(root.focused_widget(), box);

    EXPECT_TRUE(root.dispatch_char('h'));
    EXPECT_TRUE(root.dispatch_char('i'));
    EXPECT_EQ(box->text(), "hi");
    EXPECT_EQ(box->caret(), 2u);

    EXPECT_TRUE(root.dispatch_key(key(Key::Left)));
    EXPECT_EQ(box->caret(), 1u);
    EXPECT_TRUE(root.dispatch_key(key(Key::Backspace)));
    EXPECT_EQ(box->text(), "i");

    // Re-enabling a previously disabled TextBox restores editing.
    box->enabled = false;
    EXPECT_FALSE(root.dispatch_char('!'));
    EXPECT_EQ(box->text(), "i");
    box->enabled = true;
    EXPECT_TRUE(root.dispatch_key(key(Key::End)));
    EXPECT_TRUE(root.dispatch_char('!'));
    EXPECT_EQ(box->text(), "i!");
}

// ---------------------------------------------------------------------------
// (4) Tab navigation is unaffected: the root is always enabled, Tab still
//     cycles focus and the disabled widget stays out of the ring.
// ---------------------------------------------------------------------------

TEST(DisabledInputTest, TabNavigationStillWorksAroundDisabledWidget) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* a = root.add_child<TextBox>("");
    a->set_bounds(0, 0, 200, 30);
    auto* dead = root.add_child<TextBox>("");
    dead->set_bounds(0, 40, 200, 30);
    dead->enabled = false;
    auto* b = root.add_child<TextBox>("");
    b->set_bounds(0, 80, 200, 30);

    root.set_focus(a);
    EXPECT_TRUE(root.dispatch_key(key(Key::Tab)));
    EXPECT_EQ(root.focused_widget(), b); // disabled `dead` skipped
    EXPECT_TRUE(root.dispatch_key(key(Key::Tab)));
    EXPECT_EQ(root.focused_widget(), a); // wraps around

    // Focus a disabled TextBox directly (e.g. it was focused before being
    // disabled): Tab must still move focus onward, not get stuck.
    root.set_focus(dead);
    EXPECT_TRUE(root.dispatch_key(key(Key::Tab)));
    EXPECT_EQ(root.focused_widget(), a);
}

// ---------------------------------------------------------------------------
// Disabled guard also holds on direct on_key/on_char calls (defense in
// depth, matching SpinBox::on_key).
// ---------------------------------------------------------------------------

TEST(DisabledInputTest, DirectTextBoxCallsStayInertWhenDisabled) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* box = root.add_child<TextBox>("");
    box->set_text("ab");
    root.set_focus(box);
    box->enabled = false;

    EXPECT_FALSE(box->on_key(key(Key::Backspace)));
    EXPECT_FALSE(box->on_key(key(Key::Delete)));
    EXPECT_FALSE(box->on_key(key(Key::Left)));
    EXPECT_FALSE(box->on_char('c'));
    EXPECT_EQ(box->text(), "ab");
}