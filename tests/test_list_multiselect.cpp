// ListView multi-selection tests: MouseEvent.mods (Ctrl/Shift) drives
// toggle / range selection on top of the existing single-select click.
// No GL needed: RenderContext builds a plain frame, same pattern as
// test_list_view.cpp.
#include "mgui/widgets/list_view.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <set>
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

void draw_all(WidgetRoot& root, float w = 400, float h = 400) {
    render::Frame frame;
    render::RenderContext rc(atlas());
    root.set_bounds(0, 0, w, h);
    rc.begin_frame(frame, w, h);
    root.draw_tree(rc, Theme{}, false);
    rc.end_frame();
}

render::Frame draw_widget(Widget& w, float ww, float wh) {
    render::Frame frame;
    render::RenderContext rc(atlas());
    rc.begin_frame(frame, ww, wh);
    w.draw(rc, Theme{});
    rc.end_frame();
    return frame;
}

MouseEvent mouse(MouseEventType type, float x, float y,
                 uint8_t mods = ModNone) {
    MouseEvent ev;
    ev.type = type;
    ev.button = MouseButton::Left;
    ev.pos = {x, y};
    ev.mods = mods;
    return ev;
}

// Y center of row i of a header-less ListView (rows start at widget top).
float row_y(size_t i) { return static_cast<float>(i) * 28.0f + 14.0f; }

// Y center of row i of a ListView with a header row (rows start below it).
float hrow_y(size_t i) {
    return ListView::kHeaderHeight + static_cast<float>(i) * 28.0f + 14.0f;
}

std::vector<size_t> make_indices(std::initializer_list<size_t> xs) {
    return std::vector<size_t>(xs);
}

} // namespace

// ---------------------------------------------------------------------------
// Acceptance (5): MouseEvent.mods defaults to 0 (ModNone), so events
// constructed without modifiers are unaffected.
// ---------------------------------------------------------------------------

TEST(ListMultiSelectTest, MouseEventModsDefaultsToZero) {
    MouseEvent ev;
    EXPECT_EQ(ev.mods, 0u);
    EXPECT_EQ(static_cast<int>(ev.mods), ModNone);

    // A default-constructed event carries no modifiers: clicking a row
    // behaves as a plain single-select click.
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* list = root.add_child<ListView>();
    list->set_bounds(0, 0, 200, 400);
    list->set_items({"r0", "r1", "r2", "r3", "r4", "r5"});
    draw_all(root);

    MouseEvent plain;
    plain.type = MouseEventType::Down;
    plain.button = MouseButton::Left;
    plain.pos = {50.0f, row_y(1)};
    root.dispatch_mouse(plain);
    EXPECT_EQ(list->selected(), 1u);
    EXPECT_EQ(list->selected_indices(), make_indices({1}));
}

// ---------------------------------------------------------------------------
// Acceptance (1): Ctrl+click toggles the row in the selection set.
// ---------------------------------------------------------------------------

TEST(ListMultiSelectTest, CtrlClickTogglesRowInSelection) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* list = root.add_child<ListView>();
    list->set_bounds(0, 0, 200, 400); // 10 rows visible (10 * 28 = 280)
    std::vector<std::string> items;
    for (int i = 0; i < 10; ++i) items.push_back("row" + std::to_string(i));
    list->set_items(std::move(items));

    std::vector<size_t> select_hits;
    list->on_select = [&](size_t i) { select_hits.push_back(i); };

    draw_all(root);
    EXPECT_TRUE(list->selected_indices().empty());

    // Ctrl+click an unselected row: it joins the selection.
    EXPECT_TRUE(root.dispatch_mouse(mouse(MouseEventType::Down, 50, row_y(2),
                                          ModCtrl)));
    EXPECT_EQ(list->selected_indices(), make_indices({2}));
    EXPECT_TRUE(list->is_row_selected(2));
    EXPECT_FALSE(list->is_row_selected(3));

    // Ctrl+click the same row again: it leaves the selection (which is now
    // empty, so the primary selected() is npos).
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, row_y(2), ModCtrl));
    EXPECT_TRUE(list->selected_indices().empty());
    EXPECT_EQ(list->selected(), ListView::npos);
    EXPECT_FALSE(list->is_row_selected(2));

    // Ctrl+click further rows: the set accumulates, ascending.
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, row_y(5), ModCtrl));
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, row_y(1), ModCtrl));
    EXPECT_EQ(list->selected_indices(), make_indices({1, 5}));
    EXPECT_EQ(list->selected(), 1u); // primary = most recent toggle

    // on_select fired on every change, carrying the primary row.
    ASSERT_EQ(select_hits.size(), 4u);
    EXPECT_EQ(select_hits[0], 2u);
    EXPECT_EQ(select_hits[1], ListView::npos);
    EXPECT_EQ(select_hits[2], 5u);
    EXPECT_EQ(select_hits[3], 1u);
}

// ---------------------------------------------------------------------------
// Acceptance (2): Shift+click selects the anchor..clicked range inclusive.
// ---------------------------------------------------------------------------

TEST(ListMultiSelectTest, ShiftClickSelectsRangeFromAnchor) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* list = root.add_child<ListView>();
    list->set_bounds(0, 0, 200, 400);
    std::vector<std::string> items;
    for (int i = 0; i < 10; ++i) items.push_back("row" + std::to_string(i));
    list->set_items(std::move(items));
    draw_all(root);

    // Plain click row 3 (anchor), then Shift+click row 6.
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, row_y(3)));
    ASSERT_EQ(list->selected_indices(), make_indices({3}));

    root.dispatch_mouse(mouse(MouseEventType::Down, 50, row_y(6), ModShift));
    EXPECT_EQ(list->selected_indices(), make_indices({3, 4, 5, 6}));
    EXPECT_EQ(list->selected(), 6u); // primary = clicked row
    EXPECT_TRUE(list->is_row_selected(4));
    EXPECT_FALSE(list->is_row_selected(2));
    EXPECT_FALSE(list->is_row_selected(7));

    // A plain click re-anchors: row 1, then Shift+click row 3.
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, row_y(1)));
    ASSERT_EQ(list->selected_indices(), make_indices({1}));
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, row_y(3), ModShift));
    EXPECT_EQ(list->selected_indices(), make_indices({1, 2, 3}));

    // Upward range works too (anchor 6, clicked 3).
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, row_y(6)));
    ASSERT_EQ(list->selected_indices(), make_indices({6}));
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, row_y(3), ModShift));
    EXPECT_EQ(list->selected_indices(), make_indices({3, 4, 5, 6}));

    // Shift+click with no prior anchor selects just the clicked row.
    ListView fresh;
    fresh.set_bounds(0, 0, 200, 400);
    fresh.set_rows({{"a"}, {"b"}, {"c"}, {"d"}, {"e"}});
    fresh.on_mouse(mouse(MouseEventType::Down, 50, row_y(4), ModShift));
    EXPECT_EQ(fresh.selected_indices(), make_indices({4}));
}

// ---------------------------------------------------------------------------
// Acceptance (3): a plain click resets the selection to a single row.
// ---------------------------------------------------------------------------

TEST(ListMultiSelectTest, PlainClickResetsToSingleSelection) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* list = root.add_child<ListView>();
    list->set_bounds(0, 0, 200, 400);
    std::vector<std::string> items;
    for (int i = 0; i < 10; ++i) items.push_back("row" + std::to_string(i));
    list->set_items(std::move(items));

    int select_hits = 0;
    size_t last_selected = 99;
    list->on_select = [&](size_t i) {
        select_hits++;
        last_selected = i;
    };
    draw_all(root);

    // Build a multi-selection {3..6} ...
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, row_y(3)));
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, row_y(6), ModShift));
    ASSERT_EQ(list->selected_indices(), make_indices({3, 4, 5, 6}));

    // ... then a plain click on row 2 collapses it to {2}.
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, row_y(2)));
    EXPECT_EQ(list->selected_indices(), make_indices({2}));
    EXPECT_EQ(list->selected(), 2u);
    EXPECT_FALSE(list->is_row_selected(3));
    EXPECT_FALSE(list->is_row_selected(6));
    // Selection changed -> on_select fired with the new primary.
    EXPECT_GT(select_hits, 0);
    EXPECT_EQ(last_selected, 2u);
}

// ---------------------------------------------------------------------------
// Acceptance (4): selected() keeps working (primary row), and the legacy
// single-select API stays consistent with the multi-selection set.
// ---------------------------------------------------------------------------

TEST(ListMultiSelectTest, SelectedStillReturnsPrimaryRow) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* list = root.add_child<ListView>();
    list->set_bounds(0, 0, 200, 400);
    std::vector<std::string> items;
    for (int i = 0; i < 10; ++i) items.push_back("row" + std::to_string(i));
    list->set_items(std::move(items));
    draw_all(root);

    list->set_selected(4);
    EXPECT_EQ(list->selected(), 4u);
    EXPECT_EQ(list->selected_indices(), make_indices({4}));

    // Ctrl+click adds row 2 without disturbing selected() semantics:
    // the primary becomes the toggled row.
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, row_y(2), ModCtrl));
    EXPECT_EQ(list->selected_indices(), make_indices({2, 4}));
    EXPECT_EQ(list->selected(), 2u);
    EXPECT_TRUE(list->is_row_selected(4));

    // set_selected still replaces the whole selection (single-select API).
    list->set_selected(7);
    EXPECT_EQ(list->selected(), 7u);
    EXPECT_EQ(list->selected_indices(), make_indices({7}));

    // Keyboard navigation stays single-select.
    root.set_focus(list);
    KeyEvent down;
    down.key = Key::Down;
    down.down = true;
    root.dispatch_key(down); // 7 -> 8
    EXPECT_EQ(list->selected(), 8u);
    EXPECT_EQ(list->selected_indices(), make_indices({8}));
}

// ---------------------------------------------------------------------------
// Acceptance (6): every selected row is drawn highlighted -- one accent
// quad per selected row (the existing selection-highlight draw path).
// ---------------------------------------------------------------------------

TEST(ListMultiSelectTest, HighlightQuadsMatchSelectedRows) {
    const Theme theme;
    ListView list;
    list.set_bounds(0, 0, 200, 400); // all 10 rows visible, no header
    std::vector<std::vector<std::string>> rows(10);
    for (size_t i = 0; i < 10; ++i) rows[i] = {"row" + std::to_string(i)};
    list.set_rows(std::move(rows));

    // Count the selection-highlight quads: accent color, full-row rect
    // (widget width - 4 inset), one row tall. solid_rect emits exactly one
    // quad per call (render_context.hpp), radius included in the quad.
    auto count_highlight_quads = [&theme](const render::Frame& f) {
        int n = 0;
        for (const auto& q : f.quads) {
            if (q.texture == render::TextureSlot::Solid &&
                q.color.r == theme.accent.r && q.color.g == theme.accent.g &&
                q.color.b == theme.accent.b && q.color.a == theme.accent.a &&
                std::abs(q.w - 196.0f) < 0.01f &&
                std::abs(q.h - 28.0f) < 0.01f) {
                ++n;
            }
        }
        return n;
    };

    render::Frame f0 = draw_widget(list, 200, 400);
    EXPECT_EQ(count_highlight_quads(f0), 0);
    EXPECT_TRUE(list.selected_indices().empty());

    // Two Ctrl+clicked rows -> two highlight quads.
    list.on_mouse(mouse(MouseEventType::Down, 50, row_y(1), ModCtrl));
    list.on_mouse(mouse(MouseEventType::Down, 50, row_y(3), ModCtrl));
    ASSERT_EQ(list.selected_indices().size(), 2u);
    render::Frame f1 = draw_widget(list, 200, 400);
    EXPECT_EQ(count_highlight_quads(f1),
              static_cast<int>(list.selected_indices().size()));

    // Shift range {0..2} -> three highlight quads, each at its row's y.
    list.on_mouse(mouse(MouseEventType::Down, 50, row_y(0)));
    list.on_mouse(mouse(MouseEventType::Down, 50, row_y(2), ModShift));
    ASSERT_EQ(list.selected_indices(), make_indices({0, 1, 2}));
    render::Frame f2 = draw_widget(list, 200, 400);
    EXPECT_EQ(count_highlight_quads(f2),
              static_cast<int>(list.selected_indices().size()));

    // Each highlight sits exactly at the y of a selected row.
    std::set<float> selected_ys;
    for (const size_t i : list.selected_indices()) {
        selected_ys.insert(list.row_bounds(i).y);
    }
    for (const auto& q : f2.quads) {
        if (q.texture == render::TextureSlot::Solid &&
            q.color.r == theme.accent.r && q.color.g == theme.accent.g &&
            q.color.b == theme.accent.b && q.color.a == theme.accent.a &&
            std::abs(q.w - 196.0f) < 0.01f &&
            std::abs(q.h - 28.0f) < 0.01f) {
            EXPECT_TRUE(selected_ys.count(q.y) > 0)
                << "highlight quad at unexpected y " << q.y;
        }
    }
}

// ---------------------------------------------------------------------------
// Sort invariance: sort_by permutes sel_indices_ with the inverse sort
// permutation. A stable sort only preserves order among equal keys, so the
// permutation can reverse selected rows; the set must be re-sorted to keep
// the "ascending, duplicate-free" invariant is_row_selected (binary_search)
// relies on. Regression: an unsorted set made binary_search miss selected
// rows -> wrong is_row_selected and lost highlight quads until the next
// apply_selection.
// ---------------------------------------------------------------------------

TEST(ListMultiSelectTest, SortAfterMultiSelectKeepsIndicesSorted) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* list = root.add_child<ListView>();
    list->set_bounds(0, 0, 200, 200); // header 28 + 4 rows * 28 = 140
    // Duplicate keys ("b" twice); ascending order: a, b, b, c.
    list->set_rows({{"b"}, {"c"}, {"a"}, {"b"}});
    list->set_column_headers({"Name"});
    draw_all(root);

    // Ctrl+click rows 1 ("c") and 2 ("a"): selection {1, 2}.
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, hrow_y(1), ModCtrl));
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, hrow_y(2), ModCtrl));
    ASSERT_EQ(list->selected_indices(), make_indices({1, 2}));
    ASSERT_EQ(list->selected(), 2u); // primary = most recent toggle

    // Click the column header: ascending sort -> a, b, b, c. The old rows
    // move as 1 -> 3 and 2 -> 0, i.e. the permutation REVERSES the set.
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, 14));
    root.dispatch_mouse(mouse(MouseEventType::Up, 50, 14));
    ASSERT_EQ(list->item_text(0), "a");
    ASSERT_EQ(list->item_text(1), "b");
    ASSERT_EQ(list->item_text(2), "b");
    ASSERT_EQ(list->item_text(3), "c");

    // selected_indices() stays ascending and duplicate-free ...
    EXPECT_TRUE(std::is_sorted(list->selected_indices().begin(),
                               list->selected_indices().end()));
    EXPECT_EQ(list->selected_indices(), make_indices({0, 3}));
    // ... and every originally selected data row resolves through the
    // binary search (before the fix the set was {3, 0}: binary_search(3)
    // misjudged it as unselected, dropping its highlight).
    EXPECT_TRUE(list->is_row_selected(0)); // old row 2 ("a")
    EXPECT_TRUE(list->is_row_selected(3)); // old row 1 ("c")
    EXPECT_FALSE(list->is_row_selected(1));
    EXPECT_FALSE(list->is_row_selected(2));
    // The primary follows its data row too (old row 2 -> new row 0).
    EXPECT_EQ(list->selected(), 0u);
}

TEST(ListMultiSelectTest, SortAfterMultiSelectHighlightQuadsMatch) {
    const Theme theme;
    ListView list;
    list.set_bounds(0, 0, 200, 200); // header 28 + 4 rows * 28 = 140
    list.set_rows({{"b"}, {"c"}, {"a"}, {"b"}});
    list.set_column_headers({"Name"});

    // Same selection-highlight quad predicate as
    // HighlightQuadsMatchSelectedRows: accent color, full-row rect
    // (widget width - 4 inset), one row tall.
    auto count_highlight_quads = [&theme](const render::Frame& f) {
        int n = 0;
        for (const auto& q : f.quads) {
            if (q.texture == render::TextureSlot::Solid &&
                q.color.r == theme.accent.r && q.color.g == theme.accent.g &&
                q.color.b == theme.accent.b && q.color.a == theme.accent.a &&
                std::abs(q.w - 196.0f) < 0.01f &&
                std::abs(q.h - 28.0f) < 0.01f) {
                ++n;
            }
        }
        return n;
    };

    // Ctrl+click rows 1 and 2, then sort ascending via a header click.
    list.on_mouse(mouse(MouseEventType::Down, 50, hrow_y(1), ModCtrl));
    list.on_mouse(mouse(MouseEventType::Down, 50, hrow_y(2), ModCtrl));
    list.on_mouse(mouse(MouseEventType::Down, 50, 14));
    ASSERT_EQ(list.selected_indices().size(), 2u);
    ASSERT_TRUE(std::is_sorted(list.selected_indices().begin(),
                               list.selected_indices().end()));

    // Both selected rows must still draw their accent highlight (before
    // the fix is_row_selected missed one row and only 1 quad was drawn).
    render::Frame f = draw_widget(list, 200, 200);
    EXPECT_EQ(count_highlight_quads(f),
              static_cast<int>(list.selected_indices().size()));

    // Each highlight sits exactly at the y of a selected row (header
    // offset included via row_bounds).
    std::set<float> selected_ys;
    for (const size_t i : list.selected_indices()) {
        selected_ys.insert(list.row_bounds(i).y);
    }
    for (const auto& q : f.quads) {
        if (q.texture == render::TextureSlot::Solid &&
            q.color.r == theme.accent.r && q.color.g == theme.accent.g &&
            q.color.b == theme.accent.b && q.color.a == theme.accent.a &&
            std::abs(q.w - 196.0f) < 0.01f &&
            std::abs(q.h - 28.0f) < 0.01f) {
            EXPECT_TRUE(selected_ys.count(q.y) > 0)
                << "highlight quad at unexpected y " << q.y;
        }
    }
}

TEST(ListMultiSelectTest, SortKeepsShiftAnchorOnSameDataRow) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* list = root.add_child<ListView>();
    list->set_bounds(0, 0, 200, 200);
    list->set_rows({{"b"}, {"c"}, {"a"}, {"b"}});
    list->set_column_headers({"Name"});
    draw_all(root);

    // Ctrl+click rows 1 ("c") and 2 ("a"): the Shift anchor is row 2.
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, hrow_y(1), ModCtrl));
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, hrow_y(2), ModCtrl));

    // Sort ascending: the anchored data row "a" (old row 2) lands at new
    // index 0; the anchor must follow it.
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, 14));
    root.dispatch_mouse(mouse(MouseEventType::Up, 50, 14));
    ASSERT_EQ(list->item_text(0), "a");
    ASSERT_EQ(list->item_text(1), "b");
    ASSERT_EQ(list->item_text(2), "b");

    // Shift+click new row 2 extends from the anchored data row ("a", new
    // index 0) through row 2 -> {0, 1, 2}. A stale/unpermuted anchor (2)
    // would collapse the range to just {2}.
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, hrow_y(2), ModShift));
    EXPECT_EQ(list->selected_indices(), make_indices({0, 1, 2}));
    EXPECT_EQ(list->selected(), 2u); // primary = clicked row
}