// Retained widget tree with immediate-mode drawing.
//
// Threading: the widget tree is owned by the UI thread only. Events are
// dispatched there; drawing emits quads into the frame consumed by the
// render thread. Widgets may run animations (see Tween) that keep the
// application rendering via the dirty/animation mechanism.
#pragma once

#include "mgui/core/event.hpp"
#include "mgui/core/rect.hpp"
#include "mgui/render/render_context.hpp"
#include "mgui/widgets/theme.hpp"

#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace mgui::widgets {

class ContextMenu; // forward declaration: set_context_menu takes a raw pointer

enum class CursorHint : uint8_t {
    Arrow = 0,
    Hand = 1,
    IBeam = 2,
    ResizeEW = 3, // horizontal resize (e.g. SplitPane vertical handle)
    ResizeNS = 4, // vertical resize (e.g. SplitPane horizontal handle)
};

// Frame-rate independent exponential smoothing toward a target.
struct Tween {
    float value = 0;
    float target = 0;
    float speed = 14.0f; // higher = snappier; <= 0 snaps instantly

    void update(float dt) {
        if (value == target) return;
        if (speed <= 0.0f) {
            // Theme motion_scale == 0: all transitions complete instantly.
            value = target;
            return;
        }
        value += (target - value) * (1.0f - expf(-speed * dt));
        if (fabsf(value - target) < 0.001f) value = target;
    }

    bool settled() const { return value == target; }
    void set(float v) { value = v; target = v; }
};

class Widget {
public:
    Widget() = default;
    virtual ~Widget() = default;

    Widget(const Widget&) = delete;
    Widget& operator=(const Widget&) = delete;

    // ---- Tree ----
    // Record of one structural change that SHIFTS child indices
    // (insert_child / remove_child / raise_child / lower_child), expressed
    // as a children() index. Plain appends (add_child/add_owned) are NOT
    // logged: they never shift existing indices, and logging them would
    // fight caches the app pre-configures by index (FlowLayout's
    // set_child_width, SplitPane's set_stretch) before the next layout.
    // Containers with per-child POSITIONAL caches (GridLayout's
    // placements_, FlowLayout's child_ws_, SplitPane's sizes_ /
    // min_extents_ / stretches_ / collapsible_) replay child_ops_ in their
    // layout pass so the caches stay aligned with children(); containers
    // with POINTER caches (DockPanel's docks_/extents_, AnchorLayout's
    // anchors_, FormLayout's rows_) prune dead entries by identity
    // instead. Widget::draw clears the log for widgets that never consume
    // it.
    struct ChildOp {
        enum Kind : uint8_t {
            Inserted, // a new child took `index` (cache gets an unset entry)
            Erased,   // the child at `index` was removed (cache entry goes)
            Moved,    // z-order change: the child moved index -> `to`
        };
        Kind kind;
        size_t index; // Inserted/Erased: children() position; Moved: source
        size_t to = 0; // Moved: target position (final index after the move)
    };

    template <typename T, typename... Args>
    T* add_child(Args&&... args) {
        auto w = std::make_unique<T>(std::forward<Args>(args)...);
        T* raw = w.get();
        raw->parent = this;
        children_.push_back(std::move(w));
        on_child_added(raw);
        return raw;
    }

    // Takes ownership of an already-constructed widget.
    Widget* add_owned(std::unique_ptr<Widget> w) {
        Widget* raw = w.get();
        raw->parent = this;
        children_.push_back(std::move(w));
        on_child_added(raw);
        return raw;
    }

    // Inserts an owned widget at `index` (clamped to [0, children().size()]).
    // Returns the inserted widget, or nullptr for an empty ownership.
    // Fires on_child_added like add_owned.
    Widget* insert_child(size_t index, std::unique_ptr<Widget> w);

    // Removes the child at `index` and transfers its ownership to the
    // caller (nullptr when the index is out of range). The removed widget
    // is detached (parent == nullptr) before on_child_removed fires; any
    // root-level references to it or to widgets inside its subtree
    // (focus/hover/capture/modal/tooltip) are dropped via
    // WidgetRoot::forget_widget. The log entry lets the layout containers'
    // positional caches shift in lockstep (see ChildOp).
    std::unique_ptr<Widget> remove_child(size_t index);

    // Pointer overload: removes `child` when it is a direct child,
    // otherwise returns nullptr without touching the tree.
    std::unique_ptr<Widget> remove_child(Widget* child);

    // ---- Z-order ----
    // Draw and hit-test order follow children() order: later entries draw
    // on top and win hit tests (find_at walks children_ in reverse).
    // raise_child moves `child` to the top, lower_child to the bottom;
    // both are no-ops when `child` is not a direct child or already sits
    // at the target end. The move is logged as erase+insert so positional
    // caches (SplitPane sizes_, ...) follow the new order.
    void raise_child(Widget* child);
    void lower_child(Widget* child);

    const std::vector<std::unique_ptr<Widget>>& children() const {
        return children_;
    }
    Widget* parent = nullptr;

    // ---- Geometry (local coordinates, relative to parent) ----
    void set_bounds(float x, float y, float w, float h) {
        bounds_ = RectF(x, y, w, h);
    }
    const RectF& bounds() const { return bounds_; }
    RectF& bounds() { return bounds_; }

    RectF absolute_bounds() const;
    bool hit_test(Vec2 point_abs) const;

    // ---- State ----
    bool visible = true;
    bool enabled = true;
    bool focusable = false;
    bool hovered = false;  // maintained by the root on mouse moves
    bool focused = false;  // maintained by the root
    // Overlay widgets (popups, menus, dialogs) are drawn above everything
    // else and receive hit tests first; their bounds are not clipped by
    // ancestors.
    bool overlay = false;
    // Hover text shown by the root after a short dwell.
    std::string tooltip;
    std::string id;

    void set_id(std::string s) { id = std::move(s); }
    const std::string& get_id() const { return id; }

    // Called when the widget (or a descendant) needs a new frame.
    std::function<void()> invalidate;

    void request_invalidate();

    // ---- Drawing ----
    // Emits draw commands; default implementation draws children.
    virtual void draw(render::RenderContext& rc, const Theme& theme);

    // ---- Animation ----
    // Called every rendered frame with delta time; default: no-op.
    virtual void on_update(float dt);
    // True while any animation is in flight (keeps lazy rendering ticking).
    virtual bool is_animating() const;

    // ---- Events (absolute client coordinates). Return true if handled. ----
    virtual bool on_mouse(const MouseEvent& ev);
    virtual bool on_key(const KeyEvent& ev);
    virtual bool on_char(uint32_t codepoint);

    // ---- Structural changes ----
    // Fired after add_child/add_owned appended `child` to this widget.
    // Containers that lay out their children override it to mark their
    // cached layout invalid, so the next layout pass (e.g. the
    // relayout_if_needed inside draw) picks the new child up even when the
    // container's own bounds did not change. Default: no-op.
    virtual void on_child_added(Widget* child) { (void)child; }

    // Fired by remove_child after the child was erased from children_,
    // detached (parent == nullptr) and logged in child_ops_. The widget is
    // still alive (its ownership was transferred to the caller). Default:
    // no-op. Containers with positional caches do not need to override
    // this -- their layout passes replay child_ops_ -- but applications
    // and future containers can hook it for cleanup.
    virtual void on_child_removed(Widget* child) { (void)child; }

    // ---- Context menu ----
    // Attaches a ContextMenu (raw, non-owning pointer; the menu stays owned
    // by the widget tree, typically a child of the root) to this widget.
    // WidgetRoot::dispatch_mouse routes a right-button Down here (or to the
    // nearest ancestor with one attached, walking up from the hit widget)
    // to ContextMenu::open_at and consumes the event; without an attached
    // menu the event bubbles as before. nullptr detaches.
    void set_context_menu(ContextMenu* menu) { context_menu_ = menu; }
    ContextMenu* context_menu() const { return context_menu_; }

    // ---- Cursor ----
    virtual CursorHint cursor_hint() const { return CursorHint::Arrow; }

    // ---- Diagnostics ----
    virtual std::string class_name() const { return "Widget"; }

    // Deepest topmost interactive widget at an absolute client point.
    Widget* find_at(Vec2 point_abs) const;

    // Pre-order descendant traversal.
    void for_each_descendant(const std::function<void(Widget&)>& fn) const;

    // Debug: draw an outline around this widget's bounds.
    bool debug_bounds = false;

protected:
    void draw_children(render::RenderContext& rc, const Theme& theme);

    // Draws a 1-bit-per-side outline around an absolute rect.
    static void draw_outline(render::RenderContext& rc, const RectF& r,
                             render::Color color, float thickness = 1.0f);

    // Keyboard focus indicator: a focus_ring-colored stroke ring drawn around
    // the absolute bounds, expanded by theme.focus_ring_width on each side.
    // Emitted as edge bars (the renderer has no hollow-SDF primitive); the
    // ring is drawn AFTER children so widget content never covers it.
    static void draw_focus_ring(render::RenderContext& rc, const RectF& r,
                                const Theme& theme);

    // Motion scale of the owning WidgetRoot (1.0 when detached). Widgets
    // multiply their Tween speeds by it; the root walks the parent chain once
    // per frame per widget, which is cheap for realistic tree sizes.
    float root_motion_scale() const;

    RectF bounds_;
    std::vector<std::unique_ptr<Widget>> children_;
    ContextMenu* context_menu_ = nullptr;
    // Ordered structural-change log (see ChildOp). Consumed (replayed and
    // cleared) by the layout containers' passes in layouts.cpp; Widget::draw
    // clears it for widgets that never consume it.
    std::vector<ChildOp> child_ops_;
};

// Root-level event dispatch: finds the target widget, updates hover/focus,
// and bubbles unhandled events up the chain.
class WidgetRoot : public Widget {
public:
    // Multiplies every widget Tween speed (wired from Theme::motion_scale by
    // the application; 0 = instant transitions).
    float motion_scale = 1.0f;

    // Returns true if the event was consumed by some widget.
    bool dispatch_mouse(const MouseEvent& ev);
    bool dispatch_key(const KeyEvent& ev);
    bool dispatch_char(uint32_t codepoint);

    // Layout/animation pass for the whole tree.
    void update(float dt);
    bool any_animating() const;

    // Draws the full tree (called by the application each rendered frame).
    void draw_tree(render::RenderContext& rc, const Theme& theme,
                   bool debug_bounds);

    // Text dump of the tree for debugging.
    std::string dump_tree() const;

    Widget* focused_widget() const { return focused_; }
    void set_focus(Widget* w);

    // Widget currently under the mouse (nullptr when outside the tree).
    Widget* hovered_widget() const { return hovered_; }

    // Tab focus traversal (appended): moves focus to the next/previous
    // focusable widget in pre-order, wrapping around. With a modal open the
    // traversal is confined to the modal subtree (matching dispatch_key's
    // modal routing). Returns false when nothing focusable exists.
    bool move_focus(bool backward);

    // Consumes Key::Tab only (Shift+Tab traverses backward); every other key
    // returns false so existing bubbling is untouched.
    bool on_key(const KeyEvent& ev) override;

    // ---- Modal dialogs ----
    // While a modal is open, mouse events outside its subtree are consumed
    // and keyboard events route to it.
    void open_modal(Widget* modal);
    void close_modal();
    Widget* modal() const { return modal_; }

    // ---- Tooltips ----
    // The widget whose tooltip is currently shown (set by update() after a
    // hover dwell), plus the cursor position it anchors to.
    const Widget* tooltip_widget() const { return tooltip_shown_; }
    Vec2 tooltip_position() const { return last_mouse_; }

    // Overlay-first interactive lookup: popups/menus/dialogs win over the
    // regular tree.
    Widget* find_interactive(Vec2 point_abs) const;

    std::string class_name() const override { return "WidgetRoot"; }

    // Cursor hint of the widget under the mouse (for SetCursor).
    CursorHint cursor_hint_at(const Vec2& pos) const;

    // Drops every root-level raw reference to `w` or to a widget inside
    // `w`'s subtree: focus, hover, mouse capture, modal and tooltip state.
    // Called by Widget::remove_child so a removed widget (and everything
    // below it) can never be reached through the root afterwards; a
    // dangling focused_ would otherwise keep receiving key events.
    void forget_widget(Widget* w);

private:
    Widget* hovered_ = nullptr;
    Widget* focused_ = nullptr;
    Widget* capture_ = nullptr; // mouse capture during a drag
    Widget* modal_ = nullptr;

    // Tooltip dwell tracking.
    Widget* tooltip_candidate_ = nullptr;
    Widget* tooltip_shown_ = nullptr;
    float tooltip_dwell_ = 0.0f;
    Vec2 last_mouse_;
};

} // namespace mgui::widgets