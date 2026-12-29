/* RCO resource containers (RCOF version 0x110): ShellUI keeps its interface
   pictures, sounds, strings and colours in them, in the .rco files of
   /system_ex/vsh_asset.

   Layout: a 0x50-byte header with the offset and size of nine tables (the
   element tree, ID strings, ID integers, strings, wide strings, style IDs,
   integer arrays, float arrays, and last the file table). The tree is a run
   of elements, each 28 bytes (name, attribute count, then parent, previous,
   next, first and last child) plus 16 bytes per attribute (name, type, two
   values). An attribute of type 8 points into the file table: (offset, size).

   A theme may replace one only with the console's own file in which pictures
   were swapped, and the numbers of its shape list changed. Everything but
   the file table's contents and the pointers into it must be byte-identical;
   each PNG must match the console's own in every respect but its pixels
   (png.c), since ShellUI crashed on start with pictures whose format had
   changed; each SVG must keep the console's own <svg> opening byte for byte
   and pass the SVG check; a shape list (shape_check) must keep its names, in
   order, each with a number in range; a colour palette (color_check) must
   keep its names, in order, each with a colour as the console writes them;
   a sound (vag_check) must keep the console's header and ending, be no
   longer and never loop; every other embedded file (strings, the
   controller's vibration patterns) must be unchanged. */

#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <sys/stat.h>

#include "media.h"


#define RCO_MAGIC        "RCOF"
#define RCO_VERSION      0x110
#define RCO_HEADER       0x50
#define RCO_MAX_BYTES    (96ull << 20)
#define RCO_PICTURE_MAX  (8u << 20)
#define ATTR_FILE        8
#define SHAPE_MAX_BYTES  4096
#define SHAPE_MAX_NAMES  64
#define SHAPE_MAX        100.0   /* a corner radius, in pixels at 1080p */
#define SHAPE_RATIO_MAX  10.0    /* a multiplier, such as borderRadiusRatio */
#define COLOR_MAX_BYTES  16384   /* 13.42's palettes are 4143 bytes, 92 names */
#define COLOR_MAX_NAMES  128
#define VAG_HEADER       0x30
#define VAG_FRAME        16
#define VAG_VERSION      0x00020001u

enum { T_TREE, T_IDSTR, T_IDINT, T_STR, T_CHAR, T_STYLE, T_INTARR, T_FLOATARR, T_FILE, T_COUNT };

typedef struct rco {
  uint8_t *b;
  size_t   n;
  uint32_t off[T_COUNT], size[T_COUNT];
} rco_t;


static uint32_t
le32(const uint8_t *p) {
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}


static int
rco_load(const char *path, rco_t *r) {
  struct stat st;
  memset(r, 0, sizeof(*r));
  int fd = open(path, O_RDONLY);
  if(fd < 0) return -1;
  if(fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size < RCO_HEADER || (uint64_t)st.st_size > RCO_MAX_BYTES) {
    close(fd);
    return -1;
  }
  r->b = big_alloc((size_t)st.st_size);
  while(r->b && r->n < (size_t)st.st_size) {
    ssize_t got = read(fd, r->b + r->n, (size_t)st.st_size - r->n);
    if(got <= 0) break;
    r->n += (size_t)got;
  }
  close(fd);
  if(!r->b || r->n != (size_t)st.st_size || memcmp(r->b, RCO_MAGIC, 4) || le32(r->b + 4) != RCO_VERSION) return -1;
  for(int i = 0; i < T_COUNT; i++) {
    r->off[i] = le32(r->b + 8 + 8 * i);
    r->size[i] = le32(r->b + 12 + 8 * i);
    if(r->off[i] < RCO_HEADER || (uint64_t)r->off[i] + r->size[i] > r->n) return -1;
  }
  /* The file table comes last; the tree comes first. */
  if((uint64_t)r->off[T_FILE] + r->size[T_FILE] != r->n || r->off[T_TREE] != RCO_HEADER) return -1;
  return 0;
}


/* A NUL-terminated string at `off` in table `t`, or "" if there is none. */
static const char *
table_str(const rco_t *r, int t, uint32_t off) {
  if(off >= r->size[t]) return "";
  const char *s = (const char *)r->b + r->off[t] + off;
  return memchr(s, 0, r->size[t] - off) ? s : "";
}


/* An element's id: ID strings are stored after a 4-byte element offset. */
static const char *
element_id(const rco_t *r, const uint8_t *el, uint32_t nattr) {
  for(uint32_t i = 0; i < nattr; i++) {
    const uint8_t *a = el + 28 + 16 * i;
    uint32_t type = le32(a + 4);
    if((type == 9 || type == 10) && !strcmp(table_str(r, T_STR, le32(a)), "id")) {
      uint32_t off = le32(a + 8);
      return off <= UINT32_MAX - 4 ? table_str(r, T_IDSTR, off + 4) : "";
    }
  }
  return "";
}


static const char *
element_type(const rco_t *r, const uint8_t *el, uint32_t nattr) {
  for(uint32_t i = 0; i < nattr; i++) {
    const uint8_t *a = el + 28 + 16 * i;
    if(le32(a + 4) == 3 && !strcmp(table_str(r, T_STR, le32(a)), "type")) return table_str(r, T_STR, le32(a + 8));
  }
  return "";
}


/* "8-bit palette" and so on, from a PNG's IHDR (already checked to exist). */
static void
png_format(const uint8_t *png, char *out, size_t size) {
  static const char *const types[] = { "grey", "?", "RGB", "palette", "grey and alpha", "?", "RGBA" };
  unsigned depth = png[24], type = png[25];
  snprintf(out, size, "%u-bit %s%s", depth, type < 7 ? types[type] : "?", png[28] ? ", interlaced" : "");
}


/* The length of an SVG's beginning up to the end of its <svg ...> start tag
   (the XML declaration, comments, and the root element's attributes: its
   size and view box), or 0. */
static size_t
svg_root_end(const uint8_t *d, size_t n) {
  for(size_t i = 0; i + 4 < n; i++) {
    if(memcmp(d + i, "<svg", 4) || (d[i + 4] != ' ' && d[i + 4] != '>' && d[i + 4] != '\n' && d[i + 4] != '\r' && d[i + 4] != '\t')) continue;
    for(size_t k = i + 4; k < n; k++) if(d[k] == '>') return d[k - 1] == '/' ? 0 : k + 1;
    return 0;
  }
  return 0;
}


/* ShellUI's shape list (an entry of type "shape", shape_default on 13.42):
   corner radii by component, as a JSON object of names and numbers only,
   {"button.fill": 1.0, ..., "borderRadiusRatio": 1.0}. Its names and numbers
   in order; the count, or -1 if `d` is not exactly such an object. */
typedef struct { char name[48]; double value; int whole; } shape_t;   /* whole: written as digits only */

static int
shape_parse(const uint8_t *d, size_t n, shape_t *out, int max) {
  size_t i = 0;
  int count = 0;
#define SHAPE_SPACE() while(i < n && (d[i] == ' ' || d[i] == '\t' || d[i] == '\r' || d[i] == '\n')) i++
  SHAPE_SPACE();
  if(i >= n || d[i++] != '{') return -1;
  for(;;) {
    if(count == max) return -1;
    SHAPE_SPACE();
    if(i >= n || d[i++] != '"') return -1;
    size_t k = 0;
    while(i < n && d[i] != '"') {
      if(d[i] < 0x20 || d[i] == '\\' || k + 1 >= sizeof(out->name)) return -1;
      out[count].name[k++] = (char)d[i++];
    }
    if(i++ >= n || !k) return -1;
    out[count].name[k] = 0;
    SHAPE_SPACE();
    if(i >= n || d[i++] != ':') return -1;
    SHAPE_SPACE();
    /* A JSON number: -?digits[.digits][(e|E)[+-]digits] */
    size_t start = i, mark;
    if(i < n && d[i] == '-') i++;
    for(mark = i; i < n && d[i] >= '0' && d[i] <= '9'; i++) {}
    if(i == mark) return -1;
    if(i < n && d[i] == '.') {
      for(mark = ++i; i < n && d[i] >= '0' && d[i] <= '9'; i++) {}
      if(i == mark) return -1;
    }
    if(i < n && (d[i] == 'e' || d[i] == 'E')) {
      if(++i < n && (d[i] == '+' || d[i] == '-')) i++;
      for(mark = i; i < n && d[i] >= '0' && d[i] <= '9'; i++) {}
      if(i == mark) return -1;
    }
    char num[40];
    if(i - start >= sizeof(num)) return -1;
    memcpy(num, d + start, i - start);
    num[i - start] = 0;
    out[count].whole = strspn(num, "0123456789") == i - start;
    out[count++].value = strtod(num, NULL);
    SHAPE_SPACE();
    if(i < n && d[i] == ',') { i++; continue; }
    if(i < n && d[i] == '}') { i++; break; }
    return -1;
  }
  SHAPE_SPACE();
#undef SHAPE_SPACE
  return i == n ? count : -1;
}


/* The theme's shape list against the console's: the same names in the same
   order, each a number from 0 to SHAPE_MAX (SHAPE_RATIO_MAX for a ratio). */
static int
shape_check(const uint8_t *sd, size_t ssize, const uint8_t *cd, size_t csize, const char *id, char *why, size_t len) {
  shape_t s[SHAPE_MAX_NAMES], c[SHAPE_MAX_NAMES];   /* 7 KB: web workers have 512 KB stacks */
  int ns = shape_parse(sd, ssize, s, SHAPE_MAX_NAMES), nc = csize <= SHAPE_MAX_BYTES ? shape_parse(cd, csize, c, SHAPE_MAX_NAMES) : -1;
  if(ns <= 0) {
    snprintf(why, len, "cannot read the system's shapes (%s) to compare against", id);
    return -1;
  }
  if(nc < 0) {
    snprintf(why, len, "shapes %s: not a list of names and numbers like the console's", id);
    return -1;
  }
  for(int i = 0; i < ns || i < nc; i++) {
    if(i >= ns || i >= nc || strcmp(s[i].name, c[i].name)) {
      snprintf(why, len, "shapes %s must keep the console's %d names, in the same order", id, ns);
      return -1;
    }
    double max = strstr(c[i].name, "Ratio") ? SHAPE_RATIO_MAX : SHAPE_MAX;
    if(!(c[i].value >= 0 && c[i].value <= max)) {
      snprintf(why, len, "shapes %s: %s must be a number from 0 to %g", id, c[i].name, max);
      return -1;
    }
  }
  return 1;
}


/* The theme's colour palette against the console's (entries of type "color":
   color_default, and color_ps1 to color_ps4 for the PlayStation 1 to 4
   Appearance themes): the same names in the same order, each a colour as the
   console writes them, a whole number from 0 to 4294967295 (0xAARRGGBB). */
static int
color_check(const uint8_t *sd, size_t ssize, const uint8_t *cd, size_t csize, const char *id, char *why, size_t len) {
  shape_t *s = calloc(2 * COLOR_MAX_NAMES, sizeof(*s)), *c = s ? s + COLOR_MAX_NAMES : NULL;
  if(!s) {
    snprintf(why, len, "out of memory");
    return -1;
  }
  int ns = shape_parse(sd, ssize, s, COLOR_MAX_NAMES), nc = csize <= COLOR_MAX_BYTES ? shape_parse(cd, csize, c, COLOR_MAX_NAMES) : -1;
  int rc = 1;
  if(ns <= 0) {
    snprintf(why, len, "cannot read the system's colours (%s) to compare against", id);
    rc = -1;
  } else if(nc < 0) {
    snprintf(why, len, "colours %s: not a list of names and colours like the console's", id);
    rc = -1;
  }
  for(int i = 0; rc > 0 && (i < ns || i < nc); i++) {
    if(i >= ns || i >= nc || strcmp(s[i].name, c[i].name)) {
      snprintf(why, len, "colours %s must keep the console's %d names, in the same order", id, ns);
      rc = -1;
    } else if(!c[i].whole || !(c[i].value <= 4294967295.0)) {
      snprintf(why, len, "colours %s: %s must be a whole number from 0 to 4294967295 (0xAARRGGBB)", id, c[i].name);
      rc = -1;
    }
  }
  free(s);
  return rc;
}


/* An interface sound (an entry of type "sound/vag": snd_focus_move, the
   navigation sound, and 106 others on 13.42) against the console's. They are
   Sony's HEVAG: a 48-byte big-endian header ("VAGp", version 0x00020001, the
   data size at 12, the sample rate at 16, the channel count at 0x1E, a name
   at 0x20), then 16-byte frames, one per channel in turn, each a shift and
   one of 128 predictors, a flag, and 28 4-bit samples. All 107 of 13.42's
   are laid out alike, and a theme's sound must be too, byte for byte where
   the console's bytes don't depend on the sound: its header apart from the
   data size, its silent opening frames and its closing frames (flag 7).
   In between, every frame is flagged 0 (never a loop mark) except each
   channel's last sound frame (1), with a shift of at most 12 and one of the
   128 predictors; and it is no longer than the console's sound.
   The controller's vibration patterns (ids ending in _vibration: the
   DualSense plays them on its haptic motors) stay the console's own. */
static uint32_t
be32(const uint8_t *p) {
  return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | (uint32_t)p[3];
}

static int
vag_check(const uint8_t *sd, size_t ssize, const uint8_t *cd, size_t csize, const char *id, char *why, size_t len) {
  size_t idlen = strlen(id);
  if(idlen >= 10 && !strcmp(id + idlen - 10, "_vibration")) {
    snprintf(why, len, "sound %s drives the controller's vibration and can't be changed", id);
    return -1;
  }
  unsigned ch = ssize >= VAG_HEADER ? (sd[0x1e] ? sd[0x1e] : 1) : 0;
  if(ssize < VAG_HEADER + 3 * VAG_FRAME || memcmp(sd, "VAGp", 4) || be32(sd + 4) != VAG_VERSION || ch > 2 ||
     be32(sd + 12) != ssize - VAG_HEADER || (ssize - VAG_HEADER) % (VAG_FRAME * ch) || !be32(sd + 16)) {
    snprintf(why, len, "sound %s is in a format this plugin can't change", id);
    return -1;
  }
  if(csize < VAG_HEADER || memcmp(cd, sd, 12) || memcmp(cd + 16, sd + 16, VAG_HEADER - 16)) {
    snprintf(why, len, "sound %s must keep the console's own header (format, sample rate, channels and name)", id);
    return -1;
  }
  size_t data = csize - VAG_HEADER, group = VAG_FRAME * ch;
  if(be32(cd + 12) != data || data % group || data / group < 3) {
    snprintf(why, len, "sound %s is damaged: its data doesn't match its header", id);
    return -1;
  }
  if(csize > ssize) {
    double most = (double)((ssize - VAG_HEADER) / group) * 28 / be32(sd + 16);
    snprintf(why, len, "sound %s is longer than the console's (%.2f s at most)", id, most);
    return -1;
  }
  size_t groups = data / group;
  /* Byte for byte the console's: its silent opening frames and its closing ones. */
  if(memcmp(cd + VAG_HEADER, sd + VAG_HEADER, group)) {
    snprintf(why, len, "sound %s must start as the console's does", id);
    return -1;
  }
  if(memcmp(cd + csize - group, sd + ssize - group, group)) {
    snprintf(why, len, "sound %s must play once and end as the console's do", id);
    return -1;
  }
  for(size_t g = 1; g + 1 < groups; g++) {
    for(unsigned c = 0; c < ch; c++) {
      const uint8_t *f = cd + VAG_HEADER + g * group + c * VAG_FRAME;
      unsigned shift = f[0] & 15, predictor = (f[1] & 0xf0) | f[0] >> 4, flag = f[1] & 15;
      if(flag != (g + 2 == groups ? 1u : 0u)) {
        snprintf(why, len, "sound %s must play once and end as the console's do", id);
        return -1;
      }
      if(shift > 12 || predictor > 127) {
        snprintf(why, len, "sound %s is damaged at %.3f s", id, (double)(g * 28) / be32(sd + 16));
        return -1;
      }
    }
  }
  return 1;
}


/* One embedded file of `c` against the same one in `s`. 1 if it is a
   changed picture, shape list, palette or sound, 0 if unchanged, -1 (with `why`) if not
   allowed. */
static int
check_embedded(const rco_t *s, const rco_t *c, const char *ename, const char *etype, const char *id,
               uint32_t soff, uint32_t ssize, uint32_t coff, uint32_t csize, char *why, size_t len) {
  if((uint64_t)soff + ssize > s->size[T_FILE]) {
    snprintf(why, len, "cannot read the system file to compare against");
    return -1;
  }
  if(coff % 16 || (uint64_t)coff + csize > c->size[T_FILE]) {
    snprintf(why, len, "damaged resource file: %s points outside its data", id);
    return -1;
  }
  const uint8_t *sd = s->b + s->off[T_FILE] + soff, *cd = c->b + c->off[T_FILE] + coff;
  if(ssize == csize && !memcmp(sd, cd, ssize)) return 0;

  /* What a picture is comes from its bytes, not its declared type: some
     "texture/svg" entries hold PNG data (13.42's app tile placeholders). */
  static const uint8_t png_sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
  int is_texture = !strcmp(ename, "texture") && (!strcmp(etype, "texture/png") || !strcmp(etype, "texture/svg"));
  int stock_png = ssize >= 8 && !memcmp(sd, png_sig, 8);
  if(is_texture && stock_png) {
    char detail[160];
    if(csize > RCO_PICTURE_MAX || png_check_against(sd, ssize, cd, csize, detail, sizeof(detail))) {
      if(csize > RCO_PICTURE_MAX) snprintf(detail, sizeof(detail), "too large");
      image_info_t want;
      char format[48] = "";
      if(!image_probe_mem(sd, ssize, &want) && ssize >= 29) {
        png_format(sd, format, sizeof(format));
        snprintf(why, len, "picture %s (a %ux%u PNG, %s) is %s", id, want.width, want.height, format, detail);
      } else {
        snprintf(why, len, "picture %s is %s", id, detail);
      }
      return -1;
    }
    return 1;
  }
  size_t root = is_texture && !stock_png ? svg_root_end(sd, ssize) : 0;
  if(root) {
    char svg_why[160];
    if(csize > RCO_PICTURE_MAX || svg_check_mem(cd, csize, svg_why, sizeof(svg_why))) {
      snprintf(why, len, "picture %s: %s", id, csize > RCO_PICTURE_MAX ? "too large" : svg_why);
      return -1;
    }
    if(csize < root || memcmp(cd, sd, root)) {
      snprintf(why, len, "picture %s must keep the console's own <svg> opening, byte for byte", id);
      return -1;
    }
    return 1;
  }
  if(!strcmp(ename, "file") && !strcmp(etype, "shape")) return shape_check(sd, ssize, cd, csize, id, why, len);
  if(!strcmp(ename, "file") && !strcmp(etype, "color")) return color_check(sd, ssize, cd, csize, id, why, len);
  if(!strcmp(ename, "sounddata") && !strcmp(etype, "sound/vag")) return vag_check(sd, ssize, cd, csize, id, why, len);
  snprintf(why, len, "only pictures, sounds, shapes and colours can be changed in a resource file (%s %s differs)", ename, id);
  return -1;
}


int
rco_validate(const char *cand, const char *stock, char *why, size_t len) {
  rco_t s, c;
  int ret = -1;

  if(rco_load(stock, &s)) {
    snprintf(why, len, "cannot read the system file to compare against");
    goto done_s;
  }
  if(rco_load(cand, &c)) {
    snprintf(why, len, "not a resource file (.rco) of this kind");
    goto done;
  }

  /* The same header, apart from the file table's size. */
  uint8_t head[RCO_HEADER];
  memcpy(head, c.b, RCO_HEADER);
  memcpy(head + 12 + 8 * T_FILE, s.b + 12 + 8 * T_FILE, 4);
  const char *mismatch = "must be this console's own resource file with only pictures changed";
  if(memcmp(head, s.b, RCO_HEADER)) {
    snprintf(why, len, "%s", mismatch);
    goto done;
  }

  /* Every byte before the file table must match, apart from the pointers
     into it; each embedded file is then checked. Elements are stored one
     after another, as the tree's size accounts for. */
  const uint8_t *tree = s.b + s.off[T_TREE];
  size_t tsize = s.size[T_TREE], pos = RCO_HEADER;
  for(size_t at = 0; at < tsize;) {
    if(tsize - at < 28) {
      snprintf(why, len, "cannot read the system file to compare against");
      goto done;
    }
    const uint8_t *el = tree + at;
    uint32_t nattr = le32(el + 4);
    if(nattr > (tsize - at - 28) / 16) {
      snprintf(why, len, "cannot read the system file to compare against");
      goto done;
    }
    const char *ename = table_str(&s, T_STR, le32(el)), *etype = element_type(&s, el, nattr);
    const char *id = element_id(&s, el, nattr);
    for(uint32_t i = 0; i < nattr; i++) {
      const uint8_t *a = el + 28 + 16 * i;
      if(le32(a + 4) != ATTR_FILE) continue;
      size_t slot = s.off[T_TREE] + at + 28 + 16 * i + 8;
      if(memcmp(c.b + pos, s.b + pos, slot - pos)) {
        snprintf(why, len, "%s", mismatch);
        goto done;
      }
      pos = slot + 8;
      if(check_embedded(&s, &c, ename, etype, id[0] ? id : ename, le32(a + 8), le32(a + 12),
                        le32(c.b + slot), le32(c.b + slot + 4), why, len) < 0) {
        goto done;
      }
    }
    at += 28 + 16 * (size_t)nattr;
  }
  if(memcmp(c.b + pos, s.b + pos, s.off[T_FILE] - pos)) {
    snprintf(why, len, "%s", mismatch);
    goto done;
  }
  ret = 0;

done:
  big_free(c.b);
done_s:
  big_free(s.b);
  return ret;
}


/* ---- The manager's own icons: the console's interface icons (iconid_*), one at a time ----

   The manager draws its list of a theme's parts with the console's own icons, read from the console's interface
   file as it runs: nothing of Sony's is shipped with the plugin. Only the part of the file before its pictures is
   read to find them (about 200 KB of 39 MB on 13.42), once while the file stays the same; each icon is then read on
   its own. */

#define ICON_INDEX_MAX (8u << 20)
#define ICON_MAX_BYTES (1u << 20)   /* a theme's own, a picture inside the console's SVG, can be large */
#define ICON_ID_MAX    64

typedef struct { char id[ICON_ID_MAX]; uint32_t off, size; } icon_ent_t;

/* Two files are kept indexed: the console's own, and the theme's being shown, asked for in turn by one page. */
typedef struct {
  char path[PATH_MAX];
  dev_t dev;
  ino_t ino;
  off_t size;
  time_t mtime;
  uint32_t data_off;     /* where the file table starts */
  icon_ent_t *ents;
  int n;
} icon_index_t;
static pthread_mutex_t icons_lock = PTHREAD_MUTEX_INITIALIZER;
static icon_index_t icon_files[2];
static int icons_last;


static int
read_at(int fd, void *buf, size_t len, off_t at) {
  for(size_t done = 0; done < len;) {
    ssize_t got = pread(fd, (uint8_t *)buf + done, len - done, at + (off_t)done);
    if(got <= 0) return -1;
    done += (size_t)got;
  }
  return 0;
}


/* The icons of the file at `path`, into `x` (the lock held). */
static int
icons_index(icon_index_t *x, const char *path, const struct stat *st) {
  uint8_t head[RCO_HEADER];
  rco_t r;
  int fd = open(path, O_RDONLY);
  if(fd < 0) return -1;
  memset(&r, 0, sizeof(r));
  if(read_at(fd, head, RCO_HEADER, 0) || memcmp(head, RCO_MAGIC, 4) || le32(head + 4) != RCO_VERSION) goto fail;
  for(int i = 0; i < T_COUNT; i++) {
    r.off[i] = le32(head + 8 + 8 * i);
    r.size[i] = le32(head + 12 + 8 * i);
  }
  /* As rco_load expects: the tree first, the file table last, and everything before it small enough to read. */
  if(r.off[T_TREE] != RCO_HEADER || r.off[T_FILE] > ICON_INDEX_MAX ||
     (uint64_t)r.off[T_FILE] + r.size[T_FILE] != (uint64_t)st->st_size) goto fail;
  for(int i = 0; i < T_FILE; i++) {
    if(r.off[i] < RCO_HEADER || (uint64_t)r.off[i] + r.size[i] > r.off[T_FILE]) goto fail;
  }
  r.n = r.off[T_FILE];
  r.b = malloc(r.n);
  if(!r.b || read_at(fd, r.b, r.n, 0)) goto fail;

  int cap = 0, n = 0;
  icon_ent_t *ents = NULL;
  const uint8_t *tree = r.b + r.off[T_TREE];
  size_t tsize = r.size[T_TREE];
  for(size_t at = 0; at + 28 <= tsize;) {
    const uint8_t *el = tree + at;
    uint32_t nattr = le32(el + 4);
    if(nattr > (tsize - at - 28) / 16) break;
    const char *id = element_id(&r, el, nattr);
    if(!strcmp(table_str(&r, T_STR, le32(el)), "texture") && !strncmp(id, "iconid_", 7) && strlen(id) < ICON_ID_MAX) {
      for(uint32_t i = 0; i < nattr; i++) {
        const uint8_t *a = el + 28 + 16 * i;
        uint32_t off = le32(a + 8), size = le32(a + 12);
        if(le32(a + 4) != ATTR_FILE || !size || size > ICON_MAX_BYTES || (uint64_t)off + size > r.size[T_FILE]) continue;
        if(n == cap) {
          icon_ent_t *more = realloc(ents, sizeof(*ents) * (size_t)(cap = cap ? cap * 2 : 512));
          if(!more) { free(ents); goto fail; }
          ents = more;
        }
        snprintf(ents[n].id, sizeof(ents[n].id), "%s", id);
        ents[n].off = off;
        ents[n].size = size;
        n++;
        break;
      }
    }
    at += 28 + 16 * (size_t)nattr;
  }
  free(x->ents);
  x->ents = ents;
  x->n = n;
  x->data_off = r.off[T_FILE];
  snprintf(x->path, sizeof(x->path), "%s", path);
  x->dev = st->st_dev;
  x->ino = st->st_ino;
  x->size = st->st_size;
  x->mtime = st->st_mtime;
  free(r.b);
  close(fd);
  return 0;

fail:
  free(r.b);
  close(fd);
  return -1;
}


int
rco_icon(const char *path, const char *id, uint8_t **out, size_t *len) {
  struct stat st;
  uint32_t off = 0, size = 0, data_off = 0;
  *out = NULL;
  *len = 0;
  if(stat(path, &st) || !S_ISREG(st.st_mode)) return -1;
  pthread_mutex_lock(&icons_lock);
  int at = !strcmp(icon_files[0].path, path) ? 0 : !strcmp(icon_files[1].path, path) ? 1 : !icons_last;
  icon_index_t *x = &icon_files[at];
  int fresh = !strcmp(x->path, path) && x->dev == st.st_dev && x->ino == st.st_ino &&
              x->size == st.st_size && x->mtime == st.st_mtime;
  if(fresh || !icons_index(x, path, &st)) {
    icons_last = at;
    for(int i = 0; i < x->n; i++) {
      if(strcmp(x->ents[i].id, id)) continue;
      off = x->ents[i].off;
      size = x->ents[i].size;
      data_off = x->data_off;
      break;
    }
  }
  pthread_mutex_unlock(&icons_lock);
  if(!size) return -1;
  int fd = open(path, O_RDONLY);
  uint8_t *d = fd < 0 ? NULL : malloc(size);
  if(!d || read_at(fd, d, size, (off_t)data_off + off)) {
    free(d);
    if(fd >= 0) close(fd);
    return -1;
  }
  close(fd);
  *out = d;
  *len = size;
  return 0;
}
