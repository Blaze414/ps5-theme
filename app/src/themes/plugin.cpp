// PS5 Themes app - the plugin, as the app sees it.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "themes/plugin.hpp"

#include "themes/json.hpp"

#include <algorithm>
#include <cstdio>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

namespace themes
{
namespace
{

constexpr std::size_t kMostHeader = 16u << 10;

#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

struct Socket
{
    int fd;
    ~Socket()
    {
        if (fd >= 0)
            close(fd);
    }
};

char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

bool name_before(const Theme &a, const Theme &b)
{
    const auto n = std::min(a.name.size(), b.name.size());
    for (std::size_t i = 0; i < n; ++i)
    {
        // As bytes 0..255, so letters past ASCII sort after z, not before a (char is signed on the console).
        const auto x = static_cast<unsigned char>(lower(a.name[i])), y = static_cast<unsigned char>(lower(b.name[i]));
        if (x != y)
            return x < y;
    }
    if (a.name.size() != b.name.size())
        return a.name.size() < b.name.size();
    return a.id < b.id;
}

// The status, the headers and the body of a whole answer; empty when it isn't one.
// The Content-Length in the head that ends at `end`: -1 when there is none, -2 when it isn't a number.
long long content_length(const std::string &raw, std::size_t end)
{
    long long length = -1;
    for (std::size_t line = raw.find("\r\n") + 2; line < end;)
    {
        const auto next = raw.find("\r\n", line);
        std::string header = raw.substr(line, next - line);
        std::transform(header.begin(), header.end(), header.begin(), lower);
        if (header.compare(0, 15, "content-length:") == 0)
        {
            length = 0;
            std::size_t i = 15;
            while (i < header.size() && header[i] == ' ')
                ++i;
            if (i == header.size())
                return -2;
            for (; i < header.size(); ++i)
            {
                if (header[i] < '0' || header[i] > '9' || length > (1ll << 40))
                    return -2;
                length = length * 10 + (header[i] - '0');
            }
        }
        line = next + 2;
    }
    return length;
}

// The answer in raw, its body moved out of raw (a picture's 8 MB isn't copied).
std::optional<Answer> read_answer(std::string &raw)
{
    if (raw.compare(0, 9, "HTTP/1.1 ") != 0 && raw.compare(0, 9, "HTTP/1.0 ") != 0)
        return std::nullopt;
    if (raw.size() < 12)
        return std::nullopt;
    int status = 0;
    for (int i = 9; i < 12; ++i)
    {
        if (raw[i] < '0' || raw[i] > '9')
            return std::nullopt;
        status = status * 10 + (raw[i] - '0');
    }
    const auto end = raw.find("\r\n\r\n");
    if (end == std::string::npos)
        return std::nullopt;
    const long long length = content_length(raw, end);
    if (length == -2)
        return std::nullopt;
    raw.erase(0, end + 4);
    Answer answer{status, std::move(raw)};
    if (length >= 0)
    {
        if (answer.body.size() < static_cast<std::size_t>(length))
            return std::nullopt; // cut short
        answer.body.resize(static_cast<std::size_t>(length));
    }
    return answer;
}

} // namespace

int version_number(std::string_view text)
{
    const auto dot = text.find('.');
    if (dot == std::string_view::npos || dot == 0 || dot > 3 || text.size() != dot + 3)
        return -1;
    int major = 0;
    for (std::size_t i = 0; i < dot; ++i)
    {
        if (text[i] < '0' || text[i] > '9')
            return -1;
        major = major * 10 + (text[i] - '0');
    }
    if (text[dot + 1] < '0' || text[dot + 1] > '9' || text[dot + 2] < '0' || text[dot + 2] > '9')
        return -1;
    return major * 100 + (text[dot + 1] - '0') * 10 + (text[dot + 2] - '0');
}

std::optional<Snapshot> parse_status(std::string_view text)
{
    const auto root = json::parse(text);
    if (!root || root->type != json::Value::Type::object || version_number(root->text("version")) < 0)
        return std::nullopt;
    Snapshot s;
    s.version = root->text("version");
    s.firmware = root->text("fw");
    s.address = root->text("ip");
    s.applied = root->text("applied");
    s.applying = root->text("applying");
    s.result = root->text("result");
    s.look = root->text("look");
    if (const long long tz = root->integer("tz", 0); tz >= -14 * 3600 && tz <= 14 * 3600)
        s.tz = static_cast<int>(tz);
    if (const json::Value *progress = root->get("progress"); progress && progress->type == json::Value::Type::object)
    {
        s.percent = static_cast<int>(std::clamp(progress->integer("percent", 0), 0ll, 100ll));
        s.step = progress->text("text");
    }
    if (const json::Value *list = root->get("themes"); list && list->type == json::Value::Type::array)
    {
        for (const json::Value &item : list->items)
        {
            Theme t;
            t.id = item.text("id");
            if (t.id.empty())
                continue;
            t.name = item.text("name", t.id);
            if (t.name.empty())
                t.name = t.id;
            t.firmware = item.text("fw");
            t.compatible = item.flag("compatible", true);
            t.has_cover = !item.text("cover").empty();
            t.cover_time = item.integer("coverTime", 0);
            t.home_time = item.integer("homeTime", 0);
            t.cc_time = item.integer("ccTime", 0);
            s.themes.push_back(std::move(t));
        }
    }
    std::sort(s.themes.begin(), s.themes.end(), name_before);
    return s;
}

int Settings::on(std::string_view name) const
{
    for (const auto &[key, value] : values)
        if (key == name)
            return value ? 1 : 0;
    return -1;
}

std::optional<Settings> parse_settings(std::string_view text)
{
    const auto root = json::parse(text);
    if (!root || root->type != json::Value::Type::object)
        return std::nullopt;
    Settings s;
    for (const auto &[key, value] : root->members)
        if (value.type == json::Value::Type::boolean)
            s.values.emplace_back(key, value.boolean);
    return s;
}

std::optional<Access> parse_access(std::string_view text)
{
    const auto root = json::parse(text);
    if (!root || root->type != json::Value::Type::object)
        return std::nullopt;
    Access a;
    a.mode = root->text("mode");
    if (a.mode != "paired" && a.mode != "network" && a.mode != "console")
        return std::nullopt;
    if (const json::Value *list = root->get("devices"); list && list->type == json::Value::Type::array)
        for (const json::Value &item : list->items)
        {
            Device d;
            d.id = item.text("id");
            if (d.id.empty())
                continue;
            d.name = item.text("name");
            d.address = item.text("addr");
            d.added = item.integer("added", 0);
            d.seen = item.integer("seen", 0);
            a.devices.push_back(std::move(d));
        }
    return a;
}

std::optional<Storage> parse_storage(std::string_view text)
{
    const auto root = json::parse(text);
    if (!root || root->type != json::Value::Type::object || !root->get("themes"))
        return std::nullopt;
    Storage s;
    s.firmware = root->text("firmware");
    s.themes = root->integer("themes", 0);
    s.copies = root->integer("copies", 0);
    s.ready = root->integer("ready", 0);
    s.other = root->integer("other", 0);
    s.logs = root->integer("logs", 0);
    s.room = root->integer("room", -1);
    if (const json::Value *list = root->get("otherFirmware"); list && list->type == json::Value::Type::array)
        for (const json::Value &item : list->items)
            if (item.type == json::Value::Type::string)
                s.other_firmware.push_back(item.string);
    return s;
}

std::optional<Software> parse_software(std::string_view text)
{
    const auto root = json::parse(text);
    if (!root || root->type != json::Value::Type::object || !root->get("state"))
        return std::nullopt;
    Software s;
    s.state = root->text("state");
    s.busy = root->flag("busy", false);
    s.automatic = root->flag("automatic", true);
    s.checked = root->integer("checked", 0);
    s.latest = root->text("latest");
    s.app_latest = root->text("app_latest");
    s.plugin_newer = root->flag("plugin_newer", false);
    s.app_newer = root->flag("app_newer", false);
    s.plugin_bytes = root->integer("plugin_bytes", 0);
    s.app_bytes = root->integer("app_bytes", 0);
    s.downloading = root->text("downloading");
    s.done = root->integer("done", 0);
    s.total = root->integer("total", 0);
    s.error = root->text("error");
    return s;
}

std::string error_text(std::string_view body, std::string_view fallback)
{
    const auto root = json::parse(body);
    std::string said(root ? root->text("error") : std::string_view());
    if (said.empty())
        return std::string(fallback);
    if (said[0] >= 'a' && said[0] <= 'z')
        said[0] = static_cast<char>(said[0] - 'a' + 'A');
    if (said.back() != '.')
        said += '.';
    return said;
}

std::string first_sentence(std::string_view text)
{
    std::size_t end = text.find(". "); // "2.01" and "13.42," don't end one
    if (end == std::string_view::npos)
        end = !text.empty() && text.back() == '.' ? text.size() - 1 : text.size();
    return std::string(text.substr(0, end));
}

std::string after_first_sentence(std::string_view text)
{
    const std::size_t end = text.find(". ");
    return end == std::string_view::npos ? std::string() : std::string(text.substr(end + 2));
}

std::string size_text(long long bytes)
{
    char out[32];
    const long long tenths = (bytes + 50'000'000ll) / 100'000'000ll; // of a GB, rounded
    if (bytes >= 10'000'000'000ll)
        std::snprintf(out, sizeof(out), "%lld GB", (bytes + 500'000'000ll) / 1'000'000'000ll);
    else if (bytes >= 1'000'000'000ll)
        std::snprintf(out, sizeof(out), "%lld.%lld GB", tenths / 10, tenths % 10);
    else if (bytes >= 1'000'000ll)
        std::snprintf(out, sizeof(out), "%lld MB", (bytes + 500'000ll) / 1'000'000ll);
    else
        return bytes > 0 ? "Under 1 MB" : "None";
    return out;
}

std::optional<Answer> ask(const char *method, std::string_view path, std::size_t most, int timeout_ms, int port)
{
    Socket s{socket(AF_INET, SOCK_STREAM, 0)};
    if (s.fd < 0)
        return std::nullopt;
    timeval wait{timeout_ms / 1000, (timeout_ms % 1000) * 1000};
    setsockopt(s.fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof(wait));
    setsockopt(s.fd, SOL_SOCKET, SO_SNDTIMEO, &wait, sizeof(wait));
#ifdef SO_NOSIGPIPE
    // A plugin that stops mid-answer must not end the app with SIGPIPE.
    int one = 1;
    setsockopt(s.fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(static_cast<unsigned short>(port));
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(s.fd, reinterpret_cast<const sockaddr *>(&to), sizeof(to)) != 0)
        return std::nullopt;

    const std::string request = std::string(method) + " " + std::string(path) + " HTTP/1.1\r\nHost: 127.0.0.1:" +
                                std::to_string(port) +
                                "\r\nX-PS5-Theme: 1\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
    for (std::size_t sent = 0; sent < request.size();)
    {
        const ssize_t n = send(s.fd, request.data() + sent, request.size() - sent, kSendFlags);
        if (n <= 0)
            return std::nullopt;
        sent += static_cast<std::size_t>(n);
    }

    std::string raw;
    std::string chunk(16384, '\0'); // not on the stack: the picture cache's worker has a small one
    bool sized = false;
    for (;;)
    {
        const ssize_t n = recv(s.fd, chunk.data(), chunk.size(), 0);
        if (n == 0)
            break;
        if (n < 0 || raw.size() + static_cast<std::size_t>(n) > most + kMostHeader)
            return std::nullopt; // a timeout, a reset, or more than was asked for
        raw.append(chunk.data(), static_cast<std::size_t>(n));
        // Once the head is in, room for the whole answer at once: grown by doubling, a picture's 8 MB would take 16,
        // and 24 while it moves.
        if (const std::size_t end = sized ? std::string::npos : raw.find("\r\n\r\n"); end != std::string::npos)
        {
            sized = true;
            const long long length = content_length(raw, end);
            if (length > static_cast<long long>(most))
                return std::nullopt;
            if (length > 0)
                raw.reserve(end + 4 + static_cast<std::size_t>(length));
        }
    }
    auto answer = read_answer(raw);
    if (answer && answer->body.size() > most)
        return std::nullopt;
    return answer;
}

std::string query_value(std::string_view text)
{
    static const char hex[] = "0123456789ABCDEF";
    std::string out;
    for (const char c : text)
    {
        const auto u = static_cast<unsigned char>(c);
        if ((u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9') || u == '-' || u == '_' ||
            u == '.' || u == '~')
            out.push_back(c);
        else
        {
            out.push_back('%');
            out.push_back(hex[u >> 4]);
            out.push_back(hex[u & 15]);
        }
    }
    return out;
}

std::string cover_path(const Theme &theme)
{
    return "/api/theme/preview?id=" + query_value(theme.id) + "&v=" + std::to_string(theme.cover_time);
}

std::string scene_path(const Theme &theme, bool control_center)
{
    const long long time = control_center ? theme.cc_time : theme.home_time;
    if (time <= 0)
        return {};
    return "/api/theme/preview?id=" + query_value(theme.id) + (control_center ? "&kind=cc&v=" : "&kind=home&v=") +
           std::to_string(time);
}

bool is_scene_path(std::string_view path)
{
    return path.find("&kind=") != std::string_view::npos; // (an id's own '&' is escaped)
}

} // namespace themes
