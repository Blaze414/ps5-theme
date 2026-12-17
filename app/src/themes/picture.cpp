// PS5 Themes app - a picture made narrower before it goes to the GPU.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "themes/picture.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace themes::picture
{

std::vector<std::uint8_t> fit_width(const std::uint8_t *rgba, int &width, int &height, int most)
{
    if (width < 1 || height < 1)
        return {};
    if (most < 1 || width <= most)
        return {rgba, rgba + static_cast<std::size_t>(width) * height * 4};
    const int w = most, h = std::max(1, static_cast<int>(std::lround(static_cast<double>(height) * most / width)));
    const double sx = static_cast<double>(width) / w, sy = static_cast<double>(height) / h;
    std::vector<std::uint8_t> out(static_cast<std::size_t>(w) * h * 4);
    for (int oy = 0; oy < h; ++oy)
    {
        const double y0 = oy * sy, y1 = y0 + sy;
        const int ylast = std::min(height, static_cast<int>(std::ceil(y1)));
        for (int ox = 0; ox < w; ++ox)
        {
            const double x0 = ox * sx, x1 = x0 + sx;
            const int xlast = std::min(width, static_cast<int>(std::ceil(x1)));
            double colour[3] = {}, alpha = 0.0, area = 0.0;
            for (int y = static_cast<int>(y0); y < ylast; ++y)
            {
                const double wy = std::min(y1, y + 1.0) - std::max(y0, static_cast<double>(y));
                for (int x = static_cast<int>(x0); x < xlast; ++x)
                {
                    const double k = wy * (std::min(x1, x + 1.0) - std::max(x0, static_cast<double>(x)));
                    const std::uint8_t *p = &rgba[(static_cast<std::size_t>(y) * width + x) * 4];
                    for (int c = 0; c < 3; ++c)
                        colour[c] += k * p[3] * p[c];
                    alpha += k * p[3];
                    area += k;
                }
            }
            std::uint8_t *o = &out[(static_cast<std::size_t>(oy) * w + ox) * 4];
            for (int c = 0; c < 3; ++c)
                o[c] = alpha > 0.0 ? static_cast<std::uint8_t>(std::lround(colour[c] / alpha)) : 0;
            o[3] = static_cast<std::uint8_t>(std::lround(alpha / area));
        }
    }
    width = w;
    height = h;
    return out;
}

namespace
{

// Each column's mean over 2r+1 rows, the edges repeated.
std::vector<float> column_mean(const std::vector<float> &v, int w, int h, int r)
{
    std::vector<float> out(v.size());
    std::vector<double> sum(static_cast<std::size_t>(h) + 1);
    for (int x = 0; x < w; ++x)
    {
        for (int y = 0; y < h; ++y)
            sum[y + 1] = sum[y] + v[static_cast<std::size_t>(y) * w + x];
        for (int y = 0; y < h; ++y)
        {
            const int a = y - r, b = y + r; // rows past an edge count as the edge row
            double total = sum[std::min(b, h - 1) + 1] - sum[std::max(a, 0)];
            if (a < 0)
                total += -a * static_cast<double>(v[x]);
            if (b > h - 1)
                total += (b - h + 1) * static_cast<double>(v[static_cast<std::size_t>(h - 1) * w + x]);
            out[static_cast<std::size_t>(y) * w + x] = static_cast<float>(total / (2 * r + 1));
        }
    }
    return out;
}

} // namespace

void settings_background(int width, int height, std::vector<std::uint8_t> &rgba)
{
    const int w = width, h = height;
    if (w < 64 || h < 64 || rgba.size() != static_cast<std::size_t>(w) * h * 4)
        return;
    const float k = static_cast<float>(w) / 1000.0f; // the sizes below are for Sony's 1000 x 562
    const auto px = [&](float v) { return std::max(1, static_cast<int>(std::lround(v * k))); };
    const auto at = [&](int x, int y) { return static_cast<std::size_t>(y) * w + x; };
    std::vector<float> lum(static_cast<std::size_t>(w) * h);
    for (std::size_t i = 0; i < lum.size(); ++i)
        lum[i] = std::max({rgba[i * 4], rgba[i * 4 + 1], rgba[i * 4 + 2]});
    std::vector<std::uint8_t> mask(lum.size());

    // The focus box: the first row lit far brighter than the rows around it across 40% of the width (its top
    // edge), down to the last row within 60 that is brighter than the one 3 above or 3 below it (its bottom edge:
    // inside the box may be lighter or darker than outside, by look).
    const std::vector<float> near = column_mean(lum, w, h, px(6));
    for (int y = 0; y < h; ++y)
    {
        int count = 0, x0 = w, x1 = -1;
        for (int x = 0; x < w; ++x)
            if (lum[at(x, y)] - near[at(x, y)] > 80.0f)
                ++count, x0 = std::min(x0, x), x1 = std::max(x1, x);
        if (count <= w * 2 / 5)
            continue;
        int y1 = y;
        std::vector<float> rise;
        const auto lit = [&](int yy, int other) // the median row brighter than the row at other
        {
            rise.clear();
            for (int x = x0 + px(5); x < x1 - px(5); ++x)
                rise.push_back(lum[at(x, yy)] - lum[at(x, other)]);
            if (rise.empty())
                return false;
            std::nth_element(rise.begin(), rise.begin() + rise.size() / 2, rise.end());
            return rise[rise.size() / 2] > 8.0f;
        };
        for (int yy = y + px(4); yy < std::min(h - px(3), y + px(60)); ++yy)
            if (lit(yy, yy - px(3)) || lit(yy, yy + px(3)))
                y1 = yy;
        for (int yy = std::max(0, y - px(3)); yy < std::min(h, y1 + px(4)); ++yy)
            for (int x = std::max(0, x0 - px(4)); x < std::min(w, x1 + px(5)); ++x)
                mask[at(x, yy)] = 1;
        break;
    }

    // Words, icons and lines: in each strip, the rows whose pixels differ from their column's neighbourhood.
    const std::vector<float> around = column_mean(lum, w, h, px(8));
    const int tile = px(50), grow = px(2);
    std::vector<std::uint8_t> busy(static_cast<std::size_t>(h));
    for (int x0 = 0; x0 < w; x0 += tile)
    {
        const int x1 = std::min(w, x0 + tile);
        for (int y = 0; y < h; ++y)
        {
            float total = 0.0f;
            for (int x = x0; x < x1; ++x)
                total += std::abs(lum[at(x, y)] - around[at(x, y)]);
            busy[y] = total / static_cast<float>(x1 - x0) > 2.5f;
        }
        for (int y = 0; y < h; ++y)
            if (busy[y])
                for (int yy = std::max(0, y - grow); yy <= std::min(h - 1, y + grow); ++yy)
                    for (int x = x0; x < x1; ++x)
                        mask[at(x, yy)] = 1;
    }

    // A word's end that crosses into the next strip: marked 3 px either side.
    {
        const std::vector<std::uint8_t> marked = mask;
        const int side = px(3);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (marked[at(x, y)])
                    for (int xx = std::max(0, x - side); xx <= std::min(w - 1, x + side); ++xx)
                        mask[at(xx, y)] = 1;
    }

    // Each column's marked runs: a straight line between the clean pixels above and below (or the one there is).
    for (int x = 0; x < w; ++x)
        for (int y = 0; y < h;)
        {
            if (!mask[at(x, y)])
            {
                ++y;
                continue;
            }
            const int a = y;
            while (y < h && mask[at(x, y)])
                ++y;
            const int above = a - 1, below = y; // clean, when inside the picture
            if (above < 0 && below >= h)
                continue;
            for (int yy = a; yy < y; ++yy)
            {
                const float t = above < 0 ? 1.0f : below >= h ? 0.0f : static_cast<float>(yy - above) / (below - above);
                for (int c = 0; c < 3; ++c)
                {
                    const float top = rgba[at(x, above < 0 ? below : above) * 4 + c];
                    const float bottom = rgba[at(x, below >= h ? above : below) * 4 + c];
                    rgba[at(x, yy) * 4 + c] = static_cast<std::uint8_t>(std::lround(top + (bottom - top) * t));
                }
            }
        }

    // Softened over 5 x 5 (the strips' edges), every pixel opaque.
    const int r = px(2);
    std::vector<std::uint8_t> pass(rgba.size());
    for (int dir = 0; dir < 2; ++dir)
    {
        const std::vector<std::uint8_t> &from = dir == 0 ? rgba : pass;
        std::vector<std::uint8_t> &to = dir == 0 ? pass : rgba;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                for (int c = 0; c < 3; ++c)
                {
                    int total = 0;
                    for (int d = -r; d <= r; ++d)
                    {
                        const int sx = dir == 0 ? std::clamp(x + d, 0, w - 1) : x;
                        const int sy = dir == 1 ? std::clamp(y + d, 0, h - 1) : y;
                        total += from[at(sx, sy) * 4 + c];
                    }
                    to[at(x, y) * 4 + c] = static_cast<std::uint8_t>((total + r) / (2 * r + 1));
                }
    }
    for (std::size_t i = 3; i < rgba.size(); i += 4)
        rgba[i] = 255;
}

} // namespace themes::picture
