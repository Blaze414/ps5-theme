#include "../../src/font.c"

#include "unit.h"

static int one(const char *path, const uint8_t *b, size_t n, char *why) { (void)path; return font_check_mem(b, n, why, 300); }
static void whole(void) { unit_media("font", ".ttf", one); }

static int use(const uint8_t *b, size_t n) { char why[300]; return font_check_mem(b, n, why, sizeof(why)); }
static void
damaged(void) {
  static const char *const f[] = { "ok-cff.ttf", "ok-outlines.ttf", "ok-tt-12.ttf", "ok-cid.ttf", "ok-instr.ttf" };
  for(int i = 0; i < 5; i++) { char p[100]; size_t n; int cut; snprintf(p, sizeof(p), "/tmp/media/font/%s", f[i]); uint8_t *b = unit_load(p, &n); unit_hurt(b, n, 1, use, &cut); CHECK(cut < 4); free(b); }   /* (the last table is padded) */
}

int main(void) { unit_run("python3 tests/unit/media.py font"); RUN(whole); RUN(damaged); return unit_done(); }
