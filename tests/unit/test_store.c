#include "../../src/store.c"

#include "status.h"
#include "unit.h"

#define T THEMES_DIR "/t"
#define S SNAP_DIR "/t"

static void
make(void) {
  unit_fresh();
  unit_run("mkdir -p " T "/files/a " T "/sources && echo one > " T "/files/a/x.png && echo src > " T "/sources/s.src && echo name=T > " T "/theme.ini");
}

static void
paths(void) {
  char p[PATH_MAX], tiny[20];
  CHECK_INT(theme_file_path("t", "/a/b", p, sizeof(p)), 0); CHECK_STR(p, T "/files/a/b");
  CHECK_INT(theme_file_path("t", "/a/b", tiny, sizeof(tiny)), -1);
  music_path("t", 3, p, sizeof(p)); CHECK_STR(p, T "/music3.wav");
  CHECK_INT(preview_path("t", "home", p, sizeof(p)), 0); CHECK_STR(p, T "/home.jpg");
  static const char *const kinds[] = { "background", "picture", "iconbg", "gamebg", "home", "cc" };
  for(size_t i = 0; i < 6; i++) CHECK_INT(preview_path("t", kinds[i], p, sizeof(p)), 0);
  CHECK_INT(preview_path("t", "", p, sizeof(p)), -1);
  CHECK_INT(preview_path("t", "../x", p, sizeof(p)), -1);
  choices_path("t", p, sizeof(p)); CHECK_STR(p, T "/choices.json");
  char q[PATH_MAX];
  CHECK_INT(source_path("t", "/a", p, sizeof(p)), 0);
  CHECK_INT(source_path("t", "/b", q, sizeof(q)), 0);
  CHECK(strcmp(p, q));
  CHECK_INT(source_path("t", "/a", tiny, sizeof(tiny)), -1);
}

static void
discard_puts_it_back(void) {
  make();
  CHECK(theme_exists("t") && !theme_exists("u") && !theme_exists("../themes") && !theme_exists(""));
  CHECK(!theme_unsaved("t"));
  CHECK_INT(keep_snapshot("t"), 0);
  CHECK(theme_unsaved("t"));
  unit_run("echo two > " T "/new && mv " T "/new " T "/files/a/x.png && echo more > " T "/files/y.png && rm " T "/theme.ini");
  CHECK_INT(keep_snapshot("t"), 0);   /* the first stays, not the changed one */
  CHECK_INT(restore_snapshot("t"), 0);
  CHECK_STR(unit_get(T "/files/a/x.png"), "one\n");
  CHECK_STR(unit_get(T "/theme.ini"), "name=T\n");
  CHECK(!unit_there(T "/files/y.png") && !theme_unsaved("t") && !unit_there(S ".trash"));
}

static void
save_and_nothing_to_discard(void) {
  CHECK(restore_snapshot("t"));           /* no saved copy: the theme's own files stay */
  CHECK_STR(unit_get(T "/files/a/x.png"), "one\n");
  CHECK_INT(keep_snapshot("t"), 0);
  drop_snapshot_part("t", "sources");
  CHECK(!unit_there(S "/sources") && unit_there(S "/theme.ini") && unit_there(T "/sources/s.src"));
  drop_snapshot("t");
  CHECK(!theme_unsaved("t") && theme_exists("t"));
  drop_snapshot("t");
  drop_snapshot_part("t", "sources");
  CHECK(restore_snapshot("gone"));
  CHECK_INT(keep_snapshot("gone"), -1);
  CHECK(!unit_there(SNAP_DIR "/gone") && !unit_there(SNAP_DIR "/gone.part"));
}

/* Every moment a Discard, or keeping a copy, can be cut off at: the theme is there after the next start. */
static void
cut_off_anywhere(void) {
  make(); keep_snapshot("t");
  unit_run("mv " T " " S ".trash");                    /* between the two steps */
  snapshots_recover();
  CHECK_STR(unit_get(T "/files/a/x.png"), "one\n");
  CHECK(theme_unsaved("t") && !unit_there(S ".trash"));
  unit_run("mv " T " " S ".trash && mv " S " " T);     /* after both, before the old one is removed */
  snapshots_recover();
  CHECK(theme_exists("t") && !unit_there(S ".trash") && !theme_unsaved("t"));
  unit_run("mkdir -p " S ".part/files");               /* while the copy was being made */
  snapshots_recover();
  CHECK(!theme_unsaved("t"));
  CHECK_INT(keep_snapshot("t"), 0);
  CHECK_STR(unit_get(S "/files/a/x.png"), "one\n");
  unit_run("mkdir -p '" SNAP_DIR "/.trash' '" SNAP_DIR "/a b.trash' " SNAP_DIR "/none.trash");
  snapshots_recover();
  CHECK(!unit_there(THEMES_DIR "/none"));
  unit_run("rm -rf " SNAP_DIR);
  snapshots_recover();                                 /* no folder at all */
}

/* No room for the copy: nothing is half made. (Files are links, so this is the case without them.) */
static void
no_room(void) {
  make();
  setenv("PS5THEME_TEST_NO_LINKS", "1", 1);
  unit_free_bytes(1);
  CHECK_INT(keep_snapshot("t"), -1);
  CHECK(!theme_unsaved("t") && !unit_there(S ".part") && theme_exists("t"));
  unit_free_bytes(100ull << 30);
  CHECK_INT(keep_snapshot("t"), 0);
  unsetenv("PS5THEME_TEST_NO_LINKS");
  drop_snapshot("t");
}

/* While one thread changes and discards, no reader ever sees the theme gone. */
static atomic_int stop_reading, saw_gone;
static void
swapping(int t) {
  if(!t) {
    for(int i = 0; i < 150; i++) { themes_lock(); if(keep_snapshot("t") || restore_snapshot("t")) atomic_fetch_add(&saw_gone, 1000); themes_unlock(); }
    atomic_store(&stop_reading, 1);
  } else while(!atomic_load(&stop_reading)) {
    if(t % 2) { if(!theme_exists("t")) atomic_fetch_add(&saw_gone, 1); }
    else {
      swap_read_begin();
      if(!theme_exists("t") || access(T "/files/a/x.png", F_OK)) atomic_fetch_add(&saw_gone, 1);
      swap_wait();   /* (holding it already: never on itself) */
      swap_read_end();
    }
    usleep(50);
  }
}
static void
readers_during_discard(void) {
  make();
  unit_threads(5, swapping);
  CHECK_INT(atomic_load(&saw_gone), 0);
  CHECK_STR(unit_get(T "/files/a/x.png"), "one\n");
}

int
main(void) {
  RUN(paths);
  RUN(discard_puts_it_back);
  RUN(save_and_nothing_to_discard);
  RUN(cut_off_anywhere);
  RUN(no_room);
  RUN(readers_during_discard);
  return unit_done();
}
