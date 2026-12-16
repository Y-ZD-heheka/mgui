// SpinBox: numeric entry with +/− step buttons and keyboard stepping.
#pragma once

#include "mgui/widgets/widget.hpp"

#include <functional>
#include <string>

namespace mgui::widgets {

// ---------------------------------------------------------------------------
// SpinBox (NumericUpDown): a value control with a text readout on the left
// and two square step buttons (+/−) stacked on the right.
//
//   - value is always clamped to [min_, max_];
//   - mouse click on + / − changes the value by one step (no long-press);
//   - when focused, Up/Down step by step and PageUp/PageDown by 10*step,
//     clamped at the ends;
//   - the readout is formatted with as many decimals as the step needs;
//   - on_change fires ONLY when the value actually changes (hitting min/max
//     again does not notify);
//   - focusable = true, so the widget joins the Tab focus ring and draws the
//     standard focus ring while focused;
//   - enabled = false disables both the buttons and the keyboard.
//
// Configuration self-corrects: set_min/set_max keep min <= max (the moved
// bound is clamped to the other), set_step treats a non-positive step as the
// default 1.0, and the current value is re-clamped after every range change
// (silently -- range setters never fire on_change).
// ---------------------------------------------------------------------------
class SpinBox : public Widget {
public:
    std::string class_name() const override { return "SpinBox"; }

    SpinBox();
    SpinBox(float value, float min_v, float max_v, float step,
            std::function<void(float)> on_change);

    // ---- Configuration (self-correcting; see class comment) ----
    void set_min(float v);
    void set_max(float v);
    void set_step(float v);
    float min_value() const { return min_; }
    float max_value() const { return max_; }
    float step() const { return step_; }

    float value() const { return value_; }
    // Clamped to [min,max]; notifies only when `notify` and the value moved.
    void set_value(float v, bool notify = false);

    void set_on_change(std::function<void(float)> cb) { on_change_ = std::move(cb); }

    // The readout text: current value formatted with the decimals the step
    // needs (step 0.5 -> one decimal, step 1 -> integer). Public for tests
    // and debug dumps.
    std::string formatted_value() const;

    // Absolute rects of the two step buttons. Both empty (never hit) while
    // the widget has no usable height.
    RectF plus_button_rect() const;
    RectF minus_button_rect() const;

    // ---- Widget interface ----
    void draw(render::RenderContext& rc, const Theme& theme) override;
    bool on_mouse(const MouseEvent& ev) override;
    // Consumes Up/Down/PageUp/PageDown key-downs while focused+enabled;
    // returns false otherwise (unfocused SpinBoxes never swallow keys).
    bool on_key(const KeyEvent& ev) override;
    void on_update(float dt) override;
    bool is_animating() const override {
        return !hover_plus_t_.settled() || !hover_minus_t_.settled();
    }
    CursorHint cursor_hint() const override { return CursorHint::Hand; }

    static constexpr float kDefaultStep = 1.0f;

private:
    // Re-clamps value_ into [min_, max_] after a configuration change.
    void apply_range();
    // Clamped step by delta; notifies on_change only when the value moved.
    void step_by(float delta);

    float min_ = 0.0f;
    float max_ = 100.0f;
    float step_ = kDefaultStep;
    float value_ = 0.0f; // always within [min_, max_]
    std::function<void(float)> on_change_;

    // Which step button is hovered (buttons are internal, so the hit state
    // is tracked here rather than via the widget `hovered` flag).
    bool hover_plus_ = false;
    bool hover_minus_ = false;
    Tween hover_plus_t_;  // 0 = none, 1 = hovered
    Tween hover_minus_t_; // 0 = none, 1 = hovered
};

} // namespace mgui::widgets