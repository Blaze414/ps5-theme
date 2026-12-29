#include "../../src/status.c"

#include "unit.h"

static char s[RESULT_MAX + 8];

static void
progress_never_goes_back(void) {
  unit_fresh();
  CHECK_INT(apply_progress(s, sizeof(s)), -1); CHECK_STR(s, "");
  set_progress(0, "a"); CHECK_INT(apply_progress(s, sizeof(s)), 0);
  set_progress(40, "half %d", 4); CHECK_INT(apply_progress(s, sizeof(s)), 40); CHECK_STR(s, "half 4");
  set_progress(12, "b"); CHECK_INT(apply_progress(s, sizeof(s)), 40); CHECK_STR(s, "b");
  set_progress(900, "c"); CHECK_INT(apply_progress(s, sizeof(s)), 100);
  set_progress(-1, "%s", ""); CHECK_INT(apply_progress(s, sizeof(s)), -1); CHECK_STR(s, "");
  set_progress(5, "d"); CHECK_INT(apply_progress(s, sizeof(s)), 5);
  set_progress(-1, "%s", "");
}

static void
active_file(void) {
  static const struct { const char *text, *want; } cases[] = {
    { NULL, "none" }, { "", "none" }, { "\n", "none" }, { "night\n", "night" }, { "night", "night" }, { "night\r\nother\n", "night" },
    { "night day\n", "night" }, { " night\n", "none" }, { "none\n", "none" } };
  for(size_t i = 0; i < sizeof(cases) / sizeof(*cases); i++) {
    if(cases[i].text) unit_put(ACTIVE_FILE, cases[i].text); else unlink(ACTIVE_FILE);
    read_active(s, 128);
    CHECK_STR(s, cases[i].want);
  }
  CHECK_INT(write_active("day"), 0);
  read_active(s, 128); CHECK_STR(s, "day");
  CHECK_INT(status_take_request(), 1);
  CHECK_INT(status_take_request(), 0);
  unit_run("rm " ACTIVE_FILE "; mkdir -p " ACTIVE_FILE "/x");
  CHECK_INT(write_active("day"), -1);
  CHECK_INT(status_take_request(), 0);   /* nothing asked for when the choice couldn't be written */
  read_active(s, 128); CHECK_STR(s, "none");
  unit_run("rm -r " ACTIVE_FILE);
}

static void
an_apply(void) {
  CHECK_INT(applied_theme(s, 128), 0);
  status_apply_begins("day", 0);
  CHECK_INT(applying_theme(s, 128), 1); CHECK_STR(s, "day");
  CHECK_INT(applied_theme(s, 128), 0);
  status_apply_ends("day", 1);
  CHECK_INT(applying_theme(s, 128), 0);
  CHECK_INT(applied_theme(s, 128), 1); CHECK_STR(s, "day");
  status_apply_begins("night", 1);
  status_apply_ends("night", 0);
  CHECK_INT(applied_theme(s, 128), 0);   /* failed: neither is on */
  status_adopted("day"); CHECK_INT(applied_theme(s, 128), 1);
  status_apply_begins("", 1); CHECK_INT(applied_theme(s, 128), 1); CHECK_STR(s, "day");   /* on until it is off */
  CHECK_INT(applying_theme(s, 128), 1); CHECK_STR(s, ""); CHECK_INT(apply_progress(s, sizeof(s)), 0); CHECK_STR(s, "Taking the theme off"); CHECK_INT(apply_must_wait("day"), 1);
  status_apply_ends("", 1);
  CHECK_INT(applied_theme(s, 128), 0); CHECK_INT(applying_theme(s, 128), 0); CHECK_INT(apply_progress(s, sizeof(s)), -1); CHECK_STR(s, "");
  char big[RESULT_MAX * 2];
  memset(big, 'r', sizeof(big) - 1); big[sizeof(big) - 1] = 0;
  int had = last_result(s, sizeof(s));
  set_result("%s", big);
  CHECK_INT(last_result(s, sizeof(s)), had + 1); CHECK_INT(strlen(s), RESULT_MAX - 1); set_result("%s", big); CHECK_INT(last_result(s, sizeof(s)), had + 2);
  result_tip(5); result_rested(); last_result(s, sizeof(s)); CHECK_INT(strlen(s), RESULT_MAX - 1);   /* cut short: its end isn't the tip */
  set_result("Night applied. Rest."); result_tip(6); CHECK_INT(last_result(s, sizeof(s)), had + 3); CHECK_STR(s, "Night applied. Rest.");
  result_rested(); CHECK_INT(last_result(s, sizeof(s)), had + 3); CHECK_STR(s, "Night applied.");
  result_rested(); last_result(s, sizeof(s)); CHECK_STR(s, "Night applied.");   /* once */
  result_tip(6); set_result("Day applied."); result_rested(); last_result(s, sizeof(s)); CHECK_STR(s, "Day applied.");   /* another apply's */
}

static void
quiet_ones(void) {
  unlink("/tmp/notifications.txt");
  write_active("day"); status_take_request(); loud_wanted = 0;
  CHECK_INT(reapply_quietly("night", "no"), -1);
  CHECK_INT(status_take_request(), 0);
  CHECK_INT(reapply_quietly("day", "one"), 0);
  CHECK_INT(reapply_quietly("day", "one"), 0);
  CHECK_INT(reapply_quietly("day", "two"), 0);
  CHECK_INT(status_take_request(), 1);
  status_apply_begins("day", 1);
  CHECK_INT(status_apply_quiet(), 1);
  say_apply_note();
  CHECK_STR(unit_get("/tmp/notifications.txt"), "one\ntwo\n");
  say_apply_note();   /* once */
  CHECK_STR(unit_get("/tmp/notifications.txt"), "one\ntwo\n");
  status_apply_ends("day", 1);
  CHECK_INT(status_apply_quiet(), 0);
  reapply_quietly("day", "three");
  write_active("day");             /* you asked too: said as usual */
  status_apply_begins("day", 1);
  CHECK_INT(status_apply_quiet(), 0);
  status_apply_ends("day", 0);
  reapply_quietly("day", "four");
  write_active("night");
  status_apply_begins("night", 1);  /* another one: the note is dropped */
  CHECK_STR(apply_note, "");
  status_apply_ends("night", 1);
  write_active("day");
  char many[300];
  memset(many, 'm', 299); many[299] = 0;
  for(int i = 0; i < 10; i++) { many[0] = (char)('0' + i); reapply_quietly("day", many); }
  CHECK(strlen(quiet_note) < sizeof(quiet_note) && quiet_note[strlen(quiet_note) - 1] == 'm');
  status_apply_begins("day", 0);
  status_apply_ends("day", 1);
  status_take_request();
}

static void *try_wait(void *a) { *(int *)a = apply_must_wait("day"); return NULL; }
static void
when_to_wait(void) {
  unit_run("mkdir -p " THEMES_DIR "/day");
  CHECK_INT(apply_must_wait("day"), 0);
  unit_run("mkdir -p " SNAP_DIR "/day");
  CHECK_INT(apply_must_wait("day"), 1);
  unit_run("rm -r " SNAP_DIR "/day");
  atomic_store(&reapply_requested, 1); CHECK_INT(apply_must_wait("day"), 1); status_take_request();
  status_apply_begins("day", 1); CHECK_INT(apply_must_wait("day"), 1); status_apply_ends("day", 1);
  pthread_t t;
  int waits = 0;
  themes_lock();
  pthread_create(&t, NULL, try_wait, &waits);   /* says so at once, never waits for the lock */
  pthread_join(t, NULL);
  themes_unlock();
  CHECK_INT(waits, 1);
}

static atomic_int asked, taken, going, torn;
static void
engine_and_web(int t) {
  char b[256];
  if(!t) {
    for(int i = 0; i < 400; i++) {
      if(status_take_request()) atomic_fetch_add(&taken, 1);
      status_apply_begins("day", 1); set_progress(i % 100, "at %d", i); set_result("r%d", i); say_apply_note(); status_apply_ends("day", 1);
    }
    while(atomic_load(&going)) if(status_take_request()) atomic_fetch_add(&taken, 1);
  } else {
    for(int i = 0; i < 60; i++) {
      apply_state_t w; apply_state(&w); if(w.percent < 0 && !w.applying[0] && strcmp(w.applied, "day")) atomic_fetch_add(&torn, 1); applied_theme(b, sizeof(b)); applying_theme(b, sizeof(b)); last_result(b, sizeof(b));
      if(t == 1) { if(!write_active("day")) atomic_fetch_add(&asked, 1); }
      else reapply_quietly("day", "note");
      apply_must_wait("day");
    }
    atomic_fetch_sub(&going, 1);
  }
}
static void
threads(void) {
  atomic_store(&going, 3); status_adopted("day");
  unit_threads(4, engine_and_web);
  if(status_take_request()) atomic_fetch_add(&taken, 1);
  CHECK(atomic_load(&taken) >= 1);        /* asked for: applied at least once after */
  read_active(s, 128); CHECK_STR(s, "day");
  CHECK_INT(atomic_load(&torn), 0);       /* idle, yet not applied: an apply that ended, read half before and half after */
}

int
main(void) {
  RUN(progress_never_goes_back);
  RUN(active_file);
  RUN(an_apply);
  RUN(quiet_ones);
  RUN(when_to_wait);
  RUN(threads);
  return unit_done();
}
