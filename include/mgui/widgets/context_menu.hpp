// ContextMenu: right-click popup menu.
//
// Self-contained addition to the widget set: the platform layer already maps
// WM_RBUTTONDOWN/UP to MouseButton::Right (platform/window_win32.cpp), and
// WidgetRoot dispatches it like any other button, but no widget consumed it
// until now. MenuBar remains the only in-tree menu bar; this component adds
// the cursor-anchored popup form.
//
// Usage: add the ContextMenu to the widget tree (usually as a child of the
// WidgetRoot, or of the widget that should own the menu). From the host
// widget's on_mouse, call open_at(ev.pos) on a right-button Down:
//
//     bool on_mouse(const MouseEvent& ev) override {
//         if (ev.type == MouseEventType::Down &&
//             ev.button == MouseButton::Right) {
//             menu_->open_at(ev.pos);
//             return true;
//         }
//         return false;
//     }
//
// While open the menu is an overlay whose bounds cover the whole client
// area, so every pointer event routes through it: rows activate on
// left-button Down, a left-button Down outside the popup closes it, Moves
// never close it (the cursor must be able to cross the gap between the
// anchor and the popup -- same rule as ComboBox/MenuBar dropdowns), and
// Escape/Enter/Up/Down drive the keyboard highlight. Only Left activates
// and Right (re)opens; every other button is ignored.
#pragma once

#include "mgui/widgets/widget.hpp"

#include <functional>
#include <string>
#include <vector>

namespace mgui::widgets {

class ContextMenu : public Widget {
public:
    // One menu row. `enabled == false` renders the label grayed out and is
    // not activatable by mouse or keyboard (the menu stays open).
    struct Item {
        std::string label;
        std::function<void()> action;
        bool enabled = true;
    };

    ContextMenu() {
        overlay = true;    // drawn/hit-tested in the root's topmost pass
        focusable = true;  // takes keyboard focus while open
        visible = false;   // hidden until open_at()
    }

    void add_item(Item item) {
        items_.push_back(std::move(item));
        measured_widest_ = -1.0f; // labels changed: re-measure on next draw
        request_invalidate();
    }
    void set_items(std::vector<Item> items) {
        items_ = std::move(items);
        measured_widest_ = -1.0f;
        request_invalidate();
    }
    size_t item_count() const { return items_.size(); }
    const std::vector<Item>& items() const { return items_; }

    bool is_open() const { return open_; }

    // Absolute client coordinates of the popup panel (valid while open;
    // stale after close). The origin is the anchor point, clamped so the
    // whole panel stays inside the client area. Long menus cap the panel
    // height to the client area (minus a safety margin); the item overflow
    // scrolls inside the panel instead of growing past the client.
    RectF popup_bounds() const {
        return RectF(origin_.x, origin_.y, menu_w_, menu_h_);
    }

    // Row the keyboard highlight sits on: 0 until Up/Down engage it, then
    // any index in [0, item_count - 1] (same convention as MenuBar).
    size_t highlighted() const { return kb_nav_ ? kb_row_ : 0; }

    // Internal scrolling for long menus: the panel height is capped to the
    // client area (minus a safety margin) by layout_popup, and the item
    // overflow scrolls inside the popup. scroll_offset() is the item-list
    // offset in px -- 0 while every row fits (short menus never scroll and
    // keep their historical geometry exactly).
    float scroll_offset() const { return scroll_y_; }

    // Opens (or repositions) the menu with its top-left at `pos`, clamped
    // into the client area. Takes keyboard focus. Safe to call while open.
    void open_at(Vec2 pos);

    // Closes the menu (no-op when closed). Drops focus if the menu still
    // holds it.
    void close();

    void draw(render::RenderContext& rc, const Theme& theme) override;
    // Mouse rules while open (the widget is the topmost overlay, so it sees
    // every event): Left Down activates a popup row or closes on an outside
    // click, Right Down repositions, Moves only update the hover row.
    // Right Down while closed also opens here, for hosts that forward the
    // event through the tree instead of calling open_at directly.
    bool on_mouse(const MouseEvent& ev) override;
    // Keyboard (key-down only), while open: Up/Down move the highlight
    // (clamped), Enter/Space activate the highlighted row (close first, then
    // run the action -- MenuBar's order), Escape closes without activating.
    bool on_key(const KeyEvent& ev) override;
    void on_update(float dt) override;
    bool is_animating() const override;

    std::string class_name() const override { return "ContextMenu"; }

    static constexpr float kItemHeight = 28.0f;

private:
    // Client area (absolute coords) of the widget chain's root, or an empty
    // rect when detached.
    RectF client_bounds() const;
    // Sizes the popup from the items (real text metrics after the first
    // draw, per-codepoint estimate before) and clamps origin_ into the
    // client area. Also stretches the widget bounds over the client area so
    // every pointer event routes through the open menu.
    void layout_popup(Vec2 anchor);
    // Row index under an absolute point, or -1. Maps through the scroll
    // offset; row_inset_ is captured in draw (theme.spacing_tiny) so
    // hit-testing matches without theme access.
    int row_at(Vec2 p) const;
    // Close-then-activate for the highlighted/enabled row; false when the
    // row is disabled or missing (menu stays open).
    bool activate_row(size_t index);
    // Max item-list scroll offset: full content height minus the (capped)
    // panel height, clamped at 0 (short menus never scroll).
    float max_scroll() const;
    // Scroll so row `index` is fully visible inside the panel (keyboard
    // navigation on long menus).
    void ensure_row_visible(size_t index);
    // Clamp scroll_y_ into [0, max_scroll()] (the panel size may change).
    void clamp_scroll();

    std::vector<Item> items_;
    bool open_ = false;
    Vec2 origin_; // popup top-left, absolute client coords (clamped)
    float menu_w_ = 0.0f;
    float menu_h_ = 0.0f; // capped to the client area (see layout_popup)
    size_t kb_row_ = 0;
    bool kb_nav_ = false; // armed by arrow keys, reset on open/close
    size_t hover_row_ = static_cast<size_t>(-1);
    std::vector<Tween> row_tweens_; // per-row hover fade (draw-time sync)
    // Row-list top inset captured during draw (theme.spacing_tiny) so the
    // mouse hit-test stays in sync without theme access in on_mouse.
    float row_inset_ = 4.0f;
    // Widest label measured with real text metrics during draw (-1 = never
    // drawn yet; layout_popup then uses the per-codepoint estimate).
    float measured_widest_ = -1.0f;
    // Item-list scroll offset in px (0 = top; grows downward).
    float scroll_y_ = 0.0f;
};

} // namespace mgui::widgets