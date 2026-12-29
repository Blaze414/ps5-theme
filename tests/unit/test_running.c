#include "../../src/running.c"

#include <sys/mount.h>
#include <sys/wait.h>
#include <signal.h>

#include "unit.h"

#define N 40
#define SYSTEM "/tmp/unit-system"
#define OURS   STAGE_DIR "/g1-x"

static char on[N][64];

static void
sandboxes(void) {
  unit_fresh();
  unit_run("mkdir -p " SYSTEM " " OURS " " OURS "/sub /mnt/sandbox && touch " SYSTEM "/system.txt " OURS "/ours.txt");
  for(int i = 0; i < N; i++) {
    snprintf(on[i], sizeof(on[i]), "/mnt/sandbox/UNIT%05d_000", i);
    mkdir(on[i], 0755);
  }
}

static void put(const char *what, const char *where) { if(mount(what, where, NULL, MS_BIND, NULL)) { perror(where); unit_failed++; } }

/* How many mounts are on `where`; the newest one's folder is looked at first: 1 the system's, 2 ours. */
static int
showing(const char *where) {
  char p[128];
  snprintf(p, sizeof(p), "%s/system.txt", where);
  if(!access(p, F_OK)) return 1;
  snprintf(p, sizeof(p), "%s/ours.txt", where);
  return access(p, F_OK) ? 0 : 2;
}
static int clear(const char *where) { int n = 0; while(!umount2(where, 0)) n++; return n; }

/* The system's view, with `ours` of ours on it, at every point; then `fn` on threads; then only the system's is left. */
static void
system_views_stay(int nthreads, void (*fn)(int), int ours, int rounds) {
  int lost = 0, left = 0;
  for(int r = 0; r < rounds; r++) {
    for(int i = 0; i < N; i++) {
      put(SYSTEM, on[i]);
      for(int k = 0; k < ours; k++) put(OURS, on[i]);
    }
    unit_threads(nthreads, fn);
    for(int i = 0; i < N; i++) {
      left += showing(on[i]) == 2;
      lost += showing(on[i]) == 0;
      clear(on[i]);
    }
  }
  CHECK_INT(lost, 0);
  CHECK_INT(left, 0);
}

static void release_all(int i) { (void)i; int stuck; release_overlays("/mnt/sandbox/", NULL, NULL, 0, &stuck); }
static void one_by_one(int t) { for(int i = 0; i < N; i++) take_out(on[t % 2 ? i : N - 1 - i], 1); }
static void both_ways(int t) { if(t % 2) one_by_one(t); else release_all(t); }

static void two_releases_at_once(void)      { sandboxes(); system_views_stay(2, release_all, 1, 25); }
static void release_and_single(void)        { system_views_stay(4, both_ways, 1, 25); }
static void singles_from_both_ends(void)    { system_views_stay(4, one_by_one, 1, 10); }
/* Two of ours at one point: a release takes the newest, as many as are asked for come out, never the system's. */
static void take_all(int t) { for(int k = 0; k < 4; k++) one_by_one(t); }
static void stacked_ones(void)              { system_views_stay(3, take_all, 2, 10); }

/* The records in place of the mount table. */
static void
releases_from_records(void) {
  char (*recorded)[1024] = calloc(N, sizeof(*recorded));
  for(int i = 0; i < N; i++) { put(SYSTEM, on[i]); if(i % 2) put(OURS, on[i]); snprintf(recorded[i], sizeof(recorded[i]), "%s", on[i]); }
  /* (EMULATE_MOUNTS makes the table unreadable, but also the mounts: the order is checked by the end-to-end tests) */
  int stuck = -1, out = release_overlays("/mnt/sandbox/", NULL, recorded, N, &stuck);
  CHECK_INT(out, N / 2);
  CHECK_INT(stuck, 0);
  for(int i = 0; i < N; i++) CHECK_INT(clear(on[i]), 1);
  free(recorded);
}

/* Only below `under`, and only what `match` takes. */
static int odd(const char *p) { return (p[strlen(p) - 5] - '0') % 2; }
static void
only_what_is_asked(void) {
  for(int i = 0; i < 6; i++) { put(SYSTEM, on[i]); put(OURS, on[i]); }
  int stuck, out = release_overlays("/mnt/sandbox/", odd, NULL, 0, &stuck);
  CHECK_INT(out, 3);
  CHECK_INT(release_overlays("/mnt/elsewhere/", NULL, NULL, 0, &stuck), 0);
  for(int i = 0; i < 6; i++) CHECK_INT(showing(on[i]), i % 2 ? 1 : 2);
  for(int i = 0; i < 6; i++) CHECK_INT(clear(on[i]), i % 2 ? 1 : 2);
}

/* In use: it stays, whole, and comes out once it is let go of. */
static int held_fd;
static void *let_go(void *a) { (void)a; usleep(500 * 1000); close(held_fd); return NULL; }
static void
in_use(void) {
  put(SYSTEM, on[0]);
  put(OURS, on[0]);
  char p[128];
  snprintf(p, sizeof(p), "%s/ours.txt", on[0]);
  held_fd = open(p, O_RDONLY);
  CHECK_INT(take_out(on[0], 1), -1);
  CHECK_INT(errno, EBUSY);
  int stuck = 0;
  CHECK_INT(release_overlays("/mnt/sandbox/", NULL, NULL, 0, &stuck), 0);
  CHECK_INT(stuck, 1);
  CHECK_INT(showing(on[0]), 2);
  pthread_t t;
  pthread_create(&t, NULL, let_go, NULL);
  CHECK_INT(take_out(on[0], 15), 0);
  pthread_join(t, NULL);
  CHECK_INT(showing(on[0]), 1);
  CHECK_INT(take_out(on[0], 15), 1);   /* the system's is never ours */
  CHECK_INT(clear(on[0]), 1);
  CHECK_INT(take_out("/mnt/sandbox/none", 3), 1);
  CHECK_INT(take_out("", 1), 1);
}

/* One of ours under a mount the system made later stays, and is said. */
static void
buried(void) {
  put(SYSTEM, on[1]); put(OURS, on[1]); put(SYSTEM, on[1]);
  int stuck = 0;
  CHECK_INT(release_overlays("/mnt/sandbox/", NULL, NULL, 0, &stuck), 0);
  CHECK_INT(stuck, 1);
  CHECK_INT(take_out(on[1], 1), 1);
  CHECK_INT(clear(on[1]), 3);
}

/* Held for good by a copy about to exit: nothing else goes on or off. */
static atomic_int came_out;
static void *try_out(void *a) { (void)a; take_out(on[2], 1); atomic_store(&came_out, 1); return NULL; }
static void
lock_keeps_others_waiting(void) {
  put(OURS, on[2]);
  pthread_t t;
  overlays_lock();
  pthread_create(&t, NULL, try_out, NULL);
  usleep(200 * 1000);
  CHECK_INT(atomic_load(&came_out), 0);
  CHECK_INT(showing(on[2]), 2);
  overlays_unlock();
  pthread_join(t, NULL);
  CHECK_INT(clear(on[2]), 0);
}

static void
which_mount_points(void) {
  CHECK(title_mount_point("/user/appmeta/PPSA00000"));
  CHECK(title_mount_point("/mnt/sandbox/NPXS40087_000/user/appmeta/PPSA00000"));
  CHECK(title_mount_point("/mnt/sandbox/NPXS40087_000/original_user/app/X/sce_sys"));
  CHECK(title_mount_point("/mnt/sandbox/NPXS40087_000/0123/common/font"));
  CHECK(!title_mount_point("/mnt/sandbox/NPXS40087_000"));
  CHECK(!title_mount_point("/mnt/sandbox/"));
  CHECK(!title_mount_point("/preinst/common/font"));
  CHECK(!title_mount_point("/system_ex/vsh_asset"));
  CHECK(!title_mount_point("/users/x"));
  CHECK(!title_mount_point(""));
  CHECK(font_mount_point("/mnt/sandbox/APP_000/x/common/font"));
  CHECK(!font_mount_point("/mnt/sandbox/APP_000/x/common/fonts"));
  CHECK(!font_mount_point("/common/font"));
  CHECK(home_font_point("/mnt/sandbox/NPXS40087_003/x/common/font"));
  CHECK(!home_font_point("/mnt/sandbox/NPXS40088_003/x/common/font"));
  CHECK(rnps_mount_point("/mnt/rnps/apps"));
  CHECK(!rnps_mount_point("/mnt/rnps"));
  CHECK(rnps_mount_point("/mnt/sandbox/APP_000/mnt/rnps/apps"));
  CHECK(!rnps_mount_point("/mnt/sandbox/APP_000"));
  CHECK(!rnps_mount_point("/mnt/rnpsx/a"));
  CHECK(stop_mount_point("/user/app/X/sce_sys"));
  CHECK(!stop_mount_point("/mnt/sandbox/NPXS40087_000/x/common/font"));   /* a home screen's font: never on a stop */
  CHECK(stop_mount_point("/mnt/sandbox/NPXS40101_000/x/common/font"));
}

static void
finds_the_home_screens_font(void) {
  unit_run("mkdir -p /mnt/sandbox/NPXS40087_009/x/common/font");
  CHECK_INT(home_screen_font(), 0);
  put(OURS, "/mnt/sandbox/NPXS40087_009/x/common/font");
  CHECK_INT(home_screen_font(), 1);
  CHECK_INT(clear("/mnt/sandbox/NPXS40087_009/x/common/font"), 1);
  CHECK_INT(home_screen_font(), 0);
}

static void
running_copies(void) {
  int before = -1;
  unlink(PID_FILE);
  CHECK_INT(locked_copy_version(&before), -1);
  unit_put(PID_FILE, "");
  CHECK_INT(locked_copy_version(&before), -1);
  unit_put(PID_FILE, "999999 5 2.23\n");
  CHECK_INT(locked_copy_version(&before), -1);
  unit_put(PID_FILE, "-4 x\n");
  CHECK_INT(locked_copy_version(&before), -1);
  char out[64];
  CHECK_INT(local_request("GET", "/api/status", out, sizeof(out)), -1);   /* nobody answers */
}

/* A console whose mount table can't be listed (a link stands in for each overlay): the record is gone by, and what sits
   in a view the system can write comes out first, the newest first. */
static void
when_the_table_cant_be_read(void) {
  static const char *const at[] = { "/mnt/sandbox/E_000/app", "/mnt/sandbox/E_000/user/x", "/mnt/sandbox/E_001/app", "/mnt/sandbox/E_001/system_ex/y", "/mnt/sandbox/E_002/theirs", "/mnt/other/user/z" };
  static char rec[6][1024];
  unit_fresh(); mkdir(LOG_DIR, 0755);
  unit_run("mkdir -p " OURS);
  for(int i = 0; i < 6; i++) {
    char c[600];
    snprintf(rec[i], sizeof(rec[i]), "%s", at[i]);
    snprintf(c, sizeof(c), i == 4 ? "mkdir -p '%s'" : "mkdir -p '%s.ps5theme-under' && ln -s " OURS " '%s'", at[i], at[i]);
    unit_run(c);
  }
  setenv("EMULATE_MOUNTS", "1", 1); setenv("PS5THEME_TEST_LOG_RELEASE", "1", 1);
  int stuck = -1;
  CHECK_INT(release_overlays("/mnt/sandbox/", NULL, rec, 6, &stuck), 4); CHECK_INT(stuck, 0);
  CHECK(strstr(unit_get(LOG_FILE), "in this order: /mnt/sandbox/E_001/system_ex/y /mnt/sandbox/E_000/user/x /mnt/sandbox/E_001/app /mnt/sandbox/E_000/app\n") != NULL);
  for(int i = 0; i < 6; i++) { struct stat st; CHECK(!lstat(at[i], &st) && (i == 5 ? S_ISLNK(st.st_mode) : S_ISDIR(st.st_mode))); }
  CHECK_INT(release_overlays("/mnt/sandbox/", NULL, rec, 6, &stuck), 0);   /* again: nothing of ours left */
  CHECK_INT(release_overlays("/mnt/sandbox/", NULL, NULL, 0, &stuck), 0);
  /* The home screen's font, by the record. */
  unlink(MOUNTS_FILE); CHECK_INT(home_screen_font(), 0);
  unit_run("mkdir -p '" SHELLUI_SANDBOX "000/common/font.ps5theme-under' && ln -s " OURS " " SHELLUI_SANDBOX "000/common/font");
  unit_put(MOUNTS_FILE, "/mnt/sandbox/E_000/app\t" OURS "\n"); CHECK_INT(home_screen_font(), 0);
  unit_put(MOUNTS_FILE, "/mnt/sandbox/E_000/app\t" OURS "\n" SHELLUI_SANDBOX "000/common/font\t" OURS "\n"); CHECK_INT(home_screen_font(), 1);
  unit_run("rm " SHELLUI_SANDBOX "000/common/font"); CHECK_INT(home_screen_font(), 0);   /* recorded, but not there any more */
  unlink(MOUNTS_FILE); CHECK_INT(symlink(MOUNTS_FILE, MOUNTS_FILE), 0); CHECK_INT(home_screen_font(), 1); unlink(MOUNTS_FILE);   /* can't be told: no stop */
  unsetenv("EMULATE_MOUNTS"); unsetenv("PS5THEME_TEST_LOG_RELEASE");
  unit_run("rm -rf /mnt/sandbox/E_00* /mnt/other " SHELLUI_SANDBOX "000");
}

/* The home screen going while ours come out: when it went is told, and nothing is told of one that stays. */
static void
watches_the_process(void) {
  int st, stuck;
  long long gone = -1;
  sandboxes();
  pid_t p = fork();
  if(!p) { pause(); _exit(0); }
  for(int i = 0; i < N; i++) put(OURS, on[i]);
  CHECK_INT(release_watching("/mnt/sandbox/", NULL, p, &gone, &stuck), N); CHECK_INT(gone, 0);
  kill(p, SIGKILL); siginfo_t si; waitid(P_PID, (id_t)p, &si, WEXITED | WNOWAIT);
  for(int i = 0; i < N; i++) put(OURS, on[i]);
  long long before = steady_ms();
  CHECK_INT(release_watching("/mnt/sandbox/", NULL, p, &gone, &stuck), N); CHECK(gone >= before && gone <= steady_ms());
  waitpid(p, &st, 0);
}

int
main(void) {
  RUN(two_releases_at_once);
  RUN(release_and_single);
  RUN(singles_from_both_ends);
  RUN(stacked_ones);
  RUN(releases_from_records);
  RUN(only_what_is_asked);
  RUN(in_use);
  RUN(buried);
  RUN(lock_keeps_others_waiting);
  RUN(which_mount_points);
  RUN(finds_the_home_screens_font);
  RUN(running_copies);
  RUN(when_the_table_cant_be_read);
  RUN(watches_the_process);
  return unit_done();
}
