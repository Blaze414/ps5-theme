// PS5 Themes app - a theme's home screen and Control Center, worked out live for the preview.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "screen/live.hpp"

#include "screen/font_bake.hpp"
#include "themes/json.hpp"
#include "themes/plugin.hpp"
#include "themes/sqlite.hpp"

#include <pthread.h>

#include <chrono>
#include <cstdio>

extern "C" int font_check_mem(const std::uint8_t *buf, std::size_t n, char *why, std::size_t len); // src/font.c

namespace screen
{
namespace
{

constexpr int kTimeoutMs = 10000;

long long ms_since(std::chrono::steady_clock::time_point &mark)
{
    const auto now = std::chrono::steady_clock::now();
    const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - mark).count();
    mark = now;
    return ms;
}

std::size_t size_of(const std::optional<std::string> &body) { return body ? body->size() >> 10 : 0; }

} // namespace

Live::Live(Read read) : read_(std::move(read))
{
    if (!read_)
        read_ = [](const std::string &path, std::size_t most) -> std::optional<std::string> {
            auto answer = themes::ask("GET", path, most, kTimeoutMs);
            if (!answer || answer->status != 200)
                return std::nullopt;
            return std::move(answer->body);
        };
}

Live::~Live()
{
    {
        std::lock_guard guard(lock_);
        asked_ = running_; // nothing after the one under way
    }
    if (started_)
        pthread_join(thread_, nullptr);
}

void Live::request(const std::string &id, const std::string &look)
{
    std::lock_guard guard(lock_);
    wanted_ = id;
    wanted_look_ = look;
    ++asked_;
    done_.reset();
    if (busy_)
        return;
    if (started_)
        pthread_join(thread_, nullptr); // (finished: it is past its last lock)
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, 512u << 10);
    started_ = busy_ = pthread_create(&thread_, &attributes, run, this) == 0;
    pthread_attr_destroy(&attributes);
    if (!busy_)
    {
        auto failed = std::make_shared<LiveScene>();
        failed->id = id;
        failed->error = "The preview couldn't start.";
        done_ = std::move(failed);
    }
}

std::shared_ptr<const LiveScene> Live::get() const
{
    std::lock_guard guard(lock_);
    return done_;
}

void *Live::run(void *self)
{
    static_cast<Live *>(self)->work();
    return nullptr;
}

void Live::work()
{
    for (;;)
    {
        std::string id, look;
        unsigned asked;
        {
            std::lock_guard guard(lock_);
            if (running_ == asked_)
            {
                busy_ = false;
                return;
            }
            id = wanted_;
            look = wanted_look_;
            asked = running_ = asked_;
        }
        auto out = std::make_shared<LiveScene>();
        out->id = id;
        auto mark = std::chrono::steady_clock::now();
        const auto first = mark;
        const auto db = read_("/api/app-db", 16u << 20);
        const long long db_ms = ms_since(mark);
        const auto assets = read_("/api/assets?limit=5000", 8u << 20);
        const long long assets_ms = ms_since(mark);
        const auto list = read_("/api/theme/files?id=" + themes::query_value(id), 8u << 20);
        const long long list_ms = ms_since(mark);
        const auto table = db ? themes::sqlite::table(*db, "tbl_iconinfo_") : std::nullopt;
        const auto assets_json = assets ? themes::json::parse(*assets) : std::nullopt;
        const auto files_json = list ? themes::json::parse(*list) : std::nullopt;
        long long scene_ms = 0, font_ms = 0;
        if (!table || !assets_json || !files_json)
            out->error = "The console's games or the theme's files couldn't be read.";
        else
        {
            const themes::home::Index index = themes::home::index(*assets_json);
            out->scene = themes::home::scene(id, themes::sqlite::home_rows(*table), index, themes::home::files(*files_json),
                                             look);
            scene_ms = ms_since(mark);
            // The characters the preview shows: the tabs, names, clock and card, in the theme's font where it has
            // them; else (or when its font can't be drawn) the console's.
            std::vector<int> codepoints;
            for (int c = 32; c < 127; ++c)
                codepoints.push_back(c);
            for (const auto &tile : out->scene.tiles)
                add_codepoints(tile.name, codepoints);
            add_codepoints(out->scene.hub_name, codepoints);
            const std::string console = index.font.empty() ? std::string() : "/api/asset?path=" + themes::query_value(index.font);
            if (out->scene.font != console)
                if (const auto own = read_(out->scene.font, 8u << 20))
                    {
                    // The plugin's own check (src/font.c): a cut short or damaged file gets the console's font.
                    char why[200];
                    if (font_check_mem(reinterpret_cast<const std::uint8_t *>(own->data()), own->size(), why,
                                       sizeof why) == 0)
                        out->font = bake_font(*own, codepoints);
                }
            if (out->font.empty() && !console.empty())
            {
                if (console_font_.empty())
                    console_font_ = read_(console, 8u << 20).value_or(std::string());
                out->font = bake_font(console_font_, codepoints);
            }
            font_ms = ms_since(mark);
        }
        char line[256];
        std::snprintf(line, sizeof(line),
                      "preview %lld ms: games %lld ms (%zu KiB), pictures list %lld ms (%zu KiB), theme files %lld ms, "
                      "scene %lld ms, font %lld ms (%zu KiB)",
                      ms_since(mark = first), db_ms, size_of(db), assets_ms, size_of(assets), list_ms, scene_ms,
                      font_ms, out->font.size() >> 10);
        out->timings = line;
        std::lock_guard guard(lock_);
        if (asked == asked_)
            done_ = std::move(out);
    }
}

} // namespace screen
