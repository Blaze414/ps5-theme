/* Updating: which newer copy to take, and when it has earned its place.

     found      a build newer than this one, in a payload folder or UPDATE_DIR, whole and matching its seal (build.c)
     kept       copied to VERSIONS_DIR under its digest; what is started is read back from there and checked again, so
                nothing done to the file it came from matters any more
     on trial   noted in UPDATE_TRIAL, on the disk before it is started: if the console goes down with it, the note is
                still there, and the version that ran before doesn't start it again
     proved     it has run for a while, answers, and no home screen is closing: noted too, and only now does it replace
                the installed copies (installed.c) and empty the update folder

   An update that never proves itself so leaves the older version where the console starts it from. It is tried again
   once its file has been put on the console anew. A running copy only starts a newer one at its own start or after
   rest mode (main.c); at any other time it says once that one is waiting. */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "update.h"
#include "build.h"
#include "config.h"
#include "fsguard.h"
#include "handover.h"
#include "installed.h"
#include "log.h"
#include "prefs.h"
#include "shellui.h"


#define RETRY_SECONDS 600   /* before starting the same file again when the loader didn't take it */
#define QUIET_SECONDS 10    /* unwritten this long: a copy that has finished coming in */
#define TIDY_SECONDS  60
#define PROOF_SECONDS 120   /* running this long, and answering: the update works */

#define V(v) (v) / 100, (v) % 100   /* for "%d.%02d" */


/* ---- the build being updated to, kept by its digest ---- */

static int
kept_path(const char *digest, char *path, size_t size) {
  return snprintf(path, size, "%s/%s.elf", VERSIONS_DIR, digest) < (int)size ? 0 : -1;
}

/* The program with this digest as it is kept, checked afresh (malloc'd), or NULL. */
static uint8_t *
kept_load(const char *digest, size_t *len) {
  char path[PATH_MAX];
  build_t b;
  if(!*digest || kept_path(digest, path, sizeof(path))) return NULL;
  uint8_t *prog = build_load(path, &b, len);
  if(prog && b.state == BUILD_INTACT && !strcmp(b.digest, digest)) return prog;
  free(prog);
  return NULL;
}

/* The program in a file that was found, kept and read back; NULL (said in the log) when it can't be. */
static uint8_t *
keep(const found_t *f, size_t *len) {
  char path[PATH_MAX];
  build_t b;
  uint8_t *prog = build_load(f->path, &b, len);
  if(!prog || b.state != BUILD_INTACT || strcmp(b.digest, f->build.digest)) {
    log_err("update: %s changed after it was checked; not started", f->path);
    free(prog);
    return NULL;
  }
  int rc = kept_path(b.digest, path, sizeof(path)) || fs_mkdirs(VERSIONS_DIR) || fs_write_file(path, prog, *len);
  free(prog);
  prog = rc ? NULL : kept_load(b.digest, len);
  if(!prog) log_err("update: could not keep a copy of %s in %s; not started", f->path, VERSIONS_DIR);
  return prog;
}

/* Only this copy's own build is kept once it has proved itself. */
static void
drop_other_kept(void) {
  char own[PATH_MAX], path[PATH_MAX];
  DIR *dir = opendir(VERSIONS_DIR);
  if(!dir) return;
  if(kept_path(build_self(), own, sizeof(own))) own[0] = 0;
  struct dirent *e;
  while((e = readdir(dir))) {
    if(e->d_name[0] == '.' || snprintf(path, sizeof(path), "%s/%s", VERSIONS_DIR, e->d_name) >= (int)sizeof(path)) continue;
    if(strcmp(path, own)) fs_unlink(path);
  }
  closedir(dir);
}


/* ---- the update on trial ----
   One line: the digest, then "sent" by the copy about to start it, "started" by the new copy itself, and "proved" by it
   once it works: a version that has worked is never on trial again, whatever starts it later. */

typedef struct { char digest[65], step[16]; time_t since; } trial_t;

static int
trial_read(trial_t *t) {
  struct stat st;
  memset(t, 0, sizeof(*t));
  FILE *f = fopen(UPDATE_TRIAL, "r");
  if(!f) return 0;
  int ok = !fstat(fileno(f), &st) && fscanf(f, "%64s %15s", t->digest, t->step) == 2;
  fclose(f);
  if(!ok) return 0;
  t->since = st.st_mtime;
  return 1;
}

static int
trial_write(const char *digest, const char *step) {
  char line[96];
  int n = snprintf(line, sizeof(line), "%s %s\n", digest, step);
  if(fs_write_file(UPDATE_TRIAL, line, (size_t)n)) return -1;
  /* The name as well as the content, where the console's storage can: it may go down a second from now. */
  int dir = open(BASE_DIR, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if(dir < 0 || fsync(dir)) log_msg("update: the folder of %s could not be synced: %s", UPDATE_TRIAL, strerror(errno));
  if(dir >= 0) close(dir);
  return 0;
}

static int
has_proved(const trial_t *t, const char *digest) {
  return !strcmp(t->digest, digest) && !strcmp(t->step, "proved");
}

void
update_trial_ends(void) {
  trial_t t;
  if(trial_read(&t) && !strcmp(t.digest, build_self()) && !has_proved(&t, build_self())) fs_unlink(UPDATE_TRIAL);
}

/* Whether a file is the update on trial, and no newer copy of it than that. */
static int
on_trial(const found_t *f, const trial_t *t) {
  return !strcmp(f->build.digest, t->digest) && !has_proved(t, t->digest) && f->placed <= t->since;
}

typedef struct { const trial_t *trial; int again; } again_t;

static void
note_put_again(const found_t *f, void *ctx) {
  again_t *a = ctx;
  if(f->build.state == BUILD_INTACT && !strcmp(f->build.digest, a->trial->digest) && f->placed > a->trial->since) a->again = 1;
}

static void
say_kept_older(int version, int running) {
  log_err("update: ps5-theme %d.%02d was started before and didn't prove itself; not started again until its file is put here anew", V(version));
  notify("PS5 Themes %d.%02d didn't finish starting last time, so %d.%02d stays. Copy it to the console again to give it another try.",
         V(version), V(running));
}

int
update_trial_begins(int running) {
  trial_t t;
  int noted = trial_read(&t);
  if(!*build_self() || has_proved(&t, build_self())) return 0;
  if(noted && !strcmp(t.digest, build_self()) && !strcmp(t.step, "started")) {
    again_t a = { &t, 0 };
    each_build_in(UPDATE_DIR, note_put_again, &a);
    each_installed_build(note_put_again, &a);
    if(!a.again) {
      if(running > 0) say_kept_older(my_version(), running);
      return -1;
    }
  }
  if(trial_write(build_self(), "started")) log_err("update: could not note in %s that this version is on trial", UPDATE_TRIAL);
  return 0;
}


/* ---- proved ---- */

static void
note_self(const found_t *f, void *ctx) {
  found_t *self = ctx;
  if(!self->path[0] && f->build.state == BUILD_INTACT && !strcmp(f->build.digest, build_self())) *self = *f;
}

/* This copy's own program, byte for byte: as kept, or from a file of the very same build. */
static uint8_t *
own_program(size_t *len) {
  static found_t self;
  build_t b;
  uint8_t *prog = kept_load(build_self(), len);
  if(prog || !*build_self()) return prog;
  self.path[0] = 0;
  each_build_in(UPDATE_DIR, note_self, &self);
  if(!self.path[0]) each_installed_build(note_self, &self);
  if(!self.path[0]) return NULL;
  prog = build_load(self.path, &b, len);
  if(prog && b.state == BUILD_INTACT && !strcmp(b.digest, build_self())) return prog;
  free(prog);
  return NULL;
}

/* 1 when no installed copy is older than this one, after putting this one in place of any that is. */
static int
refresh_installed(void) {
  size_t len = 0;
  int older = installed_outdated();
  if(!older) return 1;
  uint8_t *prog = own_program(&len);
  if(!prog) {
    log_msg("update: %d installed cop(ies) older than %d.%02d, and no copy of this build here to put in their place",
            older, V(my_version()));
    return 0;
  }
  int all = installed_refresh(prog, len);
  free(prog);
  return all;
}

/* UPDATE_DIR is only a drop box: a copy of ps5-theme there that isn't newer than this one has done its job (this copy
   came from it, or it is older), so it goes, once nothing has written to it for TIDY_SECONDS (not one still being
   copied in). Anything that isn't a ps5-theme build stays, and so do the installed copies. */
static void
tidy_one(const found_t *f, void *ctx) {
  if(f->build.version > my_version() || time(NULL) - f->mtime < TIDY_SECONDS) return;
  if(!fs_unlink(f->path)) {
    log_msg("update: removed %s from the update folder (%d.%02d, not newer than this copy)", strrchr(f->path, '/') + 1,
            V(f->build.version));
  }
}

/* Whether this copy has shown that it works: running for PROOF_SECONDS, its manager answering, the home screen up. */
static int
proved(void) {
  static int is;
  static long long since = -1;
  int need = PROOF_SECONDS;
#ifdef TEST_HOOKS
  const char *o = getenv("PS5THEME_TEST_PROOF_S");
  if(o) need = atoi(o);
#endif
  if(is) return 1;
  if(since < 0) since = mono_seconds();
  if(mono_seconds() - since < need || shellui_closing() || running_version() != version_value(PLUGIN_VERSION)) return 0;
  trial_t t;
  int noted = trial_read(&t), mine = !strcmp(t.digest, build_self());
  if(*build_self() && (!noted || mine) && !has_proved(&t, build_self())) {   /* (another version's failed trial stays noted) */
    if(mine) log_msg("update: %d.%02d works; it is the installed version from now on", V(my_version()));
    if(trial_write(build_self(), "proved")) log_err("update: could not note in %s that this version works", UPDATE_TRIAL);
  }
  drop_other_kept();
  return is = 1;
}


/* ---- looking for a newer copy ---- */

typedef struct { trial_t trial; found_t best; int failed; } look_t;

static void
note_newer(const found_t *f, void *ctx) {
  look_t *l = ctx;
  if(f->build.state != BUILD_INTACT || f->build.version <= my_version()) return;   /* (build_of_file says why, once) */
  if(on_trial(f, &l->trial)) {
    if(f->build.version > l->failed) l->failed = f->build.version;
  } else if(!l->best.path[0] || f->build.version > l->best.build.version) l->best = *f;
}

int
update_check(int start) {
  static int tries = 5, current;
  if(proved()) {
    if(tries > 0) {
      current = refresh_installed();
      installed_refresh_stop_tools();   /* (what it couldn't replace, it tries again with these) */
      tries = current ? 0 : tries - 1;
    }
    if(current) each_build_in(UPDATE_DIR, tidy_one, NULL);   /* its copy may still be what brings this version back after a restart */
  }

  static look_t look;
  const found_t *best = &look.best;
  memset(&look, 0, sizeof(look));
  trial_read(&look.trial);
  each_installed_build(note_newer, &look);
  each_build_in(UPDATE_DIR, note_newer, &look);
  if(look.failed > best->build.version) {
    static int said;
    if(said != look.failed) say_kept_older(look.failed, my_version());
    said = look.failed;
  }
  if(!best->path[0]) return 0;
  int version = best->build.version;

  /* Started at once if nothing has written to it for a while (at boot, before the theme is put back); one written
     lately only once it has looked the same at two checks in a row: never a file still being copied in. */
  static found_t looked;
  int quiet = time(NULL) - best->mtime >= QUIET_SECONDS;   /* (a file dated ahead of the clock isn't) */
  if(!quiet && (strcmp(best->path, looked.path) || best->size != looked.size || best->mtime != looked.mtime)) {
    looked = *best;
    return 0;
  }
  static found_t tried;
  static long long tried_at;   /* (forward-only clock) */
  int again = !strcmp(best->path, tried.path) && best->mtime == tried.mtime;
  if(!start) {
    static int told;
    if(told == version || again) return 0;   /* (or it couldn't be started: said) */
    told = version;
    log_msg("update: ps5-theme %d.%02d in %s is waiting for rest mode", V(version), best->path);
    if(pref_on("starts")) toast("PS5 Themes update ready", "Put the console in rest mode, or restart it, to finish updating to %d.%02d.", V(version));
    return 0;
  }
  if(again && mono_seconds() - tried_at < RETRY_SECONDS) return 0;
  tried = *best;
  tried_at = mono_seconds();

  size_t len = 0;
  uint8_t *prog = keep(best, &len);
  if(!prog) return 0;
  log_msg("update: found ps5-theme %d.%02d in %s, starting it", V(version), best->path);
  int known = has_proved(&look.trial, best->build.digest);
  int rc = known ? 0 : trial_write(best->build.digest, "sent");
  if(rc) log_err("update: could not note in %s that %d.%02d is on trial, so it isn't started", UPDATE_TRIAL, V(version));
  log_sync();
  if(!rc) rc = loader_start(prog, len);
  free(prog);
  if(rc) {
    if(!known) fs_unlink(UPDATE_TRIAL);   /* (it never ran) */
    notify("ps5-theme: found version %d.%02d but could not start it. Restart the console to update.", V(version));
    return 0;
  }
  if(pref_on("starts")) toast("Updating PS5 Themes", "To %d.%02d. Your theme stays on.", V(version));
  else log_msg("updating to %d.%02d (its notification is turned off in Settings)", V(version));
  return 1;
}
