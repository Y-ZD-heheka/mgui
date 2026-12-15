// Popup edge-clamping: ComboBox / MenuBar dropdowns must stay inside the root
// client area (flip above / clamp-shift, ContextMenu's rule) so every row is
// visible and clickable even when the anchor sits near the window bottom or
// right edge. Mouse events carry client coordinates only, so anything outside
// the client area is unreachable.
#include "mgui/widgets/components.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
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

// Draw the whole tree at the root's CURRENT bounds (unlike the helper in
// test_components.cpp, which forces 800x600): these tests need the real
// client area the popups clamp into.
void draw_root(WidgetRoot& root) {
    render::Frame frame;
    render::RenderContext rc(atlas());
    const RectF r = root.bounds();
    rc.begin_frame(frame, r.w, r.h);
    root.draw_tree(rc, Theme{}, false);
    rc.end_frame();
}

// Measure text with the same baked atlas the draws use.
float measure(const std::string& s) {
    render::Frame frame;
    render::RenderContext rc(atlas());
    rc.begin_frame(frame, 400.0f, 300.0f);
    const float w = rc.text_width(s);
    rc.end_frame();
    return w;
}

MouseEvent mouse(MouseEventType type, float x, float y) {
    MouseEvent ev;
    ev.type = type;
    ev.button = MouseButton::Left;
    ev.pos = {x, y};
    return ev;
}

// The lazily-created overlay popup child (ComboPopup / MenuBar::Popup).
template <typename T>
T* popup_child(Widget* host) {
    for (const auto& c : host->children()) {
        if (auto* t = dynamic_cast<T*>(c.get())) return t;
    }
    return nullptr;
}

} // namespace

// ---------------------------------------------------------------------------
// (1) ComboBox near the bottom edge: flips/clamps inside, rows clickable.
// ---------------------------------------------------------------------------

TEST(PopupClampTest, ComboBoxNearBottomFlipsOrClampsInsideClient) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    size_t picked = 99;
    const std::vector<std::string> items{"alpha", "beta", "gamma", "delta"};
    auto* combo = root.add_child<ComboBox>(
        items, [&](size_t i, const std::string&) { picked = i; });
    // Bottom-anchored: header occupies y 260..290 of the 300px client.
    combo->set_bounds(20, 260, 160, 30);

    root.dispatch_mouse(mouse(MouseEventType::Down, 100, 275)); // open
    ASSERT_TRUE(combo->is_open());
    draw_root(root); // lays out the popup

    ComboPopup* popup = popup_child<ComboPopup>(combo);
    ASSERT_NE(popup, nullptr);
    const RectF pb = popup->absolute_bounds();
    const float h =
        static_cast<float>(items.size()) * ComboBox::kRowHeight + 8.0f; // 120
    EXPECT_FLOAT_EQ(pb.h, h);
    // Whole popup inside the client area.
    EXPECT_GE(pb.y, 0.0f);
    EXPECT_GE(pb.x, 0.0f);
    EXPECT_LE(pb.right(), 400.0f);
    EXPECT_LE(pb.bottom(), 300.0f);
    // Hanging below is impossible (294 + 120 > 300) and there is room above,
    // so the popup must have flipped over the anchor.
    EXPECT_LE(pb.bottom(), combo->absolute_bounds().y);

    // End-to-end reachability: a Left click on row 2 selects it.
    const float cx = pb.x + pb.w * 0.5f;
    const float row_y =
        pb.y + 4.0f + ComboBox::kRowHeight * 2.0f + ComboBox::kRowHeight * 0.5f;
    root.dispatch_mouse(mouse(MouseEventType::Down, cx, row_y));
    root.dispatch_mouse(mouse(MouseEventType::Up, cx, row_y));
    EXPECT_EQ(picked, 2u);
    EXPECT_FALSE(combo->is_open());
    EXPECT_EQ(combo->value(), "gamma");
}

// ---------------------------------------------------------------------------
// (2) ComboBox in the middle: unchanged, still directly below the anchor.
// ---------------------------------------------------------------------------

TEST(PopupClampTest, ComboBoxInMiddleStaysDirectlyBelow) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    const std::vector<std::string> items{"alpha", "beta", "gamma"};
    auto* combo = root.add_child<ComboBox>(items);
    combo->set_bounds(20, 20, 160, 30);

    root.dispatch_mouse(mouse(MouseEventType::Down, 100, 35));
    ASSERT_TRUE(combo->is_open());
    draw_root(root);

    ComboPopup* popup = popup_child<ComboPopup>(combo);
    ASSERT_NE(popup, nullptr);
    const RectF pb = popup->absolute_bounds();
    // Identical to the pre-fix placement: (anchor.x, anchor.bottom + 4).
    EXPECT_FLOAT_EQ(pb.x, 20.0f);
    EXPECT_FLOAT_EQ(pb.y, 54.0f);
    EXPECT_FLOAT_EQ(pb.h, 3.0f * ComboBox::kRowHeight + 8.0f); // 92
    float widest = 0.0f;
    for (const auto& it : items) widest = std::max(widest, measure(it));
    EXPECT_FLOAT_EQ(pb.w, std::max(160.0f, widest + 40.0f));
    EXPECT_LE(pb.bottom(), 300.0f); // comfortably inside anyway
}

// ---------------------------------------------------------------------------
// (3) MenuBar: last dropdown overflows the right edge -> clamped left, and
//     its rows stay clickable.
// ---------------------------------------------------------------------------

TEST(PopupClampTest, MenuBarDropdownClampsToRightEdge) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    int last_action = 0;
    auto* bar = root.add_child<MenuBar>();
    bar->set_bounds(0, 0, 400, 32);
    bar->add_menu("FileMenu", {{"Open", nullptr}, {"Save", nullptr}});
    bar->add_menu("EditMenu", {{"Undo", nullptr}, {"Redo", nullptr}});

    draw_root(root); // fills menu_widths_ with real metrics

    // Where does the last title start, and what label width overflows the
    // client without being wider than it? (Theme padding_small = 8.)
    float ox = 8.0f;
    ox += measure("FileMenu") + 16.0f;
    ox += measure("EditMenu") + 16.0f;
    std::string wide_label;
    float w = 0.0f;
    for (int n = 2;; ++n) {
        wide_label = std::string(static_cast<size_t>(n), 'M');
        w = measure(wide_label) + 48.0f;
        if (ox + w > 400.0f && w < 400.0f) break;
        ASSERT_LT(n, 60) << "could not build an overflowing-but-fitting label";
    }
    bar->add_menu("ViewMenu", {{wide_label, [&last_action] { last_action++; }}});
    draw_root(root);

    // Open the last menu by clicking inside its title band.
    root.dispatch_mouse(mouse(MouseEventType::Down, ox + 5.0f, 16.0f));
    ASSERT_TRUE(bar->has_open_menu());
    draw_root(root); // lays out the popup

    MenuBar::Popup* popup = popup_child<MenuBar::Popup>(bar);
    ASSERT_NE(popup, nullptr);
    const RectF pb = popup->absolute_bounds();
    EXPECT_FLOAT_EQ(pb.w, w);
    EXPECT_GE(pb.x, 0.0f);
    EXPECT_LE(pb.right(), 400.0f); // right edge inside the root width
    EXPECT_FLOAT_EQ(pb.right(), 400.0f); // clamped: it really was pushed left

    // The row is still clickable at the clamped position.
    const float cx = pb.x + pb.w * 0.5f;
    const float row_y =
        pb.y + 4.0f + MenuBar::kItemHeight * 0.5f; // row 0 center
    root.dispatch_mouse(mouse(MouseEventType::Up, cx, row_y));
    EXPECT_EQ(last_action, 1);
    EXPECT_FALSE(bar->has_open_menu());
}

// ---------------------------------------------------------------------------
// (4) MenuBar: menu taller than the space below -> pinned inside (top >= 0),
//     top rows reachable.
// ---------------------------------------------------------------------------

TEST(PopupClampTest, TallMenuBarMenuStaysInsideClientTop) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    int first_action = 0;
    auto* bar = root.add_child<MenuBar>();
    bar->set_bounds(0, 0, 400, 32);
    std::vector<MenuBar::Item> items;
    for (int i = 0; i < 15; ++i) {
        MenuBar::Item it;
        it.label = "Row" + std::to_string(i);
        if (i == 0) it.action = [&first_action] { first_action++; };
        items.push_back(std::move(it));
    }
    bar->add_menu("Tall", std::move(items));

    draw_root(root);
    root.dispatch_mouse(mouse(MouseEventType::Down, 20.0f, 16.0f));
    ASSERT_TRUE(bar->has_open_menu());
    draw_root(root);

    MenuBar::Popup* popup = popup_child<MenuBar::Popup>(bar);
    ASSERT_NE(popup, nullptr);
    const RectF pb = popup->absolute_bounds();
    const float h = 15.0f * MenuBar::kItemHeight + 8.0f; // 428 > 300
    EXPECT_FLOAT_EQ(pb.h, h);
    // Cannot fit below the bar and cannot flip above it (bar at the top):
    // the popup pins to the client top instead of hanging off the bottom.
    EXPECT_GE(pb.y, 0.0f);
    EXPECT_FLOAT_EQ(pb.y, 0.0f);
    EXPECT_GE(pb.x, 0.0f);
    EXPECT_LE(pb.right(), 400.0f);

    // Row 0 sits inside the client now and its action fires on click.
    const float row_y = pb.y + 4.0f + MenuBar::kItemHeight * 0.5f;
    root.dispatch_mouse(mouse(MouseEventType::Up, 50.0f, row_y));
    EXPECT_EQ(first_action, 1);
}

// ---------------------------------------------------------------------------
// (5) ComboBox popup wider than the space to its right: clamped horizontally.
// ---------------------------------------------------------------------------

TEST(PopupClampTest, ComboBoxWidePopupClampsHorizontally) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    size_t picked = 99;
    const std::vector<std::string> items{"short", "MMMMMMMMMMMM"};
    auto* combo = root.add_child<ComboBox>(
        items, [&](size_t i, const std::string&) { picked = i; });
    // Anchor near the right edge: the natural popup width overflows.
    combo->set_bounds(300, 20, 80, 30);

    root.dispatch_mouse(mouse(MouseEventType::Down, 340, 35));
    ASSERT_TRUE(combo->is_open());
    draw_root(root);

    ComboPopup* popup = popup_child<ComboPopup>(combo);
    ASSERT_NE(popup, nullptr);
    const RectF pb = popup->absolute_bounds();
    const float widest = std::max(measure("short"), measure("MMMMMMMMMMMM"));
    EXPECT_FLOAT_EQ(pb.w, std::max(80.0f, widest + 40.0f));
    ASSERT_LT(pb.w, 400.0f); // fits after the clamp
    EXPECT_FLOAT_EQ(pb.right(), 400.0f); // pushed left to the client edge
    EXPECT_GE(pb.x, 0.0f);

    // Row 1 is clickable at the clamped position.
    const float cx = pb.x + pb.w * 0.5f;
    const float row_y =
        pb.y + 4.0f + ComboBox::kRowHeight * 1.0f + ComboBox::kRowHeight * 0.5f;
    root.dispatch_mouse(mouse(MouseEventType::Up, cx, row_y));
    EXPECT_EQ(picked, 1u);
    EXPECT_FALSE(combo->is_open());
}