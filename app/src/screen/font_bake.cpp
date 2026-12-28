// PS5 Themes app - a theme's font, made drawable while the app runs.
// SPDX-License-Identifier: GPL-3.0-or-later
// The steps are the kit's tools/font-baker/bake_font.cpp (Copyright (C) 2026 BlackBearReloaded, GPL-3.0-or-later),
// writing to memory instead of a file.

#include "screen/font_bake.hpp"

#include "gfx/font_format.hpp"
#include "themes/outline.hpp"

#include <atomic>

// stb asserts on a damaged font, which would end the app: note it instead, and give the font up (bake_font).
namespace
{
std::atomic<bool> g_bad_font{false}; // (atomic: main.cpp and the live preview both bake)
}
#define STBTT_assert(x) ((x) ? (void)0 : g_bad_font.store(true))
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function" // (the parts of stb_truetype the baker doesn't use)
#if __has_include("../../third_party/stb/stb_truetype.h")
#include "../../third_party/stb/stb_truetype.h" // in the kit's tree (the console build)
#else
#include "third_party/stb/stb_truetype.h" // beside it (the PC's)
#endif
#pragma GCC diagnostic pop

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <utility>

namespace screen
{
namespace
{

namespace ff = hui::gfx::font_format;

constexpr float kPixelSize = 56.0f;
constexpr int kRange = 8;
constexpr int kAtlas = 1024;

struct Baked
{
    int codepoint = 0, w = 0, h = 0, xoff = 0, yoff = 0, x = 0, y = 0;
    float advance = 0.0f;
    std::vector<unsigned char> bitmap;
};

template <typename T> void put(std::string &out, const T &value)
{
    out.append(reinterpret_cast<const char *>(&value), sizeof(T));
}

// A glyph's distance field, as stbtt_GetGlyphSDF makes it. CFF outlines (the console's SST-*.otf) are drawn by
// themes/outline.cpp: stb's own leaves out their cubic curves.
void glyph_sdf(const stbtt_fontinfo &font, int glyph, float scale, Baked &g)
{
    if (font.cff.size == 0)
    {
        unsigned char *pixels = stbtt_GetGlyphSDF(&font, scale, glyph, kRange, 128, 128.0f / kRange, &g.w, &g.h, &g.xoff,
                                                  &g.yoff);
        if (pixels != nullptr)
            g.bitmap.assign(pixels, pixels + static_cast<std::size_t>(g.w) * g.h);
        stbtt_FreeSDF(pixels, nullptr);
        return;
    }
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    stbtt_GetGlyphBitmapBox(&font, glyph, scale, scale, &x0, &y0, &x1, &y1);
    if (x0 == x1 || y0 == y1)
        return;
    stbtt_vertex *vertices = nullptr;
    const int count = stbtt_GetGlyphShape(&font, glyph, &vertices);
    std::vector<themes::outline::Step> steps;
    for (int i = 0; i < count; ++i)
    {
        const stbtt_vertex &v = vertices[i];
        steps.push_back({static_cast<themes::outline::Step::Kind>(v.type), static_cast<float>(v.x), static_cast<float>(v.y),
                         static_cast<float>(v.cx), static_cast<float>(v.cy), static_cast<float>(v.cx1),
                         static_cast<float>(v.cy1)});
    }
    stbtt_FreeShape(&font, vertices);
    g.xoff = x0 - kRange, g.yoff = y0 - kRange, g.w = x1 - x0 + 2 * kRange, g.h = y1 - y0 + 2 * kRange;
    g.bitmap = themes::outline::sdf(steps, scale, g.xoff, g.yoff, g.w, g.h, 128.0f / kRange);
}

} // namespace

std::vector<int> interface_codepoints()
{
    std::vector<int> out;
    for (const auto &[first, last] : {std::pair{0x20, 0x7e}, {0xa0, 0x17f}, {0x2010, 0x2027}, {0x2030, 0x203a},
                                      {0x2190, 0x2193}, {0x20ac, 0x20ac}, {0x2122, 0x2122}, {0x2212, 0x2212}})
        for (int c = first; c <= last; ++c)
            out.push_back(c);
    return out;
}

void add_codepoints(std::string_view text, std::vector<int> &out)
{
    for (std::size_t i = 0; i < text.size();)
    {
        const auto c = static_cast<unsigned char>(text[i]);
        const int len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
        if (len == 0 || i + len > text.size())
        {
            ++i;
            continue;
        }
        int cp = len == 1 ? c : c & (0x3f >> (len - 1));
        for (int k = 1; k < len; ++k)
            cp = cp << 6 | (static_cast<unsigned char>(text[i + k]) & 0x3f);
        out.push_back(cp);
        i += len;
    }
}

std::string bake_font(std::string_view ttf, std::vector<int> codepoints)
{
    if (ttf.size() < 12)
        return {};
    // stb reads where the file says to, unchecked: a tail of zeros takes the short overruns of a damaged file.
    std::string padded(ttf);
    padded.append(1u << 20, '\0');
    const auto *data = reinterpret_cast<const unsigned char *>(padded.data());
    stbtt_fontinfo font;
    g_bad_font.store(false);
    const int offset = stbtt_GetFontOffsetForIndex(data, 0);
    if (offset < 0 || !stbtt_InitFont(&font, data, offset))
        return {};
    // TrueType: every glyph must start inside the file (the plugin's check has sized loca itself).
    for (int i = 0; font.cff.size == 0 && i < font.numGlyphs; ++i)
    {
        const unsigned char *at = data + font.loca + i * (font.indexToLocFormat ? 4 : 2);
        const std::uint64_t offset = font.indexToLocFormat
                                         ? std::uint64_t{at[0]} << 24 | at[1] << 16 | at[2] << 8 | at[3]
                                         : 2u * (at[0] << 8 | at[1]);
        if (font.glyf + offset >= ttf.size())
            return {};
    }
    codepoints.push_back(' ');
    std::sort(codepoints.begin(), codepoints.end());
    codepoints.erase(std::unique(codepoints.begin(), codepoints.end()), codepoints.end());
    const float scale = stbtt_ScaleForMappingEmToPixels(&font, kPixelSize);

    std::vector<Baked> glyphs;
    for (const int cp : codepoints)
    {
        const int glyph = stbtt_FindGlyphIndex(&font, cp);
        if (cp != ' ' && glyph == 0)
            continue; // (not in the font: drawn as nothing)
        Baked g;
        g.codepoint = cp;
        int advance = 0, bearing = 0;
        stbtt_GetCodepointHMetrics(&font, cp, &advance, &bearing);
        g.advance = static_cast<float>(advance) * scale;
        glyph_sdf(font, glyph, scale, g);
        if (g_bad_font.load())
            return {};
        glyphs.push_back(std::move(g));
    }

    // Shelf packing, tallest first, one pixel apart.
    std::vector<Baked *> order;
    for (Baked &g : glyphs)
        order.push_back(&g);
    std::sort(order.begin(), order.end(), [](const Baked *a, const Baked *b) { return a->h > b->h; });
    int pen_x = 1, pen_y = 1, shelf = 0;
    for (Baked *g : order)
    {
        if (g->bitmap.empty())
            continue;
        if (pen_x + g->w + 1 > kAtlas)
            pen_x = 1, pen_y += shelf + 1, shelf = 0;
        if (pen_y + g->h + 1 > kAtlas)
            return {}; // (more than a preview's text)
        g->x = pen_x, g->y = pen_y;
        pen_x += g->w + 1;
        shelf = std::max(shelf, g->h);
    }
    const int atlas_height = std::min(kAtlas, pen_y + shelf + 1);
    std::string atlas(static_cast<std::size_t>(kAtlas) * atlas_height, '\0');
    for (const Baked &g : glyphs)
        for (int row = 0; !g.bitmap.empty() && row < g.h; ++row)
            std::memcpy(&atlas[static_cast<std::size_t>(g.y + row) * kAtlas + g.x], g.bitmap.data() + row * g.w,
                        static_cast<std::size_t>(g.w));

    std::vector<ff::Kern> kerns;
    for (const Baked &a : glyphs)
        for (const Baked &b : glyphs)
            if (const int k = stbtt_GetCodepointKernAdvance(&font, a.codepoint, b.codepoint); k != 0)
                kerns.push_back({static_cast<std::uint32_t>(a.codepoint), static_cast<std::uint32_t>(b.codepoint),
                                 static_cast<float>(k) * scale});
    int ascent = 0, descent = 0, line_gap = 0;
    stbtt_GetFontVMetrics(&font, &ascent, &descent, &line_gap);
    ff::Header header{};
    header.magic = ff::kMagic;
    header.version = ff::kVersion;
    header.atlas_width = static_cast<std::uint16_t>(kAtlas);
    header.atlas_height = static_cast<std::uint16_t>(atlas_height);
    header.pixel_size = kPixelSize;
    header.sdf_range = static_cast<float>(kRange);
    header.ascent = static_cast<float>(ascent) * scale;
    header.descent = static_cast<float>(descent) * scale;
    header.line_gap = static_cast<float>(line_gap) * scale;
    header.glyph_count = static_cast<std::uint32_t>(glyphs.size());
    header.kern_count = static_cast<std::uint32_t>(kerns.size());

    if (g_bad_font.load())
        return {};
    std::string out;
    put(out, header);
    std::sort(glyphs.begin(), glyphs.end(), [](const Baked &a, const Baked &b) { return a.codepoint < b.codepoint; });
    for (const Baked &g : glyphs)
    {
        ff::Glyph record{};
        record.codepoint = static_cast<std::uint32_t>(g.codepoint);
        record.x = static_cast<std::uint16_t>(g.x);
        record.y = static_cast<std::uint16_t>(g.y);
        record.w = static_cast<std::uint16_t>(g.w);
        record.h = static_cast<std::uint16_t>(g.h);
        record.offset_x = static_cast<float>(g.xoff);
        record.offset_y = static_cast<float>(g.yoff);
        record.advance = g.advance;
        put(out, record);
    }
    std::sort(kerns.begin(), kerns.end(), [](const ff::Kern &a, const ff::Kern &b) {
        return a.first != b.first ? a.first < b.first : a.second < b.second;
    });
    for (const ff::Kern &k : kerns)
        put(out, k);
    out += atlas;
    return out;
}

} // namespace screen
