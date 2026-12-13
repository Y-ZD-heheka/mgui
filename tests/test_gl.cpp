// Smoke test: window + OpenGL 3.3 context + shader compilation + one frame.
// Skips gracefully when no GL driver is available (headless CI).
#include "mgui/platform/gl_context.hpp"
#include "mgui/platform/window.hpp"
#include "mgui/render/font_atlas.hpp"
#include "mgui/render/renderer.hpp"
#include "mgui/render/render_context.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <string>

using namespace mgui;
using namespace mgui::platform;

TEST(GlSmokeTest, CreateContextAndRenderFrame) {
    Window::enable_dpi_awareness();

    Window window;
    WindowConfig cfg;
    cfg.title = L"MGUI GL smoke test";
    cfg.width = 320;
    cfg.height = 240;
    cfg.resizable = false;
    ASSERT_TRUE(window.create(cfg)) << "window creation failed";
    window.show();

    GlContext gl;
    if (!gl.create(window.handle(), 0)) {
        GTEST_SKIP() << "OpenGL 3.3 context unavailable on this machine";
    }
    gl.make_current();
    gl.set_vsync(false);

    const auto& f = gl.gl();

    // Compile a trivial pass-through shader.
    const char* vs_src = R"glsl(
        #version 330 core
        layout(location = 0) in vec2 aPos;
        void main() { gl_Position = vec4(aPos, 0.0, 1.0); }
    )glsl";
    const char* fs_src = R"glsl(
        #version 330 core
        out vec4 FragColor;
        void main() { FragColor = vec4(0.2, 0.6, 1.0, 1.0); }
    )glsl";

    auto compile = [&](GLenum type, const char* src) {
        GLuint sh = f.glCreateShader(type);
        f.glShaderSource(sh, 1, &src, nullptr);
        f.glCompileShader(sh);
        GLint ok = 0;
        f.glGetShaderiv(sh, 0x8B81 /*GL_COMPILE_STATUS*/, &ok);
        EXPECT_EQ(ok, 1) << "shader compilation failed";
        return sh;
    };

    GLuint vs = compile(0x8B31 /*GL_VERTEX_SHADER*/, vs_src);
    GLuint fs = compile(0x8B30 /*GL_FRAGMENT_SHADER*/, fs_src);
    GLuint prog = f.glCreateProgram();
    f.glAttachShader(prog, vs);
    f.glAttachShader(prog, fs);
    f.glLinkProgram(prog);
    GLint linked = 0;
    f.glGetProgramiv(prog, 0x8B82 /*GL_LINK_STATUS*/, &linked);
    EXPECT_EQ(linked, 1);

    // One triangle-ish frame.
    GLuint vao = 0, vbo = 0;
    f.glGenVertexArrays(1, &vao);
    f.glGenBuffers(1, &vbo);
    f.glBindVertexArray(vao);
    f.glBindBuffer(0x8892 /*GL_ARRAY_BUFFER*/, vbo);
    const float verts[] = {-0.8f, -0.8f, 0.8f, -0.8f, 0.0f, 0.8f};
    f.glBufferData(0x8892, sizeof(verts), verts, 0x88E0 /*GL_STATIC_DRAW*/);
    f.glEnableVertexAttribArray(0);
    f.glVertexAttribPointer(0, 2, 0x1406 /*GL_FLOAT*/, 0, 2 * sizeof(float), nullptr);

    f.glViewport(0, 0, 320, 240);
    f.glClearColor(0.1f, 0.1f, 0.12f, 1.0f);
    f.glClear(0x4000 /*GL_COLOR_BUFFER_BIT*/);
    f.glUseProgram(prog);
    glDrawArrays(0x0005 /*GL_TRIANGLES*/, 0, 3); // GL 1.1 entry, linked from opengl32
    gl.swap_buffers();

    EXPECT_EQ(glGetError(), 0u) << "GL error after frame";

    f.glDeleteProgram(prog);
    f.glDeleteShader(vs);
    f.glDeleteShader(fs);
    f.glDeleteBuffers(1, &vbo);
    f.glDeleteVertexArrays(1, &vao);
    gl.destroy();
    window.destroy();
}

TEST(GlSmokeTest, WindowPumpAndSize) {
    Window::enable_dpi_awareness();
    Window window;
    WindowConfig cfg;
    cfg.width = 400;
    cfg.height = 300;
    ASSERT_TRUE(window.create(cfg));

    bool resized = false;
    window.on_resize = [&](const ResizeEvent& ev) {
        resized = ev.width > 0 && ev.height > 0;
    };
    window.pump_messages();
    Vec2 size = window.client_size();
    EXPECT_GT(size.x, 0.f);
    EXPECT_GT(size.y, 0.f);
    window.destroy();
    (void)resized;
}

// ---------------------------------------------------------------------------
// Gradient rendering: per-vertex color interpolation through the existing
// batched-quad path (vertex color attribute and shaders unchanged).
// ---------------------------------------------------------------------------

TEST(GlGradientTest, VerticalGradientInterpolatesTopToBottom) {
    Window::enable_dpi_awareness();
    Window window;
    WindowConfig cfg;
    cfg.title = L"MGUI gradient test";
    cfg.width = 64;
    cfg.height = 64;
    cfg.resizable = false;
    ASSERT_TRUE(window.create(cfg));
    window.show();

    GlContext gl;
    if (!gl.create(window.handle(), 0)) {
        GTEST_SKIP() << "OpenGL 3.3 context unavailable on this machine";
    }
    gl.make_current();
    gl.set_vsync(false);

    render::Renderer renderer;
    ASSERT_TRUE(renderer.init(gl));
    renderer.set_clear_color({0, 0, 0, 255});

    constexpr int W = 64, H = 64;
    render::FontAtlas atlas; // solid quads need no atlas
    render::Frame frame;
    render::RenderContext rc(atlas);
    rc.begin_frame(frame, static_cast<float>(W), static_cast<float>(H));
    rc.gradient_rect(0, 0, static_cast<float>(W), static_cast<float>(H),
                     {255, 0, 0, 255}, {0, 0, 255, 255},
                     render::GradientDir::Vertical);
    rc.end_frame();
    renderer.render(gl, frame);

    std::vector<uint8_t> px = renderer.read_pixels_rgba(gl, W, H);
    ASSERT_EQ(px.size(), static_cast<size_t>(W) * H * 4);
    // read_pixels_rgba returns top-down rows.
    auto at = [&](int x, int y) -> const uint8_t* {
        return px.data() + (static_cast<size_t>(y) * W + x) * 4;
    };

    // Top row ~ red, bottom row ~ blue, middle ~ midpoint. Pixel centers
    // sit half a pixel off the exact endpoints, hence the tolerance.
    const uint8_t* top = at(W / 2, 0);
    const uint8_t* mid = at(W / 2, H / 2);
    const uint8_t* bot = at(W / 2, H - 1);
    EXPECT_NEAR(top[0], 255, 4); // R
    EXPECT_NEAR(top[2], 0, 4);   // B
    EXPECT_NEAR(mid[0], 127, 6);
    EXPECT_NEAR(mid[2], 127, 6);
    EXPECT_NEAR(bot[0], 0, 4);
    EXPECT_NEAR(bot[2], 255, 4);

    renderer.shutdown(gl);
    gl.destroy();
    window.destroy();
}

TEST(GlGradientTest, NonGradientQuadIgnoresColor2) {
    Window::enable_dpi_awareness();
    Window window;
    WindowConfig cfg;
    cfg.title = L"MGUI solid regression test";
    cfg.width = 32;
    cfg.height = 32;
    cfg.resizable = false;
    ASSERT_TRUE(window.create(cfg));
    window.show();

    GlContext gl;
    if (!gl.create(window.handle(), 0)) {
        GTEST_SKIP() << "OpenGL 3.3 context unavailable on this machine";
    }
    gl.make_current();
    gl.set_vsync(false);

    render::Renderer renderer;
    ASSERT_TRUE(renderer.init(gl));
    renderer.set_clear_color({0, 0, 0, 255});

    constexpr int W = 32, H = 32;
    render::FontAtlas atlas;
    render::Frame frame;
    render::RenderContext rc(atlas);
    rc.begin_frame(frame, static_cast<float>(W), static_cast<float>(H));
    rc.solid_rect(0, 0, static_cast<float>(W), static_cast<float>(H),
                  {10, 200, 10, 255});
    // grad stays None: a stale color2 must be ignored, matching the
    // pre-gradient renderer behavior exactly.
    frame.quads.back().color2 = {255, 0, 255, 128};
    rc.end_frame();
    renderer.render(gl, frame);

    std::vector<uint8_t> px = renderer.read_pixels_rgba(gl, W, H);
    ASSERT_EQ(px.size(), static_cast<size_t>(W) * H * 4);
    for (size_t i = 0; i < px.size(); i += 4) {
        EXPECT_EQ(px[i], 10);
        EXPECT_EQ(px[i + 1], 200);
        EXPECT_EQ(px[i + 2], 10);
        EXPECT_EQ(px[i + 3], 255);
    }

    renderer.shutdown(gl);
    gl.destroy();
    window.destroy();
}