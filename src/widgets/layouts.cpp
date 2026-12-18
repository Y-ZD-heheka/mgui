#include "mgui/widgets/layouts.hpp"

#include "mgui/widgets/controls.hpp"

#include <algorithm>

namespace mgui::widgets {
namespace {

// Weighted distribution of `avail` across `count` tracks with per-track
// minimums (CSS minmax model): tracks whose proportional share falls below
// their min are pinned to it and removed from the pool, iteratively, until
// the remainder distributes cleanly. Weight 0 or unset counts as 1 (equal).
// Shared by GridLayout's track solving and SplitPane's shrink-to-fit.
std::vector<float> solve_weighted_tracks(size_t count,
                                         const std::vector<float>& weights,
                                         const std::vector<float>& mins,
                                         float avail) {
    std::vector<float> size(count, 0.0f);
    if (count == 0) return size;

    std::vector<bool> pinned(count, false);
    float remaining = std::max(0.0f, avail);
    float remaining_weight = 0.0f;
    // weights/mins may be shorter than count (unset tracks); 0/unset = 1.
    const auto weight_of = [&](size_t i) {
        const float w = i < weights.size() ? weights[i] : 0.0f;
        return w > 0.0f ? w : 1.0f;
    };
    for (size_t i = 0; i < count; ++i) remaining_weight += weight_of(i);

    // Each pass pins at least one track, so this runs at most `count` times.
    for (;;) {
        bool pinned_any = false;
        for (size_t i = 0; i < count; ++i) {
            if (pinned[i]) continue;
            const float w = weight_of(i);
            const float share = remaining_weight > 0.0f
                                    ? remaining * w / remaining_weight
                                    : 0.0f;
            const float mn = i < mins.size() ? mins[i] : 0.0f;
            if (share < mn) {
                pinned[i] = true;
                size[i] = mn;
                remaining = std::max(0.0f, remaining - mn);
                remaining_weight -= w;
                pinned_any = true;
            }
        }
        if (!pinned_any) break;
    }

    for (size_t i = 0; i < count; ++i) {
        if (pinned[i]) continue;
        size[i] = remaining_weight > 0.0f
                      ? remaining * weight_of(i) / remaining_weight
                      : 0.0f;
    }
    return size;
}

// Child-visibility mask cache (the five cached-layout containers):
// `visible` is a raw public field with no change hook, so a bare
// child.visible = false/true assignment cannot notify the container.
// Every layout pass snapshots the mask into the container's last_vis_
// (vis_mask_capture, called from layout_children) and relayout_if_needed
// compares the live tree against it (vis_mask_matches) — any flip then
// invalidates the cached layout exactly like a structural change, with no
// app-side call needed.
void vis_mask_capture(const Widget& w, std::vector<uint8_t>& out) {
    out.clear();
    out.reserve(w.children().size());
    for (const auto& child : w.children()) {
        out.push_back(child->visible ? 1 : 0);
    }
}

bool vis_mask_matches(const Widget& w, const std::vector<uint8_t>& cached) {
    const auto& kids = w.children();
    if (cached.size() != kids.size()) return false;
    for (size_t i = 0; i < kids.size(); ++i) {
        if (cached[i] != (kids[i]->visible ? 1 : 0)) return false;
    }
    return true;
}

// Structural-change log replay (see Widget::ChildOp in widget.hpp):
// applies the parent's pending add/insert/remove/raise/lower log to a
// per-child POSITIONAL cache so erasures/insertions shift the cache in
// lockstep with children(). `def` is the cache's "unset" value (0 for
// extents/widths, 1 for stretch weights, true for collapsible flags,
// default Placement{} for grid placements). Ops whose index falls past a
// short cache are skipped: a short cache means "all entries unset", and
// inserting the unset default keeps that semantics.
template <typename T>
void replay_child_ops(const std::vector<Widget::ChildOp>& ops,
                      std::vector<T>& cache, const T& def) {
    for (const Widget::ChildOp& op : ops) {
        switch (op.kind) {
            case Widget::ChildOp::Erased:
                if (op.index < cache.size()) {
                    cache.erase(cache.begin() +
                                static_cast<std::ptrdiff_t>(op.index));
                }
                break;
            case Widget::ChildOp::Inserted:
                if (cache.size() < op.index) cache.resize(op.index, def);
                cache.insert(
                    cache.begin() + static_cast<std::ptrdiff_t>(op.index),
                    def);
                break;
            case Widget::ChildOp::Moved:
                // Z-order change: the entry's VALUE travels with the child
                // (an erase+insert pair would plant an unset placeholder
                // and lose it). Ops past a short cache are no-ops, same
                // as the other kinds.
                if (op.index < cache.size()) {
                    const T value = cache[op.index];
                    cache.erase(cache.begin() +
                                static_cast<std::ptrdiff_t>(op.index));
                    const size_t to =
                        std::min(op.to, cache.size());
                    cache.insert(cache.begin() + static_cast<std::ptrdiff_t>(to),
                                 value);
                }
                break;
        }
    }
}

// SplitPane keeps four positional caches that must shift together.
template <typename BoolVec>
void replay_split_ops(const std::vector<Widget::ChildOp>& ops,
                      std::vector<float>& sizes, std::vector<float>& mins,
                      std::vector<float>& stretches, BoolVec& collapsible) {
    replay_child_ops(ops, sizes, 0.0f);
    replay_child_ops(ops, mins, 0.0f);
    replay_child_ops(ops, stretches, 1.0f);
    replay_child_ops(ops, collapsible, true);
}

// True when `c` is still a direct child of `w`. Pointer comparison only --
// safe for cache entries whose widget was already destroyed (a dangling
// pointer never matches a live child).
bool is_direct_child(const Widget& w, Widget* c) {
    for (const auto& kid : w.children()) {
        if (kid.get() == c) return true;
    }
    return false;
}

} // namespace

// ---------------------------------------------------------------------------
// GridLayout
// ---------------------------------------------------------------------------

void GridLayout::set_col_weight(size_t index, float w) {
    if (index >= cols_) return;
    if (col_weights_.size() < cols_) col_weights_.resize(cols_, 0.0f);
    col_weights_[index] = w;
    relayout_if_needed();
}

void GridLayout::set_row_weight(size_t index, float w) {
    if (index >= rows_) return;
    if (row_weights_.size() < rows_) row_weights_.resize(rows_, 0.0f);
    row_weights_[index] = w;
    relayout_if_needed();
}

void GridLayout::set_col_min(size_t index, float px) {
    if (index >= cols_) return;
    if (col_mins_.size() < cols_) col_mins_.resize(cols_, 0.0f);
    col_mins_[index] = px;
    relayout_if_needed();
}

void GridLayout::set_row_min(size_t index, float px) {
    if (index >= rows_) return;
    if (row_mins_.size() < rows_) row_mins_.resize(rows_, 0.0f);
    row_mins_[index] = px;
    relayout_if_needed();
}

void GridLayout::place(Widget* w, size_t row, size_t col, size_t row_span,
                      size_t col_span) {
    if (!w) return;
    size_t index = 0;
    bool found = false;
    for (; index < children().size(); ++index) {
        if (children()[index].get() == w) { found = true; break; }
    }
    if (!found) return; // only current children can be placed
    // Align placements_ with children() before writing: pending structural
    // ops (remove_child/insert_child since the last layout) would otherwise
    // shift the entry written below out of place.
    replay_child_ops(child_ops_, placements_, Placement{});
    child_ops_.clear();
    if (row >= rows_) row = rows_ - 1;
    if (col >= cols_) col = cols_ - 1;
    row_span = std::clamp(row_span, static_cast<size_t>(1), rows_ - row);
    col_span = std::clamp(col_span, static_cast<size_t>(1), cols_ - col);

    if (placements_.size() <= index) placements_.resize(children().size());
    placements_[index] = {row, col, row_span, col_span, true};
    relayout_if_needed();
}

void GridLayout::layout_children() {
    // Shift explicit placements in lockstep with children() (remove_child /
    // insert_child / raise / lower are logged as ChildOps on the parent).
    replay_child_ops(child_ops_, placements_, Placement{});
    child_ops_.clear();
    // Snapshot the mask this pass consumes (see vis_mask_* helpers above).
    vis_mask_capture(*this, last_vis_);
    // Hidden children are excluded from layout entirely (draw and hit test
    // skip them too): visible children pack as if the hidden ones were not
    // there, so no hole is left behind. `order` maps layout slot -> child
    // index; placements_ stays keyed by the original child index.
    std::vector<size_t> order;
    order.reserve(children().size());
    for (size_t i = 0; i < children().size(); ++i) {
        if (children()[i]->visible) order.push_back(i);
    }
    const size_t n = order.size();
    if (n == 0 || rows_ == 0 || cols_ == 0) return;

    const float avail_w = std::max(0.0f, bounds().w - 2 * padding_);
    const float avail_h = std::max(0.0f, bounds().h - 2 * padding_);
    const std::vector<float> col_w = solve_weighted_tracks(
        cols_, col_weights_, col_mins_,
        std::max(0.0f, avail_w - spacing_x_ * static_cast<float>(cols_ - 1)));
    const std::vector<float> row_h = solve_weighted_tracks(
        rows_, row_weights_, row_mins_,
        std::max(0.0f, avail_h - spacing_y_ * static_cast<float>(rows_ - 1)));

    // Resolve placements: explicit ones first (marking their cells), then
    // row-major auto placement into the first unoccupied cells. Children
    // past a full grid fall back to the legacy overflow position (i/cols).
    std::vector<Placement> resolved(n);
    std::vector<uint8_t> occupied(rows_ * cols_, 0);
    const auto cell = [&](size_t r, size_t c) { return r * cols_ + c; };

    for (size_t k = 0; k < n; ++k) {
        const size_t i = order[k];
        const Placement& p = i < placements_.size() ? placements_[i]
                                                    : Placement{};
        if (!p.explicit_) continue;
        for (size_t r = p.row; r < p.row + p.row_span && r < rows_; ++r) {
            for (size_t c = p.col; c < p.col + p.col_span && c < cols_; ++c) {
                occupied[cell(r, c)] = 1;
            }
        }
        resolved[k] = p;
    }
    for (size_t k = 0; k < n; ++k) {
        if (resolved[k].explicit_) continue;
        bool placed = false;
        for (size_t r = 0; r < rows_ && !placed; ++r) {
            for (size_t c = 0; c < cols_ && !placed; ++c) {
                if (occupied[cell(r, c)]) continue;
                occupied[cell(r, c)] = 1;
                resolved[k] = {r, c, 1, 1, false};
                placed = true;
            }
        }
        if (!placed) {
            // Grid full: keep the pre-span overflow behavior.
            resolved[k] = {order[k] / cols_, order[k] % cols_, 1, 1, false};
        }
    }

    // Track offsets (padding + preceding tracks and spacing).
    std::vector<float> col_off(cols_ + 1, 0.0f);
    for (size_t c = 0; c < cols_; ++c) {
        col_off[c + 1] = col_off[c] + col_w[c] + spacing_x_;
    }
    std::vector<float> row_off(rows_ + 1, 0.0f);
    for (size_t r = 0; r < rows_; ++r) {
        row_off[r + 1] = row_off[r] + row_h[r] + spacing_y_;
    }

    // Legacy uniform cell size, used only for children that overflow a full
    // grid (pre-span behavior: they were placed at i/cols, i%cols anyway).
    const float legacy_cell_w =
        (avail_w - spacing_x_ * static_cast<float>(cols_ - 1)) /
        static_cast<float>(cols_);
    const float legacy_cell_h =
        (avail_h - spacing_y_ * static_cast<float>(rows_ - 1)) /
        static_cast<float>(rows_);

    for (size_t k = 0; k < n; ++k) {
        const Placement& p = resolved[k];
        Widget* child = children()[order[k]].get();
        if (p.row < rows_ && p.col < cols_) {
            const float x = padding_ + col_off[p.col];
            const float y = padding_ + row_off[p.row];
            // Span width = sum of spanned tracks + inner spacing.
            const float w = col_off[p.col + p.col_span] - col_off[p.col] -
                            spacing_x_;
            const float h = row_off[p.row + p.row_span] - row_off[p.row] -
                            spacing_y_;
            child->set_bounds(x, y, std::max(0.0f, w), std::max(0.0f, h));
        } else {
            child->set_bounds(
                padding_ + static_cast<float>(p.col) *
                               (legacy_cell_w + spacing_x_),
                padding_ + static_cast<float>(p.row) *
                               (legacy_cell_h + spacing_y_),
                legacy_cell_w, legacy_cell_h);
        }
    }
    last_w_ = bounds().w;
    last_h_ = bounds().h;
}

void GridLayout::relayout_if_needed() {
    // Pending structural ops (remove/insert/z-order -- no on_child_removed
    // override exists for them) invalidate the cached layout just like
    // on_child_added's dirty flag.
    if (!child_ops_.empty()) dirty_ = true;
    // A child visibility flip (raw field, no change hook) invalidates the
    // cached layout exactly like a structural change.
    if (!vis_mask_matches(*this, last_vis_)) dirty_ = true;
    if (dirty_ || bounds().w != last_w_ || bounds().h != last_h_) {
        dirty_ = false;
        layout_children();
    }
}

void GridLayout::draw(render::RenderContext& rc, const Theme& theme) {
    relayout_if_needed();
    // Clip to the container's own bounds (same contract as Panel,
    // SplitPane and ScrollView): children past a full grid fall back to
    // legacy overflow positions outside the bounds and must not paint
    // over sibling UI.
    const RectF r = absolute_bounds();
    rc.push_clip(r.x, r.y, r.w, r.h);
    Widget::draw(rc, theme);
    rc.pop_clip();
}

// ---------------------------------------------------------------------------
// FlowLayout
// ---------------------------------------------------------------------------

void FlowLayout::layout_children() {
    // Shift explicit child widths in lockstep with children() (child_ws_
    // is keyed by child index; see Widget::ChildOp).
    replay_child_ops(child_ops_, child_ws_, 0.0f);
    child_ops_.clear();
    // Snapshot the mask this pass consumes (see vis_mask_* helpers above).
    vis_mask_capture(*this, last_vis_);
    const size_t n = children().size();
    float x = padding_;
    float y = padding_;
    float row_h = 0.0f;
    const float avail_w = std::max(1.0f, bounds().w - 2 * padding_);

    for (size_t i = 0; i < n; ++i) {
        Widget* child = children()[i].get();
        // Hidden children consume no space and are not repositioned (draw
        // and hit test skip them too), so later children close the gap.
        // child_ws_ stays keyed by the original child index.
        if (!child->visible) continue;

        float w = i < child_ws_.size() ? child_ws_[i] : 0.0f;
        if (w <= 0.0f) w = child->bounds().w; // app-provided preferred width
        if (w <= 0.0f) w = 80.0f;             // fallback

        if (x > padding_ && x + w > avail_w + padding_) {
            // Wrap to a new row.
            x = padding_;
            y += row_h + spacing_;
            row_h = 0.0f;
        }
        child->set_bounds(x, y, w, child_h_);
        x += w + spacing_;
        row_h = std::max(row_h, child_h_);
    }
    last_w_ = bounds().w;
    last_h_ = bounds().h;
}

void FlowLayout::relayout_if_needed() {
    // Pending structural ops invalidate the cached layout (see GridLayout).
    if (!child_ops_.empty()) dirty_ = true;
    // A child visibility flip (raw field, no change hook) invalidates the
    // cached layout exactly like a structural change.
    if (!vis_mask_matches(*this, last_vis_)) dirty_ = true;
    if (dirty_ || bounds().w != last_w_ || bounds().h != last_h_) {
        dirty_ = false;
        layout_children();
    }
}

void FlowLayout::draw(render::RenderContext& rc, const Theme& theme) {
    relayout_if_needed();
    // Clip to the container's own bounds (same contract as Panel,
    // SplitPane and ScrollView): a child wider than the container
    // overflow horizontally and must not paint over sibling UI.
    const RectF r = absolute_bounds();
    rc.push_clip(r.x, r.y, r.w, r.h);
    Widget::draw(rc, theme);
    rc.pop_clip();
}

// ---------------------------------------------------------------------------
// FormLayout
// ---------------------------------------------------------------------------

void FormLayout::add_row(std::unique_ptr<Widget> label,
                         std::unique_ptr<Widget> field) {
    Widget* l = label.get();
    Widget* f = field.get();
    add_owned(std::move(label));
    add_owned(std::move(field));
    rows_.push_back({l, f});
    request_invalidate();
}

void FormLayout::layout_children() {
    // Drop rows whose label/field left the tree (remove_child): rows_ holds
    // raw pointers that the measurement/layout loops below dereference, so
    // a removed widget must not stay referenced. Pruning compares pointers
    // only -- safe even when the widget was already destroyed.
    rows_.erase(std::remove_if(rows_.begin(), rows_.end(),
                               [this](const Row& r) {
        return !is_direct_child(*this, r.label) ||
               !is_direct_child(*this, r.field);
    }),
                rows_.end());
    // Snapshot the mask this pass consumes (see vis_mask_* helpers above).
    vis_mask_capture(*this, last_vis_);
    float label_w = label_w_;
    if (label_w <= 0.0f && atlas_ && atlas_->valid()) {
        // Measure the widest label text through the baked atlas.
        for (const Row& r : rows_) {
            if (auto* lbl = dynamic_cast<Label*>(r.label)) {
                label_w = std::max(label_w, lbl->text_width_for(*atlas_));
            }
        }
        if (label_w > 0.0f) label_w += 8.0f;
    }
    if (label_w <= 0.0f) label_w = 120.0f;

    const float field_x = padding_ + label_w + spacing_;
    const float field_w = std::max(1.0f, bounds().w - field_x - padding_);

    float y = padding_;
    for (Row& r : rows_) {
        // A row is laid out only while both parts are visible; a hidden row
        // leaves no vertical gap (draw and hit test skip invisible children).
        if (!r.label->visible || !r.field->visible) continue;
        r.label->set_bounds(padding_, y, label_w, row_h_);
        r.field->set_bounds(field_x, y, field_w, row_h_);
        y += row_h_ + spacing_;
    }
    last_w_ = bounds().w;
    last_h_ = bounds().h;
}

void FormLayout::relayout_if_needed() {
    // Pending structural ops invalidate the cached layout (see GridLayout).
    if (!child_ops_.empty()) dirty_ = true;
    // A child visibility flip (raw field, no change hook) invalidates the
    // cached layout exactly like a structural change.
    if (!vis_mask_matches(*this, last_vis_)) dirty_ = true;
    if (dirty_ || bounds().w != last_w_ || bounds().h != last_h_) {
        dirty_ = false;
        layout_children();
    }
}

void FormLayout::draw(render::RenderContext& rc, const Theme& theme) {
    relayout_if_needed();
    // Clip to the container's own bounds (same contract as Panel,
    // SplitPane and ScrollView): rows past the bottom of a short
    // container must not paint over sibling UI.
    const RectF r = absolute_bounds();
    rc.push_clip(r.x, r.y, r.w, r.h);
    Widget::draw(rc, theme);
    rc.pop_clip();
}

// ---------------------------------------------------------------------------
// AnchorLayout
// ---------------------------------------------------------------------------

void AnchorLayout::set_anchor(Widget* w, const AnchorSpec& spec) {
    for (auto& [existing, s] : anchors_) {
        if (existing == w) {
            s = spec;
            relayout_if_needed();
            return;
        }
    }
    anchors_.emplace_back(w, spec);
    relayout_if_needed();
}

void AnchorLayout::layout_children() {
    // Drop anchors of children that left the tree (remove_child): the loop
    // below dereferences each anchored widget, so dead entries must go
    // first. Pointer comparison only -- no dereference of a destroyed widget.
    anchors_.erase(std::remove_if(anchors_.begin(), anchors_.end(),
                                  [this](const std::pair<Widget*, AnchorSpec>& e) {
        return !is_direct_child(*this, e.first);
    }),
                   anchors_.end());
    // Snapshot the mask this pass consumes (see vis_mask_* helpers above).
    vis_mask_capture(*this, last_vis_);
    const RectF& b = bounds();
    for (auto& [w, spec] : anchors_) {
        // Hidden children are skipped (draw and hit test skip them too).
        if (!w->visible) continue;
        float cw = w->bounds().w;
        float ch = w->bounds().h;
        if (spec.stretch_x) cw = std::max(0.0f, b.w - 2 * spec.margin);
        if (spec.stretch_y) ch = std::max(0.0f, b.h - 2 * spec.margin);

        float x = spec.margin;
        switch (spec.align_x) {
            case AlignH::Center: x = (b.w - cw) * 0.5f; break;
            case AlignH::Right: x = b.w - cw - spec.margin; break;
            default: break;
        }
        float y = spec.margin;
        switch (spec.align_y) {
            case AlignV::Center: y = (b.h - ch) * 0.5f; break;
            case AlignV::Bottom: y = b.h - ch - spec.margin; break;
            default: break;
        }
        w->set_bounds(x, y, cw, ch);
    }
    last_w_ = b.w;
    last_h_ = b.h;
}

void AnchorLayout::relayout_if_needed() {
    // Pending structural ops invalidate the cached layout (see GridLayout).
    if (!child_ops_.empty()) dirty_ = true;
    // A child visibility flip (raw field, no change hook) invalidates the
    // cached layout exactly like a structural change.
    if (!vis_mask_matches(*this, last_vis_)) dirty_ = true;
    if (dirty_ || bounds().w != last_w_ || bounds().h != last_h_) {
        dirty_ = false;
        layout_children();
    }
}

void AnchorLayout::draw(render::RenderContext& rc, const Theme& theme) {
    relayout_if_needed();
    // Clip to the container's own bounds (same contract as Panel,
    // SplitPane and ScrollView): a fixed-size child larger than the
    // container overflows and must not paint over sibling UI.
    const RectF r = absolute_bounds();
    rc.push_clip(r.x, r.y, r.w, r.h);
    Widget::draw(rc, theme);
    rc.pop_clip();
}

// ---------------------------------------------------------------------------
// SplitPane
// ---------------------------------------------------------------------------

void SplitPane::set_min_extent(size_t i, float px) {
    // Align the positional caches with children() first: pending structural
    // ops would otherwise make index `i` address the wrong pane's entry.
    replay_split_ops(child_ops_, sizes_, min_extents_, stretches_,
                     collapsible_);
    child_ops_.clear();
    if (i >= min_extents_.size()) min_extents_.resize(i + 1, 0.0f);
    min_extents_[i] = px;
    // Same eager-relayout contract as set_collapsible: the floor must take
    // effect on the next query even when the bounds did not change.
    dirty_ = true;
    relayout_if_needed();
}

void SplitPane::set_collapsible(size_t i, bool v) {
    replay_split_ops(child_ops_, sizes_, min_extents_, stretches_,
                     collapsible_);
    child_ops_.clear();
    if (i >= collapsible_.size()) collapsible_.resize(i + 1, true);
    collapsible_[i] = v;
    relayout_if_needed();
}

void SplitPane::set_stretch(size_t i, float factor) {
    replay_split_ops(child_ops_, sizes_, min_extents_, stretches_,
                     collapsible_);
    child_ops_.clear();
    if (i >= stretches_.size()) stretches_.resize(i + 1, 1.0f);
    stretches_[i] = factor;
    dirty_ = true;
    relayout_if_needed();
}

void SplitPane::set_sizes(const std::vector<float>& px) {
    // Replay first so the per-child caches the app is not replacing here
    // (min_extents_/stretches_/collapsible_) stay aligned with children().
    replay_split_ops(child_ops_, sizes_, min_extents_, stretches_,
                     collapsible_);
    child_ops_.clear();
    sizes_ = px;
    // Apply immediately: without the dirty flag relayout_if_needed would be
    // a no-op while the bounds are unchanged, leaving sizes() and the
    // rendered child bounds inconsistent.
    dirty_ = true;
    relayout_if_needed();
}

float SplitPane::effective_min(size_t i) const {
    const bool collapsible =
        i >= collapsible_.size() ? true : collapsible_[i];
    if (collapsible) return 0.0f;
    return i < min_extents_.size() ? min_extents_[i] : 0.0f;
}

RectF SplitPane::handle_rect(size_t i) const {
    // Local-space rect of the handle between child i and child i + 1.
    const RectF b = bounds();
    float pos = 0.0f;
    for (size_t k = 0; k < i && k < sizes_.size(); ++k) {
        pos += sizes_[k] + handle_w_;
    }
    if (i < sizes_.size()) pos += sizes_[i];
    // The loop above already consumed one handle width per preceding child;
    // adding i * handle_w_ here double-counted and pushed handle bars past
    // their gap (overlapping the next pane).
    if (orientation_ == Orientation::Horizontal) {
        return RectF(pos, 0.0f, handle_w_, b.h);
    }
    return RectF(0.0f, pos, b.w, handle_w_);
}

void SplitPane::layout_children() {
    // Shift the four positional caches in lockstep with children(): a
    // remove_child in the middle must drop THAT pane's entries, not
    // truncate the tail (which would misalign every remaining pane).
    replay_split_ops(child_ops_, sizes_, min_extents_, stretches_,
                     collapsible_);
    child_ops_.clear();
    // A drag whose handle disappeared with a removed pane must not keep
    // driving sizes_ from a stale index.
    if (dragging_handle_ >= 0 &&
        static_cast<size_t>(dragging_handle_ + 1) >= children().size()) {
        dragging_handle_ = -1;
    }
    const size_t n = children().size();
    if (n == 0) return;

    const float total =
        orientation_ == Orientation::Horizontal ? bounds().w : bounds().h;
    const float avail = std::max(0.0f, total - handle_w_ * (n - 1));

    if (sizes_.size() != n) sizes_.resize(n, 0.0f);

    // Base extents: app-provided sizes, else an even split. App-provided
    // values are clamped non-negative first: sizes() must never expose a
    // negative extent.
    bool has_sizes = false;
    for (float s : sizes_) {
        if (s > 0.0f) { has_sizes = true; break; }
    }
    if (!has_sizes) {
        for (size_t i = 0; i < n; ++i) sizes_[i] = avail / static_cast<float>(n);
    }
    for (float& s : sizes_) s = std::max(0.0f, s);

    // Effective minimums are a floor on EVERY path (even split, surplus,
    // shrink): a pane with a floor never comes out below it unless the
    // floors collectively overflow the available space (handled below).
    for (size_t i = 0; i < n; ++i) {
        sizes_[i] = std::max(sizes_[i], effective_min(i));
    }

    float sum = 0.0f;
    for (float s : sizes_) sum += s;

    if (sum > avail) {
        // Too big: shrink proportionally to the requested sizes, respecting
        // effective minimums (pinned tracks keep their floor).
        std::vector<float> mins(n, 0.0f);
        for (size_t i = 0; i < n; ++i) mins[i] = effective_min(i);
        sizes_ = solve_weighted_tracks(n, sizes_, mins, avail);
        sum = 0.0f;
        for (float s : sizes_) sum += s;
        if (sum > avail) {
            // The minimums themselves exceed the available space (solve pins
            // every track to its floor). Fall back to a proportional squeeze
            // so sizes stay non-negative and the sum never overflows the
            // pane — otherwise handle_rect would place handles outside the
            // bounds and no grab point would exist.
            const float scale = avail / sum;
            for (float& s : sizes_) s *= scale;
            sum = avail;
        }
    }

    if (sum < avail) {
        // Surplus space goes to stretch-weighted children (QSplitter
        // stretch factors); weight 0 never grows. All-zero weights split it
        // evenly so the container is always filled.
        float weight_sum = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            const float w = i < stretches_.size() ? stretches_[i] : 1.0f;
            if (w > 0.0f) weight_sum += w;
        }
        const float surplus = avail - sum;
        for (size_t i = 0; i < n; ++i) {
            const float w = i < stretches_.size() ? stretches_[i] : 1.0f;
            if (w > 0.0f && weight_sum > 0.0f) {
                sizes_[i] += surplus * w / weight_sum;
            } else if (weight_sum <= 0.0f) {
                sizes_[i] += surplus / static_cast<float>(n);
            }
        }
    }

    place_children();
}

void SplitPane::place_children() {
    const size_t n = children().size();
    float pos = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        // Hidden panes are not repositioned (draw and hit test skip them
        // too), but they keep their slot in the size map: handles, drag
        // clamping and sizes() persistence all count every child.
        if (children()[i]->visible) {
            if (orientation_ == Orientation::Horizontal) {
                children()[i]->set_bounds(pos, 0.0f, sizes_[i], bounds().h);
            } else {
                children()[i]->set_bounds(0.0f, pos, bounds().w, sizes_[i]);
            }
        }
        pos += sizes_[i] + handle_w_;
    }
    last_w_ = bounds().w;
    last_h_ = bounds().h;
}

void SplitPane::relayout_if_needed() {
    // Pending structural ops (remove/insert/z-order) invalidate the cached
    // layout exactly like on_child_added's dirty flag. SplitPane has no
    // visibility-mask cache, so this check is the only structural trigger.
    if (!child_ops_.empty()) dirty_ = true;
    if (dirty_ || bounds().w != last_w_ || bounds().h != last_h_) {
        dirty_ = false;
        layout_children();
    }
}

CursorHint SplitPane::cursor_hint() const {
    if (dragging_handle_ >= 0 || handle_hovered_) {
        return orientation_ == Orientation::Horizontal ? CursorHint::ResizeEW
                                                       : CursorHint::ResizeNS;
    }
    return CursorHint::Arrow;
}

bool SplitPane::on_mouse(const MouseEvent& ev) {
    if (!enabled) return false;
    const size_t n = children().size();
    if (n == 0) return false;
    // Safety net: handle geometry needs laid-out sizes even if the app never
    // called layout_children() yet.
    if (sizes_.size() != n) layout_children();
    const RectF r = absolute_bounds();
    const bool horizontal = orientation_ == Orientation::Horizontal;

    switch (ev.type) {
        case MouseEventType::Down: {
            if (ev.button != MouseButton::Left || !r.contains(ev.pos)) {
                return false;
            }
            // Handle grabs, hit areas padded 2px around the bar (same as
            // ScrollView thumbs).
            for (size_t i = 0; i + 1 < n; ++i) {
                const RectF h = handle_rect(i);
                const RectF padded(r.x + h.x - 2.0f, r.y + h.y - 2.0f,
                                   h.w + 4.0f, h.h + 4.0f);
                if (padded.contains(ev.pos)) {
                    dragging_handle_ = static_cast<int>(i);
                    drag_grab_ = horizontal ? ev.pos.x : ev.pos.y;
                    drag_start_extent_ = i < sizes_.size() ? sizes_[i] : 0.0f;
                    request_invalidate();
                    return true;
                }
            }
            return false;
        }
        case MouseEventType::Move: {
            if (dragging_handle_ < 0) {
                // Handle hover tracking (not consumed; the pane stays
                // hover-transparent for its children elsewhere). Padded the
                // same 2px as the Down grab band so the resize cursor shows
                // everywhere the handle is actually grabbable.
                bool over = false;
                for (size_t i = 0; i + 1 < n; ++i) {
                    const RectF h = handle_rect(i);
                    if (RectF(r.x + h.x - 2.0f, r.y + h.y - 2.0f, h.w + 4.0f,
                              h.h + 4.0f)
                            .contains(ev.pos)) {
                        over = true;
                        break;
                    }
                }
                handle_hovered_ = over;
                return false;
            }
            const size_t i = static_cast<size_t>(dragging_handle_);
            // The grabbed pane(s) may have been removed mid-drag: bail out
            // instead of indexing sizes_ out of bounds below.
            if (i >= n || i + 1 >= sizes_.size()) {
                dragging_handle_ = -1;
                return true;
            }
            const float cur = horizontal ? ev.pos.x : ev.pos.y;
            float extent = drag_start_extent_ + (cur - drag_grab_);

            // Clamp: the left pane keeps its floor, the right pane keeps
            // its floor; the other children hold their current extents.
            const float total = horizontal ? bounds().w : bounds().h;
            float others = 0.0f;
            for (size_t k = 0; k < n; ++k) {
                if (k != i && k != i + 1 && k < sizes_.size()) {
                    others += sizes_[k];
                }
            }
            const float pair_total = std::max(
                0.0f, total - others - handle_w_ * static_cast<float>(n - 1));
            // Both sides of the pair keep their minimum while that is
            // feasible; when the minimums do not fit (or would push a side
            // negative) neither extent ever goes below 0. Previously lo was
            // unclamped, so lo > pair_total - min(i+1) drove sizes_[i+1]
            // negative and the sibling became permanently unhittable.
            float lo = std::clamp(effective_min(i), 0.0f, pair_total);
            float hi = pair_total -
                       std::clamp(effective_min(i + 1), 0.0f, pair_total);
            if (hi < lo) hi = lo;
            extent = std::clamp(extent, lo, hi);

            if (extent != sizes_[i]) {
                // QSplitter behavior: the two panes around the dragged
                // handle swap space one-for-one; the other panes hold.
                const float delta = extent - sizes_[i];
                sizes_[i] = extent;
                sizes_[i + 1] -= delta;
                place_children();
                if (on_moved_) on_moved_(i);
                request_invalidate();
            }
            return true;
        }
        case MouseEventType::Up: {
            if (dragging_handle_ >= 0) {
                dragging_handle_ = -1;
                return true;
            }
            return false;
        }
        default:
            return false;
    }
}

void SplitPane::on_update(float dt) {
    // Drop the handle hover when the root's hover target moved away without
    // sending us another Move (same pattern as ScrollView thumbs).
    Widget* top = this;
    while (top->parent) top = top->parent;
    if (auto* root = dynamic_cast<WidgetRoot*>(top)) {
        bool over = false;
        for (Widget* w = root->hovered_widget(); w; w = w->parent) {
            if (w == this) { over = true; break; }
        }
        if (!over) handle_hovered_ = false;
    }
    hover_t_.speed = 14.0f * root_motion_scale();
    hover_t_.target = (handle_hovered_ || dragging_handle_ >= 0) ? 1.0f : 0.0f;
    hover_t_.update(dt);
}

void SplitPane::draw(render::RenderContext& rc, const Theme& theme) {
    relayout_if_needed();
    const RectF r = absolute_bounds();
    rc.push_clip(r.x, r.y, r.w, r.h);
    draw_children(rc, theme);
    rc.pop_clip();

    // Handle bars: control_bg base, eased toward control_hover on hover,
    // snapped to accent while dragging; plus a subtle center grip line.
    const size_t n = children().size();
    render::Color bar = theme.control_bg;
    if (dragging_handle_ >= 0) {
        bar = theme.accent;
    } else if (hover_t_.value > 0.0f) {
        bar = lerp_color(theme.control_bg, theme.control_hover,
                         hover_t_.value);
    }
    for (size_t i = 0; i + 1 < n; ++i) {
        const RectF h = handle_rect(i);
        const float x = r.x + h.x;
        const float y = r.y + h.y;
        rc.solid_rect(x, y, h.w, h.h, bar, theme.radius_tiny);
        // Center grip line (2px across the split axis).
        if (orientation_ == Orientation::Horizontal) {
            rc.solid_rect(x + h.w * 0.5f - 1.0f, y + h.h * 0.3f, 2.0f,
                          h.h * 0.4f, theme.text_dim);
        } else {
            rc.solid_rect(x + h.w * 0.3f, y + h.h * 0.5f - 1.0f, h.w * 0.4f,
                          2.0f, theme.text_dim);
        }
    }
    if (debug_bounds) {
        draw_outline(rc, r, {255, 80, 80, 200});
    }
}

// ---------------------------------------------------------------------------
// DockPanel
// ---------------------------------------------------------------------------

void DockPanel::set_dock(Widget* w, Dock d) {
    if (!w) return;
    for (auto& [existing, ed] : docks_) {
        if (existing == w) {
            ed = d;
            dirty_ = true;
            relayout_if_needed();
            return;
        }
    }
    docks_.emplace_back(w, d);
    dirty_ = true;
    relayout_if_needed();
}

void DockPanel::set_dock_extent(Widget* w, float px) {
    if (!w) return;
    for (auto& [existing, ep] : extents_) {
        if (existing == w) {
            ep = px;
            dirty_ = true;
            relayout_if_needed();
            return;
        }
    }
    extents_.emplace_back(w, px);
    // Registration changes must force a relayout even when bounds did not
    // change since the last pass.
    dirty_ = true;
    relayout_if_needed();
}

void DockPanel::layout_children() {
    // Drop dock/extent registrations of children that left the tree
    // (remove_child): the raw pointers would otherwise dangle and could
    // match a recycled address later. Comparison only -- never a
    // dereference.
    docks_.erase(std::remove_if(docks_.begin(), docks_.end(),
                                [this](const std::pair<Widget*, Dock>& e) {
        return !is_direct_child(*this, e.first);
    }),
                 docks_.end());
    extents_.erase(std::remove_if(extents_.begin(), extents_.end(),
                                  [this](const std::pair<Widget*, float>& e) {
        return !is_direct_child(*this, e.first);
    }),
                   extents_.end());
    // Snapshot the mask this pass consumes (see vis_mask_* helpers above).
    vis_mask_capture(*this, last_vis_);
    const size_t n = children().size();
    if (n == 0) return;

    // Children are positioned in the panel's LOCAL space: the available rect
    // always starts at the local origin (0, 0). Starting from bounds() would
    // carry the panel's own offset (relative to its parent) into every
    // child and shift the whole dock layout out of the panel.
    RectF avail(0.0f, 0.0f, bounds().w, bounds().h);
    const size_t last = n - 1;

    for (size_t i = 0; i < n; ++i) {
        Widget* c = children()[i].get();
        // Hidden children are skipped entirely: they consume no edge space
        // and keep no bounds (draw and hit test skip them too).
        if (!c->visible) continue;

        // LastChildFill (WPF): the last child fills the remaining rect
        // regardless of any dock registration.
        bool fill = last_child_fill_ && i == last;
        Dock dock = Dock::Left;
        bool docked = false;
        if (!fill) {
            for (auto& [w, d] : docks_) {
                if (w == c) { dock = d; docked = true; break; }
            }
        }

        if (!docked) {
            // Fill: eat the whole remaining rect.
            c->set_bounds(avail.x, avail.y, std::max(0.0f, avail.w),
                          std::max(0.0f, avail.h));
            continue;
        }

        // Fixed extent when registered, else the child's current bounds
        // extent along the dock axis.
        float ext = -1.0f;
        for (auto& [w, px] : extents_) {
            if (w == c) { ext = px; break; }
        }
        if (ext < 0.0f) {
            ext = (dock == Dock::Left || dock == Dock::Right) ? c->bounds().w
                                                              : c->bounds().h;
        }
        ext = std::max(0.0f, ext);

        switch (dock) {
            case Dock::Left:
                c->set_bounds(avail.x, avail.y, ext, std::max(0.0f, avail.h));
                avail.x += ext + spacing_;
                avail.w = std::max(0.0f, avail.w - ext - spacing_);
                break;
            case Dock::Right:
                // The strip hugs the right edge; the spacing is consumed on
                // its inner (fill-facing) side, mirroring Left exactly. The
                // old code moved avail.x instead, which left a dead band on
                // the far side and a 0px gap between strip and fill.
                c->set_bounds(avail.x + std::max(0.0f, avail.w) - ext,
                              avail.y, ext, std::max(0.0f, avail.h));
                avail.w = std::max(0.0f, avail.w - ext - spacing_);
                break;
            case Dock::Top:
                c->set_bounds(avail.x, avail.y, std::max(0.0f, avail.w), ext);
                avail.y += ext + spacing_;
                avail.h = std::max(0.0f, avail.h - ext - spacing_);
                break;
            case Dock::Bottom:
                // Mirror of Top: strip at the bottom edge, spacing consumed
                // on its inner (fill-facing) side.
                c->set_bounds(avail.x,
                              avail.y + std::max(0.0f, avail.h) - ext,
                              std::max(0.0f, avail.w), ext);
                avail.h = std::max(0.0f, avail.h - ext - spacing_);
                break;
        }
    }
    last_w_ = bounds().w;
    last_h_ = bounds().h;
}

void DockPanel::relayout_if_needed() {
    // Pending structural ops invalidate the cached layout (see GridLayout).
    if (!child_ops_.empty()) dirty_ = true;
    // A child visibility flip (raw field, no change hook) invalidates the
    // cached layout exactly like a structural change.
    if (!vis_mask_matches(*this, last_vis_)) dirty_ = true;
    if (dirty_ || bounds().w != last_w_ || bounds().h != last_h_) {
        dirty_ = false;
        layout_children();
    }
}

void DockPanel::draw(render::RenderContext& rc, const Theme& theme) {
    relayout_if_needed();
    // Clip to the container's own bounds (same contract as Panel,
    // SplitPane and ScrollView): a docked strip whose fixed extent
    // exceeds the container overflows and must not paint over sibling
    // UI.
    const RectF r = absolute_bounds();
    rc.push_clip(r.x, r.y, r.w, r.h);
    Widget::draw(rc, theme);
    rc.pop_clip();
}

} // namespace mgui::widgets