/* The running copy of the plugin, and taking its overlays out: for the
   plugin itself (a newer copy taking over, ShellUI exiting, stopping on
   request) and for ps5-theme-stop, which links this file with only the
   platform code. */

#include <arpa/inet.h>
#include <errno.h>
#include <limits.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "running.h"
#include "config.h"
#include "log.h"
#include "mounts.h"
#include "platform.h"
#include "shellui.h"

/* As many as can be recorded: the list is cut before it is narrowed to what a release takes out, so a smaller
   one left overlays in a closing home screen's sandbox once there were more than it held. */
#define RELEASE_MAX MAX_RECORDS


/* The process recorded in PID_FILE when it took the instance lock, if it is
   still that process (its start time the same, give or take START_SLACK: a
   reused pid is never taken for it), or else the one whose main thread is
   named TITLE_ID. Other than `self`; -1 if neither is found. Copies before
   1.51 write no PID_FILE.
   The start time is the kernel's boot time plus how long after boot the
   process started, and the boot time moves whenever the console sets its
   clock: matched to the microsecond (before 1.73), the copy that had run
   for 43 minutes wasn't recognised (2026-10-29), and 13.42 lists no thread
   names to find it by. */
#define START_SLACK_US (120ull * 1000000ull)

/* The copy PID_FILE names, while it still runs (other than `self`): its pid, and its version and start
   (`version` -1 in files from before 2.03, which don't record it). 0 if it has gone. */
static int
recorded_copy(int self, int *version, unsigned long long *started) {
  int pid = 0, v = -1;
  unsigned long long start = 0;
  FILE *f = fopen(PID_FILE, "r");
  if(f) {
    int n = fscanf(f, "%d %llu %d", &pid, &start, &v);
    if(n < 2) pid = 0;
    if(n < 3) v = -1;
    fclose(f);
  }
  unsigned long long now = pid > 0 && pid != self && start ? plat_process_start(pid) : 0;
  if(!now || (now > start ? now - start : start - now) > START_SLACK_US) return 0;
  if(version) *version = v;
  if(started) *started = start;
  return pid;
}

int
running_copy(int self) {
#ifdef TEST_HOOKS
  if(getenv("PS5THEME_TEST_NOT_FOUND")) return -1;
#endif
  int pid = recorded_copy(self, NULL, NULL);
  return pid ? pid : plat_find_named_thread(TITLE_ID, self);
}

/* The version of the copy holding the lock as it recorded it, and how many seconds before this copy it
   started; -1 if it isn't known (it has gone, or it is from before 2.03). */
int
locked_copy_version(int *seconds_before) {
  int v = -1;
  unsigned long long started = 0, mine = plat_process_start(getpid());
  if(!recorded_copy(getpid(), &v, &started) || v < 0) return -1;
  if(seconds_before) *seconds_before = mine > started ? (int)((mine - started) / 1000000ull) : 0;
  return v;
}

/* One request to the copy answering on this console's web port. The reply
   (headers and body) goes to `out`. 0 on a 200 reply. */
int
local_request(const char *method, const char *path, char *out, size_t size) {
  struct sockaddr_in addr = { .sin_family = AF_INET, .sin_port = htons(WEB_PORT) };
  struct timeval tv = { .tv_sec = 3 };
  char req[256];
  size_t got = 0;

  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if(fd < 0) return -1;
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
  plat_socket_nosigpipe(fd);
  int n = snprintf(req, sizeof(req), "%s %s HTTP/1.1\r\nHost: 127.0.0.1\r\nX-PS5-Theme: 1\r\n"
                   "Content-Length: 0\r\nConnection: close\r\n\r\n", method, path);
  if(connect(fd, (struct sockaddr *)&addr, sizeof(addr)) || send(fd, req, n, 0) != n) {
    close(fd);
    return -1;
  }
  while(got + 1 < size) {
    ssize_t r = recv(fd, out + got, size - 1 - got, 0);
    if(r < 0 && errno == EINTR) continue;
    if(r <= 0) break;
    got += r;
  }
  close(fd);
  out[got] = 0;
  return strncmp(out, "HTTP/1.1 200", 12) ? -1 : 0;
}



/* A mount point that is overlaid only in the home screen's own views: inside
   /user (games' and apps' pictures), in a sandbox's view of it or not, or a
   sandbox's view of the fonts folder (FONT_DIR is never overlaid itself, so
   only the sandbox form counts). */
int
title_mount_point(const char *on) {
  int in_sandbox = !strncmp(on, "/mnt/sandbox/", 13);
  if(in_sandbox) {
    on = strchr(on + 13, '/');
    if(!on) return 0;
  }
  static const char fonts[] = "/common/font";
  size_t n = strlen(on);
  if(in_sandbox && n >= sizeof(fonts) - 1 && !strcmp(on + n - (sizeof(fonts) - 1), fonts)) return 1;
  return !strncmp(on, "/user/", 6) || !strncmp(on, "/original_user/", 15);
}

/* A sandbox's view of the fonts folder: never put in live, from the app or not. */
int
font_mount_point(const char *on) {
  static const char fonts[] = "/common/font";
  size_t n = strlen(on);
  return !strncmp(on, "/mnt/sandbox/", 13) && n >= sizeof(fonts) - 1 && !strcmp(on + n - (sizeof(fonts) - 1), fonts);
}

/* A home screen sandbox's view of the fonts folder: "<SHELLUI_SANDBOX><n>/.../common/font". */
static int
home_font_point(const char *on) {
  static const char fonts[] = "/common/font";
  size_t n = strlen(on);
  return !strncmp(on, SHELLUI_SANDBOX, sizeof(SHELLUI_SANDBOX) - 1) && n >= sizeof(fonts) - 1 &&
         !strcmp(on + n - (sizeof(fonts) - 1), fonts);
}

/* Is a font of ours in a home screen's sandbox? The home screen keeps its font files open for as long as it runs, so
   that overlay can't come out while it does. Both kernel panics after a stop came at the next start, after a stop
   that tried to take such a font out, couldn't (in use), and left it behind with no copy running: 1.93 on 2026-11-06
   and 1.96 on 2026-11-08, one font overlay each. Stops that found none (1.94, and four on 1.95) were fine. Left
   behind on purpose it would be no better: with no copy running, nothing takes it out when the home screen exits,
   and a font of ours left in a home screen's sandbox once kept the next home screen from starting (2026-10-29). So
   nothing stops while there is one. Read from the mount table, or the records where it can't be listed that way;
   1 when it can't be told either way. Safe from any thread. */
int
home_screen_font(void) {
  char (*mine)[1024] = malloc(sizeof(*mine) * RELEASE_MAX), line[PATH_MAX + 800];
  int n = mine ? plat_our_mounts(BASE_DIR "/", SHELLUI_SANDBOX, mine, RELEASE_MAX) : -1, found = 0;
  for(int i = 0; i < n && !found; i++) found = home_font_point(mine[i]);
  free(mine);
  if(n >= 0) return found;
  FILE *f = fopen(MOUNTS_FILE, "r");
  if(!f) return errno == ENOENT ? 0 : 1;
  while(!found && fgets(line, sizeof(line), f)) {
    line[strcspn(line, "\t\r\n")] = 0;
    found = home_font_point(line) && plat_is_our_mount(line, BASE_DIR "/");
  }
  fclose(f);
  return found;
}

/* In the system apps' update folder (a volume of the system's own, writable), or any sandbox's view of it: with ours
   in, the system couldn't take that volume down at a restart (2026-12-07, see take_out_early in shellui.c). */
int
rnps_mount_point(const char *on) {
  if(!strncmp(on, "/mnt/rnps/", 10)) return 1;
  if(strncmp(on, SANDBOX_ROOT "/", sizeof(SANDBOX_ROOT))) return 0;
  const char *slash = strchr(on + sizeof(SANDBOX_ROOT), '/');
  return slash && !strncmp(slash, "/mnt/rnps/", 10);
}

/* What a stop takes out: title_mount_point and rnps_mount_point (with no copy running, nothing would take them out
   before the home screen exits or the console restarts), but never a home screen's font (home_screen_font): tried
   while the home screen has it open, it stays all the same. */
int
stop_mount_point(const char *on) {
  return (title_mount_point(on) || rnps_mount_point(on)) && !home_font_point(on);
}


/* Inside one of the views a sandbox has of a folder the system can write (/user and its other name /original_user,
   /system_ex, /mnt/rnps): an overlay of ours there keeps the system from taking that view down when the app exits,
   and on 13.42 the system then removed empty folders of the real /user through it (/user/bgft among them, which
   every app's sandbox needs: no app, nor the next home screen, started until a restart; 2026-11-04). Taken out first
   when the mount table can't say which view each one is in. */
static int
inside_writable_view(const char *on) {
  return strstr(on, "/user/") || strstr(on, "/original_user/") || strstr(on, "/system_ex/") || strstr(on, "/mnt/rnps");
}

static pthread_mutex_t overlay_change = PTHREAD_MUTEX_INITIALIZER;
void overlays_lock(void)   { pthread_mutex_lock(&overlay_change); }
void overlays_unlock(void) { pthread_mutex_unlock(&overlay_change); }

void
overlays_lock_crashed(void) {
  for(int i = 0; i < 100 && pthread_mutex_trylock(&overlay_change); i++) usleep(10 * 1000);
}

int
take_out(const char *on, int tries) {
  for(;;) {
    overlays_lock();
    int rc = plat_is_our_mount(on, BASE_DIR "/") ? plat_unmount_once(on) : 1, e = errno;
    overlays_unlock();
    if(rc >= 0 || e != EBUSY || --tries <= 0) {
      errno = e;
      return rc;
    }
    usleep(200 * 1000);
  }
}


/* The overlays to take out, shared by the threads taking them out. */
typedef struct release_work {
  char (*list)[1024];
  const int *order;
  int n;
  atomic_int next, out, stuck;
  int pid;          /* a process whose exit the caller's thread looks for between unmounts; 0: none */
  long long gone;   /* when it was seen gone (CLOCK_MONOTONIC, ms); 0: not yet */
} release_work_t;

static long long
steady_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void
release_some(release_work_t *w, int watch) {
  for(int i; (i = atomic_fetch_add(&w->next, 1)) < w->n; ) {
    if(!plat_unmount_once(w->list[w->order[i]])) atomic_fetch_add(&w->out, 1);
    else atomic_fetch_add(&w->stuck, 1);
    if(watch && !w->gone && plat_wait_exit(w->pid, 0)) w->gone = steady_ms();
  }
}

static void *
release_worker(void *arg) {
  release_some(arg, 0);
  return NULL;
}

/* Newest view first, then the newest of ours. */
typedef struct { int view, at; } release_key_t;

static int
newest_view_first(const void *a, const void *b) {
  const release_key_t *x = a, *y = b;
  if(x->view != y->view) return x->view < y->view ? 1 : -1;
  return x->at < y->at ? 1 : x->at > y->at ? -1 : 0;
}

#define RELEASE_THREADS 4   /* the caller and three more: 115 overlays took up to a second one after another (13.42) */

/* Take this plugin's overlays (mounts of folders under BASE_DIR: stage folders and the stock layers put over overlays
   in use) out: those whose mount point starts with `under` and, with `match`, that it accepts; a few at a time. The
   order is the system's own when it takes a sandbox down: newest view first, so each of ours is out of a view before
   the system comes to that view. On 13.42 the last views it makes are the ones it takes down first: the home
   screen's /mnt/rnps, and the two apps' that close with it, vsh_asset; ours there came out last, after the system
   had tried, and those views stayed up for good, five after every rest (1.88). Where the table can't say which view
   each is in, those inside a view the system can write go first (inside_writable_view), newest first. They are
   found in the console's mount table, so an overlay missing from the records comes out too; where the table can't
   be listed that way, `recorded` (mount points, oldest first) is used. Never forced: one in use stays and is counted
   in *stuck. Only the newest mount at its point is taken off: an unmount by path takes the newest there, which for
   one of ours under a mount the system made later would be the system's, so such a one stays (counted in *stuck
   too). With `pid`, the caller's thread looks between unmounts for that process to be gone, and says when in *gone
   (CLOCK_MONOTONIC, ms; 0: not seen). The number taken out. */
static int
release_ordered(const char *under, int (*match)(const char *on), char (*recorded)[1024], int nrecorded, int *stuck,
                int pid, long long *gone) {
  char (*live)[1024] = malloc(sizeof(*live) * RELEASE_MAX);   /* per call: two threads use this */
  int *view = malloc(sizeof(int) * RELEASE_MAX);
  int *order = malloc(sizeof(int) * (size_t)(RELEASE_MAX > nrecorded ? RELEASE_MAX : nrecorded));
  release_key_t *keys = malloc(sizeof(*keys) * RELEASE_MAX);
  int n = -1, buried = 0;
  if(gone) *gone = 0;
  overlays_lock();   /* (the helpers below work for this caller) */
  if(live && order) n = plat_our_top_mounts(BASE_DIR "/", under, live, RELEASE_MAX, &buried, view);
  char (*list)[1024] = n >= 0 ? live : recorded;
  if(n < 0) n = nrecorded, buried = 0;
  *stuck = buried;
  if(!order) {   /* (no memory for the order: one after another, as listed) */
    int out = 0;
    for(int i = n - 1; i >= 0; i--) {
      if(strncmp(list[i], under, strlen(under)) || (match && !match(list[i]))) continue;
      if(list == recorded && !plat_is_our_mount(list[i], BASE_DIR "/")) continue;
      if(!plat_unmount_once(list[i])) out++;
      else (*stuck)++;
    }
    overlays_unlock();
    free(live);
    free(view);
    free(keys);
    return out;
  }
  int k = 0;
  if(list == live && view && keys) {
    for(int i = 0; i < n; i++) {
      if(match && !match(list[i])) continue;
      keys[k].view = view[i];
      keys[k++].at = i;
    }
    qsort(keys, (size_t)k, sizeof(*keys), newest_view_first);
    for(int i = 0; i < k; i++) order[i] = keys[i].at;
  } else {
    for(int pass = 0; pass < 2; pass++) {
      for(int i = n - 1; i >= 0; i--) {
        if(strncmp(list[i], under, strlen(under)) || (match && !match(list[i]))) continue;
        if((inside_writable_view(list[i]) ? 0 : 1) != pass) continue;   /* (pass 0: inside such views) */
        if(list == recorded && !plat_is_our_mount(list[i], BASE_DIR "/")) continue;
        order[k++] = i;
      }
    }
  }
#ifdef TEST_HOOKS
  if(getenv("PS5THEME_TEST_LOG_RELEASE") && k) {   /* the order, for a test */
    char said[4096];
    size_t at = (size_t)snprintf(said, sizeof(said), "taking out, in this order:");
    for(int i = 0; i < k && at < sizeof(said); i++) at += (size_t)snprintf(said + at, sizeof(said) - at, " %s", list[order[i]]);
    log_msg("%s", said);
  }
#endif
  release_work_t w = { list, order, k, 0, 0, 0, pid, 0 };
  pthread_t helpers[RELEASE_THREADS - 1];
  int started = 0;
  for(int t = 0; t < RELEASE_THREADS - 1 && k > 4 * (t + 1); t++) {
    if(!pthread_create(&helpers[t], NULL, release_worker, &w)) started++;
  }
  release_some(&w, pid > 0);
  for(int t = 0; t < started; t++) pthread_join(helpers[t], NULL);
  overlays_unlock();
  *stuck += atomic_load(&w.stuck);
  if(gone) *gone = w.gone;
  free(order);
  free(live);
  free(view);
  free(keys);
  return atomic_load(&w.out);
}

int
release_overlays(const char *under, int (*match)(const char *on), char (*recorded)[1024], int nrecorded, int *stuck) {
  return release_ordered(under, match, recorded, nrecorded, stuck, 0, NULL);
}

int
release_watching(const char *under, int (*match)(const char *on), int pid, long long *gone, int *stuck) {
  return release_ordered(under, match, NULL, 0, stuck, pid, gone);
}
