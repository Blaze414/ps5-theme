/* The whole of a JPEG: its parts from start to end, and every block of its picture decoded as far as a decoder that
   trusts nothing goes (codes that exist, coefficients inside their block, restart markers where they belong, all of
   the picture there), in both kinds the console reads: baseline and progressive. The pixels themselves aren't made. */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "media.h"


typedef struct bits { const uint8_t *p, *end; unsigned byte; int left; } bits_t;
typedef struct table { int32_t max[17]; int at[17]; uint8_t value[256]; } table_t;   /* the last code of each length */
typedef struct comp {
  unsigned h, v, wide, high;             /* sampling; its size in blocks */
  unsigned row;                          /* blocks in a row as kept (whole MCUs) */
  uint64_t *set;                         /* progressive: which coefficients of each block aren't 0 so far */
} comp_t;
typedef struct jpeg {
  table_t table[2][4];                   /* DC, AC */
  comp_t comp[3];
  int nc, progressive, seen;
  unsigned across, down, restart;        /* the picture in MCUs */
} jpeg_t;

static unsigned be16(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }


static void
table_set(table_t *t, const uint8_t *count, const uint8_t *value) {
  int code = 0, at = 0;
  memset(t, 0, sizeof(*t));
  for(int k = 1; k <= 16; k++) {
    t->at[k] = at - code;
    code += count[k - 1];
    at += count[k - 1];
    t->max[k] = count[k - 1] ? code - 1 : -1;
    code <<= 1;
  }
  memcpy(t->value, value, (size_t)at);
}


/* The next bit, or -1 at a marker or the end of the file. */
static int
bit(bits_t *in) {
  if(!in->left) {
    if(in->p >= in->end) return -1;
    in->byte = *in->p;
    if(in->byte == 0xff) {
      if(in->end - in->p < 2 || in->p[1]) return -1;
      in->p++;
    }
    in->p++;
    in->left = 8;
  }
  return in->byte >> --in->left & 1;
}


static int
bits(bits_t *in, int count) {
  int v = 0;
  while(count--) {
    int b = bit(in);
    if(b < 0) return -1;
    v = v << 1 | b;
  }
  return v;
}


/* The next coded value, or -1 when there's no such code or no more data. */
static int
code_next(bits_t *in, const table_t *t) {
  int code = 0;
  for(int k = 1; k <= 16; k++) {
    int b = bit(in);
    if(b < 0) return -1;
    code = code << 1 | b;
    if(code <= t->max[k]) return t->value[t->at[k] + code];
  }
  return -1;
}


/* The rest of a block's coefficients from `k` to `to`, each new one after the zeros before it. *run counts the blocks
   still ended by an end-of-band code (progressive only). `set` is NULL for a baseline picture. */
static int
block_ac(bits_t *in, const table_t *t, int k, int to, uint64_t *set, unsigned *run) {
  if(*run) {
    --*run;
    return 0;
  }
  while(k <= to) {
    int rs = code_next(in, t);
    if(rs < 0) return -1;
    int zeros = rs >> 4, size = rs & 15;
    if(!size && zeros < 15) {
      if(!set) return zeros ? -1 : 0;
      int more = bits(in, zeros);
      if(more < 0) return -1;
      *run = (1u << zeros) + (unsigned)more - 1;
      return 0;
    }
    k += zeros;
    if(k > to || bits(in, size) < 0) return -1;
    if(set && size) *set |= 1ull << k;
    k++;
  }
  return 0;
}


/* A later progressive pass over a block: one more bit for each coefficient already there, and new ones between them. */
static int
block_refine(bits_t *in, const table_t *t, int k, int to, uint64_t *set, unsigned *run) {
  while(!*run && k <= to) {
    int rs = code_next(in, t);
    if(rs < 0) return -1;
    int zeros = rs >> 4, size = rs & 15;
    if(size > 1) return -1;
    if(size && bit(in) < 0) return -1;
    if(!size && zeros < 15) {
      int more = bits(in, zeros);
      if(more < 0) return -1;
      *run = (1u << zeros) + (unsigned)more;
      break;
    }
    for(; k <= to; k++) {
      if(*set >> k & 1) {
        if(bit(in) < 0) return -1;
      } else if(--zeros < 0) {
        break;
      }
    }
    if(k > to) return -1;
    if(size) *set |= 1ull << k;
    k++;
  }
  if(*run) {
    for(; k <= to; k++) if((*set >> k & 1) && bit(in) < 0) return -1;
    --*run;
  }
  return 0;
}


static int
frame_set(jpeg_t *j, int nc, unsigned w, unsigned h, int progressive) {
  unsigned most_h = 1, most_v = 1;
  if(!w || !h || (uint64_t)w * h > 64u << 20) return -1;
  for(int k = 0; k < nc; k++) {
    if(j->comp[k].h > most_h) most_h = j->comp[k].h;
    if(j->comp[k].v > most_v) most_v = j->comp[k].v;
  }
  j->nc = nc;
  j->progressive = progressive;
  j->across = (w + 8 * most_h - 1) / (8 * most_h);
  j->down = (h + 8 * most_v - 1) / (8 * most_v);
  for(int k = 0; k < nc; k++) {
    comp_t *c = &j->comp[k];
    c->wide = ((w * c->h + most_h - 1) / most_h + 7) / 8;
    c->high = ((h * c->v + most_v - 1) / most_v + 7) / 8;
    c->row = j->across * c->h;
    if(progressive && !(c->set = calloc((size_t)c->row * j->down * c->v, sizeof(*c->set)))) return -1;
  }
  return 0;
}


/* One scan: its blocks in order, a restart marker where each is due, and only padding after the last. */
static int
scan_check(jpeg_t *j, bits_t *in, int ns, const int *which, const int *dc, const int *ac, unsigned from, unsigned to, unsigned high) {
  unsigned across = j->across, down = j->down, run = 0, restarts = 0, blocks = 0;
  if(ns == 1) {                          /* alone, a component is sent block by block, without the MCUs' padding */
    across = j->comp[which[0]].wide;
    down = j->comp[which[0]].high;
  }
  for(int k = 0; k < ns; k++) blocks += j->comp[which[k]].h * j->comp[which[k]].v;
  if(ns > 1 && blocks > 10) return -1;
  for(unsigned y = 0; y < down; y++) for(unsigned x = 0; x < across; x++) {
    unsigned mcu = y * across + x;
    if(j->restart && mcu && mcu % j->restart == 0) {
      in->left = 0;
      while(in->end - in->p > 2 && in->p[0] == 0xff && in->p[1] == 0xff) in->p++;
      if(in->end - in->p < 2 || in->p[0] != 0xff || in->p[1] != 0xd0 + restarts++ % 8) return -1;
      in->p += 2;
      run = 0;
    }
    for(int k = 0; k < ns; k++) {
      comp_t *c = &j->comp[which[k]];
      unsigned bw = ns == 1 ? 1 : c->h, bh = ns == 1 ? 1 : c->v;
      for(unsigned b = 0; b < bw * bh; b++) {
        uint64_t *set = c->set ? c->set + (size_t)(y * bh + b / bw) * c->row + x * bw + b % bw : NULL;
        if(!from && !high) {
          int size = code_next(in, &j->table[0][dc[k]]);
          if(size < 0 || bits(in, size) < 0) return -1;
        } else if(!from && bit(in) < 0) {
          return -1;
        }
        if(!to) continue;
        const table_t *t = &j->table[1][ac[k]];
        int first = from ? (int)from : 1;
        if(high ? block_refine(in, t, first, (int)to, set, &run) : block_ac(in, t, first, (int)to, set, &run)) return -1;
      }
    }
  }
  for(int k = 0; k < ns && !from; k++) j->seen |= 1 << which[k];
  return 0;
}


static const char *
jpeg_walk(const uint8_t *b, size_t n, jpeg_t *j) {
  static const char damaged[] = "its structure is damaged";
  int nc = 0, progressive = 0, scans = 0, quant = 0, huff[2] = {0, 0};
  uint8_t id[3], tq[3];
  size_t i = 2;
  for(;;) {
    while(i + 1 < n && b[i] == 0xff && b[i + 1] == 0xff) i++;
    if(i + 2 > n || b[i] != 0xff) return i + 2 > n ? "it is cut short" : damaged;
    uint8_t m = b[i + 1];
    i += 2;
    if(m == 0xd9) return !scans ? "it holds no picture" : j->seen != (1 << nc) - 1 ? "part of its picture is missing" : NULL;
    if(m < 0xc0 || (m >= 0xd0 && m <= 0xd8)) return damaged;
    if(i + 2 > n) return "it is cut short";
    size_t len = be16(b + i), end = i + len;
    if(len < 2) return damaged;
    if(end > n) return "it is cut short";
    const uint8_t *p = b + i + 2, *e = b + end;
    if(m == 0xdb) {                                          /* quantisation tables */
      while(p < e) {
        unsigned wide = p[0] >> 4, t = p[0] & 15;
        size_t size = 1 + (wide ? 128u : 64u);
        if(wide > 1 || t > 3 || (size_t)(e - p) < size) return damaged;
        quant |= 1 << t;
        p += size;
      }
    } else if(m == 0xc4) {                                   /* Huffman tables */
      while(p < e) {
        if(e - p < 17) return damaged;
        unsigned ac = p[0] >> 4, t = p[0] & 15, total = 0, room = 1;
        if(ac > 1 || t > 3) return damaged;
        for(int k = 1; k <= 16; k++) {
          room *= 2;
          if(p[k] > room) return damaged;                    /* more codes than fit that length */
          room -= p[k];
          total += p[k];
        }
        if(total > 256 || (size_t)(e - p) < 17 + total) return damaged;
        for(unsigned k = 0; !ac && k < total; k++) if(p[17 + k] > 15) return damaged;
        table_set(&j->table[ac][t], p + 1, p + 17);
        huff[ac] |= 1 << t;
        p += 17 + total;
      }
    } else if(m >= 0xc0 && m <= 0xcf) {                      /* the frame */
      if(m > 0xc2) return "it is a kind of JPEG the console may not read: save it as an ordinary one";
      if(nc || len < 8) return damaged;
      nc = p[5];
      if(p[0] != 8 || (nc != 1 && nc != 3) || len != 8 + 3 * (size_t)nc) {
        nc = 0;
        return "it must be 8-bit, in colour (not CMYK) or grey";
      }
      for(int k = 0; k < nc; k++) {
        const uint8_t *q = p + 6 + 3 * k;
        id[k] = q[0];
        tq[k] = q[2];
        if(!(q[1] >> 4) || (q[1] >> 4) > 4 || !(q[1] & 15) || (q[1] & 15) > 4 || q[2] > 3) return damaged;
        for(int o = 0; o < k; o++) if(id[o] == id[k]) return damaged;
        j->comp[k].h = q[1] >> 4;
        j->comp[k].v = q[1] & 15;
      }
      progressive = m == 0xc2;
      if(frame_set(j, nc, be16(p + 3), be16(p + 1), progressive)) return "its size can't be read";
    } else if(m == 0xdd) {
      if(len != 4) return damaged;
      j->restart = be16(p);
    } else if(m == 0xda) {                                   /* a scan, and its data */
      if(!nc || len < 6 || ++scans > 200) return damaged;
      int ns = p[0];
      if(ns < 1 || ns > nc || len != 6 + 2 * (size_t)ns) return damaged;
      const uint8_t *s = p + 1 + 2 * ns;
      unsigned from = s[0], to = s[1], high = s[2] >> 4, low = s[2] & 15;
      if(progressive ? from > to || to > 63 || (!from && to) || (from && ns != 1) || high > 13 || low > 13
                     : from || to != 63 || s[2]) return damaged;
      int which[3], dcs[3], acs[3];
      for(int k = 0; k < ns; k++) {
        int c = 0;
        while(c < nc && id[c] != p[1 + 2 * k]) c++;
        unsigned dc = p[2 + 2 * k] >> 4, ac = p[2 + 2 * k] & 15;
        if(c == nc || dc > 3 || ac > 3 || !(quant >> tq[c] & 1)) return damaged;
        if((progressive ? !from && !high : 1) && !(huff[0] >> dc & 1)) return damaged;
        if((progressive ? from > 0 : 1) && !(huff[1] >> ac & 1)) return damaged;
        for(int o = 0; o < k; o++) if(which[o] == c) return damaged;
        which[k] = c;
        dcs[k] = (int)dc;
        acs[k] = (int)ac;
      }
      bits_t in = {b + end, b + n, 0, 0};
      if(scan_check(j, &in, ns, which, dcs, acs, from, to, high)) return "its picture data is damaged or cut short";
      end = (size_t)(in.p - b);
    }
    i = end;
  }
}


const char *
jpeg_check(const uint8_t *data, size_t len) {
  jpeg_t *j = calloc(1, sizeof(*j));
  if(!j) return "there isn't enough memory to check it";
  const char *bad = jpeg_walk(data, len, j);
  for(int k = 0; k < 3; k++) free(j->comp[k].set);
  free(j);
  return bad;
}
