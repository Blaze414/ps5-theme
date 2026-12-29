#include "../../src/prefs.c"

#include "unit.h"

static void again(void) { loaded = 0; }

static void
on_unless_said(void) {
  unit_fresh(); again();
  for(int i = 0; pref_name(i); i++) CHECK_INT(pref_on(pref_name(i)), 1);
  CHECK(!pref_name(-1));
  CHECK(!pref_name((int)NPREFS));
  CHECK_INT(pref_on("no such"), 1);
  CHECK_INT(pref_on(NULL), 1);
  CHECK_INT(pref_set("no such", 0), -1);
  CHECK_INT(pref_set("", 0), -1);
}

static void
kept(void) {
  CHECK_INT(pref_set("tips", 0), 0);
  CHECK_INT(pref_set("updates", 0), 0);
  CHECK_INT(pref_set("updates", 7), 0);
  again();
  CHECK_INT(pref_on("tips"), 0);
  CHECK_INT(pref_on("updates"), 1);
  CHECK_INT(pref_on("starts"), 1);
}

static void
files_of_other_kinds(void) {
  unit_put(PREFS_FILE, "tips\n=0\nstarts=\ntips=0x\nunknown=0\nprogress=1\nupdates=0");
  again();
  CHECK_INT(pref_on("tips"), 0);
  CHECK_INT(pref_on("starts"), 1);
  CHECK_INT(pref_on("updates"), 0);
  unit_run("head -c 100000 /dev/urandom > " PREFS_FILE);
  again();
  pref_on("tips");
  CHECK_INT(pref_set("tips", 1), 0);
  again();
  CHECK_INT(pref_on("tips"), 1);
}

/* A change that can't be kept isn't made. */
static void
disk_that_refuses(void) {
  unit_run("rm -rf " PREFS_FILE " && mkdir -p " PREFS_FILE "/x");
  again();
  CHECK_INT(pref_on("tips"), 1);
  CHECK(pref_set("tips", 0));
  CHECK_INT(pref_on("tips"), 1);
  unit_run("rm -rf " PREFS_FILE);
}

static void
flip(int t) {
  const char *mine = pref_name(t % 4);
  for(int i = 0; i < 30; i++) { pref_set(mine, i % 2); pref_on("starts"); }
}
static void
threads(void) {
  again();
  unit_threads(8, flip);
  again();
  for(int i = 0; i < 4; i++) CHECK_INT(pref_on(pref_name(i)), 1);   /* each one's last word was 1: none lost another's */
}

int
main(void) {
  RUN(on_unless_said);
  RUN(kept);
  RUN(files_of_other_kinds);
  RUN(disk_that_refuses);
  RUN(threads);
  return unit_done();
}
