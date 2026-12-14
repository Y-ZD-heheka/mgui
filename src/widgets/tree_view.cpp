#include "mgui/widgets/tree_view.hpp"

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

size_t TreeView::add_root(std::string label) {
    Node n;
    n.label = std::move(label);
    nodes_.push_back(std::move(n));
    const size_t id = nodes_.size() - 1;
    rebuild_visible();
    request_invalidate();
    return id;
}

size_t TreeView::add_child(size_t parent, std::string label) {
    if (!is_live(parent)) return npos;
    Node n;
    n.label = std::move(label);
    n.parent = parent;
    n.depth = nodes_[parent].depth + 1;
    nodes_.push_back(std::move(n));
    const size_t id = nodes_.size() - 1;
    nodes_[parent].children.push_back(id);
    nodes_[parent].expandable = true;
    rebuild_visible();
    request_invalidate();
    return id;
}

void TreeView::mark_subtree_dead(size_t id) {
    // Iterative DFS over live children; the whole subtree dies together so
    // ids of survivors never shift (tombstones keep every id stable).
    nodes_[id].alive = false;
    std::vector<size_t> stack;
    stack.push_back(id);
    while (!stack.empty()) {
        const size_t cur = stack.back();
        stack.pop_back();
        for (size_t c : nodes_[cur].children) {
            if (nodes_[c].alive) {
                nodes_[c].alive = false;
                stack.push_back(c);
            }
        }
    }
}

void TreeView::remove(size_t id) {
    if (!is_live(id)) return;
    mark_subtree_dead(id);
    // Selection pointing into the removed subtree dies silently.
    if (!is_live(selected_)) selected_ = npos;
    hover_row_ = npos;
    last_click_row_ = npos;
    rebuild_visible();
    scroll_ = std::clamp(scroll_, 0.0f, max_scroll());
    request_invalidate();
}

void TreeView::clear() {
    nodes_.clear();
    visible_.clear();
    selected_ = npos;
    hover_row_ = npos;
    last_click_row_ = npos;
    scroll_ = 0.0f;
    request_invalidate();
}

size_t TreeView::node_count() const {
    size_t n = 0;
    for (const Node& node : nodes_) n += node.alive ? 1u : 0u;
    return n;
}

const std::string& TreeView::label_of(size_t id) const {
    if (!is_live(id)) return empty_text();
    return nodes_[id].label;
}

size_t TreeView::parent_of(size_t id) const {
    if (!is_live(id)) return npos;
    const size_t p = nodes_[id].parent;
    return (p != npos && nodes_[p].alive) ? p : npos;
}

size_t TreeView::depth_of(size_t id) const {
    return is_live(id) ? nodes_[id].depth : npos;
}

bool TreeView::has_live_children(size_t id) const {
    if (!is_live(id)) return false;
    for (size_t c : nodes_[id].children) {
        if (nodes_[c].alive) return true;
    }
    return false;
}

size_t TreeView::child_count(size_t id) const {
    if (!is_live(id)) return 0;
    size_t n = 0;
    for (size_t c : nodes_[id].children) n += nodes_[c].alive ? 1u : 0u;
    return n;
}

std::vector<size_t> TreeView::children_of(size_t id) const {
    std::vector<size_t> out;
    if (!is_live(id)) return out;
    out.reserve(nodes_[id].children.size());
    for (size_t c : nodes_[id].children) {
        if (nodes_[c].alive) out.push_back(c);
    }
    return out;
}

bool TreeView::is_expandable(size_t id) const {
    return is_live(id) && (nodes_[id].expandable || has_live_children(id));
}

void TreeView::set_expandable(size_t id, bool v) {
    if (!is_live(id)) return;
    if (nodes_[id].expandable == v) return;
    nodes_[id].expandable = v;
    if (!v) nodes_[id].expanded = false;
    rebuild_visible();
    scroll_ = std::clamp(scroll_, 0.0f, max_scroll());
    request_invalidate();
}

// ---------------------------------------------------------------------------
// Expand / collapse
// ---------------------------------------------------------------------------

bool TreeView::is_expanded(size_t id) const {
    return is_live(id) && nodes_[id].expanded;
}

void TreeView::expand(size_t id) {
    if (!is_expandable(id) || nodes_[id].expanded) return;
    nodes_[id].expanded = true;
    rebuild_visible();
    scroll_ = std::clamp(scroll_, 0.0f, max_scroll());
    request_invalidate();
}

void TreeView::collapse(size_t id) {
    if (!is_live(id) || !nodes_[id].expanded) return;
    nodes_[id].expanded = false;
    rebuild_visible();
    scroll_ = std::clamp(scroll_, 0.0f, max_scroll());
    request_invalidate();
}

void TreeView::toggle(size_t id) {
    if (!is_expandable(id)) return;
    if (nodes_[id].expanded) {
        collapse(id);
    } else {
        expand(id);
    }
}

// ---------------------------------------------------------------------------
// Visible rows / scrolling
// ---------------------------------------------------------------------------

void TreeView::rebuild_visible() {
    visible_.clear();
    // DFS in sibling order; collapsed (or non-expandable) subtrees are cut.
    std::vector<size_t> stack;
    // Push roots in reverse so the first root is visited first.
    for (size_t i = nodes_.size(); i-- > 0;) {
        if (nodes_[i].alive && nodes_[i].parent == npos) stack.push_back(i);
    }
    while (!stack.empty()) {
        const size_t id = stack.back();
        stack.pop_back();
        visible_.push_back(id);
        const Node& n = nodes_[id];
        if (n.expanded) {
            // Children pushed in reverse to keep sibling order.
            for (size_t k = n.children.size(); k-- > 0;) {
                const size_t c = n.children[k];
                if (nodes_[c].alive) stack.push_back(c);
            }
        }
    }
}

size_t TreeView::row_of(size_t id) const {
    for (size_t r = 0; r < visible_.size(); ++r) {
        if (visible_[r] == id) return r;
    }
    return npos;
}

float TreeView::max_scroll() const {
    const float content = static_cast<float>(visible_.size()) * row_height_;
    return std::max(0.0f, content - bounds().h);
}

void TreeView::set_scroll(float v) {
    const float clamped = std::clamp(v, 0.0f, max_scroll());
    if (clamped == scroll_) return;
    scroll_ = clamped;
    request_invalidate();
}

void TreeView::scroll_to(size_t row) {
    if (row >= visible_.size() || bounds().h <= 0.0f) return;
    const float top = static_cast<float>(row) * row_height_;
    if (top < scroll_) {
        set_scroll(top);
    } else if (top + row_height_ > scroll_ + bounds().h) {
        set_scroll(top + row_height_ - bounds().h);
    }
}

size_t TreeView::row_at(float y_abs) const {
    const RectF r = absolute_bounds();
    const float rel = y_abs - (r.y - scroll_);
    if (rel < 0.0f) return npos;
    const size_t i = static_cast<size_t>(rel / row_height_);
    return i < visible_.size() ? i : npos;
}

RectF TreeView::row_bounds(size_t row) const {
    const RectF r = absolute_bounds();
    return RectF(r.x, r.y + static_cast<float>(row) * row_height_ - scroll_,
                 r.w, row_height_);
}

RectF TreeView::arrow_bounds(size_t row) const {
    if (row >= visible_.size()) return {};
    const size_t id = visible_[row];
    if (!is_expandable(id)) return {};
    const RectF r = absolute_bounds();
    const float ax = r.x + kTextPad + static_cast<float>(nodes_[id].depth) *
                                          indent_;
    return RectF(ax, r.y + static_cast<float>(row) * row_height_ - scroll_,
                 kArrowZone, row_height_);
}

// ---------------------------------------------------------------------------
// Selection
// ---------------------------------------------------------------------------

void TreeView::set_selected(size_t id, bool notify) {
    if (!is_live(id)) {
        if (selected_ == npos) return;
        selected_ = npos;
        request_invalidate();
        return;
    }
    if (id == selected_) return;
    selected_ = id;
    request_invalidate();
    if (notify && on_select) on_select(id);
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

void TreeView::draw(render::RenderContext& rc, const Theme& theme) {
    const RectF r = absolute_bounds();

    // Background + border (same pattern as ListView::draw).
    rc.solid_rect(r.x, r.y, r.w, r.h, theme.control_bg, theme.radius_small);
    Widget::draw_outline(rc, r, theme.panel_border, theme.border_width);

    if (!visible_.empty() && r.h > 0.0f && row_height_ > 0.0f) {
        // Rows are clipped to the widget bounds; only the rows intersecting
        // the scroll window are emitted, so frame cost stays independent of
        // tree size (same guard as ListViewTest.FrameCostIndependentOfTotalRows).
        rc.push_clip(r.x, r.y, r.w, r.h);
        const size_t n = visible_.size();
        const size_t first =
            std::min(n - 1, static_cast<size_t>(std::floor(scroll_ / row_height_)));
        const size_t last = std::min(
            n - 1, static_cast<size_t>(std::floor((scroll_ + r.h) / row_height_)) + 1);
        const render::Color fg = enabled ? theme.text : theme.text_dim;
        for (size_t row = first; row <= last; ++row) {
            const float y = r.y + static_cast<float>(row) * row_height_ - scroll_;
            if (y + row_height_ <= r.y || y >= r.y + r.h) continue;
            const size_t id = visible_[row];
            const Node& node = nodes_[id];
            const float ax = r.x + kTextPad + static_cast<float>(node.depth) * indent_;
            const float text_x = ax + kArrowZone;

            if (id == selected_) {
                rc.solid_rect(r.x + 2.0f, y, r.w - 4.0f, row_height_, theme.accent,
                              theme.radius_tiny);
            } else if (row == hover_row_) {
                rc.solid_rect(r.x + 2.0f, y, r.w - 4.0f, row_height_,
                              theme.control_hover, theme.radius_tiny);
            }

            // Expand arrow: "+"/"-" in the zone left of the label (ASCII-only
            // atlas; the glyphs are baked in FontAtlas' 32..126 range).
            if (is_expandable(id)) {
                const float baseline =
                    y + row_height_ * 0.5f + theme.font_size * 0.35f;
                rc.text(node.expanded ? "-" : "+", ax + 5.0f, baseline,
                        theme.text_dim);
            }

            // Label, clipped to the space right of the arrow zone.
            rc.push_clip(text_x, y, std::max(0.0f, r.right() - text_x), row_height_);
            const float baseline = y + row_height_ * 0.5f + theme.font_size * 0.35f;
            rc.text(node.label, text_x, baseline, fg);
            rc.pop_clip();
        }
        rc.pop_clip();
    }

    if (debug_bounds) {
        draw_outline(rc, r, {255, 80, 80, 200});
    }
    Widget::draw(rc, theme);
}

void TreeView::on_update(float dt) {
    (void)dt;
    // The mouse may leave without sending another Move (e.g. onto an
    // overlapping sibling): drop hover state when the root's hover target is
    // no longer this widget (same mechanism as ListView::on_update).
    Widget* top = this;
    while (top->parent) top = top->parent;
    if (auto* root = dynamic_cast<WidgetRoot*>(top)) {
        bool over = false;
        for (Widget* w = root->hovered_widget(); w; w = w->parent) {
            if (w == this) { over = true; break; }
        }
        if (!over) hover_row_ = npos;
    }
}

// ---------------------------------------------------------------------------
// Mouse
// ---------------------------------------------------------------------------

bool TreeView::on_mouse(const MouseEvent& ev) {
    if (!enabled) return false;
    const RectF r = absolute_bounds();

    switch (ev.type) {
        case MouseEventType::Down: {
            if (ev.button != MouseButton::Left || !r.contains(ev.pos)) return false;
            const size_t row = row_at(ev.pos.y);
            if (row == npos) return false;

            // Arrow zone click toggles expansion instead of selecting.
            const RectF arrow = arrow_bounds(row);
            if (arrow.w > 0.0f && arrow.contains(ev.pos)) {
                toggle(visible_[row]);
                return true;
            }

            const size_t id = visible_[row];

            // Double click: same row within 500 ms activates (ListView rule).
            const auto now = std::chrono::steady_clock::now();
            const bool dbl = row == last_click_row_ &&
                             std::chrono::duration_cast<std::chrono::milliseconds>(
                                 now - last_click_time_)
                                     .count() < 500;
            last_click_row_ = row;
            last_click_time_ = now;

            set_selected(id, true);
            if (dbl && on_activate) {
                on_activate(id);
                return true;
            }
            return true;
        }
        case MouseEventType::Move: {
            // Hover tracking only; not consumed (the widget stays
            // hover-transparent), same as ListView.
            hover_row_ = r.contains(ev.pos) ? row_at(ev.pos.y) : npos;
            return false;
        }
        case MouseEventType::Scroll: {
            if (!r.contains(ev.pos)) return false;
            if (max_scroll() <= 0.0f) return false;
            set_scroll(scroll_ - ev.scroll_delta * 40.0f);
            return true;
        }
        default:
            return false;
    }
}

// ---------------------------------------------------------------------------
// Keyboard (navigation model mirrors ListView::on_key over visible rows;
// Left/Right additionally collapse/expand)
// ---------------------------------------------------------------------------

bool TreeView::on_key(const KeyEvent& ev) {
    if (!enabled || !ev.down || visible_.empty()) return false;

    const size_t n = visible_.size();
    size_t row = row_of(selected_);
    const size_t per_page =
        std::max<size_t>(1, static_cast<size_t>(bounds().h / row_height_));

    switch (ev.key) {
        case Key::Down:
            set_selected(row == npos ? visible_[0]
                                     : visible_[std::min(n - 1, row + 1)]);
            row = row_of(selected_);
            if (row != npos) scroll_to(row);
            return true;
        case Key::Up:
            set_selected(row == npos ? visible_[n - 1]
                                     : visible_[row > 0 ? row - 1 : 0]);
            row = row_of(selected_);
            if (row != npos) scroll_to(row);
            return true;
        case Key::Home:
            set_selected(visible_[0]);
            scroll_to(0);
            return true;
        case Key::End:
            set_selected(visible_[n - 1]);
            scroll_to(n - 1);
            return true;
        case Key::PageDown:
            set_selected(row == npos ? visible_[std::min(n - 1, per_page)]
                                     : visible_[std::min(n - 1, row + per_page)]);
            row = row_of(selected_);
            if (row != npos) scroll_to(row);
            return true;
        case Key::PageUp:
            set_selected(row == npos ? visible_[0]
                                     : visible_[row > per_page ? row - per_page : 0]);
            row = row_of(selected_);
            if (row != npos) scroll_to(row);
            return true;
        case Key::Enter:
        case Key::Space:
            if (selected_ != npos && on_activate) on_activate(selected_);
            return true;
        case Key::Left: {
            if (row == npos) return false;
            const size_t id = visible_[row];
            Node& node = nodes_[id];
            // Expanded + expandable: collapse in place.
            if (node.expanded && is_expandable(id)) {
                collapse(id);
                return true;
            }
            // Otherwise climb to the parent when there is one.
            const size_t p = parent_of(id);
            if (p != npos) {
                set_selected(p, true);
                const size_t prow = row_of(p);
                if (prow != npos) scroll_to(prow);
            }
            return true;
        }
        case Key::Right: {
            if (row == npos) return false;
            const size_t id = visible_[row];
            if (is_expandable(id) && !nodes_[id].expanded) {
                expand(id);
                return true;
            }
            // Expanded with children: step into the first child (next
            // visible row). Leaves consume the key without moving.
            if (nodes_[id].expanded && has_live_children(id) && row + 1 < n) {
                set_selected(visible_[row + 1], true);
                scroll_to(row + 1);
            }
            return true;
        }
        default:
            return false;
    }
}

} // namespace mgui::widgets