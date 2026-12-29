/* font: the check a replacement font must pass before it is accepted.

   The console keeps its text fonts as OpenType/TrueType files in
   /preinst/common/font (SST for Latin text, others for Arabic, Thai,
   Japanese, Korean and Chinese). A theme may replace one with a font of its
   own; the home screen reads them as it starts. A file that is not really a
   font, is cut short or has a broken table would reach the system's font
   loader unchecked, so this reads the file's structure first, in memory, and
   refuses anything the loader could trip over:

   - the file is a plain TrueType or OpenType (CFF) font. Collections (.ttc)
     and web fonts (WOFF, WOFF2) are not accepted;
   - its table directory fits inside the file, every table lies inside it,
     and none is listed twice;
   - it has the tables every font needs (cmap, head, hhea, hmtx, maxp, name,
     OS/2, post) and its outlines (glyf and loca, or CFF);
   - head, maxp, hhea, hmtx and loca agree with each other about the glyph
     count and sizes;
   - every TrueType glyph's points, flags and instructions lie inside its
     own data, and one made of others is neither endless nor too large;
   - a CFF table's lists (names, glyphs, subroutines) lie inside it, with one
     outline for each glyph;
   - its character map covers the printable ASCII characters, so text on the
     console doesn't come out with gaps.

   Not read: what the glyph programs do (TrueType instructions, CFF
   charstrings) and the layout tables (GSUB, GPOS, kern).

   Nothing here touches the console: it works on bytes it is given and never
   reads outside them, whatever they hold (it is fuzzed). */

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "media.h"

#define FONT_MAX_TABLES 64
#define FONT_MAX_SEGMENTS 32768     /* a format 4 map is at most 65535 bytes of segments */
#define FONT_MAX_GROUPS 100000      /* a format 12 map of the whole of Unicode has far fewer */
#define FONT_MAX_MAPS 8             /* character maps looked at, so a hostile file can't make this slow */
#define FONT_LOW  0x20              /* the characters text needs: space to ~ */
#define FONT_HIGH 0x7e

typedef struct {
  const uint8_t *p;
  size_t n;
} bytes_t;

typedef struct {
  char tag[5];
  uint32_t off, len;
} table_t;

static uint32_t
be16(const uint8_t *p) { return (uint32_t)p[0] << 8 | p[1]; }

static uint32_t
be32(const uint8_t *p) { return be16(p) << 16 | be16(p + 2); }

/* Fail with a plain message. */
static int
no(char *why, size_t len, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

static int
no(char *why, size_t len, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(why, len, fmt, ap);
  va_end(ap);
  return -1;
}

static const table_t *
find(const table_t *t, int n, const char *tag) {
  for(int i = 0; i < n; i++) if(!memcmp(t[i].tag, tag, 4)) return &t[i];
  return NULL;
}

/* The glyph a character map gives for `cp` in the table at [c, c+clen), or 0.
   Reads only inside the table. */
static uint32_t
cmap_glyph(const uint8_t *c, size_t clen, uint32_t sub, uint32_t cp) {
  if(sub + 4 > clen) return 0;
  const uint8_t *s = c + sub;
  size_t room = clen - sub;
  uint32_t fmt = be16(s);
  if(fmt == 4) {
    if(room < 16) return 0;
    uint32_t segx2 = be16(s + 6), seg = segx2 / 2;
    /* endCode[seg], pad, startCode[seg], idDelta[seg], idRangeOffset[seg] */
    if(!seg || seg > FONT_MAX_SEGMENTS || 16 + (size_t)seg * 8 > room) return 0;
    const uint8_t *end = s + 14, *start = end + segx2 + 2, *delta = start + segx2, *range = delta + segx2;
    for(uint32_t i = 0; i < seg; i++) {
      if(cp > be16(end + 2 * i)) continue;
      uint32_t first = be16(start + 2 * i);
      if(cp < first) return 0;
      uint32_t d = be16(delta + 2 * i), r = be16(range + 2 * i);
      if(!r) return (cp + d) & 0xffff;
      size_t at = (size_t)(range + 2 * i - s) + r + 2 * (cp - first);   /* from this entry on */
      if(at + 2 > room) return 0;
      uint32_t g = be16(s + at);
      return g ? (g + d) & 0xffff : 0;
    }
    return 0;
  }
  if(fmt == 12) {
    if(room < 16) return 0;
    uint32_t groups = be32(s + 12);
    if(groups > FONT_MAX_GROUPS || groups > (room - 16) / 12) return 0;
    for(uint32_t i = 0; i < groups; i++) {
      const uint8_t *g = s + 16 + (size_t)i * 12;
      uint32_t lo = be32(g), hi = be32(g + 4);
      if(cp >= lo && cp <= hi) {
        uint64_t glyph = (uint64_t)be32(g + 8) + (cp - lo);
        return glyph > 0xffffffffu ? 0 : (uint32_t)glyph;
      }
    }
    return 0;
  }
  return 0;
}

/* Does the font's character map cover every printable ASCII character? Any
   one Unicode map that does is enough. When none does, *missing is the first
   character the first Unicode map lacks, or 0 if the font has no Unicode map
   this can read. */
static int
cmap_covers_ascii(const uint8_t *c, size_t clen, uint32_t nglyphs, int *missing) {
  *missing = 0;
  if(clen < 4) return 0;
  uint32_t n = be16(c + 2);
  if(n > 64 || 4 + (size_t)n * 8 > clen) return 0;
  int looked = 0;
  for(uint32_t i = 0; i < n && looked < FONT_MAX_MAPS; i++) {
    uint32_t plat = be16(c + 4 + 8 * i), enc = be16(c + 6 + 8 * i), sub = be32(c + 8 + 8 * i);
    if(!(plat == 0 || (plat == 3 && (enc == 1 || enc == 10)))) continue;   /* Unicode maps only */
    if((size_t)sub + 2 > clen || (be16(c + sub) != 4 && be16(c + sub) != 12)) continue;   /* formats this reads */
    looked++;
    int first_missing = 0;
    for(uint32_t cp = FONT_LOW; cp <= FONT_HIGH; cp++) {
      uint32_t g = cmap_glyph(c, clen, sub, cp);
      if(!g || g >= nglyphs) { first_missing = (int)cp; break; }
    }
    if(!first_missing) return 1;
    if(!*missing) *missing = first_missing;
  }
  return 0;
}

/* ---- TrueType outlines ---- */

#define GLYPH_DEPTH  8        /* a glyph made of glyphs made of glyphs ...; real fonts use 2 or 3 */
#define GLYPH_POINTS 65535    /* in one glyph with everything it is made of: what the format can count */

typedef struct { uint32_t points; uint8_t depth, open; } glyph_t;   /* depth 0: not looked at yet */
typedef struct {
  const uint8_t *glyf, *loca;
  size_t glyf_len;
  uint32_t n;
  int wide;              /* loca holds 32-bit offsets */
  glyph_t *g;
} outlines_t;

/* A glyph of its own points: how many, or -1 if any part lies outside its data. */
static int64_t
simple_glyph(const uint8_t *g, size_t n, uint32_t contours) {
  size_t at = 10 + 2 * (size_t)contours, coords = 0;
  if(at + 2 > n) return -1;
  int64_t last = -1;
  for(uint32_t i = 0; i < contours; i++) {
    uint32_t e = be16(g + 10 + 2 * i);
    if((int64_t)e < last) return -1;
    last = e;
  }
  at += 2 + (size_t)be16(g + at);
  if(at > n) return -1;
  for(int64_t left = last + 1; left > 0;) {
    if(at >= n) return -1;
    uint8_t f = g[at++];
    int64_t same = 1;
    if(f & 8) {
      if(at >= n) return -1;
      same += g[at++];
    }
    if(same > left) return -1;
    coords += (size_t)same * ((f & 2 ? 1 : f & 16 ? 0 : 2) + (f & 4 ? 1 : f & 32 ? 0 : 2));
    left -= same;
  }
  return coords <= n - at ? last + 1 : -1;
}

/* Glyph `i` and all it is made of; 0 if sound. Each is worked out once, so its cost can't multiply. */
static int
glyph_check(outlines_t *o, uint32_t i, int level) {
  glyph_t *me = &o->g[i];
  if(me->open) return -1;    /* made of itself */
  if(me->depth) return 0;
  if(level > GLYPH_DEPTH) return -1;
  uint64_t from = o->wide ? be32(o->loca + 4 * (size_t)i) : 2 * (uint64_t)be16(o->loca + 2 * (size_t)i);
  uint64_t to = o->wide ? be32(o->loca + 4 * (size_t)i + 4) : 2 * (uint64_t)be16(o->loca + 2 * (size_t)i + 2);
  if(from > to || to > o->glyf_len) return -1;
  me->depth = 1;
  if(from == to) return 0;   /* nothing to draw */
  const uint8_t *g = o->glyf + from;
  size_t n = (size_t)(to - from), at = 10;
  if(n < 10) return -1;
  uint32_t contours = be16(g);
  if(contours < 0x8000) {
    int64_t points = simple_glyph(g, n, contours);
    if(points < 0) return -1;
    me->points = (uint32_t)points;
    return me->points > GLYPH_POINTS ? -1 : 0;
  }
  me->depth = 0;
  me->open = 1;
  uint64_t points = 0;
  uint32_t flags, deepest = 0;
  do {
    if(n - at < 4) return -1;
    flags = be16(g + at);
    uint32_t part = be16(g + at + 2);
    at += 4 + (flags & 1 ? 4 : 2) + (flags & 8 ? 2 : flags & 0x40 ? 4 : flags & 0x80 ? 8 : 0);
    if(at > n || part >= o->n || glyph_check(o, part, level + 1)) return -1;
    points += o->g[part].points + 1;   /* (an empty part still costs something) */
    if(o->g[part].depth > deepest) deepest = o->g[part].depth;
    if(points > GLYPH_POINTS) return -1;
  } while(flags & 0x20);
  if((flags & 0x100) && (n - at < 2 || be16(g + at) > n - at - 2)) return -1;
  me->open = 0;
  me->points = (uint32_t)points;
  me->depth = (uint8_t)(deepest + 1);
  return me->depth > GLYPH_DEPTH ? -1 : 0;
}


/* ---- CFF outlines ---- */

typedef struct { uint32_t count, size; size_t offs, data, end; } index_t;

/* The INDEX (a list of byte strings) at `at`: every entry inside the table, in order. */
static int
cff_index(const uint8_t *c, size_t n, size_t at, index_t *x) {
  if(at > n || n - at < 2) return -1;
  x->count = be16(c + at);
  x->size = 0;
  x->offs = x->data = x->end = at + 2;
  if(!x->count) return 0;
  if(n - at < 3) return -1;
  x->size = c[at + 2];
  x->offs = at + 3;
  if(!x->size || x->size > 4 || (n - x->offs) / x->size < (size_t)x->count + 1) return -1;
  x->data = x->offs + ((size_t)x->count + 1) * x->size - 1;   /* (offsets count from 1) */
  uint32_t before = 1;
  for(uint32_t i = 0; i <= x->count; i++) {
    uint32_t off = 0;
    for(uint32_t k = 0; k < x->size; k++) off = off << 8 | c[x->offs + (size_t)i * x->size + k];
    if(off < before || (!i && off != 1) || off > n - x->data) return -1;
    before = off;
  }
  x->end = x->data + before;
  return 0;
}

static bytes_t
cff_item(const uint8_t *c, const index_t *x, uint32_t i) {
  uint32_t a = 0, b = 0;
  for(uint32_t k = 0; k < x->size; k++) {
    a = a << 8 | c[x->offs + (size_t)i * x->size + k];
    b = b << 8 | c[x->offs + ((size_t)i + 1) * x->size + k];
  }
  return (bytes_t){c + x->data + a, b - a};
}

enum { OP_CHARSET = 15, OP_CHARSTRINGS = 17, OP_PRIVATE = 18, OP_SUBRS = 19, OP_TYPE = 32 + 6, OP_FDARRAY = 32 + 36,
       OP_FDSELECT = 32 + 37, OP_MOST = 96 };

/* A DICT: for each operator (escaped ones from 32), its last two numbers; -1 in one that was a fraction. */
static int
cff_dict(bytes_t d, int64_t ops[OP_MOST][2]) {
  int64_t last = 0, before = 0;
  int held = 0;
  memset(ops, 0, sizeof(int64_t) * 2 * OP_MOST);
  for(size_t i = 0; i < d.n;) {
    uint32_t b = d.p[i++];
    int64_t v;
    if(b <= 21) {
      if(b == 12) {
        if(i >= d.n) return -1;
        b = 32 + d.p[i++];
      }
      if(b < OP_MOST) { ops[b][0] = before; ops[b][1] = last; }
      held = 0;
      last = before = 0;
      continue;
    }
    if(b == 28 && d.n - i >= 2) { v = (int16_t)be16(d.p + i); i += 2; }
    else if(b == 29 && d.n - i >= 4) { v = (int32_t)be32(d.p + i); i += 4; }
    else if(b == 30) {
      v = -1;
      do { if(i >= d.n) return -1; } while((d.p[i] & 15) != 15 && d.p[i] >> 4 != 15 && ++i);
      i++;
    } else if(b >= 32 && b <= 246) v = (int64_t)b - 139;
    else if(b >= 247 && b <= 250 && i < d.n) v = ((int64_t)b - 247) * 256 + d.p[i++] + 108;
    else if(b >= 251 && b <= 254 && i < d.n) v = -((int64_t)b - 251) * 256 - d.p[i++] - 108;
    else return -1;
    if(++held > 48) return -1;
    before = last;
    last = v;
  }
  return 0;
}

/* The private part a DICT names, and the subroutines that names. */
static int
cff_private(const uint8_t *c, size_t n, const int64_t *where) {
  int64_t len = where[0], off = where[1], ops[OP_MOST][2];
  index_t subrs;
  if(len < 0 || off < 0 || (uint64_t)off > n || (uint64_t)len > n - (size_t)off) return -1;
  if(!len) return 0;
  if(cff_dict((bytes_t){c + off, (size_t)len}, ops) || ops[OP_SUBRS][1] < 0) return -1;
  return ops[OP_SUBRS][1] && cff_index(c, n, (size_t)(off + ops[OP_SUBRS][1]), &subrs) ? -1 : 0;
}

static int
cff_check(const uint8_t *c, size_t n, uint32_t nglyphs) {
  index_t names, tops, strings, global, chars, fonts;
  int64_t top[OP_MOST][2], ops[OP_MOST][2];
  if(n < 4 || c[0] != 1 || c[2] < 4 || cff_index(c, n, c[2], &names) || cff_index(c, n, names.end, &tops) ||
     cff_index(c, n, tops.end, &strings) || cff_index(c, n, strings.end, &global)) return -1;
  if(names.count != 1 || tops.count != 1 || cff_dict(cff_item(c, &tops, 0), top)) return -1;
  if(top[OP_TYPE][1] && top[OP_TYPE][1] != 2) return -1;
  if(top[OP_CHARSTRINGS][1] <= 0 || cff_index(c, n, (size_t)top[OP_CHARSTRINGS][1], &chars) || chars.count != nglyphs) return -1;

  int64_t set = top[OP_CHARSET][1];   /* (0 to 2: one of the format's own) */
  if(set < 0 || (uint64_t)set >= n) return -1;
  if(set > 2) {
    size_t at = (size_t)set + 1, each = c[set] == 0 ? 2 : c[set] == 1 ? 3 : 4;
    if(c[set] > 2) return -1;
    for(uint32_t left = nglyphs - 1; left;) {
      if(at > n || n - at < each) return -1;
      uint32_t covers = each == 2 ? 1 : 1 + (each == 3 ? c[at + 2] : be16(c + at + 2));
      left = covers > left ? 0 : left - covers;
      at += each;
    }
  }

  int64_t array = top[OP_FDARRAY][1], select = top[OP_FDSELECT][1];
  if(!array && !select) return cff_private(c, n, top[OP_PRIVATE]);
  /* A font of several (the Japanese and Korean ones): each one's private part, and which each glyph is in. */
  if(array <= 0 || select <= 0 || (uint64_t)select >= n || cff_index(c, n, (size_t)array, &fonts) || !fonts.count) return -1;
  for(uint32_t i = 0; i < fonts.count; i++) {
    if(cff_dict(cff_item(c, &fonts, i), ops) || cff_private(c, n, ops[OP_PRIVATE])) return -1;
  }
  const uint8_t *s = c + select;
  size_t room = n - (size_t)select;
  if(s[0] == 0) {
    if(room - 1 < nglyphs) return -1;
    for(uint32_t i = 0; i < nglyphs; i++) if(s[1 + i] >= fonts.count) return -1;
    return 0;
  }
  if(s[0] != 3 || room < 8) return -1;
  uint32_t ranges = be16(s + 1);
  if(!ranges || (room - 5) / 3 < ranges || be16(s + 3)) return -1;
  for(uint32_t i = 0; i < ranges; i++) {
    if(be16(s + 6 + 3 * i) <= be16(s + 3 + 3 * i) || s[5 + 3 * i] >= fonts.count) return -1;
  }
  return be16(s + 3 + 3 * ranges) == nglyphs ? 0 : -1;
}


/* 0 if the bytes are a font the console can load; otherwise -1 with a plain
   reason in `why`. */
int
font_check_mem(const uint8_t *buf, size_t n, char *why, size_t len) {
  if(n < 12) return no(why, len, "this file is too short to be a font");
  uint32_t ver = be32(buf);
  int cff;
  if(ver == 0x00010000 || ver == 0x74727565) cff = 0;          /* TrueType */
  else if(ver == 0x4f54544f) cff = 1;                          /* "OTTO": OpenType with CFF outlines */
  else if(ver == 0x74746366) return no(why, len, "font collections (.ttc) are not supported: use a single TTF or OTF font");
  else if(ver == 0x774f4646 || ver == 0x774f4632) return no(why, len, "web fonts (WOFF) are not supported: use a TTF or OTF font");
  else return no(why, len, "this is not a TrueType or OpenType font file");

  uint32_t ntab = be16(buf + 4);
  if(!ntab || ntab > FONT_MAX_TABLES || 12 + (size_t)ntab * 16 > n) {
    return no(why, len, "the font's table list is damaged or incomplete");
  }
  table_t t[FONT_MAX_TABLES];
  for(uint32_t i = 0; i < ntab; i++) {
    const uint8_t *r = buf + 12 + 16 * i;
    memcpy(t[i].tag, r, 4);
    t[i].tag[4] = 0;
    t[i].off = be32(r + 8);
    t[i].len = be32(r + 12);
    if((uint64_t)t[i].off + t[i].len > n || t[i].off < 12 + (size_t)ntab * 16) {
      return no(why, len, "the font file is cut short or damaged (its '%.4s' table lies outside the file)", t[i].tag);
    }
    for(uint32_t k = 0; k < i; k++) {
      if(!memcmp(t[k].tag, t[i].tag, 4)) return no(why, len, "the font lists its '%.4s' table twice", t[i].tag);
    }
  }

  static const char *const need[] = {"cmap", "head", "hhea", "hmtx", "maxp", "name", "OS/2", "post"};
  for(size_t i = 0; i < sizeof(need) / sizeof(*need); i++) {
    if(!find(t, (int)ntab, need[i])) return no(why, len, "the font has no '%s' table, which every font needs", need[i]);
  }
  const table_t *head = find(t, (int)ntab, "head"), *hhea = find(t, (int)ntab, "hhea");
  const table_t *hmtx = find(t, (int)ntab, "hmtx"), *maxp = find(t, (int)ntab, "maxp");
  const table_t *cmap = find(t, (int)ntab, "cmap");

  if(head->len < 54 || be32(buf + head->off + 12) != 0x5f0f3cf5) return no(why, len, "the font's header table is damaged");
  uint32_t em = be16(buf + head->off + 18), locfmt = be16(buf + head->off + 50);
  if(em < 16 || em > 16384) return no(why, len, "the font's size grid (units per em) is %u: it must be 16 to 16384", em);

  if(maxp->len < 6) return no(why, len, "the font's glyph count table is damaged");
  uint32_t mver = be32(buf + maxp->off), nglyphs = be16(buf + maxp->off + 4);
  if(mver != 0x00005000 && mver != 0x00010000) return no(why, len, "the font's glyph count table has an unknown version");
  if(mver == 0x00010000 && maxp->len < 32) return no(why, len, "the font's glyph count table is cut short");
  if(!nglyphs) return no(why, len, "the font has no glyphs");

  if(hhea->len < 36) return no(why, len, "the font's horizontal header is damaged");
  uint32_t nhm = be16(buf + hhea->off + 34);
  if(!nhm || nhm > nglyphs) return no(why, len, "the font's horizontal metrics don't match its glyph count");
  if((uint64_t)hmtx->len < (uint64_t)nhm * 4 + (uint64_t)(nglyphs - nhm) * 2) {
    return no(why, len, "the font's horizontal metrics table is cut short");
  }

  if(cff) {
    const table_t *c = find(t, (int)ntab, "CFF ");
    if(!c) return no(why, len, "an OpenType font with CFF outlines has no 'CFF ' table");
    if(cff_check(buf + c->off, c->len, nglyphs)) return no(why, len, "the font's CFF outline table is damaged");
  } else {
    const table_t *glyf = find(t, (int)ntab, "glyf"), *loca = find(t, (int)ntab, "loca");
    if(!glyf || !loca) return no(why, len, "a TrueType font needs 'glyf' and 'loca' tables for its outlines");
    if(locfmt > 1) return no(why, len, "the font's glyph index format is unknown");
    if((uint64_t)loca->len < (uint64_t)(nglyphs + 1) * (locfmt ? 4 : 2)) {
      return no(why, len, "the font's glyph index table is cut short");
    }
    outlines_t o = {buf + glyf->off, buf + loca->off, glyf->len, nglyphs, (int)locfmt, calloc(nglyphs, sizeof(glyph_t))};
    if(!o.g) return no(why, len, "not enough memory to check the font");
    uint32_t bad = 0;
    while(bad < nglyphs && !glyph_check(&o, bad, 1)) bad++;
    free(o.g);
    if(bad < nglyphs) return no(why, len, "the font's outlines are damaged (glyph %u)", bad);
  }

  int missing;
  if(!cmap_covers_ascii(buf + cmap->off, cmap->len, nglyphs, &missing)) {
    if(missing == ' ') return no(why, len, "the font has no space character: text in it would run together");
    if(missing) {
      return no(why, len, "the font has no '%c': text in it would show gaps. Use a font with the full Latin alphabet, digits and punctuation", missing);
    }
    return no(why, len, "the font has no Unicode character map this tool can read (format 4 or 12)");
  }
  return 0;
}
