#include "../../src/atrac9.c"

#include "unit.h"

#define A "/tmp/media/at9/"
static int one(const char *path, const uint8_t *b, size_t n, char *why) { (void)b; (void)n; return at9_validate(path, A "stock.at9", why, 300); }
static void
files(void) {
  char why[300];
  unit_media("at9", ".at9", one);
  CHECK_INT(at9_validate(A "two-music.at9", A "stock2.at9", why, sizeof(why)), 0);
  CHECK_INT(at9_validate(A "ok-music.at9", "/none", why, sizeof(why)), -1); CHECK_INT(at9_validate("/none", A "stock.at9", why, sizeof(why)), -1); CHECK_INT(at9_validate(A "ok-music.at9", A "no-cut.at9", why, sizeof(why)), -1);
}

static void
reading_bits(void) {
  static const uint8_t b[3] = { 0xa5, 0x0f, 0x80 };
  CHECK_INT(sign_extend(7, 3), -1); CHECK_INT(sign_extend(3, 3), 3); CHECK_INT(sign_extend(4, 3), -4);
  build_lookups(); build_lookups();
  (void)b;
}

static int use(const uint8_t *b, size_t n) { char why[300]; unit_save("/dev/shm/u.at9", b, n); return at9_validate("/dev/shm/u.at9", A "stock2.at9", why, sizeof(why)); }
static void
damaged(void) {
  size_t n; int cut;
  uint8_t *b = unit_load(A "two-music.at9", &n);
  unit_hurt(b, n < 160 ? n : 160, 1, use, &cut); CHECK_INT(cut, 0);     /* its header, byte by byte */
  for(size_t k = 160; k < n; k += n / 500 + 1) { uint8_t was = b[k]; b[k] ^= (uint8_t)(1 << k % 8); use(b, n); b[k] = was; }
  free(b);
}

static atomic_int bad;
static void ask(int t) { char why[300]; for(int i = 0; i < 6; i++) { int two = (t + i) % 2; if(at9_validate(two ? A "two-music.at9" : A "ok-music.at9", two ? A "stock2.at9" : A "stock.at9", why, sizeof(why))) atomic_fetch_add(&bad, 1); } }
static void threads(void) { unit_threads(8, ask); CHECK_INT(atomic_load(&bad), 0); }   /* first, so that they build its tables at once */

int main(void) { unit_run("python3 tests/unit/media.py at9"); RUN(threads); RUN(files); RUN(reading_bits); RUN(damaged); return unit_done(); }
