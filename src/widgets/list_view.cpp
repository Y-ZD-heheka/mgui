#include "mgui/widgets/list_view.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace mgui::widgets {

namespace {
const std::string& empty_text() {
    static const std::string kEmpty;
    return kEmpty;
}
} // namespace

// ---------------------------------------------------------------------------
// Data
// ---------------------------------------------------------------------------

void ListView::set_items(std::vector<std::string> items) {
    std::vector<std::vector<std::string>> rows;
    rows.reserve(items.size());
    for (auto& item : items) rows.push_back({std::move(item)});
    set_rows(std::move(rows));
    selected_ = npos;
    request_invalidate();
}

void ListView::set_rows(std::vector<std::vector<std::string>> rows) {
    rows_ = std::move(rows);
    ncols_ = 0;
    for (const auto& row : rows_) ncols_ = std::max(ncols_, row.size());
    if (selected_ >= rows_.size()) selected_ = npos;
    scroll_ = std::clamp(scroll_, 0.0f, max_scroll());
    request_invalidate();
}

const std::string& ListView::item_text(size_t i) const {
    if (i >= rows_.size() || rows_[i].empty()) return empty_text();
    return rows_[i][0];
}

// ---------------------------------------------------------------------------
// Selection
// ---------------------------------------------------------------------------

void ListView::set_selected(size_t i, bool notify) {
    if (i >= rows_.size()) {
        if (selected_ == npos) return;
        selected_ = npos;
        request_invalidate();
        return;
    }
    if (i == selected_) return;
    selected_ = i;
    request_invalidate();
    if (notify && on_select) on_select(i);
}

// ---------------------------------------------------------------------------
// Scrolling
// ---------------------------------------------------------------------------

float ListView::max_scroll() const {
    const float content = rows_.size() * row_height_;
    return std::max(0.0f, content - bounds().h);
}

void ListView::set_scroll(float v) {
    const float clamped = std::clamp(v, 0.0f, max_scroll());
    if (clamped == scroll_) return;
    scroll_ = clamped;
    request_invalidate();
}

void ListView::scroll_to(size_t item) {
    if (item >= rows_.size() || bounds().h <= 0.0f) return;
    const float top = static_cast<float>(item) * row_height_;
    if (top < scroll_) {
        set_scroll(top);
    } else if (top + row_height_ > scroll_ + bounds().h) {
        set_scroll(top + row_height_ - bounds().h);
    }
}

size_t ListView::row_at(float y_abs) const {
    const RectF r = absolute_bounds();
    const float rel = y_abs - (r.y - scroll_);
    if (rel < 0.0f) return npos;
    const size_t i = static_cast<size_t>(rel / row_height_);
    return i < rows_.size() ? i : npos;
}

RectF ListView::row_bounds(size_t i) const {
    const RectF r = absolute_bounds();
    return RectF(r.x, r.y + static_cast<float>(i) * row_height_ - scroll_, r.w,
                 row_height_);
}

RectF ListView::v_thumb_rect() const {
    const RectF r = absolute_bounds();
    const float ms = max_scroll();
    if (ms <= 0.0f || rows_.empty()) return {};
    const float ratio = r.h / (rows_.size() * row_height_);
    const float thumb_h = std::max(30.0f, r.h * ratio);
    const float travel = std::max(0.0f, r.h - thumb_h);
    const float thumb_y = r.y + (scroll_ / ms) * travel;
    return RectF(r.right() - 8.0f, thumb_y, 4.0f, thumb_h);
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

void ListView::sync_row_tweens() {
    if (row_tweens_.size() != rows_.size()) row_tweens_.resize(rows_.size());
}

void ListView::draw(render::RenderContext& rc, const Theme& theme) {
    const RectF r = absolute_bounds();
    sync_row_tweens();

    // Background + border.
    rc.solid_rect(r.x, r.y, r.w, r.h, theme.control_bg, theme.radius_small);
    Widget::draw_outline(rc, r, theme.panel_border, theme.border_width);

    if (!rows_.empty() && r.h > 0.0f && row_height_ > 0.0f) {
        // Column layout: explicit widths when set, even split otherwise;
        // the last column absorbs any leftover width. ncols_ is cached at
        // set_rows time so this stays O(visible rows) per frame.
        const size_t ncols = ncols_;
        std::vector<float> col_w(ncols, 0.0f);
        if (ncols > 0) {
            if (column_widths_.empty()) {
                std::fill(col_w.begin(), col_w.end(), r.w / static_cast<float>(ncols));
            } else {
                float used = 0.0f;
                for (size_t c = 0; c < ncols; ++c) {
                    col_w[c] = c < column_widths_.size() ? column_widths_[c] : 0.0f;
                    used += col_w[c];
                }
                if (used < r.w) {
                    col_w[ncols - 1] += r.w - used;
                }
            }
        }

        // Rows are clipped to the widget bounds (same pattern as
        // ScrollView::draw); rows outside the scroll window are skipped.
        rc.push_clip(r.x, r.y, r.w, r.h);
        const size_t n = rows_.size();
        const size_t first =
            std::min(n - 1, static_cast<size_t>(std::floor(scroll_ / row_height_)));
        const size_t last = std::min(
            n - 1, static_cast<size_t>(std::floor((scroll_ + r.h) / row_height_)) + 1);
        const render::Color fg = enabled ? theme.text : theme.text_dim;
        for (size_t i = first; i <= last; ++i) {
            const float y = r.y + static_cast<float>(i) * row_height_ - scroll_;
            if (y + row_height_ <= r.y || y >= r.y + r.h) continue;

            // Row hover: full-row rect fading in via the per-row tween (E1);
            // the selection highlight (accent) is drawn over it.
            if (row_tweens_[i].value > 0.001f && i != selected_) {
                const render::Color hover_bg = lerp_color(
                    theme.control_bg, theme.control_hover, row_tweens_[i].value);
                rc.solid_rect(r.x + 2.0f, y, r.w - 4.0f, row_height_, hover_bg,
                              theme.radius_tiny);
            }

            if (i == selected_) {
                rc.solid_rect(r.x + 2.0f, y, r.w - 4.0f, row_height_, theme.accent,
                              theme.radius_tiny);
            }

            float cx = r.x;
            for (size_t c = 0; c < ncols && c < rows_[i].size(); ++c) {
                rc.push_clip(cx, y, col_w[c], row_height_);
                const float baseline =
                    y + row_height_ * 0.5f + theme.font_size * 0.35f;
                rc.text(rows_[i][c], cx + 10.0f, baseline, fg);
                rc.pop_clip();
                cx += col_w[c];
            }
        }
        rc.pop_clip();

        // Draggable vertical thumb: base thumb color, eased toward
        // thumb_hover on hover, snapped to thumb_pressed while dragging
        // (E9). Width stays 4px, radius track_height/2.
        const RectF thumb = v_thumb_rect();
        if (thumb.w > 0.0f) {
            render::Color thumb_c = theme.thumb;
            if (dragging_) {
                thumb_c = theme.thumb_pressed;
            } else if (thumb_hover_t_.value > 0.0f) {
                thumb_c = lerp_color(theme.thumb, theme.thumb_hover,
                                     thumb_hover_t_.value);
            }
            rc.solid_rect(thumb.x, thumb.y, thumb.w, thumb.h, thumb_c,
                          theme.track_height * 0.5f);
        }
    }

    if (debug_bounds) {
        draw_outline(rc, r, {255, 80, 80, 200});
    }
    Widget::draw(rc, theme);
}

void ListView::on_update(float dt) {
    sync_row_tweens();
    const float ms = root_motion_scale();

    // The mouse may leave without sending another Move (e.g. onto an
    // overlapping sibling): drop hover state when the root's hover target
    // is no longer this widget.
    Widget* top = this;
    while (top->parent) top = top->parent;
    if (auto* root = dynamic_cast<WidgetRoot*>(top)) {
        bool over = false;
        for (Widget* w = root->hovered_widget(); w; w = w->parent) {
            if (w == this) { over = true; break; }
        }
        if (!over) {
            hover_row_ = npos;
            thumb_hovered_ = false;
        }
    }

    for (size_t i = 0; i < row_tweens_.size(); ++i) {
        row_tweens_[i].speed = 14.0f * ms;
        row_tweens_[i].target = (i == hover_row_) ? 1.0f : 0.0f;
        row_tweens_[i].update(dt);
    }
    thumb_hover_t_.speed = 14.0f * ms;
    thumb_hover_t_.target = (thumb_hovered_ && !dragging_) ? 1.0f : 0.0f;
    thumb_hover_t_.update(dt);
}

bool ListView::is_animating() const {
    for (const auto& t : row_tweens_) {
        if (!t.settled()) return true;
    }
    return !thumb_hover_t_.settled();
}

// ---------------------------------------------------------------------------
// Mouse
// ---------------------------------------------------------------------------

bool ListView::on_mouse(const MouseEvent& ev) {
    if (!enabled) return false;
    const RectF r = absolute_bounds();

    switch (ev.type) {
        case MouseEventType::Down: {
            if (ev.button != MouseButton::Left || !r.contains(ev.pos)) return false;

            // Thumb grab (hit area padded 2px around the drawn thumb).
            const RectF thumb = v_thumb_rect();
            if (thumb.w > 0.0f &&
                RectF(thumb.x - 2.0f, thumb.y - 2.0f, thumb.w + 4.0f,
                      thumb.h + 4.0f)
                    .contains(ev.pos)) {
                dragging_ = true;
                drag_grab_y_ = ev.pos.y;
                drag_start_scroll_ = scroll_;
                return true;
            }

            const size_t row = row_at(ev.pos.y);
            if (row == npos) return false;

            // Double click: same row within 500 ms activates.
            const auto now = std::chrono::steady_clock::now();
            const bool dbl = row == last_click_row_ &&
                             std::chrono::duration_cast<std::chrono::milliseconds>(
                                 now - last_click_time_)
                                     .count() < 500;
            last_click_row_ = row;
            last_click_time_ = now;

            set_selected(row, true);
            if (dbl && on_activate) {
                on_activate(row);
                return true;
            }
            return true;
        }
        case MouseEventType::Move: {
            if (!dragging_) {
                // Row / thumb hover tracking (not consumed; the widget
                // stays hover-transparent).
                sync_row_tweens();
                const RectF thumb = v_thumb_rect();
                if (thumb.w > 0.0f &&
                    RectF(thumb.x - 2.0f, thumb.y - 2.0f, thumb.w + 4.0f,
                          thumb.h + 4.0f)
                        .contains(ev.pos)) {
                    thumb_hovered_ = true;
                    hover_row_ = npos;
                } else {
                    thumb_hovered_ = false;
                    hover_row_ = r.contains(ev.pos) ? row_at(ev.pos.y) : npos;
                }
                return false;
            }
            const RectF thumb = v_thumb_rect();
            const float travel = std::max(0.0f, r.h - thumb.h);
            const float ms = max_scroll();
            if (travel > 0.0f && ms > 0.0f) {
                const float delta =
                    (ev.pos.y - drag_grab_y_) / travel * ms;
                set_scroll(drag_start_scroll_ + delta);
            }
            return true;
        }
        case MouseEventType::Up: {
            if (dragging_) {
                dragging_ = false;
                return true;
            }
            return false;
        }
        case MouseEventType::Scroll: {
            if (!r.contains(ev.pos)) return false;
            if (max_scroll() <= 0.0f) return false;
            set_scroll(scroll_ - ev.scroll_delta * 40.0f);
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// Keyboard
// ---------------------------------------------------------------------------

bool ListView::on_key(const KeyEvent& ev) {
    if (!enabled || !ev.down || rows_.empty()) return false;

    const size_t n = rows_.size();
    const size_t per_page =
        std::max<size_t>(1, static_cast<size_t>(bounds().h / row_height_));

    switch (ev.key) {
        case Key::Down:
            set_selected(selected_ == npos ? 0 : std::min(n - 1, selected_ + 1));
            if (selected_ != npos) scroll_to(selected_);
            return true;
        case Key::Up:
            set_selected(selected_ == npos ? n - 1
                                           : (selected_ > 0 ? selected_ - 1 : 0));
            if (selected_ != npos) scroll_to(selected_);
            return true;
        case Key::Home:
            set_selected(0);
            scroll_to(0);
            return true;
        case Key::End:
            set_selected(n - 1);
            scroll_to(n - 1);
            return true;
        case Key::PageDown:
            set_selected(selected_ == npos
                             ? std::min(n - 1, per_page)
                             : std::min(n - 1, selected_ + per_page));
            if (selected_ != npos) scroll_to(selected_);
            return true;
        case Key::PageUp:
            set_selected(selected_ == npos ? 0
                                           : (selected_ > per_page
                                                  ? selected_ - per_page
                                                  : 0));
            if (selected_ != npos) scroll_to(selected_);
            return true;
        case Key::Enter:
        case Key::Space:
            if (selected_ != npos && on_activate) on_activate(selected_);
            return true;
        default:
            return false;
    }
}

} // namespace mgui::widgets