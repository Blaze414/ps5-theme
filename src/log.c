/* Logging to LOG_FILE with rotation, plus console notifications. */

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <sys/socket.h>
#include <sys/stat.h>

#include "log.h"
#include "config.h"
#include "fsguard.h"
#include "platform.h"


#define LOG_ROTATE_BYTES (512 * 1024)

static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;
static _Thread_local int writing_log;   /* this thread holds log_lock: anything said meanwhile would wait on itself */


void
log_init(void) {
  struct stat st;
  if(!fstat(STDOUT_FILENO, &st) && S_ISFIFO(st.st_mode)) fcntl(STDOUT_FILENO, F_SETFL, O_NONBLOCK);   /* (see say_out) */
  fs_mkdirs(LOG_DIR);
}


/* A line for whoever started this copy (etaHEN's log, an ELF loader's client), never waiting: the starter may stop
   reading without closing, and on 2026-12-30 every thread hung at its next line once such a connection was full, the
   manager with them. What doesn't fit is lost there; the log file has it. Not O_NONBLOCK for a socket: the starter
   may write to the same one. */
static void
say_out(const char *line, size_t n) {
  if(send(STDOUT_FILENO, line, n, MSG_DONTWAIT | MSG_NOSIGNAL) >= 0 || errno != ENOTSOCK) return;
  if(write(STDOUT_FILENO, line, n) < 0) { /* nothing better to do */ }
}


/* log.txt -> log.1.txt -> log.2.txt, oldest dropped. Caller holds log_lock. */
static void
rotate_if_needed(void) {
  struct stat st;

  if(lstat(LOG_FILE, &st) || st.st_size < LOG_ROTATE_BYTES) return;
  fs_unlink(LOG_DIR "/log.2.txt");
  fs_rename(LOG_DIR "/log.1.txt", LOG_DIR "/log.2.txt");
  fs_rename(LOG_FILE, LOG_DIR "/log.1.txt");
}


static void
vlog(const char *level, const char *fmt, va_list ap) {
  char out[12 + 1200] = "[ps5-theme] ", *line = out + 12;   /* (the file's lines go without the name) */
  const size_t size = sizeof(out) - 12;
  struct timespec ts;
  struct tm tm;

  clock_gettime(CLOCK_REALTIME, &ts);
  localtime_r(&ts.tv_sec, &tm);
  int n = snprintf(line, size, "%04d-%02d-%02d %02d:%02d:%02d %s ",
                   tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                   tm.tm_hour, tm.tm_min, tm.tm_sec, level);
  if(n < 0) return;
  int m = vsnprintf(line + n, size - n - 1, fmt, ap);
  if(m < 0) return;
  n += m;
  if(n > (int)size - 2) n = (int)size - 2;
  line[n++] = '\n';

  if(!writing_log) {   /* (a refusal by the write guard while rotating: on stdout only) */
    pthread_mutex_lock(&log_lock);
    writing_log = 1;
    rotate_if_needed();
    int fd = fs_open_append(LOG_FILE, 1);   /* through the write guard, which says nothing here */
    if(fd >= 0) {
      if(write(fd, line, n) < 0) { /* nothing better to do */ }
      close(fd);
    }
    writing_log = 0;
    pthread_mutex_unlock(&log_lock);
  }

  say_out(out, 12 + (size_t)n);
}


/* For the moments that may come just before a kernel panic, which loses what the console hadn't written out: on
   2026-11-06 the lines of a stop and of the start after it went with one, and nothing said what had happened. Not
   for every line: each waits for the storage. */
void
log_sync(void) {
  if(writing_log) return;
  pthread_mutex_lock(&log_lock);
  int fd = fs_open_append(LOG_FILE, 1);
  if(fd >= 0) {
    if(fsync(fd)) { /* nothing better to do */ }
    close(fd);
  }
  pthread_mutex_unlock(&log_lock);
}


long long
mono_seconds(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long long)ts.tv_sec;
}


void
log_msg(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vlog("INFO ", fmt, ap);
  va_end(ap);
}


void
log_err(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vlog("ERROR", fmt, ap);
  va_end(ap);
}


/* A message as one line of the log. */
static void
log_notified(const char *title, const char *detail) {
  char line[1200];
  snprintf(line, sizeof(line), "%s%s%s", title, *detail ? ": " : "", detail);
  for(char *p = line; *p; p++) if(*p == '\n') *p = ' ';
  log_msg("notify: %s", line);
}


/* A notification of two lines with the plugin's icon (plat_toast), said in the log as one. */
void
toast(const char *title, const char *fmt, ...) {
  char detail[1024];
  va_list ap;

  va_start(ap, fmt);
  vsnprintf(detail, sizeof(detail), fmt, ap);
  va_end(ap);

  log_notified(title, detail);
  plat_toast(title, detail, TOAST_ICON);
}


void
notify(const char *fmt, ...) {
  char msg[1024];
  va_list ap;

  va_start(ap, fmt);
  vsnprintf(msg, sizeof(msg), fmt, ap);
  va_end(ap);

  log_notified(msg, "");
  plat_notify(msg);
}
