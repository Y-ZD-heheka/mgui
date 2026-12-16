// SpinBox implementation. See include/mgui/widgets/spin_box.hpp for the
// behavior contract (clamping, self-correcting configuration, change-only
// notification, keyboard stepping).
#include "mgui/widgets/spin_box.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace mgui::widgets {

namespace {

// Decimals needed to represent `step` as an integer: 0.5 -> 1, 0.25 -> 2,
// 1 -> 0. Bounded at 9 (beyond that the readout is meaningless anyway).
int decimals_for_step(float step) {
    if (!(step > 0.0f)) return 0; // defensive: step is always > 0 by contract
    float s = step;
    int d = 0;
    while (d < 9 && std::fabs(s - std::round(s)) > 1e-4f) {
        s *= 10.0f;
        ++d;
    }
    return d;
}

} // namespace

SpinBox::SpinBox() {
    // Joins the Tab focus ring by default, like Button/Checkbox/Slider.
    focusable = true;
}

SpinBox::SpinBox(float value, float min_v, float max_v, float step,
                 std::function<void(float)> on_change)
    : on_change_(std::move(on_change)) {
    focusable = true;
    // Same self-correction rules as the setters below.
    min_ = min_v;
    max_ = max_v;
    // Same rule as set_max: a max below the min is pulled up to the min.
    if (max_ < min_) max_ = min_;
    step_ = (step > 0.0f) ? step : kDefaultStep;
    value_ = std::clamp(value, min_, max_);
}

void SpinBox::set_min(float v) {
    min_ = v;
    if (min_ > max_) min_ = max_; // self-correct: min never exceeds max
    apply_range();
}

void SpinBox::set_max(float v) {
    max_ = v;
    if (max_ < min_) max_ = min_; // self-correct: max never below min
    apply_range();
}

void SpinBox::set_step(float v) {
    // A non-positive step would make the control a no-op; fall back to the
    // documented default instead.
    step_ = (v > 0.0f) ? v : kDefaultStep;
    request_invalidate();
}

void SpinBox::apply_range() {
    const float clamped = std::clamp(value_, min_, max_);
    if (clamped != value_) {
        value_ = clamped;
        request_invalidate();
    }
}

void SpinBox::set_value(float v, bool notify) {
    v = std::clamp(v, min_, max_);
    if (v == value_) return;
    value_ = v;
    request_invalidate();
    if (notify && on_change_) on_change_(v);
}

void SpinBox::step_by(float delta) {
    // step_by is always called with a multiple of step_; clamp, then notify
    // only on an actual move (hitting min/max repeatedly is silent).
    set_value(value_ + delta, true);
}

std::string SpinBox::formatted_value() const {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.*f", decimals_for_step(step_), value_);
    return std::string(buf);
}

RectF SpinBox::plus_button_rect() const {
    const RectF r = absolute_bounds();
    if (r.h <= 0.0f || r.w <= 0.0f) return {};
    // Square buttons on the right edge, stacked: + on top, − below.
    const float bw = std::min(r.h, r.w);
    return RectF(r.right() - bw, r.y, bw, r.h * 0.5f);
}

RectF SpinBox::minus_button_rect() const {
    const RectF r = absolute_bounds();
    if (r.h <= 0.0f || r.w <= 0.0f) return {};
    const float bw = std::min(r.h, r.w);
    return RectF(r.right() - bw, r.center_y(), bw, r.h - r.h * 0.5f);
}

void SpinBox::draw(render::RenderContext& rc, const Theme& theme) {
    const RectF r = absolute_bounds();

    // Body background.
    render::Color bg = enabled ? theme.control_bg
                               : disabled_blend(theme, theme.control_bg);
    rc.solid_rect(r.x, r.y, r.w, r.h, bg, theme.radius_small);
    draw_outline(rc, r, theme.panel_border, theme.border_width);

    // Step buttons: square column on the right, + above −. Hover eases the
    // button bg toward control_hover; disabled state blends both.
    const RectF pr = plus_button_rect();
    const RectF mr = minus_button_rect();
    if (pr.w > 0.0f && mr.w > 0.0f) {
        // Separator between the readout area and the buttons.
        rc.solid_rect(pr.x, r.y + theme.border_width, theme.border_width,
                      r.h - 2.0f * theme.border_width, theme.panel_border);
        // Mid-line between the two buttons.
        rc.solid_rect(pr.x, r.center_y() - theme.border_width * 0.5f, pr.w,
                      theme.border_width, theme.panel_border);

        auto draw_btn = [&](const RectF& br, const char* glyph, float t) {
            render::Color btn_bg =
                lerp_color(theme.control_bg, theme.control_hover, t * 0.9f);
            if (!enabled) btn_bg = disabled_blend(theme, btn_bg);
            rc.solid_rect(br.x, br.y, br.w, br.h, btn_bg, theme.radius_tiny);
            render::Color fg = enabled ? theme.text
                                       : disabled_blend(theme, theme.text);
            const float tw = rc.text_width(glyph);
            rc.text(glyph, br.center_x() - tw * 0.5f,
                    br.center_y() + theme.font_size * 0.35f, fg);
        };
        draw_btn(pr, "+", hover_plus_t_.value);
        draw_btn(mr, "-", hover_minus_t_.value);
    }

    // Value readout: formatted per the step's decimals, left-aligned,
    // ellipsized to the space left of the buttons.
    const float text_right = (pr.w > 0.0f) ? pr.x - theme.padding_small
                                           : r.right() - theme.padding_small;
    const float text_w = text_right - (r.x + theme.padding);
    std::string text = formatted_value();
    if (text_w > 0.0f) text = rc.ellipsized(text, text_w);
    render::Color text_c = enabled ? theme.text : disabled_blend(theme, theme.text);
    rc.text(text, r.x + theme.padding,
            r.center_y() + theme.font_size * 0.35f, text_c);

    // Children (none expected) + debug outline + focus ring when focused.
    Widget::draw(rc, theme);
}

bool SpinBox::on_mouse(const MouseEvent& ev) {
    if (!enabled) return false;
    switch (ev.type) {
        case MouseEventType::Move: {
            // Track which button is hovered for the draw tint (not consumed).
            hover_plus_ = plus_button_rect().contains(ev.pos);
            hover_minus_ = minus_button_rect().contains(ev.pos);
            return false;
        }
        case MouseEventType::Down: {
            if (ev.button != MouseButton::Left) return false;
            // One click = one step; no long-press repeat.
            if (plus_button_rect().contains(ev.pos)) {
                step_by(step_);
                return true;
            }
            if (minus_button_rect().contains(ev.pos)) {
                step_by(-step_);
                return true;
            }
            return false;
        }
        default:
            return false;
    }
}

bool SpinBox::on_key(const KeyEvent& ev) {
    // Only engaged while focused and enabled; unfocused SpinBoxes never
    // swallow key events (the key keeps bubbling).
    if (!focused || !enabled || !ev.down) return false;
    float delta = 0.0f;
    switch (ev.key) {
        case Key::Up:
            delta = step_;
            break;
        case Key::Down:
            delta = -step_;
            break;
        case Key::PageUp:
            delta = 10.0f * step_;
            break;
        case Key::PageDown:
            delta = -10.0f * step_;
            break;
        default:
            return false;
    }
    step_by(delta);
    return true;
}

void SpinBox::on_update(float dt) {
    const float ms = root_motion_scale();
    hover_plus_t_.speed = 14.0f * ms;
    hover_plus_t_.target = (enabled && hover_plus_) ? 1.0f : 0.0f;
    hover_plus_t_.update(dt);
    hover_minus_t_.speed = 14.0f * ms;
    hover_minus_t_.target = (enabled && hover_minus_) ? 1.0f : 0.0f;
    hover_minus_t_.update(dt);
}

} // namespace mgui::widgets