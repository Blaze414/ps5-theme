// PS5 Themes app: choose and apply a theme with the controller, on the console.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The console's side: display, controller, interface sounds, music and the console's log. What is on the screen and
// what the buttons do is screen/screen.cpp; talking to the plugin is themes/link.cpp, and starting it when it isn't
// running themes/starter.cpp. Everything goes through 127.0.0.1, so the console's internet setting can be off. The
// app writes nothing but the kit's own log and one setting of its own (its music on or off).

#include "audio/cues.hpp"
#include "audio/mixer.hpp"
#include "audio/music.hpp"
#include "core/input.hpp"
#include "core/save_file.hpp"
#include "gfx/renderer.hpp"
#include "platform/ps5/audio_out.hpp"
#include "platform/ps5/display_egl.hpp"
#include "platform/ps5/pad.hpp"
#include "platform/ps5/system.hpp"
#include "screen/font_bake.hpp"
#include "screen/screen.hpp"
#include "themes/link.hpp"
#include "themes/payload_pin.hpp"
#include "themes/plugin.hpp"
#include "themes/starter.hpp"
#include "ui/feedback.hpp"
#include "ui/fonts.hpp"

#include <GL/glcorearb.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <deque>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <utility>

#include <pthread.h>

extern "C" void hui_heap_stats(size_t *live_bytes, size_t *peak_bytes, size_t *blocks, size_t *failures); // the kit's

namespace
{

using namespace hui;

constexpr int kPictureBytes = 12 << 20; // (the Control Center's bottom piece, decoded: 8.4 MB)
constexpr int kPictureTimeoutMs = 10000;
constexpr const char *kAssets = "/app0/assets";
constexpr float kUiGain = 0.49f;     // the kit's default interface volume (7 of 10, squared)
constexpr float kRepeatGain = 0.55f; // a held stick or button moves the focus quietly
constexpr float kMusicGain = 0.16f;  // the kit's default music volume (4 of 10, squared), under the sounds
// The app's one setting, Settings > Sound > Background Music: in the kit's save container, "1" or "0".
constexpr const char *kSettingsFolder = "/data/ps5-themes-app";
constexpr const char *kSettingsFile = "/data/ps5-themes-app/settings.bin";

// On unless the setting says off (no file yet, or one that doesn't read back, keeps the music).
bool music_setting()
{
    std::string data;
    if (!save::read_file(kSettingsFile, &data, 4096))
        return true;
    const save::Decoded setting = save::decode(save::Kind::prefs, data);
    return !setting.ok || setting.payload != "0";
}

// One log line costs the console about 170 ms (an unbuffered file and the kernel log), so the screen's thread
// never writes one: lines wait here for one thread that writes them in order. A burst past 64 drops the oldest
// and says how many.
class Logger
{
  public:
    void start()
    {
        pthread_attr_t attributes;
        pthread_attr_init(&attributes);
        pthread_attr_setstacksize(&attributes, 64u << 10);
        pthread_t thread;
        if (pthread_create(&thread, &attributes, run, this) == 0)
            pthread_detach(thread);
        else
            direct_ = true;
        pthread_attr_destroy(&attributes);
    }

    void line(const char *format, ...) __attribute__((format(printf, 2, 3)))
    {
        char text[384];
        va_list arguments;
        va_start(arguments, format);
        std::vsnprintf(text, sizeof(text), format, arguments);
        va_end(arguments);
        if (direct_)
            return sys::log("%s", text);
        {
            std::lock_guard guard(lock_);
            if (lines_.size() >= 64)
                lines_.pop_front(), ++dropped_;
            lines_.emplace_back(text);
        }
        wake_.notify_one();
    }

  private:
    static void *run(void *self)
    {
        static_cast<Logger *>(self)->loop();
        return nullptr;
    }

    void loop()
    {
        for (;;)
        {
            std::string text;
            unsigned dropped = 0;
            {
                std::unique_lock guard(lock_);
                wake_.wait(guard, [&] { return !lines_.empty(); });
                text = std::move(lines_.front());
                lines_.pop_front();
                std::swap(dropped, dropped_);
            }
            if (dropped > 0)
                sys::log("[THM] (%u log lines dropped)", dropped);
            sys::log("%s", text.c_str());
        }
    }

    std::mutex lock_;
    std::condition_variable wake_;
    std::deque<std::string> lines_;
    unsigned dropped_ = 0;
    bool direct_ = false; // no thread: the line is written there and then
};

Logger logger;

// A theme's picture or one of the console's button icons, from the plugin, decoded on the cache's worker. Nothing
// is kept on disk.
gfx::ArtworkCache::Pixels fetch(const std::string &path, int limit)
{
    const auto answer = themes::ask("GET", path, kPictureBytes, kPictureTimeoutMs);
    if (!answer || answer->status != 200)
        return {};
    return screen::decode_artwork(path, answer->body, limit);
}

class App
{
  public:
    void run();

  private:
    void open();
    void play(const ui::Feedback &feedback, const InputFrame &input);
    void draw(float time);

    ps5::Display display_;
    gfx::Renderer renderer_;
    std::string regular_data_, semibold_data_;          // Inter, which the app carries
    gfx::Font regular_, semibold_;
    std::string sst_regular_data_, sst_semibold_data_;  // the console's SST, baked as the app opens
    gfx::Font sst_regular_, sst_semibold_;
    ui::Fonts fonts_;
    ps5::Pad pad_;
    InputTracker tracker_;
    gfx::DrawList scene_;

    audio::Mixer mixer_;
    ps5::AudioOut audio_out_;
    audio::SoundBank sounds_;
    audio::MusicPlayer music_;
    bool music_on_ = true;
    std::array<bool, static_cast<std::size_t>(audio::Cue::count)> silent_{}; // cues with no file, logged once

    themes::Link link_;
    themes::Link::Reach logged_reach_ = themes::Link::Reach::checking;
    // Made in open(), once the fonts and renderer exist.
    std::optional<screen::Screen> screen_;
};

void App::open()
{
    if (!display_.open(1920, 1080))
    {
        sys::log("[THM] fatal: display open failed");
        sys::park();
    }
    if (!renderer_.init() || !save::read_file(std::string(kAssets) + "/fonts/inter-regular.huifont", &regular_data_) ||
        !regular_.load(regular_data_) ||
        !save::read_file(std::string(kAssets) + "/fonts/inter-semibold.huifont", &semibold_data_) ||
        !semibold_.load(semibold_data_))
    {
        sys::log("[THM] fatal: renderer or fonts failed");
        sys::park();
    }
    ui::FontRef regular{&regular_, renderer_.batch().create_font_texture(regular_)};
    ui::FontRef semibold{&semibold_, renderer_.batch().create_font_texture(semibold_)};
    // The console's own interface font, SST Roman and Medium (ShadowMountPlus shows every title the console's
    // /preinst/common/font), baked for the app's text; Inter draws what SST lacks, and everything when it can't be read.
    const auto mark = std::chrono::steady_clock::now();
    const auto sst = [](const char *file, std::string &data, gfx::Font &face) {
        std::string otf;
        return save::read_file(std::string("/preinst/common/font/") + file, &otf) &&
               !(data = screen::bake_font(otf, screen::interface_codepoints())).empty() && face.load(data);
    };
    const bool console_text = sst("SST-Roman.otf", sst_regular_data_, sst_regular_) &&
                              sst("SST-Medium.otf", sst_semibold_data_, sst_semibold_);
    if (console_text)
    {
        sst_regular_.add_fallback(&regular_, regular.texture);
        sst_semibold_.add_fallback(&semibold_, semibold.texture);
        regular = {&sst_regular_, renderer_.batch().create_font_texture(sst_regular_)};
        semibold = {&sst_semibold_, renderer_.batch().create_font_texture(sst_semibold_)};
    }
    const long long text_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - mark).count();
    fonts_.regular = fonts_.mono = fonts_.pixel = fonts_.hand = fonts_.serif = regular;
    fonts_.semibold = fonts_.display = semibold;
    pad_.open();
    logger.start();
    logger.line(console_text ? "[THM] text: the console's SST (%lld ms)" : "[THM] text: Inter (the console's SST couldn't be read: %lld ms)",
                text_ms);

    // The app's own sounds (tools/make_presentation.js), in the kit's "glass" set.
    const audio::SoundBank::Stats bank = sounds_.load(std::string(kAssets) + "/audio/sfx");
    mixer_.set_bus_gain(audio::Bus::ui, kUiGain);
    // The music (assets/audio/music): its stream joins the mixer before the audio thread starts.
    const int songs =
        music_.init(mixer_, std::string(kAssets) + "/audio/music", static_cast<std::uint64_t>(sys::monotonic_us()));
    music_on_ = music_setting();
    mixer_.set_bus_gain(audio::Bus::music, music_on_ ? kMusicGain : 0.0f);
    const bool audio = audio_out_.start(mixer_);
    logger.line("[THM] sounds: %d files, %d refused%s; music: %d song(s), %s", bank.files, bank.rejected,
                audio ? "" : "; no audio output", songs, music_on_ ? "on" : "off");
    for (const std::string &error : bank.errors)
        logger.line("[THM] sound refused: %s", error.c_str());

    // When nothing answers: the app's own copy of the plugin, checked against the SHA-256 built in, to the
    // console's payload loader.
    link_.bundled_version = themes::kPayloadVersion;
    link_.start_plugin = []
    {
        themes::Link::Launch launch;
        std::string problem;
        const auto copy = themes::read_bundled(std::string(kAssets) + "/payload/ps5-theme.elf", themes::kPayloadSha256,
                                               problem);
        if (!copy)
        {
            launch.problem = problem + " Copy the app to the console again.";
            return launch;
        }
        const themes::Sent sent = themes::send_to_loader(copy->elf);
        logger.line("[THM] started ps5-theme %d: %s", copy->version,
                    sent == themes::Sent::ok ? "sent" : sent == themes::Sent::no_loader ? "no loader" : "cut short");
        launch.sent = sent == themes::Sent::ok;
        if (sent == themes::Sent::no_loader)
            launch.problem = "The jailbreak's payload loader isn't running on this console. Start it (etaHEN, for "
                             "one), then try again.";
        else if (!launch.sent)
            launch.problem = "The payload loader stopped taking PS5 Themes part way. Try again.";
        return launch;
    };
    // Everything the app does, and what came of it, goes to the console's log.
    link_.on_done = [](const themes::Entry &e)
    {
        logger.line("[THM] %s%s%s%s", e.failed ? "failed: " : "", e.title.c_str(), e.detail.empty() ? "" : " | ",
                    e.detail.c_str());
    };
    screen::Screen::Hooks hooks;
    hooks.upload = [this](const gfx::ArtworkCache::Pixels &pixels)
    { return renderer_.batch().create_texture(pixels.width, pixels.height, pixels.rgba.data()); };
    hooks.release = [](std::uint32_t texture) { glDeleteTextures(1, &texture); };
    hooks.fetch = fetch;
    hooks.log = [](const std::string &line)
    {
        size_t live = 0, peak = 0, failures = 0;
        hui_heap_stats(&live, &peak, nullptr, &failures);
        logger.line("[THM] %s; memory %zu MiB in use, %zu MiB at most, %zu refused", line.c_str(), live >> 20,
                    peak >> 20, failures);
    };
    hooks.font_texture = [this](const gfx::Font &font) { return renderer_.batch().create_font_texture(font); };
    hooks.quit = [] { hui::sys::quit(); };
    hooks.music = music_on_;
    hooks.set_music = [this](bool on)
    {
        music_on_ = on;
        mixer_.set_bus_gain(audio::Bus::music, on ? kMusicGain : 0.0f);
        // shortcut: a small file written and synced on the screen's thread, as the kit's own settings are; move it to
        // the log's thread if the switch is seen to stutter.
        const std::string kept = save::encode(save::Kind::prefs, 1, on ? "1" : "0");
        const std::string error = save::ensure_directory(kSettingsFolder) ? save::write_atomic(kSettingsFile, kept)
                                                                          : std::string("can't make ") + kSettingsFolder;
        logger.line("[THM] music %s%s%s", on ? "on" : "off", error.empty() ? "" : "; not kept: ", error.c_str());
    };
    link_.app_version = screen::kAppVersion;
    screen_.emplace(fonts_, link_, std::move(hooks));
    if (!link_.start())
        logger.line("[THM] fatal: could not start the thread that talks to PS5 Themes");
    logger.line("[THM] ready, Themes App %s", screen::kAppVersion);
}

// The cues the screen asked for, in the app's set. A cue the app has no sound for stays silent: the kit's
// stand-in tones aren't ours.
void App::play(const ui::Feedback &feedback, const InputFrame &input)
{
    for (audio::CueEvent event : feedback.cues)
    {
        const auto set = event.set == audio::SoundSet::count ? screen::theme().sounds : event.set;
        if (event.cue >= audio::Cue::count)
            continue;
        if (!sounds_.has_recording(event.cue, set))
        {
            if (!std::exchange(silent_[static_cast<std::size_t>(event.cue)], true))
                logger.line("[THM] no sound for cue %d", static_cast<int>(event.cue));
            continue;
        }
        if (event.cue == audio::Cue::focus && input.nav_repeat)
            event.gain *= kRepeatGain;
        sounds_.play(mixer_, set, event);
    }
}

void App::run()
{
    open();
    const std::int64_t first = sys::monotonic_us();
    std::int64_t frame_start = first;
    bool splash_hidden = false;
    PadSample samples[64];
    for (;;)
    {
        const std::int64_t now = sys::monotonic_us();
        const std::size_t count = pad_.read(samples);
        const InputFrame input =
            tracker_.update(std::span<const PadSample>(samples, count), static_cast<std::uint64_t>(now));
        const float dt = std::min(static_cast<float>(now - frame_start) / 1e6f, 0.05f);
        frame_start = now;

        const themes::Link::View view = link_.view();
        if (view.reach != logged_reach_)
        {
            logged_reach_ = view.reach;
            static const char *const names[] = {"checking", "not running", "too old", "ready"};
            logger.line("[THM] PS5 Themes: %s%s%s", names[static_cast<int>(view.reach)], view.snapshot ? " " : "",
                        view.snapshot ? view.snapshot->version.c_str() : "");
        }
        ui::Feedback feedback;
        screen_->update(view, input, dt, feedback);
        play(feedback, input);
        if (music_on_) // off: nothing decoded; it picks up where it stopped
            music_.pump(dt);
        draw(static_cast<float>(now - first) / 1e6f);
        if (!display_.swap())
        {
            sys::log("[THM] fatal: swap failed: %s", ps5::egl_error_name(display_.last_error()));
            sys::park();
        }
        if (!splash_hidden)
        {
            splash_hidden = true;
            logger.line("[THM] first frame, splash hidden %d", sys::hide_splash_screen() ? 1 : 0);
        }
    }
}

void App::draw(float time)
{
    scene_.clear();
    screen_->draw(scene_, time);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, display_.width(), display_.height());
    renderer_.begin();
    gfx::BackdropSpec backdrop = screen_->backdrop();
    backdrop.time = time;
    renderer_.backdrop(backdrop);
    renderer_.draw(scene_);
    renderer_.present(0, display_.width(), display_.height());
}

} // namespace

int main()
{
    sys::log("[THM] entry");
    // Static: the display, renderer and screen are big, and run() never returns. Closing is the system's (PS button).
    static App app;
    app.run();
}
