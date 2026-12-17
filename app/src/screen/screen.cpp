// PS5 Themes app - what is on the screen, and what the controller does to it.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "screen/screen.hpp"

#include "themes/picture.hpp"
#include "themes/svg.hpp"
#include "third_party/stb/stb_image.h" // built by the kit (PNG and JPEG)
#include "ui/widgets.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace screen
{
namespace
{

using themes::Entry;
using themes::Page;

constexpr float kLeft = 120.0f;
constexpr float kRight = 1800.0f;
constexpr float kTabsY = 92.0f;    // the tab bar's centre line
// Tab names as the console home screen's Games/Media (measured): 35 px, 84 px apart, about 1.2 times the text
// under them.
constexpr float kTabSize = 35.0f, kTabGap = 84.0f;
constexpr float kPageTop = 176.0f; // where Activity and Settings start
constexpr float kRowTop = 640.0f;  // the theme cards
// Settings' right column, its rows' edges: its words start at 676 and end at 1728, as the console's own Settings.
constexpr float kPaneLeft = 652.0f, kPaneRight = 1752.0f;
constexpr float kBottom = 1016.0f; // the status line's and the hints' baseline
constexpr float kStorageTop = kPageTop + 60.0f; // Storage's usage bar; its facts follow
constexpr float kStorageActionTop = kStorageTop + 112.0f + 4 * 80.0f + 52.0f + 8.0f;
constexpr float kNoticeSeconds = 6.0f;
constexpr float kArmedSeconds = 5.0f;
constexpr int kIconPixels = 96;
// The cards' pictures, and the one behind them: as wide as the web manager drew them before 2.02. Its home screen
// pictures are 1920 x 1080 now, for the preview; three of those would fill the cache, and the cards draw them five
// times smaller.
constexpr int kCardPixels = 1280;
constexpr const char *kNone = "none";

constexpr float kChromeSeconds = 3.0f; // the preview's labels, after the last press
constexpr ui::Button kIconButtons[] = {ui::Button::cross, ui::Button::circle, ui::Button::triangle, ui::Button::l1,
                                       ui::Button::r1};
constexpr const char *kIconIds[] = {"iconid_controller_key_face_cross", "iconid_controller_key_face_circle",
                                    "iconid_controller_key_face_triangle", "iconid_controller_key_l1",
                                    "iconid_controller_key_r1"};

const char *const kTabNames[] = {"Themes", "Activity", "Settings"};

// As the web manager names them (web/js/settings/settings.js), in the console's Title Case, and Sound, the app's own
// (its music), where the console's Settings has it. One line each, as the console's own Settings lists its sections.
const char *const kSections[] = {"Notifications", "Sound", "Devices", "Storage", "Log", "Software Update", "About"};
// Beside each, the console's own icon for it (its interface file, read at run time as the buttons' are), as the
// console's Settings has one beside each of its sections.
constexpr const char *kSectionIcons[] = {"iconid_notification", "iconid_music",        "iconid_smartphone_tablet",
                                         "iconid_storage",      "iconid_list_history", "iconid_system_update",
                                         "iconid_information"};
static_assert(std::size(kSectionIcons) == std::size(kSections));
constexpr int kInfoIcon = 6; // About's, also beside the preview's note
static_assert(std::string_view(kSectionIcons[kInfoIcon]) == "iconid_information");

struct Notice
{
    const char *id, *name, *what;
};
constexpr Notice kNotices[] = {
    {"starts", "When PS5 Themes Starts, Stops or Updates",
     "\xe2\x80\x9cPS5 Themes is ready\xe2\x80\x9d, with the address to open on a phone or computer"},
    {"tips", "Tips After Applying",
     "On \xe2\x80\x9cTheme applied\xe2\x80\x9d: rest mode for new icons and fonts, when the music starts"},
    {"progress", "Progress While Applying",
     "\xe2\x80\x9c" "Applying\xe2\x80\xa6\xe2\x80\x9d, and how far a long apply has got, every few seconds"},
};

struct Mode
{
    const char *id, *name, *what;
};
constexpr Mode kModes[] = {
    {"paired", "Devices You Allow", "A phone or computer enters a code shown on the console, once"},
    {"network", "Any Device on Your Network", "Anyone on your Wi-Fi or network can open it and change your themes"},
    {"console", "Only This Console", "Phones and computers can't open it"},
};

// Row tags in the Settings pane: what Cross does there.
constexpr int kTagNotice = 100, kTagMode = 200, kTagDevice = 300, kTagClean = 400;
constexpr int kTagCheck = 500, kTagInstall = 501, kTagAuto = 502, kTagMusic = 600;
// A card's tag: the theme on the console now. (The kit's `selected` would add its check mark as a second sign.)
constexpr int kApplied = 1;

gfx::Color colour(std::uint32_t hex, float alpha = 1.0f)
{
    return gfx::Color::rgb(hex, alpha);
}

std::string icon_path(int i)
{
    return std::string("/api/ui-icon?id=") + kIconIds[i];
}

std::string section_icon_path(int i)
{
    return std::string("/api/ui-icon?id=") + kSectionIcons[i];
}

std::string seconds_text(int ms)
{
    char out[32];
    if (ms < 10000)
        std::snprintf(out, sizeof(out), "%d.%d s", ms / 1000, ms % 1000 / 100);
    else
        std::snprintf(out, sizeof(out), "%d s", (ms + 500) / 1000);
    return out;
}

std::string ago_text(long long seconds)
{
    if (seconds < 60)
        return "Just now";
    if (seconds < 3600)
        return std::to_string(seconds / 60) + " min ago";
    if (seconds < 86400)
        return std::to_string(seconds / 3600) + " h ago";
    const long long days = seconds / 86400;
    return days == 1 ? "Yesterday" : std::to_string(days) + " days ago";
}

// What the update rows say. "PS5 Themes 2.04 and Themes App 1.4": what is newer.
std::string newer_text(const themes::Software &s)
{
    const std::string plugin = "PS5 Themes " + s.latest, app = "Themes App " + s.app_latest;
    return s.plugin_newer && s.app_newer ? plugin + " and " + app : s.plugin_newer ? plugin : app;
}

std::string software_text(const themes::Software *s, long long now)
{
    if (s == nullptr)
        return "Asking PS5 Themes…";
    const long long percent = s->total > 0 ? s->done * 100 / s->total : 0;
    if (s->state == "checking")
        return "Looking on GitHub…";
    if (s->state == "downloading")
        return std::string("Downloading ") + (s->downloading == "app" ? "Themes App" : "PS5 Themes") + ": " +
               std::to_string(percent) + "%";
    if (s->state == "waiting")
        return "Waiting for this app to close";
    if (s->state == "installing")
        return "Putting it in place…";
    if (s->state == "done") // (the plugin's part: until the new copy takes over, which starts again at idle)
        return s->plugin_newer ? "Installed. PS5 Themes restarts in a few seconds; your theme stays on"
                               : "Installed. Up to date";
    if (s->state == "failed" && !s->error.empty())
        return "Didn't finish: " + s->error;
    if (s->plugin_newer || s->app_newer)
        return newer_text(*s) + (s->plugin_newer && s->app_newer ? " are" : " is") + " available";
    if (s->checked > 0)
        return (s->state == "current" ? "Up to date. Checked " : "Checked ") + ago_text(std::max(now - s->checked, 0LL));
    return "Looks at the newest release of PS5 Themes on GitHub";
}

// A QR code on an off-white tile: dark modules, the code 3/4 of the tile whatever its size (each theme's address is
// a different length, so its code has 25 to 33 modules: at whole pixels a module it was 116 to 132 px, 1.5). Module
// edges fall on whole pixels, so modules differ by a pixel at most; from version 2 up, at least 4 modules of quiet zone.
void draw_code(gfx::DrawList &list, const themes::qr::Code &code, const gfx::Rect &box)
{
    const int n = code.size;
    const float side = std::round(box.w * 0.75f), module = side / static_cast<float>(n);
    list.rounded_rect(box, 12.0f, theme().text);
    const float x0 = std::round(box.x + (box.w - side) / 2.0f), y0 = std::round(box.y + (box.h - side) / 2.0f);
    const auto edge = [&](float origin, int i) { return std::round(origin + static_cast<float>(i) * module); };
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n;)
        {
            if (!code.at(x, y))
            {
                ++x;
                continue;
            }
            int run = 1;
            while (x + run < n && code.at(x + run, y))
                ++run;
            const float left = edge(x0, x), top = edge(y0, y);
            list.rounded_rect({left, top, edge(x0, x + run) - left, edge(y0, y + 1) - top}, 0.0f, theme().page);
            x += run;
        }
}

const themes::Theme *find(const themes::Snapshot *s, const std::string &id)
{
    if (s != nullptr)
        for (const themes::Theme &t : s->themes)
            if (t.id == id)
                return &t;
    return nullptr;
}

// The console's Appearance looks: its Settings background (a light from the top left over a gradient, fitted to
// Sony's own Settings preview of each look, until that picture arrives), the dark it lays under words on a picture
// (base-mat.overlay) and the name of its Settings preview on the console.
struct Look
{
    const char *id;
    std::uint32_t top, bottom, light;
    float x, y; // where the light is, 0..1 of the screen
    std::uint32_t dark;
    const char *preview;
};
constexpr Look kLooks[] = {
    {"default", 0x0f111b, 0x23242c, 0x352f27, 0.15f, 0.3f, 0x020408, "PS5"},
    {"ps1", 0x2b2b2b, 0x373737, 0x212121, 0.2f, -0.05f, 0x0c121f, "PS"},
    {"ps2", 0x08080b, 0x1c1c24, 0x19193e, 0.15f, 0.2f, 0x0e091f, "PS2"},
    {"ps3", 0x000000, 0x131315, 0x3a3a3b, 0.2f, 0.1f, 0x0e091f, "PS3"},
    {"ps4", 0x1d1640, 0x323464, 0x2c3f42, 0.2f, 0.1f, 0x0e1f29, "PS4"},
};

// The console's own Settings background in a look: Sony's picture of Settings in it, read from the console (never
// shipped), its list wiped when it arrives (decode_artwork).
constexpr const char kPreviewName[] = "30thAnniv_Settings_Preview_";
std::string background_path(const Look &l)
{
    return "/api/asset?path=" +
           themes::query_value(std::string("/system_ex/rnps/apps/NPXS40008/assets/src/modules/system/appearance/"
                                           "assets/texture/") +
                               kPreviewName + l.preview + "_list.png");
}

const Look &look_of(const themes::Snapshot *s)
{
    if (s != nullptr)
        for (const Look &l : kLooks)
            if (s->look == l.id)
                return l;
    return kLooks[0];
}

// The console's focus shine, measured from recordings of 13.42's Settings and home screen: every 5 s a white wash
// crosses the focused row or tile from the left. Each point rises for 0.55 s and fades for 0.55 s, the right edge
// 0.2 s behind the left. Its height, about 40% white at the left and 45% at the right by those recordings, looked
// too strong beside the console on the same screen (1.5): half that. time in seconds.
void focus_shine(gfx::DrawList &list, const gfx::Rect &r, float radius, float amount, float time)
{
    const float t = std::fmod(time, 5.0f);
    const auto at = [t](float delay, float peak)
    {
        const float u = (t - delay) / 1.1f;
        const float s = u > 0.0f && u < 1.0f ? std::sin(u * 3.14159265f) : 0.0f;
        return peak * s * s;
    };
    const float left = at(0.0f, 0.2f), right = at(0.2f, 0.225f);
    if (amount > 0.01f && left + right > 0.0f)
        list.gradient_rect_h(r, radius, colour(0xffffff, left * amount), colour(0xffffff, right * amount));
}

// The console's focus on a list row (its Settings, measured at 1080p): a white edge 3 px wide round a box 2 px larger
// than the row, nothing inside it but the shine. amount is 0..1; time in seconds.
void focus_box(gfx::DrawList &list, const gfx::Rect &row, float amount, float time)
{
    if (amount <= 0.01f)
        return;
    const gfx::Rect r = row.inset(-2.0f);
    focus_shine(list, r, 4.0f, amount, time);
    list.bordered_rect(r, 4.0f, gfx::Color{0.0f, 0.0f, 0.0f, 0.0f}, 3.0f, colour(0xffffff, amount));
}

// The hairline between rows (white at 6%), hidden under the focus.
void divider(gfx::DrawList &list, const ui::ListStyle &s, const gfx::Rect &row, float focus)
{
    list.rounded_rect({row.x + s.padding, row.y + row.h + s.gap * 0.5f - 0.5f, row.w - 2.0f * s.padding, 1.0f}, 0.0f,
                      colour(0xffffff, 0.06f * (1.0f - focus)));
}

// A row's words as the console sets them: the name in its regular weight, what it does under it in the secondary
// white. right is where the words must stop.
void row_text(ui::Canvas &canvas, const ui::ListStyle &s, const gfx::Rect &row, const ui::ListItem &item, float right)
{
    const float left = row.x + s.padding, width = right - left, alpha = item.disabled ? 0.3f : 1.0f;
    if (item.subtitle.empty())
    {
        ui::paragraph(canvas.list, canvas.fonts.regular, item.title, left, row.cy() + 10.0f, s.title_size, width, 34.0f,
                      colour(0xffffff, alpha), 1);
        return;
    }
    ui::paragraph(canvas.list, canvas.fonts.regular, item.title, left, row.cy() - 4.0f, s.title_size, width, 34.0f,
                  colour(0xffffff, alpha), 1);
    ui::paragraph(canvas.list, canvas.fonts.regular, item.subtitle, left, row.cy() + 28.0f, s.subtitle_size, width,
                  28.0f, colour(0xffffff, 0.72f * alpha), 1);
}

// The console's switch: grey, the thumb on the right and brighter when on. No colour, no mark. right is its right
// edge.
void draw_switch(gfx::DrawList &list, float right, float cy, float on)
{
    const gfx::Rect track{right - 60.0f, cy - 16.0f, 60.0f, 32.0f};
    list.rounded_rect(track, 16.0f, colour(0xffffff, 0.12f + 0.12f * on));
    list.circle(track.x + 16.0f + 28.0f * on, cy, 13.0f, colour(0xffffff, 0.32f + 0.4f * on));
}

} // namespace

// The console's default look, from its interface file's colour, shape and state lists (13.42) and its Settings
// measured at 1080p: white text, secondary text at 72%, no accent colour (switches are grey), red #ed2024 for what
// went wrong. The background follows the console's look (Screen::backdrop).
const ui::Theme &theme()
{
    static const ui::Theme t = []
    {
        ui::Theme t = *ui::find_theme("tiles"); // flat: no shadows, glass or bevels
        t.id = "ps5themes";
        t.name = "PS5 Themes";
        t.page = colour(0x11141a); // the console's panels; also the QR code's dark modules
        t.surface = colour(0x11141a);
        t.surface_high = colour(0x2a2c33);
        t.text = t.page_text = colour(0xffffff);
        t.text_muted = t.page_text_muted = colour(0xffffff, 0.72f);
        t.primary = colour(0xffffff);
        t.on_primary = colour(0x141414);
        t.secondary = colour(0xffffff, 0.06f);
        t.on_secondary = colour(0xffffff);
        t.accent = colour(0xffffff);
        t.outline = colour(0xffffff, 0.06f);
        t.focus = colour(0xffffff);
        t.shadow = colour(0x000000, 0.5f);
        t.light = colour(0xffffff, 0.06f);
        t.danger = colour(0xed2024);
        t.success = colour(0x63b58c);
        t.warning = colour(0xffd219);
        t.radius = 10.0f;
        t.radius_card = 14.0f;
        t.focus_width = 3.0f;
        t.focus_gap = 4.0f;
        t.caps = false;
        t.tracking = 0.0f;
        t.pill_switches = true;
        t.omega = 18.0f;
        t.damping = 1.0f;
        t.sounds = audio::SoundSet::glass;
        t.dark = true;
        return t;
    }();
    return t;
}

gfx::ArtworkId artwork_id(const std::string &path)
{
    const auto id = static_cast<gfx::ArtworkId>(std::hash<std::string>{}(path));
    return id == 0 ? 1 : id;
}

gfx::ArtworkCache::Pixels decode_artwork(const std::string &path, const std::string &body, int limit)
{
    const std::size_t start = body.find_first_not_of(" \t\r\n");
    if (start != std::string::npos && body[start] == '<')
    {
        auto image = themes::svg::rasterize(body, std::min(kIconPixels, limit));
        if (!image)
            return {};
        return {image->width, image->height, std::move(image->rgba)};
    }
    if (themes::home::is_raw_picture(path)) // the plugin's decoded texture: width, height, then RGBA
    {
        std::uint32_t w = 0, h = 0;
        if (body.size() < 8)
            return {};
        std::memcpy(&w, body.data(), 4);
        std::memcpy(&h, body.data() + 4, 4);
        if (w < 1 || h < 1 || w > 8192 || h > 8192 || body.size() != 8 + std::size_t{w} * h * 4)
            return {};
        gfx::ArtworkCache::Pixels result{static_cast<int>(w), static_cast<int>(h), {}};
        const int wanted = themes::home::address_width(path);
        result.rgba = themes::picture::fit_width(reinterpret_cast<const std::uint8_t *>(body.data()) + 8, result.width,
                                                 result.height, wanted > 0 ? std::min(wanted, limit) : limit);
        if (result.height > limit)
            return {};
        return result; // (moved: `cond ? result : {}` would copy it, a whole picture more at once)
    }
    const auto *data = reinterpret_cast<const stbi_uc *>(body.data());
    const int size = static_cast<int>(body.size());
    int width = 0, height = 0, channels = 0;
    if (body.empty() || !stbi_info_from_memory(data, size, &width, &height, &channels) || width < 1 || height < 1 ||
        width > limit || height > limit)
        return {};
    stbi_uc *pixels = stbi_load_from_memory(data, size, &width, &height, &channels, 4);
    if (pixels == nullptr)
        return {};
    const bool card = path.starts_with("/api/theme/preview?") && !themes::is_scene_path(path);
    const bool settings = path.starts_with("/api/asset?") && path.find(kPreviewName) != std::string::npos &&
                          path.ends_with("_list.png"); // (the console's Settings background)
    // A card's at its size, the live preview's at the width it asked for; the rest as they are.
    const int most = card ? kCardPixels : settings ? 0 : themes::home::address_width(path);
    gfx::ArtworkCache::Pixels result{width, height, {}};
    result.rgba = themes::picture::fit_width(pixels, result.width, result.height, most);
    stbi_image_free(pixels);
    if (settings)
        themes::picture::settings_background(result.width, result.height, result.rgba);
    return result;
}

Screen::Screen(const ui::Fonts &fonts, themes::Link &link, Hooks hooks)
    : fonts_(fonts), link_(link), hooks_(std::move(hooks)),
      artwork_(hooks_.upload, hooks_.release,
               // The cards' pictures at 1280 x 720 (3.7 MB each), the eight nearest the focus, and the preview's
               // two at 1920 x 1080 (8.3 MB each).
               // The live preview asks for up to 36 (its pictures and the console's icons it draws).
               gfx::ArtworkLimits{.texture_bytes = 48u << 20, .requests = 40, .max_dimension = 2048}, hooks_.fetch),
      live_(hooks_.read)
{
    row_.style.theme = theme();
    row_.style.mode = ui::CarouselMode::leading;
    // The console's home screen row: the focused tile 168 px, the others 106 (1.58 times), their tops in line and
    // no words under them (the focused one's name and state are above the row, draw_themes).
    constexpr float kCardWidth = 240.0f, kCardGrow = 168.0f / 106.0f, kCardAspect = 16.0f / 9.0f;
    row_.style.item_width = kCardWidth;
    row_.style.gap = 24.0f;
    row_.style.counter = false;
    row_.style.card.art_aspect = kCardAspect;
    row_.style.card.text = ui::CardText::none;
    row_.style.card.focus_scale = kCardGrow;
    // The kit grows the focused card about its centre: down by half its growth, its top stays in line.
    row_.style.card.lift = -kCardWidth / kCardAspect * (kCardGrow - 1.0f) * 0.5f;
    row_.style.card.shadow = false;
    row_.style.sounds.cancel = audio::Cue::count; // Circle does nothing on Themes: no sound that says it did
    row_.art = [](ui::Canvas &canvas, const gfx::Rect &art, float radius, const ui::CardItem &item, float focus)
    {
        if (item.texture != 0)
            canvas.list.image(item.texture, art, ui::cover_uv(item.uv, item.image_aspect, art), colour(0xffffff),
                              radius);
        else
        {
            // No picture: a plate with the name, as the console does for a game without art.
            canvas.list.rounded_rect(art, radius, theme().surface_high);
            ui::paragraph(canvas.list, canvas.fonts.semibold, item.title, art.cx(), art.cy() + 4.0f, 26.0f,
                          art.w - 48.0f, 32.0f, theme().text_muted, 2, gfx::Align::center);
        }
        focus_shine(canvas.list, art, radius, std::clamp(focus, 0.0f, 1.0f), canvas.time);
    };
    row_.set_bounds({kLeft, kRowTop, kRight - kLeft, row_.preferred_height() - row_.style.card.lift});

    const auto list_style = [](ui::ListStyle &s)
    {
        s.theme = theme();
        s.highlight.kind = ui::HighlightKind::none; // each row draws the console's focus box (focus_box)
        s.highlight.breathe = false;                // nothing pulses that isn't live
        s.row_height = 96.0f;                       // 98 apart, as the console's Settings rows are
        s.gap = 2.0f;
        s.padding = 24.0f;
        s.title_size = 28.0f;
        s.subtitle_size = 22.0f;
        s.value_size = 24.0f;
        s.header_size = 22.0f;
        s.header_height = 64.0f;
        s.entrance_step = 0.0f;
        s.focus_shift = 0.0f;
    };
    list_style(activity_.style);
    activity_.set_bounds({kLeft - 24.0f, kPageTop + 40.0f, 900.0f, kBottom - 64.0f - (kPageTop + 40.0f)});
    // Each row drawn here: the time moves on by itself, and a red dot beside it marks what didn't work, so every
    // title keeps one left edge.
    activity_.content = [this](ui::Canvas &canvas, const gfx::Rect &row, const ui::ListItem &item, int, float focus)
    {
        const auto &list = *view_.activity;
        if (item.tag < 0 || item.tag >= static_cast<int>(list.size()))
            return;
        const Entry &e = list[static_cast<std::size_t>(item.tag)];
        const ui::Theme &t = theme();
        focus_box(canvas.list, row, focus, canvas.time);
        const float right = row.x + row.w - activity_.style.padding;
        const std::string when = e.pending ? "Under way" : ago(e.at_ms);
        const float when_x = right - fonts_.regular.measure(when, 22.0f);
        ui::text(canvas.list, fonts_.regular, when, right, row.cy() + 8.0f, 22.0f, e.pending ? t.text : t.text_muted,
                 gfx::Align::right);
        if (e.failed)
            canvas.list.circle(when_x - 16.0f, row.cy(), 5.0f, t.danger);
        ui::ListItem words;
        words.title = e.title;
        if (!e.pending)
            words.subtitle = e.detail;
        row_text(canvas, activity_.style, row, words, when_x - 48.0f);
        divider(canvas.list, activity_.style, row, focus);
    };

    list_style(sections_.style);
    sections_.set_bounds({kLeft - 24.0f, kPageTop + 40.0f, 520.0f, std::size(kSections) * 98.0f});
    std::vector<ui::ListItem> rows(std::size(kSections));
    for (std::size_t i = 0; i < rows.size(); ++i)
        rows[i].title = kSections[i];
    sections_.set_items(std::move(rows));
    sections_.set_focus(0, true);
    // The console's left column: one line each, the open section white and the others quieter, the box only while
    // the focus is in this column.
    sections_.content = [this](ui::Canvas &canvas, const gfx::Rect &row, const ui::ListItem &item, int i, float focus)
    {
        focus_box(canvas.list, row, focus, canvas.time);
        const gfx::Color ink = colour(0xffffff, i == sections_.focus() ? 1.0f : 0.45f);
        const float x = row.x + sections_.style.padding;
        if (const gfx::Artwork art = artwork_.get(artwork_id(section_icon_path(i)));
            art.status == gfx::ArtworkStatus::ready)
            // (the icons keep a margin in their box: the drawn part is about 28 px, the console's size)
            canvas.list.image(art.texture, {x - 6.0f, row.cy() - 24.0f, 48.0f, 48.0f}, gfx::kFullUv, ink);
        ui::text(canvas.list, canvas.fonts.regular, item.title, x + 50.0f, row.cy() + 10.0f, sections_.style.title_size,
                 ink);
    };

    list_style(pane_.style);
    pane_.set_bounds({kPaneLeft, kPageTop + 40.0f, kPaneRight - kPaneLeft, kBottom - 64.0f - (kPageTop + 40.0f)});
    // Each row as the console's: the focus box, the words, what's at the end (pane_.trailing) and a hairline under it.
    pane_.content = [this](ui::Canvas &canvas, const gfx::Rect &row, const ui::ListItem &item, int i, float focus)
    {
        focus_box(canvas.list, row, focus, canvas.time);
        row_text(canvas, pane_.style, row, item, row.x + row.w - pane_.style.padding - 240.0f);
        pane_.trailing(canvas, row, item, i, focus);
        divider(canvas.list, pane_.style, row, focus);
    };
    pane_.trailing = [this](ui::Canvas &canvas, const gfx::Rect &row, const ui::ListItem &item, int, float)
    {
        ui::Painter paint(canvas.list, canvas.fonts, theme());
        const float right = row.x + row.w - 24.0f;
        if (item.tag >= kTagNotice && item.tag < kTagNotice + 3 && view_.settings)
        {
            const int on = view_.settings->on(kNotices[item.tag - kTagNotice].id);
            canvas.list.push_opacity(on < 0 ? 0.3f : 1.0f);
            draw_switch(canvas.list, right, row.cy(), on > 0 ? 1.0f : 0.0f);
            canvas.list.pop_opacity();
        }
        else if (item.tag >= kTagMode && item.tag < kTagMode + 3)
        {
            const bool chosen = view_.access && view_.access->mode == kModes[item.tag - kTagMode].id;
            if (armed_ == item.tag)
                ui::text(canvas.list, canvas.fonts.regular, "Press again to allow it", right, row.cy() + 8.0f, 24.0f,
                         theme().danger, gfx::Align::right);
            else if (chosen)
                paint.radio({right - 32.0f, row.cy() - 16.0f, 32.0f, 32.0f}, 1.0f, ui::Look{});
            else // an open ring, as the console draws one not chosen (the kit's dark well vanished on the row)
                canvas.list.ring(right - 16.0f, row.cy(), 15.0f, 2.0f, theme().text_muted);
        }
        else if (item.tag >= kTagDevice && item.tag < kTagClean)
            ui::text(canvas.list, canvas.fonts.regular, armed_ == item.tag ? "Press again to forget" : "Forget", right,
                     row.cy() + 8.0f, 24.0f, armed_ == item.tag ? theme().danger : theme().text_muted,
                     gfx::Align::right);
        else if (item.tag == kTagClean)
            ui::text(canvas.list, canvas.fonts.regular, armed_ == item.tag ? "Press again to remove" : item.value,
                     right, row.cy() + 8.0f, 24.0f, armed_ == item.tag ? theme().danger : theme().text_muted,
                     gfx::Align::right);
        else if (item.tag == kTagInstall)
            ui::text(canvas.list, canvas.fonts.regular, armed_ == item.tag ? "Press again to install" : item.value,
                     right, row.cy() + 8.0f, 24.0f, armed_ == item.tag ? theme().text : theme().text_muted,
                     gfx::Align::right);
        else if (item.tag == kTagAuto && view_.software)
            draw_switch(canvas.list, right, row.cy(), view_.software->automatic ? 1.0f : 0.0f);
        else if (item.tag == kTagMusic)
            draw_switch(canvas.list, right, row.cy(), music_ ? 1.0f : 0.0f);
    };

    log_view_.style.theme = theme();
    log_view_.style.footer = false;
    log_view_.style.sounds.step = audio::Cue::focus; // a line at a time, as a list moves
    log_view_.style.panel = true;
    log_view_.style.body_size = 20.0f;
    log_view_.style.line_height = 1.4f;
    log_view_.style.block_gap = 6.0f;
    log_view_.style.padding = 24.0f;
    log_view_.set_bounds({kPaneLeft, kPageTop + 40.0f, kPaneRight - kPaneLeft, kBottom - 64.0f - (kPageTop + 40.0f)});

    link_.note(std::string("Themes App ") + kAppVersion + " opened",
               "Everything it does is listed here, with what came of it, until it closes.", false);
}

// ---- input ----

void Screen::say(std::string text, bool trouble)
{
    notice_ = std::move(text);
    notice_trouble_ = trouble;
    notice_left_ = kNoticeSeconds;
}

void Screen::update(const themes::Link::View &view, const InputFrame &input, float dt, ui::Feedback &feedback)
{
    const bool was_applying = view_.applying;
    view_ = view;
    bool knocked = false;
    if (view_.notice_id != notice_seen_)
    {
        quit_when_started_ = false; // (refused, or nothing answered)
        notice_seen_ = view_.notice_id;
        if (!view_.notice.empty())
        {
            say(view_.notice, true);
            feedback.play(audio::Cue::error);
            knocked = true;
            if (!view_.applying)
                watching_apply_ = false; // the apply was refused before it started: this was its sound
        }
    }
    if (const themes::Software *sw = view_.software.get())
    {
        // The app's own update: once PS5 Themes has it under way, the app closes (its files go in after).
        if (quit_when_started_ && sw->busy && sw->state != "checking" && hooks_.quit)
        {
            if (hooks_.log)
                hooks_.log("closing for the app's update");
            hooks_.quit();
        }
        if (!told_update_ && !sw->busy && sw->state != "done" && (sw->plugin_newer || sw->app_newer))
        {
            told_update_ = true;
            say(newer_text(*sw) + (sw->plugin_newer && sw->app_newer ? " are" : " is") +
                    " available. Install it in Settings, under Software update.",
                false);
        }
    }
    // A theme the player applied here is done: one chime when it is on the console (the card's mark moves to it),
    // else one knock and what the plugin said, for a while. The whole story is in Activity.
    if (watching_apply_ && was_applying && !view_.applying)
    {
        watching_apply_ = false;
        const std::string on = view_.snapshot ? view_.snapshot->applied : std::string();
        if (on == (watching_id_ == kNone ? std::string() : watching_id_))
            feedback.play(audio::Cue::notify);
        else if (!knocked)
        {
            feedback.play(audio::Cue::error);
            const std::string said = view_.snapshot ? themes::first_sentence(view_.snapshot->result) : std::string();
            say(said.empty() ? std::string("That theme wasn't applied. Activity says why.") : said, true);
        }
    }
    notice_left_ = std::max(notice_left_ - dt, 0.0f);
    armed_left_ = std::max(armed_left_ - dt, 0.0f);
    if (armed_left_ <= 0.0f)
        armed_ = 0;

    sync_cards();
    sync_activity();
    sync_pane();
    if (preview_ && (view_.reach != themes::Link::Reach::ready || !find(view_.snapshot.get(), preview_id_)))
        preview_ = false; // the plugin went, or the theme did
    // The page on screen is read while it shows. Themes and About need who can open the web manager.
    constexpr Page kSectionPages[] = {Page::settings, Page::access, Page::storage, Page::log, Page::software,
                                      Page::access};
    link_.want(tab_ == Tab::settings ? kSectionPages[std::clamp(sections_.focus(), 0, 5)]
               : tab_ == Tab::themes ? Page::access
                                     : Page::none);

    const std::size_t heard = feedback.cues.size();
    if (view_.reach != themes::Link::Reach::ready && offers_start() && input.is_pressed(Action::confirm))
    {
        feedback.play(audio::Cue::select);
        link_.start_now();
    }
    if (view_.reach == themes::Link::Reach::ready)
    {
        if (preview_)
            update_preview(input, feedback);
        else if (input.is_pressed(Action::page_prev))
            switch_tab(-1, feedback);
        else if (input.is_pressed(Action::page_next))
            switch_tab(1, feedback);
        else if (tab_ == Tab::themes)
            update_themes(input, feedback);
        else if (tab_ == Tab::activity)
            update_activity(input, feedback);
        else
            update_settings(input, feedback);
    }
    // A list or row refuses a move past its end with the knock that means "not done": here it is the edge tick,
    // once, not again while the stick is held.
    if (input.nav != Direction::none)
    {
        std::vector<audio::CueEvent> &cues = feedback.cues;
        for (std::size_t i = heard; i < cues.size();)
        {
            if (cues[i].cue == audio::Cue::error && input.nav_repeat)
            {
                cues.erase(cues.begin() + static_cast<std::ptrdiff_t>(i));
                continue;
            }
            if (cues[i].cue == audio::Cue::error)
                cues[i] = {audio::Cue::focus, 0.75f, cues[i].pan, 0.6f, cues[i].set};
            ++i;
        }
    }

    row_.update(dt);
    activity_.update(dt);
    sections_.update(dt);
    pane_.update(dt);
    log_view_.update(dt);
    sync_live();
    sync_artwork();
    behind_fade_ = std::min(behind_fade_ + dt * 3.0f, 1.0f);
    if (backdrop_ != 0 && artwork_.get(backdrop_).status == gfx::ArtworkStatus::ready)
        backdrop_in_ = std::min(backdrop_in_ + dt * 3.0f, 1.0f);
    const float target_bar = static_cast<float>(tab_);
    tab_bar_ += (target_bar - tab_bar_) * std::min(1.0f, dt * 14.0f);
    page_t_ = std::min(page_t_ + dt, 1.0f);
    picture_ = page_alpha(Tab::themes); // (the theme's picture is the Themes page's: it leaves and comes with it)
    preview_in_ += ((preview_ ? 1.0f : 0.0f) - preview_in_) * std::min(1.0f, dt * 14.0f);
    if (!preview_ && preview_in_ < 0.01f)
        preview_in_ = 0.0f;
    // (counted once the picture shows: one still loading keeps its labels)
    const std::string shown = preview_path(preview_cc_);
    if (live_ready() || (!shown.empty() && artwork_.get(artwork_id(shown)).status == gfx::ArtworkStatus::ready))
        chrome_left_ = std::max(chrome_left_ - dt, 0.0f);
}

// The console's page change (13.42 Settings, from a clip at 30 fps): the page left fades out over 0.1 s, the new one
// fades in over 0.1 s from 0.067 s on, both in place.
float Screen::page_alpha(Tab which) const
{
    if (which == tab_)
        return page_from_ == tab_ ? 1.0f : std::clamp((page_t_ - 0.067f) / 0.1f, 0.0f, 1.0f);
    return which == page_from_ ? std::max(1.0f - page_t_ / 0.1f, 0.0f) : 0.0f;
}

// L1 and R1, or Circle back to Themes (`cue` none: the list played its own).
void Screen::switch_tab(int step, ui::Feedback &feedback, audio::Cue cue)
{
    const int next = static_cast<int>(tab_) + step;
    if (next < 0 || next > 2)
        return edge(feedback);
    page_from_ = tab_, page_t_ = 0.0f;
    tab_ = static_cast<Tab>(next);
    in_pane_ = false;
    armed_ = 0;
    if (cue != audio::Cue::count)
        feedback.play(cue);
}

// The end of a row, a list or the pages: the move a fourth lower and quieter, not the sound that says something
// failed.
void Screen::edge(ui::Feedback &feedback)
{
    feedback.play(audio::Cue::focus, 0.75f, 0.0f, 0.6f);
}

void Screen::update_themes(const InputFrame &input, ui::Feedback &feedback)
{
    if (ids_.empty())
        return;
    // Triangle, the viewpoint: the theme seen as the console will show it. No theme has nothing of its own to show.
    if (input.is_pressed(Action::north))
    {
        if (const int at = row_.focus(); at > 0 && at < static_cast<int>(ids_.size()))
        {
            preview_ = true;
            preview_cc_ = false;
            preview_id_ = ids_[at];
            chrome_left_ = kChromeSeconds;
            live_scene_.reset();
            if (view_.snapshot && themes::version_number(view_.snapshot->version) >= themes::kLiveVersion)
            {
                // In the console's look (plugin 2.04 on; "" before), as its pieces are named: PS1's are "ps".
                const std::string &look = view_.snapshot->look;
                live_.request(preview_id_, look == "ps1" ? std::string("ps") : look);
            }
            feedback.play(audio::Cue::select);
        }
        return;
    }
    const ui::Event event = row_.handle(input, feedback);
    const int at = row_.focus();
    if (at < 0 || at >= static_cast<int>(ids_.size()))
        return;
    if (event == ui::Event::activated)
    {
        if (link_.apply(ids_[at], names_[at]))
        {
            watching_apply_ = true;
            watching_id_ = ids_[at];
            notice_left_ = 0.0f;
        }
        else
            say("A theme is still being applied. Wait for it to finish.", true);
    }
    else if (event == ui::Event::refused && at > 0)
    {
        if (const themes::Theme *t = find(view_.snapshot.get(), ids_[at]); t && !t->compatible)
        {
            const std::string why = "It was made for firmware " + t->firmware + "; this console runs " +
                                    view_.snapshot->firmware + ".";
            say(t->name + " can't be applied here. " + why, true);
            link_.note(t->name + " wasn't applied", why, true);
        }
    }
}

// L1 and R1 between the home screen and the Control Center; Circle, or Triangle again, back to the themes. Any press
// brings the labels back.
void Screen::update_preview(const InputFrame &input, ui::Feedback &feedback)
{
    if (input.pressed != 0 || input.nav != Direction::none)
        chrome_left_ = kChromeSeconds;
    if (input.is_pressed(Action::back) || input.is_pressed(Action::north))
    {
        preview_ = false;
        feedback.play(audio::Cue::back);
        if (hooks_.log)
            hooks_.log("preview closed"); // (with the memory in use, for the kernel log)
    }
    else if (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next))
    {
        const bool cc = input.is_pressed(Action::page_next);
        if (cc == preview_cc_)
            return edge(feedback);
        preview_cc_ = cc;
        feedback.play(audio::Cue::tab);
    }
}

void Screen::update_activity(const InputFrame &input, ui::Feedback &feedback)
{
    if (activity_.handle(input, feedback) == ui::Event::cancelled)
        switch_tab(-static_cast<int>(tab_), feedback, audio::Cue::count);
}

void Screen::update_settings(const InputFrame &input, ui::Feedback &feedback)
{
    const auto section = static_cast<Section>(std::max(sections_.focus(), 0));
    const bool enterable = section == Section::log ? view_.log != nullptr : !pane_.items().empty();
    if (!in_pane_)
    {
        // Cross sounds only where it opens something.
        sections_.style.sounds.activate = enterable ? audio::Cue::select : audio::Cue::count;
        const int before = sections_.focus();
        const ui::Event event = sections_.handle(input, feedback);
        if (sections_.focus() != before)
        {
            pane_key_.clear(); // another section's rows
            armed_ = 0;
        }
        if (event == ui::Event::cancelled)
            switch_tab(-static_cast<int>(tab_), feedback, audio::Cue::count);
        else if (enterable && (event == ui::Event::activated || (input.nav == Direction::right && !input.nav_repeat)))
        {
            in_pane_ = true;
            if (event != ui::Event::activated)
                feedback.play(audio::Cue::focus);
        }
        return;
    }
    if (input.nav == Direction::left) // back to the sections, as Circle
    {
        if (!input.nav_repeat)
        {
            in_pane_ = false;
            armed_ = 0;
            feedback.play(audio::Cue::back);
        }
        return;
    }
    if (section == Section::log)
    {
        if (log_view_.handle(input, feedback) == ui::Event::cancelled)
            in_pane_ = false;
        return;
    }
    const int before = pane_.focus();
    if (before >= 0 && before < static_cast<int>(pane_.items().size()))
    {
        // A switch clicks; the mode already chosen does nothing, so it says nothing.
        const int tag = pane_.items()[static_cast<std::size_t>(before)].tag;
        const bool chosen = tag >= kTagMode && tag < kTagMode + 3 && view_.access &&
                            view_.access->mode == kModes[tag - kTagMode].id;
        const bool toggle = (tag >= kTagNotice && tag < kTagNotice + 3) || tag == kTagMusic;
        pane_.style.sounds.activate = toggle ? audio::Cue::toggle : chosen ? audio::Cue::count : audio::Cue::select;
    }
    const ui::Event event = pane_.handle(input, feedback);
    if (pane_.focus() != before)
        armed_ = 0;
    if (event == ui::Event::cancelled)
    {
        in_pane_ = false;
        armed_ = 0;
    }
    else if (event == ui::Event::activated && pane_.focus() >= 0)
        press_pane_row(pane_.items()[static_cast<std::size_t>(pane_.focus())].tag, feedback);
}

void Screen::press_pane_row(int tag, ui::Feedback &feedback)
{
    const auto arm = [&]
    {
        armed_ = tag;
        armed_left_ = kArmedSeconds;
    };
    if (tag >= kTagNotice && tag < kTagNotice + 3 && view_.settings)
    {
        const Notice &n = kNotices[tag - kTagNotice];
        const int on = view_.settings->on(n.id);
        if (on < 0)
            return;
        link_.set_setting(n.id, on == 0, std::string(n.name) + (on == 0 ? ": on" : ": off"));
    }
    else if (tag >= kTagMode && tag < kTagMode + 3 && view_.access)
    {
        const Mode &m = kModes[tag - kTagMode];
        if (view_.access->mode == m.id)
            return;
        if (std::string_view(m.id) == "network" && armed_ != tag)
        {
            arm(); // opening it to everyone on the network takes a second press
            return;
        }
        armed_ = 0;
        link_.set_access(m.id, std::string("Who can open the web manager: ") + m.name);
    }
    else if (tag >= kTagDevice && tag < kTagClean && view_.access)
    {
        const std::size_t i = static_cast<std::size_t>(tag - kTagDevice);
        if (i >= view_.access->devices.size())
            return;
        if (armed_ != tag)
            return arm();
        armed_ = 0;
        const themes::Device &d = view_.access->devices[i];
        link_.forget_device(d.id, "Forgot " + (d.name.empty() ? std::string("a device") : d.name));
    }
    else if (tag == kTagCheck)
    {
        if (view_.software && view_.software->busy)
            return;
        link_.check_software("Looked for updates");
    }
    else if (tag == kTagMusic)
    {
        music_ = !music_;
        if (hooks_.set_music)
            hooks_.set_music(music_);
    }
    else if (tag == kTagAuto && view_.software)
    {
        const bool on = !view_.software->automatic;
        link_.set_setting("updates", on, std::string("Look for updates by itself: ") + (on ? "on" : "off"));
    }
    else if (tag == kTagInstall && view_.software)
    {
        if (view_.applying)
        {
            say("Wait for the theme to finish applying, then install.", true);
            feedback.play(audio::Cue::error);
            return;
        }
        if (armed_ != tag)
            return arm();
        armed_ = 0;
        quit_when_started_ = view_.software->app_newer;
        link_.install_software("Installing " + newer_text(*view_.software));
    }
    else if (tag == kTagClean)
    {
        if (view_.applying)
        {
            say("Wait for the theme to finish applying, then remove them.", true);
            feedback.play(audio::Cue::error);
            return;
        }
        if (armed_ != tag)
            return arm();
        armed_ = 0;
        link_.clean_storage("Removed the copies for other firmware");
    }
}

// ---- what the rows and cards show ----

// The cards follow the plugin's list; rebuilt only when what they show changes, keeping the focus on its theme.
void Screen::sync_cards()
{
    const themes::Snapshot *s = view_.snapshot.get();
    if (s == nullptr)
        return;
    std::string key = s->applied + '\n';
    for (const themes::Theme &t : s->themes)
        key += t.id + '\t' + t.name + '\t' + t.firmware + '\t' + (t.compatible ? "1" : "0") + '\t' +
               std::to_string(t.has_cover ? t.cover_time : -1) + '\n';
    if (key == cards_key_)
        return;
    cards_key_ = std::move(key);

    const int at = row_.focus();
    const std::string focused = at >= 0 && at < static_cast<int>(ids_.size()) ? ids_[at] : s->applied;
    ids_.assign(1, kNone);
    names_.assign(1, "No Theme");
    paths_.assign(1, std::string());
    std::vector<ui::CardItem> items(1);
    items[0].title = "No Theme";
    items[0].subtitle = s->applied.empty() ? "Applied" : "The console's own look";
    items[0].tag = s->applied.empty() ? kApplied : 0;
    for (const themes::Theme &t : s->themes)
    {
        ui::CardItem card;
        card.title = t.name;
        card.tag = t.id == s->applied ? kApplied : 0;
        card.disabled = !t.compatible;
        card.subtitle = card.tag == kApplied ? "Applied" : !t.compatible ? "Made for " + t.firmware : std::string();
        ids_.push_back(t.id);
        names_.push_back(t.name);
        paths_.push_back(t.has_cover ? themes::cover_path(t) : std::string());
        items.push_back(std::move(card));
    }
    row_.set_items(std::move(items));
    const auto again = std::find(ids_.begin(), ids_.end(), focused.empty() ? kNone : focused);
    row_.set_focus(again == ids_.end() ? 0 : static_cast<int>(again - ids_.begin()), true);
}

// The console's button pictures always (and its section icons on Settings), then pictures for the focused card
// first and outward; the cache drops the farthest when it needs room.
void Screen::sync_artwork()
{
    std::vector<gfx::ArtworkRequest> wanted;
    const std::string background = background_path(look_of(view_.snapshot.get()));
    if (view_.reach == themes::Link::Reach::ready)
        wanted.push_back({artwork_id(background), background});
    if (const gfx::ArtworkId id = view_.reach == themes::Link::Reach::ready ? artwork_id(background) : 0; id != backdrop_)
        backdrop_ = id, backdrop_in_ = 0.0f;
    if (view_.reach == themes::Link::Reach::ready)
        for (int i = 0; i < kIcons; ++i)
            wanted.push_back({artwork_id(icon_path(i)), icon_path(i)});
    if (view_.reach == themes::Link::Reach::ready && tab_ == Tab::settings)
        for (int i = 0; i < static_cast<int>(std::size(kSectionIcons)); ++i)
            wanted.push_back({artwork_id(section_icon_path(i)), section_icon_path(i)});
    if (view_.reach == themes::Link::Reach::ready && tab_ != Tab::settings && (preview_ || preview_in_ > 0.0f))
        wanted.push_back({artwork_id(section_icon_path(kInfoIcon)), section_icon_path(kInfoIcon)});
    const std::size_t icons = wanted.size();
    if (preview_ || preview_in_ > 0.0f)
    {
        live_wanted(wanted);
        if (!live_ready()) // (the stored pictures while it is worked out, or when it can't be)
            for (const bool cc : {preview_cc_, !preview_cc_})
                if (const std::string p = preview_path(cc); !p.empty())
                    wanted.push_back({artwork_id(p), p});
    }
    const int n = static_cast<int>(paths_.size());
    const int at = std::clamp(row_.focus(), 0, std::max(n - 1, 0));
    for (int d = 0; d < n && wanted.size() < icons + 9; ++d)
        for (const int i : {at + d, at - d})
            if (i >= 0 && i < n && !paths_[i].empty() && (d > 0 || i == at) &&
                std::none_of(wanted.begin(), wanted.end(), [&](const gfx::ArtworkRequest &r) { return r.path == paths_[i]; }))
                wanted.push_back({artwork_id(paths_[i]), paths_[i]});
    artwork_.select(wanted);
    artwork_.pump(2);
    const themes::Snapshot *s = view_.snapshot.get();
    for (int i = 0; i < n; ++i)
    {
        ui::CardItem &card = row_.item(i);
        const gfx::Artwork art = paths_[i].empty() ? gfx::Artwork{} : artwork_.get(artwork_id(paths_[i]));
        card.texture = art.status == gfx::ArtworkStatus::ready ? art.texture : 0;
        card.image_aspect = art.aspect;
        // The bar on the card being applied, each frame rather than by rebuilding the row.
        card.progress = s != nullptr && view_.applying && s->percent >= 0 && ids_[i] == s->applying
                            ? static_cast<float>(s->percent) / 100.0f
                            : -1.0f;
    }
    const gfx::ArtworkId target = n > 0 && !paths_[at].empty() ? artwork_id(paths_[at]) : 0;
    if (target != behind_)
    {
        behind_before_ = behind_;
        behind_ = target;
        behind_fade_ = 0.0f;
    }

    // The code for the focused theme's editor (or a new theme), made again only when the address changes.
    const std::string address = manager_address();
    std::string text;
    if (!address.empty() && n > 0)
        text = "http://" + address + (ids_[at] == kNone ? "/#/library/new" : "/#/edit/" + themes::query_value(ids_[at]));
    if (text != qr_text_)
    {
        qr_text_ = text;
        qr_ = text.empty() ? std::nullopt : themes::qr::encode(text);
    }
    text = address.empty() ? std::string() : "http://" + address + "/#/library";
    if (text != library_qr_text_)
    {
        library_qr_text_ = text;
        library_qr_ = text.empty() ? std::nullopt : themes::qr::encode(text);
    }
}

void Screen::sync_activity()
{
    const auto &list = *view_.activity;
    if (view_.activity.get() == activity_seen_)
        return;
    const int old_focus = activity_.focus();
    const std::size_t added = list.size() >= activity_count_ ? list.size() - activity_count_ : 0;
    activity_seen_ = view_.activity.get();
    activity_count_ = list.size();
    std::vector<ui::ListItem> rows;
    for (std::size_t k = list.size(); k-- > 0;)
    {
        const Entry &e = list[k];
        ui::ListItem row;
        row.title = e.title;
        row.tag = static_cast<int>(k);
        rows.push_back(std::move(row));
    }
    activity_.set_items(std::move(rows));
    // The newest stays in view; an older one the player is reading stays under the focus.
    activity_.set_focus(old_focus <= 0 ? 0 : std::min(old_focus + static_cast<int>(added), static_cast<int>(list.size()) - 1),
                        true);
}

// The Settings pane's rows, for the section under the focus; rebuilt when what they list changes.
void Screen::sync_pane()
{
    const auto section = static_cast<Section>(std::max(sections_.focus(), 0));
    std::vector<ui::ListItem> rows;
    std::string key = std::to_string(static_cast<int>(section));
    const auto row = [](std::string title, std::string subtitle, int tag)
    {
        ui::ListItem r;
        r.title = std::move(title), r.subtitle = std::move(subtitle), r.tag = tag;
        return r;
    };
    // The kit sets a header's title in capitals: the label goes in value, and draw_settings sets it as written.
    const auto header = [](std::string label)
    {
        ui::ListItem r;
        r.value = std::move(label), r.header = true;
        return r;
    };
    if (section == Section::sound)
        rows.push_back(row("Background Music", "Plays while this app is open", kTagMusic));
    if (section == Section::notifications && view_.settings)
        for (int i = 0; i < 3; ++i)
            if (view_.settings->on(kNotices[i].id) >= 0)
                rows.push_back(row(kNotices[i].name, kNotices[i].what, kTagNotice + i));
    if (section == Section::devices && view_.access)
    {
        rows.push_back(header("Who can open the web manager"));
        for (int i = 0; i < 3; ++i)
            rows.push_back(row(kModes[i].name, kModes[i].what, kTagMode + i));
        rows.push_back(header("Phones and computers allowed"));
        const std::time_t now = hooks_.clock();
        for (std::size_t i = 0; i < view_.access->devices.size() && i < 32; ++i)
        {
            const themes::Device &d = view_.access->devices[i];
            const std::string seen = d.seen > 0 ? "Last opened it " + ago_text(std::max<long long>(now - d.seen, 0)) : "";
            rows.push_back(row(d.name.empty() ? "Unnamed Device" : d.name,
                               seen + (d.address.empty() ? "" : "  \xc2\xb7  " + d.address), kTagDevice + static_cast<int>(i)));
            key += d.id;
        }
        if (view_.access->devices.empty())
            rows.push_back(header("None yet. Open the web manager on a phone to allow it"));
    }
    if (section == Section::storage && view_.storage && view_.storage->other > 0)
    {
        std::string names;
        for (const std::string &f : view_.storage->other_firmware)
            names += (names.empty() ? "" : ", ") + f;
        ui::ListItem clean = row("Remove Copies for Other Firmware", "Firmware " + names + ": left from before an update",
                                 kTagClean);
        clean.value = themes::size_text(view_.storage->other);
        rows.push_back(std::move(clean));
    }
    if (section == Section::software)
    {
        const themes::Software *sw = view_.software.get();
        rows.push_back(row("Check for Updates", software_text(sw, hooks_.clock()), kTagCheck));
        if (sw && !sw->busy && sw->state != "done" && (sw->plugin_newer || sw->app_newer))
        {
            ui::ListItem install = row("Install " + newer_text(*sw),
                                       sw->app_newer ? "From GitHub. This app closes; the console says when it's ready"
                                                     : "From GitHub. PS5 Themes restarts by itself; your theme stays on",
                                       kTagInstall);
            install.value = themes::size_text((sw->plugin_newer ? sw->plugin_bytes : 0) + (sw->app_newer ? sw->app_bytes : 0));
            rows.push_back(std::move(install));
        }
        if (sw)
            rows.push_back(row("Check for Updates Automatically", "Once a day, when this app opens", kTagAuto));
        key += sw && sw->automatic ? "+" : "-";
    }
    for (const ui::ListItem &r : rows)
        key += '\n' + r.title + '\t' + r.subtitle + '\t' + r.value;
    if (key != pane_key_)
    {
        pane_key_ = key;
        const int focus = pane_.focus();
        // Storage's one action sits under its facts (draw_settings); the other sections' rows fill the pane.
        const float top = section == Section::storage ? kStorageActionTop : kPageTop + 40.0f;
        pane_.set_bounds({kPaneLeft, top, kPaneRight - kPaneLeft, kBottom - 64.0f - top});
        pane_.set_items(std::move(rows));
        if (!pane_.items().empty())
            pane_.set_focus(std::clamp(focus, 0, static_cast<int>(pane_.items().size()) - 1), true);
        if (pane_.items().empty() && section != Section::log)
            in_pane_ = false;
    }
    if (view_.log.get() != log_seen_ && view_.log)
    {
        log_seen_ = view_.log.get();
        // The last 300 lines, newest at the bottom, as the web manager shows it.
        std::vector<ui::TextBlock> blocks;
        const std::string &text = *view_.log;
        std::vector<std::string_view> lines;
        for (std::size_t start = 0; start < text.size();)
        {
            std::size_t end = text.find('\n', start);
            if (end == std::string::npos)
                end = text.size();
            if (end > start)
                lines.emplace_back(text.data() + start, end - start);
            start = end + 1;
        }
        const std::size_t from = lines.size() > 300 ? lines.size() - 300 : 0;
        std::string_view day;
        for (std::size_t i = from; i < lines.size(); ++i)
        {
            // "2026-12-15 21:06:35 INFO overlaid …": the date as a heading where it changes, then "21:06:35  overlaid …"
            const std::string_view line = lines[i];
            const bool stamped = line.size() > 20 && line[4] == '-' && line[10] == ' ' && line[13] == ':' && line[19] == ' ';
            if (!stamped)
            {
                blocks.push_back(ui::TextBlock::paragraph(std::string(line)));
                continue;
            }
            if (line.substr(0, 10) != day)
            {
                day = line.substr(0, 10);
                blocks.push_back(ui::TextBlock::heading(std::string(day), 3));
            }
            std::string_view rest = line.substr(20);
            if (rest.substr(0, 5) == "INFO ")
                rest.remove_prefix(5);
            blocks.push_back(ui::TextBlock::paragraph(std::string(line.substr(11, 8)) + "  " + std::string(rest)));
        }
        const bool at_end = log_view_.content().empty() || log_view_.scroll() >= log_view_.scroll_limit() - 1.0f;
        log_view_.set_content(std::move(blocks));
        log_view_.layout(fonts_);
        if (at_end)
            log_view_.scroll_to(log_view_.scroll_limit(), true);
    }
    sections_.set_active(!in_pane_);
    pane_.set_active(in_pane_ && section != Section::log);
    log_view_.set_active(in_pane_ && section == Section::log);
}

std::string Screen::manager_address() const
{
    const themes::Snapshot *s = view_.snapshot.get();
    if (s == nullptr || s->address.empty() || (view_.access && view_.access->mode == "console"))
        return {};
    return s->address + ":" + std::to_string(themes::kPluginPort);
}

std::string Screen::preview_path(bool control_center) const
{
    const themes::Theme *t = find(view_.snapshot.get(), preview_id_);
    return t ? themes::scene_path(*t, control_center) : std::string();
}

std::string Screen::ago(std::int64_t at_ms) const
{
    return ago_text(std::max<std::int64_t>(themes::now_ms() - at_ms, 0) / 1000);
}

// ---- drawing ----

float Screen::button_width(ui::Button button, float size) const
{
    for (int i = 0; i < kIcons; ++i)
        if (kIconButtons[i] == button && artwork_.get(artwork_id(icon_path(i))).status == gfx::ArtworkStatus::ready)
            return size;
    return ui::button_width(button, size);
}

float Screen::draw_button(gfx::DrawList &list, ui::Button button, float x, float cy, float size) const
{
    for (int i = 0; i < kIcons; ++i)
        if (kIconButtons[i] == button)
            if (const gfx::Artwork art = artwork_.get(artwork_id(icon_path(i))); art.status == gfx::ArtworkStatus::ready)
            {
                list.image(art.texture, {x, cy - size / 2.0f, size, size}, gfx::kFullUv, colour(0xffffff));
                return size;
            }
    ui::draw_button(list, fonts_, ui::GlyphStyle::dark(), button, x, cy, size);
    return ui::button_width(button, size);
}

gfx::BackdropSpec Screen::backdrop() const
{
    const Look &l = look_of(view_.snapshot.get());
    gfx::BackdropSpec b;
    b.mode = gfx::BackdropMode::gradient;
    b.colors[0] = colour(l.top), b.colors[1] = colour(l.bottom), b.colors[2] = colour(l.light);
    b.params[0] = l.x, b.params[1] = l.y, b.params[2] = 1.0f;
    return b;
}

void Screen::draw(gfx::DrawList &list, float time) const
{
    const ui::Theme &t = theme();
    const gfx::Rect screen{0.0f, 0.0f, 1920.0f, 1080.0f};
    ui::Canvas canvas{list, fonts_, 0, time};

    // The console's own Settings background, over the drawn one (backdrop()) that stands in until it arrives.
    if (const gfx::Artwork bg = backdrop_ ? artwork_.get(backdrop_) : gfx::Artwork{};
        bg.status == gfx::ArtworkStatus::ready && backdrop_in_ > 0.0f)
        list.image(bg.texture, screen, gfx::kFullUv, colour(0xffffff, backdrop_in_));

    // The focused theme's picture, full screen, on Themes only: the one bright thing.
    if (picture_ > 0.01f)
    {
        float shown = 0.0f; // how much of a picture is on screen: the shade below is only for it
        const auto picture = [&](gfx::ArtworkId id, float alpha)
        {
            const gfx::Artwork art = id ? artwork_.get(id) : gfx::Artwork{};
            // The pictures are captures of the home screen: its bar and tiles fill the top 30%. Behind the app
            // only the theme's scene shows, the rest of the capture.
            constexpr gfx::Rect kScene{0.0f, 0.3f, 1.0f, 0.7f};
            if (art.status == gfx::ArtworkStatus::ready && alpha > 0.0f)
            {
                list.image(art.texture, screen, ui::cover_uv(kScene, art.aspect / kScene.h, screen),
                           colour(0xffffff, alpha * picture_));
                shown += alpha;
            }
        };
        picture(behind_before_, 1.0f - behind_fade_);
        picture(behind_, behind_fade_);
        // Under the tabs, and under the words and cards below, so they read on any picture: the look's Settings
        // background, as on Activity and Settings (Sony's dark for pictures is one violet for PS2 and PS3, so the
        // tabs didn't match, 1.5); the drawn one's colours (backdrop()) until that picture arrives.
        const gfx::Artwork bg = backdrop_ ? artwork_.get(backdrop_) : gfx::Artwork{};
        const float k = bg.status == gfx::ArtworkStatus::ready ? backdrop_in_ : 0.0f;
        const Look &l = look_of(view_.snapshot.get());
        const float amount = picture_ * std::min(shown, 1.0f), top = 0.88f * amount, below = 0.9f * amount;
        const auto wash = [&](const gfx::Rect &r, std::uint32_t drawn, float from, float to)
        {
            if (k < 1.0f)
                list.gradient_rect(r, 0.0f, colour(drawn, from * (1.0f - k)), colour(drawn, to * (1.0f - k)));
            if (k > 0.0f)
                list.image_gradient(bg.texture, r, {0.0f, r.y / 1080.0f, 1.0f, r.h / 1080.0f},
                                    colour(0xffffff, from * k), colour(0xffffff, to * k));
        };
        wash({0.0f, 0.0f, 1920.0f, 280.0f}, l.top, top, 0.0f);
        wash({0.0f, 300.0f, 1920.0f, 300.0f}, l.bottom, 0.0f, below);
        wash({0.0f, 600.0f, 1920.0f, 480.0f}, l.bottom, below, below);
    }

    using Reach = themes::Link::Reach;
    const themes::Snapshot *s = view_.snapshot.get();
    if (view_.reach != Reach::ready)
    {
        using Start = themes::Link::Start;
        const bool starting = view_.start == Start::starting, failed = view_.start == Start::failed,
                   stopped = view_.start == Start::stopped;
        const std::string running = s ? s->version : std::string("an older one");
        std::string title, body;
        if (starting)
            title = "Starting PS5 Themes", body = "This takes a few seconds.";
        else if (failed)
            title = "Can't Start PS5 Themes", body = view_.start_problem;
        else if (stopped)
            title = "PS5 Themes Stopped",
            body = "It may be updating or waking from rest mode: this screen finds it again by itself. If it was "
                   "stopped on purpose, it stays stopped until you start it.";
        else if (view_.reach == Reach::too_old)
            title = "PS5 Themes Needs an Update",
            body = "This app needs PS5 Themes 2.01 or newer. This console runs " + running +
                   ". The app can start its own copy, until the console restarts.";
        else
            title = "Looking for PS5 Themes", body = "It runs on this console. No network is needed.";
        ui::text(list, fonts_.semibold, title, 960.0f, 500.0f, 44.0f, t.text, gfx::Align::center);
        ui::paragraph(list, fonts_.regular, body, 960.0f, 556.0f, 24.0f, 760.0f, 34.0f, t.text_muted, 3,
                      gfx::Align::center);
        if (starting)
        {
            // An indeterminate bar: a short segment sweeping a thin track, as the console's own waits show.
            const float sweep = std::fmod(time * 0.6f, 1.0f), x = 760.0f + (400.0f - 120.0f) * sweep;
            list.rounded_rect({760.0f, 620.0f, 400.0f, 4.0f}, 2.0f, colour(0xffffff, 0.16f));
            list.rounded_rect({x, 620.0f, 120.0f, 4.0f}, 2.0f, t.text);
        }
        if (offers_start())
        {
            const std::string label = view_.reach == Reach::too_old
                                          ? "Start " + std::to_string(link_.bundled_version / 100) + "." +
                                                (link_.bundled_version % 100 < 10 ? "0" : "") +
                                                std::to_string(link_.bundled_version % 100)
                                          : stopped ? std::string("Start") : std::string("Try Again");
            // The console's button, focused: a white capsule with a dark label (button.fill/label.focused).
            const float w = std::max(240.0f, fonts_.semibold.measure(label, 26.0f) + 96.0f);
            list.rounded_rect({960.0f - w / 2.0f, 688.0f, w, 64.0f}, 32.0f, t.primary);
            ui::text(list, fonts_.semibold, label, 960.0f, 729.0f, 26.0f, t.on_primary, gfx::Align::center);
        }
        return;
    }

    draw_tabs(list);
    const auto page = [&](Tab which)
    {
        list.push_opacity(page_alpha(which));
        if (which == Tab::themes)
            draw_themes(list, canvas);
        else if (which == Tab::activity)
            draw_activity(list, canvas);
        else
            draw_settings(list, canvas);
        list.pop_opacity();
    };
    if (page_from_ != tab_ && page_alpha(page_from_) > 0.0f)
        page(page_from_);
    if (page_alpha(tab_) > 0.0f)
        page(tab_);

    // The status line: a refusal for a while, else what the plugin is doing.
    if (notice_left_ > 0.0f)
    {
        list.circle(kLeft + 6.0f, kBottom - 7.0f, 5.0f, notice_trouble_ ? t.danger : t.text);
        ui::paragraph(list, fonts_.regular, notice_, kLeft + 24.0f, kBottom, 22.0f, 1180.0f, 30.0f, t.text, 1);
    }
    else if (view_.applying && s != nullptr)
    {
        const themes::Theme *th = find(s, s->applying);
        const std::string name = s->applying.empty() ? std::string() : th ? th->name : s->applying;
        std::string line = name.empty() ? "Starting\xe2\x80\xa6" : "Applying " + name;
        if (s->percent >= 0)
            line += "  \xc2\xb7  " + std::to_string(s->percent) + "%" + (s->step.empty() ? "" : "  \xc2\xb7  " + s->step);
        ui::paragraph(list, fonts_.regular, line, kLeft, kBottom - 14.0f, 22.0f, 1180.0f, 30.0f, t.text, 1);
        const float done = s->percent >= 0 ? static_cast<float>(s->percent) / 100.0f : 0.0f;
        list.rounded_rect({kLeft, kBottom + 2.0f, 480.0f, 4.0f}, 2.0f, colour(0xffffff, 0.16f));
        list.rounded_rect({kLeft, kBottom + 2.0f, 480.0f * done, 4.0f}, 2.0f, t.text);
    }
    draw_hints(list);
    if (preview_in_ > 0.0f)
        draw_preview(list);
}

// The theme as the web manager drew it, the whole screen: labels for a moment after each press, then the picture
// alone. Where there is no picture yet, what draws one.
void Screen::draw_preview(gfx::DrawList &list) const
{
    const ui::Theme &t = theme();
    const gfx::Rect screen{0.0f, 0.0f, 1920.0f, 1080.0f};
    list.push_opacity(preview_in_);
    list.rounded_rect(screen, 0.0f, colour(0x000000));
    const std::string path = preview_path(preview_cc_);
    const gfx::Artwork art = path.empty() ? gfx::Artwork{} : artwork_.get(artwork_id(path));
    const bool live = live_ready();
    const bool shown = live || art.status == gfx::ArtworkStatus::ready;
    const themes::Snapshot *s = view_.snapshot.get();
    const bool working = !live && s && themes::version_number(s->version) >= themes::kLiveVersion &&
                         (!live_scene_ || live_scene_->id != preview_id_ || live_scene_->error.empty());
    if (live)
        draw_live(list);
    else if (shown)
        list.image(art.texture, screen, ui::cover_uv(gfx::kFullUv, art.aspect, screen), colour(0xffffff));
    else if (working)
        ui::text(list, fonts_.semibold, "Drawing the Preview", 960.0f, 540.0f, 32.0f, t.text_muted, gfx::Align::center);
    else if (path.empty() || art.status == gfx::ArtworkStatus::unavailable)
    {
        std::string title, body;
        const bool old = preview_cc_ && s && themes::version_number(s->version) < themes::kControlCenterVersion;
        const bool qr = !old && path.empty() && library_qr_; // (the library draws it only from 2.02)
        if (old)
            title = "Needs PS5 Themes 2.02",
            body = "PS5 Themes 2.02 keeps a picture of each theme's Control Center. This console runs " + s->version +
                   ".";
        else if (path.empty())
        {
            title = preview_cc_ ? "No Control Center Picture Yet" : "No Home Screen Picture Yet";
            body = library_qr_ ? "The web manager draws one for every theme when it opens. Scan to open it."
                               : "The web manager draws one for every theme when it opens on a phone or "
                                 "computer.";
        }
        else
            title = "Can't Read This Picture", body = "Close the preview and open it again.";
        const float top = qr ? 360.0f : 500.0f;
        ui::text(list, fonts_.semibold, title, 960.0f, top, 44.0f, t.text, gfx::Align::center);
        ui::paragraph(list, fonts_.regular, body, 960.0f, top + 56.0f, 24.0f, 760.0f, 34.0f, t.text_muted, 2,
                      gfx::Align::center);
        if (qr)
            draw_code(list, *library_qr_, {872.0f, top + 128.0f, 176.0f, 176.0f});
    }

    // The labels: which of the two this is, and how to leave. They fade over their last half second. Their band is
    // nearly solid: the Control Center's own row of icons is at the same height in its picture.
    const float chrome = shown ? std::clamp(chrome_left_ / 0.5f, 0.0f, 1.0f) : 1.0f;
    if (chrome > 0.0f)
    {
        list.push_opacity(chrome);
        // The looks the theme's artwork is for, when the console's shows none of it. Only when the plugin says the
        // console's look (2.04 on): before, the scene's look is the theme's own.
        const bool known = live && s && !s->look.empty() && live_scene_->id == preview_id_;
        const std::string looks = known ? themes::home::appearance_names(live_scene_->scene) : std::string();
        const float band = looks.empty() ? 840.0f : 760.0f; // (higher for the note)
        const std::uint32_t dark = look_of(view_.snapshot.get()).dark;
        list.gradient_rect({0.0f, band, 1920.0f, 960.0f - band}, 0.0f, colour(dark, 0.0f), colour(dark, 0.92f));
        list.rounded_rect({0.0f, 960.0f, 1920.0f, 120.0f}, 0.0f, colour(dark, 0.92f));
        const char *const names[] = {"Home Screen", "Control Center"};
        float x = kLeft;
        x += draw_button(list, ui::Button::l1, x, kBottom - 11.0f, 44.0f) + 28.0f;
        const float gap = kTabGap * 30.0f / kTabSize; // the tabs' spacing, at this smaller row's 30 px
        for (int i = 0; i < 2; ++i)
        {
            const bool on = (i == 1) == preview_cc_;
            const float w = fonts_.semibold.measure(names[i], 30.0f);
            ui::text(list, fonts_.semibold, names[i], x, kBottom, 30.0f, on ? t.text : colour(0xffffff, 0.32f));
            if (on)
                list.rounded_rect({x + w / 2.0f - 16.0f, kBottom + 15.0f, 32.0f, 4.0f}, 2.0f, t.text);
            x += w + gap;
        }
        draw_button(list, ui::Button::r1, x - gap + 28.0f, kBottom - 11.0f, 44.0f);
        const char *close = "Close";
        float right = kRight - fonts_.regular.measure(close, 22.0f);
        ui::text(list, fonts_.regular, close, right, kBottom, 22.0f, t.text);
        right -= 12.0f + button_width(ui::Button::circle, 40.0f);
        draw_button(list, ui::Button::circle, right, kBottom - 8.0f, 40.0f);
        // The note: over the labels at the page's edge, as the console captions a picture, with its info icon as
        // About has it in Settings: which look the theme is made for, then where to switch, by Settings' own names.
        if (!looks.empty())
        {
            float at = kLeft;
            if (const gfx::Artwork art = artwork_.get(artwork_id(section_icon_path(kInfoIcon)));
                art.status == gfx::ArtworkStatus::ready)
            {
                list.image(art.texture, {kLeft - 6.0f, kBottom - 118.0f, 48.0f, 48.0f}, gfx::kFullUv, t.text);
                at += 50.0f;
            }
            const bool one = live_scene_->scene.looks.size() == 1;
            ui::text(list, fonts_.semibold, "Made for the " + looks + (one ? " look" : " looks"), at, kBottom - 84.0f,
                     24.0f, t.text);
            ui::text(list, fonts_.regular,
                     std::string(one ? "Switch to it" : "Switch to one") +
                         " in Settings > System > Appearance > Appearance and Sound",
                     at, kBottom - 52.0f, 20.0f, t.text_muted);
        }
        list.pop_opacity();
    }
    list.pop_opacity();
}

void Screen::draw_tabs(gfx::DrawList &list) const
{
    const ui::Theme &t = theme();
    float x = kLeft;
    x += draw_button(list, ui::Button::l1, x, kTabsY, 44.0f) + 28.0f;
    float starts[3], widths[3];
    for (int i = 0; i < 3; ++i)
    {
        const bool on = static_cast<int>(tab_) == i;
        widths[i] = fonts_.semibold.measure(kTabNames[i], kTabSize);
        starts[i] = x;
        ui::text(list, fonts_.semibold, kTabNames[i], x, kTabsY + 12.5f, kTabSize, on ? t.text : colour(0xffffff, 0.32f));
        x += widths[i] + kTabGap;
    }
    draw_button(list, ui::Button::r1, x - kTabGap + 28.0f, kTabsY, 44.0f);
    // The mark glides under the page that is open, centred on its name.
    const int a = std::clamp(static_cast<int>(std::floor(tab_bar_)), 0, 2), b = std::min(a + 1, 2);
    const float f = tab_bar_ - static_cast<float>(a);
    const float ca = starts[a] + widths[a] / 2.0f, cb = starts[b] + widths[b] / 2.0f;
    list.rounded_rect({ca + (cb - ca) * f - 16.0f, kTabsY + 30.0f, 32.0f, 4.0f}, 2.0f, t.text); // clear of g and y
}

void Screen::draw_themes(gfx::DrawList &list, ui::Canvas &canvas) const
{
    const ui::Theme &t = theme();
    const themes::Snapshot *s = view_.snapshot.get();
    const int at = row_.focus();
    if (at >= 0 && at < static_cast<int>(row_.items().size()))
    {
        const ui::CardItem &card = row_.items()[static_cast<std::size_t>(at)];
        ui::paragraph(list, fonts_.semibold, card.title, kLeft, 532.0f, 64.0f, 1040.0f, 72.0f, t.text, 1);
        // Under the name, the card's state ("Applied", "Made for ..."): the cards carry no words, as the console's.
        std::string state = card.subtitle;
        if (const themes::Theme *th = ids_[at] == kNone ? nullptr : find(s, ids_[at]); th && !th->compatible)
            state = std::string(card.tag == kApplied ? "Applied. " : "") + "Made for firmware " + th->firmware +
                    ". This console runs " + s->firmware + ".";
        if (!state.empty())
            ui::text(list, fonts_.regular, state, kLeft, 580.0f, 24.0f, t.text_muted);
    }
    draw_qr(list, kRight, 404.0f);
    row_.draw(canvas);
}

// The code to edit the focused theme in the web manager, beside it, with what it opens in words.
void Screen::draw_qr(gfx::DrawList &list, float right, float top) const
{
    const ui::Theme &t = theme();
    const bool none = !ids_.empty() && ids_[std::clamp(row_.focus(), 0, static_cast<int>(ids_.size()) - 1)] == kNone;
    const float text_right = right - 196.0f;
    if (!qr_)
    {
        const bool closed = view_.access && view_.access->mode == "console";
        const char *head = closed ? "The web manager opens on this console only" : "Edit on a phone or computer";
        const char *body = closed ? "Settings, Devices chooses who else can open it"
                                  : "Connect the console to your network to open the web manager";
        ui::text(list, fonts_.semibold, head, right, top + 112.0f, 24.0f, t.text, gfx::Align::right);
        ui::text(list, fonts_.regular, body, right, top + 146.0f, 20.0f, t.text_muted, gfx::Align::right);
        return;
    }
    const float tile = 176.0f;
    draw_code(list, *qr_, {right - tile, top, tile, tile});
    ui::text(list, fonts_.semibold, none ? "Make a theme on your phone" : "Edit it on your phone", text_right,
             top + 76.0f, 24.0f, t.text, gfx::Align::right);
    ui::text(list, fonts_.regular, "Scan, or open " + manager_address(), text_right, top + 110.0f, 20.0f,
             t.text_muted, gfx::Align::right);
    if (view_.access && view_.access->mode == "paired")
        ui::text(list, fonts_.regular, "A new phone asks for a code this console shows", text_right, top + 140.0f,
                 20.0f, t.text_muted, gfx::Align::right);
}

void Screen::draw_activity(gfx::DrawList &list, ui::Canvas &canvas) const
{
    const ui::Theme &t = theme();
    ui::text(list, fonts_.regular, "Since the app opened, newest first", kLeft, kPageTop + 16.0f, 20.0f,
             t.text_muted);
    activity_.draw(canvas);
    const int at = activity_.focus();
    const auto &entries = *view_.activity;
    if (at < 0 || at >= static_cast<int>(activity_.items().size()))
        return;
    const int index = activity_.items()[static_cast<std::size_t>(at)].tag;
    if (index < 0 || index >= static_cast<int>(entries.size()))
        return;
    const Entry &e = entries[static_cast<std::size_t>(index)];
    const float x = 1080.0f, width = kRight - x;
    float y = kPageTop + 84.0f;
    y = ui::paragraph(list, fonts_.semibold, e.title, x, y, 30.0f, width, 40.0f, t.text, 4);
    std::string when = e.pending ? "Under way" : ago(e.at_ms);
    if (e.took_ms >= 0)
        when += "  \xc2\xb7  took " + seconds_text(e.took_ms);
    if (e.failed)
        list.circle(x + 6.0f, y + 2.0f, 5.0f, t.danger);
    ui::text(list, fonts_.regular, when, x + (e.failed ? 22.0f : 0.0f), y + 10.0f, 20.0f, t.text_muted);
    if (!e.detail.empty())
        ui::paragraph(list, fonts_.regular, e.detail, x, y + 64.0f, 24.0f, width, 36.0f, t.text, 14);
}

void Screen::draw_facts(gfx::DrawList &list, float x, float y, float width,
                        const std::vector<std::array<std::string, 3>> &rows) const
{
    const ui::Theme &t = theme();
    for (const auto &[name, what, value] : rows)
    {
        ui::text(list, fonts_.regular, name, x, y, 26.0f, t.text);
        ui::text(list, fonts_.regular, value, x + width, y, 24.0f, t.text_muted, gfx::Align::right);
        if (!what.empty())
            ui::text(list, fonts_.regular, what, x, y + 30.0f, 22.0f, t.text_muted);
        y += what.empty() ? 52.0f : 80.0f;
        list.rounded_rect({x, y - 24.0f, width, 1.0f}, 0.0f, t.outline);
    }
}

void Screen::draw_settings(gfx::DrawList &list, ui::Canvas &canvas) const
{
    const ui::Theme &t = theme();
    sections_.draw(canvas);
    const auto section = static_cast<Section>(std::max(sections_.focus(), 0));
    const themes::Snapshot *s = view_.snapshot.get();
    const float x = kPaneLeft + 24.0f, width = kPaneRight - 24.0f - x;
    ui::text(list, fonts_.regular, kSections[static_cast<int>(section)], x, kPageTop + 16.0f, 22.0f, t.text_muted);
    const bool loading = (section == Section::notifications && !view_.settings) ||
                         (section == Section::devices && !view_.access) ||
                         (section == Section::storage && !view_.storage) || (section == Section::log && !view_.log) ||
                         (section == Section::software && !view_.software);
    const Page page = section == Section::notifications ? Page::settings
                      : section == Section::devices     ? Page::access
                      : section == Section::storage     ? Page::storage
                      : section == Section::log         ? Page::log
                      : section == Section::software    ? Page::software
                                                        : Page::none;
    // The pane's rows, then its group labels where the kit would have set them in capitals (see sync_pane).
    const auto draw_pane = [&]
    {
        pane_.draw(canvas);
        const gfx::Rect box = pane_.bounds();
        for (int i = 0; i < static_cast<int>(pane_.items().size()); ++i)
            if (const ui::ListItem &item = pane_.items()[static_cast<std::size_t>(i)]; item.header)
                if (const gfx::Rect r = pane_.row_rect(i); r.y >= box.y && r.y + r.h <= box.y + box.h)
                    ui::text(list, fonts_.regular, item.value, r.x + pane_.style.padding, r.y + r.h - 14.0f,
                             pane_.style.header_size, t.text_muted);
    };
    if (loading)
    {
        ui::text(list, fonts_.regular,
                 view_.trouble == page ? "PS5 Themes didn't answer. It will be asked again." : "Asking PS5 Themes\xe2\x80\xa6",
                 x, kPageTop + 92.0f, 24.0f, t.text_muted);
        return;
    }
    switch (section)
    {
    case Section::notifications:
        draw_pane();
        ui::text(list, fonts_.regular, "You're always told when a theme can't be applied or is taken down.", x,
                 kPageTop + 40.0f + 3 * 98.0f + 48.0f, 22.0f, t.text_muted);
        break;
    case Section::sound:
    case Section::devices:
    case Section::software:
        draw_pane();
        break;
    case Section::storage:
    {
        const themes::Storage &st = *view_.storage;
        // How the room is used: PS5 Themes' parts in steps of white, the room left as the track.
        const long long used = st.themes + st.copies + st.ready + st.logs + st.other;
        const long long total = used + std::max(st.room, 0ll);
        float bx = x;
        const float by = kStorageTop, bw = width;
        list.rounded_rect({bx, by, bw, 10.0f}, 5.0f, colour(0xffffff, 0.16f));
        const long long parts[] = {st.themes, st.copies, st.ready, st.logs, st.other};
        const float shades[] = {0.92f, 0.62f, 0.42f, 0.28f, 0.2f};
        for (int i = 0; i < 5 && total > 0; ++i)
        {
            const float w = bw * static_cast<float>(static_cast<double>(parts[i]) / static_cast<double>(total));
            if (w >= 1.0f)
                list.rounded_rect({bx, by, w, 10.0f}, 0.0f, colour(0xffffff, shades[i]));
            bx += w;
        }
        ui::text(list, fonts_.regular,
                 themes::size_text(used) + " used by PS5 Themes, " +
                     (st.room < 0 ? std::string("room left unknown") : themes::size_text(st.room) + " left"),
                 x, by + 44.0f, 20.0f, t.text_muted);
        std::vector<std::array<std::string, 3>> rows = {
            {"Your Themes", "Their pictures, sounds and music, and what Discard goes back to", themes::size_text(st.themes)},
            {"Copies of the Console's Folders (" + st.firmware + ")",
             "What a theme is put together from, never the console's own files", themes::size_text(st.copies)},
            {"Ready to Show", "The applied theme, and the one before it, so switching back is quick",
             themes::size_text(st.ready)},
            {"Log and Diagnostics", "", themes::size_text(st.logs)},
            {"Room Left for Themes", "PS5 Themes always keeps 1 GB of the console's storage free",
             st.room < 0 ? "Unknown" : themes::size_text(st.room)},
        };
        draw_facts(list, x, by + 112.0f, width, rows);
        if (!pane_.items().empty())
            draw_pane();
        break;
    }
    case Section::log:
        log_view_.draw(canvas);
        break;
    case Section::about:
    {
        const themes::Theme *applied = s ? find(s, s->applied) : nullptr;
        const char *mode = "Asking\xe2\x80\xa6";
        if (view_.access)
            for (const Mode &m : kModes)
                if (view_.access->mode == m.id)
                    mode = m.name;
        std::vector<std::array<std::string, 3>> rows = {
            {"Themes App", "", kAppVersion},
            {"PS5 Themes", "", s ? s->version : ""},
            {"Console Firmware", "", s ? s->firmware : ""},
            {"Connection to PS5 Themes", "127.0.0.1: no network is needed", "On this console"},
            {"Web Manager", "", s && !s->address.empty() ? "http://" + s->address + ":8095" : "On this console only"},
            {"Who Can Open the Web Manager", "", mode},
            {"Applied Theme", "", s && !s->applied.empty() ? (applied ? applied->name : s->applied) : "No Theme"},
            {"Licence", "Built on ps5-homebrew-ui", "GPL-3.0-or-later"},
        };
        draw_facts(list, x, kPageTop + 92.0f, width, rows);
        break;
    }
    }
}

bool Screen::offers_start() const
{
    using Start = themes::Link::Start;
    if (!link_.start_plugin || view_.start == Start::starting)
        return false;
    if (view_.reach == themes::Link::Reach::too_old)
        return view_.snapshot && link_.bundled_version > themes::version_number(view_.snapshot->version);
    return view_.start == Start::failed || view_.start == Start::stopped;
}

void Screen::draw_hints(gfx::DrawList &list) const
{
    struct Hint
    {
        ui::Button button;
        std::string label;
    };
    std::vector<Hint> hints;
    if (tab_ == Tab::themes)
    {
        const int at = row_.focus();
        if (at > 0 && at < static_cast<int>(row_.items().size()))
            hints.push_back({ui::Button::triangle, "Preview"});
        if (at >= 0 && at < static_cast<int>(row_.items().size()) && !row_.items()[static_cast<std::size_t>(at)].disabled &&
            !view_.applying)
            hints.push_back({ui::Button::cross, "Apply"});
    }
    else if (tab_ == Tab::settings && in_pane_ && pane_.focus() >= 0 && pane_.focus() < static_cast<int>(pane_.items().size()) &&
             static_cast<Section>(std::max(sections_.focus(), 0)) != Section::log)
    {
        const int tag = pane_.items()[static_cast<std::size_t>(pane_.focus())].tag;
        if (tag >= kTagNotice && tag < kTagNotice + 3 && view_.settings)
            hints.push_back({ui::Button::cross, view_.settings->on(kNotices[tag - kTagNotice].id) > 0 ? "Turn Off" : "Turn On"});
        else if (tag >= kTagMode && tag < kTagMode + 3 && view_.access && view_.access->mode != kModes[tag - kTagMode].id)
            hints.push_back({ui::Button::cross, armed_ == tag ? "Allow" : "Choose"});
        else if (tag >= kTagDevice && tag < kTagClean)
            hints.push_back({ui::Button::cross, armed_ == tag ? "Forget" : "Forget\xe2\x80\xa6"});
        else if (tag == kTagClean)
            hints.push_back({ui::Button::cross, armed_ == tag ? "Remove" : "Remove\xe2\x80\xa6"});
        else if (tag == kTagCheck && !(view_.software && view_.software->busy))
            hints.push_back({ui::Button::cross, "Check Now"});
        else if (tag == kTagInstall)
            hints.push_back({ui::Button::cross, armed_ == tag ? "Install" : "Install\xe2\x80\xa6"});
        else if (tag == kTagAuto && view_.software)
            hints.push_back({ui::Button::cross, view_.software->automatic ? "Turn Off" : "Turn On"});
        else if (tag == kTagMusic)
            hints.push_back({ui::Button::cross, music_ ? "Turn Off" : "Turn On"});
    }
    else if (tab_ == Tab::settings && !in_pane_)
    {
        const auto section = static_cast<Section>(std::max(sections_.focus(), 0));
        if ((section == Section::log && view_.log) || (section != Section::about && !pane_.items().empty()))
            hints.push_back({ui::Button::cross, "Open"});
    }
    if (tab_ != Tab::themes)
        hints.push_back({ui::Button::circle, "Back"});

    float x = kRight;
    for (auto hint = hints.rbegin(); hint != hints.rend(); ++hint)
    {
        x -= fonts_.regular.measure(hint->label, 22.0f);
        ui::text(list, fonts_.regular, hint->label, x, kBottom, 22.0f, theme().text);
        x -= 12.0f + button_width(hint->button, 40.0f);
        draw_button(list, hint->button, x, kBottom - 8.0f, 40.0f);
        x -= 36.0f;
    }
}

} // namespace screen
