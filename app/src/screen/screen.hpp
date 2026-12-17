// PS5 Themes app - what is on the screen, and what the controller does to it.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Three pages on L1 and R1, as the console's own apps have them: Themes (pick one, Cross applies it, Triangle shows
// it full screen on the home screen and in the Control Center, as the web manager drew it), Activity
// (everything this app did since it opened, and what came of it) and Settings (the web manager's: notifications,
// devices, storage, the plugin's log, about; and the app's own: its music). Everything shown comes from the plugin's answers (themes::Link); this
// keeps only what is on the screen. Nothing here touches the console directly, so the PC can draw it too
// (host/shots.cpp).

#pragma once

#include "core/input.hpp"
#include "gfx/font.hpp"
#include "gfx/artwork_cache.hpp"
#include "gfx/draw_list.hpp"
#include "themes/link.hpp"
#include "themes/qr.hpp"
#include "screen/live.hpp"
#include "ui/components/carousel.hpp"
#include "ui/components/list.hpp"
#include "ui/components/text_view.hpp"
#include "ui/feedback.hpp"
#include "ui/fonts.hpp"
#include "ui/glyphs.hpp"
#include "ui/theme.hpp"

#include <array>
#include <cstdint>
#include <ctime>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace screen
{

using namespace hui;

constexpr const char *kAppVersion = "1.10";

// The app's colours: the console's own (its default look), white on dark with no accent colour.
const ui::Theme &theme();

// A picture or an icon, decoded from the plugin's answer to `path`: PNG or JPEG, or the SVG subset of themes/svg.hpp.
// A card's picture wider than the cards keep is made narrower; the preview's are kept whole.
gfx::ArtworkCache::Pixels decode_artwork(const std::string &path, const std::string &body, int limit);
// The picture cache's key for a plugin path.
gfx::ArtworkId artwork_id(const std::string &path);

class Screen
{
  public:
    struct Hooks
    {
        gfx::ArtworkCache::Upload upload;   // pixels to a texture
        gfx::ArtworkCache::Release release; // ... and back
        gfx::ArtworkCache::Decode fetch;    // a plugin path to pixels (on the cache's worker)
        std::function<std::time_t()> clock = [] { return std::time(nullptr); }; // for "Last seen"
        std::function<std::uint32_t(const gfx::Font &)> font_texture;           // a baked font's atlas to a texture
        Live::Read read; // a plugin path's body, for the preview's facts (the plugin itself when unset)
        std::function<void(const std::string &)> log; // a line for the console's log
        std::function<void()> quit;                   // close the app (for its own update)
        bool music = true;                            // the app's music plays (its saved setting)
        std::function<void(bool)> set_music;          // turn it on or off, and keep that
    };

    enum class Tab : unsigned char
    {
        themes,
        activity,
        settings,
    };

    Screen(const ui::Fonts &fonts, themes::Link &link, Hooks hooks);

    // One frame: what the plugin said last, the controller, and the sounds to play.
    void update(const themes::Link::View &view, const InputFrame &input, float dt, ui::Feedback &feedback);
    void draw(gfx::DrawList &list, float time) const;
    // The background behind it all: the console's Settings background, in the look the console is set to.
    gfx::BackdropSpec backdrop() const;

    Tab tab() const
    {
        return tab_;
    }

  private:
    enum class Section : unsigned char
    {
        notifications,
        sound,
        devices,
        storage,
        log,
        software,
        about,
    };

    void switch_tab(int step, ui::Feedback &feedback, audio::Cue cue = audio::Cue::tab);
    float page_alpha(Tab which) const; // how much of a page shows, during a switch and after
    static void edge(ui::Feedback &feedback);
    void update_themes(const InputFrame &input, ui::Feedback &feedback);
    void update_preview(const InputFrame &input, ui::Feedback &feedback);
    void update_activity(const InputFrame &input, ui::Feedback &feedback);
    void update_settings(const InputFrame &input, ui::Feedback &feedback);
    void press_pane_row(int tag, ui::Feedback &feedback);
    void sync_cards();
    void sync_artwork();
    void sync_activity();
    void sync_pane();
    void say(std::string text, bool trouble);
    std::string manager_address() const;
    std::string preview_path(bool control_center) const; // of the theme in the preview; empty when it has none

    void draw_tabs(gfx::DrawList &list) const;
    void draw_themes(gfx::DrawList &list, ui::Canvas &canvas) const;
    void draw_qr(gfx::DrawList &list, float right, float top) const;
    void draw_preview(gfx::DrawList &list) const;
    // The preview drawn live (live_draw.cpp): the theme's home screen and Control Center as the web manager draws them.
    void sync_live();
    void live_wanted(std::vector<gfx::ArtworkRequest> &wanted) const;
    bool live_ready() const;
    // Cross starts the plugin: after it couldn't be, or to update an older one to the app's copy.
    bool offers_start() const;
    gfx::Artwork live_picture(const std::string &address) const;
    ui::FontRef live_font() const;
    std::uint32_t shade_texture();
    void draw_live(gfx::DrawList &list) const;
    void draw_live_home(gfx::DrawList &list, float dim, bool artwork, bool face) const;
    void draw_live_clock(gfx::DrawList &list) const;
    void draw_activity(gfx::DrawList &list, ui::Canvas &canvas) const;
    void draw_settings(gfx::DrawList &list, ui::Canvas &canvas) const;
    void draw_facts(gfx::DrawList &list, float x, float y, float width,
                    const std::vector<std::array<std::string, 3>> &rows) const;
    void draw_hints(gfx::DrawList &list) const;
    // A controller button: the console's own picture when the plugin had it, else the kit's drawing. Returns the
    // width.
    float draw_button(gfx::DrawList &list, ui::Button button, float x, float cy, float size) const;
    float button_width(ui::Button button, float size) const;
    std::string ago(std::int64_t at_ms) const;

    const ui::Fonts &fonts_;
    themes::Link &link_;
    Hooks hooks_;
    bool music_ = hooks_.music;
    themes::Link::View view_;
    Tab tab_ = Tab::themes;
    float tab_bar_ = 0.0f;  // the amber bar under the tab, gliding to the tab
    float page_t_ = 1.0f;   // seconds since the last page switch (draw: the two pages' fades)
    Tab page_from_ = Tab::themes; // the page that switch left
    float picture_ = 1.0f;  // how much of the theme's picture shows (Themes only)

    // Themes. Card i is ids_[i]; "none" first.
    std::vector<std::string> ids_, names_, paths_;
    std::string cards_key_;
    ui::Carousel row_;
    gfx::ArtworkCache artwork_;
    gfx::ArtworkId behind_ = 0, behind_before_ = 0;
    float behind_fade_ = 1.0f;
    gfx::ArtworkId backdrop_ = 0; // the console's Settings background for its look (0 until the plugin answers)
    float backdrop_in_ = 0.0f;    // how far it has faded in over the drawn one
    std::string qr_text_;
    std::optional<themes::qr::Code> qr_;
    bool watching_apply_ = false; // an apply asked for here: a sound when it ends
    std::string watching_id_;

    // The full-screen preview (Triangle), on the home screen or in the Control Center (L1, R1).
    bool preview_ = false;
    bool preview_cc_ = false;
    std::string preview_id_;
    float preview_in_ = 0.0f;  // its fade
    float chrome_left_ = 0.0f; // how long its labels stay: they leave the picture to itself
    std::string library_qr_text_;
    std::optional<themes::qr::Code> library_qr_; // the web manager's library, which draws the pictures
    Live live_;                                   // what the preview shows, worked out when it opens
    std::shared_ptr<const LiveScene> live_scene_; // ... once it has been
    std::unique_ptr<gfx::Font> live_font_;        // its font, baked (the app's own while there is none)
    std::uint32_t live_font_texture_ = 0;
    std::uint32_t shade_texture_ = 0;             // the home screen's shade on the left, made once

    // Activity: newest first.
    ui::ListView activity_;
    const void *activity_seen_ = nullptr;
    std::size_t activity_count_ = 0;

    // Settings: the sections on the left, the chosen one's rows on the right.
    ui::ListView sections_;
    ui::ListView pane_;
    ui::TextView log_view_;
    const void *log_seen_ = nullptr;
    bool in_pane_ = false;
    std::string pane_key_;
    int armed_ = 0; // the row waiting for its second press (forget, remove, open to everyone)
    float armed_left_ = 0.0f;

    std::string notice_;
    bool notice_trouble_ = false;
    float notice_left_ = 0.0f;
    unsigned notice_seen_ = 0;
    bool quit_when_started_ = false; // the app's own update was asked for: close once it is under way
    bool told_update_ = false;       // said once a newer version was found

    // The console's own button pictures, by ui::Button: cross, circle, triangle, l1, r1.
    static constexpr int kIcons = 5;
};

} // namespace screen
