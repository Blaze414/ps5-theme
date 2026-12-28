// PS5 Themes app - the one thread that talks to the plugin.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// It asks for the plugin's status every 1.5 s (every 0.4 s while a theme is being applied), starts the plugin when
// nothing answers (start_plugin), carries out what the player asked for one request at a time, and reads the page on screen (settings, devices, storage, log) while it
// is shown. The screen never waits on it: each frame it takes a copy of the latest View, whose parts are shared and
// never changed after they are made.
//
// Order, so a slow request never holds up a fast one: an apply first, then one action, then the status, then the
// page on screen, and that last one only while no theme is being applied (storage walks folders for seconds).

#pragma once

#include "themes/plugin.hpp"

#include <pthread.h>

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace themes
{

// Milliseconds on a clock that only goes forward; Activity's times are on it.
std::int64_t now_ms();

// One thing the app did, or that happened to it, for the Activity page.
struct Entry
{
    std::int64_t at_ms = 0;
    std::string title;    // "Yakuza 0 applied: 133 files checked on the console"
    std::string detail;   // the rest of what came of it; may be empty
    int took_ms = -1;     // how long it took; -1 when it wasn't timed
    bool pending = false; // still under way
    bool failed = false;
};

enum class Page : unsigned char
{
    none,
    settings,
    access,
    storage,
    log,
    software,
};

class Link
{
  public:
    enum class Reach : unsigned char
    {
        checking,    // no answer yet
        unreachable, // nothing answers on 127.0.0.1:8095: the plugin isn't running
        too_old,     // it answers, but is older than kMinPluginVersion
        ready,
    };

    enum class Start : unsigned char
    {
        idle,
        starting, // handed to the payload loader; waiting for it to answer
        failed,   // it couldn't be started: start_problem says why
        stopped,  // it answered while the app was open, then stopped: only the player starts it again
    };

    // What start_plugin did: sent, or why not.
    struct Launch
    {
        bool sent = false;
        std::string problem;
    };

    struct View
    {
        Reach reach = Reach::checking;
        Start start = Start::idle;
        std::string start_problem;
        std::shared_ptr<const Snapshot> snapshot; // the last status that came; null until one did
        bool applying = false;  // a theme is on its way: asked for, or being applied
        bool busy = false;      // an action is waiting or being sent
        std::string notice; // why the last request was refused, if it was
        bool notice_trouble = true; // false: a result worth saying, not a failure
        unsigned notice_id = 0; // changes with each notice
        // The pages, null until read. A switch shows its new state at once; the page read after it says what is
        // true, and puts it back if the plugin refused.
        std::shared_ptr<const Settings> settings;
        std::shared_ptr<const Access> access;
        std::shared_ptr<const Storage> storage;
        std::shared_ptr<const std::string> log;
        std::shared_ptr<const Software> software;
        Page trouble = Page::none; // the page whose last read failed
        std::shared_ptr<const std::vector<Entry>> activity; // oldest first, never null
    };

    explicit Link(int port = kPluginPort);
    // Set before start(): each Activity entry once it is complete, for the console's log. Called with the link's
    // lock held, so it must only hand the entry on.
    std::function<void(const Entry &)> on_done;
    // Set before start(): hands the app's copy of the plugin to the payload loader. Called on the link's thread,
    // without its lock, when nothing has answered for a few polls since the app opened (twice at most, so a
    // plugin that keeps stopping isn't started over and over), and whenever the player asks. A plugin that
    // answered and then stopped (stopped on purpose, or taken down by its own crash guard) isn't started by itself.
    std::function<Launch()> start_plugin;
    int bundled_version = -1; // the version start_plugin starts (set before start()), or -1
    std::string app_version;  // this app's ("1.3"), for its updates (set before start())

    ~Link();
    Link(const Link &) = delete;
    Link &operator=(const Link &) = delete;

    bool start();
    View view() const;

    // "none" takes the theme off; `name` is what Activity calls it. False while another apply is on its way.
    bool apply(const std::string &id, const std::string &name);
    // `title` is the Activity entry, as the player would say it: "Tips after applying: off".
    void set_setting(const std::string &name, bool on, std::string title);
    void set_access(const std::string &mode, std::string title);
    void forget_device(const std::string &id, std::string title);
    void clean_storage(std::string title);
    // Look for a newer release now; install what it found (the app's update, then the plugin's).
    void check_software(std::string title);
    void install_software(std::string title);
    // Something the app itself decided, such as a refused press.
    void note(std::string title, std::string detail, bool failed);
    // The page on screen, read while shown and kept fresh; Page::none when the screen shows none.
    void want(Page page);
    // The player asked to start the plugin (again), or to update an older one to bundled_version.
    void start_now();

  private:
    struct Job
    {
        const char *method;
        std::string path;
        Page refresh;
        std::size_t entry; // its Activity entry
        std::int64_t start_ms;
    };

    static void *run(void *self);
    void loop();
    void send_apply(const std::string &id);
    void send(const Job &job);
    void poll();
    void fetch(Page page);
    void launch();
    // These hold lock_.
    std::size_t add_entry(Entry entry);
    template <typename F> void change_entry(std::size_t index, F &&change);
    void queue(const char *method, std::string path, Page refresh, std::string title);

    const int port_;
    mutable std::mutex lock_;
    std::condition_variable wake_;
    bool stop_ = false;
    std::optional<std::string> pending_; // asked for, not sent yet
    std::string pending_name_;
    std::string apply_id_; // the theme the open entry is for ("none" for No theme)
    std::size_t apply_entry_ = 0;
    std::int64_t apply_start_ms_ = 0;
    bool apply_open_ = false; // the entry waits for the apply's result
    // Sent and accepted: shown as applying until the status says it started or ended (the plugin begins it on
    // its own thread a moment later), or ~5 s of answers say nothing about it.
    std::optional<std::string> awaiting_;
    std::string awaiting_result_, awaiting_applied_; // the status when it was sent
    int awaiting_polls_ = 0;
    bool apply_seen_ = false; // the status showed it under way
    std::deque<Job> jobs_;
    Page wanted_ = Page::none;
    std::int64_t read_ms_[6] = {}; // when each page was last read
    bool auto_checked_ = false;    // asked the plugin to look for an update by itself, once the app opened
    int software_reads_ = 0;       // reads of the update state left after that, while it looks
    std::size_t dropped_ = 0;      // entries let go from the front, so indexes stay valid
    int silent_ = 0;              // status polls in a row nothing answered
    int launches_ = 0;            // by the app itself; after kMostLaunches only the player starts it
    bool answered_ = false;       // the plugin answered since the app opened
    bool launch_due_ = false;     // start the plugin after this poll
    std::int64_t start_ms_ = 0;   // when it was handed to the loader
    std::size_t start_entry_ = 0; // its Activity entry
    View view_;
    pthread_t thread_{};
    bool running_ = false;
};

} // namespace themes
