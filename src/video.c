/* MP4 videos (.mp4), such as the welcome hub's moving backgrounds.

   A replacement keeps the codec of the console's own (H.264 or HEVC). The file's boxes must fill it exactly, and
   each track's tables must agree with each other and point inside the file: how many samples, their sizes, which
   chunk each is in and where that starts. Those are what a player indexes with. The compressed pictures aren't
   decoded. Only the index (the moov box) is read into memory. */

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <sys/stat.h>

#include "media.h"

#define MOOV_MAX   (16u << 20)
#define MOST_BOXES 4096
#define MOST_TRACKS 8

typedef struct { size_t from, to; } span_t;   /* a box's contents */

static uint32_t be16(const uint8_t *p) { return (uint32_t)p[0] << 8 | p[1]; }
static uint32_t be32(const uint8_t *p) { return be16(p) << 16 | be16(p + 2); }
static uint64_t be64(const uint8_t *p) { return (uint64_t)be32(p) << 32 | be32(p + 4); }

/* The boxes in `in`, one after the other to its end: how many are of `type` (the first in *out), or -1 if damaged. */
static int
boxes(const uint8_t *b, span_t in, const char *type, span_t *out) {
  int found = 0, n = 0;
  for(size_t at = in.from; at < in.to;) {
    if(in.to - at < 8 || ++n > MOST_BOXES) return -1;
    uint32_t size = be32(b + at);
    if(size < 8 || size > in.to - at) return -1;
    if(!memcmp(b + at + 4, type, 4) && !found++) *out = (span_t){at + 8, at + size};
    at += size;
  }
  return found;
}

/* A table with a count and entries of `each` bytes after `head` bytes of its own: the count, or -1. */
static int64_t
table(const uint8_t *b, span_t t, size_t head, size_t each) {
  if(t.to - t.from < head + 4) return -1;
  uint32_t n = be32(b + t.from + head);
  return n <= (t.to - t.from - head - 4) / each ? (int64_t)n : -1;
}

/* The decoder's settings (avcC, hvcC): each parameter set in them inside the box. */
static int
settings_ok(const uint8_t *p, size_t n, int codec) {
  size_t at = codec == VIDEO_H264 ? 5 : 22;
  if(n <= at || p[0] != 1) return 0;
  for(int round = 0, rounds = codec == VIDEO_H264 ? 2 : p[at++]; round < rounds; round++) {
    uint32_t sets;
    if(codec == VIDEO_H264) {
      if(at >= n) return 0;
      sets = round ? p[at] : p[at] & 31;
      if(!sets) return 0;
      at++;
    } else {
      if(n - at < 3) return 0;
      sets = be16(p + at + 1);
      at += 3;
    }
    for(uint32_t i = 0; i < sets; i++) {
      if(n - at < 2 || be16(p + at) > n - at - 2) return 0;
      at += 2 + be16(p + at);
    }
  }
  return 1;
}

/* One track. 0, or -1 if damaged; *codec is set for a video track (0: one the console's own videos don't use). */
static int
track(const uint8_t *b, span_t trak, uint64_t file, int *videos, int *codec) {
  span_t mdia, hdlr, minf, stbl, stsd, stts, stsc, stsz, chunks, extra;
  if(boxes(b, trak, "mdia", &mdia) != 1 || boxes(b, mdia, "hdlr", &hdlr) != 1 || boxes(b, mdia, "minf", &minf) != 1 ||
     boxes(b, minf, "stbl", &stbl) != 1 || boxes(b, stbl, "stsd", &stsd) != 1 || boxes(b, stbl, "stts", &stts) != 1 ||
     boxes(b, stbl, "stsc", &stsc) != 1 || boxes(b, stbl, "stsz", &stsz) != 1 || hdlr.to - hdlr.from < 12) return -1;
  int wide = 0;
  if(boxes(b, stbl, "stco", &chunks) != 1) {
    if(boxes(b, stbl, "co64", &chunks) != 1) return -1;
    wide = 1;
  }

  /* What it is coded with. */
  if(stsd.to - stsd.from < 16) return -1;
  uint32_t kinds = be32(b + stsd.from + 4), entry = be32(b + stsd.from + 8);
  if(kinds != 1 || entry < 16 || entry > stsd.to - stsd.from - 8) return -1;
  if(!memcmp(b + hdlr.from + 8, "vide", 4)) {
    const uint8_t *k = b + stsd.from + 12;
    int c = !memcmp(k, "avc1", 4) || !memcmp(k, "avc3", 4) ? VIDEO_H264 : !memcmp(k, "hvc1", 4) || !memcmp(k, "hev1", 4) ? VIDEO_HEVC : 0;
    ++*videos;
    *codec = c;
    if(c) {
      span_t in = {stsd.from + 8 + 86, stsd.from + 8 + entry}, set;
      if(entry < 86 || boxes(b, in, c == VIDEO_H264 ? "avcC" : "hvcC", &set) != 1 ||
         !settings_ok(b + set.from, set.to - set.from, c)) return -1;
    }
  }

  /* How many samples there are, said the same way everywhere. */
  if(stsz.to - stsz.from < 12) return -1;
  uint32_t same = be32(b + stsz.from + 4), samples = be32(b + stsz.from + 8);
  if(!samples || (!same && table(b, stsz, 8, 4) < 0)) return -1;
  int64_t n = table(b, stts, 4, 8);
  uint64_t total = 0;
  for(int64_t i = 0; i < n; i++) total += be32(b + stts.from + 8 + 8 * i);
  if(n < 0 || total != samples) return -1;
  int has = boxes(b, stbl, "ctts", &extra);
  if(has < 0 || has > 1) return -1;
  if(has) {
    n = table(b, extra, 4, 8);
    total = 0;
    for(int64_t i = 0; i < n; i++) total += be32(b + extra.from + 8 + 8 * i);
    if(n < 0 || total != samples) return -1;
  }
  has = boxes(b, stbl, "stss", &extra);
  if(has < 0 || has > 1) return -1;
  if(has) {
    n = table(b, extra, 4, 4);
    uint32_t last = 0;
    for(int64_t i = 0; i < n; i++) {
      uint32_t s = be32(b + extra.from + 8 + 4 * i);
      if(s <= last || s > samples) return -1;
      last = s;
    }
    if(n < 0) return -1;
  }

  /* Each chunk's samples, inside the file. */
  int64_t runs = table(b, stsc, 4, 12), nchunks = table(b, chunks, 4, wide ? 8 : 4), run = 0;
  if(runs < 1 || nchunks < 1 || be32(b + stsc.from + 8) != 1) return -1;
  uint64_t done = 0;
  for(int64_t c = 0; c < nchunks; c++) {
    const uint8_t *r = b + stsc.from + 8 + 12 * run;
    if(run + 1 < runs) {
      uint32_t next = be32(r + 12);
      if(next <= be32(r)) return -1;
      if(next == c + 1) { run++; r += 12; }
    }
    uint32_t per = be32(r + 4);
    if(!per || be32(r + 8) != 1 || per > samples - done) return -1;
    uint64_t at = wide ? be64(b + chunks.from + 8 + 8 * c) : be32(b + chunks.from + 8 + 4 * c), size = (uint64_t)same * per;
    for(uint32_t i = 0; !same && i < per; i++) size += be32(b + stsz.from + 12 + 4 * (done + i));
    if(at > file || size > file - at) return -1;
    done += per;
  }
  return done == samples && run == runs - 1 ? 0 : -1;
}

int
video_check(const char *path, char *why, size_t len) {
  const char *bad = "it isn't an MP4 video";
  uint8_t h[16], *b = NULL;
  struct stat st;
  int fd = open(path, O_RDONLY), codec = 0, videos = 0, media = 0;
  if(fd < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode)) goto done;
  uint64_t file = (uint64_t)st.st_size, at = 0, moov = 0, moov_len = 0;
  for(int n = 0; at < file; n++) {
    if(file - at < 8 || n >= MOST_BOXES || pread(fd, h, 8, (off_t)at) != 8) { bad = "it is cut short or damaged"; goto done; }
    if(!n && memcmp(h + 4, "ftyp", 4)) goto done;
    uint64_t size = be32(h), head = 8;
    if(size == 1) {
      if(file - at < 16 || pread(fd, h + 8, 8, (off_t)at + 8) != 8) { bad = "it is cut short or damaged"; goto done; }
      size = be64(h + 8);
      head = 16;
    } else if(!size) {
      size = file - at;                                      /* the last box may say "to the end" */
    }
    if(size < head || size > file - at) { bad = "it is cut short or damaged"; goto done; }
    if(!memcmp(h + 4, "moof", 4)) { bad = "it is in pieces for streaming: save it as an ordinary MP4"; goto done; }
    if(!memcmp(h + 4, "mdat", 4)) media = 1;
    if(!memcmp(h + 4, "moov", 4)) {
      if(moov) { bad = "it is cut short or damaged"; goto done; }
      moov = at + head;
      moov_len = size - head;
    }
    at += size;
  }
  bad = "it is cut short or damaged";
  if(!moov || !media || !moov_len || moov_len > MOOV_MAX || !(b = malloc((size_t)moov_len))) goto done;
  for(size_t got = 0; got < moov_len;) {
    ssize_t r = pread(fd, b + got, (size_t)moov_len - got, (off_t)(moov + got));
    if(r <= 0) goto done;
    got += (size_t)r;
  }
  span_t all = {0, (size_t)moov_len}, trak;
  int tracks = 0;
  bad = "its index is damaged";
  for(size_t p = 0; p < all.to;) {
    if(all.to - p < 8) goto done;
    uint32_t size = be32(b + p);
    if(size < 8 || size > all.to - p) goto done;
    if(!memcmp(b + p + 4, "mvex", 4)) { bad = "it is in pieces for streaming: save it as an ordinary MP4"; goto done; }
    if(!memcmp(b + p + 4, "trak", 4)) {
      trak = (span_t){p + 8, p + size};
      if(++tracks > MOST_TRACKS || track(b, trak, file, &videos, &codec)) goto done;
    }
    p += size;
  }
  if(videos != 1) bad = "it must hold one video track";
  else if(!codec) bad = "it must be H.264 or HEVC video, as the console's own are";
  else bad = NULL;
done:
  if(fd >= 0) close(fd);
  free(b);
  if(bad) snprintf(why, len, "the video can't be used: %s", bad);
  return bad ? -1 : codec;
}
