// Container layouts: GridLayout, FlowLayout, FormLayout, AnchorLayout,
// SplitPane (interactive), DockPanel.
// All auto-relayout when their own bounds change or their child structure
// changes (add_child marks them dirty; both checked during draw), so
// applications only need to set the container's bounds on resize.
#pragma once

#include "mgui/widgets/widget.hpp"

#include <functional>
#include <memory>
#include <vector>

namespace mgui::widgets {

// ---------------------------------------------------------------------------
// GridLayout: children placed row-major into an equal-divided grid, with
// optional track weights (CSS fr / WPF star semantics) and explicit
// span placement (WPF Grid.Row/ColumnSpan model).
//
// Backward compatible: with no weights and no explicit placements the grid
// behaves exactly as before (equal cells, row-major).
// ---------------------------------------------------------------------------
class GridLayout : public Widget {
public:
    GridLayout(size_t rows, size_t cols) : rows_(rows), cols_(cols) {}

    void set_spacing(float x, float y) { spacing_x_ = x; spacing_y_ = y; }
    void set_padding(float v) { padding_ = v; }

    // Track weights: unset or 0 means 1 (equal division). Tracks with
    // w > 0 receive `avail * w / sum(weights)` after spacing/padding.
    void set_col_weight(size_t index, float w);
    void set_row_weight(size_t index, float w);
    // Optional per-track lower bound (CSS minmax's min); clamped after the
    // weighted distribution, shrinking the other tracks proportionally.
    void set_col_min(size_t index, float px);
    void set_row_min(size_t index, float px);

    // Explicit placement with row/column span (spans clamp to the grid).
    // Children without an explicit placement keep row-major auto placement
    // into the first unoccupied cells (span-aware).
    void place(Widget* w, size_t row, size_t col, size_t row_span = 1,
               size_t col_span = 1);

    void layout_children();
    void draw(render::RenderContext& rc, const Theme& theme) override;

    // Structural changes (add_child) invalidate the cached layout even when
    // the container's own bounds did not change.
    void on_child_added(Widget*) override { dirty_ = true; }

private:
    struct Placement {
        size_t row = 0, col = 0;
        size_t row_span = 1, col_span = 1;
        bool explicit_ = false;
    };

    void relayout_if_needed();
    size_t rows_, cols_;
    float spacing_x_ = 8.0f, spacing_y_ = 8.0f, padding_ = 8.0f;
    std::vector<float> col_weights_, row_weights_;
    std::vector<float> col_mins_, row_mins_;
    // placements_[i] for child i; default-constructed = auto placement.
    std::vector<Placement> placements_;
    float last_w_ = -1.0f, last_h_ = -1.0f;
    // Structural/registration changes must force a relayout even when the
    // container's own bounds did not change since the last pass (same
    // pattern as DockPanel::dirty_).
    bool dirty_ = true;
    // Child visibility mask cached by the last layout pass (one byte per
    // child, children() order). `visible` is a raw field with no change
    // hook, so relayout_if_needed compares the live mask against this one
    // and relayouts on any flip even when the bounds did not change.
    std::vector<uint8_t> last_vis_;
};

// ---------------------------------------------------------------------------
// FlowLayout: children flow left-to-right and wrap onto new rows.
// ---------------------------------------------------------------------------
class FlowLayout : public Widget {
public:
    void set_spacing(float v) { spacing_ = v; }
    void set_padding(float v) { padding_ = v; }
    void set_child_height(float v) { child_h_ = v; }
    // Explicit child widths; when unset, each child keeps its current bounds
    // width (set by the application before layout).
    void set_child_width(size_t i, float w) {
        if (i >= child_ws_.size()) child_ws_.resize(i + 1, 0.0f);
        child_ws_[i] = w;
    }

    void layout_children();
    void draw(render::RenderContext& rc, const Theme& theme) override;

    // Structural changes (add_child) invalidate the cached layout even when
    // the container's own bounds did not change.
    void on_child_added(Widget*) override { dirty_ = true; }

private:
    void relayout_if_needed();
    float spacing_ = 8.0f, padding_ = 8.0f, child_h_ = 32.0f;
    std::vector<float> child_ws_;
    float last_w_ = -1.0f, last_h_ = -1.0f;
    bool dirty_ = true;
    // Child visibility mask cached by the last layout pass (see GridLayout).
    std::vector<uint8_t> last_vis_;
};

// ---------------------------------------------------------------------------
// FormLayout: rows of (label, field) with an aligned label column.
// ---------------------------------------------------------------------------
class FormLayout : public Widget {
public:
    // Adds a row; the label widget is styled dim by the caller if desired.
    void add_row(std::unique_ptr<Widget> label, std::unique_ptr<Widget> field);
    size_t row_count() const { return rows_.size(); }

    // Fixed label column width; 0 means "measure" using `atlas` when set.
    void set_label_width(float w) { label_w_ = w; }
    void set_atlas(const render::FontAtlas* atlas) { atlas_ = atlas; }
    void set_padding(float v) { padding_ = v; }

    void layout_children();
    void draw(render::RenderContext& rc, const Theme& theme) override;

    // add_row (via add_owned) invalidates the cached layout even when the
    // container's own bounds did not change.
    void on_child_added(Widget*) override { dirty_ = true; }

private:
    void relayout_if_needed();
    struct Row {
        Widget* label;
        Widget* field;
    };
    std::vector<Row> rows_;
    float label_w_ = 0.0f;
    const render::FontAtlas* atlas_ = nullptr;
    float row_h_ = 32.0f;
    float spacing_ = 10.0f;
    float padding_ = 8.0f;
    float last_w_ = -1.0f, last_h_ = -1.0f;
    bool dirty_ = true;
    // Child visibility mask cached by the last layout pass (see GridLayout).
    std::vector<uint8_t> last_vis_;
};

// ---------------------------------------------------------------------------
// AnchorLayout: per-child alignment / stretch within the container.
// ---------------------------------------------------------------------------
enum class AlignH : uint8_t { Left, Center, Right };
enum class AlignV : uint8_t { Top, Center, Bottom };

struct AnchorSpec {
    AlignH align_x = AlignH::Left;
    AlignV align_y = AlignV::Top;
    bool stretch_x = false;
    bool stretch_y = false;
    float margin = 0.0f;
};

class AnchorLayout : public Widget {
public:
    void set_anchor(Widget* w, const AnchorSpec& spec);
    void layout_children();
    void draw(render::RenderContext& rc, const Theme& theme) override;

    // Structural changes (add_child) invalidate the cached layout even when
    // the container's own bounds did not change.
    void on_child_added(Widget*) override { dirty_ = true; }

private:
    void relayout_if_needed();
    std::vector<std::pair<Widget*, AnchorSpec>> anchors_;
    float last_w_ = -1.0f, last_h_ = -1.0f;
    bool dirty_ = true;
    // Child visibility mask cached by the last layout pass (see GridLayout).
    std::vector<uint8_t> last_vis_;
};

// ---------------------------------------------------------------------------
// SplitPane: user-draggable divider between child panes (QSplitter model).
//
// N children are laid out along one axis separated by N-1 fixed-thickness
// handles. Child extents come from set_sizes (or an even split when unset);
// surplus space on resize is distributed by per-child stretch factors, and
// each child has a minimum extent (0 when collapsible, which is the default,
// so a pane can be dragged all the way down). sizes()/set_sizes expose the
// current extents for application persistence (QSplitter saveState model).
// ---------------------------------------------------------------------------
class SplitPane : public Widget {
public:
    std::string class_name() const override { return "SplitPane"; }
    enum class Orientation : uint8_t { Horizontal, Vertical };

    explicit SplitPane(Orientation o = Orientation::Horizontal)
        : orientation_(o) {}

    // Handle thickness in px (default 6). Handles are hit-tested with a 2px
    // padding around the drawn bar (same as ScrollView thumbs).
    void set_handle_width(float px) {
        handle_w_ = px;
        dirty_ = true;
        relayout_if_needed();
    }

    // Per-child minimum extent along the split axis. When collapsible (the
    // default) the effective minimum is 0, allowing the pane to be dragged
    // shut; set_collapsible(i, false) restores the given minimum as a floor.
    void set_min_extent(size_t i, float px);
    void set_collapsible(size_t i, bool v);
    // Surplus space distribution weights (QSplitter::setStretchFactor).
    // 0 = the child never grows; unset = 1.
    void set_stretch(size_t i, float factor);

    // Desired child extents in px. Applied immediately (the sum is rescaled
    // to the available space right away, even when the bounds did not
    // change); values are clamped by min extents.
    void set_sizes(const std::vector<float>& px);
    // Current child extents after the latest layout (for persistence).
    const std::vector<float>& sizes() const { return sizes_; }

    // Fired after a drag moves handle `index` (0-based, between child
    // `index` and `index + 1`).
    void set_on_moved(std::function<void(size_t index)> cb) {
        on_moved_ = std::move(cb);
    }

    void layout_children();
    bool on_mouse(const MouseEvent& ev) override;
    void on_update(float dt) override;
    bool is_animating() const override { return !hover_t_.settled(); }
    CursorHint cursor_hint() const override;
    void draw(render::RenderContext& rc, const Theme& theme) override;

    // Structural changes (add_child) invalidate the cached layout even when
    // the pane's own bounds did not change.
    void on_child_added(Widget*) override { dirty_ = true; }

private:
    void relayout_if_needed();
    // Positions children + handles from the current sizes_ (no redistribution;
    // used mid-drag so only the two panes around the handle move).
    void place_children();
    // Local-space rect of handle `i` (between child i and child i+1).
    RectF handle_rect(size_t i) const;
    // Effective minimum extent of child i (0 when collapsible).
    float effective_min(size_t i) const;

    Orientation orientation_;
    float handle_w_ = 8.0f; // wider grab target; hover/grab band pads +2px each side
    std::vector<float> sizes_;        // desired child extents (px)
    std::vector<float> min_extents_;  // per-child floors
    std::vector<float> stretches_;    // surplus weights
    std::vector<bool> collapsible_;   // per-child, default true

    std::function<void(size_t)> on_moved_;

    // Drag state: handle index, grab position along the split axis, and the
    // left child's extent when the drag started.
    int dragging_handle_ = -1;
    float drag_grab_ = 0.0f;
    float drag_start_extent_ = 0.0f;

    bool handle_hovered_ = false;
    Tween hover_t_; // 0 = idle, 1 = hovered (bar eases toward highlight)

    float last_w_ = -1.0f, last_h_ = -1.0f;
    // Structural/state changes (add_child, set_sizes, set_handle_width) must
    // force a relayout even when the bounds did not change since the last
    // pass (same pattern as DockPanel::dirty_).
    bool dirty_ = true;
};

// ---------------------------------------------------------------------------
// DockPanel: application-shell layout (WPF DockPanel model).
//
// Children register a dock edge (Left/Right/Top/Bottom) with a fixed extent;
// unregistered children fill. By default the last child fills whatever
// space remains (WPF LastChildFill). Single pass, zero interaction: each
// docked child consumes one edge of the shrinking available rect.
// ---------------------------------------------------------------------------
class DockPanel : public Widget {
public:
    std::string class_name() const override { return "DockPanel"; }
    enum class Dock : uint8_t { Left, Right, Top, Bottom };

    // Registers the dock edge; calling again for the same child updates it.
    void set_dock(Widget* w, Dock d);
    // Default true: the last child fills the remaining rect regardless of
    // any registration.
    void set_last_child_fill(bool v) { last_child_fill_ = v; }
    // Fixed thickness of a docked strip. Unset (-1) means "the child's
    // current bounds extent along the dock axis" at layout time.
    void set_dock_extent(Widget* w, float px);
    // Optional gap consumed between docked strips (and before the fill
    // region) as the available rect shrinks.
    void set_spacing(float v) { spacing_ = v; }

    void layout_children();
    void draw(render::RenderContext& rc, const Theme& theme) override;

    // Structural changes (add_child) invalidate the cached layout even when
    // the panel's own bounds did not change.
    void on_child_added(Widget*) override { dirty_ = true; }

private:
    void relayout_if_needed();
    // Dock edges and fixed extents are stored independently so either can be
    // set in any order; a child with an extent but no dock edge stays fill.
    std::vector<std::pair<Widget*, Dock>> docks_;
    std::vector<std::pair<Widget*, float>> extents_;
    bool last_child_fill_ = true;
    float spacing_ = 0.0f;
    float last_w_ = -1.0f, last_h_ = -1.0f;
    // Dock registration and child-structure changes must force a relayout
    // even when the panel's own bounds did not change since the last pass
    // (relayout_if_needed otherwise only watches bounds and would keep a
    // stale layout).
    bool dirty_ = true;
    // Child visibility mask cached by the last layout pass (see GridLayout).
    std::vector<uint8_t> last_vis_;
};

} // namespace mgui::widgets