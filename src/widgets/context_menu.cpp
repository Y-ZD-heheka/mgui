#include "mgui/widgets/context_menu.hpp"

#include <algorithm>
#include <utility>

namespace mgui::widgets {

namespace {

// Local copy of components.cpp's UTF-8 lead-byte helper: the popup size
// estimate bills codepoints (not bytes) so a CJK label is not measured
// several times too wide before the first draw.
int utf8_seq_len_local(unsigned char c) {
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    if ((c & 0xF8) == 0xF0) return 4;
    return 1;
}

// Widest label in per-codepoint pixels (Menu bar's pre-draw fallback model).
float estimate_widest(const std::vector<ContextMenu::Item>& items) {
    float widest = 0.0f;
    for (const auto& it : items) {
        float w = 0.0f;
        for (size_t i = 0; i < it.label.size();) {
            i += static_cast<size_t>(
                utf8_seq_len_local(static_cast<unsigned char>(it.label[i])));
            w += 8.0f;
        }
        widest = std::max(widest, w);
    }
    return widest;
}

Widget* top_widget(Widget* w) {
    while (w->parent) w = w->parent;
    return w;
}

// Safety margin kept between the capped popup panel and the client edge,
// and the row-list scroll step per wheel notch (same 40px as ScrollView).
constexpr float kSafeMargin = 8.0f;
constexpr float kWheelStep = 40.0f;

// Full row-list content height (top inset + item band + bottom padding).
float content_height(const std::vector<ContextMenu::Item>& items) {
    return static_cast<float>(items.size()) * ContextMenu::kItemHeight + 8.0f;
}

} // namespace

RectF ContextMenu::client_bounds() const {
    Widget* top = top_widget(const_cast<ContextMenu*>(this));
    return top->absolute_bounds();
}

void ContextMenu::layout_popup(Vec2 anchor) {
    if (items_.empty()) return;

    // Panel size: real text metrics once a frame has been drawn
    // (measured_widest_), per-codepoint estimate before that. Same +48/+8
    // paddings as MenuBar's dropdown so both forms measure alike.
    float widest = measured_widest_ >= 0.0f ? measured_widest_
                                            : estimate_widest(items_);
    menu_w_ = widest + 48.0f;
    // Height cap: the panel never grows taller than the client area (minus
    // a safety margin); the item overflow scrolls inside the popup (wheel /
    // keyboard), so every row stays visible and clickable. Short menus
    // (content <= cap) keep their historical geometry exactly.
    const float content_h = content_height(items_);
    float cap = content_h;
    const RectF client = client_bounds();
    if (client.h > 0.0f) {
        cap = std::max(0.0f, client.h - kSafeMargin);
    }
    menu_h_ = std::min(content_h, cap);

    // Clamp the anchor so the whole panel stays inside the client area
    // (never an unconditional "directly below the cursor" placement).
    float ox = anchor.x;
    float oy = anchor.y;
    if (client.w > 0.0f && client.h > 0.0f) {
        ox = (menu_w_ >= client.w)
                 ? client.x
                 : std::clamp(ox, client.x, client.right() - menu_w_);
        oy = (menu_h_ >= client.h)
                 ? client.y
                 : std::clamp(oy, client.y, client.bottom() - menu_h_);
    }
    origin_ = {ox, oy};

    // Stretch the widget over the whole client area: while open the menu is
    // the topmost overlay, so every pointer event routes through it and an
    // outside click can be detected without root-side cooperation.
    Vec2 off{0.0f, 0.0f};
    for (Widget* p = parent; p; p = p->parent) {
        off.x += p->bounds().x;
        off.y += p->bounds().y;
    }
    set_bounds(client.x - off.x, client.y - off.y, client.w, client.h);

    open_ = true;
    visible = true;
    // Keyboard highlight resets per open (MenuBar's convention): row 0, band
    // un-armed until arrow keys engage. The item list starts at the top.
    kb_nav_ = false;
    kb_row_ = 0;
    hover_row_ = static_cast<size_t>(-1);
    scroll_y_ = 0.0f;
    row_tweens_.assign(items_.size(), Tween{});

    // Take keyboard focus so Up/Down/Enter/Escape reach the menu through
    // WidgetRoot::dispatch_key (target = focused widget).
    if (auto* root = dynamic_cast<WidgetRoot*>(top_widget(this))) {
        root->set_focus(this);
    }
    request_invalidate();
}

void ContextMenu::open_at(Vec2 pos) { layout_popup(pos); }

void ContextMenu::close() {
    if (!open_) return;
    open_ = false;
    visible = false;
    kb_nav_ = false;
    kb_row_ = 0;
    hover_row_ = static_cast<size_t>(-1);
    scroll_y_ = 0.0f;
    // Focus must not linger on the hidden menu: drop it so the focus ring
    // and Tab traversal start from a clean state (same rule as Dialog's
    // escape path).
    if (auto* root = dynamic_cast<WidgetRoot*>(top_widget(this))) {
        if (root->focused_widget() == this) root->set_focus(nullptr);
    }
    request_invalidate();
}

int ContextMenu::row_at(Vec2 p) const {
    const RectF pb = popup_bounds();
    if (p.x < pb.x || p.x >= pb.right()) return -1;
    // The capped panel is the hit region: points below it (inside the
    // client but past the panel bottom) are not rows. For short menus the
    // bounds equal the panel and the rel/index checks below already reject
    // them, so this guard only changes capped-menu behaviour.
    if (p.y < pb.y || p.y >= pb.bottom()) return -1;
    // Hit mapping runs through the scroll offset: the row under the cursor
    // is the one drawn at p.y (rows move by -scroll_y_).
    const float rel = p.y - (pb.y + row_inset_) + scroll_y_;
    if (rel < 0.0f) return -1;
    const size_t index = static_cast<size_t>(rel / kItemHeight);
    if (index >= items_.size()) return -1;
    return static_cast<int>(index);
}

float ContextMenu::max_scroll() const {
    return std::max(0.0f, content_height(items_) - menu_h_);
}

void ContextMenu::clamp_scroll() {
    scroll_y_ = std::clamp(scroll_y_, 0.0f, max_scroll());
}

void ContextMenu::ensure_row_visible(size_t index) {
    const float max_scroll = this->max_scroll();
    if (max_scroll <= 0.0f || menu_h_ <= 0.0f) {
        scroll_y_ = 0.0f; // short menu (or no panel): nothing to scroll
        return;
    }
    // Item `index` sits at row_inset_ + index*itemH - scroll_y_ relative to
    // the panel top; shift just enough to bring it fully into view, then
    // clamp into the travel range.
    const float row_top =
        row_inset_ + static_cast<float>(index) * kItemHeight - scroll_y_;
    const float row_bot = row_top + kItemHeight;
    if (row_top < 0.0f) {
        scroll_y_ += row_top;
    } else if (row_bot > menu_h_) {
        scroll_y_ += row_bot - menu_h_;
    }
    scroll_y_ = std::clamp(scroll_y_, 0.0f, max_scroll);
}

bool ContextMenu::activate_row(size_t index) {
    if (index >= items_.size() || !items_[index].enabled) return false;
    // Close first, then run the action: an action that opens a dialog must
    // not see a live menu behind it (same order as MenuBar's mouse/keyboard
    // activation paths).
    auto action = items_[index].action;
    close();
    if (action) action();
    return true;
}

bool ContextMenu::on_mouse(const MouseEvent& ev) {
    if (!open_) {
        // Normally unreachable through the root (the widget is hidden while
        // closed); kept so a host that forwards right-button Down through
        // the tree still opens the menu.
        if (ev.type == MouseEventType::Down &&
            ev.button == MouseButton::Right) {
            open_at(ev.pos);
            return true;
        }
        return false;
    }
    switch (ev.type) {
        case MouseEventType::Down:
            if (ev.button == MouseButton::Right) {
                // Right-click again: reposition at the new cursor point.
                layout_popup(ev.pos);
                return true;
            }
            if (ev.button != MouseButton::Left) return false;
            if (!popup_bounds().contains(ev.pos)) {
                // Outside the popup: close (the click is swallowed so it
                // does not reach the widgets behind, standard menu rule).
                close();
                return true;
            }
            {
                const int row = row_at(ev.pos);
                if (row < 0) return true; // panel padding: consume, no change
                if (!items_[static_cast<size_t>(row)].enabled) {
                    return true; // disabled row: consume, menu stays open
                }
                return activate_row(static_cast<size_t>(row));
            }
        case MouseEventType::Move: {
            // Moves never close the menu: the cursor has to cross the gap
            // between the anchor point and the popup to reach a row (the
            // ebd40d2 rule for ComboBox/MenuBar dropdowns, applied here by
            // construction -- the open menu covers the whole client area,
            // so "outside" moves only clear the hover row).
            const int row = row_at(ev.pos);
            hover_row_ = (row >= 0) ? static_cast<size_t>(row)
                                    : static_cast<size_t>(-1);
            return true;
        }
        case MouseEventType::Scroll: {
            // Wheel over the popup panel scrolls the item list (same
            // 40px/notch and sign convention as ScrollView: positive delta
            // scrolls up). Outside the panel, or a short menu with nothing
            // to scroll, the event keeps bubbling untouched.
            const RectF pb = popup_bounds();
            if (!pb.contains(ev.pos)) return false;
            const float max_scroll = this->max_scroll();
            if (max_scroll <= 0.0f) return false;
            scroll_y_ = std::clamp(scroll_y_ - ev.scroll_delta * kWheelStep,
                                   0.0f, max_scroll);
            request_invalidate();
            return true;
        }
        default:
            // Up and non-Left/Right buttons are ignored.
            return false;
    }
}

bool ContextMenu::on_key(const KeyEvent& ev) {
    if (!enabled || !ev.down || !open_) return false;
    switch (ev.key) {
        case Key::Down:
            kb_nav_ = true;
            if (kb_row_ + 1 < items_.size()) ++kb_row_;
            // Keep the highlighted row inside the (capped) panel: long
            // menus scroll so the band never leaves the visible area.
            ensure_row_visible(kb_row_);
            request_invalidate();
            return true;
        case Key::Up:
            kb_nav_ = true;
            if (kb_row_ > 0) --kb_row_;
            ensure_row_visible(kb_row_);
            request_invalidate();
            return true;
        case Key::Enter:
        case Key::Space:
            return activate_row(highlighted());
        case Key::Escape:
            close();
            return true;
        default:
            return false;
    }
}

void ContextMenu::on_update(float dt) {
    if (row_tweens_.size() != items_.size()) {
        row_tweens_.assign(items_.size(), Tween{});
    }
    if (!open_) {
        // A closed menu receives no mouse events: drop any stale row hover
        // so reopening does not flash the previous highlight.
        hover_row_ = static_cast<size_t>(-1);
    }
    const float ms = root_motion_scale();
    for (size_t i = 0; i < row_tweens_.size(); ++i) {
        row_tweens_[i].speed = 14.0f * ms;
        row_tweens_[i].target = (open_ && i == hover_row_) ? 1.0f : 0.0f;
        row_tweens_[i].update(dt);
    }
}

bool ContextMenu::is_animating() const {
    for (const auto& t : row_tweens_) {
        if (!t.settled()) return true;
    }
    return false;
}

void ContextMenu::draw(render::RenderContext& rc, const Theme& theme) {
    if (!open_ || items_.empty()) return;

    // Refresh the real metrics and re-clamp: the first open placed the
    // panel with the pre-draw estimate, the first frame may need to nudge
    // it back inside the client area. The height cap mirrors layout_popup
    // (real metrics can change the panel size).
    measured_widest_ = 0.0f;
    for (const auto& it : items_) {
        measured_widest_ = std::max(measured_widest_, rc.text_width(it.label));
    }
    const float new_w = measured_widest_ + 48.0f;
    const float content_h = content_height(items_);
    float new_h = content_h;
    const RectF client = client_bounds();
    if (client.h > 0.0f) {
        new_h = std::min(content_h, std::max(0.0f, client.h - kSafeMargin));
    }
    if (new_w != menu_w_ || new_h != menu_h_) {
        menu_w_ = new_w;
        menu_h_ = new_h;
        if (client.w > 0.0f && client.h > 0.0f) {
            origin_.x = (menu_w_ >= client.w)
                            ? client.x
                            : std::clamp(origin_.x, client.x,
                                         client.right() - menu_w_);
            origin_.y = (menu_h_ >= client.h)
                            ? client.y
                            : std::clamp(origin_.y, client.y,
                                         client.bottom() - menu_h_);
        }
        // The travel range may have changed with the panel size.
        clamp_scroll();
    }

    const RectF r = popup_bounds();
    row_inset_ = theme.spacing_tiny;
    // Popup panel: shadow stack + subtle vertical gradient + border, the
    // same visual language as MenuBar's dropdown.
    emit_shadow(rc, r, theme, theme.radius_small);
    rc.gradient_rect(r.x, r.y, r.w, r.h, theme.panel,
                     lerp_color(theme.panel, theme.background, 0.3f),
                     render::GradientDir::Vertical, theme.radius_small);
    Widget::draw_outline(rc, r, theme.panel_border, theme.border_width);

    // Items scroll inside the panel: clip to it and offset by scroll_y_, so
    // only the visible band of a long menu is painted.
    rc.push_clip(r.x, r.y, r.w, r.h);
    for (size_t i = 0; i < items_.size(); ++i) {
        const float y =
            r.y + row_inset_ + static_cast<float>(i) * kItemHeight - scroll_y_;
        if (y + kItemHeight <= r.y || y >= r.bottom()) continue;
        // Keyboard highlight (Up/Down while open): solid menu_hover band,
        // only once arrow keys engaged so mouse-only frames stay identical.
        if (kb_nav_ && i == kb_row_) {
            rc.solid_rect(r.x + 2.0f, y, r.w - 4.0f, kItemHeight,
                          theme.menu_hover, theme.radius_tiny);
        }
        // Row hover: full-row menu_hover rect fading in via the tween.
        if (row_tweens_[i].value > 0.001f) {
            render::Color hover_bg =
                lerp_color(theme.panel, theme.menu_hover, row_tweens_[i].value);
            rc.solid_rect(r.x + 2.0f, y, r.w - 4.0f, kItemHeight, hover_bg,
                          theme.radius_tiny);
        }
        // Disabled rows render the label grayed out (disabled_text_mix).
        const render::Color label_color =
            items_[i].enabled ? theme.text : disabled_blend(theme, theme.text);
        const float baseline =
            y + kItemHeight * 0.5f + theme.font_size * 0.35f;
        rc.text(items_[i].label, r.x + 16.0f, baseline, label_color);
    }
    rc.pop_clip();
}

} // namespace mgui::widgets