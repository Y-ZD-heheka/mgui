#include "mgui/widgets/components.hpp"
#include "mgui/widgets/controls.hpp"
#include "mgui/widgets/context_menu.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unordered_map>

namespace mgui::widgets {

namespace {

// A widget is effectively visible only when it AND every ancestor up to the
// root are visible. The recursive draw path and the find_at recursion enforce
// that per level; the flat overlay passes (draw_tree's topmost pass,
// find_interactive's overlay collection) and direct find_at calls on
// subtrees must check the whole chain explicitly, so a hidden host also
// hides its popups/menus.
bool chain_visible(const Widget* w) {
    for (const Widget* p = w; p; p = p->parent) {
        if (!p->visible) return false;
    }
    return true;
}

// Diagnostic event tap, opt-in via the MGUI_DISPATCHLOG environment
// variable: appends one line per non-Move mouse dispatch (position, wheel
// delta, hit widget, consumed?) to %TEMP%/mgui_dispatchlog.txt. Used to
// settle on a user's machine which widget actually consumes a wheel event;
// off by default, so normal runs pay nothing.
void log_mouse_dispatch(const MouseEvent& ev, const Widget* root,
                        const Widget* target, bool consumed) {
    static const bool on = std::getenv("MGUI_DISPATCHLOG") != nullptr;
    if (!on || ev.type == MouseEventType::Move) return;
    const char* temp = std::getenv("TEMP");
    if (!temp) temp = "C:/Users/15796/AppData/Local/Temp";
    const std::string path = std::string(temp) + "/mgui_dispatchlog.txt";
    if (std::FILE* f = std::fopen(path.c_str(), "a")) {
        std::fprintf(f,
                     "type=%d pos=%.0f,%.0f delta=%.2f target=%s consumed=%d",
                     static_cast<int>(ev.type), ev.pos.x, ev.pos.y,
                     ev.scroll_delta, target ? target->class_name().c_str()
                                             : "null",
                     consumed ? 1 : 0);
        // Root (client) size plus the hit widget's absolute rect: tells
        // whether a wheel over a list had any scroll range at all.
        if (root) {
            const RectF rb = root->bounds();
            std::fprintf(f, " root=%.0fx%.0f", rb.w, rb.h);
        }
        if (target) {
            const RectF tb = target->absolute_bounds();
            std::fprintf(f, " tgt=%.0f,%.0f,%.0f,%.0f", tb.x, tb.y, tb.w, tb.h);
        }
        std::fputc('\n', f);
        std::fflush(f);
        std::fclose(f);
    }
}

// Per-button capture bookkeeping. WidgetRoot::capture_ records WHICH widget
// owns the mouse capture during a drag, but not WHICH button pressed it, so
// an interleaved right-click used to clobber a left drag: the right Down
// overwrote capture_ (context-menu routing) or cleared it (generic Down on
// empty space), the right Up then cleared whatever remained, and the left Up
// fell through to the plain hit-test path -- the captured widget (Slider's
// dragging_, SplitPane's dragging_handle_, Button's pressing_) never saw its
// own release, stayed stuck mid-gesture, and got driven by later button-less
// hover moves (phantom input). The table records the button that owns each
// root's capture, so only that button's Down/Up may touch it.
//
// The owning button lives here rather than as a WidgetRoot member because
// this work package's file scope is limited to widgets.cpp (widget.hpp is
// off-limits). Trade-off: a process-lifetime table with one entry per live
// capture, keyed by root pointer. Invariant: an entry exists exactly while
// that root's capture_ is non-null -- every capture_ write below pairs with
// a table write/erase, and every read is guarded by capture_ != nullptr, so
// a stale entry left by a destroyed root is never observed. Mouse events are
// UI-thread only (see the threading note in widget.hpp), so no
// synchronization is needed.
std::unordered_map<const WidgetRoot*, MouseButton>& capture_button_table() {
    static std::unordered_map<const WidgetRoot*, MouseButton> table;
    return table;
}

// Button that owns the root's current capture. Only meaningful while
// capture_ is non-null; falls back to Left otherwise.
MouseButton capture_button_of(const WidgetRoot* root) {
    auto it = capture_button_table().find(root);
    return it == capture_button_table().end() ? MouseButton::Left
                                              : it->second;
}

void set_capture_button(WidgetRoot* root, MouseButton b) {
    capture_button_table()[root] = b;
}

void erase_capture_button(const WidgetRoot* root) {
    capture_button_table().erase(root);
}

} // namespace

// ---------------------------------------------------------------------------
// Color helpers
// ---------------------------------------------------------------------------

render::Color lerp_color(render::Color a, render::Color b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    auto lerp = [t](uint8_t x, uint8_t y) {
        return static_cast<uint8_t>(x + (static_cast<float>(y) - x) * t);
    };
    return {lerp(a.r, b.r), lerp(a.g, b.g), lerp(a.b, b.b), lerp(a.a, b.a)};
}

render::Color disabled_blend(const Theme& theme, render::Color c) {
    return lerp_color(c, theme.panel, theme.disabled_mix);
}

void emit_shadow(render::RenderContext& rc, const RectF& rect,
                 const Theme& theme, float radius, int layers) {
    if (layers < 0) layers = theme.shadow_layers;
    layers = std::clamp(layers, 0, 3); // shadow_alpha has three entries
    for (int i = 0; i < layers; ++i) {
        const float spread = static_cast<float>(i + 1) * theme.shadow_spread;
        render::Color c = theme.shadow;
        c.a = theme.shadow_alpha[i];
        rc.solid_rect(rect.x - spread, rect.y - spread + theme.shadow_offset_y,
                      rect.w + 2 * spread, rect.h + 2 * spread, c,
                      radius + spread);
    }
}

// ---------------------------------------------------------------------------
// Widget base
// ---------------------------------------------------------------------------

RectF Widget::absolute_bounds() const {
    RectF r = bounds_;
    const Widget* p = parent;
    while (p) {
        r.x += p->bounds_.x;
        r.y += p->bounds_.y;
        p = p->parent;
    }
    return r;
}

bool Widget::hit_test(Vec2 point_abs) const {
    if (!visible) return false;
    return absolute_bounds().contains(point_abs);
}

void Widget::request_invalidate() {
    Widget* root = this;
    while (root->parent) root = root->parent;
    if (root->invalidate) root->invalidate();
}

void Widget::for_each_descendant(const std::function<void(Widget&)>& fn) const {
    for (auto& child : children_) {
        fn(*child);
        child->for_each_descendant(fn);
    }
}

Widget* Widget::find_at(Vec2 point_abs) const {
    // Hit-testable means visible AND the whole parent chain visible: the
    // recursion from the root enforced that per level, but find_at is also
    // called directly on subtrees and overlays are hit-tested in a flat
    // pass, so the chain is checked here (a hidden ancestor hides the
    // subtree).
    if (!chain_visible(this) || !enabled) return nullptr;
    if (!absolute_bounds().contains(point_abs)) return nullptr;
    // Deepest, topmost (last-drawn) child wins. Overlay children are handled
    // by WidgetRoot::find_interactive, not here.
    for (auto it = children_.rbegin(); it != children_.rend(); ++it) {
        if ((*it)->overlay || !(*it)->visible) continue;
        if (Widget* w = (*it)->find_at(point_abs)) return w;
    }
    return const_cast<Widget*>(this);
}

Widget* Widget::insert_child(size_t index, std::unique_ptr<Widget> w) {
    if (!w) return nullptr;
    Widget* raw = w.get();
    index = std::min(index, children_.size());
    raw->parent = this;
    child_ops_.push_back({Widget::ChildOp::Inserted, index, 0});
    children_.insert(children_.begin() + static_cast<std::ptrdiff_t>(index),
                     std::move(w));
    on_child_added(raw);
    return raw;
}

std::unique_ptr<Widget> Widget::remove_child(size_t index) {
    if (index >= children_.size()) return nullptr;
    std::unique_ptr<Widget> w = std::move(children_[index]);
    children_.erase(children_.begin() + static_cast<std::ptrdiff_t>(index));
    // Log the erasure BEFORE handing ownership out: the layout containers
    // replay child_ops_ to shift their positional caches in lockstep.
    child_ops_.push_back({Widget::ChildOp::Erased, index, 0});
    w->parent = nullptr;
    on_child_removed(w.get());
    // The root may still reference the removed widget (or one of its
    // descendants) as focus/hover/capture/modal/tooltip target; drop those
    // so nothing dangles once the caller destroys it.
    Widget* root = this;
    while (root->parent) root = root->parent;
    if (auto* r = dynamic_cast<WidgetRoot*>(root)) r->forget_widget(w.get());
    request_invalidate();
    return w;
}

std::unique_ptr<Widget> Widget::remove_child(Widget* child) {
    if (!child) return nullptr;
    for (size_t i = 0; i < children_.size(); ++i) {
        if (children_[i].get() == child) return remove_child(i);
    }
    return nullptr;
}

void Widget::raise_child(Widget* child) {
    if (!child) return;
    size_t from = children_.size();
    for (size_t i = 0; i < children_.size(); ++i) {
        if (children_[i].get() == child) {
            from = i;
            break;
        }
    }
    // Not a direct child, or already topmost: nothing to do.
    if (from == children_.size() || from + 1 == children_.size()) return;
    std::unique_ptr<Widget> w = std::move(children_[from]);
    children_.erase(children_.begin() + static_cast<std::ptrdiff_t>(from));
    // One Moved op (not erase+insert): the replay must CARRY the moved
    // entry's value to `to`, not plant an unset placeholder there.
    child_ops_.push_back({Widget::ChildOp::Moved, from, children_.size()});
    children_.push_back(std::move(w));
    request_invalidate();
}

void Widget::lower_child(Widget* child) {
    if (!child) return;
    size_t from = children_.size();
    for (size_t i = 0; i < children_.size(); ++i) {
        if (children_[i].get() == child) {
            from = i;
            break;
        }
    }
    // Not a direct child, or already bottommost: nothing to do.
    if (from == children_.size() || from == 0) return;
    std::unique_ptr<Widget> w = std::move(children_[from]);
    children_.erase(children_.begin() + static_cast<std::ptrdiff_t>(from));
    // See raise_child: one Moved op so the cache entry travels with it.
    child_ops_.push_back({Widget::ChildOp::Moved, from, 0});
    children_.insert(children_.begin(), std::move(w));
    request_invalidate();
}

void Widget::draw_outline(render::RenderContext& rc, const RectF& r,
                          render::Color color, float thickness) {
    rc.solid_rect(r.x, r.y, r.w, thickness, color);                    // top
    rc.solid_rect(r.x, r.bottom() - thickness, r.w, thickness, color); // bottom
    rc.solid_rect(r.x, r.y, thickness, r.h, color);                    // left
    rc.solid_rect(r.right() - thickness, r.y, thickness, r.h, color);  // right
}

void Widget::draw_focus_ring(render::RenderContext& rc, const RectF& r,
                             const Theme& theme) {
    // Ring around the bounds, expanded by focus_ring_width on every side.
    // The renderer has no hollow-SDF primitive, so the ring is four edge
    // bars of theme.focus_ring_width thickness; overlapping bars keep the
    // corners continuous.
    const float w = theme.focus_ring_width;
    const RectF o(r.x - w, r.y - w, r.w + 2 * w, r.h + 2 * w);
    const render::Color c = theme.focus_ring;
    rc.solid_rect(o.x, o.y, o.w, w, c);                     // top
    rc.solid_rect(o.x, o.bottom() - w, o.w, w, c);          // bottom
    rc.solid_rect(o.x, o.y, w, o.h, c);                     // left
    rc.solid_rect(o.right() - w, o.y, w, o.h, c);           // right
}

float Widget::root_motion_scale() const {
    const Widget* w = this;
    while (w->parent) w = w->parent;
    if (auto* root = dynamic_cast<const WidgetRoot*>(w)) {
        return root->motion_scale;
    }
    return 1.0f; // detached widget: default motion
}

void Widget::draw(render::RenderContext& rc, const Theme& theme) {
    // Widgets without a consuming layout pass drop the structural log
    // here. The layout containers replay (and clear) child_ops_ earlier
    // in their draw via relayout_if_needed -> layout_children, so this
    // only trims plain widgets that never read it.
    child_ops_.clear();
    if (debug_bounds) {
        draw_outline(rc, absolute_bounds(), {255, 80, 80, 200});
    }
    // Children first, focus ring last: the ring must never be covered by
    // child content (it marks the focused widget's outline).
    draw_children(rc, theme);
    if (focused) {
        draw_focus_ring(rc, absolute_bounds(), theme);
    }
}

void Widget::draw_children(render::RenderContext& rc, const Theme& theme) {
    for (auto& child : children_) {
        // Overlay widgets are drawn in the root's topmost pass instead.
        if (child->visible && !child->overlay) child->draw(rc, theme);
    }
}

void Widget::on_update(float /*dt*/) {}
bool Widget::is_animating() const { return false; }
bool Widget::on_mouse(const MouseEvent& /*ev*/) { return false; }
bool Widget::on_key(const KeyEvent& /*ev*/) { return false; }
bool Widget::on_char(uint32_t /*codepoint*/) { return false; }

// ---------------------------------------------------------------------------
// WidgetRoot
// ---------------------------------------------------------------------------

void WidgetRoot::set_focus(Widget* w) {
    if (focused_ == w) return;
    if (focused_) focused_->focused = false;
    focused_ = w;
    if (focused_) focused_->focused = true;
}

bool WidgetRoot::move_focus(bool backward) {
    // With a modal open the traversal is confined to the modal subtree,
    // matching dispatch_key's modal routing.
    Widget* scope = modal_ ? modal_ : this;

    std::vector<Widget*> candidates;
    scope->for_each_descendant([&](Widget& w) {
        if (!w.visible || !w.enabled || !w.focusable) return;
        // Ancestors up to the scope must be visible too (hidden Tabs pages,
        // closed popups, hidden dialogs drop out of the ring).
        for (Widget* p = w.parent; p && p != scope; p = p->parent) {
            if (!p->visible) return;
        }
        candidates.push_back(&w);
    });
    if (candidates.empty()) return false;

    size_t idx = static_cast<size_t>(-1);
    for (size_t i = 0; i < candidates.size(); ++i) {
        if (candidates[i] == focused_) { idx = i; break; }
    }
    const size_t step = backward ? candidates.size() - 1 : 1;
    const size_t next = (idx == static_cast<size_t>(-1))
                            ? (backward ? candidates.size() - 1 : 0)
                            : (idx + step) % candidates.size();
    set_focus(candidates[next]);
    request_invalidate();
    return true;
}

bool WidgetRoot::on_key(const KeyEvent& ev) {
    // Tab focus traversal only; every other key keeps bubbling as before.
    if (!ev.down || ev.key != Key::Tab) return false;
    return move_focus((ev.mods & ModShift) != 0);
}

Widget* WidgetRoot::find_interactive(Vec2 point_abs) const {
    // Overlay widgets (popups, menus, dialogs) are topmost: check them first,
    // in reverse draw order.
    std::vector<Widget*> overlays;
    for_each_descendant([&](Widget& w) {
        // Overlays are collected in a flat pass, so the parent-chain
        // visibility the recursive draw path enforces per level must be
        // checked here explicitly: a hidden host hides its popups.
        if (w.overlay && chain_visible(&w)) overlays.push_back(&w);
    });
    for (auto it = overlays.rbegin(); it != overlays.rend(); ++it) {
        if (Widget* w = (*it)->find_at(point_abs)) return w;
    }
    return find_at(point_abs);
}

CursorHint WidgetRoot::cursor_hint_at(const Vec2& pos) const {
    Widget* w = find_interactive(pos);
    return w ? w->cursor_hint() : CursorHint::Arrow;
}

bool WidgetRoot::dispatch_mouse(const MouseEvent& ev) {
    last_mouse_ = ev.pos;

    Widget* raw = find_interactive(ev.pos);

    // Modal gating: anything outside the modal subtree is consumed so the UI
    // behind stays untouched.
    if (modal_) {
        bool in_modal = false;
        for (Widget* w = raw; w; w = w->parent) {
            if (w == modal_) in_modal = true;
        }
        if (!in_modal) return true;
    }

    // Standard dropdown behavior: a click outside an open combo/menu closes
    // it. Runs before dispatch so the closing click does not reach widgets
    // behind either. Moves are excluded: the gap between a combo and its
    // popup (or a menu and its dropdown) is not "outside" in the intent
    // sense, and closing on a stray move makes items unclickable — the
    // cursor has to cross that gap to reach a row.
    if (ev.type != MouseEventType::Move) for_each_descendant([&](Widget& w) {
        if (auto* cb = dynamic_cast<ComboBox*>(&w)) {
            bool inside = false;
            for (Widget* t = raw; t; t = t->parent) {
                if (t == cb) inside = true;
            }
            if (cb->is_open() && !inside) cb->open(false);
        } else if (auto* mb = dynamic_cast<MenuBar*>(&w)) {
            bool inside = false;
            for (Widget* t = raw; t; t = t->parent) {
                if (t == mb) inside = true;
            }
            if (mb->has_open_menu() && !inside) mb->close_menu();
        }
    });

    // Context-menu routing: a right-button Down opens the ContextMenu
    // attached via Widget::set_context_menu to the hit widget or, walking
    // up the parent chain, the first ancestor that has one -- and the event
    // is consumed. With nothing attached the event falls through to the
    // normal bubble path below. (Placed after the modal gate, so a modal
    // keeps priority, and after the outside-close loop, so an open
    // ComboBox/MenuBar still sees the right-click first.)
    if (ev.type == MouseEventType::Down && ev.button == MouseButton::Right) {
        for (Widget* w = raw; w; w = w->parent) {
            if (ContextMenu* menu = w->context_menu()) {
                // Capture bookkeeping, per button (see capture_button_table):
                // the right-click opens the menu but must not steal a capture
                // owned by another button -- a left drag in flight keeps its
                // capture and keeps being driven by its own moves. With no
                // foreign capture, the right-click takes it as before, so a
                // stale capture from an earlier press does not survive.
                if (!capture_ ||
                    capture_button_of(this) == MouseButton::Right) {
                    capture_ = (raw && raw->enabled) ? raw : nullptr;
                    if (capture_) {
                        set_capture_button(this, MouseButton::Right);
                    } else {
                        erase_capture_button(this);
                    }
                }
                menu->open_at(ev.pos);
                log_mouse_dispatch(ev, this, raw, true);
                return true;
            }
        }
    }

    // Hover tracking on every move.
    if (ev.type == MouseEventType::Move) {
        if (raw != hovered_) {
            if (hovered_) hovered_->hovered = false;
            hovered_ = raw;
            if (hovered_) hovered_->hovered = true;
        }
    }

    Widget* target;
    if (ev.type == MouseEventType::Down) {
        target = raw;
        // Per-button capture bookkeeping: a Down from a different button
        // while a capture is in flight must not overwrite or clear it (a
        // right-click during a left drag used to strand the captured
        // widget's drag state). The event still bubbles from the widget
        // under the cursor as usual; only the capture/focus bookkeeping is
        // skipped for the foreign press.
        const bool foreign_press =
            capture_ && capture_button_of(this) != ev.button;
        if (!foreign_press) {
            if (target && target->enabled) {
                capture_ = target;
                set_capture_button(this, ev.button);
                if (target->focusable) set_focus(target);
            } else {
                capture_ = nullptr;
                erase_capture_button(this);
                set_focus(nullptr);
            }
        }
    } else if (capture_) {
        // Drag: everything goes to the capture widget, except a release on
        // an overlay popup that the capture widget is not part of (press on
        // a combo, release over its freshly opened dropdown row).
        target = capture_;
        if (ev.type == MouseEventType::Up && raw) {
            Widget* ov = nullptr;
            for (Widget* t = raw; t; t = t->parent) {
                if (t->overlay && t->visible) { ov = t; break; }
            }
            bool cap_inside = false;
            for (Widget* t = capture_; t; t = t->parent) {
                if (t == ov) cap_inside = true;
            }
            if (ov && !cap_inside) {
                // Unrelated overlay under the release: the overlay must see
                // the Up (press on a combo, release over its dropdown row),
                // but the capture widget must see it too. Dropping it there
                // leaves the capture stuck mid-drag forever -- Slider's
                // dragging_, SplitPane's dragging_handle_ and Button's
                // pressing_ never clear, and later button-less moves over
                // the capture widget drive it (phantom input), the button
                // keeps its pressed visual. Bubble the Up through the
                // capture chain first (same enabled-skip rule as the main
                // path below); the normal path then still delivers the Up
                // to the overlay. Handlers guard clicks by position, and
                // the position here is over the overlay, so no stray click
                // can fire -- only drag state is cleaned up.
                for (Widget* w = capture_; w; w = w->parent) {
                    if (!w->enabled) continue;
                    if (w->on_mouse(ev)) break;
                }
                target = raw;
            }
        }
    } else {
        target = (ev.type == MouseEventType::Move) ? hovered_ : raw;
    }

    if (ev.type == MouseEventType::Up && capture_ &&
        ev.button == capture_button_of(this)) {
        // Per-button capture bookkeeping: only the owning button's release
        // ends the capture. A foreign release (right Up during a left drag)
        // leaves it in place, so the captured widget still receives its own
        // Up later instead of being stuck mid-gesture.
        capture_ = nullptr;
        erase_capture_button(this);
    }

    if (!target) {
        log_mouse_dispatch(ev, this, nullptr, false);
        return false;
    }

    // Bubble up until consumed.
    for (Widget* w = target; w; w = w->parent) {
        if (!w->enabled) continue;
        if (w->on_mouse(ev)) {
            log_mouse_dispatch(ev, this, w, true);
            return true;
        }
    }
    log_mouse_dispatch(ev, this, target, false);
    return false;
}

namespace {
bool is_within_widget(Widget* node, Widget* ancestor) {
    for (Widget* w = node; w; w = w->parent) {
        if (w == ancestor) return true;
    }
    return false;
}
} // namespace

void WidgetRoot::forget_widget(Widget* w) {
    if (!w) return;
    // A removed subtree takes everything inside it with it: drop every
    // root-level reference pointing at `w` or at one of its (former)
    // descendants. is_within_widget walks the parent chain, which is still
    // intact below `w` -- remove_child only cleared `w`'s own parent link.
    if (hovered_ && is_within_widget(hovered_, w)) hovered_ = nullptr;
    if (focused_ && is_within_widget(focused_, w)) set_focus(nullptr);
    if (capture_ && is_within_widget(capture_, w)) {
        capture_ = nullptr;
        erase_capture_button(this);
    }
    if (modal_ && is_within_widget(modal_, w)) modal_ = nullptr;
    if (tooltip_candidate_ && is_within_widget(tooltip_candidate_, w)) {
        tooltip_candidate_ = nullptr;
    }
    if (tooltip_shown_ && is_within_widget(tooltip_shown_, w)) {
        tooltip_shown_ = nullptr;
    }
}

bool WidgetRoot::dispatch_key(const KeyEvent& ev) {
    Widget* target;
    if (modal_) {
        // Keys route to the focused widget inside the modal, else the modal.
        target = (focused_ && is_within_widget(focused_, modal_)) ? focused_
                                                                  : modal_;
    } else {
        target = focused_ ? focused_ : this;
    }
    // Never route into a hidden subtree: a stale focus (e.g. a button of a
    // dialog that was closed without clearing focus) would bubble through
    // the hidden dialog and re-trigger it (Dialog::on_key handles Enter).
    if (!chain_visible(target)) target = this;
    // Bubble up until consumed, skipping disabled widgets -- same gating as
    // dispatch_mouse: a disabled control must never receive (or swallow)
    // key events. The chain still walks past a disabled target up to its
    // parents (the root handles Tab), so only the disabled subtree is inert.
    for (Widget* w = target; w; w = w->parent) {
        if (!w->enabled) continue;
        if (w->on_key(ev)) return true;
    }
    return false;
}

bool WidgetRoot::dispatch_char(uint32_t codepoint) {
    Widget* target;
    if (modal_) {
        target = (focused_ && is_within_widget(focused_, modal_)) ? focused_
                                                                  : modal_;
    } else {
        target = focused_ ? focused_ : this;
    }
    // Same hidden-subtree gate as dispatch_key, plus the same disabled
    // gating (a disabled control never receives characters).
    if (!chain_visible(target)) target = this;
    for (Widget* w = target; w; w = w->parent) {
        if (!w->enabled) continue;
        if (w->on_char(codepoint)) return true;
    }
    return false;
}

void WidgetRoot::update(float dt) {
    on_update(dt);
    for_each_descendant([dt](Widget& w) { w.on_update(dt); });

    // Tooltip dwell: show after half a second of steady hover. With a modal
    // open, hover state from behind the modal is stale (the mouse may not
    // have moved since it opened): only widgets inside the modal subtree
    // may arm or keep a tooltip; outside hover clears everything so no
    // bubble floats above the scrim.
    Widget* hover = hovered_;
    if (modal_ && !is_within_widget(hover, modal_)) hover = nullptr;
    if (hover && !hover->tooltip.empty()) {
        if (hover == tooltip_candidate_) {
            tooltip_dwell_ += dt;
            if (tooltip_dwell_ >= 0.5f) tooltip_shown_ = hover;
        } else {
            tooltip_candidate_ = hover;
            tooltip_dwell_ = 0.0f;
        }
    } else {
        tooltip_candidate_ = nullptr;
        tooltip_shown_ = nullptr;
        tooltip_dwell_ = 0.0f;
    }
}

bool WidgetRoot::any_animating() const {
    if (is_animating()) return true;
    bool animating = false;
    for_each_descendant([&](Widget& w) {
        if (w.is_animating()) animating = true;
    });
    return animating;
}

void WidgetRoot::draw_tree(render::RenderContext& rc, const Theme& theme,
                           bool debug) {
    debug_bounds = debug;
    for_each_descendant([&](Widget& w) { w.debug_bounds = debug; });
    draw(rc, theme);

    // Topmost pass: popups, menus, dialogs, and anything else marked overlay.
    std::vector<Widget*> overlays;
    for_each_descendant([&](Widget& w) {
        // Flat pass: check the whole parent chain, not just the overlay's
        // own flag -- a hidden host hides its popups (same rule as the
        // recursive draw path).
        if (w.overlay && chain_visible(&w)) overlays.push_back(&w);
    });
    for (Widget* w : overlays) {
        w->draw(rc, theme);
        if (debug) draw_outline(rc, w->absolute_bounds(), {255, 80, 80, 200});
    }

    // Tooltip bubble last so it sits above everything. With a modal open the
    // bubble is only valid while it belongs to the modal subtree: update()
    // clears stale state, but draw_tree can run without an intervening
    // update(), so the gate is repeated here.
    const bool tooltip_ok =
        tooltip_shown_ && !tooltip_shown_->tooltip.empty() &&
        (!modal_ || is_within_widget(tooltip_shown_, modal_));
    if (tooltip_ok) {
        const float tw = rc.text_width(tooltip_shown_->tooltip);
        float x = last_mouse_.x + 14.0f;
        float y = last_mouse_.y + 18.0f;
        x = std::clamp(x, 4.0f, std::max(4.0f, rc.frame_width() - tw - 20.0f));
        y = std::clamp(y, 4.0f, std::max(4.0f, rc.frame_height() - 34.0f));
        const RectF bubble(x, y, tw + 16.0f, 26.0f);
        emit_shadow(rc, bubble, theme, theme.radius_small, /*layers=*/1);
        rc.solid_rect(bubble.x, bubble.y, bubble.w, bubble.h, theme.tooltip_bg,
                      theme.radius_small);
        rc.text(tooltip_shown_->tooltip, bubble.x + 8.0f, bubble.y + 18.0f,
                theme.tooltip_text);
    }
}

void WidgetRoot::open_modal(Widget* modal) {
    // A modal opening mid-drag must not leave mouse capture driving the
    // captured widget from behind the modal: dispatch_mouse's modal gate
    // checks the widget under the mouse, but the capture path bypasses it
    // (the capture target wins), so drop the capture here.
    capture_ = nullptr;
    erase_capture_button(this);
    modal_ = modal;
    if (modal && !modal->overlay) modal->overlay = true;
    request_invalidate();
}

void WidgetRoot::close_modal() {
    modal_ = nullptr;
    // Focus must not linger in the closing modal: a button of the now hidden
    // dialog would keep receiving Enter (dispatch_key routes to focused_,
    // which bubbles through the hidden dialog into Dialog::on_key). Drop
    // focus and any capture that started inside the modal.
    set_focus(nullptr);
    capture_ = nullptr;
    erase_capture_button(this);
    request_invalidate();
}

namespace {
void dump_node(const Widget& w, int depth, std::string& out) {
    out.append(static_cast<size_t>(depth) * 2, ' ');
    out += w.class_name();
    if (!w.id.empty()) {
        out += " #" + w.id;
    }
    const RectF& b = w.bounds();
    char buf[160];
    std::snprintf(buf, sizeof(buf), "  [%.0f,%.0f %.0fx%.0f]%s%s%s\n", b.x, b.y,
                  b.w, b.h, w.visible ? "" : " HIDDEN",
                  w.enabled ? "" : " DISABLED", w.focused ? " FOCUSED" : "");
    out += buf;
    for (const auto& child : w.children()) {
        dump_node(*child, depth + 1, out);
    }
}
} // namespace

std::string WidgetRoot::dump_tree() const {
    std::string out;
    dump_node(*this, 0, out);
    return out;
}

// ---------------------------------------------------------------------------
// Label
// ---------------------------------------------------------------------------

float Label::text_width_for(const render::FontAtlas& atlas) const {
    if (!atlas.valid()) return 0.0f;
    // Same per-codepoint model as RenderContext::text_width (the old
    // per-byte billing measured a 3-byte CJK codepoint three times too
    // wide).
    return render::RenderContext::measure_text(text_, atlas);
}

void Label::draw(render::RenderContext& rc, const Theme& theme) {
    RectF r = absolute_bounds();
    render::Color c = color_.a != 0 ? color_ : theme.text;
    // Text wider than the bounds is ellipsized instead of spilling past
    // them: a clipped-mid-word tail at the panel/window edge reads as a
    // layout bug, "…" marks the truncation explicitly.
    const std::string shown = rc.ellipsized(text_, r.w);
    float tw = rc.text_width(shown);
    float x = r.x;
    if (align_ == TextAlign::Center) x = r.center_x() - tw * 0.5f;
    else if (align_ == TextAlign::Right) x = r.right() - tw;
    float baseline = r.center_y() + theme.font_size * 0.35f;
    rc.text(shown, x, baseline, c);
    Widget::draw(rc, theme);
}

// ---------------------------------------------------------------------------
// Button
// ---------------------------------------------------------------------------

void Button::draw(render::RenderContext& rc, const Theme& theme) {
    RectF r = absolute_bounds();

    // Vertical gradient idle fill (button_grad_top -> button_grad_bottom);
    // hover lifts both ends toward accent_hover and flattens the gradient,
    // press blends everything toward accent_pressed.
    render::Color top = theme.button_grad_top;
    render::Color bottom = theme.button_grad_bottom;
    const float hv = hover_t_.value;
    top = lerp_color(top, theme.accent_hover, hv * 0.7f);
    bottom = lerp_color(bottom, theme.accent_hover, hv * 0.7f);
    bottom = lerp_color(bottom, top, hv * 0.5f); // gradient fades with hover
    top = lerp_color(top, theme.accent_pressed, activation_.value);
    bottom = lerp_color(bottom, theme.accent_pressed, activation_.value);
    if (!enabled) {
        top = disabled_blend(theme, top);
        bottom = disabled_blend(theme, bottom);
    }
    rc.gradient_rect(r.x, r.y, r.w, r.h, top, bottom,
                     render::GradientDir::Vertical, theme.radius_small);

    // The label never paints outside the button rect: a caption wider than
    // the button (narrow windows) is ellipsized to the inner width instead
    // of overflowing onto the panel background on both sides.
    const float avail = std::max(0.0f, r.w - 2.0f * theme.padding_small);
    const std::string shown = rc.ellipsized(text_, avail);
    float tw = rc.text_width(shown);
    float tx = r.center_x() - tw * 0.5f;
    float baseline = r.center_y() + theme.font_size * 0.35f;
    render::Color fg = enabled
                           ? theme.button_fg
                           : lerp_color(theme.text, theme.panel,
                                        theme.disabled_text_mix);
    rc.text(shown, tx, baseline, fg);

    Widget::draw(rc, theme);
}

bool Button::on_mouse(const MouseEvent& ev) {
    if (!enabled) return false;
    RectF r = absolute_bounds();
    if (ev.type == MouseEventType::Down && ev.button == MouseButton::Left &&
        r.contains(ev.pos)) {
        pressing_ = true;
        activation_.target = 1.0f;
        request_invalidate();
        return true;
    }
    if (ev.type == MouseEventType::Up && ev.button == MouseButton::Left &&
        pressing_) {
        pressing_ = false;
        activation_.target = 0.0f;
        request_invalidate();
        if (r.contains(ev.pos) && on_click_) {
            on_click_();
        }
        return true;
    }
    return false;
}

bool Button::on_key(const KeyEvent& ev) {
    if (!enabled || !ev.down) return false;
    if (ev.key == Key::Enter || ev.key == Key::Space) {
        // Same click path as a mouse release / dialog default button:
        // trigger() replays the press animation and fires on_click_.
        trigger();
        return true;
    }
    return false;
}

void Button::on_update(float dt) {
    const float ms = root_motion_scale();
    // Press-in is snappier than press-out (E5); motion_scale 0 -> instant.
    hover_t_.speed = 14.0f * ms;
    hover_t_.target = hovered ? 1.0f : 0.0f;
    hover_t_.update(dt);
    activation_.speed = (pressing_ ? 30.0f : 14.0f) * ms;
    activation_.update(dt);
}

void Button::trigger() {
    if (!enabled) return;
    // Replay the press animation: snap to fully pressed, then let the tween
    // settle back to idle on subsequent updates (is_animating() covers it).
    activation_.value = 1.0f;
    activation_.target = 0.0f;
    request_invalidate();
    if (on_click_) on_click_();
}

// ---------------------------------------------------------------------------
// Checkbox
// ---------------------------------------------------------------------------

void Checkbox::set_checked(bool v, bool notify) {
    if (checked_ == v) return;
    checked_ = v;
    request_invalidate();
    if (notify && on_change_) on_change_(v);
}

void Checkbox::draw(render::RenderContext& rc, const Theme& theme) {
    RectF r = absolute_bounds();
    float box = std::min(r.h, 20.0f);
    float by = r.center_y() - box * 0.5f;

    // Hover fades the box background toward control_hover (E1); the check
    // fill flashes toward accent_pressed while pressed (E2).
    render::Color bg = lerp_color(theme.control_bg, theme.control_hover,
                                  hover_t_.value * 0.7f);
    if (!enabled) bg = disabled_blend(theme, bg);
    rc.solid_rect(r.x, by, box, box, bg, theme.radius_tiny);
    if (checked_) {
        render::Color fill = lerp_color(theme.accent, theme.accent_pressed,
                                        press_t_.value);
        if (!enabled) fill = disabled_blend(theme, fill);
        rc.solid_rect(r.x, by, box, box, fill, theme.radius_tiny);
        // Inner mark.
        float inset = box * 0.28f;
        rc.solid_rect(r.x + inset, by + inset, box - 2 * inset, box - 2 * inset,
                      theme.button_fg, 2.0f);
    } else {
        Widget::draw_outline(rc, {r.x, by, box, box}, theme.panel_border,
                             theme.border_width);
    }

    if (!label_.empty()) {
        // The label always starts right of the box; when it is wider than
        // the space left, it is ellipsized to fit (shifting it left to
        // "keep it inside the bounds" would draw the box on top of the
        // label's middle and hide its leading words entirely).
        const float tx = r.x + box + theme.padding_small;
        const float avail = r.right() - tx;
        if (avail > 0.0f) {
            const std::string shown = rc.ellipsized(label_, avail);
            float baseline = r.center_y() + theme.font_size * 0.35f;
            rc.text(shown, tx, baseline, enabled ? theme.text : theme.text_dim);
        }
    }
    Widget::draw(rc, theme);
}

bool Checkbox::on_mouse(const MouseEvent& ev) {
    if (!enabled) return false;
    if (ev.type == MouseEventType::Down && ev.button == MouseButton::Left &&
        absolute_bounds().contains(ev.pos)) {
        pressing_ = true;
        press_t_.target = 1.0f;
        request_invalidate();
        return true;
    }
    if (ev.type == MouseEventType::Up && ev.button == MouseButton::Left) {
        // Mouse capture routes the release here even outside the bounds;
        // always drop the press state, toggle only on an inside release.
        const bool inside = absolute_bounds().contains(ev.pos);
        pressing_ = false;
        press_t_.target = 0.0f;
        if (inside) set_checked(!checked_, true);
        return true;
    }
    return false;
}

bool Checkbox::on_key(const KeyEvent& ev) {
    if (!enabled || !ev.down) return false;
    if (ev.key == Key::Enter || ev.key == Key::Space) {
        // One-shot press flash mirroring the mouse press (the check fill
        // eases back from accent_pressed once), then toggle.
        press_t_.value = 1.0f;
        press_t_.target = 0.0f;
        set_checked(!checked_, true);
        return true;
    }
    return false;
}

void Checkbox::on_update(float dt) {
    const float ms = root_motion_scale();
    hover_t_.speed = 14.0f * ms;
    hover_t_.target = hovered ? 1.0f : 0.0f;
    hover_t_.update(dt);
    press_t_.speed = (pressing_ ? 30.0f : 14.0f) * ms;
    press_t_.update(dt);
}

// ---------------------------------------------------------------------------
// Slider
// ---------------------------------------------------------------------------

void Slider::set_value(float v, bool notify) {
    v = std::clamp(v, 0.0f, 1.0f);
    if (v == value_) return;
    value_ = v;
    request_invalidate();
    if (notify && on_change_) on_change_(v);
}

void Slider::set_from_x(float x_abs) {
    RectF r = absolute_bounds();
    float v = (x_abs - r.x) / std::max(1.0f, r.w);
    set_value(v, true);
}

void Slider::draw(render::RenderContext& rc, const Theme& theme) {
    RectF r = absolute_bounds();
    const float track_h = theme.track_height;
    const float ty = r.center_y() - track_h * 0.5f;

    render::Color fill = theme.progress_fill;
    render::Color fill_end = theme.progress_fill_end;
    if (!enabled) {
        fill = disabled_blend(theme, fill);
        fill_end = disabled_blend(theme, fill_end);
    }
    rc.solid_rect(r.x, ty, r.w, track_h, theme.slider_track, track_h * 0.5f);
    const float fill_w = r.w * value_;
    if (fill_w > 1.0f) {
        // Filled segment: horizontal gradient into progress_fill_end (E7).
        rc.gradient_rect(r.x, ty, fill_w, track_h, fill, fill_end,
                         render::GradientDir::Horizontal, track_h * 0.5f);
    }

    // Thumb: thumb color, hover eases toward thumb_hover, dragging snaps to
    // thumb_pressed and grows 1px (larger quad; no transform available).
    float thumb_r = theme.thumb_radius;
    render::Color thumb_c = theme.thumb;
    if (dragging_) {
        thumb_c = theme.thumb_pressed;
        thumb_r += 1.0f;
    } else if (hover_t_.value > 0.0f) {
        thumb_c = lerp_color(theme.thumb, theme.thumb_hover, hover_t_.value);
    }
    if (!enabled) thumb_c = disabled_blend(theme, thumb_c);
    const float tx = r.x + r.w * value_ - thumb_r;
    rc.solid_rect(tx, r.center_y() - thumb_r, thumb_r * 2, thumb_r * 2,
                  thumb_c, thumb_r); // circle via full-radius quad

    Widget::draw(rc, theme);
}

void Slider::on_update(float dt) {
    hover_t_.speed = 14.0f * root_motion_scale();
    hover_t_.target = hovered ? 1.0f : 0.0f;
    hover_t_.update(dt);
}

bool Slider::on_mouse(const MouseEvent& ev) {
    if (!enabled) return false;
    switch (ev.type) {
        case MouseEventType::Down:
            if (ev.button == MouseButton::Left &&
                absolute_bounds().contains(ev.pos)) {
                dragging_ = true;
                set_from_x(ev.pos.x);
                return true;
            }
            return false;
        case MouseEventType::Move:
            if (dragging_) {
                set_from_x(ev.pos.x);
                return true;
            }
            return false;
        case MouseEventType::Up:
            // Only the left release ends the drag: capture routes releases
            // of ANY button here, and a right/middle Up interleaved during a
            // left drag must not clear dragging_ (same button guard as the
            // Down above, and the rule Button/Checkbox already apply to
            // their Up).
            if (ev.button == MouseButton::Left && dragging_) {
                dragging_ = false;
                return true;
            }
            return false;
        default:
            return false;
    }
}

bool Slider::on_key(const KeyEvent& ev) {
    if (!enabled || !ev.down) return false;
    float delta = 0.0f;
    switch (ev.key) {
        case Key::Left:
        case Key::Down:
            delta = -0.05f;
            break;
        case Key::Right:
        case Key::Up:
            delta = 0.05f;
            break;
        case Key::Home:
            set_value(0.0f, true);
            return true;
        case Key::End:
            set_value(1.0f, true);
            return true;
        default:
            return false;
    }
    set_value(value_ + delta, true);
    return true;
}

// ---------------------------------------------------------------------------
// ProgressBar
// ---------------------------------------------------------------------------

void ProgressBar::draw(render::RenderContext& rc, const Theme& theme) {
    RectF r = absolute_bounds();
    rc.solid_rect(r.x, r.y, r.w, r.h, theme.slider_track, theme.radius_small);
    float fill = r.w * std::clamp(value_, 0.0f, 1.0f);
    if (fill > 1.0f) {
        render::Color from = theme.progress_fill;
        render::Color to = theme.progress_fill_end;
        if (!enabled) {
            from = disabled_blend(theme, from);
            to = disabled_blend(theme, to);
        }
        // Horizontal gradient into progress_fill_end (E7).
        rc.gradient_rect(r.x, r.y, fill, r.h, from, to,
                         render::GradientDir::Horizontal, theme.radius_small);
    }
    Widget::draw(rc, theme);
}

// ---------------------------------------------------------------------------
// Panel
// ---------------------------------------------------------------------------

void Panel::draw(render::RenderContext& rc, const Theme& theme) {
    RectF r = absolute_bounds();
    // Stacked translucent shadow quads first (E6), then the border rim and
    // the body (subtle top-light/bottom-dark vertical gradient, E7).
    emit_shadow(rc, r, theme, theme.radius);
    rc.solid_rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2, theme.panel_border,
                  theme.radius + 1);
    rc.gradient_rect(r.x, r.y, r.w, r.h, theme.panel,
                     lerp_color(theme.panel, theme.background, 0.3f),
                     render::GradientDir::Vertical, theme.radius);

    if (!title_.empty()) {
        float baseline = r.y + theme.padding + theme.font_size * 0.8f;
        rc.text(title_, r.x + theme.padding, baseline, theme.text_dim,
                theme.font_scale_small);
    }

    rc.push_clip(r.x, r.y, r.w, r.h);
    Widget::draw_children(rc, theme);
    rc.pop_clip();

    if (debug_bounds) {
        draw_outline(rc, r, {255, 80, 80, 200});
    }
}

// ---------------------------------------------------------------------------
// Stack
// ---------------------------------------------------------------------------

void Stack::layout_children() {
    // Only visible children take part: hidden ones are skipped below, so
    // they must not shrink the auto_size split nor add phantom spacing
    // slots (same semantics as the layout containers in layouts.cpp).
    size_t n = 0;
    for (const auto& child : children_) {
        if (child->visible) ++n;
    }
    if (n == 0) return;

    const bool vertical = direction_ == Direction::Vertical;
    const float main_avail =
        (vertical ? bounds_.h : bounds_.w) - 2 * padding_;
    const float cross = (vertical ? bounds_.w : bounds_.h) - 2 * padding_;

    float extent = child_extent_;
    if (auto_size_) {
        extent = (main_avail - spacing_ * static_cast<float>(n - 1)) /
                 static_cast<float>(n);
    }
    extent = std::max(1.0f, extent);

    float cursor = padding_;
    for (auto& child : children_) {
        // Hidden children are skipped entirely: they consume no space and
        // leave no gap (draw and hit test skip them too; same semantics as
        // the layout containers in layouts.cpp).
        if (!child->visible) continue;
        if (vertical) {
            child->set_bounds(padding_, cursor, cross, extent);
        } else {
            child->set_bounds(cursor, padding_, extent, cross);
        }
        cursor += extent + spacing_;
    }
}

void Stack::draw(render::RenderContext& rc, const Theme& theme) {
    // Auto-relayout: Stack used to be the only container whose children had
    // to be repositioned by an explicit layout_children() call from the
    // application. Laying out on every draw is O(children) and picks up
    // bounds changes, add_child and visibility flips on the next frame --
    // the same contract the other containers get from their cached
    // last-bounds + dirty flag, without extra per-instance state.
    layout_children();
    // Clip to the container's own bounds (same contract as Panel,
    // SplitPane and ScrollView): when children overflow -- more slots
    // than fit, fixed extents in a short container -- the excess must
    // not paint over sibling UI.
    const RectF r = absolute_bounds();
    rc.push_clip(r.x, r.y, r.w, r.h);
    Widget::draw(rc, theme);
    rc.pop_clip();
}

// ---------------------------------------------------------------------------
// ScrollView
// ---------------------------------------------------------------------------

RectF ScrollView::v_thumb_rect() const {
    const RectF r = absolute_bounds();
    const float max_scroll = std::max(0.0f, content_height_ - r.h);
    if (max_scroll <= 0.0f) return {};
    const float ratio = r.h / std::max(1.0f, content_height_);
    const float thumb_h = std::max(30.0f, r.h * ratio);
    const float travel = std::max(0.0f, r.h - thumb_h);
    const float thumb_y = r.y + (scroll_ / max_scroll) * travel;
    return RectF(r.right() - 8.0f, thumb_y, 4.0f, thumb_h);
}

RectF ScrollView::h_thumb_rect() const {
    const RectF r = absolute_bounds();
    const float max_scroll = std::max(0.0f, content_width_ - r.w);
    if (max_scroll <= 0.0f) return {};
    const float ratio = r.w / std::max(1.0f, content_width_);
    const float thumb_w = std::max(30.0f, r.w * ratio);
    const float travel = std::max(0.0f, r.w - thumb_w);
    const float thumb_x = r.x + (scroll_x_ / max_scroll) * travel;
    return RectF(thumb_x, r.bottom() - 8.0f, thumb_w, 4.0f);
}

void ScrollView::set_scroll_x(float x) {
    const float max_scroll = std::max(0.0f, content_width_ - bounds().w);
    const float old = scroll_x_;
    scroll_x_ = std::clamp(x, 0.0f, max_scroll);
    const float delta = scroll_x_ - old;
    if (delta == 0.0f) return;

    // Shift children so absolute positions (and hit tests) stay correct.
    for (auto& child : children_) {
        child->bounds().x -= delta;
    }
    request_invalidate();
}

void ScrollView::set_scroll_y(float y) {
    const float max_scroll = std::max(0.0f, content_height_ - bounds().h);
    const float clamped = std::clamp(y, 0.0f, max_scroll);
    const float delta = clamped - scroll_;
    if (delta == 0.0f) return;

    // Shift children so absolute positions (and hit tests) stay correct.
    scroll_ = clamped;
    for (auto& child : children_) {
        child->bounds().y -= delta;
    }
    request_invalidate();
}

void ScrollView::draw(render::RenderContext& rc, const Theme& theme) {
    RectF r = absolute_bounds();
    rc.push_clip(r.x, r.y, r.w, r.h);
    Widget::draw_children(rc, theme);
    rc.pop_clip();

    // Thumb color: base thumb, eased toward thumb_hover on hover, snapped to
    // thumb_pressed while dragging (E1/E9).
    render::Color thumb_c = theme.thumb;
    if (dragging_v_ || dragging_h_) {
        thumb_c = theme.thumb_pressed;
    } else if (thumb_hover_t_.value > 0.0f) {
        thumb_c = lerp_color(theme.thumb, theme.thumb_hover,
                             thumb_hover_t_.value);
    }
    const float thumb_radius = theme.track_height * 0.5f;

    // Scrollbar thumb.
    const float max_scroll = std::max(0.0f, content_height_ - r.h);
    if (max_scroll > 0.0f) {
        float ratio = r.h / content_height_;
        float thumb_h = std::max(30.0f, r.h * ratio);
        float travel = r.h - thumb_h;
        float thumb_y = r.y + (scroll_ / max_scroll) * travel;
        rc.solid_rect(r.right() - 8.0f, thumb_y, 4.0f, thumb_h, thumb_c,
                      thumb_radius);
    }
    // Horizontal scrollbar thumb (drawn when the content is wider).
    const RectF ht = h_thumb_rect();
    if (ht.w > 0.0f) {
        rc.solid_rect(ht.x, ht.y, ht.w, ht.h, thumb_c, thumb_radius);
    }
    if (debug_bounds) {
        draw_outline(rc, r, {255, 80, 80, 200});
    }
}

void ScrollView::on_update(float dt) {
    // Re-clamp the scroll offsets against the current content size and
    // viewport. set_content_height/set_content_width and set_bounds are
    // plain setters, so shrinking the content (or growing the viewport
    // past it) can leave scroll_ above the new max_scroll: the thumb
    // disappears while the children stay stuck at the stale offset,
    // entirely off screen with no way back through the UI. Feeding the
    // current offset back through set_scroll_{x,y} re-clamps to
    // [0, max_scroll] (zero when max_scroll <= 0) and shifts the children
    // by the applied delta, keeping scroll_offset(), the children and the
    // thumb consistent again. WidgetRoot::update pumps every descendant
    // each frame, so a stale offset never survives one frame.
    set_scroll_y(scroll_);
    set_scroll_x(scroll_x_);

    // The mouse may leave without sending us another Move (e.g. onto an
    // overlapping sibling): drop the thumb hover when the root's hover
    // target is no longer this widget or one of its descendants.
    Widget* top = this;
    while (top->parent) top = top->parent;
    if (auto* root = dynamic_cast<WidgetRoot*>(top)) {
        bool over = false;
        for (Widget* w = root->hovered_widget(); w; w = w->parent) {
            if (w == this) { over = true; break; }
        }
        if (!over) thumb_hovered_ = false;
    }
    thumb_hover_t_.speed = 14.0f * root_motion_scale();
    thumb_hover_t_.target =
        (thumb_hovered_ && !dragging_v_ && !dragging_h_) ? 1.0f : 0.0f;
    thumb_hover_t_.update(dt);
}

bool ScrollView::on_mouse(const MouseEvent& ev) {
    if (!enabled) return false;
    const RectF r = absolute_bounds();

    switch (ev.type) {
        case MouseEventType::Down: {
            if (ev.button != MouseButton::Left || !r.contains(ev.pos)) {
                return false;
            }
            // Thumb grabs (hit areas padded 2px around the drawn thumbs).
            const RectF vt = v_thumb_rect();
            if (vt.w > 0.0f &&
                RectF(vt.x - 2.0f, vt.y - 2.0f, vt.w + 4.0f, vt.h + 4.0f)
                    .contains(ev.pos)) {
                dragging_v_ = true;
                drag_grab_ = ev.pos;
                drag_start_scroll_ = scroll_;
                return true;
            }
            const RectF ht = h_thumb_rect();
            if (ht.w > 0.0f &&
                RectF(ht.x - 2.0f, ht.y - 2.0f, ht.w + 4.0f, ht.h + 4.0f)
                    .contains(ev.pos)) {
                dragging_h_ = true;
                drag_grab_ = ev.pos;
                drag_start_scroll_ = scroll_x_;
                return true;
            }
            return false;
        }
        case MouseEventType::Move: {
            if (!dragging_v_ && !dragging_h_) {
                // Thumb hover tracking (not consumed; the widget itself
                // stays hover-transparent for children).
                const RectF vt = v_thumb_rect();
                const RectF ht = h_thumb_rect();
                thumb_hovered_ =
                    (vt.w > 0.0f && vt.contains(ev.pos)) ||
                    (ht.w > 0.0f && ht.contains(ev.pos));
                return false;
            }
            if (dragging_v_) {
                const RectF vt = v_thumb_rect();
                const float travel = std::max(0.0f, r.h - vt.h);
                const float ms = std::max(0.0f, content_height_ - r.h);
                if (travel > 0.0f && ms > 0.0f) {
                    const float delta =
                        (ev.pos.y - drag_grab_.y) / travel * ms;
                    set_scroll_y(drag_start_scroll_ + delta);
                }
                return true;
            }
            // dragging_h_
            const RectF ht = h_thumb_rect();
            const float travel = std::max(0.0f, r.w - ht.w);
            const float ms = std::max(0.0f, content_width_ - r.w);
            if (travel > 0.0f && ms > 0.0f) {
                const float delta = (ev.pos.x - drag_grab_.x) / travel * ms;
                set_scroll_x(drag_start_scroll_ + delta);
            }
            return true;
        }
        case MouseEventType::Up: {
            if (dragging_v_ || dragging_h_) {
                dragging_v_ = dragging_h_ = false;
                return true;
            }
            return false;
        }
        case MouseEventType::Scroll: {
            // Shift+wheel: horizontal scrolling, mirroring the vertical
            // semantics (scroll_delta > 0 = toward the start = left/up,
            // < 0 = right/down). set_scroll_x clamps to
            // [0, content_width - bounds.w] and shifts the children.
            if (ev.mods & ModShift) {
                const float max_x = std::max(0.0f, content_width_ - r.w);
                if (max_x <= 0.0f) {
                    // Nothing to scroll horizontally: not consumed, and
                    // the vertical wheel path is deliberately skipped so a
                    // plain vertical list has no side effects here.
                    return false;
                }
                set_scroll_x(scroll_x_ - ev.scroll_delta * 40.0f);
                return true;
            }
            const float max_scroll = std::max(0.0f, content_height_ - r.h);
            if (max_scroll <= 0.0f) {
                // Content fits the viewport: nothing to scroll, but clear
                // any stale offset left over from an earlier layout (e.g.
                // the content shrank after scrolling) so the wheel is not
                // dead when the content/viewport changes again.
                set_scroll_y(0.0f);
                return false;
            }

            // set_scroll_y clamps and shifts the children by the applied
            // delta (single code path with thumb drags).
            set_scroll_y(scroll_ - ev.scroll_delta * 40.0f);
            return true;
        }
    }
    return false;
}

} // namespace mgui::widgets