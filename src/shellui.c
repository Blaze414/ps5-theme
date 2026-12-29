/* The home screen's lifecycle: its process found and watched by a thread of its own (shellui_guard), so its exit is
   handled at once even while the main thread is busy applying a theme, and the sandboxes it and other apps leave
   behind. What the rest of the engine asks of it: may an overlay go into this sandbox now (shellui_box_unwatched,
   restart_hold, sandbox_closed), and has anything happened that it should act on (the shellui_* questions below).

   The rules, each found on a console (see docs/challenges.md):
   - nothing goes into the home screen's sandbox until its process runs and is watched;
   - ours in its views of /user come out as soon as the system begins closing it (rest mode, restarting, turning off),
     seconds before its process exits, and stay out until the next one runs (or the rest is called off): taken out
     at its exit, they weren't out in time at any rest from 2026-12-04 to 12-06 (take_out_early); so do ours in the
     system apps' update folder /mnt/rnps, wherever they are (2.00);
   - everything of ours comes out of that sandbox as the process begins to exit, before the system takes the sandbox
     down (an overlay left there stopped every app from starting, 1.44; on 2026-11-04 the system removed empty
     folders of the real /user through a view of it that an overlay of ours kept it from taking down), and out of
     the sandboxes of the apps that close with it, in the order the system takes their views down (1.89);
   - from that exit until the next home screen is watched, nothing goes into any sandbox (two apps' views covered as
     the system made them kept the console from waking, 1.79);
   - a sandbox whose app has exited is never covered again, until the system makes a new one under its name.

   Shared with the main thread through atomics only, and one small list under its own lock (dead_lock). */

#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <sys/stat.h>

#include "shellui.h"
#include "config.h"
#include "crash.h"
#include "log.h"
#include "mounts.h"
#include "platform.h"
#include "running.h"
#include "session.h"

static atomic_int shellui_seen;     /* found at least once (for the apply's hints) */
/* The ShellUI sandbox whose process the guard is watching (/mnt/sandbox/NPXS40087_<n>), -1 when none. Nothing of
   ours goes into a ShellUI sandbox but this one (see mount_overlay in apply.c). */
static atomic_int watched_box = -1;
static atomic_int guard_hunting;    /* ShellUI exited moments ago: its successor is looked for, and covered, at once */
static atomic_int shellui_between;  /* from ShellUI's exit until the next one is watched: no sandbox is touched */
static atomic_int rest_over;        /* the console woke from rest mode and has settled (shellui_rest_over) */
static atomic_uint lost;           /* home screens that closed with no warning from the system: crashes */
static atomic_int releasing;       /* the guard is taking ours out of a sandbox that closed */
static atomic_int home_closing;     /* the system began closing the watched one: nothing goes into its /user views */
static atomic_llong young_until;    /* a home screen there before this copy, in the first minutes after boot: pictures only (now_ms) */
static atomic_llong starting_until; /* games' pictures and fonts may go into the watched one until then (now_ms) */

static atomic_int guard_looked;     /* the guard's first look is done */
static atomic_int records_stale;    /* the guard took overlays out: the main thread tidies the records */
static atomic_int replan_now;       /* the guard found a new ShellUI: cover its views at once */
/* Home screens that closed after being up SHELLUI_UP_MS or more: a rest mode (or a restart of the console's own), not
   a crash as it started. The main thread's crash check starts its count again on each (note_view). */
static atomic_uint up_exits;


/* 1 while the home screen is restarting (from its exit until the next one is found and watched, as when the console
   goes into rest mode or wakes): then nothing goes into any app's sandbox. The system builds the next home screen's
   sandbox and those of the apps that start with it meanwhile, and on 13.42 the next home screen never started, so
   the console couldn't wake, after the plugin covered two such apps' views just as they were made (1.79). Their views
   are covered once the new home screen runs (the guard asks for that). Also 1 for closing_held. */
int
restart_hold(const char *on) {
  return (!strncmp(on, "/mnt/sandbox/", 13) && atomic_load(&shellui_between)) || closing_held(on);
}

/* From when the system begins closing the home screen until the next one is watched (or the rest is called off), 1 for
   its views of /user (in_home_user) and for /mnt/rnps anywhere (rnps_mount_point): nothing of ours goes in there (see
   take_out_early). */
static int in_home_user(const char *on);
int
closing_held(const char *on) {
  return atomic_load(&home_closing) && (in_home_user(on) || rnps_mount_point(on));
}

/* Is `on` in a ShellUI sandbox other than the one whose process the guard is watching? Nothing of ours goes into
   one (mount_overlay): a sandbox the system is still building (its process not started), one it is taking down,
   or one whose ShellUI is gone. On 13.42 (2026-10-29), the font overlaid in each new ShellUI sandbox while the
   system was still building it, as it woke from rest mode: two instances in a row never started, the system was
   left unable to take their sandboxes down (our overlay on its font folder), and no ShellUI started again until
   the console was restarted. Watched, every overlay in it comes out the moment it exits (shellui_guard). */
int
shellui_box_unwatched(const char *on) {
  if(strncmp(on, SHELLUI_SANDBOX, sizeof(SHELLUI_SANDBOX) - 1)) return 0;
  const char *n = on + sizeof(SHELLUI_SANDBOX) - 1;
  if(*n < '0' || *n > '9') return 1;
  return atoi(n) != atomic_load(&watched_box);
}


/* Sandboxes (/mnt/sandbox/<app>_<n>/) whose app has exited: nothing of ours goes in again, so the launcher's teardown
   of them finds nothing of ours (see shellui_guard). 13.42 gives a name to a new sandbox once the old one under it is
   gone: on 2026-11-06 the two apps that close with the home screen came back as NPXS40101_000 and NPXS40102_000 after
   each rest, and the home screen could take a number lower than its last. So a name is closed only until its old
   sandbox is gone or a new one is made under it (sandboxes_reborn), and the number says nothing of which is newer:
   the mount table does, as it lists mounts in the order they were made. The older sandboxes of the same apps that
   the system left up are closed with it, as they would otherwise be the newest once it is gone. Marked by the guard
   thread, read by all. */
static pthread_mutex_t dead_lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
  char box[40];
  unsigned seq;   /* which closing it was (dead_seq) */
  unsigned gen;   /* watch_gen then: a home screen watched since has a higher one */
} dead[128];
static int ndead;
static unsigned dead_seq;
static struct { char box[40]; unsigned times; } closings[64];   /* how often each name closed (the crash check) */
static int nclosings, closings_next;
/* Home screens watched (one more for each), and the sandbox of the latest, set together by the guard thread. */
static atomic_uint watch_gen;

/* The sandbox a mount point is in, "/mnt/sandbox/<app>_<n>/" written to
   `out`; 0 if it is in none. */
int
sandbox_of(const char *on, char *out, size_t size) {
  static const char prefix[] = "/mnt/sandbox/";
  if(strncmp(on, prefix, sizeof(prefix) - 1)) return 0;
  const char *name = on + sizeof(prefix) - 1, *slash = strchr(name, '/');
  if(!slash || !strchr(name, '_') || strchr(name, '_') > slash) return 0;
  return snprintf(out, size, "%.*s/", (int)(slash - on), on) < (int)size;
}

/* Guard thread: `box` closed (its app exited: counted, for the crash check), or an older one left up. The oldest goes
   when the list is full. */
static void
sandbox_mark_dead(const char *box, int exited) {
  pthread_mutex_lock(&dead_lock);
  int i = 0;
  while(i < ndead && strcmp(dead[i].box, box)) i++;
  if(i == ndead) {
    if(ndead == (int)(sizeof(dead) / sizeof(*dead))) memmove(dead, dead + 1, sizeof(dead) - sizeof(*dead)), ndead--, i--;
    snprintf(dead[ndead].box, sizeof(dead[0].box), "%s", box);
    ndead++;
  }
  dead[i].seq = ++dead_seq;
  dead[i].gen = atomic_load(&watch_gen);
  if(!exited) {
    pthread_mutex_unlock(&dead_lock);
    return;
  }
  int c = 0;
  while(c < nclosings && strcmp(closings[c].box, box)) c++;
  if(c == nclosings) {
    c = closings_next;
    closings_next = (closings_next + 1) % (int)(sizeof(closings) / sizeof(*closings));
    if(nclosings < (int)(sizeof(closings) / sizeof(*closings))) nclosings++;
    snprintf(closings[c].box, sizeof(closings[0].box), "%s", box);
    closings[c].times = 0;
  }
  closings[c].times++;
  pthread_mutex_unlock(&dead_lock);
}

/* Is `on` in a sandbox whose app was seen exiting, and that the system hasn't made again since? */
int
sandbox_closed(const char *on) {
  char box[64];
  int closed = 0;
  if(!sandbox_of(on, box, sizeof(box))) return 0;
  pthread_mutex_lock(&dead_lock);
  for(int i = 0; i < ndead && !closed; i++) closed = !strcmp(dead[i].box, box);
  pthread_mutex_unlock(&dead_lock);
  return closed;
}

unsigned
sandbox_closings(const char *box) {
  unsigned times = 0;
  pthread_mutex_lock(&dead_lock);
  for(int c = 0; c < nclosings && !times; c++) if(!strcmp(closings[c].box, box)) times = closings[c].times;
  pthread_mutex_unlock(&dead_lock);
  return times;
}

/* `on`, a view's mount point: if it is a sandbox's app0 view ("/mnt/sandbox/<app>_<n>/app0"), where <n> begins in
   it; NULL if not. */
static const char *
app0_of(const char *on) {
  static const char root[] = SANDBOX_ROOT "/";
  if(strncmp(on, root, sizeof(root) - 1)) return NULL;
  const char *under = strchr(on + sizeof(root) - 1, '_');
  return under && plat_is_app0(under + 1) ? under + 1 : NULL;
}

/* Before reading the table for sandboxes_reborn: only what was closed, and watched, by then is judged by it. */
void
sandbox_look_begin(sandbox_look_t *look) {
  pthread_mutex_lock(&dead_lock);
  look->seq = dead_seq;
  pthread_mutex_unlock(&dead_lock);
  look->gen = atomic_load(&watch_gen);
  look->watched = atomic_load(&watched_box);
}

/* With the views of a look at the table (plat_list_views: in the order made), all of them (`complete`) or not: a
   closed name opens again once its old sandbox is gone (none of its views left; the system takes a sandbox's views
   down and never adds to one whose app has exited), once a home screen watched since runs in it, or once it was
   built again after the first view of that home screen's sandbox: its app0 view (plat_is_app0), the system's mount
   of the app's own folder as it builds a sandbox to run it. Its old one was built before the home screen whose exit
   closed it, and that home screen's successor's sandbox after. Only the app0 view counts where the table has any:
   other programs mount into closed sandboxes' folders too (a payload mounting /user/data into every sandbox folder
   it finds, 2026-11-08). Where it has none, a view of it made after counts. Any thread. */
void
sandboxes_reborn(const plat_view_t *views, int n, int complete, const sandbox_look_t *look) {
  char again[4][40];
  int nagain = 0, first = -1, app0s = 0;
  char home[48] = "";
  if(look->watched >= 0) snprintf(home, sizeof(home), "%s%03d/", SHELLUI_SANDBOX, look->watched);
  for(int v = 0; v < n && first < 0 && *home; v++) if(!strncmp(views[v].on, home, strlen(home))) first = v;
  for(int v = 0; v < n && !app0s; v++) app0s = app0_of(views[v].on) != NULL;
  pthread_mutex_lock(&dead_lock);
  for(int i = 0; i < ndead;) {
    size_t len = strlen(dead[i].box);
    int last = -1, built = -1, since = look->gen > dead[i].gen, open = 0;
    for(int v = n - 1; v >= 0 && last < 0; v--) if(!strncmp(views[v].on, dead[i].box, len)) last = v;
    for(int v = n - 1; v >= 0 && built < 0; v--) {
      if(!strncmp(views[v].on, dead[i].box, len) && app0_of(views[v].on)) built = v;
    }
    if(dead[i].seq > look->seq) open = 0;   /* closed after the table was read */
    else if(since && *home && !strcmp(home, dead[i].box)) open = 2;
    else if(since && first >= 0 && (app0s ? built : last) > first) open = 2;
    else if(last < 0 && complete && n > 0) open = 1;
    if(!open) {
      i++;
      continue;
    }
    if(open == 2 && nagain < 4) snprintf(again[nagain++], sizeof(again[0]), "%.*s", (int)len - 1, dead[i].box + strlen(SANDBOX_ROOT "/"));
    memmove(dead + i, dead + i + 1, sizeof(*dead) * (size_t)(ndead - i - 1));
    ndead--;
  }
  pthread_mutex_unlock(&dead_lock);
  for(int a = 0; a < nagain; a++) log_msg("%s: a new sandbox under the name of one that closed, covered as any other", again[a]);
}


/* The sandboxes named `prefixes`<n> (/mnt/sandbox/<app>_<n>) with a mount, oldest first (plat_sandboxes): the last
   is the running one. Where the table shows no mount, the one with the highest number there is a folder of (the
   system keeps old sandboxes' folders). */
#define MAX_BOX_APPS 3
static void
sandboxes_of(const char *const *prefixes, int n, int (*box)[PLAT_MAX_BOXES], int *count) {
  if(n > MAX_BOX_APPS || plat_sandboxes(prefixes, n, BASE_DIR "/", box, count)) {
    for(int a = 0; a < n; a++) count[a] = 0;
  }
  for(int a = 0; a < n && a < MAX_BOX_APPS; a++) {
    if(count[a]) continue;
    int newest = -1;
    DIR *d = opendir(SANDBOX_ROOT);
    struct dirent *e;
    const char *name = prefixes[a] + strlen(SANDBOX_ROOT "/");
    while(d && (e = readdir(d))) {
      if(strncmp(e->d_name, name, strlen(name))) continue;
      int inst = atoi(e->d_name + strlen(name));
      if(inst > newest) newest = inst;
    }
    if(d) closedir(d);
    if(newest >= 0) box[a][count[a]++] = newest;
  }
}

/* The sandbox ShellUI runs in: the system builds it before starting it, and only one ShellUI runs at a time. */
static int
newest_shellui_box(void) {
  static const char *const prefix[] = { SHELLUI_SANDBOX };
  int box[1][PLAT_MAX_BOXES], count[1];
  sandboxes_of(prefix, 1, box, count);
  return count[0] ? box[0][count[0] - 1] : -1;
}


static long long
clock_ms(clockid_t which) {
  struct timespec t;
  clock_gettime(which, &t);
  return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static long long now_ms(void) { return clock_ms(CLOCK_MONOTONIC); }

/* ShellUI's sandbox `inst` as "/mnt/sandbox/NPXS40087_<n>/" in `box`; if not known, the one with the overlay of
   ours made last. 0 if there is none. */
static int
shellui_box(int inst, char *box, size_t len) {
  static char points[MAX_RECORDS][1024];   /* guard thread only */
  if(inst < 0) {
    int n = plat_our_mounts(BASE_DIR "/", SHELLUI_SANDBOX, points, MAX_RECORDS);   /* in the order made */
    if(n <= 0) return 0;
    inst = atoi(points[n - 1] + sizeof(SHELLUI_SANDBOX) - 1);
  }
  snprintf(box, len, "%s%03d/", SHELLUI_SANDBOX, inst);
  return 1;
}

/* Inside a home screen sandbox's view of /user, by either of its names (".../user/...", ".../original_user/..."):
   the views there the system can write that hold overlays of ours (the game icons in the icon style). */
static int
in_home_user(const char *on) {
  if(strncmp(on, SHELLUI_SANDBOX, sizeof(SHELLUI_SANDBOX) - 1)) return 0;
  const char *slash = strchr(on + sizeof(SHELLUI_SANDBOX) - 1, '/');
  return slash && (!strncmp(slash, "/user/", 6) || !strncmp(slash, "/original_user/", 15));
}

/* The system began closing the home screen (plat_shell_closing: rest mode, restarting, or turning off): ours in its
   views of /user, and ours in /mnt/rnps, come out now, seconds before its process exits (7 s on 2026-12-06), and
   nothing goes back in (restart_hold) until the next home screen is watched or the rest is called off (called_off).
   - /user: taken out as it exited, with everything else of ours in its sandbox, they weren't out in time: at every
     rest from 2026-12-04 to 12-06 (1.97) it was gone 34-152 ms after its exit began while ours took 79-745 ms, and
     the kernel log of 12-06 shows the system, unable to take that view down, then removing empty folders of the real
     /user through it. Ours in its other views can't do that (the system can't write those).
   - /mnt/rnps: at a restart or turning off the system unmounts that volume. At 4 of 5 restarts on 2026-12-06/07 it
     couldn't, right after it couldn't take down the views of it with ours inside (the home screen's and two other
     apps'), and after one of them it came back empty: the downloaded updates of the system apps were gone. The
     plugin is ended before the home screen exits then, so they come out here or not at all. */
static char early_box[48];   /* guard thread only */
static int
in_early_box(const char *on) {
  return early_box[0] && !strncmp(on, early_box, strlen(early_box)) && in_home_user(on);
}

static void
take_out_early(int inst) {
  atomic_store(&home_closing, 1);   /* first: see mount_overlay */
  atomic_store(&rest_over, 0);
  if(!shellui_box(inst, early_box, sizeof(early_box))) early_box[0] = 0;
  int stuck = 0, rnps_stuck = 0;
  long long t0 = now_ms();
  int out = release_watching(SANDBOX_ROOT "/", in_early_box, 0, NULL, &stuck);
  long long t1 = now_ms();
  int rnps = release_watching(SANDBOX_ROOT "/", rnps_mount_point, 0, NULL, &rnps_stuck);   /* the views first, then the volume */
  int more = 0;
  rnps += release_watching("/mnt/rnps/", NULL, 0, NULL, &more);
  rnps_stuck += more;
  if(out || rnps) atomic_store(&records_stale, 1);
  log_msg("the console is going into rest mode, restarting or turning off: %d overlay(s) taken out of the home screen's "
          "view of /user in %lld ms, and %d out of /mnt/rnps in %lld ms, before it closes", out, t1 - t0, rnps, now_ms() - t1);
  if(stuck) log_err("the console is going into rest mode, restarting or turning off: %d overlay(s) in the home screen's "
                    "view of /user could not be taken out", stuck);
  if(rnps_stuck) log_err("the console is going into rest mode, restarting or turning off: %d overlay(s) in /mnt/rnps could "
                         "not be taken out", rnps_stuck);
}

/* The flag clear again for shellui_called_off_ms, the same home screen still running: the rest was called off, and its
   view of /user is covered again. Not at once: on 2026-12-06 the home screen exited after the system had gone into
   rest mode, and a flag cleared then would have put ours back just before the system took the view down. */
#define CALLED_OFF_MS  10000
int shellui_called_off_ms = CALLED_OFF_MS;

static void
called_off(void) {
  atomic_store(&home_closing, 0);
  atomic_store(&replan_now, 1);   /* covered again at once */
  log_msg("rest mode was called off (the home screen still runs %d s after the system stopped closing it): its view of "
          "/user and /mnt/rnps are covered again", shellui_called_off_ms / 1000);
}

#define CLOSING_LOOK_MS 50     /* how often the system is asked whether it is closing the watched ShellUI */
#define EXIT_LOOK_MS   10      /* how often a watched ShellUI is asked whether its exit has begun */
#define EXIT_GONE_MS   10000   /* the longest it is waited for to be gone, after its exit began */
#define RESTART_SAY_S  20      /* no new ShellUI this long after one exited: said, with what may hold it up */
#define LEFT_LOOK_MS   5000    /* when the sandboxes that closed with it are looked at, after it exited */
int shellui_left_ms = LEFT_LOOK_MS;
/* A home screen up this long before it closed had come up and been used: rest mode only follows one that has. One
   crashing as it started was replaced every 9 s on 13.42 (1.31); rests one after another, as quickly as a person
   could, came 30 s apart (1.87), and three of them in a minute took the theme down as a crash loop; the quickest,
   with 1.88, left a home screen up 24 s. */
#define SHELLUI_UP_MS  15000
int shellui_up_ms = SHELLUI_UP_MS;
/* Games' pictures and fonts go only into a home screen that is just starting, never into one that has been running
   (the user's choice, 2026-12-22, after a shutdown with them put into one up for an hour and a half). Long enough
   for the views its sandbox gets as it starts, which settle first (VIEW_SETTLE_MS in watch.c). */
#define HOME_STARTING_MS 15000
int shellui_starting_ms = HOME_STARTING_MS;
/* A copy started soon after the console booted (OnionHEN's autoloader) finds a home screen that is still starting,
   though it is there before the copy: it counts as starting until the console has been up this long. Before 2.08 a
   copy started then showed games' pictures at once, the font after rest mode (the user, 2026-12-26). Pictures
   only, never the font: that stays for a home screen seen starting. The steady clock counts from boot. */
#define BOOT_YOUNG_MS 180000
int shellui_boot_young_ms = BOOT_YOUNG_MS;
/* Awake this long after rest mode before a newer copy is started (shellui_rest_over). Counted from the wake, not from
   the new home screen: on 13.42 that starts as the console goes into rest mode, about 15 s before it sleeps. */
#define REST_SETTLE_MS 20000
int shellui_rest_settle_ms = REST_SETTLE_MS;

/* The sandboxes closing with the home screen: its own and, the apps that close with it (SHELLUI_COMPANIONS), their
   running ones. Guard thread only. */
static const char *const companions[] = SHELLUI_COMPANIONS;
#define NCOMPANIONS ((int)(sizeof(companions) / sizeof(*companions)))
static char closing[1 + NCOMPANIONS][48];
static int nclosing;
static long long left_look;   /* when to look at what the system left of them (now_ms); 0: done */

static int
in_closing(const char *on) {
  for(int i = 0; i < nclosing; i++) if(!strncmp(on, closing[i], strlen(closing[i]))) return 1;
  return 0;
}

/* ShellUI is exiting (rest mode, or a crash): its sandbox (see shellui_box) is closed, and our overlays in it come
   out at once, by the mount table, before the launcher (SceLncService) takes it down. An overlay of ours left inside
   its views of folders the system can write then keeps it from taking them down: on 13.42 no game or app would start
   until a restart (CE-105733-9, 1.44), and on 2026-11-04 the system removed empty folders of the real /user through
   such a view, /user/bgft among them, which every sandbox needs, so no home screen started again until a restart.
   So they are taken out as its exit begins (`began`, ms), not once it is gone (the launcher starts on its sandbox
   then), a few at a time, in the order the system takes the views down (release_watching); what it still has open
   then comes out once it is gone. The apps that close with it at every rest lose their sandboxes then too, and ours
   in those come out with these: left there, the views they were in stayed up for good, after every rest (1.88). A
   companion that didn't close (the home screen alone crashed) shows the console's own vsh_asset until the next rest.
   None of these sandboxes is covered again until the system makes it anew (sandboxes_reborn); their successors' views
   are covered as soon as they appear. The records are tidied by the main thread. */
static void
release_sandbox(int pid, int inst, long long began, long long up) {
  char box[40], also[128] = "", more_said[96] = "";
  if(!shellui_box(inst, box, sizeof(box))) return;
  /* Its sandbox and the companions' running ones close; the others of these apps still up are older, left behind. */
  const char *apps[1 + NCOMPANIONS] = { SHELLUI_SANDBOX };
  for(int a = 0; a < NCOMPANIONS; a++) apps[1 + a] = companions[a];
  int boxes[1 + NCOMPANIONS][PLAT_MAX_BOXES], count[1 + NCOMPANIONS];
  sandboxes_of(apps, 1 + NCOMPANIONS, boxes, count);
  nclosing = 0;
  snprintf(closing[nclosing++], sizeof(closing[0]), "%s", box);
  for(int a = 0; a < NCOMPANIONS; a++) {
    if(!count[1 + a]) continue;
    int newest = boxes[1 + a][count[1 + a] - 1];
    snprintf(closing[nclosing++], sizeof(closing[0]), "%s%03d/", companions[a], newest);
    size_t at = strlen(also);
    snprintf(also + at, sizeof(also) - at, "%s%s%03d", at ? ", " : " and of ", companions[a] + strlen(SANDBOX_ROOT "/"),
             newest);
  }
  for(int i = 0; i < nclosing; i++) sandbox_mark_dead(closing[i], 1);   /* first: see mount_overlay */
  /* Only those listed before the closing one: one after it would be the system's next, being made already. */
  int mine = atoi(box + sizeof(SHELLUI_SANDBOX) - 1), at = 0;
  while(at < count[0] && boxes[0][at] != mine) at++;
  if(at == count[0]) at = 0;
  for(int a = 0; a < 1 + NCOMPANIONS; a++) {
    for(int k = 0; k < (a ? count[a] - 1 : at); k++) {
      char older[48];
      snprintf(older, sizeof(older), "%s%03d/", apps[a], boxes[a][k]);
      sandbox_mark_dead(older, 0);
    }
  }
  const char *name = box + strlen("/mnt/sandbox/");
  int len = (int)strlen(name) - 1, stuck;
  long long t0 = now_ms(), gone = 0;
  int out = release_watching(SANDBOX_ROOT "/", in_closing, began ? pid : 0, &gone, &stuck);
  long long done = now_ms();
  log_msg("ShellUI exited: %d overlay(s) taken out of its sandbox %.*s%s%s in %lld ms%s; up %lld s%s", out, len, name,
          also, *also ? " (closing with it)" : "", done - t0, began ? ", as its exit began" : "", up / 1000,
          atomic_load(&home_closing) ? "" : "; the system gave no warning before (a crash, or its flag couldn't be read)");
  if(began) {
    int before = gone != 0;   /* gone while ours were still coming out */
    while(!gone) {
      if(plat_wait_exit(pid, EXIT_LOOK_MS)) gone = now_ms();
      else if(now_ms() - began >= EXIT_GONE_MS) break;
    }
    int more = release_watching(SANDBOX_ROOT "/", in_closing, 0, NULL, &stuck);
    if(more) snprintf(more_said, sizeof(more_said), "; %d more overlay(s) taken out (in use until then)", more);
    if(!gone) log_msg("ShellUI still there %d s after its exit began%s", EXIT_GONE_MS / 1000, more_said);
    else if(before) log_msg("ShellUI gone %lld ms after its exit began, before ours were all out%s", gone - began, more_said);
    else log_msg("ShellUI gone %lld ms after its exit began, %lld ms after ours were out%s", gone - began, gone - done, more_said);
  }
  atomic_store(&records_stale, 1);
  if(stuck) log_err("ShellUI exited: %d overlay(s) in its sandbox could not be taken out", stuck);
  left_look = now_ms() + shellui_left_ms;
}

/* LEFT_LOOK_MS (shellui_left_ms) after the home screen exited: which of the system's views are still up in the sandboxes that closed
   with it, for the log. One the system couldn't take down (an overlay of ours still in it as it tried) stays up until
   the console restarts. Each sandbox's view of the console's data folder stays whatever was in it (every old
   sandbox keeps one on 13.42, also of apps the plugin never touches), so that one isn't counted. A sandbox the system
   has made again under the same name (sandboxes_reborn) isn't a leftover: it is said as such. */
static void
look_at_left(void) {
  static char up[64][1024];   /* guard thread only */
  char said[640] = "", names[160] = "", again[96] = "";
  int left = 0, ours_left = 0;
  plat_view_t *views = malloc(sizeof(*views) * PLAT_MAX_VIEWS);
  if(views) {
    sandbox_look_t look;
    sandbox_look_begin(&look);
    int n = plat_list_views(views, PLAT_MAX_VIEWS);
    sandboxes_reborn(views, n, n < PLAT_MAX_VIEWS, &look);
    free(views);
  }
  for(int b = 0; b < nclosing; b++) {
    int ours, n = plat_others_under(BASE_DIR "/", closing[b], up, 64, &ours);
    if(n < 0) return;   /* (the table can't be listed: emulated mounts) */
    const char *box = closing[b] + strlen(SANDBOX_ROOT "/");
    size_t at = strlen(names);
    snprintf(names + at, sizeof(names) - at, "%s%.*s", at ? ", " : "", (int)strlen(box) - 1, box);
    if(n && !sandbox_closed(closing[b])) {   /* a new one */
      at = strlen(again);
      snprintf(again + at, sizeof(again) - at, "%s%.*s", at ? ", " : "", (int)strlen(box) - 1, box);
      continue;
    }
    ours_left += ours;
    for(int i = 0; i < n; i++) {
      if(i >= 64) {   /* (counted, not named) */
        left++;
        continue;
      }
      const char *rel = up[i] + strlen(closing[b]);
      if(!strcmp(rel, "data")) continue;
      left++;
      at = strlen(said);
      if(at < sizeof(said) - 80) snprintf(said + at, sizeof(said) - at, "%s%.*s%s", at ? ", " : "", (int)strlen(box), box, rel);
    }
  }
  char also[128] = "";
  if(*again) snprintf(also, sizeof(also), "; made again under the same name since: %s", again);
  if(!left && !ours_left) {
    log_msg("%d s after the home screen exited, the system had taken down the sandboxes that closed with it (%s)%s",
            shellui_left_ms / 1000, names, also);
  } else {
    log_msg("%d s after the home screen exited, %d of the system's view(s) in the sandboxes that closed with it were "
            "still up, which stay until a restart: %s%s%s", shellui_left_ms / 1000, left, *said ? said : "none",
            ours_left ? " (with overlays of ours still in them)" : "", also);
  }
  log_sync();   /* (the exit's lines too) */
}

/* No new ShellUI RESTART_SAY_S after one exited (the console doesn't wake): what may hold the system up, said once,
   for a report. */
static void
say_no_restart(int inst, long long secs) {
  char box[40] = "", user[64];
  static char left[MAX_RECORDS][1024];   /* guard thread only */
  struct stat st;
  int ours = shellui_box(inst, box, sizeof(box)) ? plat_our_mounts(BASE_DIR "/", box, left, MAX_RECORDS) : -1;
  snprintf(user, sizeof(user), "%suser", box);
  log_err("the home screen hasn't started again %lld s after it exited (its old sandbox: %d overlay(s) of ours left, "
          "the system's view of /user %s; /user/bgft %s): if the console doesn't wake, hold its power button until it "
          "beeps twice", secs, ours < 0 ? 0 : ours, ours >= 0 && plat_mounted_under(user) > 0 ? "still there" : "taken down",
          stat("/user/bgft", &st) ? "missing" : "there");
}


/* On a fatal signal (crash.c's handler: system calls and static memory only): our overlays out of ShellUI's
   sandbox, newest first, as the guard takes them out when ShellUI exits. With no copy running, one left there
   would stop the system taking the sandbox down at rest mode (no home screen, or no app starting, until the
   console restarts). From the records, read whole into a static buffer; only one the path shows as ours comes
   off, never a mount of the system's. */
void
crash_release(void) {
  static char buf[512 << 10];
  static char *ons[MAX_RECORDS];
  int fd = open(MOUNTS_FILE, O_RDONLY), n = 0;
  if(fd < 0) return;
  ssize_t len = 0, r;
  while(len < (ssize_t)sizeof(buf) - 1 && (r = read(fd, buf + len, sizeof(buf) - 1 - (size_t)len)) > 0) len += r;
  close(fd);
  buf[len] = 0;
  for(char *p = buf; *p && n < MAX_RECORDS;) {
    char *end = strchr(p, '\n'), *tab = strchr(p, '\t');
    if(end) *end = 0;
    if(tab && (!end || tab < end)) *tab = 0;
    if(!strncmp(p, SHELLUI_SANDBOX, sizeof(SHELLUI_SANDBOX) - 1)) ons[n++] = p;
    if(!end) break;
    p = end + 1;
  }
  atomic_store(&watched_box, -1);   /* and nothing more goes in */
  overlays_lock_crashed();
  for(int i = n - 1; i >= 0; i--) if(plat_is_our_mount(ons[i], BASE_DIR "/")) plat_unmount_once(ons[i]);
}


void *
shellui_guard(void *arg) {
  int logged = -1, after_exit = 0, last_inst = -1, said = 0, released = 0, was_none = 0;
  unsigned long long released_start = 0;   /* (a pid can come again: the same process has the same start) */
  long long exited = 0;
  (void)arg;
  crash_thread_init(CRUMB_GUARD);
  for(;;) {
    crumb(CRUMB_GUARD, "looking for ShellUI");
    int pid = plat_find_process(SHELLUI_PROCESS);
    if(pid > 0 && pid == released && plat_process_start(pid) == released_start) {
      pid = -1;   /* still winding down 10 s after its exit began: not watched again */
    }
    if(left_look && now_ms() >= left_look) {
      left_look = 0;
      look_at_left();
    }
    if(pid <= 0) {
      atomic_store(&guard_looked, 1);
      was_none = 1;
      /* Soon after it exits, a new one starts: looked for often then, so its views are covered as soon as its
         process is there (see watched_box), early enough for what it reads as it starts. */
      int soon = after_exit && mono_seconds() - exited < 30;
      atomic_store(&guard_hunting, soon);
      if(after_exit && !said && mono_seconds() - exited >= RESTART_SAY_S) {
        said = 1;
        say_no_restart(last_inst, mono_seconds() - exited);
      }
      usleep(soon ? 10 * 1000 : 1000 * 1000);
      continue;
    }
    /* Its process runs in the newest of its sandboxes: the system builds one before starting it, and only one
       ShellUI runs at a time. Only now does anything of ours go in. */
    unsigned long long start = plat_process_start(pid);
    int inst = newest_shellui_box();
    /* One found where there was none is starting; one already there when this copy started is not, unless the
       console booted a few minutes ago. */
    int seen_starting = was_none || after_exit;
    atomic_store(&starting_until, seen_starting ? now_ms() + shellui_starting_ms : 0);
    long long young_ms = shellui_boot_young_ms - now_ms();
    atomic_store(&young_until, !seen_starting && young_ms > 0 ? now_ms() + young_ms : 0);
    was_none = 0;
    atomic_store(&watched_box, inst);
    atomic_fetch_add(&watch_gen, 1);     /* (after: see sandbox_look_begin) */
    /* Only an exit the system announced is rest mode; one it didn't is a crash. */
    int resting = atomic_exchange(&home_closing, 0) && after_exit;
    int slept = 0;               /* seen not awake since */
    long long awake_since = 0;   /* and awake again since (now_ms) */
    atomic_store(&shellui_between, 0);   /* (after: its own sandbox is the watched one first) */
    atomic_store(&guard_hunting, 0);
    atomic_store(&guard_looked, 1);
    if(pid != logged) log_msg("watching ShellUI (pid %d, sandbox _%03d) to take overlays out of its sandbox when it exits", pid, inst);
    logged = pid;
    if(!atomic_exchange(&shellui_seen, 1) || after_exit) atomic_store(&replan_now, 1);
    after_exit = 0;
    said = 0;
    crumb(CRUMB_GUARD, "watching ShellUI");
    long long watched = now_ms();   /* about when it started (but the first, there before the plugin was) */
    long long watched_wall = clock_ms(CLOCK_REALTIME);
    long long began = 0;   /* when its exit was seen beginning; 0: seen only once it was gone */
    int closing = plat_shell_closing();   /* (one already set as it is found is no new rest) */
    long long clear_since = 0;            /* the flag clear again since (now_ms), ours held out; 0: not */
    for(int look = 0; !plat_wait_exit(pid, EXIT_LOOK_MS); look++) {
      if(plat_process_exiting(pid)) {
        began = now_ms();
        break;
      }
      if(!(look % (CLOSING_LOOK_MS / EXIT_LOOK_MS))) {
        int now_closing = plat_shell_closing();
        if(now_closing && !closing && !atomic_load(&home_closing)) take_out_early(inst);
        if(now_closing || !atomic_load(&home_closing)) clear_since = 0;
        else if(!clear_since) clear_since = now_ms();
        else if(now_ms() - clear_since >= shellui_called_off_ms) called_off(), clear_since = 0;
        closing = now_closing;
        session_closing(now_closing || atomic_load(&home_closing));   /* (after ours are out: that can't wait) */
        int power = resting ? plat_power_state() : 0;
        if(resting && power != PLAT_AWAKE) {
          if(!slept) log_msg("the console is in rest mode (power state %d)", power);
          slept = 1;
          awake_since = 0;
        } else if(resting && slept && !awake_since) {
          awake_since = now_ms();
        } else if(resting && slept && now_ms() - awake_since >= shellui_rest_settle_ms) {
          resting = 0;
          log_msg("the console has been awake for %d s after rest mode", shellui_rest_settle_ms / 1000);
          atomic_store(&rest_over, 1);
        }
      }
      if(left_look && now_ms() >= left_look) {
        left_look = 0;
        look_at_left();
      }
      if(inst < 0 && !(look % (5000 / EXIT_LOOK_MS))) atomic_store(&watched_box, inst = newest_shellui_box());
    }
    atomic_store(&rest_over, 0);
    atomic_store(&shellui_between, 1);   /* first: nothing goes into any sandbox until the next one runs */
    atomic_store(&starting_until, 0);
    atomic_store(&young_until, 0);
    atomic_store(&watched_box, -1);      /* nor more into this one (see mount_overlay in apply.c) */
    /* How long it was up, by the longer of two clocks: the steady one may stand still while the console sleeps in
       rest mode, and the console's own is set from the network after it starts (set back, it says less). */
    long long up = (began ? began : now_ms()) - watched, up_wall = clock_ms(CLOCK_REALTIME) - watched_wall;
    if(up_wall > up) up = up_wall;
    if(up >= shellui_up_ms) atomic_fetch_add(&up_exits, 1);   /* before its successor's sandbox can be seen */
    crumb(CRUMB_GUARD, "taking overlays out of ShellUI's sandbox");
    atomic_store(&releasing, 1);
    release_sandbox(pid, inst, began, up);
    atomic_store(&releasing, 0);
    released = pid;
    released_start = start;
    last_inst = inst;
    after_exit = 1;
    exited = mono_seconds();
    /* Only where the system is known to warn: elsewhere every rest would count. */
    if(!atomic_load(&home_closing) && session_warned()) atomic_fetch_add(&lost, 1);
    atomic_store(&guard_hunting, 1);
  }
  return NULL;
}


/* What the main thread asks. */
int shellui_found(void)          { return atomic_load(&shellui_seen); }
int shellui_starting(void)       { return now_ms() < atomic_load(&starting_until); }
int shellui_young(void)          { return now_ms() < atomic_load(&young_until); }
int shellui_looked(void)         { return atomic_load(&guard_looked); }
int shellui_hunting(void)        { return atomic_load(&guard_hunting); }
int shellui_records_stale(void)  { return atomic_exchange(&records_stale, 0); }
int shellui_replan_due(void)     { return atomic_exchange(&replan_now, 0); }
int shellui_replan_pending(void) { return atomic_load(&replan_now); }
int shellui_closing(void)        { return atomic_load(&home_closing) || atomic_load(&releasing); }
int shellui_rest_over(void)      { return atomic_exchange(&rest_over, 0); }
unsigned shellui_up_exits(void)  { return atomic_load(&up_exits); }
unsigned shellui_lost(void)      { return atomic_load(&lost); }
