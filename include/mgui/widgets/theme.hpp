// Visual theme: colors and metrics shared by all widgets.
#pragma once

#include "mgui/core/rect.hpp"
#include "mgui/render/frame.hpp"

namespace mgui::render {
class RenderContext;
}

namespace mgui::widgets {

struct Theme {
    // ---- Base surfaces ----
    render::Color background{24, 24, 28, 255};
    render::Color panel{32, 33, 40, 255};
    render::Color panel_border{48, 50, 60, 255};
    render::Color text{228, 230, 235, 255};
    render::Color text_dim{150, 153, 162, 255};
    render::Color accent{86, 156, 255, 255};
    render::Color accent_hover{122, 180, 255, 255};
    render::Color accent_pressed{60, 120, 220, 255};
    render::Color control_bg{44, 46, 56, 255};
    render::Color control_hover{56, 59, 72, 255};
    render::Color slider_track{60, 63, 76, 255};
    render::Color progress_fill{86, 156, 255, 255};

    // ---- Semantic colors (collected from previously hardcoded values) ----
    render::Color button_fg{255, 255, 255, 255};    // text/checks on accent
    render::Color selection_bg{86, 156, 255, 110};  // accent @ alpha 110
    render::Color caret{228, 230, 235, 255};        // == text by default
    render::Color scrim{0, 0, 0, 150};              // modal dim behind dialogs
    render::Color tooltip_bg{20, 20, 24, 240};
    render::Color tooltip_text{230, 232, 238, 255};
    render::Color thumb{228, 230, 235, 255};        // slider / scrollbar thumbs
    render::Color thumb_hover{240, 242, 248, 255};
    render::Color thumb_pressed{255, 255, 255, 255};
    render::Color focus_ring{86, 156, 255, 255};    // == accent by default
    render::Color shadow{0, 0, 0, 255};             // layer base; alpha per layer
    render::Color button_grad_top{86, 156, 255, 255};       // == accent
    render::Color button_grad_bottom{75, 137, 224, 255};    // lerp(accent, black, 0.12)
    render::Color progress_fill_end{122, 180, 255, 255};    // == accent_hover
    render::Color menu_hover{56, 59, 72, 255};      // == control_hover

    // ---- Metrics ----
    float radius = 10.0f;
    float radius_small = 6.0f;
    float radius_tiny = 4.0f;
    float padding = 12.0f;
    float padding_small = 8.0f;
    float spacing = 8.0f;
    float spacing_tiny = 4.0f;
    float border_width = 1.0f;      // default outline / border thickness
    float focus_ring_width = 2.0f;  // keyboard focus ring stroke
    float track_height = 4.0f;      // slider / scrollbar track + thumb width
    float thumb_radius = 8.0f;      // slider thumb radius
    float font_size = 18.0f;        // font atlas is baked at this size
    // Smaller text uses RenderContext::text's scale parameter (the atlas is
    // baked at a single font_size); no separate baked size exists.
    float font_scale_small = 0.85f;

    // ---- State blend factors ----
    float disabled_mix = 0.65f;       // background toward panel when disabled
    float disabled_text_mix = 0.4f;   // text toward panel when disabled

    // ---- Shadow stack ----
    // Soft shadows are stacked translucent quads (no blur shader in this
    // renderer): layer i expands the rect by (i+1)*shadow_spread, offsets it
    // down by shadow_offset_y and uses shadow_alpha[i].
    int shadow_layers = 3;
    float shadow_spread = 2.0f;
    float shadow_offset_y = 3.0f;
    uint8_t shadow_alpha[3] = {26, 18, 12};

    // ---- Motion ----
    // Multiplies every Tween speed; 0 makes all state transitions instant.
    float motion_scale = 1.0f;

    static Theme dark() { return Theme{}; }

    static Theme light() {
        Theme t;
        t.background = {243, 243, 245, 255};
        t.panel = {255, 255, 255, 255};
        t.panel_border = {214, 216, 222, 255};
        t.text = {32, 33, 36, 255};
        t.text_dim = {105, 110, 120, 255};
        t.accent = {10, 110, 220, 255};
        t.accent_hover = {40, 135, 240, 255};
        t.accent_pressed = {0, 85, 185, 255};
        t.control_bg = {232, 233, 238, 255};
        t.control_hover = {220, 222, 230, 255};
        t.slider_track = {205, 208, 216, 255};
        t.progress_fill = {10, 110, 220, 255}; // == accent (was missed before)

        // Semantic colors: same roles, light-tuned values.
        t.selection_bg = {10, 110, 220, 110};
        t.caret = t.text;
        t.scrim = {0, 0, 0, 90};
        t.tooltip_bg = {252, 252, 254, 245};
        t.tooltip_text = {32, 33, 36, 255};
        t.thumb = {120, 126, 138, 255};
        t.thumb_hover = {88, 94, 106, 255};
        t.thumb_pressed = {56, 61, 72, 255};
        t.focus_ring = t.accent;
        t.button_grad_top = t.accent;
        t.button_grad_bottom = {8, 96, 193, 255}; // lerp(accent, black, 0.12)
        t.progress_fill_end = t.accent_hover;
        t.menu_hover = t.control_hover;
        // Light surfaces need a softer shadow stack.
        t.shadow_alpha[0] = 20;
        t.shadow_alpha[1] = 14;
        t.shadow_alpha[2] = 9;
        return t;
    }

    // Optional high-contrast variant: pure black/white base, max text contrast.
    static Theme high_contrast() {
        Theme t = dark();
        t.background = {0, 0, 0, 255};
        t.panel = {10, 10, 12, 255};
        t.panel_border = {120, 124, 134, 255};
        t.text = {255, 255, 255, 255};
        t.text_dim = {200, 203, 210, 255};
        t.accent = {96, 176, 255, 255};
        t.accent_hover = {150, 200, 255, 255};
        t.accent_pressed = {40, 110, 210, 255};
        t.control_bg = {24, 25, 30, 255};
        t.control_hover = {48, 51, 62, 255};
        t.slider_track = {70, 74, 88, 255};
        t.progress_fill = t.accent;
        t.progress_fill_end = t.accent_hover;
        t.focus_ring = {255, 255, 255, 255};
        t.selection_bg = {96, 176, 255, 140};
        t.menu_hover = t.control_hover;
        // Keep the semantic invariants documented on the field declarations:
        // caret tracks text, the button gradient is anchored on the accent.
        // (Previously inherited from dark() while accent/text changed here,
        // which desynced the caret and the button gradient.)
        t.caret = t.text;
        t.button_grad_top = t.accent;
        t.button_grad_bottom = {84, 154, 224, 255}; // lerp(accent, black, 0.12)
        return t;
    }
};

// Perceptual lerp between two theme colors (t in [0,1]).
render::Color lerp_color(render::Color a, render::Color b, float t);

// Disabled rendering: blends `c` toward the panel color by
// theme.disabled_mix (replaces the scattered 0.65f / 0.4f magic numbers).
render::Color disabled_blend(const Theme& theme, render::Color c);

// Emits `layers` stacked translucent shadow quads below `rect` (soft edge via
// alpha stacking; layers < 0 means theme.shadow_layers, clamped to 3). The
// caller draws the body afterwards so the shadow sits underneath.
void emit_shadow(render::RenderContext& rc, const RectF& rect,
                 const Theme& theme, float radius, int layers = -1);

} // namespace mgui::widgets