#include "../../src/png.c"

#include "unit.h"

static char w_[300];
static int one(const char *path, const uint8_t *b, size_t n, char *why) { (void)path; return png_check_mem(b, n, why, 300); }
static void whole(void) { unit_media("png", ".png", one); }

static int use(const uint8_t *b, size_t n) { uint32_t w, h; free(png_decode_rgba(b, n, &w, &h)); png_frames(b, n); return png_check_mem(b, n, w_, sizeof(w_)); }
static void
damaged(void) {   /* every byte is under a checksum */
  static const char *const f[] = { "ok-6-8-0.png", "ok-3-4-1.png", "ok-moving.png" };
  for(int i = 0; i < 3; i++) { char p[100]; size_t n; int cut; snprintf(p, sizeof(p), "/tmp/media/png/%s", f[i]); uint8_t *b = unit_load(p, &n); CHECK_INT(unit_hurt(b, n, 1, use, &cut), 0); CHECK_INT(cut, 0); free(b); }
}

static int against(const char *a, const char *b) {
  size_t an, bn; char p[200];
  snprintf(p, sizeof(p), "/tmp/media/png/%s", a); uint8_t *s = unit_load(p, &an);
  snprintf(p, sizeof(p), "/tmp/media/png/%s", b); uint8_t *c = unit_load(p, &bn);
  int rc = png_check_against(s, an, c, bn, w_, sizeof(w_));
  free(s); free(c);
  return rc;
}
static void
like_the_consoles(void) {
  static const char *const same[][2] = { { "ok-6-8-0.png", "ok-6-8-0.png" }, { "ok-6-8-0.png", "ok-filter4.png" }, { "ok-6-8-0.png", "ok-split.png" }, { "ok-split.png", "ok-6-8-0.png" }, { "ok-moving.png", "ok-moving.png" }, { "ok-3-8-0.png", "ok-palette-filter3.png" } };
  static const char *const not[][2] = { { "ok-6-8-0.png", "ok-2-8-0.png" }, { "ok-6-8-0.png", "ok-1x1-6-8-0.png" }, { "ok-6-8-0.png", "ok-text.png" }, { "ok-text.png", "ok-6-8-0.png" }, { "ok-6-8-0.png", "ok-moving.png" }, { "ok-moving.png", "ok-6-8-0.png" }, { "ok-moving.png", "ok-moving-one.png" }, { "ok-6-8-0.png", "no-filter5.png" }, { "ok-6-8-0.png", "no-empty.png" }, { "no-empty.png", "ok-6-8-0.png" }, { "ok-6-8-0.png", "ok-after-the-end.png" }, { "ok-6-8-0.png", "ok-stored.png" }, { "ok-6-8-0.png", "no-two-runs.png" }, { "ok-6-8-0.png", "no-idat.png" }, { "no-idat.png", "ok-6-8-0.png" } };
  for(size_t i = 0; i < sizeof(same) / sizeof(*same); i++) { int rc = against(same[i][0], same[i][1]); if(rc) printf("  %s: %s\n", same[i][1], w_); CHECK_INT(rc, 0); }
  for(size_t i = 0; i < sizeof(not) / sizeof(*not); i++) { int rc = against(not[i][0], not[i][1]); if(!rc) printf("  let in: %s for %s\n", not[i][1], not[i][0]); CHECK_INT(rc, -1); }
}

static void
pixels(void) {   /* the same picture under each row filter, and written back in the console's form */
  char p[100];
  for(int t = 2; t <= 6; t += 4) {
    uint32_t w, h, w2, h2;
    size_t n, m;
    snprintf(p, sizeof(p), "/tmp/media/png/ok-%d-8-0.png", t);
    uint8_t *b = unit_load(p, &n), *px = png_decode_rgba(b, n, &w, &h);
    CHECK(px && w == 9 && h == 7);
    if(t == 2) for(int i = 0; i < 63; i++) CHECK_INT(px[i * 4 + 3], 255);
    uint8_t *again = png_encode_like(b, n, px, &m), *px2 = png_decode_rgba(again, m, &w2, &h2);
    CHECK(px2 && w2 == w && h2 == h && !memcmp(px, px2, 252));
    CHECK_INT(png_check_against(b, n, again, m, w_, sizeof(w_)), 0);
    free(b); free(px); free(again); free(px2);
  }
  static const char *const no[] = { "ok-0-8-0.png", "ok-6-16-0.png", "ok-6-8-1.png", "ok-3-8-0.png", "no-filter5.png", "no-w0.png", "no-large.png", "no-empty.png", "no-idat.png", "no-adler.png", "no-two-runs.png", "no-z-cut.png" };
  for(int i = 0; i < 12; i++) { uint32_t w, h; size_t n, m; static uint8_t px[9 * 7 * 4]; snprintf(p, sizeof(p), "/tmp/media/png/%s", no[i]); uint8_t *b = unit_load(p, &n); uint8_t *o = png_decode_rgba(b, n, &w, &h); if(o) printf("  read: %s\n", no[i]); CHECK(!o); if(i < 4 || i == 5 || i == 6 || i == 7 || i == 8) CHECK(!png_encode_like(b, n, px, &m)); free(o); free(b); }
  /* What each filter means, by the standard, on two rows. */
  static const uint8_t rows[] = { 1, 10, 1, 1, 2, 5, 5, 5, 3, 1, 1, 1, 4, 1, 1, 1 };
  (void)rows;
  CHECK_INT(paeth(1, 2, 3), 1); CHECK_INT(paeth(5, 9, 5), 9); CHECK_INT(paeth(9, 5, 5), 9); CHECK_INT(paeth(10, 20, 15), 15); CHECK_INT(paeth(0, 0, 0), 0); CHECK_INT(paeth(255, 0, 255), 0);
  CHECK_INT(adler32((const uint8_t *)"Wikipedia", 9), 0x11E60398); CHECK_INT(adler32((const uint8_t *)"", 0), 1);
  uint8_t *ff = malloc(100000); memset(ff, 0xff, 100000); uint32_t a = 1, s = 0; for(int i = 0; i < 100000; i++) { a = (a + 255) % 65521; s = (s + a) % 65521; } CHECK_INT(adler32(ff, 100000), s << 16 | a); free(ff);
}

static void
frames(void) {
  size_t n;
  uint8_t *b = unit_load("/tmp/media/png/ok-moving.png", &n); CHECK_INT(png_frames(b, n), 3); free(b);
  b = unit_load("/tmp/media/png/ok-6-8-0.png", &n); CHECK_INT(png_frames(b, n), 0); CHECK_INT(png_frames(b, 0), 0); CHECK_INT(png_frames(b, 19), 0); free(b);
}

int main(void) { unit_run("python3 tests/unit/media.py png"); RUN(whole); RUN(damaged); RUN(like_the_consoles); RUN(pixels); RUN(frames); return unit_done(); }
