// PS5 Themes app - a theme's font, made drawable while the app runs.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The kit draws text from baked distance-field atlases (.huifont), which its tools make from TrueType files before a
// build. A theme's font only exists on the console, so the app bakes one itself, with the kit's baker's own steps
// (tools/font-baker), for the characters a preview shows.
#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace screen
{
// The .huifont of `ttf` (TrueType or CFF, as the console's SST-*.otf) for `codepoints` (a space always), at the kit's
// 56 px with an 8 px spread; empty when the font can't be read or the characters don't fit one 1024 px atlas.
std::string bake_font(std::string_view ttf, std::vector<int> codepoints);
// The characters the app's own text can use, for baking the console's interface font (SST) in their place: Latin with
// its accents (Latin-1, Extended-A), punctuation, arrows and the euro sign. Others come from the Inter the app carries.
std::vector<int> interface_codepoints();
// Every code point of UTF-8 text (malformed bytes skipped).
void add_codepoints(std::string_view text, std::vector<int> &out);
} // namespace screen
