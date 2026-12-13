// ImageView / image_rect / renderer texture-registry tests.
// CPU-only cases need no GL; the registry smoke test skips without a driver
// (same GTEST_SKIP pattern as test_gl.cpp / test_integration.cpp).
#include "mgui/platform/gl_context.hpp"
#include "mgui/platform/window.hpp"
#include "mgui/render/font_atlas.hpp"
#include "mgui/render/renderer.hpp"
#include "mgui/widgets/image_view.hpp"

#include <gtest/gtest.h>

#include <string>

using namespace mgui;
using namespace mgui::platform;
using namespace mgui::render;
using namespace mgui::widgets;

// ---------------------------------------------------------------------------
// RenderContext: image_rect emission
// ---------------------------------------------------------------------------

TEST(RenderContextTest, ImageRectEmitsImageSlotQuad) {
    FontAtlas atlas;
    Frame frame;
    RenderContext rc(atlas);
    rc.begin_frame(frame, 200, 100);
    rc.image_rect(42, 10.0f, 20.0f, 64.0f, 32.0f, {255, 255, 255, 255});
    rc.end_frame();

    ASSERT_EQ(frame.quads.size(), 1u);
    const Quad& q = frame.quads[0];
    EXPECT_EQ(q.texture, TextureSlot::Image);
    EXPECT_EQ(q.texture_id, 42u);
    EXPECT_FLOAT_EQ(q.x, 10.0f);
    EXPECT_FLOAT_EQ(q.y, 20.0f);
    EXPECT_FLOAT_EQ(q.w, 64.0f);
    EXPECT_FLOAT_EQ(q.h, 32.0f);
    // Default UVs cover the full texture.
    EXPECT_FLOAT_EQ(q.u0, 0.0f);
    EXPECT_FLOAT_EQ(q.v0, 0.0f);
    EXPECT_FLOAT_EQ(q.u1, 1.0f);
    EXPECT_FLOAT_EQ(q.v1, 1.0f);
}

// ---------------------------------------------------------------------------
// ImageView drawing
// ---------------------------------------------------------------------------

namespace {

Frame draw_image_view(ImageView& view, float bw, float bh,
                      const Theme& theme = Theme{}) {
    static FontAtlas atlas;
    static Frame frame;
    frame.clear();
    static RenderContext rc(atlas);
    rc.begin_frame(frame, bw, bh);
    view.set_bounds(0, 0, bw, bh);
    view.draw(rc, theme);
    rc.end_frame();
    return frame;
}

} // namespace

TEST(ImageViewTest, DrawsTintedTextureQuad) {
    ImageView view;
    view.set_texture(7, 64, 64);
    view.set_tint({200, 100, 50, 255});

    Frame frame = draw_image_view(view, 128.0f, 128.0f);
    ASSERT_EQ(frame.quads.size(), 1u);
    const Quad& q = frame.quads[0];
    EXPECT_EQ(q.texture, TextureSlot::Image);
    EXPECT_EQ(q.texture_id, 7u);
    EXPECT_EQ(q.color.r, 200);
    EXPECT_EQ(q.color.g, 100);
    EXPECT_EQ(q.color.b, 50);
    EXPECT_EQ(q.color.a, 255);
    // Stretch (default): fills the bounds.
    EXPECT_FLOAT_EQ(q.w, 128.0f);
    EXPECT_FLOAT_EQ(q.h, 128.0f);
}

TEST(ImageViewTest, NoTextureDrawsPlaceholderSolidQuad) {
    ImageView view; // texture_id == 0

    Frame frame = draw_image_view(view, 100.0f, 50.0f);
    ASSERT_EQ(frame.quads.size(), 1u);
    EXPECT_EQ(frame.quads[0].texture, TextureSlot::Solid);
    EXPECT_FLOAT_EQ(frame.quads[0].w, 100.0f);
    EXPECT_FLOAT_EQ(frame.quads[0].h, 50.0f);

    // Explicit set_texture(0, ...) behaves the same.
    ImageView view2;
    view2.set_texture(0, 10, 10);
    Frame frame2 = draw_image_view(view2, 40.0f, 40.0f);
    ASSERT_EQ(frame2.quads.size(), 1u);
    EXPECT_EQ(frame2.quads[0].texture, TextureSlot::Solid);
}

TEST(ImageViewTest, FitModesComputeRects) {
    // Bounds 200x100, image 64x32 (2:1).
    constexpr float BW = 200.0f, BH = 100.0f;
    constexpr int IW = 64, IH = 32;

    // Stretch: fills the bounds exactly.
    {
        ImageView v;
        v.set_texture(1, IW, IH);
        v.set_fit(ImageView::Fit::Stretch);
        Frame f = draw_image_view(v, BW, BH);
        ASSERT_EQ(f.quads.size(), 1u);
        EXPECT_FLOAT_EQ(f.quads[0].x, 0.0f);
        EXPECT_FLOAT_EQ(f.quads[0].y, 0.0f);
        EXPECT_FLOAT_EQ(f.quads[0].w, BW);
        EXPECT_FLOAT_EQ(f.quads[0].h, BH);
    }

    // Uniform: aspect preserved, centered (scale = min(200/64, 100/32) = 3.125).
    {
        ImageView v;
        v.set_texture(1, IW, IH);
        v.set_fit(ImageView::Fit::Uniform);
        Frame f = draw_image_view(v, BW, BH);
        ASSERT_EQ(f.quads.size(), 1u);
        const Quad& q = f.quads[0];
        const float expect_w = IW * (BH / IH); // 64 * 3.125 = 200
        const float expect_h = BH;             // height-limited
        EXPECT_FLOAT_EQ(q.w, expect_w);
        EXPECT_FLOAT_EQ(q.h, expect_h);
        // Aspect ratio of the drawn rect equals the image ratio.
        EXPECT_FLOAT_EQ(q.w / q.h, static_cast<float>(IW) / IH);
        // Centered in the bounds.
        EXPECT_FLOAT_EQ(q.x, (BW - q.w) * 0.5f);
        EXPECT_FLOAT_EQ(q.y, (BH - q.h) * 0.5f);
    }

    // Center: native size centered; smaller than bounds -> full image shown.
    {
        ImageView v;
        v.set_texture(1, IW, IH);
        v.set_fit(ImageView::Fit::Center);
        Frame f = draw_image_view(v, BW, BH);
        ASSERT_EQ(f.quads.size(), 1u);
        const Quad& q = f.quads[0];
        EXPECT_FLOAT_EQ(q.w, IW);
        EXPECT_FLOAT_EQ(q.h, IH);
        EXPECT_FLOAT_EQ(q.x, (BW - IW) * 0.5f);
        EXPECT_FLOAT_EQ(q.y, (BH - IH) * 0.5f);
        EXPECT_FLOAT_EQ(q.u0, 0.0f);
        EXPECT_FLOAT_EQ(q.u1, 1.0f);
    }

    // Center with the image larger than the bounds: clamped, UVs adjusted.
    {
        ImageView v;
        v.set_texture(1, 400, 400);
        v.set_fit(ImageView::Fit::Center);
        Frame f = draw_image_view(v, BW, BH);
        ASSERT_EQ(f.quads.size(), 1u);
        const Quad& q = f.quads[0];
        EXPECT_FLOAT_EQ(q.w, BW);
        EXPECT_FLOAT_EQ(q.h, BH);
        EXPECT_FLOAT_EQ(q.x, 0.0f);
        EXPECT_FLOAT_EQ(q.y, 0.0f);
        // Visible window is the middle 200x100 of the 400x400 image.
        EXPECT_FLOAT_EQ(q.u0, 0.25f);
        EXPECT_FLOAT_EQ(q.u1, 0.75f);
        EXPECT_FLOAT_EQ(q.v0, 0.375f);
        EXPECT_FLOAT_EQ(q.v1, 0.625f);
    }
}

// ---------------------------------------------------------------------------
// Renderer texture registry (GL smoke; skips without a driver)
// ---------------------------------------------------------------------------

TEST(RendererTextureRegistryTest, UploadAndRender) {
    Window::enable_dpi_awareness();

    Window window;
    WindowConfig cfg;
    cfg.title = L"MGUI texture registry smoke";
    cfg.width = 128;
    cfg.height = 128;
    cfg.resizable = false;
    ASSERT_TRUE(window.create(cfg)) << "window creation failed";
    window.show();

    platform::GlContext gl;
    if (!gl.create(window.handle(), 0)) {
        GTEST_SKIP() << "OpenGL 3.3 context unavailable on this machine";
    }
    gl.make_current();
    gl.set_vsync(false);

    Renderer renderer;
    ASSERT_TRUE(renderer.init(gl));

    // 2x2 red texture.
    const uint8_t red[2 * 2 * 4] = {
        255, 0, 0, 255, 255, 0, 0, 255,
        255, 0, 0, 255, 255, 0, 0, 255,
    };
    const uint32_t tex = renderer.upload_texture(gl, red, 2, 2);
    ASSERT_NE(tex, 0u) << "upload_texture failed";

    // Frame mixing an Image quad, a solid quad and an unknown-handle Image
    // quad (must fall back to solid, never crash or misbind).
    Frame frame;
    frame.width = 128;
    frame.height = 128;
    frame.frame_id = 1;
    frame.quads.push_back(Quad{}); // solid background
    frame.quads.back().w = 128;
    frame.quads.back().h = 128;
    Quad img;
    img.texture = TextureSlot::Image;
    img.texture_id = tex;
    img.x = 10; img.y = 10; img.w = 64; img.h = 64;
    frame.quads.push_back(img);
    Quad unknown = img;
    unknown.texture_id = 999999; // never uploaded
    unknown.x = 80;
    frame.quads.push_back(unknown);

    renderer.render(gl, frame);
    EXPECT_EQ(glGetError(), 0u) << "GL error after rendering image frame";

    // Releasing frees the texture; rendering again still works.
    renderer.release_texture(gl, tex);
    renderer.render(gl, frame);
    EXPECT_EQ(glGetError(), 0u);

    renderer.shutdown(gl);
    EXPECT_EQ(glGetError(), 0u);

    gl.destroy();
    window.destroy();
}