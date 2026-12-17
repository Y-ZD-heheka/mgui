// ListView: scrollable, selectable list with single- or multi-column rows.
//
// The widget owns its vertical scrolling internally (wheel + draggable
// thumb): rows are drawn from the scroll offset and clipped to the widget
// bounds, so no child shifting is involved. Single click selects, a second
// click on the same row within 500 ms activates (double click), and the
// keyboard (Up/Down/Home/End/PageUp/PageDown, Enter/Space) drives selection
// with automatic scroll-into-view.
//
// Multi-selection: Ctrl+click toggles a row in the selection set
// (selected_indices()), Shift+click selects the range from the anchor row
// (set by the last plain/Ctrl click) to the clicked row; every selected row
// is drawn highlighted.
//
// Optional column headers (set_column_headers) draw a fixed-height header
// row at the top; clicking a header sorts the rows by that column (first
// click ascending, further clicks toggle, stable sort) with the selection
// following the selected row by identity. Without headers the widget has no
// header row and is not sortable.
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
    // Text of cell (row i, column c) ("" when out of range).
    const std::string& cell_text(size_t i, size_t c) const;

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

    // ---- Column headers / sorting ----
    // Fixed height of the header row drawn at the top of the widget when
    // headers are set (the row area shifts down by this amount; row_bounds
    // includes the offset). Without headers the widget behaves exactly as
    // before: no header row, rows start at the widget top.
    static constexpr float kHeaderHeight = 28.0f;

    // Sort direction of a sorted column.
    enum class SortDirection : uint8_t { Ascending = 0, Descending = 1 };

    // State of the column sort; `active` is false until a header click has
    // sorted the list (and after set_rows replaces the data).
    struct SortState {
        size_t column = 0;
        SortDirection direction = SortDirection::Ascending;
        bool active = false;
    };

    // Sets the header titles. When non-empty, a header row of kHeaderHeight
    // is drawn at the top (control background + text) and clicking a header
    // sorts by that column: first click ascending, further clicks on the
    // same column toggle the direction (stable sort). Clicking another
    // column restarts at ascending. Clearing (empty vector) removes the
    // header row and disables sorting; existing row order is kept.
    void set_column_headers(std::vector<std::string> headers);

    SortState sort_state() const { return sort_state_; }

    std::function<void(size_t, SortDirection)> on_sort;

    // ---- Selection ----
    // Primary selected row (npos when nothing is selected). For multi-
    // selections this is the most recently clicked / toggled row.
    size_t selected() const { return selected_; }
    // Out-of-range indices clear the selection (single-select semantics:
    // replaces any multi-selection with just row i). notify=true fires
    // on_select.
    void set_selected(size_t i, bool notify = false);

    // ---- Multi-selection ----
    // Selected row indices, ascending and duplicate-free. A plain left
    // click selects exactly one row; Ctrl+click toggles the clicked row in
    // the set; Shift+click selects the whole range from the anchor row
    // (set by the last plain click / Ctrl+click) to the clicked row.
    // on_select fires whenever the selection changes, carrying the primary
    // selected row (selected()).
    const std::vector<size_t>& selected_indices() const { return sel_indices_; }
    bool is_row_selected(size_t i) const;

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
    // Replaces the selection set. `indices` is sorted, de-duplicated and
    // clamped to the row count here; `primary` becomes selected() and the
    // Shift anchor. notify=true fires on_select when the selection changed.
    void apply_selection(std::vector<size_t> indices, size_t primary,
                         bool notify);
    // Anchor row for Shift+click range selection.
    size_t anchor_ = npos;
    size_t row_at(float y_abs) const;
    RectF v_thumb_rect() const;
    void sync_row_tweens();

    // Height of the row viewport (widget height minus the header row when
    // headers are set). Used by scrolling, the thumb and keyboard paging so
    // every scroll-related quantity agrees with the drawn row area.
    float row_view_height() const;
    // Top of the row area inside the widget (widget top + header offset).
    float row_area_top(const RectF& r) const;
    // Per-column widths for a widget of width `widget_w` (explicit widths
    // when set, even split otherwise; shared by rows and the header row).
    std::vector<float> compute_column_widths(float widget_w) const;
    // Stable-sorts rows by column `col`, toggling direction when the same
    // column is clicked again. Selection follows the selected row by
    // identity (index permutation), not by position.
    void sort_by(size_t col);
    // Draws the header row (background, titles, sort indicator). No-op
    // without headers.
    void draw_header(render::RenderContext& rc, const Theme& theme,
                     const RectF& r, const std::vector<float>& col_w) const;
    // Sort-direction indicator (three shrinking bars, ascending points up)
    // right-aligned inside the sorted column's header cell.
    static void draw_sort_indicator(render::RenderContext& rc, float right_x,
                                    float center_y, SortDirection dir,
                                    render::Color color);

    std::vector<std::vector<std::string>> rows_;
    // Widest row, cached at set_rows time: draw() must stay O(visible rows),
    // never O(total rows), or huge lists steal frame budget.
    size_t ncols_ = 0;
    size_t selected_ = npos;
    // Selected row indices, ascending, duplicate-free. Always contains
    // selected_ (when selected_ != npos); kept in sync by set_selected and
    // apply_selection, and permuted along with rows_ by sort_by.
    std::vector<size_t> sel_indices_;
    float row_height_ = kDefaultRowHeight;
    std::vector<float> column_widths_;
    float scroll_ = 0.0f;

    // Column headers (empty = no header row, no sorting).
    std::vector<std::string> headers_;
    SortState sort_state_;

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