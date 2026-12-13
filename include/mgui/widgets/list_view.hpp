// ListView: scrollable, selectable list with single- or multi-column rows.
//
// The widget owns its vertical scrolling internally (wheel + draggable
// thumb): rows are drawn from the scroll offset and clipped to the widget
// bounds, so no child shifting is involved. Single click selects, a second
// click on the same row within 500 ms activates (double click), and the
// keyboard (Up/Down/Home/End/PageUp/PageDown, Enter/Space) drives selection
// with automatic scroll-into-view.
#pragma once

#include "mgui/widgets/widget.hpp"

#include <cstddef>
#include <chrono>
#include <functional>
#include <string>
#include <vector>

namespace mgui::widgets {

class ListView : public Widget {
public:
    std::string class_name() const override { return "ListView"; }

    ListView() { focusable = true; }

    // Returned by selected() when nothing is selected.
    static constexpr size_t npos = static_cast<size_t>(-1);

    // ---- Data ----
    // Single-column convenience: one row per string.
    void set_items(std::vector<std::string> items);
    // Full form: one row per cell vector. Rows may have differing widths;
    // the column count is the widest row.
    void set_rows(std::vector<std::vector<std::string>> rows);
    size_t item_count() const { return rows_.size(); }
    // Text of the first cell of row i ("" when out of range).
    const std::string& item_text(size_t i) const;

    // ---- Layout ----
    // Default matches ComboBox::kRowHeight (components.hpp).
    static constexpr float kDefaultRowHeight = 28.0f;
    void set_row_height(float h) { row_height_ = h > 0.0f ? h : 1.0f; }
    // Explicit per-column widths; when empty (the default) the columns are
    // split evenly across the widget width. The last column is stretched to
    // fill any remaining width.
    void set_column_widths(std::vector<float> widths) {
        column_widths_ = std::move(widths);
    }

    // ---- Selection ----
    size_t selected() const { return selected_; }
    // Out-of-range indices clear the selection. notify=true fires on_select.
    void set_selected(size_t i, bool notify = false);

    // ---- Scrolling ----
    float scroll_offset() const { return scroll_; }
    // Scrolls so that row `item` is fully visible (no-op when out of range).
    void scroll_to(size_t item);

    std::function<void(size_t)> on_select;
    std::function<void(size_t)> on_activate;

    // Absolute rect of row i (valid even for rows outside the visible
    // window; used for hit tests and by tests).
    RectF row_bounds(size_t i) const;

    void draw(render::RenderContext& rc, const Theme& theme) override;
    bool on_mouse(const MouseEvent& ev) override;
    bool on_key(const KeyEvent& ev) override;
    void on_update(float dt) override;
    bool is_animating() const override;

private:
    float max_scroll() const;
    void set_scroll(float v);
    size_t row_at(float y_abs) const;
    RectF v_thumb_rect() const;
    void sync_row_tweens();

    std::vector<std::vector<std::string>> rows_;
    // Widest row, cached at set_rows time: draw() must stay O(visible rows),
    // never O(total rows), or huge lists steal frame budget.
    size_t ncols_ = 0;
    size_t selected_ = npos;
    float row_height_ = kDefaultRowHeight;
    std::vector<float> column_widths_;
    float scroll_ = 0.0f;

    // Double-click tracking (same row within 500 ms activates).
    size_t last_click_row_ = npos;
    std::chrono::steady_clock::time_point last_click_time_{};

    // Vertical thumb drag state.
    bool dragging_ = false;
    float drag_grab_y_ = 0.0f;
    float drag_start_scroll_ = 0.0f;

    // Row / thumb hover state (row highlight fades via per-row tweens).
    size_t hover_row_ = npos;
    std::vector<Tween> row_tweens_;
    bool thumb_hovered_ = false;
    Tween thumb_hover_t_;
};

} // namespace mgui::widgets