#include "../../src/texture.c"

#include "unit.h"

#define T "/tmp/media/texture/"
static int one(const char *path, const uint8_t *b, size_t n, char *why) { texture_info_t t; (void)path; strcpy(why, "no"); return texture_parse(b, n, &t); }
static void
headers(void) {
  texture_info_t t; uint8_t h[148]; int z;
  unit_media("texture", ".dds", one);
  CHECK_INT(texture_info(T "stock.dds", &t, h, &z), 0); CHECK(t.width == 16 && t.height == 16 && t.mips == 5 && t.array == 1 && t.known && !z && !memcmp(h, "DDS ", 4)); CHECK_STR(texture_format_name(&t), "BC7");
  CHECK_INT(texture_info(T "stock.dds.zst", &t, h, &z), 0); CHECK_INT(z, 1);
  CHECK_INT(texture_info(T "ok-dxt5.dds", &t, NULL, NULL), 0); CHECK_STR(texture_format_name(&t), "DXT5");
  CHECK_INT(texture_info("/none", &t, h, &z), -1); CHECK_INT(texture_info(T "cut.dds.zst", &t, h, &z), -1); CHECK_INT(texture_info(T "no-empty.dds", &t, h, &z), -1);
  for(uint32_t f = 0; f < 130; f++) { memset(&t, 0, sizeof(t)); t.dxgi = f; CHECK(texture_format_name(&t)[0]); }
}

static void
like_the_consoles(void) {
  char why[300];
  static const struct { const char *cand, *stock; int rc; } all[] = { { "stock.dds", "stock.dds", 0 }, { "same.dds", "stock.dds", 0 }, { "other.dds", "stock.dds", -1 }, { "mode0.dds", "stock.dds", -1 }, { "no-cut.dds", "stock.dds", -1 }, { "no-more.dds", "stock.dds", -1 }, { "ok-bc1.dds", "stock.dds", -1 }, { "same.dds.zst", "stock.dds", -1 },
    { "same.dds", "stock.dds.zst", -1 }, { "stock.dds.zst", "stock.dds.zst", 0 }, { "same.dds.zst", "stock.dds.zst", 0 }, { "check.dds.zst", "stock.dds.zst", 0 }, { "nosize.dds.zst", "stock.dds.zst", 0 }, { "two.dds.zst", "stock.dds.zst", -1 }, { "junk.dds.zst", "stock.dds.zst", -1 }, { "cut.dds.zst", "stock.dds.zst", -1 }, { "big.dds.zst", "stock.dds.zst", -1 },
    { "no-empty.dds", "stock.dds", -1 }, { "no-empty.dds", "stock.dds.zst", -1 }, { "same.dds", "no-empty.dds", -1 }, { "none", "stock.dds", -1 }, { "same.dds", "none", -1 } };
  for(size_t i = 0; i < sizeof(all) / sizeof(*all); i++) {
    char c[200], s[200];
    snprintf(c, sizeof(c), "/data/ps5-theme/cand"); snprintf(s, sizeof(s), "cp " T "%s /data/ps5-theme/cand 2>/dev/null || rm -f /data/ps5-theme/cand", all[i].cand); unit_run(s);
    snprintf(s, sizeof(s), T "%s", all[i].stock); why[0] = 0;
    int rc = texture_validate(c, s, why, sizeof(why));
    if(rc != all[i].rc) printf("  %s for %s: %s\n", all[i].cand, all[i].stock, why);
    CHECK_INT(rc, all[i].rc); CHECK(!rc || why[0]);
    if(!rc && strstr(s, ".zst")) {   /* it now starts exactly as the console's, and is the same texture still */
      uint8_t a[16], b[16]; size_t an = texture_frame_head(c, a), bn = texture_frame_head(s, b); CHECK(an && an == bn && !memcmp(a, b, an));
      size_t n, m; int z; uint8_t *x = texture_load(c, &n, &z), *y; char o[200]; snprintf(o, sizeof(o), T "%s", all[i].cand); y = texture_load(o, &m, &z); CHECK(x && y && n == m && !memcmp(x, y, n)); big_free(x); big_free(y);
    }
  }
  uint8_t h[16]; CHECK_INT(texture_frame_head(T "stock.dds", h), 0); CHECK_INT(texture_frame_head("/none", h), 0); CHECK_INT(texture_frame_head(T "no-empty.dds", h), 0);
}

static void
blocks(void) {
  uint8_t px[64], b[16] = {0};
  bc7_block(b, px); for(int i = 0; i < 64; i++) CHECK_INT(px[i], 0);      /* the reserved mode: nothing drawn */
  for(int mode = 0; mode < 8; mode++) for(int k = 0; k < 400; k++) {       /* every mode, any bits: only its 64 bytes */
    for(int i = 0; i < 16; i++) b[i] = (uint8_t)rand();
    b[0] = (uint8_t)((b[0] & ~((2 << mode) - 1)) | 1 << mode);
    bc7_block(b, px); if(mode < 4) CHECK_INT(px[3], 255);
  }
  /* mode 6 all of one colour: endpoints 127 with their p-bits: white */
  memset(b, 0xff, 16); b[0] = 0xc0; bc7_block(b, px); CHECK(px[0] == 255 && px[1] == 255 && px[2] == 255 && px[3] == 255);
  static const uint8_t red[8] = { 0, 0xf8, 0x1f, 0, 0xe4, 0, 0, 0 };       /* red, blue, two between: the first four pixels each one */
  bc1_block(red, px); CHECK(px[0] == 255 && !px[1] && !px[2] && px[3] == 255); CHECK(!px[4] && px[6] == 255); CHECK_INT(px[8], 170); CHECK_INT(px[12], 85);
  static const uint8_t hole[8] = { 0x1f, 0, 0, 0xf8, 0xe4, 0, 0, 0 };      /* the smaller first: three colours and nothing */
  bc1_block(hole, px); CHECK_INT(px[3], 255); CHECK_INT(px[15], 0);
}

/* What the encoders write, their decoder gives back near enough; one colour exactly enough. */
static void
written(void) {
  uint8_t px[64], out[16], back[64];
  for(int k = 0; k < 60; k++) {
    for(int i = 0; i < 16; i++) for(int c = 0; c < 4; c++) px[i * 4 + c] = c == 3 ? 255 : (uint8_t)(k < 20 ? k * 13 : k < 40 ? k * 4 + i * (c + 1) : rand());
    bc7_encode_block(px, out); bc7_block(out, back); CHECK_INT(out[0] & 127, 64);
    int worst = 0; for(int i = 0; i < 64; i++) { int d = abs(px[i] - back[i]); if(d > worst) worst = d; }
    if(k < 20) CHECK(worst <= 1); else if(k < 40) CHECK(worst <= 12);
    bc1_encode_block(px, out); bc1_block(out, back); worst = 0; for(int i = 0; i < 64; i++) { int d = abs(px[i] - back[i]); if(d > worst) worst = d; }
    if(k < 20) CHECK(worst <= 8);
    CHECK_INT(back[3], 255);
  }
  CHECK_INT(round_half_up(0.5), 1); CHECK_INT(round_half_up(0.49), 0); CHECK_INT(clampi(-5, 0, 9), 0); CHECK_INT(clampi(50, 0, 9), 9);
  static const char *const f[] = { "ok-bc7.dds", "ok-bc7s.dds", "ok-bc1.dds", "ok-bc1s.dds", "ok-dxt1.dds", "ok-one.dds" };
  for(int i = 0; i < 6; i++) {
    char p[100]; size_t n, m; texture_info_t t; uint8_t *rgba; uint32_t w, h;
    snprintf(p, sizeof(p), T "%s", f[i]);
    uint8_t *s = unit_load(p, &n);
    texture_parse(s, n, &t);
    uint8_t *pic = malloc((size_t)t.width * t.height * 4); memset(pic, 200, (size_t)t.width * t.height * 4); for(uint32_t k = 3; k < t.width * t.height * 4; k += 4) pic[k] = 255;
    uint8_t *o = texture_encode_like(s, n, pic, &m); CHECK(o && m == n && !memcmp(o, s, t.header_len));
    CHECK_INT(texture_preview_mem(o, m, 4096, &rgba, &w, &h), 0); CHECK(w == t.width && h == t.height && abs(rgba[0] - 200) < 8 && rgba[3] == 255); big_free(rgba);
    CHECK_INT(texture_preview_mem(o, m, 0, &rgba, &w, &h), 0); CHECK(w == (t.width + 3) / 4 && h == (t.height + 3) / 4 && abs(rgba[0] - 200) < 8); big_free(rgba);
    free(o); free(pic); free(s);
  }
  static const char *const not[] = { "ok-array.dds", "ok-rgba.dds", "ok-bc5.dds", "no-cut.dds" };
  for(int i = 0; i < 4; i++) { char p[100]; size_t n, m; static uint8_t pic[16 * 16 * 4]; snprintf(p, sizeof(p), T "%s", not[i]); uint8_t *s = unit_load(p, &n); CHECK(!texture_encode_like(s, n, pic, &m)); free(s); }
}

static void
previews(void) {
  uint8_t *a, *b; uint32_t w, h, w2, h2;
  CHECK_INT(texture_preview(T "ok-rgba.dds", 9, &a, &w, &h), 0); CHECK(w == 9 && h == 7);
  size_t n; uint8_t *raw = unit_load(T "ok-rgba.dds", &n); CHECK(!memcmp(a + 3, raw + 151, 1)); free(raw); big_free(a);
  CHECK_INT(texture_preview(T "ok-bgra.dds", 0, &a, &w, &h), 0); CHECK(w == 3 && h == 2 && a[3] == 255); big_free(a);
  CHECK_INT(texture_preview(T "stock.dds", 5, &a, &w, &h), 0); CHECK_INT(w, 8); CHECK_INT(texture_preview(T "stock.dds.zst", 5, &b, &w2, &h2), 0); CHECK(w == w2 && !memcmp(a, b, (size_t)w * h * 4)); big_free(a); big_free(b);
  CHECK_INT(texture_preview(T "ok-bc5.dds", 0, &a, &w, &h), -1); CHECK_INT(texture_preview("/none", 0, &a, &w, &h), -1); CHECK_INT(texture_preview(T "no-cut.dds", 0, &a, &w, &h), -1); CHECK(!a);
  void *big = big_alloc(5 << 20); CHECK(big != NULL); memset(big, 1, 5 << 20); big_free(big); big_free(NULL); big = big_alloc(0); big_free(big);
  #ifndef BIG_MALLOC
  volatile size_t most = SIZE_MAX; CHECK(!big_alloc(most)); CHECK(!big_alloc(most - 4096));
#endif
}

static int use(const uint8_t *b, size_t n) { uint8_t *p; uint32_t w, h; frame_t f; frame_of(b, n, &f); if(texture_preview_mem(b, n, 0, &p, &w, &h)) return 1; big_free(p); return 0; }
static void
damaged(void) {
  static const char *const f[] = { "ok-bc7.dds", "ok-bc1s.dds", "ok-dxt1.dds", "same.dds.zst" };
  for(int i = 0; i < 4; i++) { char p[100]; size_t n; int cut; snprintf(p, sizeof(p), T "%s", f[i]); uint8_t *b = unit_load(p, &n); unit_hurt(b, n, 1, use, &cut); CHECK_INT(cut, 0); free(b); }
}

int main(void) { unit_fresh(); unit_run("python3 tests/unit/media.py texture"); RUN(headers); RUN(like_the_consoles); RUN(blocks); RUN(written); RUN(previews); RUN(damaged); return unit_done(); }
