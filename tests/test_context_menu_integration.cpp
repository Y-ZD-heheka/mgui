// ContextMenu integration layer: Widget::set_context_menu + the right-button
// routing inside WidgetRoot::dispatch_mouse. No GL needed (pure event/state
// assertions). Covers the acceptance matrix:
//   (1) set_context_menu on a host: Right-Down over the host opens the menu
//       at the cursor and the event is consumed (the host's own on_mouse is
//       not reached)
//   (2) end-to-end: after (1), a Left-Down on a menu row runs the row's
//       action and closes the menu
//   (3) ancestor routing: the menu is attached to a container; Right-Down
//       landing on a descendant opens it
//   (4) no attached menu anywhere on the chain: Right-Down opens nothing,
//       does not crash, and bubbles normally (the host's on_mouse sees it)
//   (5) modal priority: with a modal open, Right-Down outside the modal does
//       not open the context menu (the modal gate runs first)
//   (6) while the menu is open, Right-Down outside the rows follows the
//       menu's own semantics (reposition, clamped) -- no second menu
#include "mgui/widgets/context_menu.hpp"

#include <gtest/gtest.h>

#include <memory>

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

// Records right-button Downs and consumes them, standing in for a host that
// would otherwise handle mouse input itself. Used to prove the routing
// consumes the event before bubbling (and, without a menu, that bubbling
// still happens).
class RecordingHost : public Widget {
public:
    int right_downs = 0;
    bool on_mouse(const MouseEvent& ev) override {
        if (ev.type == MouseEventType::Down &&
            ev.button == MouseButton::Right) {
            ++right_downs;
            return true;
        }
        return Widget::on_mouse(ev);
    }
};

} // namespace

// Menu geometry (no draw pass, so the pre-draw estimate applies): labels
// "New"/"Open"/"Save" -> widest 32px, popup 80x92. Opened at (100, 80) the
// row centers sit at y 98/126/154 (4px top inset, 28px rows) -- same layout
// the component-level test_context_menu.cpp asserts.
constexpr float kOpenX = 100.0f;
constexpr float kOpenY = 80.0f;
constexpr float kRow0Y = 98.0f;
constexpr float kRow1Y = 126.0f;

class ContextMenuIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {
        root_.set_bounds(0, 0, 400, 300); // the client area
        host_ = root_.add_child<RecordingHost>();
        host_->set_bounds(0, 0, 400, 300);
        menu_ = root_.add_child<ContextMenu>();
        menu_->set_items({
            {"New", [this] { new_hits_++; }},
            {"Open", [this] { open_hits_++; }},
            // Disabled row: must never fire.
            {"Save", [this] { save_hits_++; }, false},
        });
        host_->set_context_menu(menu_);
    }

    WidgetRoot root_;
    RecordingHost* host_ = nullptr;
    ContextMenu* menu_ = nullptr;
    int new_hits_ = 0;
    int open_hits_ = 0;
    int save_hits_ = 0;
};

// ---------------------------------------------------------------------------
// (1) Right-Down over the host opens the attached menu at the cursor; the
// event is consumed by the root's routing (the host's own on_mouse never
// sees it).
// ---------------------------------------------------------------------------

TEST_F(ContextMenuIntegrationTest, RightDownOnHostOpensAttachedMenu) {
    EXPECT_FALSE(menu_->is_open());

    EXPECT_TRUE(root_.dispatch_mouse(mouse(MouseEventType::Down, kOpenX,
                                           kOpenY, MouseButton::Right)));

    EXPECT_TRUE(menu_->is_open());
    const RectF pb = menu_->popup_bounds();
    // Plenty of room: the popup origin is exactly the click point.
    EXPECT_FLOAT_EQ(pb.x, kOpenX);
    EXPECT_FLOAT_EQ(pb.y, kOpenY);
    EXPECT_GE(pb.x, 0.0f);
    EXPECT_GE(pb.y, 0.0f);
    EXPECT_LE(pb.right(), 400.0f);
    EXPECT_LE(pb.bottom(), 300.0f);
    // Consumed before bubbling: the host's own handler was not reached.
    EXPECT_EQ(host_->right_downs, 0);
}

// ---------------------------------------------------------------------------
// (2) End-to-end: open via the routing, then a Left-Down on a row runs that
// row's action and closes the menu.
// ---------------------------------------------------------------------------

TEST_F(ContextMenuIntegrationTest, RowClickAfterRoutedOpenActivatesAndCloses) {
    root_.dispatch_mouse(mouse(MouseEventType::Down, kOpenX, kOpenY,
                               MouseButton::Right));
    root_.dispatch_mouse(mouse(MouseEventType::Up, kOpenX, kOpenY,
                               MouseButton::Right));
    ASSERT_TRUE(menu_->is_open());

    // Full click on row 0 ("New"): Down activates (close first, then the
    // action); the trailing Up must not re-fire anything.
    EXPECT_TRUE(root_.dispatch_mouse(mouse(MouseEventType::Down, 120.0f,
                                           kRow0Y)));
    EXPECT_EQ(new_hits_, 1);
    EXPECT_FALSE(menu_->is_open());
    root_.dispatch_mouse(mouse(MouseEventType::Up, 120.0f, kRow0Y));
    EXPECT_EQ(new_hits_, 1);

    // Row 1 ("Open"): reopen through the routing, click, right action runs.
    root_.dispatch_mouse(mouse(MouseEventType::Down, kOpenX, kOpenY,
                               MouseButton::Right));
    ASSERT_TRUE(menu_->is_open());
    EXPECT_TRUE(root_.dispatch_mouse(mouse(MouseEventType::Down, 120.0f,
                                           kRow1Y)));
    EXPECT_EQ(open_hits_, 1);
    EXPECT_EQ(new_hits_, 1);
    EXPECT_EQ(save_hits_, 0);
    EXPECT_FALSE(menu_->is_open());
}

// ---------------------------------------------------------------------------
// (3) Ancestor routing: the menu hangs off a container; Right-Down landing
// on a descendant widget opens it.
// ---------------------------------------------------------------------------

TEST_F(ContextMenuIntegrationTest, RightDownOnDescendantRoutesToAncestorMenu) {
    WidgetRoot rt;
    rt.set_bounds(0, 0, 400, 300);

    int hits = 0;
    auto* menu = rt.add_child<ContextMenu>();
    menu->set_items({{"Act", [&hits] { hits++; }}});

    auto* container = rt.add_child<Widget>();
    container->set_bounds(0, 0, 400, 300);
    container->set_context_menu(menu);

    auto* child = container->add_child<Widget>();
    child->set_bounds(50.0f, 50.0f, 100.0f, 100.0f);

    // Right-Down at (80, 80): inside the child, but the menu is attached to
    // the container -- the parent-chain walk finds it.
    EXPECT_TRUE(rt.dispatch_mouse(mouse(MouseEventType::Down, 80.0f, 80.0f,
                                        MouseButton::Right)));
    EXPECT_TRUE(menu->is_open());
    const RectF pb = menu->popup_bounds();
    EXPECT_FLOAT_EQ(pb.x, 80.0f);
    EXPECT_FLOAT_EQ(pb.y, 80.0f);
    EXPECT_EQ(hits, 0); // nothing activated by the right-click itself
}

// ---------------------------------------------------------------------------
// (4) No menu attached anywhere on the chain: Right-Down opens nothing,
// does not crash, and bubbles normally -- the host's own on_mouse receives
// it.
// ---------------------------------------------------------------------------

TEST_F(ContextMenuIntegrationTest, NoAttachedMenuBubblesNormally) {
    WidgetRoot rt;
    rt.set_bounds(0, 0, 400, 300);

    // A menu exists in the tree but is attached to nothing.
    auto* menu = rt.add_child<ContextMenu>();
    menu->set_items({{"Act", [] {} }});

    auto* host = rt.add_child<RecordingHost>();
    host->set_bounds(0, 0, 400, 300);
    // Deliberately no set_context_menu call.

    EXPECT_TRUE(rt.dispatch_mouse(mouse(MouseEventType::Down, 200.0f, 150.0f,
                                        MouseButton::Right)));
    EXPECT_EQ(host->right_downs, 1); // bubbled to the host's own handler
    EXPECT_FALSE(menu->is_open());   // and nothing opened
}

// ---------------------------------------------------------------------------
// (5) Modal priority: with a modal open, Right-Down outside the modal is
// swallowed by the modal gate -- the context menu must not open.
// ---------------------------------------------------------------------------

TEST_F(ContextMenuIntegrationTest, ModalBlocksContextMenuStrip) {
    auto* modal = root_.add_child<Widget>();
    modal->set_bounds(200.0f, 100.0f, 100.0f, 100.0f);
    root_.open_modal(modal);

    // (50, 50) is over the host but outside the modal: the gate consumes
    // the event before the context-menu routing runs.
    EXPECT_TRUE(root_.dispatch_mouse(mouse(MouseEventType::Down, 50.0f, 50.0f,
                                           MouseButton::Right)));
    EXPECT_FALSE(menu_->is_open());
    EXPECT_EQ(host_->right_downs, 0);
}

// ---------------------------------------------------------------------------
// (6) While the menu is open, Right-Down outside the rows follows the menu's
// own semantics (reposition, clamped into the client area). No second menu
// is involved -- the single attached menu just moves.
// ---------------------------------------------------------------------------

TEST_F(ContextMenuIntegrationTest, RightDownWhileOpenRepositionsExistingMenu) {
    root_.dispatch_mouse(mouse(MouseEventType::Down, kOpenX, kOpenY,
                               MouseButton::Right));
    ASSERT_TRUE(menu_->is_open());

    // (350, 250) is outside the popup rect (100..180, 80..172) but inside
    // the client area; the open menu covers the whole client, so the hit is
    // the menu itself. Existing semantics: reposition at the new point,
    // clamped so the panel stays inside the client.
    EXPECT_TRUE(root_.dispatch_mouse(mouse(MouseEventType::Down, 350.0f,
                                           250.0f, MouseButton::Right)));
    EXPECT_TRUE(menu_->is_open()); // still the one and only menu
    const RectF pb = menu_->popup_bounds();
    EXPECT_LT(pb.x, 350.0f); // clamped left from the anchor
    EXPECT_LT(pb.y, 250.0f);
    EXPECT_GE(pb.x, 0.0f);
    EXPECT_GE(pb.y, 0.0f);
    EXPECT_LE(pb.right(), 400.0f);
    EXPECT_LE(pb.bottom(), 300.0f);
    EXPECT_EQ(new_hits_, 0);
    EXPECT_EQ(open_hits_, 0);
    EXPECT_EQ(save_hits_, 0);
}