// ListView tests (feature 1). No GL needed: RenderContext builds a plain
// frame, same pattern as test_components.cpp / test_widgets.cpp.
#include "mgui/widgets/list_view.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <string>
#include <utility>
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

render::Frame draw_frame(WidgetRoot& root, float w, float h) {
    render::Frame frame;
    render::RenderContext rc(atlas());
    root.set_bounds(0, 0, w, h);
    rc.begin_frame(frame, w, h);
    root.draw_tree(rc, Theme{}, false);
    rc.end_frame();
    return frame;
}

render::Frame draw_widget(Widget& w, float ww, float wh) {
    render::Frame frame;
    render::RenderContext rc(atlas());
    rc.begin_frame(frame, ww, wh);
    w.draw(rc, Theme{});
    rc.end_frame();
    return frame;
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

bool has_accent_quad(const render::Frame& f, float y, float h) {
    const Theme t;
    for (const auto& q : f.quads) {
        if (q.color.r == t.accent.r && q.color.g == t.accent.g &&
            q.color.b == t.accent.b && q.color.a == t.accent.a &&
            std::abs(q.y - y) < 0.01f && std::abs(q.h - h) < 0.01f) {
            return true;
        }
    }
    return false;
}

} // namespace

// ---------------------------------------------------------------------------
// Data
// ---------------------------------------------------------------------------

TEST(ListViewTest, SetItemsCountsAndText) {
    ListView list;
    list.set_items({"a", "b", "c"});
    EXPECT_EQ(list.item_count(), 3u);
    EXPECT_EQ(list.item_text(1), "b");
    EXPECT_EQ(list.selected(), ListView::npos);
    EXPECT_EQ(list.item_text(9), ""); // out of range: empty
}

// ---------------------------------------------------------------------------
// Mouse selection
// ---------------------------------------------------------------------------

TEST(ListViewTest, ClickSelectsRowAndFiresCallback) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    int select_hits = 0;
    size_t last_selected = 99;
    auto* list = root.add_child<ListView>();
    list->set_bounds(0, 0, 200, 140); // 5 rows of 28px
    list->set_items({"r0", "r1", "r2", "r3", "r4"});
    list->on_select = [&](size_t i) {
        select_hits++;
        last_selected = i;
    };

    // Draw once so the tree is fully laid out (same pattern as
    // test_components.cpp ComboBoxTest.OpenPickClose).
    draw_all(root);

    // Click the middle of row 2 (y = 2*28 .. 3*28).
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, 2 * 28 + 14));
    root.dispatch_mouse(mouse(MouseEventType::Up, 50, 2 * 28 + 14));

    EXPECT_EQ(list->selected(), 2u);
    EXPECT_EQ(select_hits, 1);
    EXPECT_EQ(last_selected, 2u);
}

// ---------------------------------------------------------------------------
// Keyboard navigation
// ---------------------------------------------------------------------------

TEST(ListViewTest, KeyboardNavigation) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* list = root.add_child<ListView>();
    list->set_bounds(0, 0, 200, 140);
    std::vector<std::string> items;
    for (int i = 0; i < 10; ++i) items.push_back("row" + std::to_string(i));
    list->set_items(std::move(items));

    root.set_focus(list);

    EXPECT_TRUE(root.dispatch_key(key(Key::Down)));
    EXPECT_EQ(list->selected(), 0u);
    EXPECT_TRUE(root.dispatch_key(key(Key::Down)));
    EXPECT_EQ(list->selected(), 1u);
    EXPECT_TRUE(root.dispatch_key(key(Key::Up)));
    EXPECT_EQ(list->selected(), 0u);
    // Clamp at the top.
    EXPECT_TRUE(root.dispatch_key(key(Key::Up)));
    EXPECT_EQ(list->selected(), 0u);
    EXPECT_TRUE(root.dispatch_key(key(Key::End)));
    EXPECT_EQ(list->selected(), 9u);
    // Clamp at the bottom.
    EXPECT_TRUE(root.dispatch_key(key(Key::Down)));
    EXPECT_EQ(list->selected(), 9u);
    EXPECT_TRUE(root.dispatch_key(key(Key::Home)));
    EXPECT_EQ(list->selected(), 0u);
    // Unhandled keys keep bubbling.
    EXPECT_FALSE(root.dispatch_key(key(Key::Left)));
}

// ---------------------------------------------------------------------------
// Activation: Enter / Space / double click
// ---------------------------------------------------------------------------

TEST(ListViewTest, EnterSpaceAndDoubleClickActivate) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    int activate_hits = 0;
    size_t last_activated = 99;
    auto* list = root.add_child<ListView>();
    list->set_bounds(0, 0, 200, 140);
    list->set_items({"r0", "r1", "r2", "r3", "r4"});
    list->on_activate = [&](size_t i) {
        activate_hits++;
        last_activated = i;
    };

    root.set_focus(list);
    list->set_selected(3);

    EXPECT_TRUE(root.dispatch_key(key(Key::Enter)));
    EXPECT_EQ(activate_hits, 1);
    EXPECT_EQ(last_activated, 3u);

    EXPECT_TRUE(root.dispatch_key(key(Key::Space)));
    EXPECT_EQ(activate_hits, 2);
    EXPECT_EQ(last_activated, 3u);

    // Double click (two downs on the same row within 500 ms) activates.
    draw_all(root);
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, 2 * 28 + 14));
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, 2 * 28 + 14));
    EXPECT_EQ(list->selected(), 2u);
    EXPECT_EQ(activate_hits, 3);
    EXPECT_EQ(last_activated, 2u);
}

// ---------------------------------------------------------------------------
// Scrolling
// ---------------------------------------------------------------------------

TEST(ListViewTest, ScrollIntoViewAndWheel) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* list = root.add_child<ListView>();
    list->set_bounds(0, 0, 200, 140); // 5 visible rows
    std::vector<std::string> items;
    for (int i = 0; i < 200; ++i) items.push_back("row" + std::to_string(i));
    list->set_items(std::move(items));

    const float max_scroll = 200 * 28.0f - 140.0f; // 5460
    EXPECT_NEAR(list->scroll_offset(), 0.0f, 0.001f);

    // scroll_to(last) puts the last row inside the visible clip.
    list->scroll_to(199);
    EXPECT_NEAR(list->scroll_offset(), max_scroll, 0.001f);
    const RectF last_row = list->row_bounds(199);
    EXPECT_GE(last_row.y, 0.0f);
    EXPECT_LE(last_row.bottom(), 140.0f);

    // Wheel scrolling changes the offset, clamped to [0, max_scroll]
    // (same convention as ScrollView::on_mouse, widgets.cpp).
    MouseEvent wheel = mouse(MouseEventType::Scroll, 50, 50);
    wheel.scroll_delta = 1.0f; // positive = scroll up
    root.dispatch_mouse(wheel);
    EXPECT_LT(list->scroll_offset(), max_scroll);
    EXPECT_GE(list->scroll_offset(), 0.0f);

    // Overscrolling in both directions stays clamped.
    for (int i = 0; i < 50; ++i) root.dispatch_mouse(wheel);
    EXPECT_GE(list->scroll_offset(), 0.0f);
    wheel.scroll_delta = -1.0f;
    for (int i = 0; i < 200; ++i) root.dispatch_mouse(wheel);
    EXPECT_LE(list->scroll_offset(), max_scroll);
    EXPECT_GE(list->scroll_offset(), 0.0f);
}

// ---------------------------------------------------------------------------
// Drawing (no GL: frame quads only)
// ---------------------------------------------------------------------------

TEST(ListViewTest, DrawEmitsRowQuads) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* list = root.add_child<ListView>();
    list->set_bounds(0, 0, 200, 140); // 5 visible rows of 28px
    std::vector<std::string> items;
    for (int i = 0; i < 10; ++i) items.push_back("row" + std::to_string(i));
    list->set_items(std::move(items));

    // Select row 7, which is outside the visible window at scroll == 0.
    list->set_selected(7);

    render::Frame f1 = draw_frame(root, 400, 400);
    EXPECT_FALSE(f1.quads.empty());
    // The off-window row's selection highlight is not emitted (rows outside
    // the scroll window are skipped; the clip would cull them otherwise).
    EXPECT_FALSE(has_accent_quad(f1, list->row_bounds(7).y, 28.0f));

    // Scroll row 7 into view and redraw: its highlight quad appears.
    list->scroll_to(7);
    render::Frame f2 = draw_frame(root, 400, 400);
    const RectF row7 = list->row_bounds(7);
    EXPECT_GE(row7.y, 0.0f);
    EXPECT_LE(row7.bottom(), 140.0f);
    EXPECT_TRUE(has_accent_quad(f2, row7.y, 28.0f));
    // Row-related quads exist for the visible window (background, border,
    // highlight and glyph quads at minimum).
    EXPECT_GT(f2.quads.size(), 5u);
}

// ---------------------------------------------------------------------------
// Theme state effects: row hover highlight, thumb colors
// ---------------------------------------------------------------------------

TEST(ListViewStyleTest, RowHoverHighlightFadesIn) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* list = root.add_child<ListView>();
    list->set_bounds(0, 0, 200, 140);
    list->set_items({"r0", "r1", "r2"});

    const Theme theme;
    // Hover row 1 (y 28..56).
    root.dispatch_mouse(mouse(MouseEventType::Move, 50, 40));
    root.update(1.0f / 60.0f);

    render::Frame f = draw_frame(root, 400, 400);
    // Row hover emits a full-row rect (inset 2px each side) colored between
    // control_bg and control_hover.
    bool hover_found = false;
    for (const auto& q : f.quads) {
        if (std::abs(q.y - 28.0f) < 0.01f && std::abs(q.h - 28.0f) < 0.01f &&
            q.w == 196.0f && q.texture == render::TextureSlot::Solid) {
            EXPECT_GE(q.color.r, theme.control_bg.r);
            EXPECT_LE(q.color.r, theme.control_hover.r);
            hover_found = true;
        }
    }
    EXPECT_TRUE(hover_found) << "row hover quad not emitted";

    // The tween converges and stops animating.
    for (int i = 0; i < 300; ++i) root.update(1.0f / 60.0f);
    EXPECT_FALSE(list->is_animating());

    // After convergence the row shows the full control_hover color.
    render::Frame f2 = draw_frame(root, 400, 400);
    bool full_hover = false;
    for (const auto& q : f2.quads) {
        if (std::abs(q.y - 28.0f) < 0.01f && q.w == 196.0f &&
            q.texture == render::TextureSlot::Solid) {
            EXPECT_EQ(q.color.r, theme.control_hover.r);
            EXPECT_EQ(q.color.g, theme.control_hover.g);
            EXPECT_EQ(q.color.b, theme.control_hover.b);
            full_hover = true;
        }
    }
    EXPECT_TRUE(full_hover);
}

TEST(ListViewStyleTest, ThumbUsesThemeThumbColor) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* list = root.add_child<ListView>();
    list->set_bounds(0, 0, 200, 140);
    std::vector<std::string> items;
    for (int i = 0; i < 20; ++i) items.push_back("row" + std::to_string(i));
    list->set_items(std::move(items));

    const Theme theme;
    render::Frame f = draw_frame(root, 400, 400);
    // The 4px-wide scrollbar thumb carries theme.thumb (was slider_track).
    bool thumb_found = false;
    for (const auto& q : f.quads) {
        if (q.w == 4.0f && q.texture == render::TextureSlot::Solid) {
            EXPECT_EQ(q.color.r, theme.thumb.r);
            EXPECT_EQ(q.color.g, theme.thumb.g);
            EXPECT_EQ(q.color.b, theme.thumb.b);
            EXPECT_EQ(q.color.a, theme.thumb.a);
            thumb_found = true;
        }
    }
    EXPECT_TRUE(thumb_found) << "scrollbar thumb quad not found";
}

// ---------------------------------------------------------------------------
// Column headers & sorting
// ---------------------------------------------------------------------------

// Acceptance (1): with headers set, row_bounds shifts down by kHeaderHeight;
// without headers the row area starts at the widget top (unchanged behavior).
TEST(ListViewTest, ColumnHeadersShiftRowAreaDown) {
    ListView with_headers;
    with_headers.set_bounds(0, 0, 200, 140);
    with_headers.set_rows({{"a", "1"}, {"b", "2"}});
    with_headers.set_column_headers({"Name", "Age"});
    EXPECT_FLOAT_EQ(with_headers.row_bounds(0).y, ListView::kHeaderHeight);
    EXPECT_FLOAT_EQ(with_headers.row_bounds(1).y,
                    ListView::kHeaderHeight + ListView::kDefaultRowHeight);

    ListView no_headers;
    no_headers.set_bounds(0, 0, 200, 140);
    no_headers.set_rows({{"a", "1"}, {"b", "2"}});
    // Identical to the pre-header behavior: rows start at the widget top.
    EXPECT_FLOAT_EQ(no_headers.row_bounds(0).y, 0.0f);
    EXPECT_FLOAT_EQ(no_headers.row_bounds(1).y, ListView::kDefaultRowHeight);
    // No headers means no sort state to report.
    EXPECT_FALSE(no_headers.sort_state().active);
}

// Acceptance (2): clicking the 2nd column header sorts ascending, the next
// click toggles to descending, a third returns to ascending (stable sort),
// with sort_state()/on_sort tracking every step.
TEST(ListViewTest, HeaderClickSortsCyclingDirection) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* list = root.add_child<ListView>();
    list->set_bounds(0, 0, 200, 140); // 2 columns of 100px each
    list->set_rows({{"Charlie", "30"}, {"Alice", "10"}, {"Bob", "20"}});
    list->set_column_headers({"Name", "Age"});

    std::vector<std::pair<size_t, ListView::SortDirection>> sort_hits;
    list->on_sort = [&](size_t col, ListView::SortDirection dir) {
        sort_hits.emplace_back(col, dir);
    };

    draw_all(root);

    // Click the 2nd column header (x in [100, 200), y in the header band).
    root.dispatch_mouse(mouse(MouseEventType::Down, 150, 14));
    root.dispatch_mouse(mouse(MouseEventType::Up, 150, 14));

    // Ascending by Age: 10, 20, 30.
    ASSERT_EQ(list->item_count(), 3u);
    EXPECT_EQ(list->cell_text(0, 1), "10");
    EXPECT_EQ(list->cell_text(1, 1), "20");
    EXPECT_EQ(list->cell_text(2, 1), "30");
    EXPECT_EQ(list->cell_text(0, 0), "Alice");
    const ListView::SortState s1 = list->sort_state();
    EXPECT_TRUE(s1.active);
    EXPECT_EQ(s1.column, 1u);
    EXPECT_TRUE(s1.direction == ListView::SortDirection::Ascending);

    // Second click on the same column: descending.
    root.dispatch_mouse(mouse(MouseEventType::Down, 150, 14));
    root.dispatch_mouse(mouse(MouseEventType::Up, 150, 14));
    EXPECT_EQ(list->cell_text(0, 1), "30");
    EXPECT_EQ(list->cell_text(1, 1), "20");
    EXPECT_EQ(list->cell_text(2, 1), "10");
    const ListView::SortState s2 = list->sort_state();
    EXPECT_TRUE(s2.active);
    EXPECT_EQ(s2.column, 1u);
    EXPECT_TRUE(s2.direction == ListView::SortDirection::Descending);

    // Third click: back to ascending (direction cycles).
    root.dispatch_mouse(mouse(MouseEventType::Down, 150, 14));
    root.dispatch_mouse(mouse(MouseEventType::Up, 150, 14));
    EXPECT_EQ(list->cell_text(0, 1), "10");
    EXPECT_EQ(list->cell_text(1, 1), "20");
    EXPECT_EQ(list->cell_text(2, 1), "30");
    const ListView::SortState s3 = list->sort_state();
    EXPECT_TRUE(s3.active);
    EXPECT_EQ(s3.column, 1u);
    EXPECT_TRUE(s3.direction == ListView::SortDirection::Ascending);

    // on_sort fired once per click with the matching state.
    ASSERT_EQ(sort_hits.size(), 3u);
    EXPECT_EQ(sort_hits[0].first, 1u);
    EXPECT_TRUE(sort_hits[0].second == ListView::SortDirection::Ascending);
    EXPECT_EQ(sort_hits[1].first, 1u);
    EXPECT_TRUE(sort_hits[1].second == ListView::SortDirection::Descending);
    EXPECT_EQ(sort_hits[2].first, 1u);
    EXPECT_TRUE(sort_hits[2].second == ListView::SortDirection::Ascending);

    // Clicking another column restarts at ascending for that column.
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, 14));
    root.dispatch_mouse(mouse(MouseEventType::Up, 50, 14));
    EXPECT_EQ(list->cell_text(0, 0), "Alice");
    EXPECT_EQ(list->cell_text(1, 0), "Bob");
    EXPECT_EQ(list->cell_text(2, 0), "Charlie");
    const ListView::SortState s4 = list->sort_state();
    EXPECT_TRUE(s4.active);
    EXPECT_EQ(s4.column, 0u);
    EXPECT_TRUE(s4.direction == ListView::SortDirection::Ascending);
}

// Acceptance (3): the selection follows the selected data row by identity
// across a sort (and sorting never fires on_select).
TEST(ListViewTest, SortKeepsSelectionOnSameDataRow) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* list = root.add_child<ListView>();
    list->set_bounds(0, 0, 200, 140);
    list->set_rows({{"B", "2"}, {"C", "3"}, {"A", "1"}});
    list->set_column_headers({"Name", "Age"});

    int select_hits = 0;
    list->on_select = [&](size_t) { select_hits++; };

    draw_all(root);

    // Select row 1 ("C") before sorting.
    list->set_selected(1);
    ASSERT_EQ(list->cell_text(list->selected(), 0), "C");

    // Sort ascending by Age (column 1): A(1), B(2), C(3) -- "C" moves to
    // index 2 and must stay selected.
    root.dispatch_mouse(mouse(MouseEventType::Down, 150, 14));
    root.dispatch_mouse(mouse(MouseEventType::Up, 150, 14));

    EXPECT_EQ(list->selected(), 2u);
    EXPECT_EQ(list->cell_text(list->selected(), 0), "C");
    // Sorting alone never notifies selection.
    EXPECT_EQ(select_hits, 0);

    // A descending re-sort keeps following the same row ("C" -> index 0).
    root.dispatch_mouse(mouse(MouseEventType::Down, 150, 14));
    root.dispatch_mouse(mouse(MouseEventType::Up, 150, 14));
    EXPECT_EQ(list->selected(), 0u);
    EXPECT_EQ(list->cell_text(list->selected(), 0), "C");
    EXPECT_EQ(select_hits, 0);
}

// Acceptance (4): header clicks never touch row selection/activation --
// not even a rapid double click on a header (which must not arm the
// double-click tracker for a following row click).
TEST(ListViewTest, HeaderClickDoesNotSelectOrActivateRows) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* list = root.add_child<ListView>();
    list->set_bounds(0, 0, 200, 140);
    list->set_rows({{"Charlie", "30"}, {"Alice", "10"}, {"Bob", "20"}});
    list->set_column_headers({"Name", "Age"});

    int select_hits = 0;
    int activate_hits = 0;
    list->on_select = [&](size_t) { select_hits++; };
    list->on_activate = [&](size_t) { activate_hits++; };

    draw_all(root);

    // Two rapid clicks on the header (a "double click" on the header).
    EXPECT_TRUE(root.dispatch_mouse(mouse(MouseEventType::Down, 150, 14)));
    root.dispatch_mouse(mouse(MouseEventType::Up, 150, 14));
    root.dispatch_mouse(mouse(MouseEventType::Down, 150, 14));
    root.dispatch_mouse(mouse(MouseEventType::Up, 150, 14));

    EXPECT_EQ(list->selected(), ListView::npos);
    EXPECT_EQ(select_hits, 0);
    EXPECT_EQ(activate_hits, 0);

    // A single row click right afterwards selects normally and does NOT
    // activate (the header clicks did not arm the double-click tracker).
    const float row0_y = ListView::kHeaderHeight + 14.0f;
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, row0_y));
    root.dispatch_mouse(mouse(MouseEventType::Up, 50, row0_y));
    EXPECT_EQ(list->selected(), 0u);
    EXPECT_EQ(select_hits, 1);
    EXPECT_EQ(activate_hits, 0);
}

// Acceptance (5): draw-level spot check. With headers set, the header band
// gets its own surface quad and the row-area quads start below it; the
// sorted column draws a direction indicator (three theme-colored bars).
// Without headers none of that appears and row 0 sits at the widget top.
TEST(ListViewTest, HeaderDrawsSurfaceAndIndicatorAboveRows) {
    const Theme theme;
    ListView list;
    list.set_bounds(0, 0, 200, 140);
    list.set_rows({{"Charlie", "30"}, {"Alice", "10"}, {"Bob", "20"}});
    list.set_column_headers({"Name", "Age"});
    list.set_selected(0);

    auto has_header_bg = [&theme](const render::Frame& f) {
        for (const auto& q : f.quads) {
            if (q.texture == render::TextureSlot::Solid &&
                q.color.r == theme.control_bg.r &&
                q.color.g == theme.control_bg.g &&
                q.color.b == theme.control_bg.b &&
                q.color.a == theme.control_bg.a &&
                std::abs(q.y) < 0.01f &&
                std::abs(q.h - ListView::kHeaderHeight) < 0.01f) {
                return true;
            }
        }
        return false;
    };

    render::Frame f = draw_widget(list, 200, 140);
    // Header surface quad spans the header band.
    EXPECT_TRUE(has_header_bg(f)) << "header background quad not emitted";
    // Row-area quads start below the header: row 0's selection highlight
    // sits exactly at the header bottom (y == kHeaderHeight).
    EXPECT_TRUE(has_accent_quad(f, ListView::kHeaderHeight, 28.0f));

    // Sort by column 2 (the widget sits at the origin, so its on_mouse
    // takes client coordinates directly) and redraw: the sorted column's
    // header cell shows the direction indicator (3 bars, h == 2,
    // theme.text_dim, inside the header band only).
    list.on_mouse(mouse(MouseEventType::Down, 150, 14));
    render::Frame fs = draw_widget(list, 200, 140);
    int indicator_bars = 0;
    for (const auto& q : fs.quads) {
        if (q.texture == render::TextureSlot::Solid && q.h == 2.0f &&
            q.color.r == theme.text_dim.r && q.color.g == theme.text_dim.g &&
            q.color.b == theme.text_dim.b && q.y >= 0.0f &&
            q.y + q.h <= ListView::kHeaderHeight + 0.01f) {
            indicator_bars++;
        }
    }
    EXPECT_GE(indicator_bars, 3) << "sort direction indicator not drawn";

    // Without headers: no header-band surface quad, and row 0's highlight
    // sits at the widget top (pre-header behavior).
    ListView plain;
    plain.set_bounds(0, 0, 200, 140);
    plain.set_rows({{"a", "1"}});
    plain.set_selected(0);
    render::Frame f2 = draw_widget(plain, 200, 140);
    EXPECT_FALSE(has_header_bg(f2));
    EXPECT_TRUE(has_accent_quad(f2, 0.0f, 28.0f));
}

// ---------------------------------------------------------------------------
// Empty table with headers: titles + click geometry must survive. Regression
// guard: ncols_ used to be derived from rows_ only, so an empty table with
// headers set drew a bare 28px background strip (ncols_ == 0 -> empty column
// widths -> ncells == 0 in draw_header) and swallowed header clicks without
// ever sorting.
// ---------------------------------------------------------------------------

// Acceptance (1): set_rows({}) + two headers -> the header band carries the
// text quads of BOTH column titles ("Name" = 4 glyphs in column 1, "Age" =
// 3 glyphs in column 2), on top of the background strip.
TEST(ListViewTest, EmptyTableWithHeadersDrawsColumnTitles) {
    const Theme theme;
    ListView list;
    list.set_bounds(0, 0, 200, 140); // 2 columns of 100px each
    list.set_rows({});
    list.set_column_headers({"Name", "Age"});

    render::Frame f = draw_widget(list, 200, 140);

    // The header background strip is still there (pre-fix this was ALL that
    // was drawn).
    bool header_bg = false;
    for (const auto& q : f.quads) {
        if (q.texture == render::TextureSlot::Solid &&
            q.color.r == theme.control_bg.r &&
            q.color.g == theme.control_bg.g &&
            q.color.b == theme.control_bg.b &&
            q.color.a == theme.control_bg.a &&
            std::abs(q.y) < 0.01f &&
            std::abs(q.h - ListView::kHeaderHeight) < 0.01f) {
            header_bg = true;
        }
    }
    EXPECT_TRUE(header_bg) << "header background quad not emitted";

    // With empty rows the ONLY glyph (Atlas) quads in the frame are the
    // header titles: "Name" (4) + "Age" (3) == 7.
    int glyph_quads = 0;
    bool first_col_text = false;  // "Name" starts at x = 10 (column 1)
    bool second_col_text = false; // "Age" starts at x = 110 (column 2)
    for (const auto& q : f.quads) {
        if (q.texture != render::TextureSlot::Atlas) continue;
        glyph_quads++;
        if (q.x < 100.0f) first_col_text = true;
        if (q.x >= 100.0f) second_col_text = true;
    }
    EXPECT_EQ(glyph_quads, 7)
        << "expected one glyph quad per title character";
    EXPECT_TRUE(first_col_text) << "column 1 title text not drawn";
    EXPECT_TRUE(second_col_text) << "column 2 title text not drawn";
}

// Acceptance (2): on the same empty table, clicking the 2nd column header
// area reports an active sort on column 1. With no rows the sort is a safe
// no-op (row order unchanged, nothing selected, no crash), but the click
// must no longer be swallowed.
TEST(ListViewTest, EmptyTableHeaderClickSortsSafely) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* list = root.add_child<ListView>();
    list->set_bounds(0, 0, 200, 140); // 2 columns of 100px each
    list->set_rows({});
    list->set_column_headers({"Name", "Age"});

    int sort_hits = 0;
    size_t last_sort_col = 99;
    list->on_sort = [&](size_t col, ListView::SortDirection) {
        sort_hits++;
        last_sort_col = col;
    };
    int select_hits = 0;
    list->on_select = [&](size_t) { select_hits++; };

    draw_all(root);

    // Click the 2nd column header (x in [100, 200), y in the header band).
    EXPECT_TRUE(root.dispatch_mouse(mouse(MouseEventType::Down, 150, 14)));
    root.dispatch_mouse(mouse(MouseEventType::Up, 150, 14));

    const ListView::SortState s1 = list->sort_state();
    EXPECT_TRUE(s1.active);
    EXPECT_EQ(s1.column, 1u);
    EXPECT_TRUE(s1.direction == ListView::SortDirection::Ascending);
    EXPECT_EQ(list->item_count(), 0u); // row order unchanged: there are none
    EXPECT_EQ(list->selected(), ListView::npos);
    EXPECT_EQ(select_hits, 0); // a header click never touches selection
    ASSERT_EQ(sort_hits, 1);
    EXPECT_EQ(last_sort_col, 1u);

    // A second click on the same column still toggles the direction on the
    // empty table (safe no-op sort, state updates).
    root.dispatch_mouse(mouse(MouseEventType::Down, 150, 14));
    root.dispatch_mouse(mouse(MouseEventType::Up, 150, 14));
    const ListView::SortState s2 = list->sort_state();
    EXPECT_TRUE(s2.active);
    EXPECT_EQ(s2.column, 1u);
    EXPECT_TRUE(s2.direction == ListView::SortDirection::Descending);
    EXPECT_EQ(list->item_count(), 0u);
    EXPECT_EQ(sort_hits, 2);

    // Clicking the 1st column header lands on column 0 (both columns have
    // real hit geometry now).
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, 14));
    root.dispatch_mouse(mouse(MouseEventType::Up, 50, 14));
    const ListView::SortState s3 = list->sort_state();
    EXPECT_TRUE(s3.active);
    EXPECT_EQ(s3.column, 0u);
    EXPECT_TRUE(s3.direction == ListView::SortDirection::Ascending);
}

// Acceptance (4): after set_rows fills the table back in, the header
// geometry and column width allocation match the plain non-empty path
// (rows first, headers second -- the pre-fix behaviour for non-empty data).
// Both routes must produce byte-identical frames.
TEST(ListViewTest, HeadersWithEmptyRowsThenRowsMatchesPlainLayout) {
    const std::vector<std::vector<std::string>> kRows = {
        {"Charlie", "30"}, {"Alice", "10"}};

    // Route A: headers first, empty rows, then the real rows (fixed path).
    WidgetRoot ra;
    ra.set_bounds(0, 0, 400, 400);
    auto* a = ra.add_child<ListView>();
    a->set_bounds(0, 0, 200, 140);
    a->set_column_headers({"Name", "Age"});
    a->set_rows({});
    a->set_rows(kRows);

    // Route B: rows first, headers second (the plain path).
    WidgetRoot rb;
    rb.set_bounds(0, 0, 400, 400);
    auto* b = rb.add_child<ListView>();
    b->set_bounds(0, 0, 200, 140);
    b->set_rows(kRows);
    b->set_column_headers({"Name", "Age"});

    render::Frame fa = draw_frame(ra, 400, 400);
    render::Frame fb = draw_frame(rb, 400, 400);
    ASSERT_EQ(fa.quads.size(), fb.quads.size());
    for (size_t i = 0; i < fa.quads.size(); ++i) {
        const render::Quad& qa = fa.quads[i];
        const render::Quad& qb = fb.quads[i];
        ASSERT_EQ(static_cast<int>(qa.texture), static_cast<int>(qb.texture))
            << "quad " << i;
        ASSERT_FLOAT_EQ(qa.x, qb.x) << "quad " << i;
        ASSERT_FLOAT_EQ(qa.y, qb.y) << "quad " << i;
        ASSERT_FLOAT_EQ(qa.w, qb.w) << "quad " << i;
        ASSERT_FLOAT_EQ(qa.h, qb.h) << "quad " << i;
        ASSERT_EQ(qa.color.r, qb.color.r) << "quad " << i;
        ASSERT_EQ(qa.color.g, qb.color.g) << "quad " << i;
        ASSERT_EQ(qa.color.b, qb.color.b) << "quad " << i;
        ASSERT_EQ(qa.color.a, qb.color.a) << "quad " << i;
    }

    // Sanity on the shared geometry: even split -> 100px columns, so the
    // 2nd column's header title glyphs start past the midpoint, and both
    // columns' header titles are drawn. Header titles are clipped to the
    // header cells (clip band == [0, kHeaderHeight]); row text is clipped
    // to the row area below (clip_y >= kHeaderHeight), so the clip rect --
    // not the raw quad y -- separates the two (a row-0 glyph's unclipped
    // rect can reach a few px above the row-area top).
    int header_glyphs = 0;
    bool second_col = false;
    for (const auto& q : fa.quads) {
        if (q.texture != render::TextureSlot::Atlas || q.clip_h <= 0.0f) {
            continue;
        }
        if (q.clip_y + q.clip_h <= ListView::kHeaderHeight + 0.01f) {
            header_glyphs++;
            if (q.x >= 100.0f) second_col = true;
        }
    }
    EXPECT_EQ(header_glyphs, 7); // "Name" (4) + "Age" (3)
    EXPECT_TRUE(second_col);
}

// Virtualization guard: per-frame work must depend on the visible window,
// not on the total row count (draw used to scan every row for the column
// count, making huge lists steal frame budget).
TEST(ListViewTest, FrameCostIndependentOfTotalRows) {
    // Identical cell text at every row: the compared quantity is quad count,
    // and varying digit counts would change glyph quads, not frame cost.
    auto make_rows = [](size_t n) {
        std::vector<std::vector<std::string>> rows(n);
        for (size_t i = 0; i < n; ++i) {
            rows[i] = {"row", "cell", "x"};
        }
        return rows;
    };

    ListView small;
    small.set_bounds(0, 0, 400, 300);
    small.set_rows(make_rows(200));
    small.scroll_to(100);
    render::Frame fa = draw_widget(small, 400, 300);

    ListView big;
    big.set_bounds(0, 0, 400, 300);
    big.set_rows(make_rows(200000));
    big.scroll_to(100000);
    render::Frame fb = draw_widget(big, 400, 300);

    EXPECT_EQ(fa.quads.size(), fb.quads.size());
    EXPECT_GT(fa.quads.size(), 0u);
}

// ---------------------------------------------------------------------------
// Scroll-offset re-clamping when the row viewport changes
//
// Regression guard: scroll_ used to be re-clamped only inside set_scroll
// (wheel/key/thumb paths) and set_rows. Growing row_view_height() -- e.g.
// set_column_headers({}) frees the kHeaderHeight band, or set_bounds makes
// the widget taller -- shrinks max_scroll() while scroll_ can stay above it,
// leaving a bottom-underflow: the rows get an empty band at the bottom and
// v_thumb_rect() computes a thumb_y past the widget bottom (the thumb is
// drawn after the row clip is popped, with no clip of its own, so it would
// overlap siblings). The fix re-clamps in set_column_headers and every
// on_update (ScrollView pattern, widgets.cpp ScrollView::on_update).
// ---------------------------------------------------------------------------

// Acceptance (1) + long-list variant: a list scrolled to the very bottom,
// then set_column_headers({}) (viewport grows by kHeaderHeight -> max_scroll
// shrinks) must be re-clamped by on_update.
TEST(ListViewTest, ClearHeadersReclampsScrollAtBottom) {
    // Small case: new max_scroll collapses to exactly 0.
    ListView small;
    small.set_bounds(0, 0, 200, 140);
    small.set_rows({{"a"}, {"b"}, {"c"}, {"d"}, {"e"}}); // 5 rows x 28px
    small.set_column_headers({"Name"});
    small.scroll_to(4);
    // With headers: view = 140 - 28 = 112, max_scroll = 140 - 112 = 28.
    ASSERT_NEAR(small.scroll_offset(), 28.0f, 0.001f);

    small.set_column_headers({});
    small.on_update(1.0f / 60.0f);
    // Viewport is now the full 140px: all rows fit, max_scroll == 0, and the
    // stale bottom offset must be clamped away (== 0).
    EXPECT_NEAR(small.scroll_offset(), 0.0f, 0.001f);
    // No bottom empty band: the last row's bottom is flush with the widget
    // bottom (pre-fix, scroll stayed at 28 and the last row ended 28px high,
    // leaving an empty strip).
    const RectF small_last = small.row_bounds(4);
    EXPECT_NEAR(small_last.y, 4.0f * 28.0f, 0.001f);
    EXPECT_NEAR(small_last.bottom(), 140.0f, 0.001f);

    // Long-list case: clamped onto the new (non-zero) max_scroll, and the
    // last row lands inside the (now taller) visible area.
    ListView list;
    list.set_bounds(0, 0, 200, 140);
    std::vector<std::string> items;
    for (int i = 0; i < 200; ++i) items.push_back("row" + std::to_string(i));
    list.set_items(std::move(items));
    list.set_column_headers({"Name"});
    const float ms_with_headers = 200 * 28.0f - (140.0f - 28.0f); // 5488
    list.scroll_to(199);
    ASSERT_NEAR(list.scroll_offset(), ms_with_headers, 0.001f);

    list.set_column_headers({});
    list.on_update(1.0f / 60.0f);
    const float ms_no_headers = 200 * 28.0f - 140.0f; // 5460
    EXPECT_LE(list.scroll_offset(), ms_no_headers + 0.001f);
    EXPECT_NEAR(list.scroll_offset(), ms_no_headers, 0.001f);
    const RectF last_row = list.row_bounds(199);
    EXPECT_GE(last_row.y, 0.0f);
    EXPECT_LE(last_row.bottom(), 140.0f);
    EXPECT_NEAR(last_row.bottom(), 140.0f, 0.001f);
}

// Acceptance (2): growing the widget via set_bounds (viewport taller ->
// max_scroll smaller) is re-clamped by on_update; a normal in-range scroll
// is left untouched by the same call (no spurious clamping).
TEST(ListViewTest, GrowViewportReclampsScrollOnUpdate) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* list = root.add_child<ListView>();
    list->set_bounds(0, 0, 200, 140);
    std::vector<std::string> items;
    for (int i = 0; i < 200; ++i) items.push_back("row" + std::to_string(i));
    list->set_items(std::move(items));

    const float ms_140 = 200 * 28.0f - 140.0f; // 5460
    list->scroll_to(199);
    ASSERT_NEAR(list->scroll_offset(), ms_140, 0.001f);

    // Taller widget: viewport 180 -> max_scroll 5420. set_bounds is a plain
    // setter, so scroll_ is still the stale 5460 before the next update.
    list->set_bounds(0, 0, 200, 180);
    ASSERT_GT(list->scroll_offset(), 200 * 28.0f - 180.0f);
    list->on_update(1.0f / 60.0f);
    EXPECT_NEAR(list->scroll_offset(), 200 * 28.0f - 180.0f, 0.001f);
    // The last row is now flush with the taller widget bottom.
    EXPECT_NEAR(list->row_bounds(199).bottom(), 180.0f, 0.001f);

    // In-range offset survives on_update unchanged (guard against the
    // re-clamp disturbing normal scrolling).
    list->scroll_to(50);
    const float in_range = list->scroll_offset();
    ASSERT_LT(in_range, 200 * 28.0f - 180.0f);
    list->on_update(1.0f / 60.0f);
    EXPECT_FLOAT_EQ(list->scroll_offset(), in_range);
}

// Acceptance (3): after the re-clamp the vertical thumb geometry stays
// inside the widget. v_thumb_rect() is private, so the thumb is located in
// the drawn frame as the 4px-wide solid quad (same identification as
// ThumbUsesThemeThumbColor) -- pre-fix its bottom extended past the widget
// bottom (scroll_/max_scroll > 1 pushed thumb_y beyond the travel end).
TEST(ListViewTest, ThumbStaysInsideWidgetAfterReclamp) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* list = root.add_child<ListView>();
    list->set_bounds(0, 0, 200, 140);
    std::vector<std::string> items;
    for (int i = 0; i < 200; ++i) items.push_back("row" + std::to_string(i));
    list->set_items(std::move(items));
    list->set_column_headers({"Name"});
    list->scroll_to(199); // bottom with headers: 5488

    // Clear headers: max_scroll drops to 5460 while scroll_ sits at 5488
    // until the update re-clamps it.
    list->set_column_headers({});
    list->on_update(1.0f / 60.0f);
    ASSERT_NEAR(list->scroll_offset(), 200 * 28.0f - 140.0f, 0.001f);

    render::Frame f = draw_frame(root, 400, 400);
    int thumb_quads = 0;
    for (const auto& q : f.quads) {
        if (q.w != 4.0f || q.texture != render::TextureSlot::Solid) continue;
        thumb_quads++;
        // Widget sits at the origin with height 140: the thumb must not
        // extend past its bottom edge.
        EXPECT_LE(q.y, 140.0f + 0.01f) << "thumb top below widget bottom";
        EXPECT_LE(q.y + q.h, 140.0f + 0.01f)
            << "thumb extends past the widget bottom";
        EXPECT_GE(q.y, -0.01f);
    }
    EXPECT_GT(thumb_quads, 0) << "scrollbar thumb quad not found";
}