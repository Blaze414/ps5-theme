/* ps5-theme-stop: stops the running ps5-theme and leaves its theme on the
   console, for when the manager can't be reached: start this, then start
   ps5-theme again (it carries on with the theme). Start it from a payload
   loader (port 9021) or PS5 Payload Manager.

   Whether a copy runs is decided by the plugin's instance lock alone, and
   overlays are only touched while this program holds that lock, so never
   under a running copy. A running copy is asked to stop over its web port
   first (nothing to look for), else, found by running_copy, by
   its signal (SIGUSR2): it takes out only the overlays of games' and apps'
   pictures, which must not stay in the home screen's view without a copy
   running to take them out at rest mode (no game or app would start after
   it), and exits. The rest of the theme stays; the next copy carries on and
   puts the pictures back. A copy that doesn't stop within two minutes is
   ended, and so is a copy from before 1.50 (it ends on the signal at once):
   the pictures' overlays are then taken out here. One that can't be found
   is left alone, with what this program saw written to DUMP_DIR/stop.txt.
   Nothing stops while a font of ours is in the home screen's sandbox
   (home_screen_font in running.c): the copy says no, and this program never
   signals or ends one then, and never tries to take that font out. */

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <sys/file.h>
#include <sys/stat.h>

#include "config.h"
#include "log.h"
#include "platform.h"
#include "running.h"

/* Which version this is: the plugin of a newer version puts its own copy in place of this one (installed.c). */
__attribute__((used)) static const char stop_marker[] = STOP_MARKER PLUGIN_VERSION ":" TITLE_ID;

#define STOP_WAIT_SECONDS 120
#define KILL_WAIT_SECONDS 10
#define MAX_LINES         2048


/* What the platform code logs goes to standard output here. */
static void
vlog(const char *level, const char *fmt, va_list ap) {
  printf("[ps5-theme-stop] %s", level);
  vprintf(fmt, ap);
  putchar('\n');
  fflush(stdout);
}

void
log_msg(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vlog("", fmt, ap);
  va_end(ap);
}

void
log_err(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vlog("error: ", fmt, ap);
  va_end(ap);
}


static void
say(const char *fmt, ...) {
  char msg[512];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(msg, sizeof(msg), fmt, ap);
  va_end(ap);
  plat_notify(msg);
  log_msg("%s", msg);
}


/* How it ended, in a plain notification: "<title>. <detail>". Not the plugin's toast with its icon: each time this
   program posted one (1.94, and twice on 1.97), the console's kernel log showed it posted, then the debugger catching
   the program ("mDBG: Sending signal"), and no exit; it stayed held there. With the plain notification (1.96) it
   exited as it should. */
static void
done(const char *title, const char *detail) {
  say("%s. %s", title, detail);
}


/* 0 once this program holds the lock, trying for up to `seconds`. */
static int
lock_within(int fd, int seconds) {
  for(int i = 0; i <= seconds * 5; i++) {
    if(!flock(fd, LOCK_EX | LOCK_NB)) return 0;
    if(i < seconds * 5) usleep(200 * 1000);
  }
  return -1;
}


/* Holding the lock: the overlays of games' and apps' pictures come out
   (stop_mount_point), and their records with them (MOUNTS_FILE: "<mount
   point>\t<source>\t<folder it shows>" per line, oldest first); the other
   records stay. */
static int
take_out_titles(int *stuck) {
  static char lines[MAX_LINES][PATH_MAX + 800], points[MAX_LINES][1024];
  int n = 0, npoints = 0, left = 0;
  FILE *f = fopen(MOUNTS_FILE, "r");
  while(f && n < MAX_LINES && fgets(lines[n], sizeof(lines[n]), f)) {
    lines[n][strcspn(lines[n], "\r\n")] = 0;
    if(!lines[n][0]) continue;
    snprintf(points[npoints++], sizeof(points[0]), "%.*s", (int)strcspn(lines[n], "\t"), lines[n]);
    n++;
  }
  if(f) fclose(f);
  int out = release_overlays("", stop_mount_point, points, npoints, stuck);
  for(int i = 0; i < n; i++) {
    int keep = !stop_mount_point(points[i]) || plat_is_our_mount(points[i], BASE_DIR "/");
    if(keep && left != i) memcpy(lines[left], lines[i], sizeof(lines[0]));
    left += keep;
  }
  if(left == n) return out;
  if(!left) {
    if(unlink(MOUNTS_FILE) && errno != ENOENT) log_err("could not update %s", MOUNTS_FILE);
    return out;
  }
  char tmp[PATH_MAX];
  snprintf(tmp, sizeof(tmp), "%s.tmp", MOUNTS_FILE);
  int ok = (f = fopen(tmp, "w")) != NULL;
  for(int i = 0; ok && i < left; i++) ok = fprintf(f, "%s\n", lines[i]) > 0;
  if(f) ok = !fclose(f) && ok;
  if(!ok || rename(tmp, MOUNTS_FILE)) {
    unlink(tmp);
    log_err("could not update %s", MOUNTS_FILE);
  }
  return out;
}


/* What this program saw, for when the running copy can't be found. */
static void
write_report(void) {
  mkdir(DUMP_DIR, 0755);
  FILE *f = fopen(DUMP_DIR "/stop.txt", "w");
  if(!f) return;
  char line[128] = "";
  FILE *pid = fopen(PID_FILE, "r");
  if(pid && !fgets(line, sizeof(line), pid)) line[0] = 0;
  if(pid) fclose(pid);
  fprintf(f, "# %s: %s", PID_FILE, line[0] ? line : "(none)\n");
  int recorded = atoi(line);   /* that process's start time as the console says it now, to compare */
  if(recorded > 0) fprintf(f, "# pid %d starts now at %llu\n", recorded, plat_process_start(recorded));
  char reply[256];
  fprintf(f, "# web port: %s\n", local_request("GET", "/api/status", reply, sizeof(reply)) ? "no answer" : "answers");
  fprintf(f, "# threads (pid tid name / process name)\n");
  plat_dump_threads(f);
  fclose(f);
}


static int run(void);

/* A running copy is left as it is while the home screen uses the theme's font (home_screen_font): said once, on the
   console. */
static int
keeps_running(int lock) {
  close(lock);
  done("PS5 Themes is still running",
       "The home screen is using your theme's font, and taking it out now can crash the console. To update, start the new version.");
  return 0;
}

/* Its own root and jail folders back before it exits (plat_exit), whichever way it ends.
   Its output can't end it: a loader on port 9021 makes the connection that sent this program its standard output,
   and PS5 Payload Manager closes that connection once it has sent it, so writing to it raises SIGPIPE. On 1.94
   (2026-11-08) the program was held after it notified, still holding the lock: no copy could start until the
   console restarted. 1.95 lets go of the lock first. 1.97 was held the same way with SIGPIPE ignored, each time right
   after its toast (see done). */
int
main(void) {
  signal(SIGPIPE, SIG_IGN);
  int rc = run();
  fflush(stdout);
  plat_exit(rc);   /* its folders back, then out at once, as the plugin ends: nothing of the libraries' runs after */
}

static int
run(void) {
  int stuck = 0, pid = -1, ended = 0;

  if(plat_init()) {
    say("ps5-theme-stop: could not get privileges. Is the console jailbroken?");
    return 1;
  }
  int lock = open(INSTANCE_LOCK, O_RDWR | O_CREAT, 0644);
  if(lock < 0) {
    say("ps5-theme-stop: cannot open %s (%s)", INSTANCE_LOCK, strerror(errno));
    return 1;
  }
  int asked = 0;
  if(flock(lock, LOCK_EX | LOCK_NB)) {
    /* A copy runs: asked over its web port first, which needs no looking for its process. */
    char reply[1024] = "";
    int web = 1;
#ifdef TEST_HOOKS
    web = !getenv("PS5THEME_TEST_NOT_FOUND") && !getenv("PS5THEME_TEST_NO_WEB");
#endif
    if(web && !local_request("POST", "/api/stop", reply, sizeof(reply))) {
      log_msg("asked ps5-theme to stop over its web port");
      asked = !lock_within(lock, STOP_WAIT_SECONDS);
      if(!asked) log_msg("ps5-theme did not stop within %d s of being asked", STOP_WAIT_SECONDS);
    } else if(web && !strncmp(reply, "HTTP/1.1 409", 12) && strstr(reply, STOP_DECLINED)) {
      return keeps_running(lock);
    }
  }
  if(!asked && flock(lock, LOCK_EX | LOCK_NB)) {
    pid = running_copy(getpid());
    if(pid <= 0) {
      write_report();
      say("ps5-theme-stop: ps5-theme is running but couldn't be found, so nothing was changed. "
          "Details are in %s/stop.txt.", DUMP_DIR);
      return 1;
    }
    if(home_screen_font()) return keeps_running(lock);   /* (it would say no; ended, the font would stay) */
    log_msg("asking ps5-theme (pid %d) to stop", pid);
    if(kill(pid, SIGUSR2) || lock_within(lock, STOP_WAIT_SECONDS)) {
      if(home_screen_font()) return keeps_running(lock);   /* it said no, or a new home screen got the font meanwhile */
      log_msg("ps5-theme (pid %d) did not stop; ending it", pid);
      kill(pid, SIGKILL);
      ended = 1;
      if(lock_within(lock, KILL_WAIT_SECONDS)) {
        say("ps5-theme-stop: ps5-theme could not be stopped, so nothing was changed.");
        return 1;
      }
    }
  }
  /* This program holds the lock now: no copy runs, and none starts until it
     lets go. What one that ended without stopping left comes out, and the
     lock goes at once, before anything else this program does can fail. */
  int out = take_out_titles(&stuck);
  int font = home_screen_font();
  close(lock);
  if(out) log_msg("took %d overlay(s) of games' and apps' pictures out", out);
  if(font) {   /* (a copy ended outright: etaHEN's Stop, or one before 1.97) */
    say("ps5-theme-stop: the theme's font is still in the home screen.\nRestart the console before starting ps5-theme again.");
  } else if(stuck) {
    say("ps5-theme-stop: %d game picture(s) are still in use.\nStart ps5-theme again before rest mode.", stuck);
  } else if(pid <= 0 && !asked) {
    done("PS5 Themes isn't running", "Start it to open the manager.");
  } else {
    done(ended ? "PS5 Themes was ended" : "PS5 Themes stopped", "Your theme stays on. Start PS5 Themes again to change it.");
  }
  return 0;
}
