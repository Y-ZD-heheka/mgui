// ListView tests (feature 1). No GL needed: RenderContext builds a plain
// frame, same pattern as test_components.cpp / test_widgets.cpp.
#include "mgui/widgets/list_view.hpp"

#include <gtest/gtest.h>

#include <cmath>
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