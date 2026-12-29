#include "../../src/session.c"

#include <sys/mount.h>

#include "unit.h"

#define NIGHT THEMES_DIR "/night"

/* A new start of the plugin: what session.c keeps in memory as at first. */
static void
restart(void) {
  closing = applying = ended = 0;
  atomic_store(&warned, 0);
}

static char why[320];
static int
begins(const char *note_was, const char *active) {
  restart();
  if(note_was) unit_put(SESSION_FILE, note_was);
  else unlink(SESSION_FILE);
  unlink(HELD_FILE);
  why[0] = 0;
  return session_begins(active, why, sizeof(why));
}

static void
which_ends_hold_the_theme(void) {
  unit_fresh();
  unit_run("mkdir -p " NIGHT);
  unit_put(NIGHT "/theme.ini", "name=Night, \"mine\"\n");
  static const struct { const char *was; int held; } cases[] = {
    { NULL, 0 }, { "", 0 }, { "running warned\n", 1 }, { "running unknown\n", 0 }, { "running\n", 0 },
    { "applying warned\n", 1 }, { "applying unknown\n", 1 }, { "applying", 0 }, { "closing warned\n", 0 },
    { "stopped warned\n", 0 }, { "stopped unknown\n", 0 }, { "nonsense warned\n", 0 },
    { "runningrunningrunningrunning warned\n", 0 }, { "\n\n", 0 }, { "warned running\n", 0 },
  };
  for(size_t i = 0; i < sizeof(cases) / sizeof(*cases); i++) {
    unit_put(ACTIVE_FILE, "night\n");
    int held = begins(cases[i].was, "night");
    if(held != cases[i].held) printf("  after \"%s\":\n", cases[i].was ? cases[i].was : "(no note)");
    CHECK_INT(held, cases[i].held);
    CHECK_STR(unit_get(ACTIVE_FILE), cases[i].held ? "none\n" : "night\n");
    CHECK_INT(unit_there(HELD_FILE), cases[i].held);
    CHECK(!strncmp(unit_get(SESSION_FILE), "running ", 8));
  }
  CHECK_INT(begins("running warned\n", "none"), 0);    /* nothing was on: nothing to leave off */
  CHECK_INT(begins("applying warned\n", "none"), 0);
}

static void
says_which_and_why(void) {
  char id[128], held_why[320];
  CHECK_INT(begins("running warned\n", "night"), 1);
  CHECK_STR(why, "Night, \"mine\" was left off because the PS5 didn't shut down normally last time.");
  CHECK_INT(session_held(id, sizeof(id), held_why, sizeof(held_why)), 1);
  CHECK_STR(id, "night");
  CHECK_STR(held_why, why);
  CHECK_INT(begins("applying warned\n", "night"), 1);
  CHECK_STR(why, "Night, \"mine\" was left off because applying it was cut short last time.");
  session_release();
  CHECK_INT(session_held(id, sizeof(id), held_why, sizeof(held_why)), 0);
  session_release();   /* twice is fine */
}

static void
held_files_that_make_no_sense(void) {
  char id[128], w[320];
  static const char *const bad[] = { "", "night", "night\n", "\n\n", "../../etc\nwhy\n", "gone\nwhy\n", "none\nwhy\n", "ni ght\nwhy\n" };
  for(size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) {
    unit_put(HELD_FILE, bad[i]);
    if(session_held(id, sizeof(id), w, sizeof(w))) printf("  taken: \"%s\"\n", bad[i]);
    CHECK_INT(session_held(id, sizeof(id), w, sizeof(w)), 0);
  }
  char big[4000];
  memset(big, 'a', sizeof(big) - 1);
  big[sizeof(big) - 1] = 0;
  unit_put(HELD_FILE, big);
  CHECK_INT(session_held(id, sizeof(id), w, sizeof(w)), 0);
}

/* The plugin's own crash, or a hard kill in the same boot, is not a crash of the console. */
static void
plugin_only(void) {
  unit_put(LAST_CRASH, "crash-1.txt\n");
  CHECK_INT(begins("running warned\n", "night"), 0);
  unlink(LAST_CRASH);
  unit_run("mkdir -p " STAGE_DIR "/g1-a /tmp/unit-view");
  CHECK_INT(mount(STAGE_DIR "/g1-a", "/tmp/unit-view", NULL, MS_BIND, NULL), 0);
  CHECK_INT(begins("running warned\n", "night"), 0);
  CHECK_INT(begins("applying warned\n", "night"), 1);   /* cut short is cut short, same boot or not */
  umount2("/tmp/unit-view", 0);
  CHECK_INT(begins("running warned\n", "night"), 1);
}

static void
notes_through_a_session(void) {
  CHECK_INT(begins("closing warned\n", "night"), 0);
  CHECK_STR(unit_get(SESSION_FILE), "running warned\n");
  session_applying(1);  CHECK_STR(unit_get(SESSION_FILE), "applying warned\n");
  session_closing(1);   CHECK_STR(unit_get(SESSION_FILE), "closing warned\n");   /* rest mode during an apply is normal */
  session_applying(0);  CHECK_STR(unit_get(SESSION_FILE), "closing warned\n");
  session_closing(0);   CHECK_STR(unit_get(SESSION_FILE), "running warned\n");
  session_ends();       CHECK_STR(unit_get(SESSION_FILE), "stopped warned\n");
  session_closing(1);   CHECK_STR(unit_get(SESSION_FILE), "stopped warned\n");
  session_closing(0);
  CHECK_INT(begins(NULL, "night"), 0);
  CHECK_STR(unit_get(SESSION_FILE), "running unknown\n");
  CHECK_INT(session_warned(), 0);
  session_closing(1);   CHECK_STR(unit_get(SESSION_FILE), "closing warned\n");
  CHECK_INT(session_warned(), 1);
  session_closing(0);   CHECK_STR(unit_get(SESSION_FILE), "running warned\n");
}

/* The report: the log up to this copy's own first line, under a name of its own, never over another's. */
static void
report_is_kept(void) {
  unit_run("rm -f " LOG_DIR "/*");
  char own[128];
  snprintf(own, sizeof(own), "x INFO  older line\nx INFO  ps5-theme starting, pid %d, now\nx INFO  this copy's\n", getpid());
  unit_put(LOG_DIR "/log.1.txt", "first of all\n");
  unit_put(LOG_FILE, own);
  save_report("Why.");
  save_report("Why.");   /* within the same second */
  int n = 0;
  char cmd[] = "ls " LOG_DIR "/crash-*.txt | wc -l";
  FILE *p = popen(cmd, "r");
  CHECK(p && fscanf(p, "%d", &n) == 1);
  if(p) pclose(p);
  CHECK_INT(n, 2);
  unit_run("cat $(ls " LOG_DIR "/crash-*.txt | head -1) > /tmp/unit-report");
  const char *r = unit_get("/tmp/unit-report");
  CHECK(!strncmp(r, "Why.\nNoticed by ps5-theme ", 26));
  CHECK(strstr(r, "first of all\n") && strstr(r, "older line\n"));
  CHECK(!strstr(r, "this copy's") && !strstr(r, "starting, pid"));
}

static void
report_of_a_long_log_and_none(void) {
  unit_run("rm -f " LOG_DIR "/*; head -c 700000 /dev/zero | tr '\\0' 'l' > " LOG_DIR "/log.1.txt; head -c 700000 /dev/zero | tr '\\0' 'm' > " LOG_FILE);
  save_report("Long.");
  unit_run("test $(cat " LOG_DIR "/crash-*.txt | wc -c) -le $((2 * 131072 + 1024)) && test $(cat " LOG_DIR "/crash-*.txt | wc -c) -ge $((2 * 131072))");
  unit_run("rm -f " LOG_DIR "/*");
  save_report("None.");
  unit_run("grep -q None. " LOG_DIR "/crash-*.txt");
}

/* Nothing can be written: the theme is still left off for this start, and nothing crashes. */
static void
disk_that_refuses(void) {
  unit_run("rm -rf " ACTIVE_FILE " " HELD_FILE " " SESSION_FILE " && mkdir -p " HELD_FILE "/x " ACTIVE_FILE "/x");
  restart();
  unit_put(SESSION_FILE, "running warned\n");
  CHECK_INT(session_begins("night", why, sizeof(why)), 1);
  unit_run("rm -rf " HELD_FILE " " ACTIVE_FILE " " SESSION_FILE " && mkdir -p " SESSION_FILE "/x");
  restart();
  CHECK_INT(session_begins("night", why, sizeof(why)), 0);
  session_applying(1);
  session_applying(0);
  session_ends();
  unit_run("rm -rf " SESSION_FILE);
}

static void
a_small_buffer_for_why(void) {
  char tiny[8] = "";
  restart();
  unit_put(SESSION_FILE, "applying warned\n");
  CHECK_INT(session_begins("night", tiny, sizeof(tiny)), 1);
  CHECK_STR(tiny, "Night, ");
}

/* The guard and the engine at once: the note is always one of the whole lines, and ends as they left it. */
static atomic_int over;
static void
from_two_threads(int t) {
  if(t == 0) { for(int i = 0; i < 40; i++) session_closing(i % 2 == 0); session_closing(0); atomic_store(&over, 1); }
  else if(t == 1) for(int i = 0; i <= 40; i++) session_applying(i % 2);
  else while(!atomic_load(&over)) {
    const char *s = unit_get(SESSION_FILE);
    if(strcmp(s, "running warned\n") && strcmp(s, "applying warned\n") && strcmp(s, "closing warned\n")) {
      printf("  tests/unit/test_session.c: read \"%s\"\n", s);
      __atomic_add_fetch(&unit_failed, 1, __ATOMIC_RELAXED);
      return;
    }
  }
}
static void
threads(void) {
  restart();
  atomic_store(&warned, 1);
  session_applying(0);
  unit_threads(3, from_two_threads);
  CHECK_STR(unit_get(SESSION_FILE), "running warned\n");
}

int
main(void) {
  RUN(which_ends_hold_the_theme);
  RUN(says_which_and_why);
  RUN(held_files_that_make_no_sense);
  RUN(plugin_only);
  RUN(notes_through_a_session);
  RUN(report_is_kept);
  RUN(report_of_a_long_log_and_none);
  RUN(disk_that_refuses);
  RUN(a_small_buffer_for_why);
  RUN(threads);
  return unit_done();
}
