#include "../../src/jpeg.c"

#include "unit.h"

static int one(const char *path, const uint8_t *b, size_t n, char *why) { (void)path; const char *bad = jpeg_check(b, n); if(bad) snprintf(why, 300, "%s", bad); return bad ? -1 : 0; }
static void whole(void) { unit_media("jpeg", ".jpg", one); }

static int use(const uint8_t *b, size_t n) { return jpeg_check(b, n) != NULL; }
static void
damaged(void) {
  static const char *const f[] = { "ok-9x17.jpg", "ok-9x17-3.jpg", "ok-96x54-p.jpg", "ok-fill.jpg" };
  for(int i = 0; i < 4; i++) { char p[100]; size_t n; int cut; snprintf(p, sizeof(p), "/tmp/media/jpeg/%s", f[i]); uint8_t *b = unit_load(p, &n); unit_hurt(b, n, 1, use, &cut); CHECK_INT(cut, 0); free(b); }
}

int main(void) { unit_run("python3 tests/unit/media.py jpeg"); RUN(whole); RUN(damaged); return unit_done(); }
