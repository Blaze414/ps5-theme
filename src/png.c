/* PNG pictures that must match the console's own in every respect but the
   pixels: ShellUI crashed on start with interface pictures whose format had
   changed, so a replacement keeps

     - every chunk other than the image data byte for byte and in the same
       order (header, palette, transparency, colour space, text, ...);
     - the image data as one run of IDAT chunks where the console's is, with
       the same zlib header;
   and its image data must be sound: it decompresses to exactly the size the
   header implies, the Adler-32 checksum is right, every row has a valid
   filter, and in a palette picture every pixel is inside the palette. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fsguard.h"
#include "media.h"


#define PNG_RAW_MAX  (64u << 20)
#define PNG_CHUNKS   4096

typedef struct { size_t at; uint32_t len; char type[5]; } chunk_t;

static const uint8_t png_sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }


/* The chunks of a PNG, each with a valid CRC, ending with IEND: exactly at the end of the data, unless `loose` (some
   games' own pictures have bytes after it, which no decoder reads). The number of chunks, or -1. */
static int
png_chunks_upto(const uint8_t *b, size_t n, chunk_t *out, int loose) {
  if(n < 8 || memcmp(b, png_sig, 8)) return -1;
  size_t pos = 8;
  for(int k = 0; k < PNG_CHUNKS; k++) {
    if(n - pos < 12) return -1;
    uint32_t len = be32(b + pos);
    if(len > n - pos - 12) return -1;
#ifndef FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION   /* (fuzzing gets past the checksum to what follows it) */
    if(crc32_update(0, b + pos + 4, 4 + (size_t)len) != be32(b + pos + 8 + len)) return -1;
#endif
    out[k].at = pos;
    out[k].len = len;
    memcpy(out[k].type, b + pos + 4, 4);
    out[k].type[4] = 0;
    pos += 12 + (size_t)len;
    if(!strcmp(out[k].type, "IEND")) return pos == n || loose ? k + 1 : -1;
  }
  return -1;
}


static int
png_chunks(const uint8_t *b, size_t n, chunk_t *out) { return png_chunks_upto(b, n, out, 0); }


/* The image data from chunk `from` to `to` (exclusive), concatenated, without each one's first `skip` bytes (an
   animation frame's number). */
static uint8_t *
png_data(const uint8_t *b, const chunk_t *c, int from, int to, size_t skip, size_t *len) {
  size_t total = 0;
  for(int i = from; i < to; i++) total += c[i].len - skip;
  uint8_t *out = malloc(total ? total : 1);
  if(!out) return NULL;
  *len = 0;
  for(int i = from; i < to; i++) {
    memcpy(out + *len, b + c[i].at + 8 + skip, c[i].len - skip);
    *len += c[i].len - skip;
  }
  return out;
}


static uint8_t *
png_idat(const uint8_t *b, const chunk_t *c, int from, int to, size_t *len) { return png_data(b, c, from, to, 0, len); }


static uint32_t
adler32(const uint8_t *p, size_t n) {
  uint32_t a = 1, b = 0;
  while(n) {
    size_t step = n < 5552 ? n : 5552;
    n -= step;
    while(step--) { a += *p++; b += a; }
    a %= 65521;
    b %= 65521;
  }
  return b << 16 | a;
}


static int
paeth(int a, int b, int c) {
  int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
  return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}


/* The image data in chunks `from` to `to` of a PNG with a sound IHDR, w by h pixels: one zlib stream that unpacks to exactly the
   size the header implies, with the right checksum and a valid filter on every row; in a palette picture every
   pixel is in the palette. Interlaced pictures (seven smaller ones in a row) too. NULL, or what is wrong. */
static const char *
png_data_check(const uint8_t *b, const chunk_t *c, int nc, int from, int to, size_t skip, uint32_t w, uint32_t h) {
  static const uint8_t pass[7][4] = {{0, 0, 8, 8}, {4, 0, 8, 8}, {0, 4, 4, 8}, {2, 0, 4, 4}, {0, 2, 2, 4}, {1, 0, 2, 2}, {0, 1, 1, 2}};
  static const uint8_t whole[4] = {0, 0, 1, 1};
  const uint8_t *ihdr = b + c[0].at + 8;
  unsigned depth = ihdr[8], type = ihdr[9], lace = ihdr[12];
  static const int channels_of[7] = {1, 0, 3, 1, 2, 0, 4};
  int channels = type < 7 ? channels_of[type] : 0;
  if(!channels || !w || !h || !depth || lace > 1) return "its header is damaged";
  uint64_t bits = (uint64_t)channels * depth, rawlen = 0;
  if((uint64_t)w * h > PNG_RAW_MAX) return "it is too large to check";
  for(int k = 0; k < (lace ? 7 : 1); k++) {
    const uint8_t *a = lace ? pass[k] : whole;
    uint64_t pw = ((uint64_t)w - 1 + a[2] - a[0]) / a[2], ph = ((uint64_t)h - 1 + a[3] - a[1]) / a[3];
    if(w > a[0] && h > a[1]) rawlen += ph * (1 + (pw * bits + 7) / 8);
  }
  if(rawlen > PNG_RAW_MAX) return "it is too large to check";

  const char *bad = NULL;
  size_t zl = 0, used;
  uint8_t *raw = NULL, *z = png_data(b, c, from, to, skip, &zl), *row = NULL;
  if(!z) return "out of memory";
  if(zl < 6 || (z[0] & 15) != 8 || (z[0] >> 4) > 7 || (z[1] & 0x20) || ((z[0] << 8) | z[1]) % 31) {
    bad = "its image data has a damaged zlib header";
    goto done;
  }
  if(!(raw = malloc((size_t)rawlen))) { bad = "out of memory"; goto done; }
  long got = inflate_raw(z + 2, zl - 6, &used, raw, (size_t)rawlen, (size_t)1 << ((z[0] >> 4) + 8));
  if(got != (long)rawlen || used != zl - 6) { bad = "its image data is damaged or the wrong size"; goto done; }
#ifndef FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION
  if(adler32(raw, (size_t)rawlen) != be32(z + zl - 4)) { bad = "its image data is damaged or the wrong size"; goto done; }
#endif

  size_t bpp = bits >= 8 ? (size_t)(bits / 8) : 1, palette = 0;
  for(int k = 0; type == 3 && k < nc; k++) if(!strcmp(c[k].type, "PLTE")) palette = c[k].len / 3;
  row = raw;
  for(int k = 0; k < (lace ? 7 : 1); k++) {
    const uint8_t *a = lace ? pass[k] : whole;
    if(w <= a[0] || h <= a[1]) continue;
    uint32_t pw = (uint32_t)(((uint64_t)w - 1 + a[2] - a[0]) / a[2]), ph = (uint32_t)(((uint64_t)h - 1 + a[3] - a[1]) / a[3]);
    size_t rowbytes = (size_t)((pw * bits + 7) / 8);
    uint8_t *prev = NULL;
    for(uint32_t y = 0; y < ph; y++, row += 1 + rowbytes) {
      uint8_t f = row[0], *cur = row + 1;
      if(f > 4) { bad = "its image data has an invalid row filter"; goto done; }
      for(size_t x = 0; type == 3 && x < rowbytes; x++) {
        int l = x >= bpp ? cur[x - bpp] : 0, u = prev ? prev[x] : 0, ul = prev && x >= bpp ? prev[x - bpp] : 0;
        cur[x] = (uint8_t)(cur[x] + (f == 1 ? l : f == 2 ? u : f == 3 ? (l + u) / 2 : f == 4 ? paeth(l, u, ul) : 0));
      }
      for(uint32_t x = 0; type == 3 && x < pw; x++) {
        size_t bit = (size_t)x * depth;
        unsigned index = (cur[bit / 8] >> (8 - depth - bit % 8)) & ((1u << depth) - 1);
        if(index >= palette) { bad = "it uses colours outside its palette"; goto done; }
      }
      prev = cur;
    }
  }

done:
  free(z);
  free(raw);
  return bad;
}


#define PNG_FRAMES 600
#define PNG_MOVING (64u << 20)   /* pixels in all of an animation's frames: the console's largest is 24 million */

/* How many frames an animated PNG says it has; 0 for a still one. */
uint32_t
png_frames(const uint8_t *b, size_t n) {
  for(size_t at = 8; n >= 20 && !memcmp(b, png_sig, 8) && at <= n - 12;) {
    uint32_t len = be32(b + at);
    if(len > n - at - 12 || !memcmp(b + at + 4, "IDAT", 4)) break;
    if(!memcmp(b + at + 4, "acTL", 4) && len >= 4) return be32(b + at + 8);
    at += 12 + (size_t)len;
  }
  return 0;
}


/* The frames of an animated PNG, whose chunks are otherwise in order: each inside the picture, numbered in order,
   with sound image data of its own, and as many as it says. The first is the still picture (IDAT). */
static const char *
png_frames_check(const uint8_t *b, const chunk_t *c, int nc) {
  static const char damaged[] = "its animation is damaged";
  uint32_t w = be32(b + c[0].at + 8), h = be32(b + c[0].at + 12), said = 0, frames = 0, next = 0, fw = 0, fh = 0;
  uint64_t pixels = 0;
  int waiting = 0, still = 0;   /* a frame's header came, its data hasn't */
  for(int i = 1; i < nc; i++) {
    const uint8_t *d = b + c[i].at + 8;
    if(!strcmp(c[i].type, "acTL")) {
      if(said || frames || still || c[i].len != 8 || !(said = be32(d))) return damaged;
      if(said > PNG_FRAMES) return "its animation has too many frames";
    } else if(!strcmp(c[i].type, "fcTL")) {
      if(!said || waiting || c[i].len != 26 || be32(d) != next++ || ++frames > said) return damaged;
      uint32_t x = be32(d + 12), y = be32(d + 16);
      fw = be32(d + 4);
      fh = be32(d + 8);
      if(!fw || !fh || fw > w || fh > h || x > w - fw || y > h - fh || d[24] > 2 || d[25] > 1) return damaged;
      if(!still && (frames > 1 || fw != w || fh != h)) return damaged;
      if((pixels += (uint64_t)fw * fh) > PNG_MOVING) return "its animation is too large to check";
      waiting = 1;
    } else if(!strcmp(c[i].type, "IDAT")) {
      still = 1;
      if(said && !frames) return damaged;   /* (the console's own all start with it) */
      waiting = 0;
    } else if(!strcmp(c[i].type, "fdAT")) {
      int to = i;
      if(!still || !waiting) return damaged;
      for(; to < nc && !strcmp(c[to].type, "fdAT"); to++) {
        if(c[to].len < 4 || be32(b + c[to].at + 8) != next++) return damaged;
      }
      if(png_data_check(b, c, nc, i, to, 4, fw, fh)) return damaged;
      waiting = 0;
      i = to - 1;
    }
  }
  return frames != said || waiting ? damaged : NULL;
}


/* A PNG on its own, for the pictures that needn't have the console's own chunks: whole, with the chunks a decoder
   needs once each and in order, none it must know that isn't in the standard, and sound image data. */
int
png_check_mem(const uint8_t *b, size_t n, char *why, size_t len) {
  chunk_t *c = malloc(sizeof(chunk_t) * PNG_CHUNKS);
  const char *bad = "it is not complete (a chunk or its checksum is damaged)";
  int nc = c ? png_chunks_upto(b, n, c, 1) : -1, from = -1, to = -1, plte = -1;
  if(nc < 2 || strcmp(c[0].type, "IHDR") || c[0].len != 13) goto done;
  const uint8_t *ihdr = b + c[0].at + 8;
  unsigned depth = ihdr[8], type = ihdr[9];
  int depth_ok = depth == 8 || (depth == 16 && type != 3) || ((depth == 1 || depth == 2 || depth == 4) && (type == 0 || type == 3));
  bad = "its header is damaged";
  if(!depth_ok || ihdr[10] || ihdr[11]) goto done;
  bad = "its parts are out of order, repeated or unknown";
  for(int i = 1; i < nc; i++) {
    if(!strcmp(c[i].type, "IDAT")) {
      if(from < 0) from = i;
      else if(to >= 0) goto done;   /* one run of them */
      continue;
    }
    if(from >= 0 && to < 0) to = i;
    if(!strcmp(c[i].type, "PLTE")) {
      if(plte >= 0 || from >= 0 || !c[i].len || c[i].len % 3 || c[i].len > 768 || type == 0 || type == 4) goto done;
      plte = i;
    } else if(!strcmp(c[i].type, "tRNS")) {
      uint32_t most = type == 0 ? 2 : type == 2 ? 6 : type == 3 && plte >= 0 ? c[plte].len / 3 : 0;
      if(from >= 0 || !c[i].len || c[i].len > most || (type != 3 && c[i].len != most)) goto done;
    } else if(!(c[i].type[0] & 0x20) && strcmp(c[i].type, "IEND")) {
      goto done;   /* a chunk every decoder must know */
    }
  }
  if(from < 0 || (type == 3 && plte < 0)) goto done;
  bad = png_data_check(b, c, nc, from, to, 0, be32(ihdr), be32(ihdr + 4));
  if(!bad) bad = png_frames_check(b, c, nc);
done:
  free(c);
  if(bad) snprintf(why, len, "the PNG can't be used: %s", bad);
  return bad ? -1 : 0;
}


/* A frame's header next to the console's for the same frame: the same length of time, and either the same place, size
   and way of drawing, or the whole picture simply replaced (a picture of yours needn't move where the console's did).
   The numbering is png_frames_check's. */
static int
frame_kept(const uint8_t *s, const uint8_t *c, const uint8_t *ihdr) {
  static const uint8_t whole[8];
  if(memcmp(s + 20, c + 20, 4)) return 0;
  return (!memcmp(s + 4, c + 4, 16) && !memcmp(s + 24, c + 24, 2)) ||
         (!memcmp(c + 4, ihdr, 8) && !memcmp(c + 12, whole, 8) && !c[24] && !c[25]);
}


int
png_check_against(const uint8_t *stock, size_t sl, const uint8_t *cand, size_t cl, char *why, size_t len) {
  chunk_t *sc = malloc(sizeof(chunk_t) * PNG_CHUNKS), *cc = malloc(sizeof(chunk_t) * PNG_CHUNKS);
  uint8_t *sz = NULL, *cz = NULL;
  int ret = -1, ns, nc;
  const char *bad = NULL;

  if(!sc || !cc) { bad = "out of memory"; goto done; }
  if((ns = png_chunks(stock, sl, sc)) < 2 || strcmp(sc[0].type, "IHDR") || sc[0].len != 13) {
    snprintf(why, len, "cannot read the system picture to compare against");
    goto done_why;
  }
  if((nc = png_chunks(cand, cl, cc)) < 0) { bad = "it is not a complete PNG (a chunk or its checksum is damaged)"; goto done; }

  /* The same chunks apart from the image data: one run of IDAT chunks, at
     the same place; everything else byte for byte. An animated one keeps the console's frames: as many, each as long
     (frame_kept), its data (one run of fdAT chunks) its own. */
  int i = 0, j = 0, s_from = -1, s_to = -1, c_from = -1, c_to = -1;
  while(i < ns || j < nc) {
    int s_idat = i < ns && !strcmp(sc[i].type, "IDAT"), c_idat = j < nc && !strcmp(cc[j].type, "IDAT");
    if(s_idat || c_idat) {
      if(!s_idat || !c_idat || s_from >= 0) { bad = "its chunks differ from the console's picture"; goto done; }
      for(s_from = i; i < ns && !strcmp(sc[i].type, "IDAT"); i++) {}
      for(c_from = j; j < nc && !strcmp(cc[j].type, "IDAT"); j++) {}
      s_to = i;
      c_to = j;
      continue;
    }
    if(i < ns && j < nc && s_from >= 0 && !strcmp(sc[i].type, "fdAT") && !strcmp(cc[j].type, "fdAT")) {
      if(cc[j].len < 6 || memcmp(cand + cc[j].at + 12, stock + sc[s_from].at + 8, 2)) {
        bad = "its image data is compressed differently from the console's";
        goto done;
      }
      while(i < ns && !strcmp(sc[i].type, "fdAT")) i++;
      while(j < nc && !strcmp(cc[j].type, "fdAT")) j++;
      continue;
    }
    if(i < ns && j < nc && !strcmp(sc[i].type, "fcTL") && !strcmp(cc[j].type, "fcTL") && sc[i].len == 26 && cc[j].len == 26) {
      if(!frame_kept(stock + sc[i].at + 8, cand + cc[j].at + 8, cand + cc[0].at + 8)) {
        bad = "its animation's timing or frames differ from the console's";
        goto done;
      }
      i++;
      j++;
      continue;
    }
    if(i >= ns || j >= nc || sc[i].len != cc[j].len || memcmp(stock + sc[i].at, cand + cc[j].at, 12 + (size_t)sc[i].len)) {
      bad = "its chunks differ from the console's picture";
      if(i < ns && j < nc && !strcmp(sc[i].type, "IHDR") && !strcmp(cc[j].type, "IHDR")) bad = "its size or pixel format differs";
      goto done;
    }
    i++;
    j++;
  }
  if(s_from < 0) { snprintf(why, len, "cannot read the system picture to compare against"); goto done_why; }

  /* The same zlib header, then a complete stream with the right checksum. */
  size_t szl, czl;
  if(!(sz = png_idat(stock, sc, s_from, s_to, &szl)) || !(cz = png_idat(cand, cc, c_from, c_to, &czl))) {
    bad = "out of memory";
    goto done;
  }
  if(szl < 2 || czl < 6 || memcmp(sz, cz, 2)) { bad = "its image data is compressed differently from the console's"; goto done; }
  if(stock[sc[0].at + 8 + 12]) { bad = "interlaced pictures can't be checked"; goto done; }
  if((bad = png_data_check(cand, cc, nc, c_from, c_to, 0, be32(cand + cc[0].at + 8), be32(cand + cc[0].at + 12)))) goto done;
  if((bad = png_frames_check(cand, cc, nc))) goto done;
  ret = 0;

done:
  if(bad) snprintf(why, len, "not the same kind of PNG as the console's: %s", bad);
done_why:
  free(sc);
  free(cc);
  free(sz);
  free(cz);
  return ret;
}


/* ---- Decoding and writing pictures, for icons the plugin makes by itself ----

   For the icon style of games installed later (autostyle.c): a title's icon is read as pixels, and the styled one
   written back in exactly the console's form. Only 8-bit RGB and RGBA pictures without interlacing, which is what
   the console's game icons are; anything else is left to the manager's page. A title's icon can come from a homebrew
   package, so it is untrusted: its size is capped and it goes through the same inflate as every check. */

#define PNG_DECODE_MAX_SIDE 2048   /* game icons are 512; at most 16 MB of pixels for a hostile one */

/* The picture's pixels as RGBA (alpha 255 for RGB), or NULL. */
uint8_t *
png_decode_rgba(const uint8_t *b, size_t n, uint32_t *ow, uint32_t *oh) {
  chunk_t *c = malloc(sizeof(chunk_t) * PNG_CHUNKS);
  uint8_t *z = NULL, *raw = NULL, *out = NULL;
  int nc = c ? png_chunks(b, n, c) : -1;
  if(nc < 2 || strcmp(c[0].type, "IHDR") || c[0].len != 13) goto done;
  const uint8_t *ihdr = b + c[0].at + 8;
  uint32_t w = be32(ihdr), h = be32(ihdr + 4);
  unsigned depth = ihdr[8], type = ihdr[9], ch = type == 2 ? 3 : type == 6 ? 4 : 0;
  if(!ch || depth != 8 || ihdr[12] || !w || !h || w > PNG_DECODE_MAX_SIDE || h > PNG_DECODE_MAX_SIDE) goto done;
  int from = -1, to = -1;
  for(int i = 0; i < nc; i++) {
    if(strcmp(c[i].type, "IDAT")) { if(from >= 0 && to < 0) to = i; continue; }
    if(from < 0) from = i;
    else if(to >= 0) goto done;   /* IDAT chunks must be one run */
  }
  if(from < 0) goto done;
  if(to < 0) to = nc;
  size_t zl, used, rowbytes = (size_t)w * ch, rawlen = (size_t)h * (1 + rowbytes);
  if(!(z = png_idat(b, c, from, to, &zl)) || zl < 6 || (z[0] & 15) != 8 || ((z[0] << 8) | z[1]) % 31 || (z[1] & 0x20)) goto done;
  if(!(raw = malloc(rawlen))) goto done;
  long got = inflate_raw(z + 2, zl - 6, &used, raw, rawlen, (size_t)1 << (((z[0] >> 4) & 7) + 8));
  if(got != (long)rawlen) goto done;
#ifndef FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION
  if(adler32(raw, rawlen) != be32(z + used + 2)) goto done;
#endif
  if(!(out = malloc((size_t)w * h * 4))) goto done;
  uint8_t *prev = NULL;
  for(uint32_t y = 0; y < h; y++) {
    uint8_t *row = raw + (size_t)y * (1 + rowbytes), f = row[0], *cur = row + 1;
    if(f > 4) { free(out); out = NULL; goto done; }
    for(size_t x = 0; x < rowbytes; x++) {
      int a = x >= ch ? cur[x - ch] : 0, bb = prev ? prev[x] : 0, cc = prev && x >= ch ? prev[x - ch] : 0;
      cur[x] = (uint8_t)(cur[x] + (f == 1 ? a : f == 2 ? bb : f == 3 ? (a + bb) / 2 : f == 4 ? paeth(a, bb, cc) : 0));
    }
    for(uint32_t x = 0; x < w; x++) {
      uint8_t *o = out + ((size_t)y * w + x) * 4;
      o[0] = cur[x * ch]; o[1] = cur[x * ch + 1]; o[2] = cur[x * ch + 2]; o[3] = ch == 4 ? cur[x * ch + 3] : 255;
    }
    prev = cur;
  }
  *ow = w;
  *oh = h;
done:
  free(c);
  free(z);
  free(raw);
  return out;
}

static void
put_be32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }

/* `rgba` (the stock picture's size) as a PNG of exactly the stock's kind: every chunk but the image data copied byte
   for byte and in order, the image data as one IDAT with the stock's zlib header and stored (uncompressed) blocks,
   every row unfiltered. NULL if the stock isn't an 8-bit RGB or RGBA picture without interlacing. */
uint8_t *
png_encode_like(const uint8_t *stock, size_t sl, const uint8_t *rgba, size_t *outlen) {
  chunk_t *c = malloc(sizeof(chunk_t) * PNG_CHUNKS);
  uint8_t *out = NULL, *raw = NULL;
  *outlen = 0;
  int nc = c ? png_chunks(stock, sl, c) : -1;
  if(nc < 2 || strcmp(c[0].type, "IHDR") || c[0].len != 13) goto done;
  const uint8_t *ihdr = stock + c[0].at + 8;
  uint32_t w = be32(ihdr), h = be32(ihdr + 4);
  unsigned type = ihdr[9], ch = type == 2 ? 3 : type == 6 ? 4 : 0;
  if(!ch || ihdr[8] != 8 || ihdr[12] || !w || !h || w > PNG_DECODE_MAX_SIDE || h > PNG_DECODE_MAX_SIDE) goto done;
  int first_idat = -1;
  for(int i = 0; i < nc; i++) if(!strcmp(c[i].type, "IDAT")) { first_idat = i; break; }
  if(first_idat < 0) goto done;
  const uint8_t *zhead = stock + c[first_idat].at + 8;
  if(c[first_idat].len < 2) goto done;
  size_t rowbytes = (size_t)w * ch, rawlen = (size_t)h * (1 + rowbytes);
  if(!(raw = malloc(rawlen))) goto done;
  for(uint32_t y = 0; y < h; y++) {
    uint8_t *row = raw + (size_t)y * (1 + rowbytes);
    row[0] = 0;
    for(uint32_t x = 0; x < w; x++) memcpy(row + 1 + (size_t)x * ch, rgba + ((size_t)y * w + x) * 4, ch);
  }
  size_t blocks = (rawlen + 65534) / 65535, zlen = 2 + rawlen + 5 * blocks + 4;
  size_t total = 8;
  for(int i = 0; i < nc; i++) if(strcmp(c[i].type, "IDAT")) total += 12 + c[i].len;
  total += 12 + zlen;
  if(zlen > 0x7fffffff || !(out = malloc(total))) goto done;
  size_t pos = 8;
  memcpy(out, png_sig, 8);
  for(int i = 0; i < nc; i++) {
    if(!strcmp(c[i].type, "IDAT")) {
      if(i != first_idat) continue;
      put_be32(out + pos, (uint32_t)zlen);
      memcpy(out + pos + 4, "IDAT", 4);
      uint8_t *z = out + pos + 8;
      z[0] = zhead[0]; z[1] = zhead[1];
      size_t at = 2;
      for(size_t done = 0; done < rawlen;) {
        size_t n = rawlen - done > 65535 ? 65535 : rawlen - done;
        z[at] = done + n == rawlen;   /* the last block says so */
        z[at + 1] = (uint8_t)n; z[at + 2] = (uint8_t)(n >> 8); z[at + 3] = (uint8_t)~n; z[at + 4] = (uint8_t)(~n >> 8);
        memcpy(z + at + 5, raw + done, n);
        at += 5 + n;
        done += n;
      }
      put_be32(z + at, adler32(raw, rawlen));
      put_be32(out + pos + 8 + zlen, crc32_update(0, out + pos + 4, 4 + zlen));
      pos += 12 + zlen;
    } else {
      memcpy(out + pos, stock + c[i].at, 12 + (size_t)c[i].len);
      pos += 12 + c[i].len;
    }
  }
  *outlen = pos;
done:
  free(c);
  free(raw);
  if(out && !*outlen) { free(out); out = NULL; }
  return out;
}
