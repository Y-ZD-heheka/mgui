// UI-thread side draw-command builder. Widgets emit quads/text into a Frame;
// the render thread later expands and draws them. One RenderContext per
// frame, owned by the UI thread.
#pragma once

#include "mgui/render/font_atlas.hpp"
#include "mgui/render/frame.hpp"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace mgui::render {

class RenderContext {
public:
    explicit RenderContext(const FontAtlas& atlas) : atlas_(&atlas) {}

    void begin_frame(Frame& frame, float width, float height) {
        frame_ = &frame;
        frame.clear();
        frame.width = width;
        frame.height = height;
        clip_stack_.clear();
    }

    void end_frame() { frame_ = nullptr; }

    void solid_rect(float x, float y, float w, float h, Color color,
                    float radius = 0.0f) {
        if (!frame_) return;
        Quad q;
        q.x = x; q.y = y; q.w = w; q.h = h;
        q.color = color;
        q.texture = TextureSlot::Solid;
        q.radius = radius;
        apply_clip(q);
        frame_->quads.push_back(q);
    }

    // Rect with a linear color gradient: `from` at the start of the axis,
    // `to` at the end. dir Vertical interpolates top -> bottom, Horizontal
    // left -> right. The renderer expands this into per-vertex colors (the
    // vertex color attribute already exists); no new render path.
    void gradient_rect(float x, float y, float w, float h, Color from, Color to,
                       GradientDir dir, float radius = 0.0f) {
        if (!frame_) return;
        Quad q;
        q.x = x; q.y = y; q.w = w; q.h = h;
        q.color = from;
        q.color2 = to;
        q.grad = dir;
        q.texture = TextureSlot::Solid;
        q.radius = radius;
        apply_clip(q);
        frame_->quads.push_back(q);
    }

    void atlas_rect(float x, float y, float w, float h, Color color,
                    float u0, float v0, float u1, float v1,
                    float radius = 0.0f) {
        if (!frame_) return;
        Quad q;
        q.x = x; q.y = y; q.w = w; q.h = h;
        q.color = color;
        q.texture = TextureSlot::Atlas;
        q.u0 = u0; q.v0 = v0; q.u1 = u1; q.v1 = v1;
        q.radius = radius;
        apply_clip(q);
        frame_->quads.push_back(q);
    }

    // Draws a dynamically uploaded image texture (Renderer::upload_texture
    // handle). Defaults to full 0..1 UVs; texture_id 0 means "no texture"
    // and the renderer falls back to the solid color.
    void image_rect(uint32_t texture_id, float x, float y, float w, float h,
                    Color color, float u0 = 0.0f, float v0 = 0.0f,
                    float u1 = 1.0f, float v1 = 1.0f,
                    float radius = 0.0f) {
        if (!frame_) return;
        Quad q;
        q.x = x; q.y = y; q.w = w; q.h = h;
        q.color = color;
        q.texture = TextureSlot::Image;
        q.texture_id = texture_id;
        q.u0 = u0; q.v0 = v0; q.u1 = u1; q.v1 = v1;
        q.radius = radius;
        apply_clip(q);
        frame_->quads.push_back(q);
    }

    // Draws UTF-8 text with the pen at (x, baseline_y). Non-ASCII codepoints
    // are skipped (the baked atlas covers ASCII 32..126).
    void text(std::string_view utf8, float x, float baseline_y, Color color,
              float scale = 1.0f) {
        if (!frame_ || !atlas_ || !atlas_->valid()) return;
        float pen_x = x;
        size_t i = 0;
        while (i < utf8.size()) {
            unsigned char c = static_cast<unsigned char>(utf8[i]);
            size_t seq_len = utf8_seq_len(c);
            if (seq_len > 1 && i + seq_len <= utf8.size()) {
                // Multi-byte sequence: decode if it fits the atlas range.
                uint32_t cp = decode_utf8(utf8.substr(i, seq_len));
                i += seq_len;
                if (cp >= FontAtlas::kFirstChar && cp <= FontAtlas::kLastChar) {
                    pen_x = emit_glyph(static_cast<char32_t>(cp), pen_x,
                                       baseline_y, color, scale);
                } else {
                    pen_x += atlas_->pixel_size() * 0.5f * scale;
                }
                continue;
            }
            i += 1;
            if (c >= FontAtlas::kFirstChar && c <= FontAtlas::kLastChar) {
                pen_x = emit_glyph(static_cast<char32_t>(c), pen_x, baseline_y,
                                   color, scale);
            }
        }
    }

    // Shared advance model: codepoints inside the baked atlas range (ASCII
    // 32..126) bill their glyph advance, any other codepoint bills half the
    // pixel size (the atlas covers ASCII only). text_width() delegates here
    // and text()'s pen loop follows the same rules, so measurement and
    // drawing cannot diverge. The old per-byte billing made text_width()
    // diverge from text()'s pen: a 3-byte CJK codepoint advanced the pen
    // once while measurement charged it three times. Lone out-of-range
    // bytes bill nothing, mirroring text()'s pen, which skips them
    // without advancing.
    static float measure_text(std::string_view utf8, const FontAtlas& atlas,
                              float scale = 1.0f) {
        if (!atlas.valid()) return 0.0f;
        float total = 0.0f;
        size_t i = 0;
        while (i < utf8.size()) {
            unsigned char c = static_cast<unsigned char>(utf8[i]);
            size_t seq_len = utf8_seq_len(c);
            if (seq_len > 1 && i + seq_len <= utf8.size()) {
                uint32_t cp = decode_utf8(utf8.substr(i, seq_len));
                i += seq_len;
                if (cp >= FontAtlas::kFirstChar && cp <= FontAtlas::kLastChar) {
                    total += atlas.glyph(static_cast<char32_t>(cp)).advance *
                             scale;
                } else {
                    total += atlas.pixel_size() * 0.5f * scale;
                }
                continue;
            }
            i += 1;
            if (c >= FontAtlas::kFirstChar && c <= FontAtlas::kLastChar) {
                total += atlas.glyph(static_cast<char32_t>(c)).advance * scale;
            }
        }
        return total;
    }

    // Measured width of `utf8` -- must equal the pen advance text() applies
    // to the same string (widgets position text with one and lay out with
    // the other; any divergence desyncs centering and hit tests).
    float text_width(std::string_view utf8, float scale = 1.0f) const {
        if (!atlas_ || !atlas_->valid()) return 0.0f;
        return measure_text(utf8, *atlas_, scale);
    }

    // Returns `utf8` truncated with a trailing "..." so the rendered width
    // fits within max_w (same advance model as text_width). Text that
    // already fits is returned unchanged. When even "..." cannot fit, the
    // longest prefix that fits max_w is returned without a marker: the
    // result never renders wider than max_w. Truncation only ever happens
    // at codepoint boundaries (UTF-8 sequences stay intact).
    std::string ellipsized(std::string_view utf8, float max_w,
                           float scale = 1.0f) const {
        if (!atlas_ || !atlas_->valid() || max_w <= 0.0f) return {};
        if (text_width(utf8, scale) <= max_w) return std::string(utf8);
        const float dots_w = text_width("...", scale);
        float pen = 0.0f;
        size_t i = 0;
        size_t keep = 0;       // longest prefix whose width + "..." fits
        size_t keep_plain = 0; // longest prefix that fits (dots too wide)
        while (i < utf8.size()) {
            unsigned char c = static_cast<unsigned char>(utf8[i]);
            size_t seq_len = utf8_seq_len(c);
            if (seq_len > 1 && i + seq_len <= utf8.size()) {
                uint32_t cp = decode_utf8(utf8.substr(i, seq_len));
                i += seq_len;
                if (cp >= FontAtlas::kFirstChar && cp <= FontAtlas::kLastChar) {
                    pen += atlas_->glyph(static_cast<char32_t>(cp)).advance *
                           scale;
                } else {
                    pen += atlas_->pixel_size() * 0.5f * scale;
                }
            } else {
                i += 1;
                if (c >= FontAtlas::kFirstChar && c <= FontAtlas::kLastChar) {
                    pen += atlas_->glyph(static_cast<char32_t>(c)).advance *
                           scale;
                }
            }
            if (pen <= max_w) keep_plain = i;
            if (pen + dots_w <= max_w) keep = i;
        }
        if (dots_w > max_w) return std::string(utf8.substr(0, keep_plain));
        return std::string(utf8.substr(0, keep)) + "...";
    }

    void push_clip(float x, float y, float w, float h) {
        clip_stack_.emplace_back(x, y, w, h);
    }

    void pop_clip() {
        if (!clip_stack_.empty()) clip_stack_.pop_back();
    }

    float frame_width() const { return frame_ ? frame_->width : 0.0f; }
    float frame_height() const { return frame_ ? frame_->height : 0.0f; }

private:
    struct ClipRect {
        float x, y, w, h;
    };

    static size_t utf8_seq_len(unsigned char b) {
        if (b < 0x80) return 1;
        if ((b & 0xE0) == 0xC0) return 2;
        if ((b & 0xF0) == 0xE0) return 3;
        if ((b & 0xF8) == 0xF0) return 4;
        return 1; // invalid lead byte: skip
    }

    static uint32_t decode_utf8(std::string_view s) {
        uint32_t cp = 0;
        size_t n = utf8_seq_len(static_cast<unsigned char>(s[0]));
        if (n == 2) cp = s[0] & 0x1F;
        else if (n == 3) cp = s[0] & 0x0F;
        else if (n == 4) cp = s[0] & 0x07;
        for (size_t k = 1; k < n; ++k) {
            if (k >= s.size()) return 0;
            cp = (cp << 6) | (s[k] & 0x3F);
        }
        return cp;
    }

    float emit_glyph(char32_t cp, float pen_x, float baseline_y, Color color,
                     float scale) {
        const GlyphInfo& g = atlas_->glyph(cp);
        Quad q;
        q.x = pen_x;
        q.y = baseline_y - g.baseline_offset * scale;
        q.w = g.cell_w * scale;
        q.h = g.cell_h * scale;
        q.color = color;
        q.texture = TextureSlot::Atlas;
        q.u0 = g.u0; q.v0 = g.v0; q.u1 = g.u1; q.v1 = g.v1;
        apply_clip(q);
        frame_->quads.push_back(q);
        return pen_x + g.advance * scale;
    }

    void apply_clip(Quad& q) const {
        if (clip_stack_.empty()) {
            q.clip_w = 0; // no clipping
            return;
        }
        // Intersection of all active clips.
        float x0 = 0, y0 = 0;
        float x1 = frame_ ? frame_->width : 0;
        float y1 = frame_ ? frame_->height : 0;
        for (const ClipRect& c : clip_stack_) {
            x0 = std::max(x0, c.x);
            y0 = std::max(y0, c.y);
            x1 = std::min(x1, c.x + c.w);
            y1 = std::min(y1, c.y + c.h);
        }
        if (x1 <= x0 || y1 <= y0) {
            q.clip_w = -1; // fully clipped: renderer skips this quad
            return;
        }
        q.clip_x = x0; q.clip_y = y0;
        q.clip_w = x1 - x0; q.clip_h = y1 - y0;
    }

    Frame* frame_ = nullptr;
    const FontAtlas* atlas_;
    std::vector<ClipRect> clip_stack_;
};

} // namespace mgui::render