// Render-thread side OpenGL renderer. Expands semantic frames into GPU
// vertices, batches by texture, applies per-quad SDF rounded corners and
// scissor clipping. The GL context must be current on the calling thread.
#pragma once

#include "mgui/platform/gl_context.hpp"
#include "mgui/render/font_atlas.hpp"
#include "mgui/render/frame.hpp"

#include <mutex>
#include <unordered_map>
#include <vector>

namespace mgui::render {

class Renderer {
public:
    // Creates shader program, VAO/VBO and the solid-color texture.
    bool init(platform::GlContext& gl);

    // Uploads (or re-uploads) the font atlas texture.
    void set_atlas(platform::GlContext& gl, const FontAtlas& atlas);

    // ---- Dynamic image textures (TextureSlot::Image) ----
    // Assigns a registry handle without touching GL. Thread-safe: the UI
    // thread may reserve ids for queued uploads while the render thread
    // renders. Handle 0 is reserved and never returned.
    uint32_t reserve_texture_id();

    // Uploads top-down RGBA8 pixels as a new texture under a previously
    // reserved handle. Render thread only (GL context must be current).
    // Returns false on invalid input or GL failure.
    bool upload_texture_reserved(platform::GlContext& gl, uint32_t id,
                                 const uint8_t* rgba, int width, int height);

    // Convenience: reserve + upload in one call. Render thread only.
    // Returns the handle, or 0 on failure.
    uint32_t upload_texture(platform::GlContext& gl, const uint8_t* rgba,
                            int width, int height);

    // Deletes the texture registered under `id` (no-op for unknown ids).
    // Render thread only. Textures otherwise live until shutdown().
    void release_texture(platform::GlContext& gl, uint32_t id);

    // Draws one frame. No-op for empty/zero-size frames.
    void render(platform::GlContext& gl, const Frame& frame);

    // Reads the back buffer (call before SwapBuffers). Returns top-down RGBA
    // rows; empty on failure. Explicitly selects GL_BACK and uses the
    // core-profile-safe RGBA/UNSIGNED_BYTE combination.
    std::vector<uint8_t> read_pixels_rgba(platform::GlContext& gl, int width,
                                          int height);

    void shutdown(platform::GlContext& gl);

    void set_clear_color(Color c) { clear_color_ = c; }

    bool valid() const { return program_ != 0; }

private:
    // 40 bytes: pos(2f) uv(2f) color(4ub) meta0(4f: radius, cx, cy, hw) hh(1f)
    struct Vertex {
        float pos[2];     // offset 0
        float uv[2];      // offset 8
        uint8_t color[4]; // offset 16
        float meta0[4];   // offset 20: radius, center.x, center.y (fragcoord), hw
        float hh;         // offset 36: half height
    };
    static constexpr int kVertexStride = 40;

    bool build_index_buffer(platform::GlContext& gl, std::size_t quad_count);

    GLuint program_ = 0;
    GLuint vao_ = 0;
    GLuint vbo_ = 0;
    GLuint ibo_ = 0;
    GLuint solid_tex_ = 0;
    GLuint atlas_tex_ = 0;
    GLint loc_screen_size_ = -1;
    GLint loc_tex_ = -1;
    Color clear_color_{24, 24, 28, 255};

    // Image-texture registry: handle -> GL texture name. Mutex-guarded so
    // reserve_texture_id() can run on the UI thread while the render thread
    // renders/reads. Cleared (and all GL textures deleted) in shutdown().
    std::mutex texture_mutex_;
    std::unordered_map<uint32_t, GLuint> texture_registry_;
    uint32_t next_texture_id_ = 1; // 0 is reserved ("no texture")

    std::vector<Vertex> vertex_scratch_;
    std::vector<std::size_t> order_scratch_;
    std::size_t index_capacity_quads_ = 0;
};

} // namespace mgui::render