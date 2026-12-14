// TreeView tests. No GL needed: RenderContext builds a plain frame, same
// pattern as test_list_view.cpp / test_components.cpp.
#include "mgui/widgets/tree_view.hpp"

#include <gtest/gtest.h>

#include <string>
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

void draw_all(WidgetRoot& root, float w = 800, float h = 600) {
    render::Frame frame;
    render::RenderContext rc(atlas());
    root.set_bounds(0, 0, w, h);
    rc.begin_frame(frame, w, h);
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

KeyEvent key(Key k) {
    KeyEvent ev;
    ev.key = k;
    ev.down = true;
    return ev;
}

bool contains_id(const std::vector<size_t>& ids, size_t id) {
    for (size_t v : ids) {
        if (v == id) return true;
    }
    return false;
}

} // namespace

// ---------------------------------------------------------------------------
// Hierarchy building and node queries
// ---------------------------------------------------------------------------

TEST(TreeViewTest, BuildHierarchyAndQueryNodes) {
    TreeView tree;
    const size_t a = tree.add_root("root-a");
    const size_t a1 = tree.add_child(a, "a1");
    const size_t a2 = tree.add_child(a, "a2");
    const size_t a11 = tree.add_child(a1, "a11"); // grandchild

    EXPECT_EQ(tree.node_count(), 4u);
    // Depth queries: roots are 0, children 1, grandchildren 2.
    EXPECT_EQ(tree.depth_of(a), 0u);
    EXPECT_EQ(tree.depth_of(a1), 1u);
    EXPECT_EQ(tree.depth_of(a11), 2u);
    // Parent links.
    EXPECT_EQ(tree.parent_of(a), TreeView::npos);
    EXPECT_EQ(tree.parent_of(a1), a);
    EXPECT_EQ(tree.parent_of(a11), a1);
    // Labels.
    EXPECT_EQ(tree.label_of(a), "root-a");
    EXPECT_EQ(tree.label_of(a11), "a11");
    // Children queries.
    EXPECT_EQ(tree.child_count(a), 2u);
    EXPECT_EQ(tree.child_count(a1), 1u);
    EXPECT_EQ(tree.child_count(a11), 0u);
    const std::vector<size_t> kids = tree.children_of(a);
    ASSERT_EQ(kids.size(), 2u);
    EXPECT_EQ(kids[0], a1);
    EXPECT_EQ(kids[1], a2);
    // Adding a child makes the parent expandable; fresh nodes are collapsed,
    // so only the root is a visible row until expanded.
    EXPECT_TRUE(tree.is_expandable(a));
    EXPECT_FALSE(tree.is_expandable(a11));
    EXPECT_FALSE(tree.is_expanded(a));
    EXPECT_EQ(tree.row_count(), 1u);
    EXPECT_EQ(tree.row_node(0), a);
    tree.expand(a);
    EXPECT_EQ(tree.row_count(), 3u); // a, a1, a2 (a11 still collapsed)
    EXPECT_EQ(tree.row_node(1), a1);
    // Dead / out-of-range ids answer defensively.
    EXPECT_EQ(tree.depth_of(999), TreeView::npos);
    EXPECT_EQ(tree.parent_of(999), TreeView::npos);
    EXPECT_EQ(tree.label_of(999), "");
    EXPECT_FALSE(tree.is_expandable(999));
    // add_child on a dead parent is refused.
    const size_t dead_parent = a;
    tree.remove(dead_parent);
    EXPECT_EQ(tree.add_child(dead_parent, "x"), TreeView::npos);
}

// ---------------------------------------------------------------------------
// Expand / collapse toggles the visible rows
// ---------------------------------------------------------------------------

TEST(TreeViewTest, ExpandCollapseTogglesVisibleRows) {
    TreeView tree;
    tree.set_bounds(0, 0, 200, 200);
    const size_t a = tree.add_root("A");
    const size_t a1 = tree.add_child(a, "A1");
    const size_t a2 = tree.add_child(a, "A2");
    const size_t b = tree.add_root("B");

    tree.expand(a);
    ASSERT_EQ(tree.row_count(), 4u); // A, A1, A2, B
    EXPECT_EQ(tree.row_node(0), a);
    EXPECT_EQ(tree.row_node(3), b);

    const RectF parent_before = tree.row_bounds(0);

    tree.collapse(a);
    EXPECT_EQ(tree.row_count(), 2u); // A, B -- children gone from rows
    EXPECT_EQ(tree.row_node(0), a);
    EXPECT_EQ(tree.row_node(1), b);
    for (size_t r = 0; r < tree.row_count(); ++r) {
        EXPECT_FALSE(contains_id({tree.row_node(r)}, a1));
        EXPECT_FALSE(contains_id({tree.row_node(r)}, a2));
    }
    // The parent row keeps its position.
    const RectF parent_after = tree.row_bounds(0);
    EXPECT_FLOAT_EQ(parent_after.y, parent_before.y);
    EXPECT_FLOAT_EQ(parent_after.w, parent_before.w);
    EXPECT_FLOAT_EQ(parent_after.h, parent_before.h);

    // Re-expand: children reappear, B shifts back to row 3.
    tree.expand(a);
    ASSERT_EQ(tree.row_count(), 4u);
    EXPECT_EQ(tree.row_node(1), a1);
    EXPECT_EQ(tree.row_node(2), a2);
    EXPECT_EQ(tree.row_node(3), b);

    // toggle() flips the state.
    tree.toggle(a);
    EXPECT_FALSE(tree.is_expanded(a));
    EXPECT_EQ(tree.row_count(), 2u);
    tree.toggle(a);
    EXPECT_TRUE(tree.is_expanded(a));
    EXPECT_EQ(tree.row_count(), 4u);
}

// ---------------------------------------------------------------------------
// Selection and activation callbacks
// ---------------------------------------------------------------------------

TEST(TreeViewTest, SelectionAndActivationCallbacks) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    int select_hits = 0;
    int activate_hits = 0;
    size_t last_selected = 99;
    size_t last_activated = 99;
    auto* tree = root.add_child<TreeView>();
    tree->set_bounds(0, 0, 200, 140);
    const size_t a = tree->add_root("A");
    const size_t a1 = tree->add_child(a, "A1");
    tree->expand(a);
    tree->on_select = [&](size_t id) {
        select_hits++;
        last_selected = id;
    };
    tree->on_activate = [&](size_t id) {
        activate_hits++;
        last_activated = id;
    };

    // Draw once so the tree is fully laid out (test_list_view.cpp pattern).
    draw_all(root);

    // Click the middle of row 1 (A1, y = 28..56): selects, does not activate.
    root.dispatch_mouse(mouse(MouseEventType::Down, 100, 1 * 28 + 14));
    root.dispatch_mouse(mouse(MouseEventType::Up, 100, 1 * 28 + 14));
    EXPECT_EQ(tree->selected(), a1);
    EXPECT_EQ(select_hits, 1);
    EXPECT_EQ(last_selected, a1);
    EXPECT_EQ(activate_hits, 0);

    // Click row 0 (A): selects again.
    root.dispatch_mouse(mouse(MouseEventType::Down, 100, 14));
    root.dispatch_mouse(mouse(MouseEventType::Up, 100, 14));
    EXPECT_EQ(tree->selected(), a);
    EXPECT_EQ(select_hits, 2);
    EXPECT_EQ(last_selected, a);

    // Double click on row 2 (A2? no children here) -- use row 1: two downs
    // within 500 ms on the same row activate it.
    root.dispatch_mouse(mouse(MouseEventType::Down, 100, 1 * 28 + 14));
    root.dispatch_mouse(mouse(MouseEventType::Down, 100, 1 * 28 + 14));
    EXPECT_EQ(tree->selected(), a1);
    EXPECT_EQ(activate_hits, 1);
    EXPECT_EQ(last_activated, a1);

    // Keyboard activation: Enter on the focused selection.
    root.set_focus(tree);
    tree->set_selected(a);
    EXPECT_TRUE(root.dispatch_key(key(Key::Enter)));
    EXPECT_EQ(activate_hits, 2);
    EXPECT_EQ(last_activated, a);
    EXPECT_TRUE(root.dispatch_key(key(Key::Space)));
    EXPECT_EQ(activate_hits, 3);
    EXPECT_EQ(last_activated, a);

    // Clicking the arrow zone toggles instead of selecting: row 0 is A at
    // depth 0, arrow zone x in [8, 26).
    const int hits_before = select_hits;
    root.dispatch_mouse(mouse(MouseEventType::Down, 12, 14));
    EXPECT_FALSE(tree->is_expanded(a));
    EXPECT_EQ(select_hits, hits_before); // no selection change from the arrow
    root.dispatch_mouse(mouse(MouseEventType::Down, 12, 14));
    EXPECT_TRUE(tree->is_expanded(a));
}

// ---------------------------------------------------------------------------
// Keyboard navigation (ListView model + Left/Right collapse/expand)
// ---------------------------------------------------------------------------

TEST(TreeViewTest, KeyboardNavigation) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* tree = root.add_child<TreeView>();
    tree->set_bounds(0, 0, 200, 140); // 5 visible rows
    const size_t a = tree->add_root("A");
    const size_t a1 = tree->add_child(a, "A1");
    const size_t a2 = tree->add_child(a, "A2");
    const size_t b = tree->add_root("B");
    tree->expand(a); // visible rows: A, A1, A2, B
    ASSERT_EQ(tree->row_count(), 4u);

    root.set_focus(tree);
    int activate_hits = 0;
    tree->on_activate = [&](size_t) { activate_hits++; };

    // Down/Up walk the visible rows, clamping at both ends.
    EXPECT_TRUE(root.dispatch_key(key(Key::Down)));
    EXPECT_EQ(tree->selected(), a);
    EXPECT_TRUE(root.dispatch_key(key(Key::Down)));
    EXPECT_EQ(tree->selected(), a1);
    EXPECT_TRUE(root.dispatch_key(key(Key::Down)));
    EXPECT_EQ(tree->selected(), a2);
    EXPECT_TRUE(root.dispatch_key(key(Key::Down)));
    EXPECT_EQ(tree->selected(), b);
    EXPECT_TRUE(root.dispatch_key(key(Key::Down))); // clamp
    EXPECT_EQ(tree->selected(), b);
    EXPECT_TRUE(root.dispatch_key(key(Key::Up)));
    EXPECT_EQ(tree->selected(), a2);
    EXPECT_TRUE(root.dispatch_key(key(Key::Home)));
    EXPECT_EQ(tree->selected(), a);
    EXPECT_TRUE(root.dispatch_key(key(Key::End)));
    EXPECT_EQ(tree->selected(), b);

    // Left climbs to the parent.
    root.dispatch_key(key(Key::Home)); // select A (row 0)
    EXPECT_TRUE(root.dispatch_key(key(Key::Down))); // A1
    EXPECT_EQ(tree->selected(), a1);
    EXPECT_TRUE(root.dispatch_key(key(Key::Left))); // climb to A
    EXPECT_EQ(tree->selected(), a);

    // Left on an expanded node collapses it; Right re-expands.
    EXPECT_TRUE(root.dispatch_key(key(Key::Left))); // collapse A
    EXPECT_FALSE(tree->is_expanded(a));
    EXPECT_EQ(tree->row_count(), 2u); // A, B
    // A is now a collapsed root: Left is consumed without moving.
    EXPECT_TRUE(root.dispatch_key(key(Key::Left)));
    EXPECT_EQ(tree->selected(), a);
    EXPECT_TRUE(root.dispatch_key(key(Key::Right))); // expand A
    EXPECT_TRUE(tree->is_expanded(a));
    EXPECT_EQ(tree->row_count(), 4u);

    // Right on an already-expanded node steps into the first child.
    root.dispatch_key(key(Key::Home)); // A (row 0, expanded)
    EXPECT_TRUE(root.dispatch_key(key(Key::Right)));
    EXPECT_EQ(tree->selected(), a1);

    // Right on a leaf is consumed (no movement).
    root.dispatch_key(key(Key::Home));
    root.dispatch_key(key(Key::Down)); // A1 (leaf)
    EXPECT_TRUE(root.dispatch_key(key(Key::Right)));
    EXPECT_EQ(tree->selected(), a1);

    // Enter activates the selection.
    EXPECT_TRUE(root.dispatch_key(key(Key::Enter)));
    EXPECT_EQ(activate_hits, 1);

    // Unhandled keys keep bubbling (same contract as ListViewTest).
    EXPECT_FALSE(root.dispatch_key(key(Key::F1)));
}

// ---------------------------------------------------------------------------
// Dynamic add/remove at runtime
// ---------------------------------------------------------------------------

TEST(TreeViewTest, HiddenAndDynamicNodes) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* tree = root.add_child<TreeView>();
    tree->set_bounds(0, 0, 200, 140); // 5 visible rows
    draw_all(root);

    const size_t a = tree->add_root("A");
    const size_t a1 = tree->add_child(a, "A1");
    const size_t b = tree->add_root("B");
    tree->expand(a);
    draw_all(root);
    ASSERT_EQ(tree->row_count(), 3u); // A, A1, B
    EXPECT_EQ(tree->row_node(2), b);
    const float b_y_before = tree->row_bounds(2).y;

    // Runtime insert: A2 lands between A1 and B; B shifts down one row.
    const size_t a2 = tree->add_child(a, "A2");
    draw_all(root);
    EXPECT_EQ(tree->node_count(), 4u);
    ASSERT_EQ(tree->row_count(), 4u);
    EXPECT_EQ(tree->row_node(2), a2);
    EXPECT_EQ(tree->row_node(3), b);
    EXPECT_FLOAT_EQ(tree->row_bounds(3).y, b_y_before + tree->row_bounds(0).h);

    // Runtime removal of a middle node: rows compact, ids of survivors stay.
    tree->remove(a1);
    draw_all(root);
    EXPECT_EQ(tree->node_count(), 3u); // A, A2, B (A1 tombstoned)
    ASSERT_EQ(tree->row_count(), 3u);
    EXPECT_EQ(tree->row_node(0), a);
    EXPECT_EQ(tree->row_node(1), a2);
    EXPECT_EQ(tree->row_node(2), b);
    EXPECT_EQ(tree->label_of(a1), ""); // dead id resolves to nothing

    // Selecting a node inside a subtree and removing the subtree root clears
    // the selection without firing on_select.
    int select_hits = 0;
    tree->on_select = [&](size_t) { select_hits++; };
    tree->set_selected(a2);
    ASSERT_EQ(tree->selected(), a2);
    tree->remove(a); // removes A, A2, B? no: A2 is A's child; B is a root
    EXPECT_EQ(tree->selected(), TreeView::npos);
    EXPECT_EQ(select_hits, 0);
    EXPECT_EQ(tree->node_count(), 1u); // only B survives
    ASSERT_EQ(tree->row_count(), 1u);
    EXPECT_EQ(tree->row_node(0), b);

    // Scroll stays clamped after the shrink.
    tree->scroll_to(99);
    EXPECT_GE(tree->scroll_offset(), 0.0f);
    EXPECT_LE(tree->scroll_offset(), 0.0f + 1.0f); // 1 row fits in 140px: no scroll

    // A node hidden under a collapsed parent is not a visible row but keeps
    // its id; expanding brings it back.
    tree->clear();
    const size_t p = tree->add_root("P");
    const size_t c = tree->add_child(p, "C");
    EXPECT_EQ(tree->row_count(), 1u); // P collapsed: C hidden
    bool c_visible = false;
    for (size_t r = 0; r < tree->row_count(); ++r) {
        if (tree->row_node(r) == c) c_visible = true;
    }
    EXPECT_FALSE(c_visible);
    tree->expand(p);
    EXPECT_EQ(tree->row_count(), 2u);
    EXPECT_EQ(tree->row_node(1), c);
}