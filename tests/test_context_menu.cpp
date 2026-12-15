// ContextMenu: right-click popup menu behavior. No GL needed (pure
// event/state assertions). Covers the acceptance matrix:
//   (1) RightDown opens at the cursor, popup clamped into the client area
//   (2) left click on a row runs its action and closes the menu
//   (3) enabled=false rows do not fire their action
//   (4) keyboard: Up/Down highlight, Enter activates + closes, Escape
//       closes without activating
//   (5) left Down outside the popup closes it
//   (6) Moves across the gap never close the menu (ebd40d2 semantics on
//       the new component)
//   (7) middle-button Down does not open (or disturb) the menu
#include "mgui/widgets/context_menu.hpp"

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

KeyEvent key(Key k, bool down = true, uint8_t mods = ModNone) {
    KeyEvent ev;
    ev.key = k;
    ev.down = down;
    ev.mods = mods;
    return ev;
}

// Host widget forwarding right-button Down to the menu, standing in for
// application code that wires a context menu to a panel/control.
class Host : public Widget {
public:
    ContextMenu* menu = nullptr;
    bool on_mouse(const MouseEvent& ev) override {
        if (menu && ev.type == MouseEventType::Down &&
            ev.button == MouseButton::Right) {
            menu->open_at(ev.pos);
            return true;
        }
        return Widget::on_mouse(ev);
    }
};

} // namespace

// Menu geometry (no draw pass, so the pre-draw estimate applies):
// labels "New"/"Open"/"Save" -> widest 32px, popup 80x92. Opened at
// (100, 80) the rows sit at y [84,112) [112,140) [140,168) with a 4px top
// inset (row_inset_ default == theme.spacing_tiny).
constexpr float kOpenX = 100.0f;
constexpr float kOpenY = 80.0f;
constexpr float kRow0Y = 98.0f; // row centers
constexpr float kRow1Y = 126.0f;
constexpr float kRow2Y = 154.0f;

class ContextMenuTest : public ::testing::Test {
protected:
    void SetUp() override {
        root_.set_bounds(0, 0, 400, 300); // the client area
        host_ = root_.add_child<Host>();
        host_->set_bounds(0, 0, 400, 300);
        menu_ = root_.add_child<ContextMenu>();
        menu_->set_items({
            {"New", [this] { new_hits_++; }},
            {"Open", [this] { open_hits_++; }},
            // Disabled row: the action must never run.
            {"Save", [this] { save_hits_++; }, false},
        });
        host_->menu = menu_;
    }

    // A real right-click on the host: Down (opens via Host::on_mouse) plus
    // the trailing Up (completes the click and clears the root's mouse
    // capture so subsequent Moves route through the open menu).
    void right_down(float x = kOpenX, float y = kOpenY) {
        root_.dispatch_mouse(mouse(MouseEventType::Down, x, y,
                                   MouseButton::Right));
        root_.dispatch_mouse(mouse(MouseEventType::Up, x, y,
                                   MouseButton::Right));
    }

    WidgetRoot root_;
    Host* host_ = nullptr;
    ContextMenu* menu_ = nullptr;
    int new_hits_ = 0;
    int open_hits_ = 0;
    int save_hits_ = 0;
};

// ---------------------------------------------------------------------------
// (1) RightDown opens: is_open(), popup origin == click point, and the
// popup is clamped inside the client area near the edges.
// ---------------------------------------------------------------------------

TEST_F(ContextMenuTest, RightDownOpensPopupAtClickPoint) {
    EXPECT_FALSE(menu_->is_open());

    right_down();

    EXPECT_TRUE(menu_->is_open());
    const RectF pb = menu_->popup_bounds();
    // Plenty of room: the origin is exactly the click point.
    EXPECT_FLOAT_EQ(pb.x, kOpenX);
    EXPECT_FLOAT_EQ(pb.y, kOpenY);
    // The whole popup sits inside the 400x300 client area.
    EXPECT_GE(pb.x, 0.0f);
    EXPECT_GE(pb.y, 0.0f);
    EXPECT_LE(pb.right(), 400.0f);
    EXPECT_LE(pb.bottom(), 300.0f);
    // The open menu takes keyboard focus and covers the client area so
    // outside clicks route through it.
    EXPECT_EQ(root_.focused_widget(), menu_);
    RectF catch_bounds = menu_->absolute_bounds();
    EXPECT_FLOAT_EQ(catch_bounds.x, 0.0f);
    EXPECT_FLOAT_EQ(catch_bounds.y, 0.0f);
    EXPECT_FLOAT_EQ(catch_bounds.w, 400.0f);
    EXPECT_FLOAT_EQ(catch_bounds.h, 300.0f);
}

TEST_F(ContextMenuTest, PopupClampedIntoClientAreaNearEdges) {
    // Anchor near the bottom-right corner: the popup shifts back so the
    // panel stays fully inside the client area (no unconditional placement).
    right_down(380.0f, 280.0f);
    ASSERT_TRUE(menu_->is_open());
    const RectF pb = menu_->popup_bounds();
    EXPECT_LT(pb.x, 380.0f); // clamped left from the anchor
    EXPECT_LT(pb.y, 280.0f);
    EXPECT_GE(pb.x, 0.0f);
    EXPECT_GE(pb.y, 0.0f);
    EXPECT_LE(pb.right(), 400.0f);
    EXPECT_LE(pb.bottom(), 300.0f);

    // A second right-down while open repositions (still clamped).
    right_down(10.0f, 10.0f);
    const RectF pb2 = menu_->popup_bounds();
    EXPECT_FLOAT_EQ(pb2.x, 10.0f);
    EXPECT_FLOAT_EQ(pb2.y, 10.0f);
    EXPECT_TRUE(menu_->is_open());
}

// ---------------------------------------------------------------------------
// (2) Left click on a row runs its action and closes the menu.
// ---------------------------------------------------------------------------

TEST_F(ContextMenuTest, LeftClickRowActivatesAndCloses) {
    right_down();

    // Full click on row 0 ("New"): Down activates (close first, then the
    // action), the trailing Up must not re-fire anything.
    EXPECT_TRUE(root_.dispatch_mouse(mouse(MouseEventType::Down, 120.0f,
                                           kRow0Y)));
    EXPECT_EQ(new_hits_, 1);
    EXPECT_FALSE(menu_->is_open());
    EXPECT_EQ(root_.focused_widget(), nullptr); // focus dropped on close

    root_.dispatch_mouse(mouse(MouseEventType::Up, 120.0f, kRow0Y));
    EXPECT_EQ(new_hits_, 1);

    // Row 1 ("Open") via keyboard-free mouse: reopen, click, check the
    // right action ran.
    right_down();
    EXPECT_TRUE(root_.dispatch_mouse(mouse(MouseEventType::Down, 120.0f,
                                           kRow1Y)));
    EXPECT_EQ(open_hits_, 1);
    EXPECT_EQ(new_hits_, 1);
    EXPECT_FALSE(menu_->is_open());
}

// ---------------------------------------------------------------------------
// (3) enabled=false rows do not fire their action.
// ---------------------------------------------------------------------------

TEST_F(ContextMenuTest, DisabledRowDoesNotFireAction) {
    right_down();

    // Click on the disabled "Save" row: consumed, no action, menu stays
    // open (clicking a disabled item is not a dismissal).
    EXPECT_TRUE(root_.dispatch_mouse(mouse(MouseEventType::Down, 120.0f,
                                           kRow2Y)));
    EXPECT_EQ(save_hits_, 0);
    EXPECT_TRUE(menu_->is_open());

    // The disabled row is also inert for the keyboard: highlight it and
    // press Enter -- nothing fires, the menu stays open.
    root_.dispatch_key(key(Key::Down));
    root_.dispatch_key(key(Key::Down));
    ASSERT_EQ(menu_->highlighted(), 2u);
    EXPECT_FALSE(root_.dispatch_key(key(Key::Enter))); // not consumed
    EXPECT_EQ(save_hits_, 0);
    EXPECT_TRUE(menu_->is_open());

    // Escape still closes it.
    EXPECT_TRUE(root_.dispatch_key(key(Key::Escape)));
    EXPECT_FALSE(menu_->is_open());
    EXPECT_EQ(save_hits_, 0);
}

// ---------------------------------------------------------------------------
// (4) Keyboard: Up/Down move the highlight, Enter activates + closes,
// Escape closes without activating.
// ---------------------------------------------------------------------------

TEST_F(ContextMenuTest, KeyboardNavigateActivateEscape) {
    right_down();
    EXPECT_TRUE(menu_->is_open());
    // Highlight starts on row 0; key-up halves are not consumed.
    EXPECT_EQ(menu_->highlighted(), 0u);
    EXPECT_FALSE(root_.dispatch_key(key(Key::Down, false)));
    EXPECT_EQ(menu_->highlighted(), 0u);

    // Down/Up move the highlight, clamped at both ends.
    EXPECT_TRUE(root_.dispatch_key(key(Key::Down)));
    EXPECT_EQ(menu_->highlighted(), 1u);
    EXPECT_TRUE(root_.dispatch_key(key(Key::Down)));
    EXPECT_EQ(menu_->highlighted(), 2u);
    EXPECT_TRUE(root_.dispatch_key(key(Key::Down))); // clamp at the last row
    EXPECT_EQ(menu_->highlighted(), 2u);
    EXPECT_TRUE(root_.dispatch_key(key(Key::Up)));
    EXPECT_EQ(menu_->highlighted(), 1u);
    EXPECT_TRUE(root_.dispatch_key(key(Key::Up)));
    EXPECT_EQ(menu_->highlighted(), 0u);
    EXPECT_TRUE(root_.dispatch_key(key(Key::Up))); // clamp at the first row
    EXPECT_EQ(menu_->highlighted(), 0u);
    EXPECT_EQ(new_hits_, 0);
    EXPECT_EQ(open_hits_, 0);

    // Step to row 1, then Enter activates the highlighted row and closes;
    // the menu had focus, so the key routed without any explicit set_focus.
    EXPECT_TRUE(root_.dispatch_key(key(Key::Down)));
    ASSERT_EQ(menu_->highlighted(), 1u);
    EXPECT_TRUE(root_.dispatch_key(key(Key::Enter)));
    EXPECT_EQ(open_hits_, 1);
    EXPECT_FALSE(menu_->is_open());

    // Reopen (the menu is closed, so the host sees the right-down again);
    // the highlight resets to row 0. Move, then Escape closes without
    // activating.
    right_down();
    ASSERT_TRUE(menu_->is_open());
    EXPECT_EQ(menu_->highlighted(), 0u);
    EXPECT_TRUE(root_.dispatch_key(key(Key::Down)));
    EXPECT_EQ(menu_->highlighted(), 1u);
    EXPECT_TRUE(root_.dispatch_key(key(Key::Escape)));
    EXPECT_FALSE(menu_->is_open());
    EXPECT_EQ(open_hits_, 1);
    EXPECT_EQ(new_hits_, 0);

    // Enter without any arrow keys activates row 0.
    right_down();
    ASSERT_TRUE(menu_->is_open());
    EXPECT_TRUE(root_.dispatch_key(key(Key::Enter)));
    EXPECT_EQ(new_hits_, 1);
    EXPECT_FALSE(menu_->is_open());
}

// ---------------------------------------------------------------------------
// (5) Left Down outside the popup closes the menu (and is swallowed).
// ---------------------------------------------------------------------------

TEST_F(ContextMenuTest, LeftDownOutsidePopupCloses) {
    right_down();
    ASSERT_TRUE(menu_->is_open());

    // (350, 250) is inside the client area but outside the popup rect
    // (100..180, 80..172).
    EXPECT_TRUE(root_.dispatch_mouse(mouse(MouseEventType::Down, 350.0f,
                                           250.0f)));
    EXPECT_FALSE(menu_->is_open());
    EXPECT_EQ(new_hits_, 0);
    EXPECT_EQ(open_hits_, 0);

    // Reopen and click just outside the popup's right edge.
    right_down();
    ASSERT_TRUE(menu_->is_open());
    const RectF pb = menu_->popup_bounds();
    EXPECT_TRUE(root_.dispatch_mouse(mouse(MouseEventType::Down,
                                           pb.right() + 2.0f, kRow0Y)));
    EXPECT_FALSE(menu_->is_open());
}

// ---------------------------------------------------------------------------
// (6) Regression guard for ebd40d2: Moves across the gap between the
// anchor and the popup never close an open menu.
// ---------------------------------------------------------------------------

TEST_F(ContextMenuTest, MoveAcrossGapDoesNotClose) {
    right_down();
    ASSERT_TRUE(menu_->is_open());

    // Move into the gap above the popup (outside it, inside the client).
    EXPECT_TRUE(root_.dispatch_mouse(mouse(MouseEventType::Move, 120.0f,
                                           60.0f)));
    EXPECT_TRUE(menu_->is_open());
    // Move far away, then back onto a row: still open the whole time.
    root_.dispatch_mouse(mouse(MouseEventType::Move, 390.0f, 290.0f));
    EXPECT_TRUE(menu_->is_open());
    root_.dispatch_mouse(mouse(MouseEventType::Move, 120.0f, kRow1Y));
    EXPECT_TRUE(menu_->is_open());

    // The row is still clickable after the move excursion.
    EXPECT_TRUE(root_.dispatch_mouse(mouse(MouseEventType::Down, 120.0f,
                                           kRow1Y)));
    EXPECT_EQ(open_hits_, 1);
    EXPECT_FALSE(menu_->is_open());
}

// ---------------------------------------------------------------------------
// (7) Middle button is ignored: it does not open the menu, and while the
// menu is open it neither activates nor dismisses.
// ---------------------------------------------------------------------------

TEST_F(ContextMenuTest, MiddleButtonIgnored) {
    // Closed: middle Down does not open.
    root_.dispatch_mouse(mouse(MouseEventType::Down, kOpenX, kOpenY,
                               MouseButton::Middle));
    EXPECT_FALSE(menu_->is_open());

    // Open, then middle-click inside the popup: ignored, menu stays open,
    // no action fires.
    right_down();
    ASSERT_TRUE(menu_->is_open());
    root_.dispatch_mouse(mouse(MouseEventType::Down, 120.0f, kRow0Y,
                               MouseButton::Middle));
    EXPECT_TRUE(menu_->is_open());
    EXPECT_EQ(new_hits_, 0);

    // Middle Down outside the popup does not dismiss it either.
    root_.dispatch_mouse(mouse(MouseEventType::Down, 350.0f, 250.0f,
                               MouseButton::Middle));
    EXPECT_TRUE(menu_->is_open());

    // Left Down still works afterwards (state untouched by the middle
    // clicks).
    EXPECT_TRUE(root_.dispatch_mouse(mouse(MouseEventType::Down, 120.0f,
                                           kRow0Y)));
    EXPECT_EQ(new_hits_, 1);
    EXPECT_FALSE(menu_->is_open());
}