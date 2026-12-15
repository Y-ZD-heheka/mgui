// Popup internal scrolling & height caps: long ComboBox / MenuBar /
// ContextMenu lists cap their panel to the client area (minus a safety
// margin) and scroll inside it (wheel + keyboard auto-scroll), so every row
// stays visible and clickable. Short lists (panel <= client) keep their
// historical geometry exactly (height == items*row + 8, no scroll, wheel
// events keep bubbling).
//
// Acceptance matrix:
//   (1) 400x300 root, 100-item ComboBox: popup height <= 300; wheel to the
//       bottom, then clicking the last row selects item 100 (end-to-end)
//   (2) same scene via keyboard: 120 Down presses keep the highlighted row
//       inside the visible band (highlight index and scroll offset stay in
//       sync); the last row is reachable (Enter commits it)
//   (3) MenuBar, 30 items in a 200px-high root: panel inside the client;
//       wheel scroll, then clicking the last item runs its action
//   (4) ContextMenu, 50 items: same pattern (wheel or keyboard to the
//       bottom, then the last row activates)
//   (5) no regression: 5-item popups keep height items*row + 8 exactly and
//       do not scroll
#include "mgui/widgets/components.hpp"
#include "mgui/widgets/context_menu.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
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

// Draw the whole tree at the root's CURRENT bounds (the real client area).
void draw_root(WidgetRoot& root) {
    render::Frame frame;
    render::RenderContext rc(atlas());
    const RectF r = root.bounds();
    rc.begin_frame(frame, r.w, r.h);
    root.draw_tree(rc, Theme{}, false);
    rc.end_frame();
}

MouseEvent mouse(MouseEventType type, float x, float y,
                 MouseButton button = MouseButton::Left) {
    MouseEvent ev;
    ev.type = type;
    ev.button = button;
    ev.pos = {x, y};
    return ev;
}

// Wheel event: positive scroll_delta == scroll up (event.hpp convention,
// same as the platform's WM_MOUSEWHEEL mapping); negative scrolls down.
MouseEvent scroll_at(float x, float y, float delta) {
    MouseEvent ev;
    ev.type = MouseEventType::Scroll;
    ev.button = MouseButton::Left;
    ev.pos = {x, y};
    ev.scroll_delta = delta;
    return ev;
}

KeyEvent key(Key k) {
    KeyEvent ev;
    ev.key = k;
    ev.down = true;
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

// Host widget forwarding right-button Down to the menu (same pattern as
// test_context_menu.cpp): stands in for application wiring.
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

// Wheel-scroll the popup at (x, y) until the offset stops growing (the
// travel range is clamped), one notch of 40px down per event. Returns the
// number of consumed events. Fails loudly if nothing was ever consumed.
int scroll_to_bottom(WidgetRoot& root, float x, float y,
                     std::function<float()> offset,
                     std::function<float()> max_scroll) {
    int consumed = 0;
    float prev = -1.0f;
    for (int i = 0; i < 500; ++i) {
        if (offset() >= max_scroll() - 0.01f) break;
        EXPECT_TRUE(root.dispatch_mouse(scroll_at(x, y, -1.0f)))
            << "wheel over a scrollable popup must be consumed";
        consumed++;
        prev = offset();
    }
    EXPECT_GT(consumed, 0);
    EXPECT_GE(prev, 0.0f);
    return consumed;
}

} // namespace

// ---------------------------------------------------------------------------
// (1) ComboBox, 100 items in a 400x300 root: the popup is capped to the
// client area, and after wheel-scrolling to the bottom the last row is
// clickable end-to-end.
// ---------------------------------------------------------------------------

TEST(PopupScrollTest, ComboBoxHundredItemsCappedAndLastRowClickable) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    size_t picked = 99;
    std::vector<std::string> items;
    for (int i = 1; i <= 100; ++i) items.push_back("Item " + std::to_string(i));
    auto* combo = root.add_child<ComboBox>(
        items, [&](size_t i, const std::string&) { picked = i; });
    combo->set_bounds(20, 20, 160, 30);

    // Full click on the header: the trailing Up completes the click and
    // clears the root's mouse capture, so subsequent wheel events route
    // through the open popup (drag semantics keep captured events on the
    // capturing widget).
    root.dispatch_mouse(mouse(MouseEventType::Down, 100, 35));
    root.dispatch_mouse(mouse(MouseEventType::Up, 100, 35));
    ASSERT_TRUE(combo->is_open());
    draw_root(root); // lays out (and caps) the popup

    ComboPopup* popup = popup_child<ComboPopup>(combo);
    ASSERT_NE(popup, nullptr);
    const RectF pb = popup->absolute_bounds();
    const float content_h = 100.0f * ComboBox::kRowHeight + 8.0f; // 2808
    ASSERT_GT(content_h, 300.0f); // the list really overflows the client
    // Capped: the popup never grows past the client area, and sits inside.
    EXPECT_LE(pb.h, 300.0f);
    EXPECT_FLOAT_EQ(pb.h, 300.0f - 8.0f); // client height minus the margin
    EXPECT_GE(pb.y, 0.0f);
    EXPECT_LE(pb.bottom(), 300.0f);
    EXPECT_EQ(popup->scroll_offset(), 0.0f); // fresh open starts at the top

    // Wheel to the bottom over the popup, then click the last row.
    const float max_scroll = content_h - pb.h;
    scroll_to_bottom(root, pb.x + pb.w * 0.5f, pb.y + 100.0f,
                     [popup] { return popup->scroll_offset(); },
                     [&max_scroll] { return max_scroll; });
    EXPECT_FLOAT_EQ(popup->scroll_offset(), max_scroll);

    // Row 99 ("Item 100") now sits at the bottom of the panel; its center
    // is pb.y + inset + 99*rowH - scroll + rowH/2.
    const float row_cy =
        pb.y + 4.0f + ComboBox::kRowHeight * 99.0f - max_scroll +
        ComboBox::kRowHeight * 0.5f;
    ASSERT_GE(row_cy, pb.y);
    ASSERT_LE(row_cy, pb.bottom());
    const float cx = pb.x + pb.w * 0.5f;
    root.dispatch_mouse(mouse(MouseEventType::Down, cx, row_cy));
    root.dispatch_mouse(mouse(MouseEventType::Up, cx, row_cy));
    EXPECT_EQ(picked, 99u); // item 100 selected -- end-to-end reachable
    EXPECT_FALSE(combo->is_open());
    EXPECT_EQ(combo->value(), "Item 100");
}

// ---------------------------------------------------------------------------
// (2) Same scene via keyboard: 120 Down presses keep the highlighted row
// inside the visible band at every step (highlight index and scroll offset
// stay in sync), and the last row is reachable (Enter commits it).
// ---------------------------------------------------------------------------

TEST(PopupScrollTest, ComboBoxKeyboardDownKeepsHighlightInViewport) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    size_t picked = 99;
    std::vector<std::string> items;
    for (int i = 1; i <= 100; ++i) items.push_back("Item " + std::to_string(i));
    auto* combo = root.add_child<ComboBox>(
        items, [&](size_t i, const std::string&) { picked = i; });
    combo->set_bounds(20, 20, 160, 30);
    root.set_focus(combo);

    EXPECT_TRUE(root.dispatch_key(key(Key::Down))); // opens the popup
    ASSERT_TRUE(combo->is_open());
    draw_root(root);

    ComboPopup* popup = popup_child<ComboPopup>(combo);
    ASSERT_NE(popup, nullptr);
    const RectF pb = popup->absolute_bounds();
    ASSERT_LE(pb.h, 300.0f);

    // 120 Down presses: the highlight clamps at the last row (99) and the
    // panel auto-scrolls so the band never leaves the visible area.
    for (int i = 0; i < 120; ++i) {
        EXPECT_TRUE(root.dispatch_key(key(Key::Down)));
        const size_t expect_row =
            std::min(static_cast<size_t>(i + 1), items.size() - 1);
        ASSERT_EQ(combo->highlighted(), expect_row) << "press " << i;
        // Visible-band invariant: the highlighted row lies fully inside
        // the panel given the current scroll offset.
        const float row_top = 4.0f +
                              static_cast<float>(expect_row) *
                                  ComboBox::kRowHeight -
                              popup->scroll_offset();
        EXPECT_GE(row_top, -0.5f) << "press " << i;
        EXPECT_LE(row_top + ComboBox::kRowHeight, pb.h + 0.5f) << "press " << i;
    }
    ASSERT_EQ(combo->highlighted(), 99u);
    EXPECT_GT(popup->scroll_offset(), 1000.0f); // clearly scrolled down

    // The last row is reachable: Enter commits the highlighted row.
    EXPECT_TRUE(root.dispatch_key(key(Key::Enter)));
    EXPECT_EQ(picked, 99u);
    EXPECT_FALSE(combo->is_open());
    EXPECT_EQ(combo->value(), "Item 100");
}

// ---------------------------------------------------------------------------
// (3) MenuBar, 30 items in a 200px-high root: the dropdown's bounds keep
// the full content height (historical placement), its drawn/hit-tested
// panel stays inside the client, and after a wheel scroll the last item's
// action runs on click. The keyboard path (Down to the end + Enter) works
// the same way.
// ---------------------------------------------------------------------------

TEST(PopupScrollTest, MenuBarThirtyItemsScrollsToLastItem) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 200);
    int last_hits = 0;
    auto* bar = root.add_child<MenuBar>();
    bar->set_bounds(0, 0, 400, MenuBar::kBarHeight);
    std::vector<MenuBar::Item> items;
    for (int i = 1; i <= 30; ++i) {
        MenuBar::Item it;
        it.label = "Entry " + std::to_string(i);
        if (i == 30) it.action = [&last_hits] { last_hits++; };
        items.push_back(std::move(it));
    }
    bar->add_menu("Long", std::move(items));

    draw_root(root);
    // Full click on the title (the trailing Up clears the mouse capture so
    // the wheel events below route through the open dropdown).
    root.dispatch_mouse(mouse(MouseEventType::Down, 20.0f, 16.0f));
    root.dispatch_mouse(mouse(MouseEventType::Up, 20.0f, 16.0f));
    ASSERT_TRUE(bar->has_open_menu());
    draw_root(root); // lays out the popup

    MenuBar::Popup* popup = popup_child<MenuBar::Popup>(bar);
    ASSERT_NE(popup, nullptr);
    const RectF pb = popup->absolute_bounds();
    const float content_h = 30.0f * MenuBar::kItemHeight + 8.0f; // 848
    ASSERT_GT(content_h, 200.0f);
    // Bounds keep the full content height (pinned to the client top); the
    // visible panel is capped and sits inside the client.
    EXPECT_FLOAT_EQ(pb.h, content_h);
    EXPECT_FLOAT_EQ(pb.y, 0.0f);
    const RectF panel = popup->panel_rect();
    EXPECT_LE(panel.h, 200.0f);
    EXPECT_GE(panel.y, 0.0f);
    EXPECT_LE(panel.bottom(), 200.0f); // panel inside the client area
    EXPECT_EQ(popup->scroll_offset(), 0.0f);

    // Wheel to the bottom over the panel, then click the last item.
    const float max_scroll = content_h - panel.h;
    scroll_to_bottom(root, panel.x + 10.0f, panel.y + 50.0f,
                     [popup] { return popup->scroll_offset(); },
                     [&max_scroll] { return max_scroll; });
    EXPECT_FLOAT_EQ(popup->scroll_offset(), max_scroll);

    const float row_cy = panel.y + 4.0f +
                         MenuBar::kItemHeight * 29.0f - max_scroll +
                         MenuBar::kItemHeight * 0.5f;
    ASSERT_GE(row_cy, panel.y);
    ASSERT_LE(row_cy, panel.bottom());
    root.dispatch_mouse(mouse(MouseEventType::Up, panel.x + panel.w * 0.5f,
                              row_cy));
    EXPECT_EQ(last_hits, 1); // last item's action ran
    EXPECT_FALSE(bar->has_open_menu());

    // Keyboard path: reopen with Down (the bar kept focus from the opening
    // click), Down to the end (auto-scroll keeps the band visible), Enter
    // activates the last item.
    EXPECT_TRUE(root.dispatch_key(key(Key::Down)));
    ASSERT_TRUE(bar->has_open_menu());
    draw_root(root);
    EXPECT_EQ(popup->scroll_offset(), 0.0f); // fresh open resets
    for (int i = 0; i < 40; ++i) {
        EXPECT_TRUE(root.dispatch_key(key(Key::Down)));
        const size_t expect_row = std::min(static_cast<size_t>(i + 1),
                                           static_cast<size_t>(29));
        ASSERT_EQ(bar->highlighted(), expect_row) << "press " << i;
        const RectF pn = popup->panel_rect();
        const float row_top = 4.0f +
                              static_cast<float>(expect_row) *
                                  MenuBar::kItemHeight -
                              popup->scroll_offset();
        EXPECT_GE(row_top, -0.5f) << "press " << i;
        EXPECT_LE(row_top + MenuBar::kItemHeight, pn.h + 0.5f) << "press " << i;
    }
    EXPECT_TRUE(root.dispatch_key(key(Key::Enter)));
    EXPECT_EQ(last_hits, 2);
    EXPECT_FALSE(bar->has_open_menu());
}

// ---------------------------------------------------------------------------
// (4) ContextMenu, 50 items in a 400x300 root: the panel is capped inside
// the client; wheel-scrolling to the bottom makes the last row clickable,
// and the keyboard path (Down to the end + Enter) activates it too.
// ---------------------------------------------------------------------------

TEST(PopupScrollTest, ContextMenuFiftyItemsScrollsAndActivatesLast) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* host = root.add_child<Host>();
    host->set_bounds(0, 0, 400, 300);
    int last_hits = 0;
    auto* menu = root.add_child<ContextMenu>();
    std::vector<ContextMenu::Item> items;
    for (int i = 1; i <= 50; ++i) {
        ContextMenu::Item it;
        it.label = "Action " + std::to_string(i);
        if (i == 50) it.action = [&last_hits] { last_hits++; };
        items.push_back(std::move(it));
    }
    menu->set_items(std::move(items));
    host->menu = menu;

    // Real right-click on the host opens the menu at the cursor.
    root.dispatch_mouse(
        mouse(MouseEventType::Down, 100.0f, 50.0f, MouseButton::Right));
    root.dispatch_mouse(
        mouse(MouseEventType::Up, 100.0f, 50.0f, MouseButton::Right));
    ASSERT_TRUE(menu->is_open());
    draw_root(root); // exercises the clipped draw path; re-measures width

    const RectF pb = menu->popup_bounds();
    const float content_h = 50.0f * ContextMenu::kItemHeight + 8.0f; // 1408
    ASSERT_GT(content_h, 300.0f);
    // Capped panel, fully inside the client area.
    EXPECT_FLOAT_EQ(pb.h, 300.0f - 8.0f);
    EXPECT_GE(pb.x, 0.0f);
    EXPECT_GE(pb.y, 0.0f);
    EXPECT_LE(pb.right(), 400.0f);
    EXPECT_LE(pb.bottom(), 300.0f);
    EXPECT_EQ(menu->scroll_offset(), 0.0f);

    // Wheel to the bottom over the panel, then click the last row.
    const float max_scroll = content_h - pb.h;
    scroll_to_bottom(root, pb.x + 20.0f, pb.y + 100.0f,
                     [menu] { return menu->scroll_offset(); },
                     [&max_scroll] { return max_scroll; });
    EXPECT_FLOAT_EQ(menu->scroll_offset(), max_scroll);
    draw_root(root); // clipped draw while scrolled

    const float row_cy = pb.y + 4.0f + ContextMenu::kItemHeight * 49.0f -
                         max_scroll + ContextMenu::kItemHeight * 0.5f;
    ASSERT_GE(row_cy, pb.y);
    ASSERT_LE(row_cy, pb.bottom());
    // ContextMenu rows activate on Left Down (closes first, then action).
    EXPECT_TRUE(root.dispatch_mouse(
        mouse(MouseEventType::Down, pb.x + 20.0f, row_cy)));
    EXPECT_EQ(last_hits, 1); // last row activated -- end-to-end reachable
    EXPECT_FALSE(menu->is_open());

    // Keyboard path: reopen, Down to the end (auto-scroll), Enter.
    root.dispatch_mouse(
        mouse(MouseEventType::Down, 100.0f, 50.0f, MouseButton::Right));
    ASSERT_TRUE(menu->is_open());
    EXPECT_EQ(menu->scroll_offset(), 0.0f); // fresh open resets
    draw_root(root);
    for (int i = 0; i < 60; ++i) {
        EXPECT_TRUE(root.dispatch_key(key(Key::Down)));
        const size_t expect_row = std::min(static_cast<size_t>(i + 1),
                                           static_cast<size_t>(49));
        ASSERT_EQ(menu->highlighted(), expect_row) << "press " << i;
        const RectF pn = menu->popup_bounds();
        const float row_top = 4.0f + static_cast<float>(expect_row) *
                                         ContextMenu::kItemHeight -
                                     menu->scroll_offset();
        EXPECT_GE(row_top, -0.5f) << "press " << i;
        EXPECT_LE(row_top + ContextMenu::kItemHeight, pn.h + 0.5f)
            << "press " << i;
    }
    EXPECT_TRUE(root.dispatch_key(key(Key::Enter)));
    EXPECT_EQ(last_hits, 2);
    EXPECT_FALSE(menu->is_open());
}

// ---------------------------------------------------------------------------
// (5) No regression: 5-item popups keep the exact historical height
// (items*row + 8 -- no cap, no scrollbar placeholder), and wheel events
// over them are not consumed (nothing to scroll).
// ---------------------------------------------------------------------------

TEST(PopupScrollTest, ShortListsKeepExactHeightAndDoNotScroll) {
    // ComboBox: 5 items -> 5*28+8 = 148, exactly as before.
    {
        WidgetRoot root;
        root.set_bounds(0, 0, 400, 300);
        auto* combo = root.add_child<ComboBox>(
            std::vector<std::string>{"a", "b", "c", "d", "e"});
        combo->set_bounds(20, 20, 160, 30);
        root.dispatch_mouse(mouse(MouseEventType::Down, 100, 35));
        root.dispatch_mouse(mouse(MouseEventType::Up, 100, 35));
        ASSERT_TRUE(combo->is_open());
        draw_root(root);
        ComboPopup* popup = popup_child<ComboPopup>(combo);
        ASSERT_NE(popup, nullptr);
        const RectF pb = popup->absolute_bounds();
        EXPECT_FLOAT_EQ(pb.h, 5.0f * ComboBox::kRowHeight + 8.0f); // 148
        EXPECT_EQ(popup->scroll_offset(), 0.0f);
        // Wheel over the short popup: not consumed, no scroll.
        EXPECT_FALSE(root.dispatch_mouse(
            scroll_at(pb.x + 10.0f, pb.y + 40.0f, -1.0f)));
        EXPECT_EQ(popup->scroll_offset(), 0.0f);
        EXPECT_TRUE(combo->is_open());
    }
    // MenuBar: 5 items -> panel == bounds == 148 (cap never engages).
    {
        WidgetRoot root;
        root.set_bounds(0, 0, 400, 300);
        auto* bar = root.add_child<MenuBar>();
        bar->set_bounds(0, 0, 400, MenuBar::kBarHeight);
        bar->add_menu("File", {{"one", nullptr}, {"two", nullptr},
                               {"three", nullptr}, {"four", nullptr},
                               {"five", nullptr}});
        draw_root(root);
        root.dispatch_mouse(mouse(MouseEventType::Down, 20.0f, 16.0f));
        root.dispatch_mouse(mouse(MouseEventType::Up, 20.0f, 16.0f));
        ASSERT_TRUE(bar->has_open_menu());
        draw_root(root);
        MenuBar::Popup* popup = popup_child<MenuBar::Popup>(bar);
        ASSERT_NE(popup, nullptr);
        const RectF pb = popup->absolute_bounds();
        EXPECT_FLOAT_EQ(pb.h, 5.0f * MenuBar::kItemHeight + 8.0f); // 148
        EXPECT_FLOAT_EQ(popup->panel_rect().h, pb.h); // panel == bounds
        EXPECT_EQ(popup->scroll_offset(), 0.0f);
        EXPECT_FALSE(root.dispatch_mouse(
            scroll_at(pb.x + 10.0f, pb.y + 40.0f, -1.0f)));
        EXPECT_EQ(popup->scroll_offset(), 0.0f);
        EXPECT_TRUE(bar->has_open_menu());
    }
    // ContextMenu: 5 items -> 148, wheel not consumed.
    {
        WidgetRoot root;
        root.set_bounds(0, 0, 400, 300);
        auto* host = root.add_child<Host>();
        host->set_bounds(0, 0, 400, 300);
        auto* menu = root.add_child<ContextMenu>();
        menu->set_items({{"one", nullptr}, {"two", nullptr}, {"three", nullptr},
                         {"four", nullptr}, {"five", nullptr}});
        host->menu = menu;
        root.dispatch_mouse(
            mouse(MouseEventType::Down, 100.0f, 50.0f, MouseButton::Right));
        ASSERT_TRUE(menu->is_open());
        const RectF pb = menu->popup_bounds();
        EXPECT_FLOAT_EQ(pb.h, 5.0f * ContextMenu::kItemHeight + 8.0f); // 148
        EXPECT_EQ(menu->scroll_offset(), 0.0f);
        EXPECT_FALSE(root.dispatch_mouse(
            scroll_at(pb.x + 10.0f, pb.y + 40.0f, -1.0f)));
        EXPECT_EQ(menu->scroll_offset(), 0.0f);
        EXPECT_TRUE(menu->is_open());
    }
}