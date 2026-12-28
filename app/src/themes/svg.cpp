// PS5 Themes app - the console's own button pictures, drawn into pixels.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "themes/svg.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace themes::svg
{
namespace
{

constexpr int kSub = 4;       // sample rows per pixel row
constexpr int kCurveSteps = 16;
constexpr int kCircleSteps = 72;

struct Paint
{
    bool none = false;
    float r = 0.0f, g = 0.0f, b = 0.0f; // SVG's default fill is black
    float opacity = 1.0f;               // fill-opacity times opacity
    bool even_odd = false;
    float tx = 0.0f, ty = 0.0f; // translate(), its own and its groups'
};

struct Point
{
    float x, y;
};
using Outline = std::vector<std::vector<Point>>; // closed rings

bool space(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == ',';
}

// A number without the C library (the console's strtod is not trusted here, as in json.cpp).
bool number(std::string_view text, std::size_t &at, float &out)
{
    while (at < text.size() && space(text[at]))
        ++at;
    std::size_t i = at;
    double sign = 1.0, value = 0.0;
    if (i < text.size() && (text[i] == '-' || text[i] == '+'))
        sign = text[i++] == '-' ? -1.0 : 1.0;
    bool digits = false;
    while (i < text.size() && text[i] >= '0' && text[i] <= '9')
        value = value * 10.0 + (text[i++] - '0'), digits = true;
    if (i < text.size() && text[i] == '.')
        for (double scale = 0.1; ++i < text.size() && text[i] >= '0' && text[i] <= '9'; scale *= 0.1)
            value += (text[i] - '0') * scale, digits = true;
    if (!digits)
        return false;
    if (i < text.size() && (text[i] == 'e' || text[i] == 'E'))
    {
        std::size_t j = i + 1;
        int esign = 1, exponent = 0;
        if (j < text.size() && (text[j] == '-' || text[j] == '+'))
            esign = text[j++] == '-' ? -1 : 1;
        if (j < text.size() && text[j] >= '0' && text[j] <= '9')
        {
            while (j < text.size() && text[j] >= '0' && text[j] <= '9' && exponent < 100)
                exponent = exponent * 10 + (text[j++] - '0');
            value *= std::pow(10.0, esign * exponent);
            i = j;
        }
    }
    at = i;
    out = static_cast<float>(sign * value);
    return std::isfinite(out);
}

int hex(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

bool colour(std::string_view v, Paint &paint)
{
    if (v == "none")
    {
        paint.none = true;
        return true;
    }
    if (v == "white" || v == "black") // the only names the interface icons use (iconid_list_history)
        v = v == "white" ? "#fff" : "#000";
    if (v.size() != 4 && v.size() != 7)
        return false;
    if (v[0] != '#')
        return false;
    int c[6];
    for (std::size_t i = 1; i < v.size(); ++i)
        if ((c[i - 1] = hex(v[i])) < 0)
            return false;
    const bool short_form = v.size() == 4;
    const auto channel = [&](int k) { return short_form ? c[k] * 17 : c[2 * k] * 16 + c[2 * k + 1]; };
    paint.none = false;
    paint.r = channel(0) / 255.0f;
    paint.g = channel(1) / 255.0f;
    paint.b = channel(2) / 255.0f;
    return true;
}

struct Tag
{
    std::string_view name;
    std::vector<std::pair<std::string_view, std::string_view>> attributes;
    bool closing = false;
    bool empty = false; // <x/>

    std::string_view get(std::string_view key) const
    {
        for (const auto &[k, v] : attributes)
            if (k == key)
                return v;
        return {};
    }
};

// The next tag at or after `at`, skipping comments, declarations and text. False at the end or on bad markup.
bool next_tag(std::string_view text, std::size_t &at, Tag &tag)
{
    for (;;)
    {
        at = text.find('<', at);
        if (at == std::string_view::npos)
            return false;
        if (text.compare(at, 4, "<!--") == 0)
        {
            at = text.find("-->", at);
            if (at == std::string_view::npos)
                return false;
            continue;
        }
        if (text.compare(at, 2, "<?") == 0 || text.compare(at, 2, "<!") == 0)
        {
            at = text.find('>', at);
            if (at == std::string_view::npos)
                return false;
            continue;
        }
        break;
    }
    tag = Tag{};
    std::size_t i = at + 1;
    if (i < text.size() && text[i] == '/')
        tag.closing = true, ++i;
    const std::size_t start = i;
    while (i < text.size() && !space(text[i]) && text[i] != '>' && text[i] != '/')
        ++i;
    tag.name = text.substr(start, i - start);
    for (;;)
    {
        while (i < text.size() && space(text[i]))
            ++i;
        if (i >= text.size())
            return false;
        if (text[i] == '>')
            break;
        if (text[i] == '/' && i + 1 < text.size() && text[i + 1] == '>')
        {
            tag.empty = true;
            ++i;
            break;
        }
        const std::size_t key = i;
        while (i < text.size() && text[i] != '=' && !space(text[i]) && text[i] != '>')
            ++i;
        if (i >= text.size() || text[i] != '=' || i + 1 >= text.size() || (text[i + 1] != '"' && text[i + 1] != '\''))
            return false;
        const char quote = text[i + 1];
        const std::size_t value = i + 2, end = text.find(quote, value);
        if (end == std::string_view::npos)
            return false;
        tag.attributes.emplace_back(text.substr(key, i - key), text.substr(value, end - value));
        i = end + 1;
    }
    at = i + 1;
    return true;
}

// Takes the paint attributes; false for one this can't honour.
bool style(const Tag &tag, Paint &paint)
{
    for (const auto &[key, value] : tag.attributes)
    {
        if (key == "fill")
        {
            if (!colour(value, paint))
                return false;
        }
        else if (key == "fill-opacity" || key == "opacity")
        {
            std::size_t at = 0;
            float o = 1.0f;
            if (!number(value, at, o))
                return false;
            paint.opacity *= std::clamp(o, 0.0f, 1.0f);
        }
        else if (key == "fill-rule")
        {
            if (value != "evenodd" && value != "nonzero")
                return false;
            paint.even_odd = value == "evenodd";
        }
        else if (key == "stroke")
        {
            if (value != "none")
                return false;
        }
        else if (key == "transform") // translate(x[ y]) only: the interface icons place their groups so
        {
            if (!value.starts_with("translate(") || !value.ends_with(")"))
                return false;
            const std::string_view args = value.substr(10, value.size() - 11);
            std::size_t at = 0;
            float x = 0.0f, y = 0.0f;
            if (!number(args, at, x))
                return false;
            if (!number(args, at, y))
                y = 0.0f;
            while (at < args.size() && space(args[at]))
                ++at;
            if (at != args.size())
                return false;
            paint.tx += x, paint.ty += y;
        }
        else if (key == "style" || key == "class" || key == "clip-path" || key == "mask" ||
                 key == "filter" || key == "stroke-dasharray")
            return false;
    }
    return true;
}

void cubic(std::vector<Point> &ring, Point a, Point b, Point c, Point d)
{
    for (int i = 1; i <= kCurveSteps; ++i)
    {
        const float t = static_cast<float>(i) / kCurveSteps, u = 1.0f - t;
        const float w0 = u * u * u, w1 = 3 * u * u * t, w2 = 3 * u * t * t, w3 = t * t * t;
        ring.push_back({w0 * a.x + w1 * b.x + w2 * c.x + w3 * d.x, w0 * a.y + w1 * b.y + w2 * c.y + w3 * d.y});
    }
}

// M L H V C S Z, absolute and relative (the search icon's are relative, with smooth curves).
bool path(std::string_view d, Outline &out)
{
    std::size_t at = 0;
    char command = 0;
    std::vector<Point> ring;
    Point cur{0, 0}, start{0, 0}, last_control{0, 0};
    bool after_curve = false;
    const auto close = [&]
    {
        if (ring.size() >= 3)
            out.push_back(ring);
        ring.clear();
    };
    for (;;)
    {
        while (at < d.size() && space(d[at]))
            ++at;
        if (at >= d.size())
            break;
        const char c = d[at];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))
        {
            if (std::string_view("MmLlHhVvCcSsZz").find(c) == std::string_view::npos)
                return false; // arcs and quadratic curves: not in the interface icons
            command = c;
            ++at;
            if (c == 'Z' || c == 'z')
            {
                close();
                cur = start;
                after_curve = false;
            }
            continue;
        }
        const bool relative = command >= 'a' && command <= 'z';
        const char upper = static_cast<char>(relative ? command - 32 : command);
        const auto point = [&](Point &p) {
            if (!number(d, at, p.x) || !number(d, at, p.y))
                return false;
            if (relative)
                p.x += cur.x, p.y += cur.y;
            return true;
        };
        if (upper == 'M')
        {
            Point p;
            if (!point(p))
                return false;
            close();
            ring.push_back(p);
            cur = start = p;
            command = relative ? 'l' : 'L'; // pairs after a move are lines
            after_curve = false;
            continue;
        }
        if (ring.empty() || upper == 'Z' || command == 0)
            return false; // a shape that doesn't start with a move, or numbers after Z
        if (upper == 'L' || upper == 'H' || upper == 'V')
        {
            Point p = cur;
            float v = 0.0f;
            if (upper == 'L' && !point(p))
                return false;
            if (upper != 'L' && !number(d, at, v))
                return false;
            if (upper == 'H')
                p.x = relative ? cur.x + v : v;
            if (upper == 'V')
                p.y = relative ? cur.y + v : v;
            ring.push_back(p);
            cur = p;
            after_curve = false;
            continue;
        }
        Point c1, c2, end;
        if (upper == 'C' && !point(c1))
            return false;
        if (upper == 'S') // the first control point mirrors the last curve's second, else is the current point
            c1 = after_curve ? Point{2 * cur.x - last_control.x, 2 * cur.y - last_control.y} : cur;
        if (!point(c2) || !point(end))
            return false;
        cubic(ring, cur, c1, c2, end);
        cur = end;
        last_control = c2;
        after_curve = true;
    }
    close();
    return true;
}

bool polygon(std::string_view points, Outline &out)
{
    std::vector<Point> ring;
    std::size_t at = 0;
    for (Point p; number(points, at, p.x);)
    {
        if (!number(points, at, p.y))
            return false;
        ring.push_back(p);
    }
    while (at < points.size() && space(points[at]))
        ++at;
    if (at != points.size() || ring.size() < 3)
        return false;
    out.push_back(std::move(ring));
    return true;
}

bool circle(const Tag &tag, Outline &out)
{
    float cx = 0, cy = 0, r = 0;
    std::size_t a = 0, b = 0, c = 0;
    const auto x = tag.get("cx"), y = tag.get("cy"), radius = tag.get("r");
    if ((!x.empty() && !number(x, a, cx)) || (!y.empty() && !number(y, b, cy)) || !number(radius, c, r) || r < 0)
        return false;
    std::vector<Point> ring;
    for (int i = 0; i < kCircleSteps; ++i)
    {
        const float t = 6.2831853f * static_cast<float>(i) / kCircleSteps;
        ring.push_back({cx + r * std::cos(t), cy + r * std::sin(t)});
    }
    out.push_back(std::move(ring));
    return true;
}

// Coverage of one outline, 0..1 per pixel, sampled kSub times a row and exactly along it.
void cover(const Outline &outline, bool even_odd, int size, float scale, float dx, float dy, std::vector<float> &out)
{
    struct Edge
    {
        float x0, y0, x1, y1;
        int dir;
    };
    std::vector<Edge> edges;
    for (const auto &ring : outline)
        for (std::size_t i = 0; i < ring.size(); ++i)
        {
            const Point &a = ring[i], &b = ring[(i + 1) % ring.size()];
            const float ax = a.x * scale + dx, ay = a.y * scale + dy, bx = b.x * scale + dx, by = b.y * scale + dy;
            if (ay != by)
                edges.push_back(ay < by ? Edge{ax, ay, bx, by, 1} : Edge{bx, by, ax, ay, -1});
        }
    std::fill(out.begin(), out.end(), 0.0f);
    std::vector<std::pair<float, int>> crossings;
    for (int row = 0; row < size * kSub; ++row)
    {
        const float y = (static_cast<float>(row) + 0.5f) / kSub;
        crossings.clear();
        for (const Edge &e : edges)
            if (y >= e.y0 && y < e.y1)
                crossings.emplace_back(e.x0 + (y - e.y0) * (e.x1 - e.x0) / (e.y1 - e.y0), e.dir);
        std::sort(crossings.begin(), crossings.end());
        float *line = out.data() + static_cast<std::size_t>(row / kSub) * static_cast<std::size_t>(size);
        int winding = 0;
        for (std::size_t i = 0; i + 1 < crossings.size(); ++i)
        {
            winding += crossings[i].second;
            const bool inside = even_odd ? ((i + 1) % 2 == 1) : winding != 0;
            if (!inside)
                continue;
            const float a = std::clamp(crossings[i].first, 0.0f, static_cast<float>(size));
            const float b = std::clamp(crossings[i + 1].first, 0.0f, static_cast<float>(size));
            for (int px = static_cast<int>(a); px < size && static_cast<float>(px) < b; ++px)
                line[px] += (std::min(b, px + 1.0f) - std::max(a, static_cast<float>(px))) / kSub;
        }
    }
}

} // namespace

std::optional<std::string> embedded_png(std::string_view text)
{
    constexpr std::string_view mark = "data:image/png;base64,";
    const std::size_t at = text.find(mark);
    if (at == std::string_view::npos)
        return std::nullopt;
    std::string out;
    std::uint32_t bits = 0;
    int held = 0;
    for (std::size_t i = at + mark.size(); i < text.size(); ++i)
    {
        const char c = text[i];
        if (c == '"' || c == '\'' || c == '=')
            return out.size() > 8 && out.compare(0, 4, "\x89PNG") == 0 ? std::optional(out) : std::nullopt;
        const int v = c >= 'A' && c <= 'Z'   ? c - 'A'
                      : c >= 'a' && c <= 'z' ? c - 'a' + 26
                      : c >= '0' && c <= '9' ? c - '0' + 52
                      : c == '+'             ? 62
                      : c == '/'             ? 63
                                             : -1;
        if (v < 0)
            return std::nullopt;
        bits = bits << 6 | static_cast<std::uint32_t>(v);
        if ((held += 6) >= 8)
            out.push_back(static_cast<char>(bits >> (held -= 8) & 0xff));
    }
    return std::nullopt; // cut off
}

std::optional<Image> rasterize(std::string_view text, int size)
{
    if (size < 1 || size > 1024)
        return std::nullopt;
    std::vector<float> premultiplied(static_cast<std::size_t>(size * size) * 4, 0.0f);
    std::vector<float> coverage(static_cast<std::size_t>(size * size), 0.0f);
    std::vector<Paint> stack{Paint{}};
    float scale = 0.0f, dx = 0.0f, dy = 0.0f;
    bool drew = false;
    Tag tag;
    for (std::size_t at = 0; next_tag(text, at, tag);)
    {
        if (tag.closing)
        {
            if (tag.name == "g" && stack.size() > 1)
                stack.pop_back();
            continue;
        }
        if (tag.name == "svg")
        {
            float box[4];
            std::size_t i = 0;
            const auto view = tag.get("viewBox");
            for (float &v : box)
                if (!number(view, i, v))
                    return std::nullopt;
            if (box[2] <= 0 || box[3] <= 0)
                return std::nullopt;
            scale = static_cast<float>(size) / std::max(box[2], box[3]);
            dx = (static_cast<float>(size) - box[2] * scale) / 2 - box[0] * scale;
            dy = (static_cast<float>(size) - box[3] * scale) / 2 - box[1] * scale;
            continue;
        }
        if (tag.name == "title" || tag.name == "desc")
            continue;
        Paint paint = stack.back();
        if (!style(tag, paint))
            return std::nullopt;
        if (tag.name == "g")
        {
            if (!tag.empty)
                stack.push_back(paint);
            continue;
        }
        Outline outline;
        const bool ok = tag.name == "path"      ? path(tag.get("d"), outline)
                        : tag.name == "polygon" ? polygon(tag.get("points"), outline)
                        : tag.name == "circle"  ? circle(tag, outline)
                                                : false;
        if (!ok || scale <= 0.0f)
            return std::nullopt; // another shape, or a shape before the <svg>
        if (paint.none || paint.opacity <= 0.0f)
            continue;
        cover(outline, paint.even_odd, size, scale, dx + paint.tx * scale, dy + paint.ty * scale, coverage);
        for (std::size_t p = 0; p < coverage.size(); ++p)
        {
            const float a = std::min(coverage[p], 1.0f) * paint.opacity;
            float *px = &premultiplied[p * 4];
            px[0] = paint.r * a + px[0] * (1 - a);
            px[1] = paint.g * a + px[1] * (1 - a);
            px[2] = paint.b * a + px[2] * (1 - a);
            px[3] = a + px[3] * (1 - a);
        }
        drew = true;
    }
    if (!drew)
        return std::nullopt;
    Image image{size, size, std::vector<std::uint8_t>(static_cast<std::size_t>(size * size) * 4)};
    for (std::size_t p = 0; p < coverage.size(); ++p)
    {
        const float *px = &premultiplied[p * 4];
        const float a = px[3];
        for (int c = 0; c < 3; ++c)
            image.rgba[p * 4 + c] = static_cast<std::uint8_t>(std::lround(std::clamp(a > 0 ? px[c] / a : 0.0f, 0.0f, 1.0f) * 255));
        image.rgba[p * 4 + 3] = static_cast<std::uint8_t>(std::lround(std::clamp(a, 0.0f, 1.0f) * 255));
    }
    return image;
}

} // namespace themes::svg
