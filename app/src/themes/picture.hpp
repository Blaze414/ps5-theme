// PS5 Themes app - a picture made narrower before it goes to the GPU.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The kit's textures have one mip level (its renderer's fast path), so a picture drawn much smaller than it is
// shimmers, and a large one fills the picture cache. Scaled down here once instead: each new pixel the average of
// the ones it covers, their colour weighted by how opaque they are.

#pragma once

#include <cstdint>
#include <vector>

namespace themes::picture
{

// A copy of width x height RGBA pixels (straight alpha, row by row from the top) made `most` wide, the height in
// proportion, read straight from rgba (a large picture is never held twice at full size); as it is when that narrow
// already, or when most is 0. width and height become the copy's.
std::vector<std::uint8_t> fit_width(const std::uint8_t *rgba, int &width, int &height, int most);

// The console's own Settings background, from its picture of Settings in an Appearance look (the Settings app's
// 30thAnniv_Settings_Preview_*_list.png, read on the console): the list drawn over it is wiped. Its words, icons
// and lines are found strip by strip as rows unlike the pixels above and below them (and 3 px either side), and
// its focus box by its bright top edge; each column's pixels there are filled in from the clean ones above and
// below, then softened a little.
void settings_background(int width, int height, std::vector<std::uint8_t> &rgba);

} // namespace themes::picture
