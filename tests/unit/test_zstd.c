#include "../../src/zstd.c"
#undef CHECK

#include "unit.h"

static int
one(const char *path, const uint8_t *b, size_t n, char *why) {
  strcpy(why, "damaged");
  if(!strstr(path, "/ok-")) { uint8_t o[64]; return zstd_decompress(b, n, o, sizeof(o)) < 0 ? -1 : 0; }
  char p[400];
  size_t want;
  snprintf(p, sizeof(p), "%s", path); strcpy(strrchr(p, (char)46), ".raw");
  uint8_t *raw = unit_load(p, &want), *out = malloc(want + !want);
  int64_t got = zstd_decompress(b, n, out, want), size = zstd_content_size(b, n);
  int rc = got == (int64_t)want && !memcmp(out, raw, want) ? 0 : -1;
  if(!strstr(path, "two")) CHECK(size == (int64_t)want || size < 0);
  if(want) CHECK_INT(zstd_decompress(b, n, out, want - 1), -1);
  if(!strstr(path, "two")) for(size_t k = 1; k < n; k += n / 40 + 1) { uint8_t *c = malloc(k); memcpy(c, b, k); CHECK_INT(zstd_decompress(c, k, out, want), -1); free(c); }
  free(raw); free(out);
  return rc;
}
static void frames(void) { unit_media("zstd", ".zst", one); }

static uint8_t room[1 << 19];
static int use(const uint8_t *b, size_t n) { zstd_content_size(b, n); return zstd_decompress(b, n, room, sizeof(room)) < 0; }
static void
damaged(void) {
  static const char *const f[] = { "ok-text-1.zst", "ok-text--check.zst", "ok-few-1.zst", "ok-skew--check.zst", "ok-one-1.zst", "ok-mixed-1.zst" };
  for(int i = 0; i < 6; i++) {
    char p[100]; size_t n; int cut;
    snprintf(p, sizeof(p), "/tmp/media/zstd/%s", f[i]);
    uint8_t *b = unit_load(p, &n);
    int in = unit_hurt(b, n, n / 300 + 1, use, &cut);
    CHECK_INT(cut, 1);   /* (no bytes at all: no frames, as nothing) */
    if(strstr(f[i], "check")) CHECK(in < 12);   /* the checksum finds the rest (but a changed size field) */
    free(b);
  }
}
static void
sums(void) {   /* the reference values of XXH64 */
  CHECK(xxh64("", 0) == 0xEF46DB3751D8E999ull); CHECK(xxh64("a", 1) == 0xD24EC4F1A98C6E5Bull); CHECK(xxh64("abc", 3) == 0x44BC2CF5AD770999ull);
  CHECK_INT(highbit(0), -1); CHECK_INT(highbit(1), 0); CHECK_INT(highbit(1ull << 63), 63);
}

int main(void) { unit_run("python3 tests/unit/media.py zstd"); RUN(frames); RUN(damaged); RUN(sums); return unit_done(); }
