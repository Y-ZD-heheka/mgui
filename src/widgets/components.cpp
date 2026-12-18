#include "mgui/widgets/components.hpp"

#include <windows.h>

#include <algorithm>
#include <cstring>

namespace mgui::widgets {

namespace {

// ---- UTF-8 helpers ----

std::string encode_utf8(uint32_t cp) {
    std::string out;
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
    return out;
}

int utf8_seq_len(unsigned char c) {
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    if ((c & 0xF8) == 0xF0) return 4;
    return 1;
}

std::string utf16_to_utf8(const wchar_t* w) {
    std::string out;
    for (const wchar_t* p = w; *p; ++p) {
        uint32_t cp = 0;
        if (*p >= 0xD800 && *p <= 0xDBFF && p[1] >= 0xDC00 && p[1] <= 0xDFFF) {
            cp = 0x10000 + ((*p - 0xD800) << 10) + (p[1] - 0xDC00);
            ++p;
        } else {
            cp = static_cast<uint32_t>(*p);
        }
        out += encode_utf8(cp);
    }
    return out;
}

std::wstring utf8_to_utf16(const std::string& s) {
    std::wstring out;
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        uint32_t cp = 0;
        int extra;
        if (c < 0x80) { cp = c; extra = 0; }
        else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
        else { ++i; continue; }
        for (int k = 1; k <= extra && i + static_cast<size_t>(k) < s.size(); ++k) {
            cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
        }
        i += static_cast<size_t>(extra) + 1;
        if (cp < 0x10000) {
            out.push_back(static_cast<wchar_t>(cp));
        } else {
            cp -= 0x10000;
            out.push_back(static_cast<wchar_t>(0xD800 + (cp >> 10)));
            out.push_back(static_cast<wchar_t>(0xDC00 + (cp & 0x3F)));
        }
    }
    return out;
}

std::string clipboard_get_text() {
    if (!OpenClipboard(nullptr)) return {};
    std::string out;
    if (HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
        const wchar_t* w = static_cast<const wchar_t*>(GlobalLock(data));
        if (w) {
            out = utf16_to_utf8(w);
            GlobalUnlock(data);
        }
    }
    CloseClipboard();
    return out;
}

void clipboard_set_text(const std::string& utf8) {
    if (!OpenClipboard(nullptr)) return;
    EmptyClipboard();
    std::wstring w = utf8_to_utf16(utf8);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, (w.size() + 1) * sizeof(wchar_t));
    if (mem) {
        wchar_t* dst = static_cast<wchar_t*>(GlobalLock(mem));
        if (dst) {
            std::memcpy(dst, w.c_str(), (w.size() + 1) * sizeof(wchar_t));
            GlobalUnlock(mem);
            SetClipboardData(CF_UNICODETEXT, mem);
        }
    }
    CloseClipboard();
}

Widget* top_of(Widget* w) {
    while (w->parent) w = w->parent;
    return w;
}

// ---- Popup placement helpers ----
//
// ComboBox / MenuBar dropdowns hang below their anchor unconditionally, so
// near the window bottom/right edge they used to extend past the client area
// (mouse events carry client coordinates only): the overflowing rows were
// neither visible nor clickable. These helpers apply the same rule as
// ContextMenu::layout_popup -- clamp into the root client area.

// Absolute bounds of the topmost widget: the client area popups clamp into.
RectF root_client(Widget* w) { return top_of(w)->absolute_bounds(); }

// Sum of the bounds along the parent chain above `w` (excluding w itself):
// the absolute position of w's own bounds origin. Same conversion ContextMenu
// uses when it set_bounds()s in absolute coordinates.
Vec2 chain_offset(Widget* w) {
    Vec2 off{0.0f, 0.0f};
    for (Widget* p = w->parent; p; p = p->parent) {
        off.x += p->bounds().x;
        off.y += p->bounds().y;
    }
    return off;
}

// Safety margin kept between a capped popup panel and the client edge, and
// the row-list scroll step per wheel notch (same 40px as ScrollView).
constexpr float kSafeMargin = 8.0f;
constexpr float kWheelStep = 40.0f;

// Clamp a desired absolute popup rect (hanging `gap` below `anchor`) into the
// client area. Vertical: when it does not fit below the anchor and there is
// room above it (same gap), flip above; otherwise shift inside (pinned to the
// client top when it is taller than the client -- the callers then cap the
// panel height to the client area and the overflow scrolls inside the popup,
// so every row stays reachable).
// Horizontal: always clamped inside; a popup at least as wide as the client
// pins to the client left (ContextMenu's rule).
RectF clamp_popup_rect(RectF want, const RectF& anchor, const RectF& client,
                       float gap) {
    if (client.w <= 0.0f || client.h <= 0.0f) return want;
    float x = (want.w >= client.w)
                  ? client.x
                  : std::clamp(want.x, client.x, client.right() - want.w);
    float y = want.y;
    if (y + want.h > client.bottom()) {
        const float room_above = anchor.y - client.y - gap;
        if (room_above >= want.h) {
            y = anchor.y - gap - want.h; // flip above the anchor
        } else {
            y = (want.h >= client.h) ? client.y : client.bottom() - want.h;
        }
    }
    return RectF{x, y, want.w, want.h};
}

// Place a child popup at the desired absolute rect, converting back to the
// parent-relative coordinates set_bounds() expects.
void place_popup_absolute(Widget* popup, const RectF& abs_rect) {
    const Vec2 off = chain_offset(popup);
    popup->set_bounds(abs_rect.x - off.x, abs_rect.y - off.y, abs_rect.w,
                      abs_rect.h);
}

} // namespace

// ---------------------------------------------------------------------------
// Separator
// ---------------------------------------------------------------------------

void Separator::draw(render::RenderContext& rc, const Theme& theme) {
    RectF r = absolute_bounds();
    if (dir_ == Dir::Horizontal) {
        rc.solid_rect(r.x, r.center_y() - 0.5f, r.w, 1.0f, theme.panel_border);
    } else {
        rc.solid_rect(r.center_x() - 0.5f, r.y, 1.0f, r.h, theme.panel_border);
    }
    Widget::draw(rc, theme);
}

// ---------------------------------------------------------------------------
// TextBox
// ---------------------------------------------------------------------------

TextBox::TextBox(std::string placeholder,
                 std::function<void(const std::string&)> on_change)
    : placeholder_(std::move(placeholder)), on_change_(std::move(on_change)) {
    focusable = true;
    rebuild_offsets();
}

void TextBox::rebuild_offsets() {
    offsets_.clear();
    offsets_.push_back(0);
    size_t i = 0;
    while (i < text_.size()) {
        i += static_cast<size_t>(
            utf8_seq_len(static_cast<unsigned char>(text_[i])));
        offsets_.push_back(std::min(i, text_.size()));
    }
    if (offsets_.size() < 2) offsets_.push_back(text_.size());
    // Cache layout: slot 0 holds the text-origin offset (theme.padding_small,
    // captured during draw so the hit path can use it without theme
    // access), slot i + 1 the width of the prefix ending at codepoint i.
    prefix_widths_.assign(cp_count() + 2, 0.0f);
    prefix_widths_valid_ = false;
}

size_t TextBox::byte_of(size_t cp_index) const {
    if (cp_index >= offsets_.size() - 1) return text_.size();
    return offsets_[cp_index];
}

size_t TextBox::cp_at_byte(size_t b) const {
    size_t lo = 0;
    size_t hi = offsets_.size() - 1;
    while (lo + 1 < hi) {
        size_t mid = (lo + hi) / 2;
        if (offsets_[mid] <= b) lo = mid;
        else hi = mid;
    }
    return lo;
}

size_t TextBox::cp_count() const { return offsets_.size() - 1; }

void TextBox::set_text(std::string t, bool notify) {
    text_ = std::move(t);
    rebuild_offsets();
    caret_ = cp_count();
    sel_anchor_ = caret_;
    request_invalidate();
    if (notify && on_change_) on_change_(text_);
}

std::string TextBox::selected_text() const {
    size_t a = std::min(sel_anchor_, caret_);
    size_t b = std::max(sel_anchor_, caret_);
    return text_.substr(byte_of(a), byte_of(b) - byte_of(a));
}

void TextBox::push_undo() {
    undo_stack_.emplace_back(text_, caret_);
}

void TextBox::undo() {
    if (undo_stack_.empty()) return;
    std::pair<std::string, size_t> snap = std::move(undo_stack_.back());
    undo_stack_.pop_back();
    text_ = std::move(snap.first);
    caret_ = snap.second;
    sel_anchor_ = caret_; // undo clears any selection
    rebuild_offsets();
    request_invalidate();
    if (on_change_) on_change_(text_);
}

void TextBox::replace_selection(const std::string& utf8) {
    // Every caller here is a text-mutating edit (char input, paste, cut,
    // Backspace/Delete over a selection): snapshot for Ctrl+Z first.
    push_undo();
    size_t a = std::min(sel_anchor_, caret_);
    size_t b = std::max(sel_anchor_, caret_);
    text_.replace(byte_of(a), byte_of(b) - byte_of(a), utf8);
    size_t inserted = 0;
    for (size_t i = 0; i < utf8.size();) {
        i += static_cast<size_t>(utf8_seq_len(static_cast<unsigned char>(utf8[i])));
        ++inserted;
    }
    caret_ = a + inserted;
    sel_anchor_ = caret_;
    rebuild_offsets();
    request_invalidate();
    if (on_change_) on_change_(text_);
}

void TextBox::copy_selection() {
    if (has_selection()) clipboard_set_text(selected_text());
}

void TextBox::paste() {
    std::string clip = clipboard_get_text();
    if (!clip.empty()) replace_selection(clip);
}

// Width of the text prefix ending at codepoint `cp`, measured once per draw.
float TextBox::prefix_width(size_t cp) const {
    const size_t slot = cp + 1; // slot 0 holds the padding, not a width
    if (slot >= prefix_widths_.size()) return 0.0f;
    return prefix_widths_[slot];
}

void TextBox::measure_prefixes(render::RenderContext& rc) const {
    if (prefix_widths_valid_) return;
    for (size_t i = 0; i <= cp_count(); ++i) {
        prefix_widths_[i + 1] = rc.text_width(text_.substr(0, byte_of(i)));
    }
    prefix_widths_valid_ = true;
}

void TextBox::draw(render::RenderContext& rc, const Theme& theme) {
    RectF r = absolute_bounds();
    render::Color bg = focused ? theme.control_hover : theme.control_bg;
    if (!enabled) bg = disabled_blend(theme, bg);
    rc.solid_rect(r.x, r.y, r.w, r.h, bg, theme.radius_small);
    // Focus indication is the unified focus ring (Widget::draw); the border
    // itself stays panel-colored (E3).
    Widget::draw_outline(rc, r, theme.panel_border, theme.border_width);

    const float pad = theme.padding_small;
    // Keep the hit path in sync with the theme: slot 0 caches the text
    // origin offset for on_mouse (which has no theme access). The prefix
    // widths themselves stay relative to the origin, so they survive bounds
    // changes; only this one theme value needs the draw-time capture.
    if (prefix_widths_.size() != cp_count() + 2) {
        prefix_widths_.assign(cp_count() + 2, 0.0f);
        prefix_widths_valid_ = false;
    }
    prefix_widths_[0] = pad;
    measure_prefixes(rc);
    const float baseline = r.center_y() + theme.font_size * 0.35f;
    const float text_x = r.x + pad;

    // Selection highlight behind the text.
    if (has_selection()) {
        size_t a = std::min(sel_anchor_, caret_);
        size_t b = std::max(sel_anchor_, caret_);
        float xa = text_x + prefix_width(a);
        float xb = text_x + prefix_width(b);
        rc.solid_rect(xa, r.y + 2.0f, std::max(1.0f, xb - xa), r.h - 4.0f,
                      theme.selection_bg);
    }

    if (text_.empty() && !focused) {
        rc.text(placeholder_, text_x, baseline, theme.text_dim);
    } else {
        rc.push_clip(r.x + pad, r.y, std::max(1.0f, r.w - 2 * pad), r.h);
        rc.text(text_, text_x, baseline, enabled ? theme.text : theme.text_dim);
        rc.pop_clip();
    }

    if (focused && caret_on_) {
        float cx = text_x + prefix_width(caret_);
        rc.solid_rect(cx, r.y + 4.0f, 1.5f, r.h - 8.0f, theme.caret);
    }

    Widget::draw(rc, theme);
}

bool TextBox::on_mouse(const MouseEvent& ev) {
    if (ev.type != MouseEventType::Down) return false;
    RectF r = absolute_bounds();
    // The caret hit test measures from the same origin the text is drawn
    // at: slot 0 caches theme.padding_small during draw (the hit path has
    // no theme access -- same capture pattern as the popups' row insets).
    // Before the first measurement fall back to the historical 8px origin.
    const bool measured = prefix_widths_valid_ &&
                          prefix_widths_.size() == cp_count() + 2;
    const float text_x = r.x + (measured ? prefix_widths_[0] : 8.0f);
    float x = ev.pos.x - text_x;
    size_t cp = 0;
    for (size_t i = 0; i <= cp_count(); ++i) {
        if (prefix_width(i) <= x) cp = i;
    }
    caret_ = cp;
    sel_anchor_ = cp;
    request_invalidate();
    return true;
}

bool TextBox::on_key(const KeyEvent& ev) {
    // Disabled guards: the root skips disabled widgets when bubbling, but a
    // direct call must stay inert too (matches SpinBox::on_key's guard).
    if (!enabled || !ev.down) return false;
    const bool ctrl = (ev.mods & ModCtrl) != 0;
    const bool shift = (ev.mods & ModShift) != 0;

    if (ctrl && ev.key == Key::A) {
        sel_anchor_ = 0;
        caret_ = cp_count();
        request_invalidate();
        return true;
    }
    if (ctrl && ev.key == Key::C) {
        copy_selection();
        return true;
    }
    if (ctrl && ev.key == Key::V) {
        paste();
        return true;
    }
    if (ctrl && ev.key == Key::X) {
        // Cut: with a selection, write it to the clipboard (same CF_UNICODETEXT
        // path copy_selection uses) then delete it -- replace_selection("")
        // leaves the caret at the deletion point with no selection. Without a
        // selection this is a no-op: no clipboard write, no text change.
        if (has_selection()) {
            clipboard_set_text(selected_text());
            replace_selection("");
        }
        return true;
    }
    if (ctrl && ev.key == Key::Z) {
        // Undo: pops the newest pre-edit snapshot, restoring text/caret and
        // clearing the selection. Empty stack is a no-op (key still
        // consumed). No redo: edits after an undo push onto the remaining
        // stack, keeping the history linear.
        undo();
        return true;
    }

    switch (ev.key) {
        case Key::Left:
            caret_ = caret_ > 0 ? caret_ - 1 : 0;
            if (!shift) sel_anchor_ = caret_;
            request_invalidate();
            return true;
        case Key::Right:
            caret_ = caret_ < cp_count() ? caret_ + 1 : cp_count();
            if (!shift) sel_anchor_ = caret_;
            request_invalidate();
            return true;
        case Key::Home:
            caret_ = 0;
            if (!shift) sel_anchor_ = 0;
            request_invalidate();
            return true;
        case Key::End:
            caret_ = cp_count();
            if (!shift) sel_anchor_ = caret_;
            request_invalidate();
            return true;
        case Key::Backspace: {
            if (has_selection()) {
                replace_selection("");
                return true;
            }
            if (caret_ > 0) {
                push_undo();
                size_t b = byte_of(caret_ - 1);
                text_.erase(b, byte_of(caret_) - b);
                caret_--;
                sel_anchor_ = caret_;
                rebuild_offsets();
                request_invalidate();
                if (on_change_) on_change_(text_);
            }
            return true;
        }
        case Key::Delete: {
            if (has_selection()) {
                replace_selection("");
                return true;
            }
            if (caret_ < cp_count()) {
                push_undo();
                size_t b = byte_of(caret_);
                size_t e = (caret_ + 1 < cp_count()) ? byte_of(caret_ + 1)
                                                     : text_.size();
                text_.erase(b, e - b);
                rebuild_offsets();
                request_invalidate();
                if (on_change_) on_change_(text_);
            }
            return true;
        }
        default:
            return false;
    }
}

bool TextBox::on_char(uint32_t codepoint) {
    if (!enabled || !focused) return false;
    if (codepoint < 0x20 && codepoint != 0) return false;
    replace_selection(encode_utf8(codepoint));
    return true;
}

void TextBox::on_update(float dt) {
    if (!focused) return;
    blink_ += dt;
    if (blink_ >= 0.53f) {
        blink_ = 0.0f;
        caret_on_ = !caret_on_;
        request_invalidate();
    }
}

// ---------------------------------------------------------------------------
// RadioButton
// ---------------------------------------------------------------------------

RadioButton::RadioButton(std::string label, std::string group, bool checked,
                         std::function<void(bool)> on_change)
    : label_(std::move(label)), group_(std::move(group)), checked_(checked),
      on_change_(std::move(on_change)) {
    focusable = true;
}

void RadioButton::uncheck_group() {
    Widget* root = top_of(this);
    root->for_each_descendant([&](Widget& w) {
        if (auto* other = dynamic_cast<RadioButton*>(&w)) {
            if (other != this && other->group_ == group_) {
                other->checked_ = false;
            }
        }
    });
}

void RadioButton::set_checked(bool v, bool notify) {
    if (checked_ == v) return;
    checked_ = v;
    if (v) uncheck_group();
    request_invalidate();
    if (notify && on_change_) on_change_(v);
}

void RadioButton::draw(render::RenderContext& rc, const Theme& theme) {
    RectF r = absolute_bounds();
    float box = std::min(r.h, 18.0f);
    float by = r.center_y() - box * 0.5f;

    // Circle via a fully-rounded quad.
    render::Color ring = checked_ ? theme.accent : theme.panel_border;
    if (!enabled) ring = disabled_blend(theme, ring);
    rc.solid_rect(r.x, by, box, box, ring, box * 0.5f);
    // Hover fades the inner disc toward control_hover (E1, strength 0.7);
    // focus keeps the full control_hover fill.
    render::Color inner = focused
                              ? theme.control_hover
                              : lerp_color(theme.background, theme.control_hover,
                                           hover_t_.value * 0.7f);
    float inset = 2.0f;
    rc.solid_rect(r.x + inset, by + inset, box - 2 * inset, box - 2 * inset,
                  inner, (box - 2 * inset) * 0.5f);
    if (checked_) {
        float dot = box * 0.42f;
        // Press flashes the dot toward accent_pressed (E2).
        render::Color dot_c = lerp_color(theme.accent, theme.accent_pressed,
                                         press_t_.value);
        if (!enabled) dot_c = disabled_blend(theme, dot_c);
        rc.solid_rect(r.x + (box - dot) * 0.5f, by + (box - dot) * 0.5f, dot,
                      dot, dot_c, dot * 0.5f);
    }

    if (!label_.empty()) {
        // Ellipsized to the space right of the circle: an unclipped label
        // overruns the widget and paints on top of the neighbour control
        // (side-by-side radio groups in narrow columns).
        const float tx = r.x + box + theme.padding_small;
        const float avail = r.right() - tx;
        if (avail > 0.0f) {
            float baseline = r.center_y() + theme.font_size * 0.35f;
            rc.text(rc.ellipsized(label_, avail), tx, baseline,
                    enabled ? theme.text : theme.text_dim);
        }
    }
    Widget::draw(rc, theme);
}

bool RadioButton::on_mouse(const MouseEvent& ev) {
    if (!enabled) return false;
    if (ev.type == MouseEventType::Down && ev.button == MouseButton::Left &&
        absolute_bounds().contains(ev.pos)) {
        pressing_ = true;
        press_t_.target = 1.0f;
        request_invalidate();
        return true;
    }
    if (ev.type == MouseEventType::Up && ev.button == MouseButton::Left) {
        const bool inside = absolute_bounds().contains(ev.pos);
        pressing_ = false;
        press_t_.target = 0.0f;
        if (inside) set_checked(true, true);
        return true;
    }
    return false;
}

bool RadioButton::on_key(const KeyEvent& ev) {
    if (!enabled || !ev.down) return false;
    if (ev.key == Key::Enter || ev.key == Key::Space) {
        // One-shot press flash mirroring the mouse press (the dot eases
        // back from accent_pressed once), then select: set_checked(true)
        // unchecks the rest of the group.
        press_t_.value = 1.0f;
        press_t_.target = 0.0f;
        set_checked(true, true);
        return true;
    }
    return false;
}

void RadioButton::on_update(float dt) {
    const float ms = root_motion_scale();
    hover_t_.speed = 14.0f * ms;
    hover_t_.target = hovered ? 1.0f : 0.0f;
    hover_t_.update(dt);
    press_t_.speed = (pressing_ ? 30.0f : 14.0f) * ms;
    press_t_.update(dt);
}

// ---------------------------------------------------------------------------
// ToggleSwitch
// ---------------------------------------------------------------------------

ToggleSwitch::ToggleSwitch(bool on, std::function<void(bool)> on_change)
    : on_(on), on_change_(std::move(on_change)) {
    focusable = true;
    knob_.set(on ? 1.0f : 0.0f);
}

void ToggleSwitch::set_on(bool v, bool notify) {
    if (on_ == v) return;
    on_ = v;
    knob_.target = v ? 1.0f : 0.0f;
    request_invalidate();
    if (notify && on_change_) on_change_(v);
}

void ToggleSwitch::draw(render::RenderContext& rc, const Theme& theme) {
    RectF r = absolute_bounds();
    const float track_h = std::min(r.h, 22.0f);
    const float track_w = track_h * 2.0f;
    const float tx = r.x;
    const float ty = r.center_y() - track_h * 0.5f;

    // Track follows the knob value; hover brightens it toward accent_hover
    // (on) / control_hover (off) with the hover tween (E1).
    render::Color track =
        lerp_color(theme.control_bg, theme.accent, knob_.value);
    const render::Color hover_c =
        knob_.value > 0.5f ? theme.accent_hover : theme.control_hover;
    track = lerp_color(track, hover_c, hover_t_.value * 0.7f);
    if (!enabled) track = disabled_blend(theme, track);
    rc.solid_rect(tx, ty, track_w, track_h, track, track_h * 0.5f);

    const float knob_d = track_h - 6.0f;
    const float travel = track_w - knob_d - 6.0f;
    const float kx = tx + 3.0f + travel * knob_.value;
    render::Color knob_c = theme.button_fg;
    if (!enabled) knob_c = disabled_blend(theme, knob_c);
    rc.solid_rect(kx, r.center_y() - knob_d * 0.5f, knob_d, knob_d, knob_c,
                  knob_d * 0.5f);

    Widget::draw(rc, theme);
}

bool ToggleSwitch::on_mouse(const MouseEvent& ev) {
    if (!enabled) return false;
    if (ev.type == MouseEventType::Up && absolute_bounds().contains(ev.pos)) {
        set_on(!on_, true);
        return true;
    }
    return false;
}

bool ToggleSwitch::on_key(const KeyEvent& ev) {
    if (!enabled || !ev.down) return false;
    if (ev.key == Key::Enter || ev.key == Key::Space) {
        set_on(!on_, true);
        return true;
    }
    return false;
}

void ToggleSwitch::on_update(float dt) {
    const float ms = root_motion_scale();
    knob_.update(dt);
    hover_t_.speed = 14.0f * ms;
    hover_t_.target = hovered ? 1.0f : 0.0f;
    hover_t_.update(dt);
}

// ---------------------------------------------------------------------------
// ComboBox / ComboPopup
// ---------------------------------------------------------------------------

ComboBox::ComboBox(std::vector<std::string> items,
                   std::function<void(size_t, const std::string&)> on_select)
    : items_(std::move(items)), on_select_(std::move(on_select)) {
    focusable = true;
}

void ComboBox::set_selected(size_t i, bool notify) {
    if (i >= items_.size() || i == selected_) return;
    selected_ = i;
    request_invalidate();
    if (notify && on_select_) on_select_(i, value());
}

void ComboBox::open(bool v) {
    if (open_ == v) return;
    open_ = v;
    if (v) {
        // Keyboard highlight starts on the selected row; arrow keys engage
        // it from there (the popup band only draws once engaged).
        kb_nav_ = false;
        kb_row_ = selected_;
        if (!popup_) {
            popup_ = add_child<ComboPopup>(this);
        }
        // Every open starts at the top of the (possibly scrollable) list.
        popup_->reset_scroll();
    }
    if (popup_) popup_->visible = v;
    request_invalidate();
}

void ComboBox::pick(size_t index) {
    set_selected(index, true);
    open(false);
}

void ComboBox::draw(render::RenderContext& rc, const Theme& theme) {
    RectF r = absolute_bounds();
    // Closed header: hover fades the background toward control_hover (E1);
    // the open state keeps the full control_hover fill.
    render::Color bg = open_ ? theme.control_hover
                             : lerp_color(theme.control_bg, theme.control_hover,
                                          hover_t_.value * 0.7f);
    if (!enabled) bg = disabled_blend(theme, bg);
    rc.solid_rect(r.x, r.y, r.w, r.h, bg, theme.radius_small);
    Widget::draw_outline(rc, r, open_ ? theme.accent : theme.panel_border,
                         theme.border_width);

    float baseline = r.center_y() + theme.font_size * 0.35f;
    rc.text(value(), r.x + 10.0f, baseline,
            enabled ? theme.text : theme.text_dim);

    // Down-arrow approximated by three shrinking bars.
    const float ax = r.right() - 18.0f;
    const float ay = r.center_y();
    rc.solid_rect(ax, ay - 3.0f, 10.0f, 2.0f, theme.text_dim);
    rc.solid_rect(ax + 2.0f, ay, 6.0f, 2.0f, theme.text_dim);
    rc.solid_rect(ax + 4.0f, ay + 3.0f, 2.0f, 2.0f, theme.text_dim);

    Widget::draw(rc, theme);

    if (open_ && popup_) {
        float widest = rc.text_width(value());
        for (const auto& it : items_) {
            widest = std::max(widest, rc.text_width(it));
        }
        float w = std::max(r.w, widest + 40.0f);
        float h = static_cast<float>(items_.size()) * kRowHeight + 8.0f;
        // Hang below the header with a 4px gap, clamped into the root client
        // area: near the bottom/right edge the popup flips above the anchor
        // or shifts inside instead of hanging off-window (rows stay
        // reachable -- mouse events only carry client coordinates).
        constexpr float kGap = 4.0f;
        const RectF want{r.x, r.bottom() + kGap, w, h};
        const RectF client = root_client(this);
        const RectF placed = clamp_popup_rect(want, r, client, kGap);
        // Height cap: the panel never grows taller than the client area
        // (minus a safety margin); the overflow becomes an internal scroll
        // (wheel / keyboard) inside ComboPopup, so every row stays visible
        // and clickable. Placement keeps the historical rule (computed with
        // the full height above: hang below, flip up, or pin inside).
        float capped_h = h;
        if (client.h > 0.0f) {
            capped_h = std::min(h, std::max(0.0f, client.h - kSafeMargin));
        }
        place_popup_absolute(popup_,
                             RectF{placed.x, placed.y, placed.w, capped_h});
    }
}

void ComboBox::on_update(float dt) {
    hover_t_.speed = 14.0f * root_motion_scale();
    hover_t_.target = hovered ? 1.0f : 0.0f;
    hover_t_.update(dt);
}

bool ComboBox::on_mouse(const MouseEvent& ev) {
    if (!enabled) return false;
    if (ev.type == MouseEventType::Down && absolute_bounds().contains(ev.pos)) {
        open(!open_);
        return true;
    }
    return false;
}

bool ComboBox::on_key(const KeyEvent& ev) {
    if (!enabled || !ev.down) return false;
    if (!open_) {
        // Closed: Down/Enter/Space open the popup. Up is not an opener
        // (matches the acceptance contract); it keeps bubbling.
        if (ev.key == Key::Down || ev.key == Key::Enter ||
            ev.key == Key::Space) {
            open(true);
            return true;
        }
        return false;
    }
    const size_t n = items_.size();
    switch (ev.key) {
        case Key::Down:
            kb_nav_ = true;
            if (kb_row_ + 1 < n) ++kb_row_;
            // Keep the highlighted row inside the (capped) panel: long
            // lists scroll so the band never leaves the visible area.
            if (popup_) popup_->ensure_row_visible(kb_row_);
            request_invalidate();
            return true;
        case Key::Up:
            kb_nav_ = true;
            if (kb_row_ > 0) --kb_row_;
            if (popup_) popup_->ensure_row_visible(kb_row_);
            request_invalidate();
            return true;
        case Key::Enter:
        case Key::Space:
            // Commit the highlighted row (no-op select when it is already
            // the selected one) and close.
            pick(highlighted());
            return true;
        case Key::Escape:
            // Close without touching the selection.
            open(false);
            return true;
        default:
            return false;
    }
}

void ComboPopup::sync_row_tweens() {
    if (row_tweens_.size() != owner_->items().size()) {
        row_tweens_.resize(owner_->items().size());
    }
}

float ComboPopup::max_scroll() const {
    const float content_h =
        static_cast<float>(owner_->items().size()) * ComboBox::kRowHeight +
        8.0f; // row-top inset + row band + bottom padding
    return std::max(0.0f, content_h - absolute_bounds().h);
}

void ComboPopup::ensure_row_visible(size_t index) {
    const float max_scroll = this->max_scroll();
    if (max_scroll <= 0.0f || absolute_bounds().h <= 0.0f) {
        scroll_y_ = 0.0f; // short list (or not laid out yet): nothing to do
        return;
    }
    // Row `index` sits at row_top_inset_ + index*rowH - scroll_y_ relative
    // to the panel top; shift the offset just enough to bring it fully into
    // view, then clamp into the travel range.
    const float panel_h = absolute_bounds().h;
    const float row_top = row_top_inset_ +
                          static_cast<float>(index) * ComboBox::kRowHeight -
                          scroll_y_;
    const float row_bot = row_top + ComboBox::kRowHeight;
    if (row_top < 0.0f) {
        scroll_y_ += row_top;
    } else if (row_bot > panel_h) {
        scroll_y_ += row_bot - panel_h;
    }
    scroll_y_ = std::clamp(scroll_y_, 0.0f, max_scroll);
}

void ComboPopup::draw(render::RenderContext& rc, const Theme& theme) {
    RectF r = absolute_bounds();
    sync_row_tweens();
    row_top_inset_ = theme.spacing_tiny;
    // Popup panel: shadow stack (E6) + subtle top-light/bottom-dark gradient
    // (E7), matching Panel/Dialog surfaces. The bounds are the capped panel
    // (ComboBox::draw caps the height to the client area).
    emit_shadow(rc, r, theme, theme.radius_small);
    rc.gradient_rect(r.x, r.y, r.w, r.h, theme.panel,
                     lerp_color(theme.panel, theme.background, 0.3f),
                     render::GradientDir::Vertical, theme.radius_small);
    Widget::draw_outline(rc, r, theme.panel_border, theme.border_width);
    // Rows scroll inside the panel: clip to it and offset by scroll_y_, so
    // only the visible band of a long list is painted.
    rc.push_clip(r.x, r.y, r.w, r.h);
    for (size_t i = 0; i < owner_->items().size(); ++i) {
        float y = r.y + row_top_inset_ +
                static_cast<float>(i) * ComboBox::kRowHeight - scroll_y_;
        if (y + ComboBox::kRowHeight <= r.y || y >= r.bottom()) continue;
        // Keyboard highlight (Up/Down while open): solid control_hover band.
        // highlighted() equals selected() until arrow keys engage, and the
        // selected row keeps its accent fill, so a mouse-only session draws
        // no extra band (frames stay identical).
        if (i == owner_->highlighted() && i != owner_->selected()) {
            rc.solid_rect(r.x + 2.0f, y, r.w - 4.0f, ComboBox::kRowHeight,
                          theme.control_hover, theme.radius_tiny);
        }
        // Row hover: full-row rect fading in via the per-row tween (E1).
        if (row_tweens_[i].value > 0.001f && i != owner_->selected()) {
            render::Color hover_bg = lerp_color(
                theme.panel, theme.control_hover, row_tweens_[i].value);
            rc.solid_rect(r.x + 2.0f, y, r.w - 4.0f, ComboBox::kRowHeight,
                          hover_bg, theme.radius_tiny);
        }
        if (i == owner_->selected()) {
            rc.solid_rect(r.x + 2.0f, y, r.w - 4.0f, ComboBox::kRowHeight,
                          theme.accent, theme.radius_tiny);
        }
        float baseline = y + ComboBox::kRowHeight * 0.5f + theme.font_size * 0.35f;
        rc.text(owner_->items()[i], r.x + 12.0f, baseline, theme.text);
    }
    rc.pop_clip();
}

void ComboPopup::on_update(float dt) {
    sync_row_tweens();
    if (!visible) {
        // A hidden popup receives no mouse events: drop any stale row hover
        // so reopening does not flash the previous highlight.
        hover_row_ = static_cast<size_t>(-1);
    } else {
        // The cursor may leave the popup without sending another Move (e.g.
        // onto an overlapping sibling or off-widget): drop the row hover
        // when the root's hover target is no longer this popup (same
        // pattern as the ScrollView thumbs / SplitPane handles).
        Widget* top = this;
        while (top->parent) top = top->parent;
        if (auto* root = dynamic_cast<WidgetRoot*>(top)) {
            bool over = false;
            for (Widget* w = root->hovered_widget(); w; w = w->parent) {
                if (w == this) { over = true; break; }
            }
            if (!over) hover_row_ = static_cast<size_t>(-1);
        }
    }
    const float ms = root_motion_scale();
    for (size_t i = 0; i < row_tweens_.size(); ++i) {
        row_tweens_[i].speed = 14.0f * ms;
        row_tweens_[i].target = (i == hover_row_) ? 1.0f : 0.0f;
        row_tweens_[i].update(dt);
    }
}

bool ComboPopup::is_animating() const {
    for (const auto& t : row_tweens_) {
        if (!t.settled()) return true;
    }
    return false;
}

bool ComboPopup::on_mouse(const MouseEvent& ev) {
    sync_row_tweens();
    RectF r = absolute_bounds();
    if (ev.type == MouseEventType::Scroll) {
        // Wheel over the popup scrolls the row list (same 40px/notch and
        // sign convention as ScrollView: positive delta scrolls up). Short
        // lists have nothing to scroll and keep bubbling untouched.
        if (!r.contains(ev.pos)) return false;
        const float max_scroll = this->max_scroll();
        if (max_scroll <= 0.0f) return false;
        scroll_y_ =
            std::clamp(scroll_y_ - ev.scroll_delta * kWheelStep, 0.0f,
                       max_scroll);
        request_invalidate();
        return true;
    }
    if (ev.type == MouseEventType::Move) {
        // Hit mapping runs through the scroll offset: the row under the
        // cursor is the one drawn at ev.pos.y (rows move by -scroll_y_).
        float rel = ev.pos.y - (r.y + row_top_inset_) + scroll_y_;
        hover_row_ = (rel >= 0 && r.contains(ev.pos))
                         ? static_cast<size_t>(rel / ComboBox::kRowHeight)
                         : static_cast<size_t>(-1);
        if (hover_row_ >= owner_->items().size()) {
            hover_row_ = static_cast<size_t>(-1);
        }
        return false;
    }
    if (ev.type != MouseEventType::Up) return false;
    if (!r.contains(ev.pos)) return false;
    float rel = ev.pos.y - (r.y + row_top_inset_) + scroll_y_;
    if (rel < 0) return false;
    size_t index = static_cast<size_t>(rel / ComboBox::kRowHeight);
    if (index >= owner_->items().size()) return false;
    owner_->pick(index);
    return true;
}

// ---------------------------------------------------------------------------
// Tabs
// ---------------------------------------------------------------------------

Tabs::Tabs(std::vector<std::string> titles) : titles_(std::move(titles)) {
    // Focusable so the tab bar joins the Tab focus ring; on_key then drives
    // page selection entirely from the keyboard (Left/Right/Enter/Space).
    focusable = true;
    tab_widths_.resize(titles_.size(), 0.0f);
    tab_hover_.resize(titles_.size());
    tab_press_.resize(titles_.size());
}

void Tabs::set_active(size_t i) {
    if (i >= titles_.size()) return;
    // Keep the keyboard highlight in sync with the page switch (mouse
    // click, programmatic set), so a later arrow key starts from here.
    kb_tab_ = i;
    if (i == active_) return;
    active_ = i;
    layout_pages();
    request_invalidate();
}

void Tabs::sync_tab_tweens() {
    if (tab_hover_.size() != titles_.size()) tab_hover_.resize(titles_.size());
    if (tab_press_.size() != titles_.size()) tab_press_.resize(titles_.size());
}

void Tabs::layout_pages() {
    RectF r = bounds();
    for (size_t i = 0; i < children().size(); ++i) {
        Widget* child = children()[i].get();
        child->visible = (i == active_);
        if (i == active_) {
            child->set_bounds(0.0f, kBarHeight, r.w,
                              std::max(0.0f, r.h - kBarHeight));
        }
    }
}

void Tabs::draw(render::RenderContext& rc, const Theme& theme) {
    RectF r = absolute_bounds();
    sync_tab_tweens();
    bar_inset_ = theme.spacing_tiny;
    // Tab bar background.
    rc.solid_rect(r.x, r.y, r.w, kBarHeight, theme.panel, theme.radius_small);

    float x = r.x + bar_inset_;
    // Keyboard-focus indicator: the ring marks the highlighted tab's cell
    // (== the active tab until arrow keys engage the highlight). Only
    // emitted while the widget itself has focus, so unfocused frames are
    // byte-identical to before.
    RectF highlight_rect{};
    bool have_highlight = false;
    for (size_t i = 0; i < titles_.size(); ++i) {
        float tw = rc.text_width(titles_[i]) + 24.0f;
        tab_widths_[i] = tw;
        // Inactive tabs fade toward control_hover on hover (E1); the active
        // tab keeps the accent fill, pressed tabs flash accent_pressed (E2).
        render::Color bg = (i == active_) ? theme.accent : theme.control_bg;
        const render::Color hover_c =
            (i == active_) ? theme.accent_hover : theme.control_hover;
        bg = lerp_color(bg, hover_c, tab_hover_[i].value * 0.7f);
        bg = lerp_color(bg, theme.accent_pressed, tab_press_[i].value);
        rc.solid_rect(x, r.y + bar_inset_, tw,
                      kBarHeight - 2 * bar_inset_, bg, theme.radius_tiny);
        rc.text(titles_[i], x + 12.0f,
                r.y + bar_inset_ + (kBarHeight - 2 * bar_inset_) * 0.5f +
                    theme.font_size * 0.35f,
                (i == active_) ? theme.button_fg : theme.text);
        if (focused && i == highlighted()) {
            highlight_rect = RectF(x, r.y + bar_inset_, tw,
                                   kBarHeight - 2 * bar_inset_);
            have_highlight = true;
        }
        x += tw + bar_inset_;
    }

    layout_pages();
    // Draw the active page (children are positioned relative to Tabs).
    for (auto& child : children()) {
        if (child->visible) child->draw(rc, theme);
    }
    if (have_highlight) draw_focus_ring(rc, highlight_rect, theme);
}

bool Tabs::on_mouse(const MouseEvent& ev) {
    RectF r = absolute_bounds();
    if (ev.type == MouseEventType::Move) {
        // Per-tab hover tracking (not consumed).
        sync_tab_tweens();
        hovered_tab_ = static_cast<size_t>(-1);
        if (ev.pos.y >= r.y && ev.pos.y <= r.y + kBarHeight) {
            float x = r.x + bar_inset_;
            for (size_t i = 0; i < titles_.size(); ++i) {
                float tw = tab_widths_[i];
                if (ev.pos.x >= x && ev.pos.x < x + tw) {
                    hovered_tab_ = i;
                    break;
                }
                x += tw + bar_inset_;
            }
        }
        return false;
    }
    if (ev.type != MouseEventType::Down) return false;
    if (ev.pos.y < r.y || ev.pos.y > r.y + kBarHeight) return false;
    float x = r.x + bar_inset_;
    for (size_t i = 0; i < titles_.size(); ++i) {
        // Text width is only needed for hit layout; approximate with a
        // per-title width cached from the last draw.
        float tw = tab_widths_[i];
        if (ev.pos.x >= x && ev.pos.x < x + tw) {
            // Replay the press on the clicked tab, then switch pages.
            sync_tab_tweens();
            tab_press_[i].value = 1.0f;
            tab_press_[i].target = 0.0f;
            set_active(i);
            return true;
        }
        x += tw + bar_inset_;
    }
    return false;
}

bool Tabs::on_key(const KeyEvent& ev) {
    // Only engaged while focused and enabled; otherwise the event is not
    // consumed and keeps bubbling (root routes keys to the focused widget,
    // and Tabs may also sit in the bubble chain of a focused page widget).
    if (!focused || !enabled || !ev.down) return false;
    if (titles_.empty()) return false;
    const size_t n = titles_.size();
    switch (ev.key) {
        case Key::Right: {
            const size_t cur = highlighted();
            kb_nav_ = true;
            kb_tab_ = (cur + 1) % n; // wrap at the last tab
            request_invalidate();
            return true;
        }
        case Key::Left: {
            const size_t cur = highlighted();
            kb_nav_ = true;
            kb_tab_ = (cur + n - 1) % n; // wrap back to the last tab
            request_invalidate();
            return true;
        }
        case Key::Enter:
        case Key::Space:
            // Commit the highlighted page through the existing
            // set_active/layout_pages path (no-op switch when it is already
            // the active one, but still consumed).
            set_active(highlighted());
            return true;
        default:
            return false;
    }
}

void Tabs::on_update(float dt) {
    sync_tab_tweens();
    const float ms = root_motion_scale();
    for (size_t i = 0; i < titles_.size(); ++i) {
        tab_hover_[i].speed = 14.0f * ms;
        tab_hover_[i].target = (i == hovered_tab_) ? 1.0f : 0.0f;
        tab_hover_[i].update(dt);
        tab_press_[i].speed = 30.0f * ms; // press replay decays fast
        tab_press_[i].update(dt);
    }
}

bool Tabs::is_animating() const {
    for (const auto& t : tab_hover_) {
        if (!t.settled()) return true;
    }
    for (const auto& t : tab_press_) {
        if (!t.settled()) return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// MenuBar
// ---------------------------------------------------------------------------

void MenuBar::add_menu(std::string title, std::vector<Item> items) {
    menus_.push_back({std::move(title), std::move(items)});
    // menu_widths_ layout: [0 .. menus_.size()-1] per-menu widths (filled
    // during draw), plus a trailing sentinel slot holding the content origin
    // (theme.padding_small) for on_mouse's hit bands -- it has no theme
    // access, so the value is captured during draw (-1 = not drawn yet).
    if (!menu_widths_.empty()) menu_widths_.pop_back();
    menu_widths_.resize(menus_.size(), 0.0f);
    menu_widths_.push_back(-1.0f);
    request_invalidate();
}

void MenuBar::open_menu(size_t index) {
    if (index >= menus_.size()) return;
    open_menu_ = index;
    // Keyboard highlight resets per open: row 0, band un-armed until arrow
    // keys engage (mouse-only sessions keep their identical frames).
    kb_nav_ = false;
    kb_row_ = 0;
    if (!popup_) popup_ = add_child<Popup>(this);
    popup_->visible = true;
    // Every open starts at the top of the (possibly scrollable) list.
    popup_->reset_scroll();
    request_invalidate();
}

void MenuBar::close_menu() {
    open_menu_ = static_cast<size_t>(-1);
    kb_nav_ = false;
    kb_row_ = 0;
    if (popup_) popup_->visible = false;
    request_invalidate();
}

void MenuBar::draw(render::RenderContext& rc, const Theme& theme) {
    RectF r = absolute_bounds();
    rc.solid_rect(r.x, r.y, r.w, kBarHeight, theme.panel, theme.radius_small);

    float x = r.x + theme.padding_small;
    for (size_t i = 0; i < menus_.size(); ++i) {
        float tw = rc.text_width(menus_[i].title) + 16.0f;
        menu_widths_[i] = tw;
        if (i == open_menu_) {
            // Open-item highlight fades in/out with open_t_ (E10) and uses
            // the menu_hover color at radius_tiny.
            render::Color hl =
                lerp_color(theme.panel, theme.menu_hover, open_t_.value);
            rc.solid_rect(x - 4.0f, r.y + 3.0f, tw, kBarHeight - 6.0f, hl,
                          theme.radius_tiny);
        }
        rc.text(menus_[i].title, x + 4.0f,
                r.y + kBarHeight * 0.5f + theme.font_size * 0.35f, theme.text);
        x += tw;
    }
    // Sentinel slot: content origin for on_mouse's hit bands, refreshed
    // every draw so theme changes propagate (see add_menu).
    if (!menu_widths_.empty()) menu_widths_.back() = theme.padding_small;

    if (popup_ && popup_->visible && open_menu_ < menus_.size()) {
        const Menu& m = menus_[open_menu_];
        float widest = 0.0f;
        for (const auto& it : m.items) {
            widest = std::max(widest, rc.text_width(it.label));
        }
        float w = widest + 48.0f;
        float h = static_cast<float>(m.items.size()) * kItemHeight + 8.0f;
        // Position below the owning title (menu_widths_ gives its span).
        float ox = r.x + theme.padding_small;
        for (size_t i = 0; i < open_menu_; ++i) ox += menu_widths_[i];
        // Clamped into the root client area (same rule as ContextMenu): a
        // dropdown near the right edge shifts left, one taller than the space
        // below stays pinned inside instead of hanging off-window. The bounds
        // keep the full content height; Popup::draw caps the visible panel to
        // the client area and the overflow scrolls inside it, so every row
        // remains visible and clickable.
        const RectF want{ox, r.y + kBarHeight, w, h};
        const RectF placed =
            clamp_popup_rect(want, r, root_client(this), 0.0f);
        place_popup_absolute(popup_, placed);
    }
}

void MenuBar::on_update(float dt) {
    open_t_.speed = 14.0f * root_motion_scale();
    open_t_.target = has_open_menu() ? 1.0f : 0.0f;
    open_t_.update(dt);
}

bool MenuBar::is_animating() const { return !open_t_.settled(); }

bool MenuBar::on_mouse(const MouseEvent& ev) {
    if (ev.type != MouseEventType::Down) return false;
    RectF r = absolute_bounds();
    if (ev.pos.y < r.y || ev.pos.y > r.y + kBarHeight) {
        // Clicks on the bar area only; outside handled by root popup closing.
        return false;
    }
    // The hit bands start where the titles are drawn: the content origin
    // (theme.padding_small) is captured into the sentinel slot during draw.
    // Before the first draw fall back to the historical 8px origin.
    float start = 8.0f;
    if (!menu_widths_.empty() && menu_widths_.back() >= 0.0f) {
        start = menu_widths_.back();
    }
    float x = r.x + start;
    for (size_t i = 0; i < menus_.size(); ++i) {
        // Widths are measured during draw; before the first frame fall back
        // to a per-codepoint estimate (title.size() bills bytes, which would
        // measure a CJK title several times too wide).
        float tw = menu_widths_[i];
        if (tw == 0.0f) {
            float est = 0.0f;
            for (size_t k = 0; k < menus_[i].title.size();) {
                k += static_cast<size_t>(
                    utf8_seq_len(static_cast<unsigned char>(menus_[i].title[k])));
                est += 8.0f;
            }
            tw = est + 16.0f;
        }
        if (ev.pos.x >= x && ev.pos.x < x + tw) {
            if (open_menu_ == i) close_menu();
            else open_menu(i);
            return true;
        }
        x += tw;
    }
    return false;
}

bool MenuBar::on_key(const KeyEvent& ev) {
    if (!enabled || !ev.down) return false;
    if (!has_open_menu()) {
        // No menu open: Down/Enter/Space open the first menu.
        if ((ev.key == Key::Down || ev.key == Key::Enter ||
             ev.key == Key::Space) &&
            !menus_.empty()) {
            open_menu(0);
            return true;
        }
        return false;
    }
    const Menu& m = menus_[open_menu_];
    switch (ev.key) {
        case Key::Down:
            kb_nav_ = true;
            if (kb_row_ + 1 < m.items.size()) ++kb_row_;
            // Keep the highlighted item inside the (capped) dropdown panel:
            // long menus scroll so the band never leaves the visible area.
            if (popup_) popup_->ensure_row_visible(kb_row_);
            request_invalidate();
            return true;
        case Key::Up:
            kb_nav_ = true;
            if (kb_row_ > 0) --kb_row_;
            if (popup_) popup_->ensure_row_visible(kb_row_);
            request_invalidate();
            return true;
        case Key::Enter:
        case Key::Space: {
            // Activate the highlighted item. Same order as the mouse path
            // (Popup::on_mouse): close first, then run the action, so an
            // action that opens a dialog does not see a live menu behind.
            const size_t row = kb_row_; // 0 when arrow keys never engaged
            if (row >= m.items.size()) {
                // Empty menu (add_menu("X", {}) is legal): there is no row
                // to activate, but the open menu still closes on commit --
                // same boundary guard as the mouse path (Popup::on_mouse:
                // index >= m.items.size() -> no activation).
                close_menu();
                return true;
            }
            auto action = m.items[row].action;
            close_menu();
            if (action) action();
            return true;
        }
        case Key::Escape:
            close_menu();
            return true;
        default:
            return false;
    }
}

void MenuBar::Popup::sync_row_tweens() {
    if (owner_->open_menu_ >= owner_->menus_.size()) return;
    const size_t n = owner_->menus_[owner_->open_menu_].items.size();
    if (row_tweens_.size() != n) row_tweens_.resize(n);
}

RectF MenuBar::Popup::panel_rect() const {
    RectF r = absolute_bounds();
    const RectF client = root_client(owner_);
    // The bounds keep the full content height (historical placement, pinned
    // to the client top for tall menus); the drawn/hit-tested panel is
    // capped to the client area minus the safety margin. A client smaller
    // than the popup's own origin band (detached widget) skips the cap.
    if (client.h > 0.0f && client.bottom() > r.y + kSafeMargin) {
        r.h = std::min(r.h, client.bottom() - r.y - kSafeMargin);
    }
    return r;
}

float MenuBar::Popup::max_scroll() const {
    if (owner_->open_menu_ >= owner_->menus_.size()) return 0.0f;
    const size_t n = owner_->menus_[owner_->open_menu_].items.size();
    const float content_h =
        static_cast<float>(n) * MenuBar::kItemHeight + 8.0f;
    return std::max(0.0f, content_h - panel_rect().h);
}

void MenuBar::Popup::ensure_row_visible(size_t index) {
    const float max_scroll = this->max_scroll();
    if (max_scroll <= 0.0f || panel_rect().h <= 0.0f) {
        scroll_y_ = 0.0f; // short menu (or not laid out yet): nothing to do
        return;
    }
    // Item `index` sits at row_top_inset_ + index*itemH - scroll_y_
    // relative to the panel top; shift just enough to bring it fully into
    // view, then clamp into the travel range.
    const float panel_h = panel_rect().h;
    const float row_top =
        row_top_inset_ + static_cast<float>(index) * MenuBar::kItemHeight -
        scroll_y_;
    const float row_bot = row_top + MenuBar::kItemHeight;
    if (row_top < 0.0f) {
        scroll_y_ += row_top;
    } else if (row_bot > panel_h) {
        scroll_y_ += row_bot - panel_h;
    }
    scroll_y_ = std::clamp(scroll_y_, 0.0f, max_scroll);
}

void MenuBar::Popup::draw(render::RenderContext& rc, const Theme& theme) {
    if (owner_->open_menu_ >= owner_->menus_.size()) return;
    const MenuBar::Menu& m = owner_->menus_[owner_->open_menu_];
    const RectF r = panel_rect(); // capped visible panel (bounds may be taller)
    sync_row_tweens();
    row_top_inset_ = theme.spacing_tiny;
    // Popup panel: shadow stack (E6) + subtle vertical gradient (E7).
    emit_shadow(rc, r, theme, theme.radius_small);
    rc.gradient_rect(r.x, r.y, r.w, r.h, theme.panel,
                     lerp_color(theme.panel, theme.background, 0.3f),
                     render::GradientDir::Vertical, theme.radius_small);
    Widget::draw_outline(rc, r, theme.panel_border, theme.border_width);
    // Items scroll inside the panel: clip to it and offset by scroll_y_, so
    // only the visible band of a long menu is painted.
    rc.push_clip(r.x, r.y, r.w, r.h);
    for (size_t i = 0; i < m.items.size(); ++i) {
        float y = r.y + row_top_inset_ +
                static_cast<float>(i) * MenuBar::kItemHeight - scroll_y_;
        if (y + MenuBar::kItemHeight <= r.y || y >= r.bottom()) continue;
        // Keyboard highlight (Up/Down while open): solid menu_hover band,
        // only once arrow keys engaged so mouse-only frames stay identical.
        if (owner_->kb_nav_ && i == owner_->kb_row_) {
            rc.solid_rect(r.x + 2.0f, y, r.w - 4.0f, MenuBar::kItemHeight,
                          theme.menu_hover, theme.radius_tiny);
        }
        // Row hover: full-row menu_hover rect fading in via the tween (E1).
        if (row_tweens_[i].value > 0.001f) {
            render::Color hover_bg = lerp_color(theme.panel, theme.menu_hover,
                                                row_tweens_[i].value);
            rc.solid_rect(r.x + 2.0f, y, r.w - 4.0f, MenuBar::kItemHeight,
                          hover_bg, theme.radius_tiny);
        }
        float baseline =
            y + MenuBar::kItemHeight * 0.5f + theme.font_size * 0.35f;
        rc.text(m.items[i].label, r.x + 16.0f, baseline, theme.text);
    }
    rc.pop_clip();
}

void MenuBar::Popup::on_update(float dt) {
    sync_row_tweens();
    if (!visible) {
        // A hidden popup receives no mouse events: drop any stale row hover
        // so reopening does not flash the previous highlight.
        hover_row_ = static_cast<size_t>(-1);
    } else {
        // The cursor may leave the popup without sending another Move (e.g.
        // onto an overlapping sibling or off-widget): drop the row hover
        // when the root's hover target is no longer this popup (same
        // pattern as the ScrollView thumbs / SplitPane handles).
        Widget* top = this;
        while (top->parent) top = top->parent;
        if (auto* root = dynamic_cast<WidgetRoot*>(top)) {
            bool over = false;
            for (Widget* w = root->hovered_widget(); w; w = w->parent) {
                if (w == this) { over = true; break; }
            }
            if (!over) hover_row_ = static_cast<size_t>(-1);
        }
    }
    const float ms = root_motion_scale();
    for (size_t i = 0; i < row_tweens_.size(); ++i) {
        row_tweens_[i].speed = 14.0f * ms;
        row_tweens_[i].target = (i == hover_row_) ? 1.0f : 0.0f;
        row_tweens_[i].update(dt);
    }
}

bool MenuBar::Popup::is_animating() const {
    for (const auto& t : row_tweens_) {
        if (!t.settled()) return true;
    }
    return false;
}

bool MenuBar::Popup::on_mouse(const MouseEvent& ev) {
    if (owner_->open_menu_ >= owner_->menus_.size()) return false;
    const MenuBar::Menu& m = owner_->menus_[owner_->open_menu_];
    // Hit-testing and scrolling run against the capped panel, not the
    // (possibly taller) bounds: for short menus panel == bounds.
    const RectF r = panel_rect();
    if (ev.type == MouseEventType::Scroll) {
        // Wheel over the panel scrolls the item list (same 40px/notch and
        // sign convention as ScrollView). Short menus keep bubbling.
        if (!r.contains(ev.pos)) return false;
        const float max_scroll = this->max_scroll();
        if (max_scroll <= 0.0f) return false;
        scroll_y_ =
            std::clamp(scroll_y_ - ev.scroll_delta * kWheelStep, 0.0f,
                       max_scroll);
        request_invalidate();
        return true;
    }
    if (ev.type == MouseEventType::Move) {
        // Hit mapping runs through the scroll offset: the item under the
        // cursor is the one drawn at ev.pos.y.
        float rel = ev.pos.y - (r.y + row_top_inset_) + scroll_y_;
        hover_row_ = (rel >= 0 && r.contains(ev.pos))
                         ? static_cast<size_t>(rel / MenuBar::kItemHeight)
                         : static_cast<size_t>(-1);
        if (hover_row_ >= m.items.size()) hover_row_ = static_cast<size_t>(-1);
        return true;
    }
    if (ev.type != MouseEventType::Up) return false;
    if (!r.contains(ev.pos)) return false;
    float rel = ev.pos.y - (r.y + row_top_inset_) + scroll_y_;
    if (rel < 0) return false;
    size_t index = static_cast<size_t>(rel / MenuBar::kItemHeight);
    if (index >= m.items.size()) return false;
    auto action = m.items[index].action;
    owner_->close_menu();
    if (action) action();
    return true;
}

// ---------------------------------------------------------------------------
// Dialog
// ---------------------------------------------------------------------------

Dialog::Dialog(std::string title) : title_(std::move(title)) {
    overlay = true;
    panel_ = add_child<Panel>(title_);
}

RectF Dialog::panel_bounds_local() const {
    // Dialog bounds cover the whole client area; the panel is centered.
    return RectF((bounds().w - panel_w_) * 0.5f, (bounds().h - panel_h_) * 0.5f,
                 panel_w_, panel_h_);
}

void Dialog::layout_children() {
    if (panel_) {
        const RectF b = panel_bounds_local();
        panel_->set_bounds(b.x, b.y, b.w, b.h);
    }
}

void Dialog::draw(render::RenderContext& rc, const Theme& theme) {
    // Dim the whole frame behind the centered panel. The panel child draws
    // its own shadow stack on top of the scrim (E6: shadow above scrim,
    // below the panel body).
    rc.solid_rect(0, 0, rc.frame_width(), rc.frame_height(), theme.scrim);
    layout_children();
    Widget::draw(rc, theme);
}

bool Dialog::on_key(const KeyEvent& ev) {
    if (!ev.down) return false;
    if (ev.key == Key::Enter) {
        if (default_button_) {
            default_button_->trigger();
            return true;
        }
        return false; // no default: keep bubbling
    }
    if (ev.key == Key::Escape) {
        if (cancel_button_) {
            cancel_button_->trigger();
            return true;
        }
        // No cancel button: close the modal and hide the dialog (same
        // convention as the demo's OK button).
        if (auto* root = dynamic_cast<WidgetRoot*>(top_of(this))) {
            root->close_modal();
            visible = false;
            // Focus must not linger inside the now-hidden dialog: drop it so
            // the focus ring and Tab traversal start from a clean state.
            if (Widget* f = root->focused_widget()) {
                for (Widget* w = f; w; w = w->parent) {
                    if (w == this) {
                        root->set_focus(nullptr);
                        break;
                    }
                }
            }
            request_invalidate();
            return true;
        }
        return false;
    }
    return false;
}

} // namespace mgui::widgets