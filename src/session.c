/* A note of how this copy's time on the console ends (SESSION_FILE), one line: what is under way, and whether the
   system has ever been seen warning before it closes the home screen.

   running   nothing special: left like this, with our overlays gone, the console went down without closing first
   applying  a theme is being applied: left like this, the plugin or the console went down in the middle of it
   closing   the system is closing the home screen: rest mode, a restart or turning off, all normal
   stopped   handed over, or stopped on request

   In the logs kept from 2026-12-16 to 12-29 every crash of the console (12-21, 12-28, 12-29) left "running" and
   every restart known to be normal left "closing", as did two times it was off for hours. */

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "session.h"
#include "config.h"
#include "fsguard.h"
#include "log.h"
#include "platform.h"
#include "status.h"
#include "theme.h"

#define REPORT_LOG_BYTES (128 * 1024)   /* of the log's end, in a report */

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int closing, applying, ended;    /* (lock) */
static atomic_int warned;               /* a console whose warning can't be read never gets a theme left off */

/* The note as things are now, whole and on the disk before this returns. */
static void
note(void) {
  char line[32];
  int n = snprintf(line, sizeof(line), "%s %s\n", ended ? "stopped" : closing ? "closing" : applying ? "applying" : "running",
                   atomic_load(&warned) ? "warned" : "unknown");
  if(fs_write_synced(SESSION_FILE, line, (size_t)n)) log_err("could not note in %s how this session is going: %s", SESSION_FILE, strerror(errno));
}

/* Called at every look: the note is written only when this changes. */
void
session_closing(int now) {
  static int was;   /* guard thread only */
  if(was == now) return;
  was = now;
  pthread_mutex_lock(&lock);
  closing = now;
  if(now) atomic_store(&warned, 1);
  note();
  pthread_mutex_unlock(&lock);
}

void
session_applying(int now) {
  pthread_mutex_lock(&lock);
  applying = now;
  note();
  pthread_mutex_unlock(&lock);
}

void
session_ends(void) {
  pthread_mutex_lock(&lock);
  ended = 1;
  note();
  pthread_mutex_unlock(&lock);
}

int
session_warned(void) {
  return atomic_load(&warned);
}


/* The last `max` bytes of a log file, added at *len. */
static void
add_tail(const char *path, char *buf, size_t *len, size_t max) {
  int fd = fs_open_read(path, LOG_DIR);
  if(fd < 0) return;
  off_t size = lseek(fd, 0, SEEK_END);
  lseek(fd, size > (off_t)max ? size - (off_t)max : 0, SEEK_SET);
  for(ssize_t n; max && (n = read(fd, buf + *len, max)) > 0; max -= (size_t)n) *len += (size_t)n;
  close(fd);
}

/* What led up to it, kept as a crash report: the log's end, up to this copy's own first line. Under a name nothing
   has yet, and nothing writes to it again. */
static void
save_report(const char *why) {
  char path[256], mine[64], *buf = malloc(2 * REPORT_LOG_BYTES + 1024);
  if(!buf) return;
  size_t len = (size_t)snprintf(buf, 1024, "%s\nNoticed by ps5-theme %s at its next start. The log up to then:\n\n", why, PLUGIN_VERSION);
  add_tail(LOG_DIR "/log.1.txt", buf, &len, REPORT_LOG_BYTES);   /* (log.txt may have just begun) */
  add_tail(LOG_FILE, buf, &len, REPORT_LOG_BYTES);
  buf[len] = 0;
  snprintf(mine, sizeof(mine), " starting, pid %d,", getpid());
  char *own = NULL;
  for(char *p = buf; (p = strstr(p, mine)); p++) own = p;
  if(own) {
    while(own > buf && own[-1] != '\n') own--;
    len = (size_t)(own - buf);
  }
  long long at = (long long)time(NULL);
  do snprintf(path, sizeof(path), "%s/crash-%lld.txt", LOG_DIR, at++); while(!access(path, F_OK));
  if(fs_write_file(path, buf, len)) log_err("could not save %s: %s", path, strerror(errno));
  else log_msg("the log up to then is kept in %s", path);
  free(buf);
}

int
session_begins(const char *active, char *why, size_t size) {
  char was[16] = "", heard[16] = "", title[128], line[512];
  static char ours[1][1024];
  FILE *f = fopen(SESSION_FILE, "r");
  int known = f && fscanf(f, "%15s %15s", was, heard) == 2;
  if(f) fclose(f);
  atomic_store(&warned, known && !strcmp(heard, "warned"));

  int cut = known && !strcmp(was, "applying");
  /* Overlays of ours still up: the console is still the same one, and only the plugin went away. Not when they can't
     be listed (-1), nor when the plugin itself crashed first: nothing was there to see the console close. */
  int crashed = known && !strcmp(was, "running") && session_warned() && access(LAST_CRASH, F_OK) &&
                !plat_our_mounts(STAGE_DIR "/", "/", ours, 1);
  int held = strcmp(active, "none") && (cut || crashed);
  if(held) {
    theme_title(active, title, sizeof(title));
    snprintf(why, size, cut ? "%s was left off because applying it was cut short last time."
                            : "%s was left off because the PS5 didn't shut down normally last time.", title);
    log_err("%s", why);
    save_report(why);
    int n = snprintf(line, sizeof(line), "%s\n%s\n", active, why);
    if(fs_write_synced(HELD_FILE, line, (size_t)n)) log_err("could not note in %s which theme was left off", HELD_FILE);
    if(write_active("none")) log_err("could not select the stock theme; '%s' stays off until this copy ends", active);
  }
  pthread_mutex_lock(&lock);
  note();
  pthread_mutex_unlock(&lock);
  return held;
}

int
session_held(char *id, size_t id_size, char *why, size_t why_size) {
  char dir[512];
  id[0] = why[0] = 0;
  FILE *f = fopen(HELD_FILE, "r");
  if(!f) return 0;
  int ok = fgets(id, (int)id_size, f) && fgets(why, (int)why_size, f);
  fclose(f);
  id[strcspn(id, "\n")] = why[strcspn(why, "\n")] = 0;
  if(!ok || !theme_name_valid(id)) return 0;
  snprintf(dir, sizeof(dir), "%s/%s", THEMES_DIR, id);
  return fs_is_dir(dir);
}

void
session_release(void) {
  if(!access(HELD_FILE, F_OK)) fs_unlink(HELD_FILE);
}
