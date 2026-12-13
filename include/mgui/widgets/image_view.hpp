// ImageView: displays a dynamically uploaded image texture.
//
// The widget does NOT own the texture lifetime -- Application::load_image
// owns it (textures live as long as the application; there is no
// unload_image). set_texture(0, ...) draws a placeholder instead.
#pragma once

#include "mgui/render/frame.hpp"
#include "mgui/render/render_context.hpp"
#include "mgui/widgets/widget.hpp"

namespace mgui::widgets {

class ImageView : public Widget {
public:
    std::string class_name() const override { return "ImageView"; }

    // How the image maps into the widget bounds.
    enum class Fit {
        Stretch, // fill the bounds, aspect ratio ignored
        Uniform, // preserve aspect ratio, centered (letterboxed)
        Center,  // native pixel size, centered, clamped to the bounds
    };

    void set_texture(uint32_t id, int width, int height) {
        texture_id_ = id;
        img_w_ = width;
        img_h_ = height;
        request_invalidate();
    }
    uint32_t texture_id() const { return texture_id_; }
    int texture_width() const { return img_w_; }
    int texture_height() const { return img_h_; }

    void set_fit(Fit f) { fit_ = f; }
    Fit fit() const { return fit_; }

    // Multiplied into the texture samples (default: white = unchanged).
    void set_tint(render::Color c) { tint_ = c; }
    const render::Color& tint() const { return tint_; }

    void draw(render::RenderContext& rc, const Theme& theme) override;

private:
    uint32_t texture_id_ = 0; // 0 = placeholder
    int img_w_ = 0;
    int img_h_ = 0;
    Fit fit_ = Fit::Stretch;
    render::Color tint_{255, 255, 255, 255};
};

} // namespace mgui::widgets