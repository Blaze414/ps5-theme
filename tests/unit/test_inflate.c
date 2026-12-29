#include "../../src/inflate.c"

#include "unit.h"

static int
one(const char *path, const uint8_t *b, size_t n, char *why) {
  strcpy(why, "damaged");
  int ok = strstr(path, "/ok-") != NULL;
  size_t want = 5000, used = 0;
  uint8_t *raw = NULL;
  if(ok) { char p[400]; snprintf(p, sizeof(p), "%s", path); strcpy(strrchr(p, '.'), ".raw"); raw = unit_load(p, &want); }
  uint8_t *out = malloc(want + !want);
  long got = inflate_raw(b, n, &used, out, want, 32768);
  int rc = got == (long)want && ok ? memcmp(out, raw, want) != 0 || used != n : got < 0 ? -1 : 0;
  if(ok && want) CHECK_INT(inflate_raw(b, n, &used, out, want - 1, 32768), -1);   /* one byte too little room */
  if(ok) for(size_t k = 0; k < n; k += n / 12 + 1) { uint8_t *c = malloc(k + !k); memcpy(c, b, k); CHECK_INT(inflate_raw(c, k, &used, out, want, 32768), -1); free(c); }
  if(strstr(path, "ok-far-9")) CHECK(inflate_raw(b, n, &used, out, want, 32768) == (long)want);
  free(out); free(raw);
  return rc;
}
static void streams(void) { unit_media("inflate", ".z", one); }

static void
the_window(void) {   /* a reference further back than the stream said it would go */
  size_t n, m, used;
  uint8_t *b = unit_load("/tmp/media/inflate/ok-text-9.z", &n), *raw = unit_load("/tmp/media/inflate/ok-text-9.raw", &m), *out = malloc(m);
  CHECK_INT(inflate_raw(b, n, &used, out, m, 32768), m);
  CHECK_INT(inflate_raw(b, n, &used, out, m, 256), -1);
  free(b); free(raw); free(out);
}

static uint8_t room[70000];
static int use(const uint8_t *b, size_t n) { size_t used; long k = inflate_raw(b, n, &used, room, sizeof(room), 32768); if(k >= 0 && (used > n || (size_t)k > sizeof(room))) unit_failed++; return k < 0; }
static void
damaged(void) {
  static const char *const f[] = { "ok-text-9.z", "ok-258-9.z", "ok-one-fixed.z", "ok-far-9.z" };
  for(int i = 0; i < 4; i++) { char p[100]; size_t n; int cut; snprintf(p, sizeof(p), "/tmp/media/inflate/%s", f[i]); uint8_t *b = unit_load(p, &n); unit_hurt(b, n, n / 100 + 1, use, &cut); CHECK_INT(cut, 0); free(b); }
}

int main(void) { unit_run("python3 tests/unit/media.py inflate"); RUN(streams); RUN(the_window); RUN(damaged); return unit_done(); }
