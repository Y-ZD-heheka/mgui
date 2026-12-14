// TreeView: hierarchical node tree with expand/collapse, per-depth indent,
// selection / activation callbacks and keyboard navigation aligned with
// ListView (list_view.hpp): Up/Down/Home/End/PageUp/PageDown move the
// selection over the visible rows with scroll-into-view, Enter/Space
// activate, and Left/Right collapse/expand. Single click selects, a second
// click on the same row within 500 ms activates; clicking the expand arrow
// (the "+"/"-" zone left of the label) toggles the node instead.
//
// Node ids are stable handles: nodes removed at runtime are tombstoned (their
// ids keep resolving to dead nodes until clear()), so ids already handed out
// never silently alias a different node. Rendering walks only the cached
// visible-row list and clips to the widget bounds, so per-frame work stays
// O(visible rows) regardless of tree size.
#pragma once

#include "mgui/widgets/widget.hpp"

#include <cstddef>
#include <chrono>
#include <functional>
#include <string>
#include <vector>

namespace mgui::widgets {

class TreeView : public Widget {
public:
    std::string class_name() const override { return "TreeView"; }

    TreeView() { focusable = true; }

    // Returned by selected() / row_node() when nothing is selected, and by
    // the query API for dead or out-of-range ids.
    static constexpr size_t npos = static_cast<size_t>(-1);

    // ---- Data ----
    // Adds a root-level node; returns its id.
    size_t add_root(std::string label);
    // Adds a child of `parent` (returns npos when the parent is dead); the
    // parent becomes expandable and, when expanded, the child shows up in
    // the visible rows immediately.
    size_t add_child(size_t parent, std::string label);
    // Removes a node and its whole subtree (tombstoned, ids stay stable).
    // The selection is cleared (without notify) when it pointed into the
    // removed subtree; scroll is clamped to the new content height.
    void remove(size_t id);
    // Drops every node and resets selection/scroll.
    void clear();

    size_t node_count() const;                    // live nodes
    const std::string& label_of(size_t id) const; // "" for dead ids
    size_t parent_of(size_t id) const;            // npos for roots / dead
    size_t depth_of(size_t id) const;             // 0 for roots, npos dead
    size_t child_count(size_t id) const;          // live children
    std::vector<size_t> children_of(size_t id) const; // live child ids
    // True when the node can be expanded: it has live children, or the
    // lazy-tree flag was set via set_expandable().
    bool is_expandable(size_t id) const;
    // Lazy-tree flag: shows the arrow without requiring live children.
    void set_expandable(size_t id, bool v);

    // ---- Expand / collapse ----
    bool is_expanded(size_t id) const;
    void expand(size_t id);
    void collapse(size_t id);
    void toggle(size_t id);

    // ---- Visible rows ----
    // Visible rows are the DFS flattening of live nodes that skips collapsed
    // subtrees. Row r occupies [r*row_height, (r+1)*row_height) relative to
    // the scroll offset, like ListView rows.
    size_t row_count() const { return visible_.size(); }
    size_t row_node(size_t row) const {
        return row < visible_.size() ? visible_[row] : npos;
    }
    // Absolute rect of visible row r (valid even outside the visible window;
    // used for hit tests and by tests, same contract as ListView::row_bounds).
    RectF row_bounds(size_t row) const;

    // ---- Layout ----
    // Default matches ListView::kDefaultRowHeight (list_view.hpp).
    static constexpr float kDefaultRowHeight = 28.0f;
    static constexpr float kDefaultIndent = 16.0f;
    void set_row_height(float h) { row_height_ = h > 0.0f ? h : 1.0f; }
    // Horizontal indent per nesting level.
    void set_indent(float px) { indent_ = px > 0.0f ? px : 0.0f; }
    float indent() const { return indent_; }

    // ---- Selection ----
    // Selected node id, or npos when nothing is selected.
    size_t selected() const { return selected_; }
    // Dead / out-of-range ids clear the selection. notify=true fires on_select.
    void set_selected(size_t id, bool notify = false);

    // ---- Scrolling ----
    float scroll_offset() const { return scroll_; }
    // Scrolls so that visible row `row` is fully visible (no-op when out of
    // range), same contract as ListView::scroll_to.
    void scroll_to(size_t row);

    std::function<void(size_t)> on_select;
    std::function<void(size_t)> on_activate;

    void draw(render::RenderContext& rc, const Theme& theme) override;
    bool on_mouse(const MouseEvent& ev) override;
    bool on_key(const KeyEvent& ev) override;
    void on_update(float dt) override;

private:
    struct Node {
        std::string label;
        size_t parent = npos;
        std::vector<size_t> children;
        bool expandable = false; // lazy-tree flag (children may follow later)
        bool expanded = false;
        bool alive = true;
        size_t depth = 0;
    };

    static constexpr float kTextPad = 8.0f;    // left padding before indent
    static constexpr float kArrowZone = 18.0f; // expand-arrow hit/draw zone

    bool is_live(size_t id) const {
        return id < nodes_.size() && nodes_[id].alive;
    }
    // Expandable == lazy flag or at least one live child.
    bool has_live_children(size_t id) const;
    void rebuild_visible();       // refresh visible_ from the node table
    void mark_subtree_dead(size_t id);
    size_t row_of(size_t id) const; // visible row of a node, npos when hidden
    float max_scroll() const;
    void set_scroll(float v);
    size_t row_at(float y_abs) const;
    // Arrow zone rect of visible row r (empty when the node has no arrow).
    RectF arrow_bounds(size_t row) const;

    std::vector<Node> nodes_;
    // Cached DFS flattening of live nodes honoring expansion state; rebuilt
    // on every structural / expand change so draw() and navigation never
    // walk the full tree per frame.
    std::vector<size_t> visible_;
    size_t selected_ = npos;
    float row_height_ = kDefaultRowHeight;
    float indent_ = kDefaultIndent;
    float scroll_ = 0.0f;

    // Double-click tracking (same row within 500 ms activates), same as
    // ListView.
    size_t last_click_row_ = npos;
    std::chrono::steady_clock::time_point last_click_time_{};

    // Row hover state (no tween: the highlight is immediate).
    size_t hover_row_ = npos;
};

} // namespace mgui::widgets