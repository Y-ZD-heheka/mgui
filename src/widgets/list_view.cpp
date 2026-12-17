#include "mgui/widgets/list_view.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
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
    sel_indices_.clear();
    anchor_ = npos;
    request_invalidate();
}

void ListView::set_rows(std::vector<std::vector<std::string>> rows) {
    rows_ = std::move(rows);
    // Column count: the widest row, but never fewer than the header count.
    // An empty table with headers still lays out one column per title so
    // draw() honours its contract ("an empty sortable table still shows its
    // columns") and header clicks keep a real hit geometry (compute_column_
    // widths would otherwise come back empty and swallow the click).
    ncols_ = headers_.size();
    for (const auto& row : rows_) ncols_ = std::max(ncols_, row.size());
    if (selected_ >= rows_.size()) selected_ = npos;
    // Multi-selection follows the same rule: out-of-range entries drop out;
    // a dropped primary is removed from the set as well.
    if (selected_ == npos) {
        sel_indices_.erase(
            std::remove(sel_indices_.begin(), sel_indices_.end(), selected_),
            sel_indices_.end());
    }
    sel_indices_.erase(
        std::remove_if(sel_indices_.begin(), sel_indices_.end(),
                       [n = rows_.size()](size_t i) { return i >= n; }),
        sel_indices_.end());
    if (anchor_ >= rows_.size()) anchor_ = npos;
    // Replacing the data invalidates any previous column sort: the new rows
    // are unsorted until the next header click.
    sort_state_ = SortState{};
    scroll_ = std::clamp(scroll_, 0.0f, max_scroll());
    request_invalidate();
}

void ListView::set_column_headers(std::vector<std::string> headers) {
    headers_ = std::move(headers);
    if (headers_.empty()) sort_state_ = SortState{}; // no headers: no sorting
    // Keep the cached column count in sync with the new header count: the
    // headers alone must still produce one column per title (even with zero
    // rows) for the header row drawing and the header click geometry.
    ncols_ = headers_.size();
    for (const auto& row : rows_) ncols_ = std::max(ncols_, row.size());
    // Changing the header set changes row_view_height() (the header band is
    // kHeaderHeight tall when present), so max_scroll() moves with it.
    // Clearing the headers grows the row viewport by kHeaderHeight and
    // shrinks max_scroll: a scroll_ that sat at the old bottom is now out of
    // range (draw would paint the thumb past the widget bottom, since it is
    // drawn after the row clip pop with no clip of its own). Re-clamp at the
    // point of change instead of waiting for the next wheel/key scroll.
    scroll_ = std::clamp(scroll_, 0.0f, max_scroll());
    request_invalidate();
}

const std::string& ListView::item_text(size_t i) const {
    if (i >= rows_.size() || rows_[i].empty()) return empty_text();
    return rows_[i][0];
}

const std::string& ListView::cell_text(size_t i, size_t c) const {
    if (i >= rows_.size() || c >= rows_[i].size()) return empty_text();
    return rows_[i][c];
}

// ---------------------------------------------------------------------------
// Selection
// ---------------------------------------------------------------------------

void ListView::apply_selection(std::vector<size_t> indices, size_t primary,
                               bool notify) {
    // Clamp to the row count, sort ascending, drop duplicates.
    std::vector<size_t> clean;
    clean.reserve(indices.size());
    for (const size_t i : indices) {
        if (i < rows_.size()) clean.push_back(i);
    }
    std::sort(clean.begin(), clean.end());
    clean.erase(std::unique(clean.begin(), clean.end()), clean.end());

    // The primary row must belong to the set (or the set is empty):
    // e.g. Ctrl+clicking a selected row removes it, leaving no primary.
    if (primary >= rows_.size() ||
        !std::binary_search(clean.begin(), clean.end(), primary)) {
        primary = clean.empty() ? npos : clean.back();
    }
    if (clean == sel_indices_ && primary == selected_) return;

    sel_indices_ = std::move(clean);
    selected_ = primary;
    request_invalidate();
    if (notify && on_select) on_select(selected_);
}

void ListView::set_selected(size_t i, bool notify) {
    if (i >= rows_.size()) {
        // Clearing never notifies (existing behavior).
        if (selected_ == npos && sel_indices_.empty()) return;
        apply_selection({}, npos, false);
        anchor_ = npos;
        return;
    }
    if (i == selected_ && sel_indices_ == std::vector<size_t>{i}) return;
    apply_selection({i}, i, notify);
    anchor_ = i;
}

bool ListView::is_row_selected(size_t i) const {
    return std::binary_search(sel_indices_.begin(), sel_indices_.end(), i);
}

// ---------------------------------------------------------------------------
// Scrolling / geometry
// ---------------------------------------------------------------------------

float ListView::row_view_height() const {
    const float hh = headers_.empty() ? 0.0f : kHeaderHeight;
    return std::max(0.0f, bounds().h - hh);
}

float ListView::row_area_top(const RectF& r) const {
    return r.y + (headers_.empty() ? 0.0f : kHeaderHeight);
}

std::vector<float> ListView::compute_column_widths(float widget_w) const {
    std::vector<float> col_w(ncols_, 0.0f);
    if (ncols_ > 0) {
        if (column_widths_.empty()) {
            std::fill(col_w.begin(), col_w.end(),
                      widget_w / static_cast<float>(ncols_));
        } else {
            float used = 0.0f;
            for (size_t c = 0; c < ncols_; ++c) {
                col_w[c] = c < column_widths_.size() ? column_widths_[c] : 0.0f;
                used += col_w[c];
            }
            if (used < widget_w) {
                col_w[ncols_ - 1] += widget_w - used;
            }
        }
    }
    return col_w;
}

float ListView::max_scroll() const {
    const float content = rows_.size() * row_height_;
    return std::max(0.0f, content - row_view_height());
}

void ListView::set_scroll(float v) {
    const float clamped = std::clamp(v, 0.0f, max_scroll());
    if (clamped == scroll_) return;
    scroll_ = clamped;
    request_invalidate();
}

void ListView::scroll_to(size_t item) {
    const float view_h = row_view_height();
    if (item >= rows_.size() || view_h <= 0.0f) return;
    const float top = static_cast<float>(item) * row_height_;
    if (top < scroll_) {
        set_scroll(top);
    } else if (top + row_height_ > scroll_ + view_h) {
        set_scroll(top + row_height_ - view_h);
    }
}

size_t ListView::row_at(float y_abs) const {
    const RectF r = absolute_bounds();
    const float rel = y_abs - (row_area_top(r) - scroll_);
    if (rel < 0.0f) return npos;
    const size_t i = static_cast<size_t>(rel / row_height_);
    return i < rows_.size() ? i : npos;
}

RectF ListView::row_bounds(size_t i) const {
    const RectF r = absolute_bounds();
    return RectF(r.x,
                 row_area_top(r) + static_cast<float>(i) * row_height_ - scroll_,
                 r.w, row_height_);
}

RectF ListView::v_thumb_rect() const {
    const RectF r = absolute_bounds();
    const float ms = max_scroll();
    if (ms <= 0.0f || rows_.empty()) return {};
    const float view_h = row_view_height();
    const float ratio = view_h / (rows_.size() * row_height_);
    const float thumb_h = std::max(30.0f, view_h * ratio);
    const float travel = std::max(0.0f, view_h - thumb_h);
    const float thumb_y = row_area_top(r) + (scroll_ / ms) * travel;
    return RectF(r.right() - 8.0f, thumb_y, 4.0f, thumb_h);
}

// ---------------------------------------------------------------------------
// Sorting
// ---------------------------------------------------------------------------

void ListView::sort_by(size_t col) {
    // Same column clicked again toggles the direction; a different column
    // (or the first click) starts ascending.
    SortDirection dir;
    if (!sort_state_.active || sort_state_.column != col) {
        dir = SortDirection::Ascending;
    } else {
        dir = (sort_state_.direction == SortDirection::Ascending)
                  ? SortDirection::Descending
                  : SortDirection::Ascending;
    }
    sort_state_ = SortState{col, dir, true};

    const size_t n = rows_.size();
    if (n > 1) {
        // Stable sort over an index permutation: equal keys keep their
        // relative order, and the permutation doubles as the selection
        // identity map (selected_ follows the same data row).
        std::vector<size_t> order(n);
        std::iota(order.begin(), order.end(), 0);
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
            const std::string& ta =
                col < rows_[a].size() ? rows_[a][col] : empty_text();
            const std::string& tb =
                col < rows_[b].size() ? rows_[b][col] : empty_text();
            return dir == SortDirection::Descending ? tb < ta : ta < tb;
        });

        // Old row -> new row permutation inverse (selection identity map).
        std::vector<size_t> inv(n);
        for (size_t i = 0; i < n; ++i) inv[order[i]] = i;

        const size_t sel_old = selected_;
        std::vector<std::vector<std::string>> sorted(n);
        for (size_t i = 0; i < n; ++i) sorted[i] = std::move(rows_[order[i]]);
        rows_ = std::move(sorted);

        if (sel_old != npos) {
            selected_ = inv[sel_old];
        }
        // The whole multi-selection and the Shift anchor follow the same
        // data rows. The permutation can reorder sel_indices_: a stable sort
        // only preserves the relative order of equal keys, so two selected
        // rows with different keys may swap positions. Re-sort afterwards to
        // keep the "ascending, duplicate-free" invariant that
        // is_row_selected's binary_search relies on (inv is a permutation of
        // a duplicate-free set, so a plain sort suffices -- no re-dedup).
        for (size_t& i : sel_indices_) i = inv[i];
        std::sort(sel_indices_.begin(), sel_indices_.end());
        if (anchor_ != npos) anchor_ = inv[anchor_];
    }
    // Hover and double-click tracking hold row indices; they are stale
    // after a reorder.
    hover_row_ = npos;
    last_click_row_ = npos;
    request_invalidate();
    if (on_sort) on_sort(col, dir);
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

void ListView::sync_row_tweens() {
    if (row_tweens_.size() != rows_.size()) row_tweens_.resize(rows_.size());
}

void ListView::draw_sort_indicator(render::RenderContext& rc, float right_x,
                                   float center_y, SortDirection dir,
                                   render::Color color) {
    // Three shrinking bars (same idiom as the ComboBox dropdown arrow in
    // components.cpp; the baked atlas covers ASCII only, so no glyph):
    // ascending points up, descending points down.
    const float ax = right_x - 14.0f;
    if (dir == SortDirection::Ascending) {
        rc.solid_rect(ax, center_y + 1.0f, 10.0f, 2.0f, color);
        rc.solid_rect(ax + 2.0f, center_y - 1.0f, 6.0f, 2.0f, color);
        rc.solid_rect(ax + 4.0f, center_y - 3.0f, 2.0f, 2.0f, color);
    } else {
        rc.solid_rect(ax, center_y - 3.0f, 10.0f, 2.0f, color);
        rc.solid_rect(ax + 2.0f, center_y - 1.0f, 6.0f, 2.0f, color);
        rc.solid_rect(ax + 4.0f, center_y + 1.0f, 2.0f, 2.0f, color);
    }
}

void ListView::draw_header(render::RenderContext& rc, const Theme& theme,
                           const RectF& r,
                           const std::vector<float>& col_w) const {
    if (headers_.empty()) return;
    const RectF hr(r.x, r.y, r.w, kHeaderHeight);
    // Header surface: control background, rounded like the widget body so
    // the top corners match (the lower corners blend into the identically
    // colored body).
    rc.solid_rect(hr.x, hr.y, hr.w, hr.h, theme.control_bg, theme.radius_small);

    const size_t ncells = std::min(headers_.size(), col_w.size());
    const render::Color fg = enabled ? theme.text : theme.text_dim;
    float cx = hr.x;
    for (size_t c = 0; c < ncells; ++c) {
        rc.push_clip(cx, hr.y, col_w[c], hr.h);
        const float baseline = hr.y + hr.h * 0.5f + theme.font_size * 0.35f;
        rc.text(headers_[c], cx + 10.0f, baseline, fg);
        if (sort_state_.active && sort_state_.column == c) {
            draw_sort_indicator(rc, cx + col_w[c] - 4.0f, hr.center_y(),
                                sort_state_.direction, theme.text_dim);
        }
        rc.pop_clip();
        cx += col_w[c];
    }
}

void ListView::draw(render::RenderContext& rc, const Theme& theme) {
    const RectF r = absolute_bounds();
    sync_row_tweens();

    // Background + border.
    rc.solid_rect(r.x, r.y, r.w, r.h, theme.control_bg, theme.radius_small);
    Widget::draw_outline(rc, r, theme.panel_border, theme.border_width);

    // Column layout: explicit widths when set, even split otherwise; the
    // last column absorbs any leftover width. ncols_ is cached at
    // set_rows/set_column_headers time (widest row, or the header count
    // when larger) so this stays O(visible rows) per frame. Shared by the
    // header row and the row cells.
    const std::vector<float> col_w = compute_column_widths(r.w);

    // Header row on top (also with empty rows: an empty sortable table
    // still shows its columns). Without headers this is a no-op and the
    // row area starts at the widget top, exactly as before.
    draw_header(rc, theme, r, col_w);

    if (!rows_.empty() && r.h > 0.0f && row_height_ > 0.0f) {
        // Rows are clipped to the row area below the header (same pattern
        // as ScrollView::draw); rows outside the scroll window are skipped.
        const float top = row_area_top(r);
        const float view_h = r.h - (top - r.y);
        rc.push_clip(r.x, top, r.w, view_h);
        const size_t n = rows_.size();
        const size_t first =
            std::min(n - 1, static_cast<size_t>(std::floor(scroll_ / row_height_)));
        const size_t last = std::min(
            n - 1,
            static_cast<size_t>(std::floor((scroll_ + view_h) / row_height_)) + 1);
        const render::Color fg = enabled ? theme.text : theme.text_dim;
        for (size_t i = first; i <= last; ++i) {
            const float y = top + static_cast<float>(i) * row_height_ - scroll_;
            if (y + row_height_ <= top || y >= top + view_h) continue;

            // Row hover: full-row rect fading in via the per-row tween (E1);
            // the selection highlight (accent) is drawn over it, so selected
            // rows (primary or multi-select) skip the hover quad.
            const bool sel = is_row_selected(i);
            if (row_tweens_[i].value > 0.001f && !sel) {
                const render::Color hover_bg = lerp_color(
                    theme.control_bg, theme.control_hover, row_tweens_[i].value);
                rc.solid_rect(r.x + 2.0f, y, r.w - 4.0f, row_height_, hover_bg,
                              theme.radius_tiny);
            }

            if (sel) {
                rc.solid_rect(r.x + 2.0f, y, r.w - 4.0f, row_height_, theme.accent,
                              theme.radius_tiny);
            }

            float cx = r.x;
            for (size_t c = 0; c < col_w.size() && c < rows_[i].size(); ++c) {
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

    // Re-clamp the scroll offset against the current viewport (same pattern
    // as ScrollView::on_update in widgets.cpp). set_bounds is a plain
    // setter, so growing the widget shrinks max_scroll() while scroll_ can
    // sit above it until the next wheel/key scroll; feeding the current
    // offset back through set_scroll clamps it to [0, max_scroll] (and
    // invalidates when the value actually changed), keeping scroll_offset(),
    // the drawn rows and the thumb consistent every frame.
    set_scroll(scroll_);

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

            // Header click: sort by the clicked column. Consumed here so it
            // never reaches row selection/activation (the thumb lives below
            // the header row and cannot overlap it either).
            if (!headers_.empty() && ev.pos.y < r.y + kHeaderHeight) {
                const std::vector<float> col_w = compute_column_widths(r.w);
                float cx = r.x;
                for (size_t c = 0; c < col_w.size(); ++c) {
                    if (ev.pos.x < cx + col_w[c]) {
                        if (c < headers_.size()) sort_by(c);
                        break;
                    }
                    cx += col_w[c];
                }
                return true;
            }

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

            // Selection modes (list_view.hpp "Multi-selection"):
            //   plain click  -> single-select row (existing behavior);
            //   Ctrl+click   -> toggle row in the selection set;
            //   Shift+click  -> select the anchor..row range inclusive.
            const bool ctrl = (ev.mods & ModCtrl) != 0;
            const bool shift = (ev.mods & ModShift) != 0 && !ctrl;
            if (ctrl) {
                std::vector<size_t> next = sel_indices_;
                const auto it = std::find(next.begin(), next.end(), row);
                if (it != next.end()) {
                    next.erase(it);
                } else {
                    next.push_back(row);
                }
                apply_selection(std::move(next), row, true);
                anchor_ = row;
            } else if (shift) {
                const size_t from = (anchor_ != npos && anchor_ < rows_.size())
                                        ? anchor_
                                        : row;
                const size_t lo = std::min(from, row);
                const size_t hi = std::max(from, row);
                std::vector<size_t> next;
                next.reserve(hi - lo + 1);
                for (size_t i = lo; i <= hi; ++i) next.push_back(i);
                apply_selection(std::move(next), row, true);
            } else {
                set_selected(row, true); // resets to single selection
            }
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
            const float travel = std::max(0.0f, row_view_height() - thumb.h);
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
        std::max<size_t>(1, static_cast<size_t>(row_view_height() / row_height_));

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