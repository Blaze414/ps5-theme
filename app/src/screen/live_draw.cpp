// PS5 Themes app - the preview's home screen and Control Center, drawn as the web manager draws them.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A port of ps5-theme web/js/lib/homescreen.js (homeScreenDraw, ccScreenDraw), at the console's own 1920 x 1080 and
// with its numbers, measured from 13.42's captures. tools/check_scene.py checks that the numbers here are still
// the web's. Where the kit can't draw what a canvas does, the web's own plainer way is used: the focus ring in one
// colour (the canvas's fallback), the card's screenshot without its 4 px corners.

#include "screen/screen.hpp"

#include <algorithm>
#include <cmath>
#include <ctime>

namespace screen
{
namespace
{

// web: HS
constexpr float kTabsX = 92.0f, kTabsY = 72.5f, kTabsSize = 35.0f, kTabsGap = 84.0f, kTabsDim = 0.82f;
constexpr float kTopY = 63.0f, kSearchX = 1417.5f, kSettingsX = 1522.5f, kAvatarX = 1625.75f, kTopIcon = 48.0f,
                kFace = 48.0f;
constexpr float kClockRight = 1834.0f, kClockY = 72.7f, kClockSize = 33.8f;
constexpr float kRowY = 126.0f, kRowX = 172.0f, kBig = 168.0f, kBigR = 30.0f, kSmall = 106.0f, kSmallR = 20.0f,
                kPitch = 114.0f, kRowGap = 16.0f;
constexpr float kLabelY = 272.3f, kLabelSize = 29.5f;
constexpr float kHubX = 172.0f, kHubY = 767.8f, kHubSize = 53.6f, kButtonY = 846.0f, kButtonW = 372.0f,
                kButtonH = 72.0f, kButtonSize = 28.3f, kButtonBase = 891.0f, kButtonFill = 0.17f;
constexpr float kShadeTopH = 240.0f, kShadeTopA = 0.42f, kShadeLeftFrom = 600.0f, kShadeLeftFull = 780.0f,
                kShadeBottomFrom = 760.0f, kShadeBottomA = 0.45f;
constexpr float kShadeStops[][2] = {{0, .62f}, {.57f, .6f}, {.67f, .45f}, {.75f, .33f}, {.83f, .2f}, {.9f, 0}};
constexpr std::uint32_t kShade = 0x06070e; // 6,7,14
// web: CC
constexpr float kCcDim = 0.47f, kCcScale = 0.75f;
constexpr float kBackdrop[][2] = {{0, .95f},    {110, .95f},  {130, .91f},  {150, .87f},  {170, .81f},
                                  {190, .75f},  {210, .7f},   {230, .64f},  {250, .59f},  {270, .53f},
                                  {290, .45f},  {310, .4f},   {330, .36f},  {350, .34f},  {1080, .34f}};
constexpr float kCardX = 84.0f, kCardY = 370.0f, kCardW = 432.0f, kCardH = 520.0f, kCardR = 13.0f, kCardBaseA = 0.92f;
constexpr std::uint32_t kCardLeft = 0x818f99, kCardRight = 0x393e4e; // 129,143,153 and 57,62,78
constexpr float kRingGap = 3.0f, kRingW = 3.0f, kRingA = 0.35f;
constexpr std::uint32_t kRing = 0xd7defa; // 215,222,250
constexpr float kIconBoxX = 100.0f, kIconBoxY = 386.0f, kIconBox = 48.0f, kIconBoxR = 8.0f, kGlyph = 44.0f;
constexpr std::uint32_t kInk = 0x1c1d20, kDot = 0x009aff, kNoFace = 0x5b606b;
constexpr float kShotX = 108.0f, kShotY = 450.0f, kShotW = 384.0f, kShotH = 216.0f;
constexpr float kTextX = 108.0f, kTimeGap = 16.0f;
constexpr float kLines[3][4] = {{776, 22.5f, .78f, .75f}, {818, 26.5f, 1, 1.1f}, {864, 22.5f, .78f, 0}};
constexpr float kIconRowY = 1011.0f, kIconPitch = 112.0f, kIconSize = 44.0f, kIconAlpha = 0.55f, kDotDx = 21.0f,
                kDotDy = -21.5f, kDotR = 5.0f;
constexpr std::uint32_t kBackdropArgb = 0xff020408, kCardArgb = 0xa3020408; // 13.42's palette
// The console's own sizes of the look's pieces (a theme's must be the same size): drawn at three quarters.
constexpr float kTopPieceW = 980.0f, kBottomPieceW = 2560.0f;
// The row of icons, left to right (web: CC_ROW): an empty name is the profile picture; * a notification not seen.
constexpr const char *kCcRow[] = {"iconid_home",  "iconid_switcher", "*iconid_notification", "iconid_game_base",
                                  "iconid_music", "iconid_download", "iconid_sound_speaking", "iconid_mic",
                                  "iconid_game_controller_1", "", "iconid_power"};

gfx::Color rgb(std::uint32_t hex, float a = 1.0f)
{
    return gfx::Color::rgb(hex, a);
}
gfx::Color argb(std::uint32_t v, float k = 1.0f)
{
    return gfx::Color::rgb(v & 0xffffff, static_cast<float>(v >> 24) / 255.0f * k);
}
// The part of a picture of aspect `aspect` that covers `box`, centred (web: hsCover).
gfx::Rect cover(float aspect, const gfx::Rect &box)
{
    const float b = box.w / box.h;
    if (aspect <= 0.0f || box.h <= 0.0f)
        return {0, 0, 1, 1};
    return aspect > b ? gfx::Rect{(1.0f - b / aspect) / 2.0f, 0.0f, b / aspect, 1.0f}
                      : gfx::Rect{0.0f, (1.0f - aspect / b) / 2.0f, 1.0f, aspect / b};
}
// Where tile i starts with tile `focus` selected (web: hsTileX).
float tile_x(int i, int focus)
{
    if (i == focus)
        return kRowX;
    return i > focus ? kRowX + kBig + kRowGap + kPitch * static_cast<float>(i - focus - 1)
                     : kRowX - kRowGap - kSmall - kPitch * static_cast<float>(focus - 1 - i);
}
// A vertical run of [y, opacity] stops in one colour, as two-colour bands.
void bands(gfx::DrawList &list, const float (*stops)[2], int n, std::uint32_t hex, float k)
{
    for (int i = 0; i + 1 < n; ++i)
        if (stops[i + 1][0] > stops[i][0])
            list.gradient_rect({0.0f, stops[i][0], 1920.0f, stops[i + 1][0] - stops[i][0]}, 0.0f,
                               argb(hex, stops[i][1] * k), argb(hex, stops[i + 1][1] * k));
}
// "11:58" and "16/12" from seconds since 1970 in the console's time zone (the C library here has no local time).
void local_time(long long t, std::string &clock, std::string &day)
{
    long long days = t / 86400, secs = t % 86400;
    if (secs < 0)
        secs += 86400, --days;
    clock = std::to_string(secs / 3600) + ":" + (secs % 3600 / 60 < 10 ? "0" : "") + std::to_string(secs % 3600 / 60);
    // days to a civil date (Howard Hinnant's)
    days += 719468;
    const long long era = (days >= 0 ? days : days - 146096) / 146097, doe = days - era * 146097;
    const long long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const long long mp = (5 * doy + 2) / 153, d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9;
    day = std::to_string(d) + "/" + std::to_string(m);
}

} // namespace

// The scene, once worked out, and its font made a texture; the font the app's own for what it lacks.
void Screen::sync_live()
{
    if (!preview_)
        return;
    shade_texture();
    const auto got = live_.get();
    if (!got || got == live_scene_ || got->id != preview_id_)
        return;
    live_scene_ = got;
    if (hooks_.log && !got->timings.empty())
        hooks_.log(got->timings);
    auto font = std::make_unique<gfx::Font>();
    if (got->font.empty() || !hooks_.font_texture || !font->load(got->font))
        return;
    if (live_font_texture_ != 0 && hooks_.release)
        hooks_.release(live_font_texture_);
    font->add_fallback(fonts_.regular.font, fonts_.regular.texture);
    live_font_texture_ = hooks_.font_texture(*font);
    live_font_ = std::move(font);
}

gfx::Artwork Screen::live_picture(const std::string &address) const
{
    return address.empty() ? gfx::Artwork{} : artwork_.get(artwork_id(address));
}

ui::FontRef Screen::live_font() const
{
    return live_font_texture_ != 0 ? ui::FontRef{live_font_.get(), live_font_texture_} : fonts_.regular;
}

std::string Screen::cc_icon(const char *name) const
{
    const std::string &own = live_scene_->scene.cc_icons;
    const bool served = view_.snapshot && themes::version_number(view_.snapshot->version) >= 213;
    return (own.empty() || !served ? std::string("/api/ui-icon?id=") : own) + name;
}

// Every picture the scene shows, the ones that make it first.
void Screen::live_wanted(std::vector<gfx::ArtworkRequest> &wanted) const
{
    if (!live_scene_ || !live_scene_->error.empty())
        return;
    const themes::home::Scene &s = live_scene_->scene;
    std::vector<std::string> all{s.background, s.artwork, s.cc_top, s.cc_bottom, "/api/avatar",
                                 "/api/ui-icon?id=iconid_search", "/api/ui-icon?id=iconid_settings",
                                 "/api/ui-icon?id=iconid_capture_still"};
    for (const auto &tile : s.tiles)
        all.push_back(tile.icon);
    for (const char *icon : kCcRow)
        if (*icon)
            all.push_back(cc_icon(icon[0] == '*' ? icon + 1 : icon));
    for (const std::string &a : all)
        if (!a.empty() && std::none_of(wanted.begin(), wanted.end(), [&](const gfx::ArtworkRequest &r) { return r.path == a; }))
            wanted.push_back({artwork_id(a), a});
}

// The scene drawn once its background has arrived (or turned out not to exist), so it never appears half made.
bool Screen::live_ready() const
{
    if (!live_scene_ || !live_scene_->error.empty() || live_scene_->id != preview_id_)
        return false;
    const std::string &bg = live_scene_->scene.background;
    const auto status = live_picture(bg).status;
    return bg.empty() || status == gfx::ArtworkStatus::ready || status == gfx::ArtworkStatus::unavailable;
}

// The left shade (web: hsLeftShade): across, its stops; down, clear above 600 and whole below 780.
std::uint32_t Screen::shade_texture()
{
    if (shade_texture_ != 0 || !hooks_.upload)
        return shade_texture_;
    gfx::ArtworkCache::Pixels p{480, 270, std::vector<std::uint8_t>(480u * 270u * 4u)};
    for (int x = 0; x < 480; ++x)
    {
        const float at = (static_cast<float>(x) + 0.5f) / 480.0f;
        float a = 0.0f;
        for (std::size_t i = 0; i + 1 < std::size(kShadeStops); ++i)
            if (at >= kShadeStops[i][0] && at <= kShadeStops[i + 1][0])
                a = kShadeStops[i][1] + (kShadeStops[i + 1][1] - kShadeStops[i][1]) * (at - kShadeStops[i][0]) /
                                            (kShadeStops[i + 1][0] - kShadeStops[i][0]);
        for (int y = 0; y < 270; ++y)
        {
            const float down = std::clamp(((static_cast<float>(y) + 0.5f) * 4.0f - kShadeLeftFrom) /
                                              (kShadeLeftFull - kShadeLeftFrom), 0.0f, 1.0f);
            std::uint8_t *px = &p.rgba[(static_cast<std::size_t>(y) * 480 + x) * 4];
            px[0] = 6, px[1] = 7, px[2] = 14, px[3] = static_cast<std::uint8_t>(std::lround(a * down * 255.0f));
        }
    }
    shade_texture_ = hooks_.upload(p);
    return shade_texture_;
}

void Screen::draw_live_home(gfx::DrawList &list, float dim, bool artwork, bool face) const
{
    const themes::home::Scene &s = live_scene_->scene;
    const ui::FontRef f = live_font();
    const auto text = [&](std::string_view t, float x, float y, float size, gfx::Color c,
                          gfx::Align a = gfx::Align::left, float track = 0.0f) {
        return list.text(*f.font, f.texture, t, x, y, size, c, a, track);
    };
    const auto picture = [&](const std::string &address, const gfx::Rect &box, float radius = 0.0f, float alpha = 1.0f) {
        const gfx::Artwork art = live_picture(address);
        if (art.status != gfx::ArtworkStatus::ready)
            return false;
        list.image(art.texture, box, cover(art.aspect, box), rgb(0xffffff, alpha), radius);
        return true;
    };
    list.rounded_rect({0, 0, 1920, 1080}, 0.0f, rgb(0x000000));
    picture(s.background, {0, 0, 1920, 1080});
    if (shade_texture_ != 0)
        list.image(shade_texture_, {0, 0, 1920, 1080}, gfx::kFullUv, rgb(0xffffff));
    list.gradient_rect({0, kShadeBottomFrom, 1920, 1080 - kShadeBottomFrom}, 0.0f, rgb(kShade, 0.0f), rgb(kShade, kShadeBottomA));
    list.gradient_rect({0, 0, 1920, kShadeTopH}, 0.0f, rgb(kShade, kShadeTopA), rgb(kShade, 0.0f));
    if (dim > 0.0f)
        list.rounded_rect({0, 0, 1920, 1080}, 0.0f, rgb(0x000000, dim));
    if (artwork)
        if (const gfx::Artwork art = live_picture(s.artwork); art.status == gfx::ArtworkStatus::ready && art.aspect > 0)
            list.image(art.texture, {0, 0, 1920, 1920.0f / art.aspect}, gfx::kFullUv, rgb(0xffffff));
    float x = kTabsX;
    for (int i = 0; i < 2; ++i)
    {
        const char *name = i == 0 ? "Games" : "Media";
        x += text(name, x, kTabsY, kTabsSize, rgb(0xffffff, (i == 1) == s.media ? 1.0f : kTabsDim)) + kTabsGap;
    }
    picture("/api/ui-icon?id=iconid_search", {kSearchX - kTopIcon / 2, kTopY - kTopIcon / 2, kTopIcon, kTopIcon});
    picture("/api/ui-icon?id=iconid_settings", {kSettingsX - kTopIcon / 2, kTopY - kTopIcon / 2, kTopIcon, kTopIcon});
    if (face && !picture("/api/avatar", {kAvatarX - kFace / 2, kTopY - kFace / 2, kFace, kFace}, kFace / 2))
        list.circle(kAvatarX, kTopY, kFace / 2, rgb(kNoFace));
    draw_live_clock(list);
    for (int i = 0; i < static_cast<int>(s.tiles.size()); ++i)
    {
        const bool big = i == s.focus;
        const float size = big ? kBig : kSmall, X = tile_x(i, s.focus);
        if (X > 1920.0f || X + size < 0.0f)
            continue;
        const gfx::Rect box{X, kRowY, size, size};
        list.rounded_rect(box, big ? kBigR : kSmallR, rgb(0xffffff, 0.12f));
        picture(s.tiles[i].icon, box, big ? kBigR : kSmallR);
    }
    if (s.focus >= 0 && s.focus < static_cast<int>(s.tiles.size()) && !s.tiles[s.focus].name.empty())
        text(s.tiles[s.focus].name, tile_x(s.focus + 1, s.focus), kLabelY, kLabelSize, rgb(0xffffff));
    if (!s.hub_name.empty())
    {
        text(s.hub_name, kHubX, kHubY, kHubSize, rgb(0xffffff));
        list.rounded_rect({kHubX, kButtonY, kButtonW, kButtonH}, kButtonH / 2, rgb(0xffffff, kButtonFill));
        text(s.hub_button, kHubX + kButtonW / 2, kButtonBase, kButtonSize, rgb(0xffffff), gfx::Align::center);
    }
}

// The clock at the top right, its digits all one width as the console's are (web: hsClockDraw).
void Screen::draw_live_clock(gfx::DrawList &list) const
{
    const ui::FontRef f = live_font();
    std::string clock, day;
    const auto now = static_cast<long long>(hooks_.clock ? hooks_.clock() : std::time(nullptr));
    local_time(now + (view_.snapshot ? view_.snapshot->tz : 0), clock, day);
    float cell = 0.0f;
    for (char d = '0'; d <= '9'; ++d)
        cell = std::max(cell, f.font->measure(std::string(1, d), kClockSize));
    float right = kClockRight;
    for (auto it = clock.rbegin(); it != clock.rend(); ++it)
    {
        const std::string ch(1, *it);
        const float w = std::isdigit(static_cast<unsigned char>(*it)) ? cell : f.font->measure(ch, kClockSize);
        list.text(*f.font, f.texture, ch, right - w / 2, kClockY, kClockSize, rgb(0xffffff), gfx::Align::center);
        right -= w;
    }
}

void Screen::draw_live(gfx::DrawList &list) const
{
    if (!preview_cc_)
        return draw_live_home(list, 0.0f, true, true);
    const themes::home::Scene &s = live_scene_->scene;
    const ui::FontRef f = live_font();
    draw_live_home(list, kCcDim, false, true);
    // the palette's backdrop: nearly opaque behind the top bar, lighter from a third of the way down
    float stops[std::size(kBackdrop)][2];
    for (std::size_t i = 0; i < std::size(kBackdrop); ++i)
        stops[i][0] = kBackdrop[i][0], stops[i][1] = kBackdrop[i][1];
    bands(list, stops, static_cast<int>(std::size(kBackdrop)), kBackdropArgb, 1.0f);
    for (const bool top : {false, true})
    {
        const gfx::Artwork art = live_picture(top ? s.cc_top : s.cc_bottom);
        if (art.status != gfx::ArtworkStatus::ready || art.aspect <= 0.0f)
            continue;
        const float W = (top ? kTopPieceW : kBottomPieceW) * kCcScale, H = W / art.aspect;
        list.image(art.texture, top ? gfx::Rect{1920 - W, 0, W, H} : gfx::Rect{(1920 - W) / 2, 1080 - H, W, H},
                   gfx::kFullUv, rgb(0xffffff));
    }
    draw_live_clock(list);

    // the card: its light fill, the palette's colour over it, the ring around
    const gfx::Rect card{kCardX, kCardY, kCardW, kCardH};
    list.gradient_rect_h(card, kCardR, rgb(kCardLeft, kCardBaseA), rgb(kCardRight, kCardBaseA));
    list.rounded_rect(card, kCardR, argb(kCardArgb));
    const float out = kRingGap + kRingW;
    list.bordered_rect({kCardX - out, kCardY - out, kCardW + 2 * out, kCardH + 2 * out}, kCardR + out, rgb(0, 0.0f), kRingW,
                       rgb(kRing, kRingA));
    list.rounded_rect({kIconBoxX, kIconBoxY, kIconBox, kIconBox}, kIconBoxR, rgb(0xffffff));
    if (const gfx::Artwork art = live_picture("/api/ui-icon?id=iconid_capture_still"); art.status == gfx::ArtworkStatus::ready)
        list.image(art.texture, {kIconBoxX + (kIconBox - kGlyph) / 2, kIconBoxY + (kIconBox - kGlyph) / 2, kGlyph, kGlyph},
                   gfx::kFullUv, rgb(kInk));
    // the screenshot: the home screen, artwork and all
    list.push_clip({kShotX, kShotY, kShotW, kShotH});
    list.push_transform(kShotW / 1920.0f, 0.0f, 0.0f, kShotX, kShotY);
    draw_live_home(list, 0.0f, true, true);
    list.pop_transform();
    list.pop_clip();
    std::string clock, day;
    const auto now = static_cast<long long>(hooks_.clock ? hooks_.clock() : std::time(nullptr));
    local_time(now - 14 * 60 + (view_.snapshot ? view_.snapshot->tz : 0), clock, day); // (taken a little earlier)
    const char *lines[] = {"Recently created", "New screenshot", nullptr};
    for (int i = 0; i < 3; ++i)
    {
        const std::string t = lines[i] ? lines[i] : day;
        const gfx::Color c = rgb(0xffffff, kLines[i][2]);
        const float w = list.text(*f.font, f.texture, t, kTextX, kLines[i][0], kLines[i][1], c, gfx::Align::left, kLines[i][3]);
        if (i == 2)
            list.text(*f.font, f.texture, clock, kTextX + w + kTimeGap, kLines[i][0], kLines[i][1], c);
    }

    // the row of icons, dimmed: none is selected while the card is
    const int n = static_cast<int>(std::size(kCcRow));
    for (int i = 0; i < n; ++i)
    {
        const float x = 960.0f + (static_cast<float>(i) - static_cast<float>(n - 1) / 2.0f) * kIconPitch;
        const char *icon = kCcRow[i];
        if (!*icon)
        {
            const gfx::Artwork art = live_picture("/api/avatar");
            if (art.status == gfx::ArtworkStatus::ready)
                list.image(art.texture, {x - kFace / 2, kIconRowY - kFace / 2, kFace, kFace},
                           cover(art.aspect, {0, 0, kFace, kFace}), rgb(0xffffff), kFace / 2);
            else
                list.circle(x, kIconRowY, kFace / 2, rgb(kNoFace));
            continue;
        }
        const bool dot = icon[0] == '*';
        const gfx::Artwork art = live_picture(cc_icon(dot ? icon + 1 : icon));
        if (art.status != gfx::ArtworkStatus::ready)
            continue;
        list.image(art.texture, {x - kIconSize / 2, kIconRowY - kIconSize / 2, kIconSize, kIconSize}, gfx::kFullUv,
                   rgb(0xffffff, kIconAlpha));
        if (dot)
            list.circle(x + kDotDx, kIconRowY + kDotDy, kDotR, rgb(kDot));
    }
}

} // namespace screen
