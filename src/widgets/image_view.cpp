#include "mgui/widgets/image_view.hpp"

#include <algorithm>

namespace mgui::widgets {

void ImageView::draw(render::RenderContext& rc, const Theme& theme) {
    const RectF r = absolute_bounds();

    // No texture (yet): dim placeholder so layout stays visible.
    if (texture_id_ == 0 || img_w_ <= 0 || img_h_ <= 0) {
        rc.solid_rect(r.x, r.y, r.w, r.h, theme.slider_track,
                      theme.radius_small);
        if (debug_bounds) {
            draw_outline(rc, r, {255, 80, 80, 200});
        }
        return;
    }

    const float iw = static_cast<float>(img_w_);
    const float ih = static_cast<float>(img_h_);

    float x = r.x, y = r.y, w = r.w, h = r.h;
    float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;

    switch (fit_) {
        case Fit::Stretch:
            // Bounds as-is, full 0..1 UVs.
            break;
        case Fit::Uniform: {
            const float scale =
                std::min(r.w / iw, r.h / ih); // preserve aspect ratio
            w = iw * scale;
            h = ih * scale;
            x = r.x + (r.w - w) * 0.5f; // centered
            y = r.y + (r.h - h) * 0.5f;
            break;
        }
        case Fit::Center: {
            // Native size centered in the bounds, clamped to them. The UVs
            // are adjusted so the clamped window shows the right part.
            const float nx = r.center_x() - iw * 0.5f;
            const float ny = r.center_y() - ih * 0.5f;
            const RectF vis = RectF(nx, ny, iw, ih).intersected(r);
            if (vis.w <= 0.0f || vis.h <= 0.0f) {
                if (debug_bounds) {
                    draw_outline(rc, r, {255, 80, 80, 200});
                }
                return; // fully outside: nothing to draw
            }
            x = vis.x;
            y = vis.y;
            w = vis.w;
            h = vis.h;
            u0 = (vis.x - nx) / iw;
            v0 = (vis.y - ny) / ih;
            u1 = (vis.right() - nx) / iw;
            v1 = (vis.bottom() - ny) / ih;
            break;
        }
    }

    rc.image_rect(texture_id_, x, y, w, h, tint_, u0, v0, u1, v1);

    if (debug_bounds) {
        draw_outline(rc, r, {255, 80, 80, 200});
    }
}

} // namespace mgui::widgets