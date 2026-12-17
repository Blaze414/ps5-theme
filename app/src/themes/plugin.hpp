// PS5 Themes app - the plugin, as the app sees it.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The app is only a remote control. Everything it shows comes from the plugin's answer at that moment, and the one
// thing it changes (the applied theme) it changes by asking the plugin. It talks to the plugin on this console only,
// 127.0.0.1, which needs no network: the console's internet setting can be off. The address is fixed here, not
// read from any file, so nothing can point the app anywhere else.

#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace themes
{

constexpr int kPluginPort = 8095;
// The oldest plugin whose status, apply and preview answers this app reads. "2.01" is 201.
constexpr int kMinPluginVersion = 201;
// The first that keeps a picture of each theme's Control Center.
constexpr int kControlCenterVersion = 202;
// The first that gives what the app draws a preview from itself (decoded theme pictures, file times, its time zone).
constexpr int kLiveVersion = 203;

struct Theme
{
    std::string id;
    std::string name;
    std::string firmware;     // what it was made on, "13.40"
    bool compatible = true;   // made for this console's firmware
    bool has_cover = false;   // the plugin has a picture to show for it
    long long cover_time = 0; // changes when the picture does
    // When the web manager last drew the theme on the home screen and in the Control Center; 0 when it hasn't.
    long long home_time = 0;
    long long cc_time = 0;
};

// One answer of the plugin's status, read once and never changed: the screen draws from the latest one.
struct Snapshot
{
    std::string version;  // the plugin's, "2.01"
    std::string firmware; // the console's, "13.42"
    std::string address;  // the console's address on its network; empty when it has none
    std::string applied;  // the applied theme's id, empty for none
    std::string applying; // the theme being applied, empty when nothing is
    std::string result;   // what the last apply said
    int percent = -1;     // how far the apply under way has got; -1 when none is
    std::string step;     // what it is doing
    int tz = 0;           // the console's time zone, seconds east of UTC (0 before 2.03)
    std::string look;     // the console's Appearance: "default" or "ps1" to "ps4"; empty when not known
    std::vector<Theme> themes; // by name
};

// The plugin's own settings (GET /api/settings): each by name, on or off, in its order.
struct Settings
{
    std::vector<std::pair<std::string, bool>> values;
    // -1 when the plugin has no such setting.
    int on(std::string_view name) const;
};

// Who may open the web manager (GET /api/access), and the phones and computers allowed.
struct Device
{
    std::string id; // eight hex digits
    std::string name;
    std::string address;
    long long added = 0, seen = 0; // seconds since 1970
};
struct Access
{
    std::string mode; // "paired", "network" or "console"
    std::vector<Device> devices;
};

// What the plugin keeps on the console (GET /api/storage), in bytes.
struct Storage
{
    std::string firmware;
    long long themes = 0, copies = 0, ready = 0, other = 0, logs = 0;
    long long room = -1; // -1 when unknown
    std::vector<std::string> other_firmware;
};

// Updates from the project's newest release on GitHub (GET /api/software?app=<this app's version>).
struct Software
{
    std::string state;   // "idle", "checking", "current", "available", "failed", "downloading", "waiting",
                         // "installing" or "done"
    bool busy = false;
    bool automatic = true; // the "updates" setting: it looks once a day when the app opens
    long long checked = 0; // seconds since 1970; 0 before the first look
    std::string latest, app_latest; // the release's versions; empty when unknown
    bool plugin_newer = false, app_newer = false;
    long long plugin_bytes = 0, app_bytes = 0;
    std::string downloading; // "app" or "plugin" while one comes down
    long long done = 0, total = 0;
    std::string error;
};

// "2.01" is 201; -1 for anything that isn't a number, a dot and two digits.
int version_number(std::string_view text);

// Empty when the text isn't the plugin's status.
std::optional<Snapshot> parse_status(std::string_view text);
std::optional<Settings> parse_settings(std::string_view text);
std::optional<Access> parse_access(std::string_view text);
std::optional<Storage> parse_storage(std::string_view text);
std::optional<Software> parse_software(std::string_view text);

// The message in the plugin's error answer ({"error": "could not keep the setting"}) as a sentence ("Could not
// keep the setting."), or the fallback.
std::string error_text(std::string_view body, std::string_view fallback);

// The first sentence, as a title: without its full stop. All of the text when it is one sentence.
std::string first_sentence(std::string_view text);
// What follows it: empty when the text is one sentence.
std::string after_first_sentence(std::string_view text);

// "1.6 GB", "120 MB", "Under 1 MB", "None": as the web manager says sizes.
std::string size_text(long long bytes);

struct Answer
{
    int status = 0;
    std::string body;
};

// One HTTP exchange with the plugin. Empty when nothing answers, it takes longer than timeout_ms, or the answer is
// cut short or longer than `most`. `port` is the host tests'; the app always uses kPluginPort.
std::optional<Answer> ask(const char *method, std::string_view path, std::size_t most, int timeout_ms,
                          int port = kPluginPort);

// A value for a query string, percent-escaped.
std::string query_value(std::string_view text);

// Where the plugin serves a theme's picture; the time makes a changed picture a new address.
std::string cover_path(const Theme &theme);
// ... and its home screen or Control Center as the web manager drew it; empty when there is none.
std::string scene_path(const Theme &theme, bool control_center);
// Whether an address is one of scene_path's (shown full screen) rather than a card's picture.
bool is_scene_path(std::string_view path);

} // namespace themes
