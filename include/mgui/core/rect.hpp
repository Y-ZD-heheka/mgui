#pragma once

#include "mgui/core/event.hpp"

#include <algorithm>

namespace mgui {

struct RectF {
    float x = 0, y = 0, w = 0, h = 0;

    constexpr RectF() = default;
    constexpr RectF(float x_, float y_, float w_, float h_)
        : x(x_), y(y_), w(w_), h(h_) {}

    constexpr bool contains(Vec2 p) const {
        return p.x >= x && p.x < x + w && p.y >= y && p.y < y + h;
    }

    constexpr float left() const { return x; }
    constexpr float top() const { return y; }
    constexpr float right() const { return x + w; }
    constexpr float bottom() const { return y + h; }
    constexpr float center_x() const { return x + w * 0.5f; }
    constexpr float center_y() const { return y + h * 0.5f; }

    constexpr RectF intersected(const RectF& o) const {
        float x0 = std::max(x, o.x);
        float y0 = std::max(y, o.y);
        float x1 = std::min(right(), o.right());
        float y1 = std::min(bottom(), o.bottom());
        if (x1 <= x0 || y1 <= y0) return {};
        return {x0, y0, x1 - x0, y1 - y0};
    }
};

} // namespace mgui