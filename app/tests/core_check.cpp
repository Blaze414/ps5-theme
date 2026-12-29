// PS5 Themes app - host checks of the parts that don't need the console: the JSON reader, the status, the HTTP
// exchange with the plugin (against a stand-in server on this computer's 127.0.0.1) and the thread that polls it.
// SPDX-License-Identifier: GPL-3.0-or-later
//
//   c++ -std=c++20 -fsanitize=address,undefined -Isrc src/themes/*.cpp tests/core_check.cpp -o /tmp/c && /tmp/c

#include "themes/home.hpp"
#include "themes/json.hpp"
#include "themes/link.hpp"
#include "themes/outline.hpp"
#include "themes/picture.hpp"
#include "themes/plugin.hpp"
#include "themes/qr.hpp"
#include "themes/sqlite.hpp"
#include "themes/starter.hpp"
#include "themes/svg.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace themes;

static int failures = 0;
#define CHECK(x)                                                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(x))                                                                                                      \
        {                                                                                                              \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x);                                                   \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

// ---- a stand-in for the plugin's web server ----

struct Server
{
    // Given the request (line and headers), returns the raw bytes to send; "" sends nothing and holds the
    // connection open for `hold_ms`.
    std::function<std::string(const std::string &)> answer;
    int hold_ms = 0;
    int port = 0;
    int fd = -1;
    std::atomic<bool> stop{false};
    std::thread thread;
    std::mutex lock;
    std::vector<std::string> requests;

    explicit Server(std::function<std::string(const std::string &)> a) : answer(std::move(a))
    {
        fd = socket(AF_INET, SOCK_STREAM, 0);
        int one = 1;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        sockaddr_in at{};
        at.sin_family = AF_INET;
        at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bind(fd, reinterpret_cast<sockaddr *>(&at), sizeof(at));
        socklen_t n = sizeof(at);
        getsockname(fd, reinterpret_cast<sockaddr *>(&at), &n);
        port = ntohs(at.sin_port);
        listen(fd, 16);
        thread = std::thread([this] { serve(); });
    }

    void serve()
    {
        for (;;)
        {
            const int c = accept(fd, nullptr, nullptr);
            if (c < 0 || stop)
            {
                if (c >= 0)
                    close(c);
                return;
            }
            std::string request;
            char buf[4096];
            while (request.find("\r\n\r\n") == std::string::npos)
            {
                const ssize_t n = recv(c, buf, sizeof(buf), 0);
                if (n <= 0)
                    break;
                request.append(buf, static_cast<std::size_t>(n));
            }
            {
                std::lock_guard g(lock);
                requests.push_back(request);
            }
            const std::string out = answer(request);
            if (out.empty())
                std::this_thread::sleep_for(std::chrono::milliseconds(hold_ms));
            else
                send(c, out.data(), out.size(), 0);
            close(c);
        }
    }

    ~Server()
    {
        stop = true;
        const int k = socket(AF_INET, SOCK_STREAM, 0); // wakes accept()
        sockaddr_in at{};
        at.sin_family = AF_INET;
        at.sin_port = htons(static_cast<unsigned short>(port));
        at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        connect(k, reinterpret_cast<sockaddr *>(&at), sizeof(at));
        close(k);
        thread.join();
        close(fd);
    }
};

static std::string http(int status, const std::string &body)
{
    return "HTTP/1.1 " + std::to_string(status) + " X\r\nContent-Type: application/json\r\nContent-Length: " +
           std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
}

static std::string status_json(const std::string &version, const std::string &applied, const std::string &applying,
                               int percent, const std::string &result)
{
    return "{\"version\":\"" + version + "\",\"fw\":\"13.42\",\"ip\":\"\",\"active\":\"" + applied +
           "\",\"applied\":\"" + applied + "\",\"applying\":\"" + applying + "\",\"progress\":" +
           (percent < 0 ? std::string("null") : "{\"percent\":" + std::to_string(percent) + ",\"text\":\"Copying\"}") +
           ",\"result\":\"" + result + "\",\"titles\":\"1\",\"maxFolders\":40,\"room\":1000,\"themes\":["
           "{\"id\":\"night\",\"name\":\"Night\",\"fw\":\"13.42\",\"compatible\":true,\"files\":3,\"preview\":[\"a\"],"
           "\"music\":0,\"musicSequence\":[1],\"cover\":\"home\",\"coverTime\":17,\"homeTime\":17,\"ccTime\":18,"
           "\"unsaved\":false},"
           "{\"id\":\"old\",\"name\":\"\\u00c9t\\u00e9 old\",\"fw\":\"13.40\",\"compatible\":false,\"files\":1,"
           "\"preview\":[],\"cover\":\"\",\"coverTime\":0,\"homeTime\":0,\"unsaved\":true},"
           "{\"id\":\"aqua\",\"name\":\"aqua\",\"compatible\":true,\"cover\":\"background\",\"coverTime\":5}]}";
}

template <typename F> static bool eventually(F f, int ms = 4000)
{
    for (int i = 0; i < ms / 20; ++i)
    {
        if (f())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return f();
}

// ---- checks ----

static void json_checks()
{
    using json::parse;
    using T = json::Value::Type;
    auto v = parse(R"( {"a":1,"b":[true,false,null],"c":"x\"y\\z\/\n","d":{"e":-2.5e2},"f":0} )");
    CHECK(v && v->type == T::object);
    CHECK(v && v->integer("a", 0) == 1 && v->get("b")->items.size() == 3 && v->get("b")->items[2].type == T::null);
    CHECK(v && v->text("c") == "x\"y\\z/\n");
    CHECK(v && v->get("d")->get("e")->number == -250.0 && v->integer("f", 9) == 0);
    CHECK(v && v->text("missing", "fb") == "fb" && v->integer("c", 7) == 7 && v->flag("a", true));
    // \u escapes, a surrogate pair to 4 UTF-8 bytes
    auto u = parse(R"("\u00e9\u20ac\ud83d\ude00")");
    CHECK(u && u->string == "\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80");
    // malformed
    for (const char *bad : {"", " ", "{", "[1,]", "{\"a\" 1}", "{\"a\":1,}", "01", "1.", "-", "1e", "tru", "nul",
                            "\"abc", "\"a\nb\"", "\"\\x\"", "\"\\ud800\"", "\"\\udc00\"", "\"\\ud800\\u0041\"",
                            "\"\\u12\"", "{} x", "[1] [2]", "{1:2}"})
        CHECK(!parse(bad));
    // depth: 32 levels are read, 33 refused
    CHECK(parse(std::string(32, '[') + std::string(32, ']')));
    CHECK(!parse(std::string(33, '[') + std::string(33, ']')));
    CHECK(!parse(std::string(100000, '[')));
    auto e = parse("[1e400, -0, 0.125, 12345678901]");
    CHECK(e && e->items[2].number == 0.125 && e->items[3].number == 12345678901.0);
}

static void status_checks()
{
    CHECK(version_number("2.01") == 201 && version_number("10.00") == 1000 && version_number("0.09") == 9);
    for (const char *bad : {"", "2", "2.1", "2.001", ".01", "a.01", "2.0a", "1234.00", "2,01"})
        CHECK(version_number(bad) == -1);

    auto s = parse_status(status_json("2.01", "night", "", -1, "Theme applied: Night"));
    CHECK(s.has_value());
    if (s)
    {
        CHECK(s->version == "2.01" && s->firmware == "13.42" && s->address.empty() && s->applied == "night");
        CHECK(s->percent == -1 && s->result == "Theme applied: Night");
        CHECK(s->themes.size() == 3);
        // by name, case aside: aqua, Night, Été old (É is past ASCII)
        CHECK(s->themes[0].id == "aqua" && s->themes[1].id == "night" && s->themes[2].id == "old");
        CHECK(s->themes[1].has_cover && s->themes[1].cover_time == 17 && s->themes[1].compatible);
        CHECK(!s->themes[2].has_cover && !s->themes[2].compatible && s->themes[2].name == "\xc3\x89t\xc3\xa9 old");
        CHECK(s->themes[2].firmware == "13.40" && s->themes[0].firmware.empty());
        CHECK(s->themes[1].home_time == 17 && s->themes[1].cc_time == 18 && s->themes[2].cc_time == 0);
        CHECK(scene_path(s->themes[1], false) == "/api/theme/preview?id=night&kind=home&v=17");
        CHECK(scene_path(s->themes[1], true) == "/api/theme/preview?id=night&kind=cc&v=18");
        CHECK(scene_path(s->themes[2], false).empty() && scene_path(s->themes[0], true).empty()); // not drawn yet
    }
    auto p = parse_status(status_json("2.01", "", "night", 140, ""));
    CHECK(p && p->percent == 100 && p->step == "Copying" && p->applying == "night");
    CHECK(!parse_status("{\"fw\":\"13.42\"}"));          // no version: not the plugin's status
    CHECK(!parse_status("[]") && !parse_status("<html>"));
    auto nameless = parse_status(R"({"version":"2.01","themes":[{"id":"x","name":""},{"name":"no id"},7]})");
    CHECK(nameless && nameless->themes.size() == 1 && nameless->themes[0].name == "x");
    // the console's Appearance, when the plugin knows it; none before
    auto looked = parse_status(R"({"version":"2.03","look":"ps2"})");
    CHECK(looked && looked->look == "ps2" && s && s->look.empty());

    CHECK(error_text(R"({"error":"no such theme"})", "fb") == "No such theme.");
    CHECK(error_text(R"({"error":"Done."})", "fb") == "Done.");
    CHECK(error_text("not json", "fb") == "fb" && error_text(R"({"error":""})", "fb") == "fb");
    CHECK(query_value("a b/ü&=") == "a%20b%2F%C3%BC%26%3D");
    Theme t;
    t.id = "my theme";
    t.cover_time = 42;
    CHECK(cover_path(t) == "/api/theme/preview?id=my%20theme&v=42");
    t.id = "a&kind=cc";
    t.home_time = 5;
    CHECK(!is_scene_path(cover_path(t)) && is_scene_path(scene_path(t, false)));   // a card's picture, a full screen one
}
static void picture_checks()
{
    using picture::fit_width;
    const auto at = [](const std::vector<std::uint8_t> &px, int w, int x, int y, int c) { return px[(y * w + x) * 4 + c]; };
    // 4 x 2, two black columns then two white: 2 x 1, one of each
    std::vector<std::uint8_t> px;
    for (int i = 0; i < 8; ++i)
        for (int c = 0; c < 4; ++c)
            px.push_back(c == 3 ? 255 : (i % 4 >= 2 ? 255 : 0));
    int w = 4, h = 2;
    px = fit_width(px.data(), w, h, 2);
    CHECK(w == 2 && h == 1 && px.size() == 8 && at(px, w, 0, 0, 0) == 0 && at(px, w, 1, 0, 1) == 255 && px[3] == 255);
    // 3 x 3 to 2 x 2 (1920 to 1280): the first pixel is the top left one, half of its two neighbours and a quarter of
    // the next diagonally, out of 2.25
    px.assign(36, 255);
    const std::uint8_t grey[9] = {90, 0, 0, 180, 0, 0, 0, 0, 0};   // (0,0) 90, (1,0) 0, (0,1) 180
    for (int i = 0; i < 9; ++i)
        px[i * 4] = grey[i];
    w = 3, h = 3;
    px = fit_width(px.data(), w, h, 2);
    CHECK(w == 2 && h == 2 && at(px, w, 0, 0, 0) == 80 && at(px, w, 1, 1, 0) == 0);   // (90 + 0.5 * 180) / 2.25
    // colour weighted by opacity: a see-through red beside an opaque blue makes a half see-through blue
    px = {255, 0, 0, 0, 0, 0, 255, 255};
    w = 2, h = 1;
    px = fit_width(px.data(), w, h, 1);
    CHECK(w == 1 && h == 1 && px[0] == 0 && px[2] == 255 && px[3] == 128);
    // narrow enough already, or no width asked for: a copy as it is
    px.assign(16, 7);
    w = 2, h = 2;
    px = fit_width(px.data(), w, h, 2);
    CHECK(w == 2 && h == 2 && px.size() == 16 && px[15] == 7);
    px = fit_width(px.data(), w, h, 0);
    CHECK(w == 2 && px.size() == 16);

    // Sony's Settings picture, made up: a light from the top left over a gradient, with a list over it as Sony
    // draws it at this size (rows 50 apart: lettered words, a hairline between rows, a focus box over the second).
    // Wiped, the light is back to within a few levels.
    w = 1000, h = 562;
    std::vector<float> clean(static_cast<std::size_t>(w) * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            clean[y * w + x] = 30.0f + 40.0f * y / h +
                               60.0f * std::exp(-((x - 150.0f) * (x - 150.0f) + (y - 40.0f) * (y - 40.0f)) / 28800.0f);
    std::vector<float> shown = clean;
    for (int row = 75; row < h - 8; row += 50)
    {
        for (int y = row - 5; y <= row + 5; ++y) // words: letters 3 px wide, 3 apart
            for (int x = 100; x < 300 + row / 2; ++x)
                if (x % 6 < 3)
                    shown[y * w + x] = 255.0f;
        if (row + 25 < h)
            for (int x = 80; x < 920; ++x) // the hairline under the row
                shown[(row + 25) * w + x] += 8.0f;
    }
    for (int x = 78; x < 922; ++x) // the focus box over the second row: lit top edge, fill, faint bottom edge
    {
        shown[101 * w + x] = shown[102 * w + x] = 230.0f;
        for (int y = 103; y < 148; ++y)
            shown[y * w + x] = std::min(255.0f, shown[y * w + x] + 20.0f);
        shown[148 * w + x] += 26.0f;
    }
    px.assign(static_cast<std::size_t>(w) * h * 4, 255);
    for (std::size_t i = 0; i < shown.size(); ++i)
        px[i * 4] = px[i * 4 + 1] = px[i * 4 + 2] = static_cast<std::uint8_t>(std::lround(shown[i]));
    picture::settings_background(w, h, px);
    double total = 0.0, worst = 0.0;
    for (std::size_t i = 0; i < clean.size(); ++i)
    {
        const double off = std::abs(px[i * 4] - clean[i]);
        total += off, worst = std::max(worst, off);
    }
    CHECK(total / clean.size() < 1.0 && worst < 8.0 && px[3] == 255);
}

static void ask_checks()
{
    {
        Server srv([](const std::string &) { return http(200, "{\"ok\":true}"); });
        auto a = ask("POST", "/api/apply?id=x", 1024, 2000, srv.port);
        CHECK(a && a->status == 200 && a->body == "{\"ok\":true}");
        std::lock_guard g(srv.lock);
        CHECK(srv.requests.size() == 1 && srv.requests[0].rfind("POST /api/apply?id=x HTTP/1.1\r\n", 0) == 0);
        CHECK(srv.requests[0].find("\r\nHost: 127.0.0.1:" + std::to_string(srv.port) + "\r\n") != std::string::npos);
        CHECK(srv.requests[0].find("\r\nX-PS5-Theme: 1\r\n") != std::string::npos);
    }
    {
        Server srv([](const std::string &) { return http(404, "{\"error\":\"no such theme\"}"); });
        auto a = ask("GET", "/x", 1024, 2000, srv.port);
        CHECK(a && a->status == 404 && error_text(a->body, "") == "No such theme.");
    }
    { // cut short: says 100 bytes, sends 5
        Server srv([](const std::string &) { return std::string("HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\nhello"); });
        CHECK(!ask("GET", "/", 1024, 2000, srv.port));
    }
    { // longer than asked for
        Server srv([](const std::string &) { return http(200, std::string(5000, 'x')); });
        CHECK(!ask("GET", "/", 4000, 2000, srv.port));
        CHECK(ask("GET", "/", 5000, 2000, srv.port));
    }
    { // not HTTP, and a broken length
        Server srv([](const std::string &r) {
            return r.find("/a") != std::string::npos ? std::string("SSH-2.0\r\n\r\n")
                                                     : std::string("HTTP/1.1 200 OK\r\nContent-Length: 1x\r\n\r\n1");
        });
        CHECK(!ask("GET", "/a", 1024, 2000, srv.port));
        CHECK(!ask("GET", "/b", 1024, 2000, srv.port));
    }
    { // no length: the body runs to the close
        Server srv([](const std::string &) { return std::string("HTTP/1.0 200 OK\r\n\r\nabc"); });
        auto a = ask("GET", "/", 1024, 2000, srv.port);
        CHECK(a && a->body == "abc");
    }
    { // nothing answers in time
        Server srv([](const std::string &) { return std::string(); });
        srv.hold_ms = 1500;
        const auto t0 = std::chrono::steady_clock::now();
        CHECK(!ask("GET", "/", 1024, 300, srv.port));
        CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(1200));
    }
    { // nothing listens
        int port;
        {
            Server srv([](const std::string &) { return std::string(); });
            port = srv.port;
        }
        CHECK(!ask("GET", "/", 1024, 500, port));
    }
}

static void page_checks()
{
    auto st = parse_settings(R"({"starts":true,"tips":false,"progress":true,"odd":3})");
    CHECK(st && st->values.size() == 3 && st->on("tips") == 0 && st->on("starts") == 1 && st->on("odd") == -1);
    CHECK(!parse_settings("[]"));

    auto a = parse_access(R"({"mode":"paired","here":"console","allowed":true,"devices":[)"
                          R"({"id":"0a1b2c3d","added":10,"seen":20,"addr":"10.0.0.2","name":"Phone","thisOne":false},)"
                          R"({"name":"no id"}]})");
    CHECK(a && a->mode == "paired" && a->devices.size() == 1 && a->devices[0].name == "Phone" && a->devices[0].seen == 20);
    CHECK(!parse_access(R"({"mode":"everyone"})")); // not one of the three
    auto closed = parse_access(R"({"mode":"console","here":"device","allowed":false})");
    CHECK(closed && closed->devices.empty());

    auto sto = parse_storage(R"({"firmware":"13.42","themes":1550999142,"copies":2321633760,"ready":2133705561,)"
                             R"("other":5,"logs":1762502,"room":-1,"otherFirmware":["13.40",7]})");
    CHECK(sto && sto->themes == 1550999142 && sto->room == -1 && sto->other_firmware.size() == 1);
    CHECK(!parse_storage("{}"));

    auto sw = parse_software(R"({"running":"2.03","state":"available","busy":false,"checked":1797406658,)"
                             R"("automatic":true,"latest":"2.04","plugin_newer":true,"plugin_bytes":2471616,)"
                             R"("app_latest":"1.4","app_newer":true,"app_bytes":9000000,"downloading":null,)"
                             R"("done":0,"total":0,"error":null})");
    CHECK(sw && sw->state == "available" && sw->plugin_newer && sw->app_newer && sw->latest == "2.04" &&
          sw->app_latest == "1.4" && sw->app_bytes == 9000000 && sw->downloading.empty() && sw->error.empty());
    auto none = parse_software(R"({"state":"idle","busy":false,"latest":null,"app_latest":null})");
    CHECK(none && none->latest.empty() && !none->plugin_newer && none->automatic);
    CHECK(!parse_software("{}") && !parse_software("[]"));

    CHECK(size_text(0) == "None" && size_text(999'999) == "Under 1 MB" && size_text(1'762'502) == "2 MB");
    CHECK(size_text(1'550'999'142) == "1.6 GB" && size_text(1'960'000'000) == "2.0 GB");
    CHECK(size_text(22'315'073'536) == "22 GB" && size_text(999'600'000) == "1000 MB");

    CHECK(first_sentence("Yakuza 0 applied: 133 files checked. To see the icons, rest.") ==
          "Yakuza 0 applied: 133 files checked");
    CHECK(after_first_sentence("Yakuza 0 applied: 133 files checked. To see the icons, rest.") ==
          "To see the icons, rest.");
    CHECK(first_sentence("Made for 13.40, not 13.42. Try another.") == "Made for 13.40, not 13.42");
    CHECK(first_sentence("One sentence.") == "One sentence" && after_first_sentence("One sentence.").empty());
    CHECK(first_sentence("No full stop") == "No full stop" && first_sentence("") == "");
}

// Writes each code as a PGM (4 modules of quiet zone, 6 pixels a module) into `dir`, with the text beside it, for
// build.sh to read back with zbarimg.
static void qr_checks(const char *dir)
{
    const std::vector<std::string> texts = {
        "http://192.168.1.20:8095/#/edit/snoopy",
        "http://192.168.1.20:8095/#/library/new",
        "http://10.0.0.5:8095/#/edit/playstation-30th-anniversary",
        "http://172.16.254.199:8095/#/edit/" + std::string(150, 'k'), // version 10
        std::string(213, 'y'),                                         // the most version 10 holds
    };
    for (std::size_t i = 0; i < texts.size(); ++i)
    {
        auto code = qr::encode(texts[i]);
        CHECK(code.has_value());
        if (!code)
            continue;
        const int n = code->size;
        CHECK(n >= 21 && n <= 57 && (n - 17) % 4 == 0 && code->dark.size() == static_cast<std::size_t>(n * n));
        // finder corners dark, their separators light, the timing line alternating, the dark module
        CHECK(code->at(0, 0) && code->at(n - 1, 0) && code->at(0, n - 1) && !code->at(7, 7) && !code->at(n - 8, 7));
        for (int k = 8; k < n - 8; ++k)
            CHECK(code->at(k, 6) == (k % 2 == 0) && code->at(6, k) == (k % 2 == 0));
        CHECK(code->at(8, n - 8));
        if (dir == nullptr)
            continue;
        const int q = 4, s = 6, w = (n + 2 * q) * s;
        const std::string base = std::string(dir) + "/qr" + std::to_string(i);
        if (FILE *f = std::fopen((base + ".pgm").c_str(), "wb"))
        {
            std::fprintf(f, "P5 %d %d 255\n", w, w);
            for (int y = 0; y < w; ++y)
                for (int x = 0; x < w; ++x)
                {
                    const int mx = x / s - q, my = y / s - q;
                    std::fputc(mx >= 0 && my >= 0 && mx < n && my < n && code->at(mx, my) ? 0 : 255, f);
                }
            std::fclose(f);
        }
        if (FILE *f = std::fopen((base + ".txt").c_str(), "wb"))
        {
            std::fputs(texts[i].c_str(), f);
            std::fclose(f);
        }
    }
    CHECK(!qr::encode(std::string(214, 'z')));
    auto one = qr::encode("A");
    CHECK(one && one->size == 21);
}

static void svg_checks()
{
    // a theme's own icon: the PNG inside its SVG, only whole and only a PNG
    const std::string icon = R"(<svg viewBox="0 0 64 64"><image width="64" xlink:href="data:image/png;base64,)";
    CHECK(svg::embedded_png(icon + "iVBORw0KGgoAAAAN\"/></svg>") == std::string("\x89PNG\r\n\x1a\n\0\0\0\x0d", 12));
    CHECK(!svg::embedded_png(icon + "iVBORw0KGgoAAAAN"));       // cut off
    CHECK(!svg::embedded_png(icon + "iVBOR w0KGgo\"/></svg>")); // not base64
    CHECK(!svg::embedded_png(icon + "R0lGODlhAQABAAAA\"/>"));   // not a PNG
    CHECK(!svg::embedded_png(R"(<svg viewBox="0 0 8 8"><path d="M0 0"/></svg>)"));
    const auto pixel = [](const svg::Image &img, int x, int y, int c) { return img.rgba[(y * img.width + x) * 4 + c]; };
    // a square with a square hole (even-odd), half transparent, inside a group that sets the rule
    auto a = svg::rasterize(R"(<?xml version="1.0"?><!-- c --><svg viewBox="0 0 64 64"><title>t</title>)"
                            R"(<g fill-rule="evenodd" stroke="none"><path fill="#FF0000" fill-opacity="0.5" )"
                            R"(d="M8,8 L56,8 L56,56 L8,56 Z M24,24 L40,24 L40,40 L24,40 Z"></path></g></svg>)",
                            64);
    CHECK(a && a->width == 64);
    if (a)
    {
        CHECK(pixel(*a, 12, 12, 0) == 255 && pixel(*a, 12, 12, 1) == 0 && pixel(*a, 12, 12, 3) == 128);
        CHECK(pixel(*a, 32, 32, 3) == 0 && pixel(*a, 2, 2, 3) == 0); // the hole and the outside
    }
    // the same with nonzero fills the hole (both rings turn the same way)
    auto b = svg::rasterize(R"(<svg viewBox="0 0 64 64"><path fill="#0f0" fill-rule="nonzero" )"
                            R"(d="M8,8 L56,8 L56,56 L8,56 Z M24,24 L40,24 L40,40 L24,40 Z"/></svg>)",
                            32);
    CHECK(b && pixel(*b, 16, 16, 1) == 255 && pixel(*b, 16, 16, 3) == 255);
    // a circle and a polygon, half a pixel of edge in between
    auto c = svg::rasterize(R"(<svg viewBox="0 0 10 10"><circle fill="#ffffff" cx="5" cy="5" r="4"></circle>)"
                            R"(<polygon fill="#000" points="4 4 6 4 6 6 4 6"></polygon></svg>)",
                            10);
    CHECK(c && pixel(*c, 5, 5, 0) == 0 && pixel(*c, 5, 5, 3) == 255 && pixel(*c, 2, 5, 0) == 255 &&
          pixel(*c, 0, 0, 3) == 0);
    // a curve: the quarter circle's inside is covered, its outside corner is not
    auto d = svg::rasterize(R"(<svg viewBox="0 0 8 8"><path d="M0,0 L8,0 C8,4.4 4.4,8 0,8 Z"/></svg>)", 8);
    CHECK(d && pixel(*d, 1, 1, 3) == 255 && pixel(*d, 7, 7, 3) == 0);
    // relative, horizontal and vertical lines and a group moved by translate(): the same square as absolute ones
    const auto square = svg::rasterize(R"(<svg viewBox="0 0 8 8"><path d="M2,2 L6,2 L6,6 L2,6 Z"/></svg>)", 8);
    for (const char *same : {R"(<svg viewBox="0 0 8 8"><path d="m2 2l4 0l0 4l-4 0z"/></svg>)",
                             R"(<svg viewBox="0 0 8 8"><path d="M2 2h4v4H2z"/></svg>)",
                             R"x(<svg viewBox="0 0 8 8"><g transform="translate(1, 1)"><path d="M1 1h4v4h-4z"/></g></svg>)x",
                             R"x(<svg viewBox="0 0 8 8"><path transform="translate(2)" d="M0 2h4v4h-4z"/></svg>)x"})
    {
        const auto other = svg::rasterize(same, 8);
        CHECK(square && other && other->rgba == square->rgba);
    }
    // a named colour, as iconid_list_history has
    const auto white = svg::rasterize(R"(<svg viewBox="0 0 8 8" fill="none"><path fill="white" d="M2 2h4v4H2z"/></svg>)", 8);
    CHECK(white && pixel(*white, 3, 3, 0) == 255 && pixel(*white, 3, 3, 3) == 255 && pixel(*white, 0, 0, 3) == 0);
    // a smooth curve mirrors the last control point: two halves of a symmetric bump cover the same as one curve each
    const auto one = svg::rasterize(R"(<svg viewBox="0 0 8 8"><path d="M0,8 C0,0 4,0 4,4 C4,8 8,0 8,8 Z"/></svg>)", 8);
    const auto smooth = svg::rasterize(R"(<svg viewBox="0 0 8 8"><path d="M0,8 C0,0 4,0 4,4 S8,0 8,8 Z"/></svg>)", 8);
    CHECK(one && smooth && one->rgba == smooth->rgba);
    // what it can't draw faithfully, it refuses
    for (const char *bad : {
             R"(<svg viewBox="0 0 8 8"><rect width="8" height="8"/></svg>)",
             R"x(<svg viewBox="0 0 8 8"><g transform="rotate(45)"><path d="M0,0 L8,0 L8,8 Z"/></g></svg>)x",
             R"(<svg viewBox="0 0 8 8"><path stroke="#fff" d="M0,0 L8,0 L8,8 Z"/></svg>)",
             R"(<svg viewBox="0 0 8 8"><path d="M0,0 A4,4 0 0 1 8,8 Z"/></svg>)",
             R"x(<svg viewBox="0 0 8 8"><g transform="translate(1,1) scale(2)"><path d="M0,0 L8,0 L8,8 Z"/></g></svg>)x",
             R"(<svg viewBox="0 0 8 8"><path d="l8,0 l0,8 z"/></svg>)",
             R"x(<svg viewBox="0 0 8 8"><path fill="url(#g)" d="M0,0 L8,0 L8,8 Z"/></svg>)x",
             R"(<svg width="8"><path d="M0,0 L8,0 L8,8 Z"/></svg>)",
             R"(<svg viewBox="0 0 8 8"><path d="M0,0 L8"/></svg>)",
             R"(<svg viewBox="0 0 8 8"></svg>)",
             "not svg at all",
         })
        CHECK(!svg::rasterize(bad, 16));
}

static void link_checks()
{
    { // not running
        int port;
        {
            Server srv([](const std::string &) { return std::string(); });
            port = srv.port;
        }
        Link link(port);
        CHECK(link.view().reach == Link::Reach::checking);
        CHECK(link.start());
        CHECK(eventually([&] { return link.view().reach == Link::Reach::unreachable; }));
        CHECK(!link.apply("night", "Night")); // nothing to send it to
    }
    { // too old
        Server srv([](const std::string &) { return http(200, status_json("1.99", "", "", -1, "")); });
        Link link(srv.port);
        link.start();
        CHECK(eventually([&] { return link.view().reach == Link::Reach::too_old; }));
        CHECK(!link.apply("night", "Night"));
    }
    { // an apply from start to end, as the plugin does it: accepted, then under way, then done
        std::mutex m;
        std::string applied = "aqua", applying, result = "Theme applied: aqua";
        int polls_since_apply = -1;
        Server srv([&](const std::string &r) {
            std::lock_guard g(m);
            if (r.rfind("POST /api/apply?id=night ", 0) == 0)
            {
                polls_since_apply = 0;
                return http(200, "{\"ok\":true}");
            }
            if (r.rfind("POST /api/apply?id=gone ", 0) == 0)
                return http(404, "{\"error\":\"no such theme\"}");
            if (polls_since_apply >= 0)
            {
                ++polls_since_apply;
                if (polls_since_apply == 2) // a moment later it starts
                    applying = "night";
                if (polls_since_apply == 4)
                {
                    applying.clear();
                    applied = "night";
                    result = "Theme applied: Night";
                }
            }
            return http(200, status_json("2.01", applied, applying, applying.empty() ? -1 : 50, result));
        });
        Link link(srv.port);
        link.start();
        CHECK(eventually([&] { return link.view().reach == Link::Reach::ready; }));
        CHECK(link.view().snapshot && link.view().snapshot->applied == "aqua" && !link.view().applying);
        CHECK(link.apply("night", "Night"));
        CHECK(link.view().applying);
        CHECK(!link.apply("aqua", "aqua")); // one at a time
        // applying stays on through the gap before the plugin starts, and goes off when it is done
        bool saw_under_way = false;
        CHECK(eventually([&] {
            const auto v = link.view();
            if (v.snapshot && v.snapshot->percent == 50)
                saw_under_way = true;
            if (!v.applying)
                return true;
            return false;
        }));
        CHECK(saw_under_way);
        CHECK(link.view().snapshot->applied == "night" && link.view().snapshot->result == "Theme applied: Night");
        // a refused apply comes back as a notice
        const unsigned before = link.view().notice_id;
        CHECK(link.apply("gone", "Gone"));
        CHECK(eventually([&] { return link.view().notice_id != before && !link.view().applying; }));
        CHECK(link.view().notice == "No such theme.");
    }
    { // the plugin stops
        auto srv = std::make_unique<Server>([](const std::string &) { return http(200, status_json("2.01", "", "", -1, "")); });
        Link link(srv->port);
        link.start();
        CHECK(eventually([&] { return link.view().reach == Link::Reach::ready; }));
        srv.reset();
        CHECK(eventually([&] { return link.view().reach == Link::Reach::unreachable; }));
        CHECK(link.view().snapshot); // the last status stays, for the screen behind the message
    }
}

// Starting the plugin: the app's copy checked by SHA-256 and its marker, handed whole to a loader, and the link
// starting it once nothing answers.
static void starter_checks()
{
    using themes::sha256_hex;
    CHECK(sha256_hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(sha256_hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(sha256_hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    CHECK(sha256_hex(std::string(1000000, 'a')) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    CHECK(sha256_hex(std::string(64, 'x')).size() == 64 && sha256_hex(std::string(55, 'x')) != sha256_hex(std::string(56, 'x')));

    CHECK(themes::payload_version(std::string("\x7f" "ELF..PS5THEME-VERSION:2.03:THEM00001") ) == 203);
    CHECK(themes::payload_version("PS5THEME-VERSION:2.3:") == -1 && themes::payload_version("nothing") == -1);

    // the copy: whole and as built, or refused
    std::string elf = std::string("\x7f" "ELF") + std::string(300000, '\x55') + "PS5THEME-VERSION:2.03:THEM00001";
    const std::string path = "/tmp/core_check_payload.elf";
    std::ofstream(path, std::ios::binary) << elf;
    std::string problem;
    const auto copy = themes::read_bundled(path, sha256_hex(elf), problem);
    CHECK(copy && copy->elf == elf && copy->version == 203);
    CHECK(!themes::read_bundled(path, sha256_hex("other"), problem) && problem.find("isn't the one") != std::string::npos);
    CHECK(!themes::read_bundled("/tmp/core_check_no_such.elf", sha256_hex(elf), problem) &&
          problem.find("missing") != std::string::npos);

    // the loader takes it whole; with no loader, that is said
    {
        const int fd = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in at{};
        at.sin_family = AF_INET;
        at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bind(fd, reinterpret_cast<sockaddr *>(&at), sizeof(at));
        socklen_t n = sizeof(at);
        getsockname(fd, reinterpret_cast<sockaddr *>(&at), &n);
        listen(fd, 1);
        std::string got;
        std::thread loader([&] {
            const int c = accept(fd, nullptr, nullptr);
            char buf[65536];
            for (ssize_t k; (k = recv(c, buf, sizeof(buf), 0)) > 0;)
                got.append(buf, static_cast<std::size_t>(k));
            send(c, "loaded\n", 7, 0); // what a loader says back is read and let go
            close(c);
        });
        CHECK(themes::send_to_loader(elf, ntohs(at.sin_port)) == themes::Sent::ok);
        loader.join();
        CHECK(got == elf);
        // a loader that hangs up part way: the copy didn't all go, and the app is still here
        // (without MSG_NOSIGNAL this check ends with SIGPIPE, exit 141)
        std::thread rude([&] {
            const int c = accept(fd, nullptr, nullptr);
            char some[65536];
            recv(c, some, sizeof(some), 0); // takes a little, then hangs up on the rest
            close(c);
        });
        const std::string big = elf + std::string(8u << 20, '\x55');
        CHECK(themes::send_to_loader(big, ntohs(at.sin_port)) == themes::Sent::failed);
        rude.join();
        close(fd);
        CHECK(themes::send_to_loader(elf, ntohs(at.sin_port)) == themes::Sent::no_loader);
    }

    { // nothing answers: the link starts it once, says so, and is connected once it answers
        std::atomic<bool> up{false};
        std::atomic<int> starts{0};
        Server srv([&](const std::string &) { return up ? http(200, status_json("2.03", "", "", -1, "")) : std::string(); });
        Link link(srv.port);
        link.bundled_version = 203;
        link.start_plugin = [&] {
            ++starts;
            up = true;
            return Link::Launch{true, ""};
        };
        link.start();
        CHECK(eventually([&] { return link.view().start == Link::Start::starting || link.view().reach == Link::Reach::ready; }, 12000));
        CHECK(eventually([&] { return link.view().reach == Link::Reach::ready && link.view().start == Link::Start::idle; }, 6000));
        CHECK(starts == 1);
        const auto log = *link.view().activity;
        CHECK(std::any_of(log.begin(), log.end(), [](const themes::Entry &e) {
            return e.title == "Started PS5 Themes 2.03" && !e.pending && !e.failed && e.took_ms >= 0;
        }));
    }
    { // it answered, then stopped (on purpose, or its crash guard): the app doesn't start it; the player can
        std::atomic<int> starts{0};
        auto srv = std::make_unique<Server>([](const std::string &) { return http(200, status_json("2.03", "", "", -1, "")); });
        Link link(srv->port);
        link.start_plugin = [&] {
            ++starts;
            return Link::Launch{true, ""};
        };
        link.start();
        CHECK(eventually([&] { return link.view().reach == Link::Reach::ready; }));
        srv.reset();
        CHECK(eventually([&] { return link.view().start == Link::Start::stopped; }, 12000));
        std::this_thread::sleep_for(std::chrono::milliseconds(3000));
        CHECK(starts == 0 && link.view().start == Link::Start::stopped);
        link.start_now();
        CHECK(eventually([&] { return starts == 1; }));
    }
    { // it can't be started: the reason shows, and the player's Try again starts it again
        std::atomic<int> starts{0};
        int port;
        {
            Server gone([](const std::string &) { return std::string(); });
            port = gone.port;
        }
        Link link(port);
        link.start_plugin = [&] {
            ++starts;
            return Link::Launch{false, "The jailbreak's payload loader isn't running on this console."};
        };
        link.start();
        CHECK(eventually([&] { return link.view().start == Link::Start::failed; }, 12000));
        CHECK(link.view().start_problem.find("payload loader") != std::string::npos && starts == 1);
        link.start_now();
        CHECK(eventually([&] { return starts == 2; }));
        CHECK(eventually([&] { return link.view().start == Link::Start::failed; }));
    }
}

// Actions, pages and the activity list, against a plugin that keeps its settings.
static void action_checks()
{
    std::mutex m;
    bool tips = true;
    std::string mode = "paired", result = "Night applied: 3 files checked on the console. Rest mode shows the icons.";
    std::string applied = "night", running;
    int log_reads = 0, applying_polls = 0, removing = 0;
    Server srv([&](const std::string &r) {
        std::lock_guard g(m);
        if (r.rfind("POST /api/settings?name=tips&on=0 ", 0) == 0)
        {
            tips = false;
            return http(200, "{\"starts\":true,\"tips\":false,\"progress\":true}");
        }
        if (r.rfind("POST /api/settings?name=starts&on=0 ", 0) == 0)
            return http(500, "{\"error\":\"could not keep the setting\"}");
        if (r.rfind("GET /api/settings ", 0) == 0)
            return http(200, std::string("{\"starts\":true,\"tips\":") + (tips ? "true" : "false") + ",\"progress\":true}");
        if (r.rfind("POST /api/access?mode=network ", 0) == 0)
        {
            mode = "network";
            return http(200, "{\"ok\":true,\"mode\":\"network\"}");
        }
        if (r.rfind("GET /api/access ", 0) == 0)
            return http(200, "{\"mode\":\"" + mode + "\",\"devices\":[{\"id\":\"0a1b2c3d\",\"name\":\"Phone\"}]}");
        if (r.rfind("DELETE /api/access/devices?id=0a1b2c3d ", 0) == 0)
            return http(200, "{\"ok\":true,\"forgotten\":1}");
        if (r.rfind("POST /api/storage/clean?what=firmware ", 0) == 0)
            return http(200, "{\"ok\":true,\"removed\":1,\"kept\":1,\"freed\":1200000000}");
        if (r.rfind("GET /api/storage ", 0) == 0)
            return http(200, "{\"firmware\":\"13.42\",\"themes\":1,\"copies\":2,\"ready\":3,\"other\":0,\"logs\":4,"
                             "\"room\":5,\"otherFirmware\":[]}");
        if (r.rfind("GET /api/log ", 0) == 0)
        {
            ++log_reads;
            return std::string("HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 11\r\n\r\nline\nline 2");
        }
        if (r.rfind("POST /api/apply?id=night ", 0) == 0)
        {
            applying_polls = 3;
            running = "night";
            return http(200, "{\"ok\":true}");
        }
        if (r.rfind("POST /api/apply?id=old ", 0) == 0) // runs, then refuses: night stays on
        {
            applying_polls = 3;
            running = "old";
            result = "Old was not applied: it is for firmware 13.40. Choose another.";
            return http(200, "{\"ok\":true}");
        }
        if (r.rfind("POST /api/apply?id=gone ", 0) == 0) // accepted, and nothing more is heard of it
        {
            applying_polls = 0; // (the last run's progress is over)
            return http(200, "{\"ok\":true}");
        }
        if (r.rfind("POST /api/apply?id=none ", 0) == 0) // taken off: longer than the app waits for an answer
        {
            removing = 15;
            return http(200, "{\"ok\":true}");
        }
        if (removing > 0)
        {
            if (--removing > 0)
                return http(200, status_json("2.01", applied, "", 0, result));
            applied.clear();
            result = "No theme: the console's own look.";
        }
        // the theme that is on already, applied again: the plugin runs for three polls, then says the same thing
        const bool under_way = applying_polls > 0 && applying_polls-- < 3;
        return http(200, status_json("2.01", applied, under_way ? running : "", under_way ? 40 : -1, result));
    });
    Link link(srv.port);
    std::vector<std::string> done; // what the console's log would get, under m
    link.on_done = [&](const Entry &e) {
        std::lock_guard g(m);
        done.push_back(e.title);
    };
    link.start();
    CHECK(eventually([&] { return link.view().reach == Link::Reach::ready; }));
    {
        const auto v = link.view();
        CHECK(v.activity && !v.activity->empty() && v.activity->back().title == "Connected to PS5 Themes 2.01");
    }

    // a page is read only while it is wanted
    CHECK(!link.view().settings);
    link.want(Page::settings);
    CHECK(eventually([&] { return link.view().settings && link.view().settings->on("tips") == 1; }));

    // a switch shows its new state at once, and stays when the plugin keeps it
    link.set_setting("tips", false, "Tips after applying: off");
    CHECK(link.view().settings->on("tips") == 0);
    CHECK(link.view().activity->back().pending && link.view().activity->back().title == "Tips after applying: off");
    CHECK(eventually([&] { return !link.view().busy && !link.view().activity->back().pending; }));
    CHECK(link.view().settings->on("tips") == 0 && !link.view().activity->back().failed);
    {
        std::lock_guard g(m); // reported once, when it was done, not while under way
        CHECK(std::count(done.begin(), done.end(), "Tips after applying: off") == 1);
    }
    CHECK(link.view().activity->back().took_ms >= 0);

    // ... and goes back when it refuses, with the reason in the log and as a notice
    const unsigned before = link.view().notice_id;
    link.set_setting("starts", false, "When PS5 Themes starts: off");
    CHECK(link.view().settings->on("starts") == 0);
    CHECK(eventually([&] { return link.view().notice_id != before && link.view().settings->on("starts") == 1; }));
    CHECK(link.view().activity->back().failed && link.view().activity->back().detail == "Could not keep the setting.");
    CHECK(link.view().notice == "Could not keep the setting.");

    // devices
    link.want(Page::access);
    CHECK(eventually([&] { return link.view().access && link.view().access->mode == "paired"; }));
    link.set_access("network", "Who can open the manager: any device on your network");
    CHECK(link.view().access->mode == "network");
    link.forget_device("0a1b2c3d", "Forgot Phone");
    CHECK(link.view().access->devices.empty());
    CHECK(eventually([&] { return !link.view().busy; }));
    CHECK(link.view().access->mode == "network");

    // storage: what was freed, in the log and as a notice that is not a failure
    link.want(Page::storage);
    link.clean_storage("Removed the copies for other firmware");
    CHECK(eventually([&] { return !link.view().busy && link.view().storage; }));
    CHECK(!link.view().notice_trouble && link.view().notice == link.view().activity->back().detail);
    CHECK(link.view().activity->back().detail ==
          "Freed 1.2 GB. Some copies are in use and stay until the console restarts.");

    // the log, read again while it is on screen
    link.want(Page::log);
    CHECK(eventually([&] { return link.view().log && *link.view().log == "line\nline 2"; }));
    CHECK(eventually([&] { std::lock_guard g(m); return log_reads >= 2; }, 6000));
    link.want(Page::none);

    // applying the theme that is on already: the entry waits for the run, then takes the plugin's first sentence
    CHECK(link.apply("night", "Night"));
    CHECK(link.view().activity->back().pending && link.view().activity->back().title == "Applying Night");
    CHECK(eventually([&] { return !link.view().applying && !link.view().activity->back().pending; }, 8000));
    {
        const Entry &e = link.view().activity->back();
        CHECK(e.title == "Night applied: 3 files checked on the console" && e.detail == "Rest mode shows the icons.");
        CHECK(!e.failed && e.took_ms > 0);
    }

    // one the plugin runs and then refuses: marked as not done, whatever its words
    CHECK(link.apply("old", "Old"));
    CHECK(eventually([&] { return !link.view().applying && !link.view().activity->back().pending; }, 8000));
    {
        const Entry &e = link.view().activity->back();
        CHECK(e.title == "Old was not applied: it is for firmware 13.40" && e.failed);
        // the whole reason stays on screen, not its first sentence
        CHECK(link.view().notice_trouble && link.view().notice == "Old was not applied: it is for firmware 13.40. Choose another.");
    }

    // applied again with the same refusal: the result doesn't change, so none of it is shown as this run's
    CHECK(link.apply("gone", "Gone"));
    CHECK(eventually([&] { return !link.view().applying && !link.view().activity->back().pending; }, 8000));
    CHECK(link.view().notice == "Gone: PS5 Themes didn't report on it. Settings, Log says what it did.");

    // taking the theme off for longer than that: waited for, and said to have worked
    CHECK(link.apply("none", "No theme"));
    CHECK(eventually([&] { return !link.view().applying && !link.view().activity->back().pending; }, 12000));
    CHECK(!link.view().activity->back().failed && link.view().activity->back().title == "No theme: the console's own look");

    link.note("Not applied: Old is for firmware 13.40", "This console runs 13.42.", true);
    CHECK(link.view().activity->back().failed && link.view().activity->back().detail == "This console runs 13.42.");
}

// The app database as the web manager reads it (tests/home.db and home.txt from tools/make_home_db.py): every row of
// a table that takes several levels, a record over overflow pages, each value type; the two rows in the console's
// order; and a damaged or cut-short file is no table, never a hang or a crash.
static void sqlite_checks()
{
    std::ifstream db_file("tests/home.db", std::ios::binary), golden("tests/home.txt");
    const std::string db((std::istreambuf_iterator<char>(db_file)), std::istreambuf_iterator<char>());
    CHECK(db.size() > 10000);
    const auto t = themes::sqlite::table(db, "tbl_iconinfo_");
    CHECK(t.has_value());
    if (!t)
        return;
    std::string line, columns;
    for (const std::string &c : t->columns)
        columns += (columns.empty() ? "" : ",") + c;
    const auto join = [](const std::vector<std::string> &v) {
        std::string out;
        for (const std::string &x : v)
            out += (out.empty() ? "" : ",") + x;
        return out;
    };
    const themes::sqlite::HomeRows rows = themes::sqlite::home_rows(*t);
    int checked = 0;
    while (std::getline(golden, line))
    {
        std::istringstream in(line);
        std::string kind, a;
        in >> kind >> a;
        if (kind == "columns")
            CHECK(columns == a);
        else if (kind == "rows")
            CHECK(t->rows.size() == std::stoul(a));
        else if (kind == "games")
            CHECK(join(rows.games) == a);
        else if (kind == "media")
            CHECK(join(rows.media) == a);
        else if (kind == "row")
        {
            long long blob = 0;
            double score = 0;
            in >> blob >> score;
            const auto it = std::find_if(t->rows.begin(), t->rows.end(), [&](const auto &r) {
                return std::get_if<std::string>(&r[0]) && std::get<std::string>(r[0]) == a;
            });
            CHECK(it != t->rows.end());
            if (it != t->rows.end())
            {
                const auto *b = std::get_if<themes::sqlite::Blob>(&(*it)[7]);
                const auto *d = std::get_if<double>(&(*it)[6]);
                CHECK(b && static_cast<long long>(b->bytes.size()) == blob);
                CHECK(d && *d == score);
            }
        }
        ++checked;
    }
    CHECK(checked == 31);
    CHECK(rows.names.at("PPSA26344") == "Ghost of Y\xc5\x8dtei" && rows.names.at("NPXS40047") == "PlayStation Store");
    CHECK(rows.apps.count("PPSA01650") == 1 && rows.apps.count("PPSA10000") == 0 && rows.names.count("PPSA99999") == 0);
    CHECK(!themes::sqlite::table(db, "tbl_nothing_"));
    CHECK(!themes::sqlite::table("not a database", "tbl_"));
    for (const std::size_t cut : {std::size_t{100}, std::size_t{1500}, db.size() / 2})
        themes::sqlite::table(std::string_view(db).substr(0, cut), "tbl_iconinfo_"); // (no crash, no hang)
    std::string bent = db;
    for (std::size_t i = 1024; i < bent.size(); i += 97)
        bent[i] = static_cast<char>(bent[i] ^ 0x5a);
    themes::sqlite::table(bent, "tbl_iconinfo_");
}

// What the live preview shows, against the web manager's rules (web/js/preview/home-scene.js), on a console listing
// cut down from 13.42's.
static void home_checks()
{
    using namespace themes::home;
    const auto q = [](std::string_view s) { return themes::query_value(s); };
    const auto assets = themes::json::parse(R"({"assets":[
      {"path":"/system_ex/vsh_asset/bg_hub_default.dds.zst","kind":"texture"},
      {"path":"/system_ex/vsh_asset/bg_NPXS40047.dds.zst","kind":"texture"},
      {"path":"/system_ex/vsh_asset/bg_NPXS40056.dds.zst","kind":"texture"},
      {"path":"/system_ex/vsh_asset/bg_NPXS40099.png.dds","kind":"texture"},
      {"path":"/system_ex/vsh_asset/bg_image_load_error.dds.zst","kind":"texture"},
      {"path":"/system_ex/rnps/apps/NPXS40016/appdb/NPXS40056/icon0.png","kind":"image"},
      {"path":"/mnt/rnps/apps/NPXS40016/appdb/NPXS40056/icon0.png","kind":"image"},
      {"path":"/system_ex/rnps/apps/NPXS40047/appdb/default/icon0.png","kind":"image"},
      {"path":"/system_ex/rnps/apps/NPXS40037/assets/appdb/default/icon0.png","kind":"image"},
      {"path":"/system_ex/rnps/apps/NPXS40075/assets/src/assets/texture/icon0.png","kind":"image"},
      {"path":"/user/appmeta/PPSA01650/pic0.dds","kind":"texture"},
      {"path":"/user/appmeta/PPSA01650/pic0.png","kind":"image"},
      {"path":"/user/appmeta/PPSA01650/icon0.png","kind":"image"},
      {"path":"/user/catalog_downloader/appmeta/PPSA99999/icon0_1.png","kind":"image"},
      {"path":"/preinst/common/font/SSTAribStdB24-Regular.ttf","kind":"font"},
      {"path":"/preinst/common/font/SST-LightItalic.otf","kind":"font"},
      {"path":"/preinst/common/font/SST-Light.otf","kind":"font"},
      {"path":"/preinst/common/font/SST-Roman.otf","kind":"font"},
      {"path":"/system/vsh_asset/control_center_ps2_top.dds","kind":"texture"},
      {"path":"/system/vsh_asset/control_center_ps2_bottom.dds","kind":"texture"}]})");
    CHECK(assets.has_value());
    const Index ix = index(*assets);
    CHECK(ix.fallback == "/system_ex/vsh_asset/bg_hub_default.dds.zst");
    CHECK(ix.backgrounds.size() == 2 && ix.backgrounds.at("NPXS40056") == "/system_ex/vsh_asset/bg_NPXS40056.dds.zst");
    CHECK(ix.tiles.size() == 4 && ix.tiles.at("NPXS40056").size() == 2 && ix.tiles.count("NPXS40037") &&
          ix.tiles.count("NPXS40075") && ix.tiles.count("NPXS40047"));
    CHECK(ix.titles.size() == 1 && ix.titles.count("PPSA01650")); // (not one the console only has the network's of)
    const auto &sets = ix.titles.at("PPSA01650");
    CHECK(sets.size() == 2 && sets[0].stem == "icon0" && sets[1].stem == "pic0" &&
          sets[1].files[0] == "/user/appmeta/PPSA01650/pic0.png");
    CHECK(ix.font == "/preinst/common/font/SST-Light.otf" && ix.has("/system/vsh_asset/control_center_ps2_top.dds"));

    themes::sqlite::HomeRows rows;
    rows.games = {"NPXS40047", "PPSA01650", "NPXS40071"};
    rows.media = {"NPXS40056"};
    rows.names = {{"PPSA01650", "Ghost of Yōtei"}, {"NPXS40047", "PlayStation Store"}};
    const auto files_of = [](const char *text) { return files(*themes::json::parse(text)); };

    // The default background and the look's pictures, a font (a theme like Yakuza's): the standard look, on the
    // first of the console's tiles that shows the theme's background.
    const Files yak = files_of(R"({"files":[
      {"path":"/system/vsh_asset/homeui_ps2.dds","time":101},
      {"path":"/system_ex/vsh_asset/bg_hub_default.dds.zst","time":100},
      {"path":"/system/vsh_asset/control_center_ps2_top.dds","time":102},
      {"path":"/preinst/common/font/SST-Roman.otf","time":104}]})");
    CHECK(background_file(yak) == "/system_ex/vsh_asset/bg_hub_default.dds.zst" && look_of(yak) == "default");
    Scene s = scene("yak", rows, ix, yak, "");
    CHECK(!s.media && s.focus == 2 && s.look == "default" && s.artwork.empty() && s.cc_top.empty() && s.hub_name.empty());
    CHECK(s.background == "/api/theme/picture?id=yak&path=" + q("/system_ex/vsh_asset/bg_hub_default.dds.zst") +
                              "&width=1920&v=100");
    CHECK(s.font == "/api/theme/file?id=yak&path=" + q("/preinst/common/font/SST-Roman.otf") + "&v=104");
    CHECK(s.tiles.size() == 3 && s.tiles[0].name == "PlayStation Store" && s.tiles[2].name == "NPXS40071");
    CHECK(s.tiles[0].icon == "/api/asset?path=" + q("/system_ex/rnps/apps/NPXS40047/appdb/default/icon0.png") + "&width=168");
    CHECK(s.tiles[1].icon == "/api/asset?path=" + q("/user/appmeta/PPSA01650/icon0.png") + "&width=168");
    CHECK(s.tiles[2].icon == "/api/asset?path=" + q("/user/appmeta/NPXS40071/icon0.png") + "&width=168");
    // On a console in the PS2 look (plugin 2.04's status): that look's pieces, though the theme changes a background.
    s = scene("yak", rows, ix, yak, "ps2");
    CHECK(s.look == "ps2" && s.background.find(q("/system_ex/vsh_asset/bg_hub_default.dds.zst")) != std::string::npos);
    CHECK(s.artwork == "/api/theme/picture?id=yak&path=" + q("/system/vsh_asset/homeui_ps2.dds") + "&width=1920&v=101");
    CHECK(s.cc_top == "/api/theme/picture?id=yak&path=" + q("/system/vsh_asset/control_center_ps2_top.dds") + "&width=8192&v=102");
    CHECK(s.cc_bottom == "/api/asset/picture?path=" + q("/system/vsh_asset/control_center_ps2_bottom.dds") + "&width=8192");
    CHECK(s.looks == std::vector<std::string>{"ps2"} && appearance_names(s).empty());
    s = scene("yak", rows, ix, yak, "default");
    CHECK(s.look == "default" && s.artwork.empty() && s.cc_top.empty() && s.cc_bottom.empty());
    CHECK(appearance_names(s) == "PlayStation 2");
    s.looks = {"ps", "ps3", "ps4"};
    CHECK(appearance_names(s) == "PlayStation, PlayStation 3 and PlayStation 4");
    s.looks = {"default", "ps2"}, s.look = "ps4";
    CHECK(appearance_names(s) == "Default and PlayStation 2");
    s.looks.clear();
    CHECK(appearance_names(s).empty());

    // Only the look's home screen artwork: that look, on the game played second, its background the console's
    // texture of its picture; the Control Center's pieces the theme's, else the console's.
    const Files ps2 = files_of(R"({"files":[{"path":"/system/vsh_asset/homeui_ps2.dds","time":7},
      {"path":"/system/vsh_asset/control_center_ps2_top.dds","time":8}]})");
    s = scene("p", rows, ix, ps2, "");
    CHECK(s.look == "ps2" && !s.media && s.focus == 1 && s.hub_name == "Ghost of Yōtei" && s.hub_button == "Play");
    CHECK(s.artwork == "/api/theme/picture?id=p&path=" + q("/system/vsh_asset/homeui_ps2.dds") + "&width=1920&v=7");
    CHECK(s.background == "/api/asset/picture?path=" + q("/user/appmeta/PPSA01650/pic0.dds") + "&width=1920");
    CHECK(s.cc_top == "/api/theme/picture?id=p&path=" + q("/system/vsh_asset/control_center_ps2_top.dds") + "&width=8192&v=8");
    CHECK(s.cc_bottom == "/api/asset/picture?path=" + q("/system/vsh_asset/control_center_ps2_bottom.dds") + "&width=8192");
    CHECK(s.font == "/api/asset?path=" + q("/preinst/common/font/SST-Light.otf"));
    rows.apps.insert("PPSA01650");
    CHECK(scene("p", rows, ix, ps2, "").hub_button == "Start");

    // A tile's own background: that tile, in its row. A game's picture the theme has: the theme's file.
    s = scene("m", rows, ix, files_of(R"({"files":[{"path":"/system_ex/vsh_asset/bg_NPXS40056.dds.zst","time":3}]})"), "");
    CHECK(s.media && s.focus == 0 && s.tiles.size() == 1 && s.tiles[0].id == "NPXS40056");
    CHECK(s.tiles[0].icon == "/api/asset?path=" + q("/system_ex/rnps/apps/NPXS40016/appdb/NPXS40056/icon0.png") + "&width=168");
    const Files own = files_of(R"({"files":[{"path":"/user/appmeta/PPSA01650/pic0.png","time":5}]})");
    CHECK(background_file(own).empty() && look_of(own) == "default");
    CHECK(scene("g", rows, ix, own, "").background ==
          "/api/theme/file?id=g&path=" + q("/user/appmeta/PPSA01650/pic0.png") + "&width=1920&v=5");
    // A background by its name, the home screen's first; a video one is its picture.
    const Files named = files_of(R"({"files":[{"path":"/system_ex/rnps/apps/NPXS40008/assets/wallpaper.png","time":1},
      {"path":"/system_ex/vsh_asset/bg_hub_default.mp4","time":2}]})");
    CHECK(background_file(named) == "/system_ex/vsh_asset/bg_hub_default.mp4");
    CHECK(files_of(R"({"files":[{"path":"/a/b","time":1},{"path":"/a/b","time":2},{"path":""}]})").order.size() == 1);
    CHECK(look_of(files_of(R"({"files":[{"path":"/system/vsh_asset/homeui_ps4.dds"},{"path":"/system/vsh_asset/homeui_ps3.dds"}]})")) == "ps3");

    // Addresses: which the plugin sends decoded, and the width each asks for.
    CHECK(is_raw_picture("/api/asset/picture?path=x&width=168") && is_raw_picture("/api/theme/picture?id=a&path=b") &&
          !is_raw_picture("/api/asset?path=x"));
    CHECK(address_width("/api/asset?path=x&width=168") == 168 && address_width("/api/asset?path=x") == 0 &&
          address_width("/api/asset/picture?path=x&width=1920&v=3") == 1920);
    CHECK(picture_address("t", own, "", 10).empty());
    // nothing to read: empty rows, an empty listing
    s = scene("e", {}, index(*themes::json::parse(R"({"assets":[]})")), files_of(R"({"files":[]})"), "");
    CHECK(s.tiles.empty() && s.focus == 0 && s.background.empty() && s.font.empty());
}

// The distance field drawn from an outline: cubic curves (the console's CFF fonts are made of them; stb_truetype's own
// distance field left them out) and the non-zero rule.
static void outline_checks()
{
    using themes::outline::Step;
    // A circle of radius 20 around (0, 0), font units = pixels, from four cubic quarters, y up.
    constexpr float r = 20, k = 0.5523f * r;
    const std::vector<Step> circle = {{Step::move, r, 0, 0, 0, 0, 0},     {Step::cubic, 0, r, r, k, k, r},
                                      {Step::cubic, -r, 0, -k, r, -r, k}, {Step::cubic, 0, -r, -r, -k, -k, -r},
                                      {Step::cubic, r, 0, k, -r, r, -k}};
    const auto field = themes::outline::sdf(circle, 1.0f, -30, -30, 60, 60, 16.0f);
    CHECK(field.size() == 3600);
    const auto at = [&](const std::vector<unsigned char> &f, int x, int y) { return int(f[(y + 30) * 60 + (x + 30)]); };
    // pixel (x, y) is sampled at (x + 0.5, y + 0.5)
    CHECK(at(field, 0, 0) == 255 && at(field, -30, -30) == 0 && at(field, 29, 29) == 0);
    const auto expect = [&](int x, int y) {
        const float d = r - std::hypot(x + 0.5f, y + 0.5f);
        return std::clamp(128.0f + 16.0f * d, 0.0f, 255.0f);
    };
    for (const auto &[x, y] : std::vector<std::pair<int, int>>{{17, 0}, {22, 0}, {0, -22}, {-15, 12}, {13, 13}, {-19, -1}})
        CHECK(std::abs(at(field, x, y) - expect(x, y)) <= 3);
    // Scaled by half, it is a circle of radius 10.
    const auto half = themes::outline::sdf(circle, 0.5f, -30, -30, 60, 60, 16.0f);
    CHECK(at(half, 0, 0) == 255 && at(half, 12, 0) < 128 && at(half, 8, 0) > 128);

    // A square with a square hole: a hole drawn the other way round is outside; the same way round, inside (non-zero).
    const auto square = [](float s, bool clockwise) {
        std::vector<Step> out = {{Step::move, -s, -s, 0, 0, 0, 0}};
        const float xs[] = {s, s, -s, -s}, ys[] = {-s, s, s, -s};
        for (int i = 0; i < 4; ++i)
        {
            const int j = clockwise ? (3 - i + 3) % 4 : i;
            out.push_back({Step::line, xs[j], ys[j], 0, 0, 0, 0});
        }
        return out;
    };
    for (const bool opposite : {true, false})
    {
        std::vector<Step> ring = square(20, false);
        const std::vector<Step> hole = square(10, opposite);
        ring.insert(ring.end(), hole.begin(), hole.end());
        const auto f = themes::outline::sdf(ring, 1.0f, -30, -30, 60, 60, 16.0f);
        CHECK(std::abs(at(f, 14, 0) - 200) <= 1);                 // in the ring, 4.5 px from the hole: 128 + 4.5 x 16
        CHECK(opposite ? at(f, 0, 0) == 0 : at(f, 0, 0) == 255); // the middle of the hole, 9.5 px from its edge
    }
    CHECK(themes::outline::sdf(circle, 1.0f, 0, 0, 0, 10, 16.0f).empty());
}

int main(int argc, char **argv)
{
    json_checks();
    status_checks();
    page_checks();
    qr_checks(argc > 1 ? argv[1] : nullptr);
    svg_checks();
    picture_checks();
    sqlite_checks();
    home_checks();
    ask_checks();
    link_checks();
    starter_checks();
    outline_checks();
    action_checks();
    if (failures)
    {
        std::printf("%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("all checks passed\n");
    return 0;
}
