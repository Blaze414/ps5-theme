// PS5 Themes app - a glyph's distance field, drawn from its outline.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// stb_truetype reads the console's CFF fonts (SST-*.otf) fine, but its distance fields (stbtt_GetGlyphSDF) only know
// lines and quadratic curves: the cubic curves CFF outlines are made of were left out, so every curved letter broke.
// Here each curve is cut into lines about a pixel long first, which keeps the drawn edge within 1/16 px of the curve.
#pragma once
#include <vector>

namespace themes::outline
{
// One step of an outline as stb_truetype gives it (font units, y up; the kinds are its STBTT_v* numbers): a move
// starts a contour; a line, a quadratic curve (control cx, cy) or a cubic one (controls cx, cy then cx1, cy1) ends at
// x, y.
struct Step
{
    enum Kind : unsigned char
    {
        move = 1,
        line,
        quad,
        cubic
    } kind;
    float x, y, cx, cy, cx1, cy1;
};

// The w x h distance field of the outline at `scale`, its top-left pixel at (x0, y0) in pixels (y down), made as
// stbtt_GetGlyphSDF makes its own: 128 on the edge, `per_px` more for each pixel inside, less outside, clamped to
// 0..255, inside by the non-zero rule.
std::vector<unsigned char> sdf(const std::vector<Step> &steps, float scale, int x0, int y0, int w, int h, float per_px);
} // namespace themes::outline
