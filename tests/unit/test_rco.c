#include "../../src/rco.c"

#include "unit.h"

#define R "/tmp/media/rco/"
static int one(const char *path, const uint8_t *b, size_t n, char *why) { (void)b; (void)n; return rco_validate(path, R "stock.rco", why, 300); }
static void
files(void) {
  char why[300];
  unit_media("rco", ".rco", one);
  CHECK_INT(rco_validate(R "stock.rco", "/none", why, sizeof(why)), -1); CHECK_INT(rco_validate("/none", R "stock.rco", why, sizeof(why)), -1); CHECK_INT(rco_validate(R "stock.rco", R "no-cut.rco", why, sizeof(why)), -1);
}

static void
icons(void) {
  uint8_t *d; size_t n;
  CHECK_INT(rco_icon(R "stock.rco", "iconid_home", &d, &n), 0); CHECK(n > 4 && !memcmp(d, "<svg", 4)); free(d);
  CHECK_INT(rco_icon(R "stock.rco", "iconid_texture_app_fallback", &d, &n), 0); CHECK(!memcmp(d, "\x89PNG", 4)); free(d);
  static const char *const no[] = { "", "iconid_", "iconid_hom", "iconid_homes", "image_button_base", "snd_focus_move" };
  for(int i = 0; i < 6; i++) CHECK_INT(rco_icon(R "stock.rco", no[i], &d, &n), -1);
  CHECK_INT(rco_icon("/none", "iconid_home", &d, &n), -1); CHECK_INT(rco_icon(R "no-empty.rco", "iconid_home", &d, &n), -1); CHECK_INT(rco_icon("/tmp", "iconid_home", &d, &n), -1);
  static const char *const hurt[] = { "no-head0.rco", "no-head8.rco", "no-head12.rco", "no-head24.rco", "no-head72.rco", "no-cut.rco", "no-short.rco" };
  for(int i = 0; i < 7; i++) { char p[100]; snprintf(p, sizeof(p), R "%s", hurt[i]); if(!rco_icon(p, "iconid_home", &d, &n)) free(d); }
  unit_run("cp " R "stock.rco /tmp/i.rco"); CHECK_INT(rco_icon("/tmp/i.rco", "iconid_home", &d, &n), 0); size_t was = n; free(d);
  unit_run("cp " R "ok-picture.rco /tmp/j.rco && mv /tmp/j.rco /tmp/i.rco"); CHECK_INT(rco_icon("/tmp/i.rco", "iconid_home", &d, &n), 0); CHECK_INT(n, was); free(d);   /* another file under the name: read again */
}

/* Every byte before the files, changed; and the file cut at any length. */
static int use(const uint8_t *b, size_t n) { char why[300]; uint8_t *d; size_t m; unit_save("/dev/shm/u.rco", b, n); if(!rco_icon("/dev/shm/u.rco", "iconid_home", &d, &m)) free(d); return rco_validate("/dev/shm/u.rco", R "stock.rco", why, sizeof(why)); }
static void
damaged(void) {
  size_t n; int cut;
  uint8_t *b = unit_load(R "stock.rco", &n);
  unit_hurt(b, n, n / 1500 + 1, use, &cut); CHECK_INT(cut, 0);
  free(b);
}

static atomic_int bad;
static void ask(int t) { static const char *const f[] = { R "stock.rco", R "ok-picture.rco", R "ok-svg.rco" }; for(int i = 0; i < 40; i++) { uint8_t *d; size_t n; if(rco_icon(f[(t + i) % 3], i % 2 ? "iconid_home" : "iconid_search", &d, &n)) atomic_fetch_add(&bad, 1); else { if(memcmp(d, "<svg", 4)) atomic_fetch_add(&bad, 1); free(d); } } }
static void threads(void) { unit_threads(8, ask); CHECK_INT(atomic_load(&bad), 0); }

int main(void) { unit_run("python3 tests/unit/media.py rco"); RUN(files); RUN(icons); RUN(damaged); RUN(threads); return unit_done(); }
