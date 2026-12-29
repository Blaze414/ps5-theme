#include "../../src/shellui.c"

#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/wait.h>

#include "unit.h"

static plat_view_t v[16];
static int nv;
static void view(const char *on) { snprintf(v[nv].on, sizeof(v[0].on), "%s", on); snprintf(v[nv++].from, sizeof(v[0].from), "/x"); }
static void nobody(void) { ndead = nclosings = closings_next = nv = 0; atomic_store(&watched_box, -1); }

static void
names(void) {
  char b[64];
  CHECK(sandbox_of("/mnt/sandbox/A_000/x", b, sizeof(b))); CHECK_STR(b, "/mnt/sandbox/A_000/");
  static const char *const no[] = { "", "/mnt/sandbox/", "/mnt/sandbox/A_000", "/mnt/sandbox/A/x_y", "/user/A_000/x", "/mnt/sandboxA_000/x" };
  for(size_t i = 0; i < sizeof(no) / sizeof(*no); i++) CHECK(!sandbox_of(no[i], b, sizeof(b)));
  char tiny[8]; CHECK(!sandbox_of("/mnt/sandbox/A_000/x", tiny, sizeof(tiny)));
  CHECK(in_home_user("/mnt/sandbox/NPXS40087_000/user/a") && in_home_user("/mnt/sandbox/NPXS40087_000/original_user/a"));
  CHECK(!in_home_user("/mnt/sandbox/NPXS40087_000/user") && !in_home_user("/mnt/sandbox/NPXS40087_000/x/user/a") && !in_home_user("/mnt/sandbox/NPXS40101_000/user/a") && !in_home_user("/user/a"));
  atomic_store(&watched_box, 2);
  CHECK(!shellui_box_unwatched("/mnt/sandbox/NPXS40087_002/a") && shellui_box_unwatched("/mnt/sandbox/NPXS40087_003/a") && shellui_box_unwatched("/mnt/sandbox/NPXS40087_/a") && !shellui_box_unwatched("/mnt/sandbox/NPXS40101_003/a"));
  atomic_store(&shellui_between, 1); CHECK(restart_hold("/mnt/sandbox/A_000/a") && !restart_hold("/system_ex/a")); atomic_store(&shellui_between, 0);
  atomic_store(&home_closing, 1); CHECK(closing_held("/mnt/sandbox/NPXS40087_002/user/a") && closing_held("/mnt/rnps/a") && !closing_held("/mnt/sandbox/NPXS40087_002/vsh_asset") && restart_hold("/mnt/rnps/a") && shellui_closing()); atomic_store(&home_closing, 0);
  CHECK(!shellui_closing() && !closing_held("/mnt/rnps/a"));
}

static void
closed_and_made_again(void) {
  sandbox_look_t k;
  nobody();
  sandbox_mark_dead("/mnt/sandbox/A_000/", 1);
  CHECK(sandbox_closed("/mnt/sandbox/A_000/x") && !sandbox_closed("/mnt/sandbox/A_001/x") && !sandbox_closed("/system"));
  CHECK_INT(sandbox_closings("/mnt/sandbox/A_000/"), 1);
  sandbox_look_begin(&k);
  view("/mnt/sandbox/A_000/x"); sandboxes_reborn(v, nv, 1, &k); CHECK(sandbox_closed("/mnt/sandbox/A_000/x"));   /* its old one still up */
  nv = 0; view("/mnt/sandbox/B_000/x");
  sandboxes_reborn(v, nv, 0, &k); CHECK(sandbox_closed("/mnt/sandbox/A_000/x"));    /* not all of the table seen */
  sandboxes_reborn(v, 0, 1, &k); CHECK(sandbox_closed("/mnt/sandbox/A_000/x"));     /* an empty one says nothing */
  sandboxes_reborn(v, nv, 1, &k); CHECK(!sandbox_closed("/mnt/sandbox/A_000/x"));   /* gone */
  sandbox_look_begin(&k);
  sandbox_mark_dead("/mnt/sandbox/A_000/", 1);                                      /* closed after the table was read */
  sandboxes_reborn(v, nv, 1, &k); CHECK(sandbox_closed("/mnt/sandbox/A_000/x"));
  CHECK_INT(sandbox_closings("/mnt/sandbox/A_000/"), 2);
  sandbox_mark_dead("/mnt/sandbox/A_000/", 0); CHECK_INT(sandbox_closings("/mnt/sandbox/A_000/"), 2);
}

static void
built_after_the_home_screen(void) {
  sandbox_look_t k;
  char home[64], c[64], app0[80], stray[80];
  nobody();
  snprintf(home, sizeof(home), "%s007/x", SHELLUI_SANDBOX);
  snprintf(c, sizeof(c), "/mnt/sandbox/NPXS40101_000/"); snprintf(app0, sizeof(app0), "%sapp0", c); snprintf(stray, sizeof(stray), "%suser/data", c);
  sandbox_mark_dead(c, 1);
  atomic_fetch_add(&watch_gen, 1); atomic_store(&watched_box, 7);
  sandbox_look_begin(&k);
  char homeapp0[64]; snprintf(homeapp0, sizeof(homeapp0), "%s007/app0", SHELLUI_SANDBOX);
  view(app0); view(homeapp0); view(home); view(stray);
  sandboxes_reborn(v, nv, 1, &k); CHECK(sandbox_closed(app0));    /* another program's mount in the old one */
  view(app0);
  sandboxes_reborn(v, nv, 1, &k); CHECK(!sandbox_closed(app0));   /* built again since */
}

static void
lists_that_fill_up(void) {
  char b[64];
  nobody();
  for(int i = 0; i < 300; i++) { snprintf(b, sizeof(b), "/mnt/sandbox/A_%03d/", i); sandbox_mark_dead(b, 1); }
  CHECK_INT(ndead, 128); CHECK_INT(nclosings, 64);
  CHECK(sandbox_closed("/mnt/sandbox/A_299/x") && sandbox_closed("/mnt/sandbox/A_172/x") && !sandbox_closed("/mnt/sandbox/A_171/x"));
}

static void
marking(int t) {
  char b[64];
  for(int i = 0; i < 300; i++) {
    snprintf(b, sizeof(b), "/mnt/sandbox/A_%03d/", (i * 7 + t) % 200);
    if(!t) sandbox_mark_dead(b, i % 2);
    else if(t == 1) { sandbox_look_t k; sandbox_look_begin(&k); sandboxes_reborn(v, nv, 1, &k); }
    else { sandbox_closed(b); sandbox_closings(b); restart_hold(b); closing_held(b); shellui_box_unwatched(b); shellui_starting(); shellui_young(); }
  }
}
static void threads(void) { nobody(); view("/mnt/sandbox/A_001/x"); unit_threads(6, marking); CHECK(ndead >= 0 && ndead <= 128); }

/* The home screen's sandbox with the system's view and ours on it, and its process. */
#define BOX SHELLUI_SANDBOX "003"
static void
sandbox(void) {
  unit_run("umount -l " BOX "/user/x " BOX "/user/x " BOX "/app 2>/dev/null; mkdir -p " BOX "/user/x " BOX "/app /tmp/unit-sys " STAGE_DIR "/g1-a && touch /tmp/unit-sys/system " STAGE_DIR "/g1-a/ours");
  static const char *const on[] = { BOX "/user/x", BOX "/app" };
  FILE *f = fopen(MOUNTS_FILE, "w");
  for(int i = 0; i < 2; i++) {
    if(mount("/tmp/unit-sys", on[i], NULL, MS_BIND, NULL) || mount(STAGE_DIR "/g1-a", on[i], NULL, MS_BIND, NULL)) unit_failed++;
    fprintf(f, "%s\t%s\n", on[i], STAGE_DIR "/g1-a");
  }
  fclose(f);
}
static int systems(void) { return unit_there(BOX "/user/x/system") + unit_there(BOX "/app/system"); }

static void
on_a_crash(void) {
  sandbox();
  crash_release(); CHECK_INT(systems(), 2);
  crash_release(); CHECK_INT(systems(), 2);   /* again: the system's own stay */
  overlays_unlock();
  sandbox();
  overlays_lock();                            /* the thread that crashed held the lock: a second, then all the same */
  long long t0 = now_ms();
  crash_release(); CHECK_INT(systems(), 2); CHECK(now_ms() - t0 < 5000);
  overlays_unlock();
  static const char *const bad[] = { "", "\n\n", "\t\t\n", SHELLUI_SANDBOX "003/app", "/etc\tx\n" SHELLUI_SANDBOX "003/none\ty" };
  for(size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) { unit_put(MOUNTS_FILE, bad[i]); crash_release(); overlays_unlock(); CHECK_INT(systems(), 2); }
  unlink(MOUNTS_FILE); crash_release();
}

static pid_t
home(void) {
  pid_t p = fork();
  if(!p) { prctl(PR_SET_NAME, SHELLUI_PROCESS); prctl(PR_SET_PDEATHSIG, SIGKILL); for(;;) pause(); }
  return p;
}
static int soon(int (*ok)(void)) { for(int i = 0; i < 400; i++) { if(ok()) return 1; usleep(20000); } return 0; }
static int is_watched(void) { return atomic_load(&watched_box) == 3; }
static int is_closing(void) { return shellui_closing(); }
static int is_open(void) { return !shellui_closing(); }
static int is_out(void) { return systems() == 2; }
static int is_lost(void) { return shellui_lost() == 1; }
static int is_stale(void) { return shellui_records_stale(); }

/* The guard itself: a rest the system warns of, called off, then the exit, a crash with no warning, and the next one. */
static void
the_guard(void) {
  pthread_t t;
  int st;
  nobody(); sandbox();
  setenv("PS5THEME_TEST_SHELL_CLOSING", "/tmp/unit-closing", 1);
  unlink("/tmp/unit-closing");
  shellui_called_off_ms = 300; shellui_left_ms = 200;
  pid_t p = home();
  pthread_create(&t, NULL, shellui_guard, NULL);
  CHECK(soon(is_watched)); CHECK(shellui_found() && shellui_looked());
  unit_put("/tmp/unit-closing", "");
  CHECK(soon(is_closing)); CHECK(soon(is_stale));
  CHECK(unit_there(BOX "/user/x/system") && unit_there(BOX "/app/ours"));   /* only what can't wait */
  unlink("/tmp/unit-closing");
  CHECK(soon(is_open));
  kill(p, SIGKILL); waitpid(p, &st, 0);
  CHECK(soon(is_out)); CHECK(soon(is_lost));
  CHECK(sandbox_closed(BOX "/app"));
  CHECK_INT(systems(), 2);
  usleep(400 * 1000);
  unit_run("umount " BOX "/user/x " BOX "/app");
  sandbox();
  p = home();
  CHECK(soon(is_watched)); CHECK(shellui_starting());
  unit_put("/tmp/unit-closing", "");
  CHECK(soon(is_closing));
  kill(p, SIGKILL); waitpid(p, &st, 0);
  CHECK(soon(is_out));
  usleep(400 * 1000);
  CHECK_INT(shellui_lost(), 1);   /* warned of: no crash */
}

/* No home screen for a long time: what may hold the console up is said, whichever way it is. */
static void
not_started_again(void) {
  nobody(); sandbox(); mkdir(LOG_DIR, 0755); unlink(LOG_FILE);
  int at = 3;   /* (BOX) */
  unit_run("rm -rf /user/bgft"); say_no_restart(at, 21);
  CHECK(strstr(unit_get(LOG_FILE), "hasn't started again 21 s") && strstr(unit_get(LOG_FILE), "/user/bgft missing"));
  unit_run("mkdir -p /user/bgft"); unlink(LOG_FILE); say_no_restart(at, 22); CHECK(strstr(unit_get(LOG_FILE), "/user/bgft there") != NULL);
  unlink(LOG_FILE); say_no_restart(-1, 23); CHECK(strstr(unit_get(LOG_FILE), "2 overlay(s) of ours left, the system's view of /user still there") != NULL);
  unit_run("umount " BOX "/user/x " BOX "/user/x " BOX "/app " BOX "/app"); unlink(LOG_FILE); say_no_restart(-1, 24);   /* no sandbox known, none of ours up */
  CHECK(strstr(unit_get(LOG_FILE), "0 overlay(s) of ours left, the system's view of /user taken down") != NULL);
}

int main(void) { unit_fresh(); mkdir("/mnt/sandbox", 0755); RUN(names); RUN(closed_and_made_again); RUN(built_after_the_home_screen); RUN(lists_that_fill_up); RUN(threads); RUN(on_a_crash); RUN(not_started_again); RUN(the_guard);  return unit_done(); }
