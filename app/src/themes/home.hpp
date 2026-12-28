// PS5 Themes app - what a theme's home screen and Control Center show, worked out as the web manager does.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The same rules as the web manager's preview (ps5-theme web/js/preview/home-scene.js and control-center.js): the
// console's rows from its app database, each title's icon and background (the theme's copy where it has one, else
// the console's), the tile in focus, the PlayStation look, and the font. Only addresses of the plugin come out of
// here; the screen fetches and draws them. Keep the two in step: tools/check_scene.py compares their numbers.
#pragma once
#include "themes/json.hpp"
#include "themes/sqlite.hpp"

#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace themes::home
{
// The console's own pictures, from the plugin's list of them (GET /api/assets).
struct Index
{
    struct Set
    {
        std::string stem;               // icon0, pic0, ...
        std::vector<std::string> files; // PNG first
    };
    std::map<std::string, std::vector<std::string>> tiles; // a console tile's icon files
    std::map<std::string, std::vector<Set>> titles;        // an installed title's pictures
    std::map<std::string, std::string> backgrounds;        // a console tile's own background
    std::string fallback;                                  // the default background
    std::string font;                                      // the console's TrueType SST, when it has one
    std::vector<std::string> all;                          // every path, sorted
    bool has(std::string_view path) const;
};
Index index(const json::Value &assets);

// A theme's files (GET /api/theme/files): their order and when each last changed.
struct Files
{
    std::vector<std::string> order;
    std::unordered_map<std::string, long long> time;
    bool has(const std::string &path) const
    {
        return time.count(path) != 0;
    }
};
Files files(const json::Value &list);

// The background a theme changes, as the web manager ranks them: the default one first, then a tile's, then any.
std::string background_file(const Files &files);
// The PlayStation look its pictures are for: "default" when it changes a background, else the first whose home
// screen artwork it changes.
std::string look_of(const Files &files);

struct Scene
{
    struct Tile
    {
        std::string id, name, icon; // icon: an address, empty when there is none
    };
    bool media = false; // the row shown: Games or Media
    int focus = 0;
    std::string look;
    std::vector<Tile> tiles;
    std::string background, artwork;     // addresses; artwork: the look's, over the top
    std::string hub_name, hub_button;    // a game's or app's name and Play or Start; empty for a console tile
    std::string font;                    // the font's address: the theme's, else the console's TrueType SST
    std::string cc_icons;                // where the theme's own Control Center icons are (the name goes after); or empty
    std::string cc_top, cc_bottom;       // the look's Control Center pieces, full size; empty when none
    std::vector<std::string> looks;      // the looks whose artwork the theme changes, "default", "ps" to "ps4"
};
// Theme `id` with its files, on this console.
// look: the console's Appearance ("default", "ps" to "ps4"), or "" for the one the theme changes (look_of).
Scene scene(const std::string &id, const sqlite::HomeRows &rows, const Index &index, const Files &files,
            const std::string &look);

// The looks whose artwork the theme changes, as Settings names them ("PlayStation 2, PlayStation 3 and PlayStation
// 4"), when the console's look (s.look) shows none of it; empty when it shows some, or there is none.
std::string appearance_names(const Scene &s);

// A picture: a theme's own file, else the console's (a texture decoded by the plugin at least `width` wide).
std::string picture_address(const std::string &id, const Files &files, const std::string &path, int width);
// Whether an address answers with the plugin's raw pixels (width, height, then RGBA) rather than a picture file.
bool is_raw_picture(std::string_view address);
// The width an address asks for (its "&width="); 0 when none. The screen makes a picture no wider.
int address_width(std::string_view address);
} // namespace themes::home
