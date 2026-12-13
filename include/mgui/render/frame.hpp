// Frame data shared between the UI thread (producer) and the render thread
// (consumer). A frame is a flat list of textured/solid quads in pixel space
// (y down). The render thread expands these into GPU vertices.
#pragma once

#include <cstdint>
#include <vector>

namespace mgui::render {

struct Color {
    uint8_t r = 0, g = 0, b = 0, a = 255;

    constexpr Color() = default;
    constexpr Color(uint8_t r_, uint8_t g_, uint8_t b_, uint8_t a_ = 255)
        : r(r_), g(g_), b(b_), a(a_) {}

    constexpr float rf() const { return r / 255.0f; }
    constexpr float gf() const { return g / 255.0f; }
    constexpr float bf() const { return b / 255.0f; }
    constexpr float af() const { return a / 255.0f; }
};

// Texture slots understood by the renderer.
enum class TextureSlot : uint8_t { Solid = 0, Atlas = 1, Image = 2 };

// Gradient direction for Quad::grad. The renderer interpolates per-vertex
// colors between `color` (t=0) and `color2` (t=1) along the axis.
enum class GradientDir : uint8_t {
    None = 0,   // uniform `color` (default; identical to the old behavior)
    Vertical = 1,   // top -> bottom
    Horizontal = 2, // left -> right
};

struct Quad {
    float x = 0, y = 0, w = 0, h = 0;      // rect in pixels, y down
    Color color;
    Color color2;                          // gradient end color (grad != None)
    GradientDir grad = GradientDir::None;
    TextureSlot texture = TextureSlot::Solid;
    uint32_t texture_id = 0;               // registry handle (Image slot only; 0 = none)
    float u0 = 0, v0 = 0, u1 = 1, v1 = 1;  // atlas UVs (Atlas slot only)
    float radius = 0;                      // SDF corner radius, 0 = square
    // Scissor clip in pixels, y down. w == 0 means "no clipping".
    float clip_x = 0, clip_y = 0, clip_w = 0, clip_h = 0;
};

struct Frame {
    float width = 0, height = 0;
    // steady_clock milliseconds stamped by the UI thread at publish time;
    // the render thread uses it for handoff latency stats.
    uint64_t publish_t = 0;
    // steady_clock ms of the most recent input event folded into this frame
    // (0 if none); used for input-to-pixel latency stats.
    uint64_t input_t = 0;
    uint64_t frame_id = 0;
    std::vector<Quad> quads;

    void clear() {
        quads.clear();
        width = 0;
        height = 0;
        publish_t = 0;
        input_t = 0;
    }
};

} // namespace mgui::render