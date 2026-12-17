// PS5 Themes app - a glyph's distance field, drawn from its outline.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "themes/outline.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace themes::outline
{
namespace
{

struct Segment
{
    float x0, y0, x1, y1;
};

// Pieces about a pixel long (a curve's control polygon is never shorter than the curve).
int pieces(float polygon) { return std::clamp(static_cast<int>(std::ceil(polygon)), 1, 64); }

float length(float ax, float ay, float bx, float by) { return std::hypot(bx - ax, by - ay); }

std::vector<Segment> segments(const std::vector<Step> &steps, float scale)
{
    std::vector<Segment> out;
    float pen_x = 0, pen_y = 0, start_x = 0, start_y = 0;
    const auto to = [&](float x, float y) {
        if (x != pen_x || y != pen_y)
            out.push_back({pen_x, pen_y, x, y});
        pen_x = x, pen_y = y;
    };
    for (const Step &s : steps)
    {
        // y flips: the font's y goes up, the picture's down
        const float x = s.x * scale, y = -s.y * scale, cx = s.cx * scale, cy = -s.cy * scale;
        const float cx1 = s.cx1 * scale, cy1 = -s.cy1 * scale;
        const float ax = pen_x, ay = pen_y;
        switch (s.kind)
        {
        case Step::move:
            to(start_x, start_y); // (an open contour is closed, as filling it would)
            pen_x = start_x = x, pen_y = start_y = y;
            break;
        case Step::line:
            to(x, y);
            break;
        case Step::quad:
            for (int i = 1, n = pieces(length(ax, ay, cx, cy) + length(cx, cy, x, y)); i <= n; ++i)
            {
                const float t = static_cast<float>(i) / n, u = 1 - t;
                to(u * u * ax + 2 * u * t * cx + t * t * x, u * u * ay + 2 * u * t * cy + t * t * y);
            }
            break;
        case Step::cubic:
            for (int i = 1, n = pieces(length(ax, ay, cx, cy) + length(cx, cy, cx1, cy1) + length(cx1, cy1, x, y));
                 i <= n; ++i)
            {
                const float t = static_cast<float>(i) / n, u = 1 - t;
                const float a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, d = t * t * t;
                to(a * ax + b * cx + c * cx1 + d * x, a * ay + b * cy + c * cy1 + d * y);
            }
            break;
        }
    }
    to(start_x, start_y);
    return out;
}

} // namespace

std::vector<unsigned char> sdf(const std::vector<Step> &steps, float scale, int x0, int y0, int w, int h, float per_px)
{
    if (w <= 0 || h <= 0 || per_px <= 0)
        return {};
    const std::vector<Segment> lines = segments(steps, scale);
    // Farther than this every value is 0 or 255 anyway, so each line only measures the pixels near it.
    const float reach = 128.0f / per_px + 1;
    std::vector<float> nearest(static_cast<std::size_t>(w) * h, reach * reach);
    for (const Segment &g : lines)
    {
        const float dx = g.x1 - g.x0, dy = g.y1 - g.y0, d2 = dx * dx + dy * dy;
        const int left = std::max(0, static_cast<int>(std::floor(std::min(g.x0, g.x1) - reach)) - x0);
        const int right = std::min(w - 1, static_cast<int>(std::ceil(std::max(g.x0, g.x1) + reach)) - x0);
        const int top = std::max(0, static_cast<int>(std::floor(std::min(g.y0, g.y1) - reach)) - y0);
        const int bottom = std::min(h - 1, static_cast<int>(std::ceil(std::max(g.y0, g.y1) + reach)) - y0);
        for (int row = top; row <= bottom; ++row)
            for (int col = left; col <= right; ++col)
            {
                const float px = static_cast<float>(x0 + col) + 0.5f - g.x0, py = static_cast<float>(y0 + row) + 0.5f - g.y0;
                const float t = std::clamp((px * dx + py * dy) / d2, 0.0f, 1.0f);
                const float ex = px - t * dx, ey = py - t * dy;
                float &best = nearest[static_cast<std::size_t>(row) * w + col];
                best = std::min(best, ex * ex + ey * ey);
            }
    }

    std::vector<unsigned char> out(nearest.size());
    std::vector<std::pair<float, int>> crossings;
    for (int row = 0; row < h; ++row)
    {
        // Where the row's centre line crosses the outline, and which way: the winding number at a pixel is the sum
        // of the crossings left of its centre.
        const float sy = static_cast<float>(y0 + row) + 0.5f;
        crossings.clear();
        for (const Segment &g : lines)
            if ((g.y0 <= sy) != (g.y1 <= sy))
                crossings.emplace_back(g.x0 + (sy - g.y0) * (g.x1 - g.x0) / (g.y1 - g.y0), g.y1 > g.y0 ? 1 : -1);
        std::sort(crossings.begin(), crossings.end());
        int winding = 0;
        std::size_t next = 0;
        for (int col = 0; col < w; ++col)
        {
            const float sx = static_cast<float>(x0 + col) + 0.5f;
            for (; next < crossings.size() && crossings[next].first < sx; ++next)
                winding += crossings[next].second;
            const std::size_t at = static_cast<std::size_t>(row) * w + col;
            const float distance = std::sqrt(nearest[at]);
            const float value = 128.0f + per_px * (winding != 0 ? distance : -distance);
            out[at] = static_cast<unsigned char>(std::clamp(value, 0.0f, 255.0f));
        }
    }
    return out;
}

} // namespace themes::outline
