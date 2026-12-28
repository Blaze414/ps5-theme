// PS5 Themes app - the console's own button pictures, drawn into pixels.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The plugin serves the console's interface icons (GET /api/ui-icon); they are SVG. This draws the little of SVG
// that the interface icons use: <g>, <circle>, <polygon> and <path> (M, L, H, V, C, S and Z, absolute or relative),
// translate(), filled with a #rgb colour, fill-opacity and fill-rule. Anything else (a stroke, another transform or
// shape) makes it give up, so the caller draws its own button, or nothing, instead of a wrong one. Nothing is kept: the app ships none of the console's pictures.

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace themes::svg
{

struct Image
{
    int width = 0, height = 0;
    std::vector<std::uint8_t> rgba; // straight alpha, row by row from the top
};

// The PNG inside a theme's own icon (the web manager puts the chosen picture into the console's SVG); empty when the
// SVG holds none, or not a whole base64 one.
std::optional<std::string> embedded_png(std::string_view text);

// The picture at size x size pixels, its view box fitted and centred. Empty when it uses more than the above.
std::optional<Image> rasterize(std::string_view text, int size);

} // namespace themes::svg
