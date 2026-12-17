// PS5 Themes app - a theme's home screen and Control Center, worked out live for the preview.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the preview (Triangle) draws, read from the plugin when it opens, on a thread of its own: the console's rows
// (its app database), its pictures (the list of them), the theme's files, and the font, baked. The screen draws it,
// fetching each picture through its cache. Nothing is kept from one opening to the next but the console's font.
#pragma once
#include "themes/home.hpp"

#include <pthread.h>

#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

namespace screen
{
struct LiveScene
{
    std::string id;
    themes::home::Scene scene;
    std::string font; // a .huifont, empty when no font could be read (the app's own then)
    std::string error; // why there is no scene; empty when there is one
    std::string timings; // how long each step took, for the console's log
};

class Live
{
  public:
    // A plugin path's body, or nothing when it couldn't be had (the plugin itself when unset).
    using Read = std::function<std::optional<std::string>(const std::string &path, std::size_t most)>;
    explicit Live(Read read);
    ~Live(); // waits for the thread: an answer it is still reading is dropped
    Live(const Live &) = delete;
    Live &operator=(const Live &) = delete;
    // Work theme `id` out (again, so an edit made since shows) in the console's Appearance look ("default", "ps"
    // to "ps4"; "" when unknown: the one the theme changes). The answer for an earlier id is dropped.
    void request(const std::string &id, const std::string &look);
    // The latest answer for the id asked last; nullptr while it is being worked out.
    std::shared_ptr<const LiveScene> get() const;

  private:
    static void *run(void *self);
    void work();

    Read read_;
    mutable std::mutex lock_;
    std::string wanted_;
    std::string wanted_look_;
    unsigned asked_ = 0;   // bumped by each request
    unsigned running_ = 0; // the request the thread is on
    pthread_t thread_{};
    bool started_ = false; // a thread to join
    bool busy_ = false;    // ... still working
    std::shared_ptr<const LiveScene> done_;
    std::string console_font_; // the console's TrueType SST, read once
};
} // namespace screen
