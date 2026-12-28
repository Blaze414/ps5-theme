// PS5 Themes app - what a theme's home screen and Control Center show, worked out as the web manager does.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "themes/home.hpp"

#include "themes/plugin.hpp"

#include <algorithm>
#include <cctype>

namespace themes::home
{
namespace
{

std::vector<std::string_view> segments(std::string_view path)
{
    std::vector<std::string_view> out;
    while (!path.empty())
    {
        const std::size_t slash = path.find('/');
        out.push_back(path.substr(0, slash));
        path = slash == std::string_view::npos ? std::string_view() : path.substr(slash + 1);
    }
    return out;
}
std::string_view base_name(std::string_view path)
{
    const std::size_t slash = path.rfind('/');
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}
std::string lower(std::string_view s)
{
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return std::tolower(c); });
    return out;
}
bool ends_with_any(std::string_view s, std::initializer_list<std::string_view> ends)
{
    const std::string l = lower(s);
    return std::any_of(ends.begin(), ends.end(), [&](std::string_view e) { return std::string_view(l).ends_with(e); });
}
bool digits(std::string_view s)
{
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}
bool console_title(std::string_view t) // NPXS40047
{
    return t.size() > 4 && t.starts_with("NPXS") && digits(t.substr(4));
}
bool is_png(std::string_view p)
{
    return ends_with_any(p, {".png"});
}
bool is_texture(std::string_view p)
{
    return ends_with_any(p, {".dds", ".dds.zst"});
}

// A console tile's icon: /system_ex/rnps/apps/NPXS40016/appdb/NPXS40056/icon0.png is All Apps' (web: tileTitle).
std::string tile_title(std::string_view path)
{
    std::string_view rest;
    if (path.starts_with("/system_ex/rnps/apps/"))
        rest = path.substr(21);
    else if (path.starts_with("/mnt/rnps/apps/"))
        rest = path.substr(15);
    else
        return {};
    auto s = segments(rest);
    if (s.size() < 2 || !console_title(s[0]))
        return {};
    const std::string app(s[0]);
    s.erase(s.begin());
    if (s.size() == 4 && s[0] == "assets" && s[1] == "src" && s[2] == "assets" && s[3] == "texture")
        return {}; // (a folder, not the icon)
    if (s.size() == 5 && s[0] == "assets" && s[1] == "src" && s[2] == "assets" && s[3] == "texture" &&
        s[4] == "icon0.png")
        return app;
    std::size_t i = 0;
    if (i < s.size() && s[i] == "assets")
        ++i;
    if (i + 1 < s.size() && s[i] == "applications")
        i += 2;
    if (s.size() - i != 3 || s[i] != "appdb" || s[i + 1].empty() || s[i + 2] != "icon0.png")
        return {};
    return s[i + 1] != "default" ? std::string(s[i + 1]) : app;
}

// The titles a picture belongs to (web: titlesOf): /user/appmeta/<T>/x, /user/app/<T>/sce_sys/x, the network's
// copies by title, or by concept (every title of the concept).
std::vector<std::string> titles_of(std::string_view path, const json::Value *concepts)
{
    if (!path.starts_with("/user/"))
        return {};
    const auto s = segments(path.substr(6));
    const auto ok = [](std::string_view x) { return !x.empty(); };
    if (s.size() == 3 && s[0] == "appmeta" && ok(s[1]) && ok(s[2]))
        return {std::string(s[1])};
    if (s.size() == 4 && s[0] == "app" && ok(s[1]) && s[2] == "sce_sys" && ok(s[3]))
        return {std::string(s[1])};
    if (s.size() == 4 && s[0] == "catalog_downloader" && s[1] == "appmeta" && ok(s[2]) && ok(s[3]))
        return {std::string(s[2])};
    if (s.size() == 4 && s[0] == "catalog_downloader" && s[1] == "conceptmeta" && ok(s[2]) && ok(s[3]))
    {
        std::vector<std::string> out;
        if (const json::Value *list = concepts ? concepts->get(s[2]) : nullptr)
            for (const json::Value &t : list->items)
                if (t.type == json::Value::Type::string)
                    out.push_back(t.string);
        return out;
    }
    return {};
}

// icon0.png and icon0.dds are the same picture, and so are the network's numbered copies (web: pictureStem).
std::string picture_stem(std::string_view path)
{
    std::string b(base_name(path));
    for (const std::string_view e : {".png", ".dds", ".jpg", ".jpeg", ".webp"})
        if (lower(b).ends_with(e))
        {
            b.resize(b.size() - e.size());
            break;
        }
    const std::size_t u = b.rfind('_');
    if (u != std::string::npos && digits(std::string_view(b).substr(u + 1)))
        b.resize(u);
    return lower(b);
}

std::string ap_path(std::string_view look, std::string_view which)
{
    return which == "homeui" ? "/system/vsh_asset/homeui_" + std::string(look) + ".dds"
                             : "/system/vsh_asset/control_center_" + std::string(look) + "_" + std::string(which) + ".dds";
}

// Web: BG_RE, a background by its name.
bool background_name(std::string_view path)
{
    const std::string l = lower(path);
    static const std::string_view words[] = {"bg", "bgs", "background", "backgrounds", "wallpaper", "wallpapers",
                                             "backdrop", "homebg", "home_bg"};
    const auto before = [](char c) { return c == '/' || c == '_' || c == '.' || c == '-'; };
    const auto after = [](char c) { return c == '/' || c == '_' || c == '.' || c == '-' || c == '@'; };
    for (const std::string_view w : words)
        for (std::size_t at = l.find(w); at != std::string::npos; at = l.find(w, at + 1))
            if ((at == 0 || before(l[at - 1])) && (at + w.size() == l.size() || after(l[at + w.size()])))
                return true;
    return false;
}
// Web: areaOf's ranks for backgrounds: 0 the default one, 1 a tile's or the Game Library's, 2 anything else.
int background_rank(std::string_view path)
{
    if (path.starts_with("/system/vsh_asset/") || path.find("/vsh_asset/") == std::string_view::npos)
        return 2;
    const std::string f = lower(base_name(path));
    if (f.starts_with("bg_hub_default"))
        return 0;
    if (f.starts_with("library_bg") || (f.starts_with("bg_npxs") && f.size() > 7 && std::isdigit(f[7])))
        return 1;
    return 2;
}

std::string q(std::string_view s)
{
    return query_value(s);
}

std::string web_title_picture(const Index &ix, const std::string &t, std::string_view stem, const Files &files);
// As the web's, but the console's own texture of the same picture before its PNG: a game's pic0.png is up to 15 MB
// at 3840 x 2160, more than the app decodes; the plugin sends the texture (pic0.dds) at the size asked.
std::string title_picture(const Index &ix, const std::string &t, std::string_view stem, const Files &files)
{
    const std::string p = web_title_picture(ix, t, stem, files);
    if (!is_png(p) || files.has(p))
        return p;
    const std::string dds = p.substr(0, p.size() - 4) + ".dds";
    const auto g = ix.titles.find(t);
    if (g != ix.titles.end())
        for (const Index::Set &set : g->second)
            for (const std::string &f : set.files)
                if (f == dds && !files.has(f))
                    return f;
    return p;
}
std::string web_title_picture(const Index &ix, const std::string &t, std::string_view stem, const Files &files)
{
    const auto g = ix.titles.find(t);
    const Index::Set *set = nullptr;
    if (g != ix.titles.end())
        for (const Index::Set &x : g->second)
            if (x.stem == stem)
                set = &x;
    if (set == nullptr)
        return stem == "icon0" ? "/user/appmeta/" + t + "/icon0.png" : std::string();
    std::vector<const std::string *> own;
    for (const std::string &f : set->files)
        if (files.has(f))
            own.push_back(&f);
    for (const std::string *f : own)
        if (is_png(*f))
            return *f;
    if (!own.empty())
        return *own[0];
    const std::string meta = "/user/appmeta/" + t + "/" + std::string(stem) + ".png";
    for (const std::string &f : set->files)
        if (f == meta)
            return f;
    for (const std::string &f : set->files)
        if (is_png(f))
            return f;
    return set->files[0];
}
std::string icon_path(const Index &ix, const std::string &t, const Files &files)
{
    const auto g = ix.tiles.find(t);
    if (g == ix.tiles.end())
        return title_picture(ix, t, "icon0", files);
    for (const std::string &f : g->second)
        if (files.has(f))
            return f;
    return g->second[0];
}
std::string background_path(const Index &ix, const std::string &t, const Files &files)
{
    std::string p;
    if (t.starts_with("NPXS"))
    {
        const auto b = ix.backgrounds.find(t);
        p = b == ix.backgrounds.end() ? std::string() : b->second;
    }
    else
        p = title_picture(ix, t, "pic0", files);
    return p.empty() ? ix.fallback : p;
}

} // namespace

bool Index::has(std::string_view path) const
{
    return std::binary_search(all.begin(), all.end(), path);
}

Index index(const json::Value &assets)
{
    Index ix;
    const json::Value *list = assets.get("assets"), *concepts = assets.get("concepts");
    if (list == nullptr)
        return ix;
    std::map<std::string, std::vector<std::string>> pictures;
    std::vector<std::string> order; // titles in the order first seen
    for (const json::Value &a : list->items)
    {
        const std::string path(a.text("path")), kind(a.text("kind"));
        if (path.empty())
            continue;
        ix.all.push_back(path);
        const std::string f(base_name(path));
        // a tile's own: .../vsh_asset/bg_NPXS40047.dds(.zst) (the last one listed)
        const std::size_t vsh = path.rfind("/vsh_asset/bg_");
        const std::size_t dot = vsh == std::string::npos ? vsh : path.find('.', vsh + 14);
        const std::string name = dot == std::string::npos ? std::string() : path.substr(vsh + 14, dot - (vsh + 14));
        const std::string_view rest = dot == std::string::npos ? std::string_view() : std::string_view(path).substr(dot);
        if (console_title(name) && (rest == ".dds" || rest == ".dds.zst"))
            ix.backgrounds[name] = path;
        else if (ix.fallback.empty() && background_rank(path) == 0)
            ix.fallback = path;
        if (kind == "image")
            if (const std::string t = tile_title(path); !t.empty())
                ix.tiles[t].push_back(path);
        if (kind == "image" || kind == "texture")
            for (const std::string &t : titles_of(path, concepts))
            {
                if (!pictures.count(t))
                    order.push_back(t);
                pictures[t].push_back(path);
            }
        // the console's interface font, as the web manager's consoleFont picks it: the first SST Roman, Regular or Light
        if (const std::string l = lower(f); ix.font.empty() && (l == "sst-roman.otf" || l == "sst-regular.otf" || l == "sst-light.otf"))
            ix.font = path;
    }
    std::sort(ix.all.begin(), ix.all.end());
    const auto rank = [](const std::string &stem) { return stem == "icon0" ? 0 : stem == "pic0" ? 1 : stem == "logo" ? 2 : 3; };
    for (auto &[t, list_of] : pictures)
    {
        // installed ones only: the network's pictures are also kept for titles that aren't
        if (std::none_of(list_of.begin(), list_of.end(), [](const std::string &p) {
                return p.starts_with("/user/app/") || p.starts_with("/user/appmeta/");
            }))
            continue;
        std::stable_sort(list_of.begin(), list_of.end(), [&](const std::string &a, const std::string &b) {
            const std::string sa = picture_stem(a), sb = picture_stem(b);
            if (rank(sa) != rank(sb))
                return rank(sa) < rank(sb);
            if (sa != sb)
                return sa < sb;
            if (is_png(a) != is_png(b))
                return is_png(a);
            return a < b;
        });
        std::vector<Index::Set> sets;
        for (const std::string &p : list_of)
        {
            const std::string stem = picture_stem(p);
            auto it = std::find_if(sets.begin(), sets.end(), [&](const Index::Set &s) { return s.stem == stem; });
            if (it == sets.end())
                it = sets.insert(sets.end(), Index::Set{stem, {}});
            it->files.push_back(p);
        }
        ix.titles[t] = std::move(sets);
    }
    return ix;
}

Files files(const json::Value &list)
{
    Files out;
    if (const json::Value *all = list.get("files"))
        for (const json::Value &f : all->items)
            if (const std::string path(f.text("path")); !path.empty() && !out.has(path))
            {
                out.order.push_back(path);
                out.time[path] = f.integer("time", 0);
            }
    return out;
}

std::string background_file(const Files &files)
{
    const std::string *best = nullptr;
    for (const std::string &p : files.order)
        if (background_name(p) && (best == nullptr || background_rank(p) < background_rank(*best)))
            best = &p;
    return best ? *best : std::string();
}

std::string look_of(const Files &files)
{
    if (!background_file(files).empty())
        return "default";
    for (const char *l : {"ps", "ps2", "ps3", "ps4"})
        if (files.has(ap_path(l, "homeui")))
            return l;
    return "default";
}

std::string appearance_names(const Scene &s)
{
    if (s.looks.empty() || std::ranges::find(s.looks, s.look) != s.looks.end())
        return {};
    std::string names; // as Settings, System, Appearance, Appearance and Sound names them (13.42)
    for (std::size_t i = 0; i < s.looks.size(); ++i)
    {
        const std::string &l = s.looks[i];
        names += i == 0 ? "" : i + 1 == s.looks.size() ? " and " : ", ";
        names += l == "default" ? std::string("Default") : l == "ps" ? std::string("PlayStation") : "PlayStation " + l.substr(2);
    }
    return names;
}

std::string picture_address(const std::string &id, const Files &files, const std::string &path, int width)
{
    if (path.empty())
        return {};
    const std::string w = width > 0 ? "&width=" + std::to_string(width) : std::string();
    if (files.has(path))
    {
        const std::string v = "&v=" + std::to_string(files.time.at(path));
        return (is_texture(path) ? "/api/theme/picture?id=" : "/api/theme/file?id=") + q(id) + "&path=" + q(path) + w + v;
    }
    return (is_texture(path) ? "/api/asset/picture?path=" : "/api/asset?path=") + q(path) + w;
}

int address_width(std::string_view address)
{
    const std::size_t at = address.find("&width=");
    if (at == std::string_view::npos)
        return 0;
    int w = 0;
    for (std::size_t i = at + 7; i < address.size() && address[i] >= '0' && address[i] <= '9' && w < 100000; ++i)
        w = w * 10 + (address[i] - '0');
    return w;
}

bool is_raw_picture(std::string_view address)
{
    return address.starts_with("/api/asset/picture?") || address.starts_with("/api/theme/picture?");
}

Scene scene(const std::string &id, const sqlite::HomeRows &rows, const Index &ix, const Files &files,
            const std::string &look)
{
    Scene s;
    const std::string rco = "/system_ex/vsh_asset/Sce.PlayStation.PUI_UI3.rco";
    if (files.has(rco)) // (its change time: a new icon is fetched anew)
        s.cc_icons = "/api/theme/ui-icon?id=" + q(id) + "&v=" + std::to_string(files.time.at(rco)) + "&icon=";
    // Where the picture looks (web: homeCardView): the tile whose background the theme changes, or one showing the
    // default background when that is the one it changes (a console tile showing a theme picture first), else the
    // game played last.
    const std::string bg = background_file(files);
    bool placed = false;
    const auto place = [&](bool media, int at) { s.media = media, s.focus = at, placed = true; };
    if (const std::size_t at = bg.find("bg_NPXS"); at != std::string::npos)
    {
        const std::string tile = bg.substr(at + 3, bg.find('.', at) - (at + 3));
        for (const bool media : {false, true})
        {
            const auto &row = media ? rows.media : rows.games;
            if (!placed && console_title(tile))
                if (const auto it = std::find(row.begin(), row.end(), tile); it != row.end())
                    place(media, static_cast<int>(it - row.begin()));
        }
    }
    if (!placed && !bg.empty() && bg == ix.fallback)
    {
        const auto own = [&](const std::string &t) { return t.starts_with("NPXS") && files.has(background_path(ix, t, files)); };
        const auto plain = [&](const std::string &t) { return background_path(ix, t, files) == ix.fallback; };
        for (int pass = 0; pass < 2 && !placed; ++pass)
            for (const bool media : {false, true})
            {
                const auto &row = media ? rows.media : rows.games;
                for (std::size_t i = 0; i < row.size() && !placed; ++i)
                    if (pass == 0 ? own(row[i]) : plain(row[i]))
                        place(media, static_cast<int>(i));
                if (placed)
                    break;
            }
    }
    if (!placed)
        place(false, rows.games.size() > 2 ? 1 : 0);
    s.look = look.empty() ? look_of(files) : look; // (the console shows its own look's pieces, whatever else changes)

    const auto &list = s.media ? rows.media : rows.games;
    s.focus = std::clamp(s.focus, 0, std::max(static_cast<int>(list.size()) - 1, 0));
    const auto name = [&](const std::string &t) {
        const auto it = rows.names.find(t);
        return it != rows.names.end() && !it->second.empty() ? it->second : t;
    };
    for (const std::string &t : list)
        s.tiles.push_back({t, name(t), picture_address(id, files, icon_path(ix, t, files), 168)});
    if (!list.empty())
    {
        const std::string &t = list[s.focus];
        const std::string path = background_path(ix, t, files);
        if (files.has(path) && path == bg && ends_with_any(path, {".mp4", ".webm", ".m4v"}))
            s.background = "/api/theme/preview?id=" + q(id) + "&kind=background&v=" + std::to_string(files.time.at(path));
        else
            s.background = picture_address(id, files, path, 1920);
        if (!t.starts_with("NPXS"))
            s.hub_name = name(t), s.hub_button = rows.apps.count(t) ? "Start" : "Play";
    }
    if (s.look != "default")
        s.artwork = picture_address(id, files, ap_path(s.look, "homeui"), 1920);
    for (const char *l : {"default", "ps", "ps2", "ps3", "ps4"})
        if (files.has(ap_path(l, "homeui")) || files.has(ap_path(l, "top")) || files.has(ap_path(l, "bottom")))
            s.looks.push_back(l);
    for (const char *which : {"top", "bottom"})
    {
        const std::string p = ap_path(s.look, which);
        if (files.has(p) || ix.has(p))
            (std::string_view(which) == "top" ? s.cc_top : s.cc_bottom) = picture_address(id, files, p, 8192);
    }
    // The font (web: homeFont): the theme's Latin SST first, then any it changes that the home screen uses; else the
    // console's own SST (the screen falls back to it for a font it can't draw, too).
    const auto latin = [](std::string_view b) {
        return b.starts_with("SST-") && b.ends_with(".otf") && b.size() > 8 &&
               std::all_of(b.begin() + 4, b.end() - 4, [](char c) { return std::isalpha(static_cast<unsigned char>(c)); });
    };
    const auto home_font = [](std::string_view b) {
        for (const char *x : {"SST-Light.otf", "SST-Bold.otf", "SSTArabic-Light.otf", "SSTArabic-Bold.otf",
                              "SSTThai-Light.otf", "SSTThai-Bold.otf", "SSTVietnamese-Light.otf",
                              "SSTVietnamese-Bold.otf", "SIE-RDC-Pr5N-M-JPN.otf", "SIE-RDC-Pr5N-B-JPN.otf",
                              "SCEPS4Yoongd-Light.otf", "SCEPS4Yoongd-Bold.otf"})
            if (b == x)
                return true;
        return false;
    };
    std::string font;
    for (const bool want_latin : {true, false})
        for (const std::string &p : files.order)
        {
            const std::string_view b = base_name(p);
            if (font.empty() && ends_with_any(p, {".otf"}) && (want_latin ? latin(b) : home_font(b)))
                font = p;
        }
    s.font = !font.empty() ? "/api/theme/file?id=" + q(id) + "&path=" + q(font) + "&v=" + std::to_string(files.time.at(font))
             : !ix.font.empty() ? "/api/asset?path=" + q(ix.font)
                                : std::string();
    return s;
}

} // namespace themes::home
