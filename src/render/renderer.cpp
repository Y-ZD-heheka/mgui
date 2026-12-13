#include "mgui/render/renderer.hpp"

#include <algorithm>
#include <cstdint>

namespace mgui::render {

namespace {

constexpr const char* kVertexShader = R"glsl(
#version 330 core
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUV;
layout(location = 2) in vec4 aColor;
layout(location = 3) in vec4 aMeta0; // radius, cx, cy (fragcoord space), hw
layout(location = 4) in float aHH;
uniform vec2 uScreenSize;
out vec2 vUV;
out vec4 vColor;
out vec4 vMeta0;
out float vHH;
void main() {
    vUV = aUV;
    vColor = aColor;
    vMeta0 = aMeta0;
    vHH = aHH;
    vec2 ndc = (aPos / uScreenSize) * 2.0 - 1.0;
    gl_Position = vec4(ndc.x, -ndc.y, 0.0, 1.0); // pixel space is y-down
}
)glsl";

constexpr const char* kFragmentShader = R"glsl(
#version 330 core
in vec2 vUV;
in vec4 vColor;
in vec4 vMeta0;
in float vHH;
uniform sampler2D uTex;
out vec4 FragColor;

float sdRoundBox(vec2 p, vec2 b, float r) {
    vec2 q = abs(p) - b + r;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - r;
}

void main() {
    vec4 c = texture(uTex, vUV) * vColor;
    float radius = vMeta0.x;
    if (radius > 0.0) {
        vec2 p = gl_FragCoord.xy - vMeta0.yz;
        vec2 b = vec2(vMeta0.w, vHH);
        float d = sdRoundBox(p, b, radius);
        float w = max(fwidth(d), 1e-5);
        float cov = clamp(0.5 - d / w, 0.0, 1.0);
        c.a *= cov;
    }
    FragColor = c;
}
)glsl";

// The SDK's GL.h defines GL 1.1 constants as macros; anything it lacks is
// defined here (values from glcorearb.h). #ifndef guards keep both sets happy.
#ifndef GL_TRIANGLES
#define GL_TRIANGLES 0x0004
#endif
#ifndef GL_TEXTURE_2D
#define GL_TEXTURE_2D 0x0DE1
#endif
#ifndef GL_UNSIGNED_BYTE
#define GL_UNSIGNED_BYTE 0x1401
#endif
#ifndef GL_UNSIGNED_INT
#define GL_UNSIGNED_INT 0x1405
#endif
#ifndef GL_RGBA
#define GL_RGBA 0x1908
#endif
#ifndef GL_RGBA8
#define GL_RGBA8 0x8058
#endif
#ifndef GL_BGRA
#define GL_BGRA 0x80E1
#endif
#ifndef GL_ARRAY_BUFFER
#define GL_ARRAY_BUFFER 0x8892
#endif
#ifndef GL_ELEMENT_ARRAY_BUFFER
#define GL_ELEMENT_ARRAY_BUFFER 0x8893
#endif
#ifndef GL_STREAM_DRAW
#define GL_STREAM_DRAW 0x88E0
#endif
#ifndef GL_STATIC_DRAW
#define GL_STATIC_DRAW 0x88E4
#endif
#ifndef GL_TEXTURE_MIN_FILTER
#define GL_TEXTURE_MIN_FILTER 0x2801
#endif
#ifndef GL_TEXTURE_MAG_FILTER
#define GL_TEXTURE_MAG_FILTER 0x2800
#endif
#ifndef GL_TEXTURE_WRAP_S
#define GL_TEXTURE_WRAP_S 0x2802
#endif
#ifndef GL_TEXTURE_WRAP_T
#define GL_TEXTURE_WRAP_T 0x2803
#endif
#ifndef GL_LINEAR
#define GL_LINEAR 0x2601
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_SCISSOR_TEST
#define GL_SCISSOR_TEST 0x0C11
#endif
#ifndef GL_BLEND
#define GL_BLEND 0x0BE2
#endif
#ifndef GL_CULL_FACE
#define GL_CULL_FACE 0x0B44
#endif
#ifndef GL_DEPTH_TEST
#define GL_DEPTH_TEST 0x0B71
#endif
#ifndef GL_SRC_ALPHA
#define GL_SRC_ALPHA 0x0302
#endif
#ifndef GL_ONE_MINUS_SRC_ALPHA
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#endif
#ifndef GL_COLOR_BUFFER_BIT
#define GL_COLOR_BUFFER_BIT 0x4000
#endif
#ifndef GL_FLOAT
#define GL_FLOAT 0x1406
#endif
#ifndef GL_VERTEX_SHADER
#define GL_VERTEX_SHADER 0x8B31
#endif
#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER 0x8B30
#endif
#ifndef GL_COMPILE_STATUS
#define GL_COMPILE_STATUS 0x8B81
#endif
#ifndef GL_LINK_STATUS
#define GL_LINK_STATUS 0x8B82
#endif

GLuint compile_shader(platform::GlContext& gl, GLenum type, const char* src) {
    const auto& f = gl.gl();
    GLuint sh = f.glCreateShader(type);
    f.glShaderSource(sh, 1, &src, nullptr);
    f.glCompileShader(sh);
    GLint ok = 0;
    f.glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024] = {};
        f.glGetShaderInfoLog(sh, sizeof(log), nullptr, log);
        OutputDebugStringA(log);
        f.glDeleteShader(sh);
        return 0;
    }
    return sh;
}

} // namespace

bool Renderer::init(platform::GlContext& gl) {
    const auto& f = gl.gl();

    GLuint vs = compile_shader(gl, GL_VERTEX_SHADER, kVertexShader);
    GLuint fs = compile_shader(gl, GL_FRAGMENT_SHADER, kFragmentShader);
    if (!vs || !fs) return false;

    program_ = f.glCreateProgram();
    f.glAttachShader(program_, vs);
    f.glAttachShader(program_, fs);
    f.glLinkProgram(program_);
    f.glDeleteShader(vs);
    f.glDeleteShader(fs);

    GLint linked = 0;
    f.glGetProgramiv(program_, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[1024] = {};
        f.glGetProgramInfoLog(program_, sizeof(log), nullptr, log);
        OutputDebugStringA(log);
        f.glDeleteProgram(program_);
        program_ = 0;
        return false;
    }

    loc_screen_size_ = f.glGetUniformLocation(program_, "uScreenSize");
    loc_tex_ = f.glGetUniformLocation(program_, "uTex");

    f.glGenVertexArrays(1, &vao_);
    f.glGenBuffers(1, &vbo_);
    f.glGenBuffers(1, &ibo_);

    f.glBindVertexArray(vao_);
    f.glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    f.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_); // recorded into the VAO

    f.glEnableVertexAttribArray(0);
    f.glVertexAttribPointer(0, 2, GL_FLOAT, 0, kVertexStride, nullptr);
    f.glEnableVertexAttribArray(1);
    f.glVertexAttribPointer(1, 2, GL_FLOAT, 0, kVertexStride,
                            reinterpret_cast<const void*>(8));
    f.glEnableVertexAttribArray(2);
    f.glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, 1, kVertexStride,
                            reinterpret_cast<const void*>(16));
    f.glEnableVertexAttribArray(3);
    f.glVertexAttribPointer(3, 4, GL_FLOAT, 0, kVertexStride,
                            reinterpret_cast<const void*>(20));
    f.glEnableVertexAttribArray(4);
    f.glVertexAttribPointer(4, 1, GL_FLOAT, 0, kVertexStride,
                            reinterpret_cast<const void*>(36));

    // Solid 1x1 white texture for untextured quads.
    f.glGenTextures(1, &solid_tex_);
    f.glBindTexture(GL_TEXTURE_2D, solid_tex_);
    f.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    f.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    f.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    f.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    const uint8_t white[4] = {255, 255, 255, 255};
    f.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_BGRA, GL_UNSIGNED_BYTE,
                   white);

    f.glBindVertexArray(0);
    return true;
}

void Renderer::set_atlas(platform::GlContext& gl, const FontAtlas& atlas) {
    const auto& f = gl.gl();
    if (!atlas.valid()) return;
    if (!atlas_tex_) {
        f.glGenTextures(1, &atlas_tex_);
    }
    f.glBindTexture(GL_TEXTURE_2D, atlas_tex_);
    f.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    f.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    f.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    f.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    f.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, atlas.atlas_width(),
                   atlas.atlas_height(), 0, GL_RGBA, GL_UNSIGNED_BYTE,
                   atlas.pixels().data());
    f.glBindTexture(GL_TEXTURE_2D, 0);
}

uint32_t Renderer::reserve_texture_id() {
    std::lock_guard lk(texture_mutex_);
    uint32_t id = next_texture_id_++;
    if (id == 0) {
        // Wrapped around (unreachable in practice): skip the reserved value.
        id = next_texture_id_++;
    }
    return id;
}

bool Renderer::upload_texture_reserved(platform::GlContext& gl, uint32_t id,
                                       const uint8_t* rgba, int width,
                                       int height) {
    const auto& f = gl.gl();
    if (!rgba || width <= 0 || height <= 0 || id == 0) return false;

    GLuint tex = 0;
    f.glGenTextures(1, &tex);
    if (tex == 0) return false;

    f.glBindTexture(GL_TEXTURE_2D, tex);
    f.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    f.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    f.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    f.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    // Input is top-down RGBA8; glTexImage2D's first row lands at v=0, which
    // matches the frame's y-down UV convention (same as the font atlas).
    f.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA,
                   GL_UNSIGNED_BYTE, rgba);
    f.glBindTexture(GL_TEXTURE_2D, 0);

    {
        std::lock_guard lk(texture_mutex_);
        auto [it, inserted] = texture_registry_.emplace(id, tex);
        if (!inserted) {
            // Handle collision (caller error): keep the first registration
            // and drop the new texture to avoid a leak.
            f.glDeleteTextures(1, &tex);
            return false;
        }
    }
    return true;
}

uint32_t Renderer::upload_texture(platform::GlContext& gl, const uint8_t* rgba,
                                  int width, int height) {
    const uint32_t id = reserve_texture_id();
    if (!upload_texture_reserved(gl, id, rgba, width, height)) {
        std::lock_guard lk(texture_mutex_);
        texture_registry_.erase(id); // failed upload leaves no stale entry
        return 0;
    }
    return id;
}

void Renderer::release_texture(platform::GlContext& gl, uint32_t id) {
    const auto& f = gl.gl();
    GLuint tex = 0;
    {
        std::lock_guard lk(texture_mutex_);
        auto it = texture_registry_.find(id);
        if (it == texture_registry_.end()) return;
        tex = it->second;
        texture_registry_.erase(it);
    }
    if (tex != 0) f.glDeleteTextures(1, &tex);
}

bool Renderer::build_index_buffer(platform::GlContext& gl,
                                  std::size_t quad_count) {
    if (quad_count <= index_capacity_quads_) return true;
    const auto& f = gl.gl();

    std::size_t new_cap = std::max(quad_count, index_capacity_quads_ * 2);
    new_cap = std::max(new_cap, static_cast<std::size_t>(4096));

    std::vector<uint32_t> idx(new_cap * 6);
    for (std::size_t q = 0; q < new_cap; ++q) {
        uint32_t base = static_cast<uint32_t>(q * 4);
        uint32_t* p = idx.data() + q * 6;
        p[0] = base;
        p[1] = base + 1;
        p[2] = base + 2;
        p[3] = base + 2;
        p[4] = base + 3;
        p[5] = base;
    }

    f.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_);
    f.glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                   static_cast<platform::glptr>(idx.size() * sizeof(uint32_t)), idx.data(),
                   GL_STATIC_DRAW);
    index_capacity_quads_ = new_cap;
    return true;
}

void Renderer::render(platform::GlContext& gl, const Frame& frame) {
    const auto& f = gl.gl();
    if (!program_ || frame.quads.empty() || frame.width <= 0.0f ||
        frame.height <= 0.0f) {
        return;
    }

    // 1. Drop fully-clipped quads, preserving emission order. The draw loop
    // below batches consecutive same-texture runs, so paint order stays exact
    // (overlays must cover earlier text) and texture binds only switch at run
    // boundaries.
    order_scratch_.clear();
    for (std::size_t i = 0; i < frame.quads.size(); ++i) {
        if (frame.quads[i].clip_w != -1.0f) {
            order_scratch_.push_back(i);
        }
    }

    // 2. Expand to vertices in emission order.
    vertex_scratch_.resize(order_scratch_.size() * 4);
    std::size_t v = 0;
    for (std::size_t idx : order_scratch_) {
        const Quad& q = frame.quads[idx];
        const float cx = q.x + q.w * 0.5f;
        const float cy = frame.height - (q.y + q.h * 0.5f); // fragcoord: y up
        const float hw = q.w * 0.5f;
        const float hh = q.h * 0.5f;
        constexpr float dx[4] = {0, 1, 1, 0};
        constexpr float dy[4] = {0, 0, 1, 1};
        // Gradient interpolation factor per corner: 0 at the `color` end,
        // 1 at the `color2` end. GradientDir::None keeps t == 0 everywhere,
        // so non-gradient quads are bit-identical to the old expansion.
        const bool grad_v = q.grad == GradientDir::Vertical;
        const bool grad_h = q.grad == GradientDir::Horizontal;
        const bool grad = grad_v || grad_h;
        auto mix = [](uint8_t a, uint8_t b, float t) -> uint8_t {
            return static_cast<uint8_t>(
                static_cast<float>(a) + (static_cast<float>(b) - a) * t);
        };
        for (int k = 0; k < 4; ++k, ++v) {
            Vertex& vt = vertex_scratch_[v];
            vt.pos[0] = q.x + q.w * dx[k];
            vt.pos[1] = q.y + q.h * dy[k];
            vt.uv[0] = q.u0 + (q.u1 - q.u0) * dx[k];
            vt.uv[1] = q.v0 + (q.v1 - q.v0) * dy[k];
            const float t = grad ? (grad_v ? dy[k] : dx[k]) : 0.0f;
            vt.color[0] = grad ? mix(q.color.r, q.color2.r, t) : q.color.r;
            vt.color[1] = grad ? mix(q.color.g, q.color2.g, t) : q.color.g;
            vt.color[2] = grad ? mix(q.color.b, q.color2.b, t) : q.color.b;
            vt.color[3] = grad ? mix(q.color.a, q.color2.a, t) : q.color.a;
            vt.meta0[0] = q.radius;
            vt.meta0[1] = cx;
            vt.meta0[2] = cy;
            vt.meta0[3] = hw;
            vt.hh = hh;
        }
    }

    // 3. Index buffer (static pattern per quad position).
    if (!build_index_buffer(gl, order_scratch_.size())) return;

    // 4. Frame state.
    f.glViewport(0, 0, static_cast<GLsizei>(frame.width),
                 static_cast<GLsizei>(frame.height));
    f.glClearColor(clear_color_.rf(), clear_color_.gf(), clear_color_.bf(),
                   clear_color_.af());
    f.glClear(GL_COLOR_BUFFER_BIT);
    f.glEnable(GL_BLEND);
    f.glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    f.glDisable(GL_CULL_FACE);
    f.glDisable(GL_DEPTH_TEST);
    f.glEnable(GL_SCISSOR_TEST);

    f.glUseProgram(program_);
    if (loc_screen_size_ >= 0) {
        f.glUniform2f(loc_screen_size_, frame.width, frame.height);
    }

    f.glBindVertexArray(vao_);
    f.glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    f.glBufferData(GL_ARRAY_BUFFER,
                   static_cast<platform::glptr>(vertex_scratch_.size() * sizeof(Vertex)),
                   vertex_scratch_.data(), GL_STREAM_DRAW);

    // 5. Draw texture runs with per-quad scissor. Runs are keyed on
    // (slot, texture_id): Image quads of different textures must not batch
    // together. Binding resolves slot0 -> solid, slot1 -> atlas, slot2 ->
    // registry lookup; an unknown handle (upload not yet drained by the
    // render thread) falls back to the solid texture -- at most one frame of
    // placeholder, never a wrong-texture bind or a crash.
    std::size_t i = 0;
    float last_sx = -1e30f, last_sy = -1e30f, last_sw = -1e30f, last_sh = -1e30f;
    while (i < order_scratch_.size()) {
        const Quad& head = frame.quads[order_scratch_[i]];
        const uint8_t slot = static_cast<uint8_t>(head.texture);
        const uint32_t head_id = head.texture_id;
        std::size_t j = i;
        while (j < order_scratch_.size()) {
            const Quad& q = frame.quads[order_scratch_[j]];
            if (static_cast<uint8_t>(q.texture) != slot) break;
            if (slot == static_cast<uint8_t>(TextureSlot::Image) &&
                q.texture_id != head_id) {
                break;
            }
            ++j;
        }

        GLuint bound = solid_tex_;
        if (slot == static_cast<uint8_t>(TextureSlot::Atlas)) {
            bound = atlas_tex_;
        } else if (slot == static_cast<uint8_t>(TextureSlot::Image)) {
            GLuint tex = 0;
            {
                std::lock_guard lk(texture_mutex_);
                auto it = texture_registry_.find(head_id);
                if (it != texture_registry_.end()) tex = it->second;
            }
            if (tex != 0) bound = tex; // else: solid fallback (see above)
        }
        f.glBindTexture(GL_TEXTURE_2D, bound);
        if (loc_tex_ >= 0) {
            f.glUniform1i(loc_tex_, 0);
        }
        for (std::size_t k = i; k < j; ++k) {
            const Quad& q = frame.quads[order_scratch_[k]];
            float sx, sy, sw, sh;
            if (q.clip_w > 0.0f) {
                sx = q.clip_x;
                sy = frame.height - (q.clip_y + q.clip_h);
                sw = q.clip_w;
                sh = q.clip_h;
            } else {
                sx = 0;
                sy = 0;
                sw = frame.width;
                sh = frame.height;
            }
            if (sx != last_sx || sy != last_sy || sw != last_sw || sh != last_sh) {
                f.glScissor(static_cast<GLint>(sx), static_cast<GLint>(sy),
                            static_cast<GLsizei>(sw), static_cast<GLsizei>(sh));
                last_sx = sx;
                last_sy = sy;
                last_sw = sw;
                last_sh = sh;
            }
            f.glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT,
                             reinterpret_cast<const void*>(k * 6 * sizeof(uint32_t)));
        }
        i = j;
    }

    f.glBindVertexArray(0);
}

std::vector<uint8_t> Renderer::read_pixels_rgba(platform::GlContext& gl,
                                                int width, int height) {
    (void)gl;
    if (width <= 0 || height <= 0) return {};
    std::vector<uint8_t> buf(static_cast<size_t>(width) * height * 4);
    // glReadBuffer/glReadPixels are GL 1.0 entry points linked from opengl32.
    // Select the back buffer explicitly and use a format guaranteed valid in
    // the core profile (BGRA/UNSIGNED_BYTE is not).
    glReadBuffer(0x0405 /*GL_BACK*/);
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, buf.data());
    // Flip vertically: GL origin is bottom-left, PNG/files are top-down.
    for (int row = 0; row < height / 2; ++row) {
        std::swap_ranges(
            buf.begin() + static_cast<size_t>(row) * width * 4,
            buf.begin() + static_cast<size_t>(row + 1) * width * 4,
            buf.begin() + static_cast<size_t>(height - 1 - row) * width * 4);
    }
    return buf;
}

void Renderer::shutdown(platform::GlContext& gl) {
    const auto& f = gl.gl();
    if (program_) f.glDeleteProgram(program_);
    if (vao_) f.glDeleteVertexArrays(1, &vao_);
    if (vbo_) f.glDeleteBuffers(1, &vbo_);
    if (ibo_) f.glDeleteBuffers(1, &ibo_);
    if (solid_tex_) f.glDeleteTextures(1, &solid_tex_);
    if (atlas_tex_) f.glDeleteTextures(1, &atlas_tex_);
    {
        // Delete every dynamically uploaded image texture.
        std::lock_guard lk(texture_mutex_);
        for (auto& [id, tex] : texture_registry_) {
            if (tex != 0) f.glDeleteTextures(1, &tex);
        }
        texture_registry_.clear();
    }
    program_ = vao_ = vbo_ = ibo_ = solid_tex_ = atlas_tex_ = 0;
    index_capacity_quads_ = 0;
}

} // namespace mgui::render