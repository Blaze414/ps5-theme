// PS5 Themes app - the screens drawn on the PC, to look at before a build goes to the console.
// SPDX-License-Identifier: GPL-3.0-or-later
//
//   shots <answers> <fonts> <out> [<sfx>]
//
// The app's own screen code (src/screen) on Mesa's software OpenGL (surfaceless EGL, llvmpipe), fed with the
// plugin's answers saved in <answers>: status.json, settings.out, access.out, storage.out, log.out, preview/<id> and
// icon/<iconid> (curl from the plugin; they hold the console's own icons and device names, so they stay outside the
// project). Anything else, and a picture <answers> lacks, is asked of a plugin at 127.0.0.1:8095 when one answers (the
// live preview's facts and pictures: run beside a test plugin). With SHOTS_LIVE set, only the live preview is drawn. The controller is played as a list of presses, so what is drawn is what those presses do, and each
// press prints the sounds it asked for. <sfx> is the built app's assets/audio/sfx: it is loaded as the console
// loads it, and every sound the app plays must be there.

#include "audio/cues.hpp"
#include "core/save_file.hpp"
#include "gfx/renderer.hpp"
#include "screen/font_bake.hpp"
#include "screen/screen.hpp"
#include "themes/plugin.hpp"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/glcorearb.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "third_party/stb/stb_image_write.h" // the kit's, beside its src

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>
#include <string>
#include <thread>
#include <vector>

using namespace hui;

namespace
{

bool gl_context()
{
    auto get_platform_display =
        reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(eglGetProcAddress("eglGetPlatformDisplayEXT"));
    EGLDisplay display = get_platform_display ? get_platform_display(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr)
                                              : eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLint major = 0, minor = 0;
    if (display == EGL_NO_DISPLAY || !eglInitialize(display, &major, &minor) || !eglBindAPI(EGL_OPENGL_API))
        return false;
    const EGLint attributes[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 5,
                                 EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
    EGLContext context = eglCreateContext(display, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attributes);
    return context != EGL_NO_CONTEXT && eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context);
}

std::string read(const std::string &path)
{
    std::string data;
    save::read_file(path, &data, 64u << 20);
    return data;
}

// "/api/theme/preview?id=snoopy&v=17" -> <answers>/preview/snoopy (its home screen picture stands in for kind=home,
// and preview/snoopy.cc for kind=cc); "/api/ui-icon?id=X" -> <answers>/icon/X (a theme's own: <answers>/theme-icon/X); "/api/asset?path=/a/b.png" ->
// <answers>/asset/b.png
std::string answer_file(const std::string &answers, const std::string &path)
{
    const auto id = [&](const char *prefix)
    {
        std::string rest = path.substr(std::string(prefix).size());
        return rest.substr(0, rest.find('&'));
    };
    if (path.rfind("/api/theme/preview?id=", 0) == 0)
        return answers + "/preview/" + id("/api/theme/preview?id=") +
               (path.find("&kind=cc") != std::string::npos ? ".cc" : "");
    if (path.rfind("/api/theme/ui-icon?", 0) == 0)
        return answers + "/theme-icon/" + path.substr(path.find("&icon=") + 6);
    if (path.rfind("/api/ui-icon?id=", 0) == 0)
        return answers + "/icon/" + id("/api/ui-icon?id=");
    if (path.rfind("/api/asset?path=", 0) == 0) // a console file: <answers>/asset/<its name>
    {
        const std::string file = id("/api/asset?path=");
        const std::size_t slash = file.rfind("%2F");
        return answers + "/asset/" + (slash == std::string::npos ? file : file.substr(slash + 3));
    }
    return {};
}

InputFrame press(Action action)
{
    InputFrame input;
    input.connected = true;
    input.pressed = action_bit(action);
    input.held = input.pressed;
    return input;
}

InputFrame move(Direction direction)
{
    InputFrame input;
    input.connected = true;
    input.nav = direction;
    return input;
}

} // namespace

int main(int argc, char **argv)
{
    if (argc != 4 && argc != 5)
    {
        std::fprintf(stderr, "usage: shots <answers> <fonts> <out> [<sfx>]\n");
        return 2;
    }
    const std::string answers = argv[1], font_dir = argv[2], out = argv[3];
    if (argc == 5)
    {
        audio::SoundBank bank;
        const audio::SoundBank::Stats stats = bank.load(argv[4]);
        std::printf("sounds: %d files, %d refused\n", stats.files, stats.rejected);
        bool all = stats.rejected == 0;
        for (const std::string &error : stats.errors)
            std::printf("  refused: %s\n", error.c_str());
        using audio::Cue;
        for (const Cue cue : {Cue::focus, Cue::select, Cue::back, Cue::tab, Cue::toggle, Cue::error, Cue::notify})
            if (!bank.has_recording(cue, screen::theme().sounds))
                std::printf("  missing: %s\n", audio::cue_name(cue)), all = false;
        if (!all)
            return 1;
    }
    if (!gl_context())
    {
        std::fprintf(stderr, "no surfaceless EGL OpenGL 4.5 context\n");
        return 1;
    }
    gfx::Renderer renderer;
    std::string regular_data, semibold_data;
    gfx::Font regular, semibold;
    if (!renderer.init() || !save::read_file(font_dir + "/inter-regular.huifont", &regular_data) ||
        !regular.load(regular_data) || !save::read_file(font_dir + "/inter-semibold.huifont", &semibold_data) ||
        !semibold.load(semibold_data))
    {
        std::fprintf(stderr, "renderer or fonts failed\n");
        return 1;
    }
    ui::Fonts fonts;
    ui::FontRef r{&regular, renderer.batch().create_font_texture(regular)};
    ui::FontRef s{&semibold, renderer.batch().create_font_texture(semibold)};
    // SHOTS_SST: a folder with the console's SST-Roman.otf and SST-Medium.otf, drawn as the app does on the console.
    std::string sst_regular_data, sst_semibold_data;
    gfx::Font sst_regular, sst_semibold;
    if (const char *sst = std::getenv("SHOTS_SST"))
    {
        const auto face = [&](const char *file, std::string &data, gfx::Font &f) {
            std::string otf;
            return save::read_file(std::string(sst) + "/" + file, &otf) &&
                   !(data = screen::bake_font(otf, screen::interface_codepoints())).empty() && f.load(data);
        };
        if (!face("SST-Roman.otf", sst_regular_data, sst_regular) || !face("SST-Medium.otf", sst_semibold_data, sst_semibold))
        {
            std::fprintf(stderr, "SHOTS_SST: SST-Roman.otf or SST-Medium.otf couldn't be baked\n");
            return 1;
        }
        sst_regular.add_fallback(&regular, r.texture);
        sst_semibold.add_fallback(&semibold, s.texture);
        r = {&sst_regular, renderer.batch().create_font_texture(sst_regular)};
        s = {&sst_semibold, renderer.batch().create_font_texture(sst_semibold)};
    }
    fonts.regular = fonts.mono = fonts.pixel = fonts.hand = fonts.serif = r;
    fonts.semibold = fonts.display = s;

    const int width = 1920, height = 1080;
    GLuint framebuffer = 0, colour = 0;
    glGenFramebuffers(1, &framebuffer);
    glGenRenderbuffers(1, &colour);
    glBindRenderbuffer(GL_RENDERBUFFER, colour);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, width, height);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, colour);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        return 1;

    // What the plugin said, as the link would have it.
    themes::Link::View view;
    view.reach = themes::Link::Reach::ready;
    auto status = themes::parse_status(read(answers + "/status.json"));
    if (!status)
    {
        std::fprintf(stderr, "%s/status.json is not the plugin's status\n", answers.c_str());
        return 1;
    }
    view.snapshot = std::make_shared<const themes::Snapshot>(*status);
    if (auto v = themes::parse_settings(read(answers + "/settings.out")))
        view.settings = std::make_shared<const themes::Settings>(*v);
    if (auto v = themes::parse_access(read(answers + "/access.out")))
        view.access = std::make_shared<const themes::Access>(*v);
    if (auto v = themes::parse_storage(read(answers + "/storage.out")))
        view.storage = std::make_shared<const themes::Storage>(*v);
    view.log = std::make_shared<const std::string>(read(answers + "/log.out"));
    // Software update: a release with both newer (as the plugin's /api/software answers).
    if (auto v = themes::parse_software(R"({"state":"available","busy":false,"checked":0,"automatic":true,)"
                                        R"("latest":"2.04","plugin_newer":true,"plugin_bytes":2471616,)"
                                        R"("app_latest":"1.4","app_newer":true,"app_bytes":11800000})"))
        view.software = std::make_shared<const themes::Software>(*v);
    // A session: opened, found the plugin, applied two themes, turned tips off, pressed one made for other firmware.
    const std::int64_t now = themes::now_ms();
    const std::string result = status->result, first = themes::first_sentence(result);
    view.activity = std::make_shared<const std::vector<themes::Entry>>(std::vector<themes::Entry>{
        {now - 14 * 60000, std::string("Themes App ") + screen::kAppVersion + " opened",
         "Everything it does is listed here, with what came of it, until it closes.", -1, false, false},
        {now - 14 * 60000 + 400, "Connected to PS5 Themes " + status->version,
         "On this console, at 127.0.0.1. No network is needed.", -1, false, false},
        {now - 11 * 60000, "Snoopy applied: 53 files checked on the console",
         "To see the new game and app icons on the home screen, put the console in rest mode and wake it.", 41400,
         false, false},
        {now - 6 * 60000, "Tips after applying: off", "", 120, false, false},
        {now - 4 * 60000, "Test Theme wasn't applied", "It was made for firmware 13.40; this console runs 13.42.",
         -1, false, true},
        {now - 2 * 60000, first, themes::after_first_sentence(result), 2100, false,
         false},
    });

    themes::Link link(1); // never started: what the presses ask for goes nowhere
    link.start_plugin = [] { return themes::Link::Launch{}; }; // (for its Try again)
    link.bundled_version = 203;
    screen::Screen::Hooks hooks;
    hooks.upload = [&](const gfx::ArtworkCache::Pixels &p)
    { return renderer.batch().create_texture(p.width, p.height, p.rgba.data()); };
    hooks.release = [](std::uint32_t texture) { glDeleteTextures(1, &texture); };
    hooks.fetch = [&](const std::string &path, int limit)
    {
        const std::string file = answer_file(answers, path);
        if (!file.empty() && access(file.c_str(), R_OK) == 0)
            return screen::decode_artwork(path, read(file), limit);
        const auto answer = themes::ask("GET", path, 12u << 20, 10000);
        return answer && answer->status == 200 ? screen::decode_artwork(path, answer->body, limit)
                                               : gfx::ArtworkCache::Pixels{};
    };
    hooks.font_texture = [&](const gfx::Font &font) { return renderer.batch().create_font_texture(font); };
    screen::Screen screen(fonts, link, hooks);
    gfx::DrawList list;
    float time = 0.0f;

    const auto frames = [&](const themes::Link::View &v, int count, const InputFrame &first_input,
                            const char *label = nullptr)
    {
        std::string heard;
        for (int i = 0; i < count; ++i)
        {
            ui::Feedback feedback;
            screen.update(v, i == 0 ? first_input : InputFrame{}, 1.0f / 60.0f, feedback);
            for (const audio::CueEvent &cue : feedback.cues)
            {
                char gain[32];
                std::snprintf(gain, sizeof(gain), " (pitch %.2f, gain %.2f)", cue.pitch, cue.gain);
                heard += std::string(" ") + audio::cue_name(cue.cue) + gain;
            }
            time += 1.0f / 60.0f;
            if (i % 8 == 0)
                std::this_thread::sleep_for(std::chrono::milliseconds(4)); // the cache's worker decodes meanwhile
        }
        if (label != nullptr)
            std::printf("  %-34s ->%s\n", label, heard.empty() ? " (silent)" : heard.c_str());
    };
    const auto shot = [&](const themes::Link::View &v, const char *name)
    {
        frames(v, 90, InputFrame{});
        list.clear();
        // SHOTS_AT=<seconds> draws every screen at that moment (the focus shine shows 1.1 s in every 5)
        const char *at = std::getenv("SHOTS_AT");
        screen.draw(list, at != nullptr ? std::strtof(at, nullptr) : time);
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glViewport(0, 0, width, height);
        renderer.begin();
        gfx::BackdropSpec backdrop = screen.backdrop();
        renderer.backdrop(backdrop);
        renderer.draw(list);
        renderer.present(framebuffer, width, height);
        std::vector<unsigned char> pixels(static_cast<std::size_t>(width * height * 4));
        glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        for (std::size_t i = 3; i < pixels.size(); i += 4)
            pixels[i] = 255;
        stbi_flip_vertically_on_write(1);
        const std::string path = out + "/" + name + ".png";
        if (!stbi_write_png(path.c_str(), width, height, 4, pixels.data(), width * 4))
            std::fprintf(stderr, "could not write %s\n", path.c_str());
        else
            std::printf("%s\n", path.c_str());
    };

    // Let the pictures and the console's icons arrive (the cache decodes on its own thread).
    for (int i = 0; i < 40; ++i)
        frames(view, 10, InputFrame{});

    if (std::getenv("SHOTS_LIVE") != nullptr)
    {
        // The last theme, its home screen and Control Center drawn by the app itself from the plugin's facts.
        for (int i = 0; i < 12; ++i)
            frames(view, 6, move(Direction::right));
        frames(view, 6, press(Action::north), "Triangle on the last theme");
        for (int i = 0; i < 60; ++i)
        {
            frames(view, 10, InputFrame{});
            std::this_thread::sleep_for(std::chrono::milliseconds(100)); // its thread reads and bakes meanwhile
        }
        frames(view, 6, press(Action::page_prev), "L1 at the home screen: its labels again"); // (they left meanwhile)
        frames(view, 20, InputFrame{});
        shot(view, "19-live-home");
        frames(view, 200, InputFrame{});
        shot(view, "20-live-home-alone");
        frames(view, 6, press(Action::page_next), "R1 to the Control Center");
        for (int i = 0; i < 20; ++i)
        {
            frames(view, 10, InputFrame{});
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        frames(view, 200, InputFrame{});
        shot(view, "21-live-cc-alone");
        return 0;
    }
    shot(view, "1-themes");
    // The preview: drawn, then alone once its labels leave; the Control Center from a plugin before 2.02, then from
    // one that hasn't drawn it yet.
    frames(view, 6, press(Action::north), "Triangle on a theme");
    frames(view, 20, InputFrame{});
    shot(view, "13-preview-home");
    frames(view, 200, InputFrame{});
    shot(view, "14-preview-home-alone");
    frames(view, 6, press(Action::page_prev), "L1 at the home screen");
    frames(view, 6, press(Action::page_next), "R1 to the Control Center");
    frames(view, 20, InputFrame{});
    shot(view, "15-preview-cc-old-plugin");
    themes::Link::View newer = view;
    {
        themes::Snapshot s = *status;
        s.version = "2.02";
        newer.snapshot = std::make_shared<const themes::Snapshot>(s);
    }
    frames(newer, 20, InputFrame{});
    shot(newer, "16-preview-cc-not-drawn");
    themes::Link::View drawn = newer; // ... and once it has, its labels over the picture's own row of icons
    {
        themes::Snapshot s = *newer.snapshot;
        for (themes::Theme &t : s.themes)
            t.cc_time = t.home_time;
        drawn.snapshot = std::make_shared<const themes::Snapshot>(s);
    }
    frames(drawn, 20, InputFrame{});
    shot(drawn, "17-preview-cc");
    frames(drawn, 200, InputFrame{});
    shot(drawn, "18-preview-cc-alone");
    frames(drawn, 6, press(Action::confirm), "Cross in the preview");
    frames(drawn, 6, press(Action::back), "Circle out of the preview");
    frames(view, 30, InputFrame{});
    frames(view, 6, move(Direction::right), "right at the last theme");
    for (int i = 0; i < 12; ++i)
        frames(view, 6, move(Direction::left), i == 0 ? "left" : nullptr);
    frames(view, 6, move(Direction::left), "left at No theme");
    frames(view, 6, press(Action::back), "Circle on Themes");
    frames(view, 6, press(Action::page_prev), "L1 on the first page");
    shot(view, "2-themes-none");
    frames(view, 6, press(Action::north), "Triangle on No theme");
    for (int i = 0; i < 4; ++i)
        frames(view, 6, move(Direction::right));
    themes::Link::View applying = view;
    {
        themes::Snapshot s = *status;
        s.applying = "snoopy";
        s.percent = 42;
        s.step = "Checking the icons";
        applying.snapshot = std::make_shared<const themes::Snapshot>(s);
        applying.applying = true;
    }
    shot(applying, "3-themes-applying");
    {
        themes::Link::View failed = view;
        failed.notice = "The theme's font couldn't be added to the home screen: the console has too little free space for "
                        "the copy it needs, so the theme was left as it was before. Free some space, then apply it again.";
        failed.notice_id = view.notice_id + 1;
        shot(failed, "4-themes-failed");
        frames(failed, 500, InputFrame{}, "the timed notice ends: the failure stays");
        shot(failed, "5-themes-failed-later");
        frames(failed, 6, press(Action::west), "Square: dismissed");
        shot(failed, "6-themes-dismissed");
    }
    frames(view, 6, press(Action::page_next), "R1 to Settings");
    shot(view, "6-settings-notifications");
    frames(view, 6, press(Action::confirm), "Cross on Notifications");
    shot(view, "7-settings-notifications-in");
    frames(view, 6, press(Action::confirm), "Cross on a switch");
    frames(view, 6, press(Action::back), "Circle out of the pane");
    frames(view, 6, move(Direction::down));
    shot(view, "24-settings-sound");
    frames(view, 6, move(Direction::right), "right into Sound");
    frames(view, 6, press(Action::confirm), "Cross on Background Music");
    shot(view, "25-settings-sound-off");
    frames(view, 6, move(Direction::left), "left out of the pane");
    frames(view, 6, move(Direction::down));
    frames(view, 6, move(Direction::right), "right into Devices");
    frames(view, 6, move(Direction::left), "left out of the pane");
    frames(view, 6, move(Direction::right));
    shot(view, "8-settings-devices");
    frames(view, 6, move(Direction::down), "down to the chosen mode");
    frames(view, 6, press(Action::confirm), "Cross on the chosen mode");
    frames(view, 6, move(Direction::down), "down");
    frames(view, 6, press(Action::confirm), "Cross on Only this console");
    frames(view, 6, press(Action::back));
    frames(view, 6, move(Direction::down));
    shot(view, "9-settings-storage");
    frames(view, 6, press(Action::confirm), "Cross on Storage (no action)");
    frames(view, 6, move(Direction::down));
    frames(view, 6, press(Action::confirm), "Cross on Log");
    frames(view, 6, move(Direction::down), "down in the log");
    frames(view, 6, press(Action::back), "Circle out of the log");
    shot(view, "10-settings-log");
    frames(view, 6, move(Direction::down));
    shot(view, "22-settings-software");
    frames(view, 6, press(Action::confirm), "Cross on Software update");
    frames(view, 6, move(Direction::down), "down to Install");
    frames(view, 6, press(Action::confirm), "Cross on Install (asks again)");
    shot(view, "23-settings-software-install");
    frames(view, 6, press(Action::back), "Circle out of the pane");
    frames(view, 6, move(Direction::down));
    shot(view, "11-settings-about");
    frames(view, 6, move(Direction::down), "down at the last section");
    frames(view, 6, press(Action::page_next), "R1 on the last page");
    frames(view, 6, press(Action::back), "Circle on Settings");
    InputFrame held = move(Direction::left);
    held.nav_repeat = true;
    for (int i = 0; i < 12; ++i)
        frames(view, 6, held);
    frames(view, 6, held, "left at No theme, held");
    themes::Link::View gone;
    gone.reach = themes::Link::Reach::unreachable;
    gone.activity = view.activity;
    shot(gone, "12-not-running");
    gone.start = themes::Link::Start::starting;
    shot(gone, "19-starting");
    gone.start = themes::Link::Start::failed;
    gone.start_problem = "The jailbreak's payload loader isn't running on this console. Start it (etaHEN, for one), "
                         "then try again.";
    shot(gone, "20-start-failed");
    gone.start = themes::Link::Start::stopped;
    shot(gone, "21-stopped");
    return 0;
}
