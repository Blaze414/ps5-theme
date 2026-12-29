/* The unit tests' few helpers. Each tests/unit/test_<module>.c includes src/<module>.c itself, so the functions the
   module keeps to itself are tested too, and is linked with the rest of the plugin (tests/unit/Makefile). */
#ifndef PS5_THEME_UNIT_H
#define PS5_THEME_UNIT_H

#pragma GCC diagnostic ignored "-Wmisleading-indentation"   /* several checks to a line */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "config.h"
#include "fsguard.h"
#include "log.h"
#include "status.h"

static int unit_checks, unit_failed;
__attribute__((constructor)) static void unit_lines(void) { setvbuf(stdout, NULL, _IOLBF, 0); }   /* (what was said stays, if it crashes) */

#define CHECK(ok) do { unit_checks++; if(!(ok)) { unit_failed++; printf("  %s:%d: %s\n", __FILE__, __LINE__, #ok); } } while(0)
#define CHECK_INT(got, want) do { long long g_ = (long long)(got), w_ = (long long)(want); unit_checks++; \
  if(g_ != w_) { unit_failed++; printf("  %s:%d: %s is %lld, not %lld\n", __FILE__, __LINE__, #got, g_, w_); } } while(0)
#define CHECK_STR(got, want) do { const char *g_ = (got), *w_ = (want); unit_checks++; \
  if(strcmp(g_, w_)) { unit_failed++; printf("  %s:%d: %s is \"%s\", not \"%s\"\n", __FILE__, __LINE__, #got, g_, w_); } } while(0)
#define RUN(test) do { int before_ = unit_failed; test(); printf("%s  %s\n", unit_failed == before_ ? "ok  " : "FAIL", #test); } while(0)

#define UNIT_FREE "/tmp/unit-free"   /* the free space the plugin sees (platform_linux.c) */

static inline void
unit_free_bytes(unsigned long long n) {
  FILE *f = fopen(UNIT_FREE, "w");
  if(f) fprintf(f, "%llu", n), fclose(f);
}

static inline void
unit_run(const char *cmd) {
  if(system(cmd)) { printf("  command failed: %s\n", cmd); unit_failed++; }
}

/* The plugin's folder as at a first start: nothing in it, room on the disk. */
static inline void
unit_fresh(void) {
  unit_run("rm -rf /data/ps5-theme /tmp/notifications.txt && mkdir -p /data/ps5-theme/themes /data/ps5-theme/logs /data/ps5-theme/stage");
  setenv("PS5THEME_TEST_FREE_BYTES", UNIT_FREE, 1);
  unit_free_bytes(100ull << 30);
}

static inline void
unit_put(const char *path, const char *text) {
  FILE *f = fopen(path, "w");
  if(!f || fputs(text, f) < 0 || fclose(f)) { printf("  cannot write %s\n", path); unit_failed++; }
}

/* The start of a file, "(none)" when it isn't there. */
static inline const char *
unit_get(const char *path) {
  static _Thread_local char text[65536];
  FILE *f = fopen(path, "r");
  if(!f) return "(none)";
  text[fread(text, 1, sizeof(text) - 1, f)] = 0;
  fclose(f);
  return text;
}

static inline int unit_there(const char *path) { struct stat st; return !lstat(path, &st); }

/* A whole file; the caller frees it. */
static inline uint8_t *
unit_load(const char *path, size_t *n) {
  FILE *f = fopen(path, "r");
  struct stat st;
  if(!f || fstat(fileno(f), &st)) { printf("  cannot read %s\n", path); unit_failed++; *n = 0; return calloc(1, 1); }
  uint8_t *b = malloc((size_t)st.st_size + !st.st_size);
  *n = fread(b, 1, (size_t)st.st_size, f);
  fclose(f);
  return b;
}
static inline void unit_save(const char *path, const void *d, size_t n) { FILE *f = fopen(path, "w"); if(!f || fwrite(d, 1, n, f) != n || fclose(f)) unit_failed++; }

/* media.py's files of one kind: `check` takes each ok-*<ext> and refuses each no-*<ext>. */
static inline void
unit_media(const char *kind, const char *ext, int (*check)(const char *path, const uint8_t *b, size_t n, char *why)) {
  char dir[64], path[400], why[300];
  snprintf(dir, sizeof(dir), "/tmp/media/%s", kind);
  DIR *d = opendir(dir);
  struct dirent *e;
  int good = 0, bad = 0;
  while(d && (e = readdir(d))) {
    int ok = !strncmp(e->d_name, "ok-", 3);
    const char *dot = strchr(e->d_name, '.');
    if((!ok && strncmp(e->d_name, "no-", 3)) || !dot || strcmp(dot, ext)) continue;
    size_t n;
    snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
    uint8_t *b = unit_load(path, &n);
    why[0] = 0;
    int rc = check(path, b, n, why);
    unit_checks++;
    if((rc == 0) != ok || (!ok && !why[0])) { printf("  %s: %s (%s)\n", e->d_name, rc ? "refused" : "let in", why); unit_failed++; }
    if(ok) good++; else bad++;
    free(b);
  }
  if(d) closedir(d);
  CHECK(good > 0 && bad > 0);
}

/* A sound file cut at every length (`step` apart), and with bytes changed: `use` may refuse it or not, never read or
   write outside it. How many it let in. */
static inline int
unit_hurt(const uint8_t *good, size_t n, size_t step, int (*use)(const uint8_t *b, size_t n), int *cut_in) {
  static const uint8_t to[] = { 0, 1, 0x7f, 0x80, 0xff };
  int in = 0;
  *cut_in = 0;
  for(size_t k = 0; k < n; k += step) {
    uint8_t *b = malloc(k + !k);
    memcpy(b, good, k);
    *cut_in += !use(b, k);
    free(b);
  }
  for(size_t k = 0; k < n; k += step) for(size_t i = 0; i < sizeof(to); i++) {
    if(good[k] == to[i]) continue;
    uint8_t *b = malloc(n);
    memcpy(b, good, n);
    b[k] = to[i];
    in += !use(b, n);
    free(b);
  }
  return in;
}

/* `fn` on `n` threads (at most 16), all starting at once. */
static pthread_barrier_t unit_gate;
typedef struct { void (*fn)(int); int i; } unit_thread_t;
static void *unit_thread(void *a) { unit_thread_t *t = a; pthread_barrier_wait(&unit_gate); t->fn(t->i); return NULL; }
static inline void
unit_threads(int n, void (*fn)(int)) {
  pthread_t th[16];
  unit_thread_t t[16];
  pthread_barrier_init(&unit_gate, NULL, (unsigned)n);
  for(int i = 0; i < n; i++) { t[i] = (unit_thread_t){ fn, i }; pthread_create(&th[i], NULL, unit_thread, &t[i]); }
  for(int i = 0; i < n; i++) pthread_join(th[i], NULL);
  pthread_barrier_destroy(&unit_gate);
}

static inline int
unit_done(void) {
  printf("%d checks, %d failed\n", unit_checks, unit_failed);
  return unit_failed != 0;
}

/* One field of the status at a time. */
static inline int apply_progress(char *o, size_t n) { apply_state_t s; apply_state(&s); snprintf(o, n, "%s", s.step); return s.percent; }
static inline int last_result(char *o, size_t n) { apply_state_t s; apply_state(&s); snprintf(o, n, "%s", s.result); return s.results; }

#endif
