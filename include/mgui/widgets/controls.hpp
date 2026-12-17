// Concrete widget controls.
#pragma once

#include "mgui/widgets/widget.hpp"

#include <functional>
#include <string>
#include <vector>

namespace mgui::widgets {

enum class TextAlign : uint8_t { Left = 0, Center = 1, Right = 2 };

// ---------------------------------------------------------------------------
// Label: static text, optional alignment.
// ---------------------------------------------------------------------------
class Label : public Widget {
public:
    std::string class_name() const override { return "Label"; }
    Label() = default;
    Label(std::string text, TextAlign align = TextAlign::Left)
        : text_(std::move(text)), align_(align) {}

    void set_text(std::string t) { text_ = std::move(t); request_invalidate(); }
    const std::string& text() const { return text_; }
    void set_align(TextAlign a) { align_ = a; }
    void set_color(render::Color c) { color_ = c; }
    // Pixel width of the text through a baked atlas.
    float text_width_for(const render::FontAtlas& atlas) const;

    void draw(render::RenderContext& rc, const Theme& theme) override;

private:
    std::string text_;
    TextAlign align_ = TextAlign::Left;
    // a==0 means "use theme text color". The sentinel must be explicit:
    // render::Color's default alpha is 255, so a plain default member would
    // draw every label opaque black instead of the theme text color.
    render::Color color_{0, 0, 0, 0};
};

// ---------------------------------------------------------------------------
// Button: rounded accent rectangle + centered label, hover/press animation.
// ---------------------------------------------------------------------------
class Button : public Widget {
public:
    std::string class_name() const override { return "Button"; }
    Button() = default;
    Button(std::string text, std::function<void()> on_click)
        : text_(std::move(text)), on_click_(std::move(on_click)) {
        focusable = true;
    }

    void set_text(std::string t) { text_ = std::move(t); }
    const std::string& text() const { return text_; }

    void draw(render::RenderContext& rc, const Theme& theme) override;
    bool on_mouse(const MouseEvent& ev) override;
    // Keyboard activation (key-down only): Enter/Space fire trigger(), the
    // same click path the mouse release and a dialog's default button use.
    bool on_key(const KeyEvent& ev) override;
    void on_update(float dt) override;
    // Covers BOTH tweens: a still-settling hover_t_ must keep lazy rendering
    // ticking, otherwise the hover animation freezes mid-way.
    bool is_animating() const override {
        return !activation_.settled() || !hover_t_.settled();
    }
    CursorHint cursor_hint() const override { return CursorHint::Hand; }

    // Fires the click callback without a mouse event (e.g. from a dialog's
    // Enter key), briefly replaying the press animation.
    void trigger();

private:
    std::string text_;
    std::function<void()> on_click_;
    Tween activation_; // 0 = idle, 1 = fully pressed
    Tween hover_t_;    // 0 = none, 1 = hovered
    bool pressing_ = false;
};

// ---------------------------------------------------------------------------
// Checkbox: toggle box + label.
// ---------------------------------------------------------------------------
class Checkbox : public Widget {
public:
    std::string class_name() const override { return "Checkbox"; }
    Checkbox() = default;
    Checkbox(std::string label, bool checked,
             std::function<void(bool)> on_change)
        : label_(std::move(label)), checked_(checked),
          on_change_(std::move(on_change)) {
        focusable = true;
    }

    bool checked() const { return checked_; }
    void set_checked(bool v, bool notify = false);
    const std::string& label() const { return label_; }

    void draw(render::RenderContext& rc, const Theme& theme) override;
    bool on_mouse(const MouseEvent& ev) override;
    // Keyboard activation (key-down only): Space/Enter toggle checked,
    // replaying the one-shot press flash the mouse press shows.
    bool on_key(const KeyEvent& ev) override;
    void on_update(float dt) override;
    bool is_animating() const override {
        return !hover_t_.settled() || !press_t_.settled();
    }
    CursorHint cursor_hint() const override { return CursorHint::Hand; }

private:
    std::string label_;
    bool checked_ = false;
    std::function<void(bool)> on_change_;
    Tween hover_t_; // 0 = none, 1 = hovered (box bg toward control_hover)
    Tween press_t_; // 0 = idle, 1 = pressed (check fill toward accent_pressed)
    bool pressing_ = false;
};

// ---------------------------------------------------------------------------
// Slider: horizontal value control, drag or click to set.
// ---------------------------------------------------------------------------
class Slider : public Widget {
public:
    std::string class_name() const override { return "Slider"; }
    Slider() = default;
    Slider(float value, std::function<void(float)> on_change)
        : value_(value), on_change_(std::move(on_change)) {
        focusable = true;
    }

    float value() const { return value_; }
    void set_value(float v, bool notify = false);

    void draw(render::RenderContext& rc, const Theme& theme) override;
    bool on_mouse(const MouseEvent& ev) override;
    bool on_key(const KeyEvent& ev) override;
    void on_update(float dt) override;
    bool is_animating() const override { return !hover_t_.settled(); }
    CursorHint cursor_hint() const override { return CursorHint::Hand; }

private:
    void set_from_x(float x_abs);
    float value_ = 0.0f; // 0..1
    std::function<void(float)> on_change_;
    bool dragging_ = false;
    Tween hover_t_; // 0 = none, 1 = hovered (thumb toward thumb_hover)
};

// ---------------------------------------------------------------------------
// ProgressBar: read-only fill ratio.
// ---------------------------------------------------------------------------
class ProgressBar : public Widget {
public:
    std::string class_name() const override { return "ProgressBar"; }
    explicit ProgressBar(float value = 0.0f) : value_(value) {}
    void set_value(float v) { value_ = v; request_invalidate(); }
    float value() const { return value_; }
    void draw(render::RenderContext& rc, const Theme& theme) override;

private:
    float value_ = 0.0f;
};

// ---------------------------------------------------------------------------
// Panel: rounded background, optional title, clips children.
// ---------------------------------------------------------------------------
class Panel : public Widget {
public:
    std::string class_name() const override { return "Panel"; }
    Panel() = default;
    explicit Panel(std::string title) : title_(std::move(title)) {}

    void set_title(std::string t) { title_ = std::move(t); }
    const std::string& title() const { return title_; }

    void draw(render::RenderContext& rc, const Theme& theme) override;

private:
    std::string title_;
};

// ---------------------------------------------------------------------------
// Stack: lays children out vertically or horizontally with padding/spacing.
// Children stretch across the cross axis; their main-axis extent is either
// `child_height`/`child_width` or, when auto_size is set, an even split.
// ---------------------------------------------------------------------------
class Stack : public Widget {
public:
    std::string class_name() const override { return "Stack"; }
    enum class Direction { Vertical, Horizontal };

    Stack(Direction dir = Direction::Vertical) : direction_(dir) {}

    void set_child_extent(float v) { child_extent_ = v; }
    void set_auto_size(bool v) { auto_size_ = v; }
    void set_padding(float v) { padding_ = v; }
    void set_spacing(float v) { spacing_ = v; }

    void layout_children();
    void draw(render::RenderContext& rc, const Theme& theme) override;

private:
    Direction direction_;
    float child_extent_ = 36.0f;
    float padding_ = 0.0f;
    float spacing_ = 8.0f;
    bool auto_size_ = false;
};

// ---------------------------------------------------------------------------
// ScrollView: vertical scrolling of children with wheel support.
// ---------------------------------------------------------------------------
class ScrollView : public Widget {
public:
    std::string class_name() const override { return "ScrollView"; }
    void set_content_height(float h) { content_height_ = h; }
    float scroll_offset() const { return scroll_; }

    // Sets the vertical scroll offset, clamped to [0, content_height - h].
    // Children shift by the applied delta so absolute positions (and hit
    // tests) stay correct -- the vertical twin of set_scroll_x, used by
    // hosts that re-place children themselves (e.g. to re-clamp after a
    // content-height change) without losing the scroll state.
    void set_scroll_y(float y);

    // Horizontal scrolling (appended): content wider than the bounds gets a
    // bottom scrollbar; set_scroll_x clamps to [0, content_width - bounds.w]
    // and shifts children so hit tests stay correct. Shift+wheel scrolls
    // horizontally too (consumed in on_mouse when the content is wider than
    // the viewport); a horizontal wheel message (WM_MOUSEHWHEEL) is not yet
    // wired, so Shift+wheel is the wheel-driven path.
    void set_content_width(float w) { content_width_ = w; }
    float scroll_x() const { return scroll_x_; }
    void set_scroll_x(float x);

    void draw(render::RenderContext& rc, const Theme& theme) override;
    bool on_mouse(const MouseEvent& ev) override;
    void on_update(float dt) override;
    bool is_animating() const override { return !thumb_hover_t_.settled(); }

private:
    // Thumb geometry helpers (absolute rects); empty when not scrollable.
    RectF v_thumb_rect() const;
    RectF h_thumb_rect() const;

    float content_height_ = 0.0f;
    float scroll_ = 0.0f;
    float content_width_ = 0.0f;
    float scroll_x_ = 0.0f;

    // Thumb drag state (vertical and horizontal).
    bool dragging_v_ = false;
    bool dragging_h_ = false;
    Vec2 drag_grab_;
    float drag_start_scroll_ = 0.0f;

    // Thumb hover state (color eases toward thumb_hover / thumb_pressed).
    bool thumb_hovered_ = false;
    Tween thumb_hover_t_;
};

} // namespace mgui::widgets