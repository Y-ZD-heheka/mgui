// Common GUI components beyond the basics in controls.hpp:
// TextBox, RadioButton, ToggleSwitch, ComboBox, Tabs, MenuBar, Dialog,
// Separator.
#pragma once

#include "mgui/widgets/controls.hpp"

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace mgui::widgets {

// ---------------------------------------------------------------------------
// Separator: 1px rule, horizontal or vertical.
// ---------------------------------------------------------------------------
class Separator : public Widget {
public:
    enum class Dir { Horizontal, Vertical };

    explicit Separator(Dir dir = Dir::Horizontal) : dir_(dir) {}
    void draw(render::RenderContext& rc, const Theme& theme) override;

private:
    Dir dir_;
};

// ---------------------------------------------------------------------------
// TextBox: single-line editable text with caret, selection (shift/arrows,
// Ctrl+A), clipboard copy/paste/cut (Ctrl+C/V/X), step-by-step undo of
// edits (Ctrl+Z) and placeholder text.
// ---------------------------------------------------------------------------
class TextBox : public Widget {
public:
    TextBox(std::string placeholder = "",
            std::function<void(const std::string&)> on_change = nullptr);

    const std::string& text() const { return text_; }
    void set_text(std::string t, bool notify = false);
    size_t caret() const { return caret_; }
    bool has_selection() const { return sel_anchor_ != caret_; }
    std::string selected_text() const;

    void draw(render::RenderContext& rc, const Theme& theme) override;
    bool on_mouse(const MouseEvent& ev) override;
    bool on_key(const KeyEvent& ev) override;
    bool on_char(uint32_t codepoint) override;
    void on_update(float dt) override;
    CursorHint cursor_hint() const override { return CursorHint::IBeam; }

private:
    // Codepoint-index helpers over the UTF-8 buffer.
    void rebuild_offsets();
    size_t byte_of(size_t cp_index) const;
    size_t cp_at_byte(size_t b) const;
    size_t cp_count() const;
    void replace_selection(const std::string& utf8);
    void copy_selection();
    void paste();
    // Records the pre-edit state (text_, caret_) for Ctrl+Z. Called before
    // every text-mutating operation: char input, Backspace/Delete, cut,
    // paste. Undo pops the newest snapshot; a new edit pushes onto whatever
    // remains, so the history stays linear (no redo).
    void push_undo();
    void undo();
    // Prefix widths measured once per draw, reused by click hit-testing.
    void measure_prefixes(render::RenderContext& rc) const;
    float prefix_width(size_t cp) const;

    std::string text_;
    std::string placeholder_;
    std::vector<std::pair<std::string, size_t>> undo_stack_; // (text_, caret_)
    std::vector<size_t> offsets_; // byte offset per codepoint (+1 sentinel)
    mutable std::vector<float> prefix_widths_;
    mutable bool prefix_widths_valid_ = false;
    size_t caret_ = 0;            // codepoint index
    size_t sel_anchor_ = 0;       // codepoint index
    float blink_ = 0.0f;
    bool caret_on_ = true;
    std::function<void(const std::string&)> on_change_;
};

// ---------------------------------------------------------------------------
// RadioButton: mutually exclusive within `group` (searched tree-wide).
// ---------------------------------------------------------------------------
class RadioButton : public Widget {
public:
    RadioButton(std::string label, std::string group, bool checked = false,
                std::function<void(bool)> on_change = nullptr);

    bool checked() const { return checked_; }
    void set_checked(bool v, bool notify = false);

    void draw(render::RenderContext& rc, const Theme& theme) override;
    bool on_mouse(const MouseEvent& ev) override;
    // Keyboard activation (key-down only): Space/Enter select this button
    // (set_checked(true), unchecking the rest of the group), replaying the
    // one-shot press flash the mouse press shows.
    bool on_key(const KeyEvent& ev) override;
    void on_update(float dt) override;
    bool is_animating() const override {
        return !hover_t_.settled() || !press_t_.settled();
    }
    CursorHint cursor_hint() const override { return CursorHint::Hand; }

private:
    void uncheck_group();

    std::string label_;
    std::string group_;
    bool checked_ = false;
    std::function<void(bool)> on_change_;
    Tween hover_t_; // 0 = none, 1 = hovered
    Tween press_t_; // 0 = idle, 1 = pressed (dot toward accent_pressed)
    bool pressing_ = false;
};

// ---------------------------------------------------------------------------
// ToggleSwitch: animated on/off switch.
// ---------------------------------------------------------------------------
class ToggleSwitch : public Widget {
public:
    ToggleSwitch(bool on = false,
                 std::function<void(bool)> on_change = nullptr);

    bool on() const { return on_; }
    void set_on(bool v, bool notify = false);

    void draw(render::RenderContext& rc, const Theme& theme) override;
    bool on_mouse(const MouseEvent& ev) override;
    // Keyboard activation (key-down only): Space/Enter toggle the switch.
    bool on_key(const KeyEvent& ev) override;
    void on_update(float dt) override;
    bool is_animating() const override {
        return !knob_.settled() || !hover_t_.settled();
    }
    CursorHint cursor_hint() const override { return CursorHint::Hand; }

private:
    bool on_ = false;
    std::function<void(bool)> on_change_;
    Tween knob_;   // 0 = off, 1 = on
    Tween hover_t_; // 0 = none, 1 = hovered (track brightens)
};

class ComboPopup; // forward declaration: the lazily-created popup child

// ---------------------------------------------------------------------------
// ComboBox: closed button + overlay popup list.
// ---------------------------------------------------------------------------
class ComboBox : public Widget {
public:
    ComboBox(std::vector<std::string> items,
             std::function<void(size_t, const std::string&)> on_select =
                 nullptr);

    size_t selected() const { return selected_; }
    const std::string& value() const {
        return selected_ < items_.size() ? items_[selected_] : empty_;
    }
    void set_selected(size_t i, bool notify = false);
    bool is_open() const { return open_; }
    void open(bool v);

    void draw(render::RenderContext& rc, const Theme& theme) override;
    bool on_mouse(const MouseEvent& ev) override;
    // Keyboard operation (key-down only):
    //   closed: Down/Enter/Space open the popup;
    //   open:   Up/Down move the highlighted row (clamped to the list),
    //           Enter/Space commit the highlighted row (pick) and close,
    //           Escape closes without changing the selection.
    bool on_key(const KeyEvent& ev) override;
    void on_update(float dt) override;
    bool is_animating() const override { return !hover_t_.settled(); }

    // Row the keyboard highlight sits on: selected() until Up/Down engage
    // it (or while the popup is closed), then any index in [0, items-1].
    // ComboPopup draws the highlight band from this.
    size_t highlighted() const { return kb_nav_ ? kb_row_ : selected_; }

    // Called by the popup when a row is clicked.
    void pick(size_t index);

    static constexpr float kRowHeight = 28.0f;
    const std::vector<std::string>& items() const { return items_; }

private:
    std::vector<std::string> items_;
    std::string empty_;
    size_t selected_ = 0;
    bool open_ = false;
    ComboPopup* popup_ = nullptr; // ComboPopup child, created lazily
    std::function<void(size_t, const std::string&)> on_select_;
    Tween hover_t_; // header hover (closed state bg toward control_hover)
    // Keyboard-highlight state: kb_row_ is the highlighted row, valid while
    // the popup is open; kb_nav_ arms once arrow keys are used so a
    // mouse-only session never shows the band (frames stay identical).
    size_t kb_row_ = 0;
    bool kb_nav_ = false;
};

// Internal overlay list drawn by ComboBox. Not part of the public API.
class ComboPopup : public Widget {
public:
    explicit ComboPopup(ComboBox* owner) : owner_(owner) {
        overlay = true;
        focusable = false;
    }
    void draw(render::RenderContext& rc, const Theme& theme) override;
    bool on_mouse(const MouseEvent& ev) override;
    void on_update(float dt) override;
    bool is_animating() const override;

    // Internal scrolling for long lists: the popup height is capped to the
    // client area (minus a safety margin) by ComboBox::draw, and the row
    // overflow scrolls inside the panel. scroll_offset() is the row-list
    // offset in px (0 while the list fits); ensure_row_visible() is the
    // keyboard helper keeping the highlighted row inside the panel;
    // reset_scroll() runs per open.
    float scroll_offset() const { return scroll_y_; }
    void ensure_row_visible(size_t index);
    void reset_scroll() { scroll_y_ = 0.0f; }

private:
    void sync_row_tweens();
    // Max scroll offset: full content height minus the (capped) panel
    // height, clamped at 0 (short lists never scroll).
    float max_scroll() const;

    ComboBox* owner_;
    size_t hover_row_ = static_cast<size_t>(-1);
    std::vector<Tween> row_tweens_; // per-row hover fade (target set in update)
    // Row-list top inset captured during draw (theme.spacing_tiny) so the
    // mouse hit-test stays in sync without theme access in on_mouse.
    float row_top_inset_ = 4.0f;
    // Row-list scroll offset in px (0 = top; grows downward).
    float scroll_y_ = 0.0f;
};

// ---------------------------------------------------------------------------
// Tabs: tab bar + page switching; children are the pages.
// ---------------------------------------------------------------------------
class Tabs : public Widget {
public:
    explicit Tabs(std::vector<std::string> titles);

    size_t active() const { return active_; }
    void set_active(size_t i);

    // Tab the keyboard highlight sits on: active() until Left/Right engage
    // it, then any index in [0, titles-1] (arrows wrap at both ends).
    // Enter/Space commits this page via set_active. draw() rings the
    // highlighted tab while the widget itself has focus.
    size_t highlighted() const { return kb_nav_ ? kb_tab_ : active_; }

    static constexpr float kBarHeight = 34.0f;

    void draw(render::RenderContext& rc, const Theme& theme) override;
    bool on_mouse(const MouseEvent& ev) override;
    // Keyboard operation (key-down only, focused && enabled):
    //   Left/Right move the highlighted tab between pages (wrapping at the
    //   ends), Enter/Space commit the highlighted page as active (the
    //   existing set_active/layout_pages path). Unfocused or disabled the
    //   event is not consumed and keeps bubbling.
    bool on_key(const KeyEvent& ev) override;
    void on_update(float dt) override;
    bool is_animating() const override;
    void layout_pages();

private:
    void sync_tab_tweens();

    std::vector<std::string> titles_;
    mutable std::vector<float> tab_widths_; // filled during draw
    size_t active_ = 0;
    // Keyboard-highlight state: kb_tab_ is the highlighted tab, kb_nav_
    // arms once arrow keys engage it so the highlight starts at the active
    // tab; set_active keeps kb_tab_ in sync (mouse/programmatic switches).
    size_t kb_tab_ = 0;
    bool kb_nav_ = false;
    size_t hovered_tab_ = static_cast<size_t>(-1);
    std::vector<Tween> tab_hover_; // per-tab hover fade
    std::vector<Tween> tab_press_; // per-tab press replay (value 1 -> 0)
    // Bar insets captured during draw (theme.spacing_tiny) so hit layout in
    // on_mouse stays in sync without theme access.
    float bar_inset_ = 4.0f;
};

// ---------------------------------------------------------------------------
// MenuBar: horizontal top-level menus with overlay dropdowns.
// ---------------------------------------------------------------------------
class MenuBar : public Widget {
public:
    struct Item {
        std::string label;
        std::function<void()> action;
    };

    // Focusable so the bar joins the Tab ring and keeps focus after a mouse
    // click opened a menu (keyboard continuation). Note MenuBar::draw does
    // not emit the focus ring (it never calls Widget::draw), so focusing it
    // has no visual side effect.
    MenuBar() { focusable = true; }

    void add_menu(std::string title, std::vector<Item> items);
    size_t menu_count() const { return menus_.size(); }
    bool has_open_menu() const { return open_menu_ != static_cast<size_t>(-1); }
    void close_menu();

    static constexpr float kBarHeight = 32.0f;
    static constexpr float kItemHeight = 28.0f;

    void draw(render::RenderContext& rc, const Theme& theme) override;
    bool on_mouse(const MouseEvent& ev) override;
    // Keyboard operation (key-down only):
    //   no menu open: Down/Enter/Space open the first menu;
    //   open:         Up/Down move the highlighted item (clamped),
    //                 Enter/Space activate it (closes the menu first, same
    //                 order as the mouse path), Escape closes without
    //                 activating.
    bool on_key(const KeyEvent& ev) override;
    void on_update(float dt) override;
    bool is_animating() const override;

    // Item the keyboard highlight sits on inside the open menu: 0 until
    // Up/Down engage it, then any index in [0, item count - 1]. MenuBar's
    // Popup draws the highlight band from this (only once engaged).
    size_t highlighted() const { return kb_nav_ ? kb_row_ : 0; }

    // Internal overlay dropdown.
    class Popup : public Widget {
    public:
        explicit Popup(MenuBar* owner) : owner_(owner) { overlay = true; }
        void draw(render::RenderContext& rc, const Theme& theme) override;
        bool on_mouse(const MouseEvent& ev) override;
        void on_update(float dt) override;
        bool is_animating() const override;

        // The dropdown's bounds keep the full content height (the historical
        // placement), but only this rect -- capped to the client area minus a
        // safety margin -- is drawn and hit-tested; the row overflow scrolls
        // inside the panel (wheel / keyboard). For short menus panel_rect()
        // equals the absolute bounds.
        RectF panel_rect() const;
        // Row-list scroll offset in px (0 while the list fits), the keyboard
        // helper keeping a row visible, and the per-open reset.
        float scroll_offset() const { return scroll_y_; }
        void ensure_row_visible(size_t index);
        void reset_scroll() { scroll_y_ = 0.0f; }

    private:
        void sync_row_tweens();
        // Max scroll offset: full content height minus the panel height,
        // clamped at 0 (short menus never scroll).
        float max_scroll() const;

        MenuBar* owner_;
        size_t hover_row_ = static_cast<size_t>(-1);
        std::vector<Tween> row_tweens_; // per-row hover fade
        // Row-list top inset captured during draw (theme.spacing_tiny) so
        // the mouse hit-test stays in sync without theme access.
        float row_top_inset_ = 4.0f;
        // Row-list scroll offset in px (0 = top; grows downward).
        float scroll_y_ = 0.0f;
    };

private:
    struct Menu {
        std::string title;
        std::vector<Item> items;
    };

    void open_menu(size_t index);

    std::vector<Menu> menus_;
    std::vector<float> menu_widths_; // filled during draw
    size_t open_menu_ = static_cast<size_t>(-1);
    Popup* popup_ = nullptr;
    Tween open_t_; // open-item highlight fade-in/out
    // Keyboard-highlight state inside the open menu: kb_row_ is the
    // highlighted item, kb_nav_ arms once arrow keys are used so a
    // mouse-only session never shows the band (frames stay identical).
    // Both reset on open_menu/close_menu.
    size_t kb_row_ = 0;
    bool kb_nav_ = false;
};

// ---------------------------------------------------------------------------
// Dialog: modal overlay with a centered panel. Open via
// WidgetRoot::open_modal(dialog).
// ---------------------------------------------------------------------------
class Dialog : public Widget {
public:
    explicit Dialog(std::string title);

    void set_panel_size(float w, float h) { panel_w_ = w; panel_h_ = h; }
    RectF panel_bounds_local() const;
    void layout_children();
    // The centered panel: add dialog content (buttons, labels) as its
    // children using panel-local coordinates.
    Panel* panel() { return panel_; }

    void draw(render::RenderContext& rc, const Theme& theme) override;

    // Keyboard handling (appended), key-down only:
    //   Enter -> default_button_->trigger() (false when no default button,
    //            so the key keeps bubbling)
    //   Escape -> cancel_button_->trigger() when set, otherwise closes the
    //             modal and hides the dialog (same convention as the demo's
    //             OK button).
    void set_default_button(Button* b) { default_button_ = b; }
    void set_cancel_button(Button* b) { cancel_button_ = b; }
    bool on_key(const KeyEvent& ev) override;

private:
    std::string title_;
    float panel_w_ = 420.0f;
    float panel_h_ = 260.0f;
    Panel* panel_ = nullptr;
    Button* default_button_ = nullptr;
    Button* cancel_button_ = nullptr;
};

} // namespace mgui::widgets