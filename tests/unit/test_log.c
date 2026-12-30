#include <sys/socket.h>

#include "../../src/log.c"

#include "unit.h"

static int
lines_in(const char *path) {
  FILE *f = fopen(path, "r");
  int n = 0, c;
  while(f && (c = getc(f)) != EOF) n += c == '\n';
  if(f) fclose(f);
  return n;
}

static void
one_line_each(void) {
  unit_fresh();
  log_init();
  log_msg("one %d", 1);
  log_err("two");
  notify("three\nmore");
  toast("Four", "detail\n%s", "x");
  const char *t = unit_get(LOG_FILE);
  CHECK(strstr(t, "INFO  one 1\n") && strstr(t, "ERROR two\n") && strstr(t, "notify: three more\n") && strstr(t, "notify: Four: detail x\n"));
  CHECK_INT(lines_in(LOG_FILE), 4);
  char big[5000];
  memset(big, 'b', sizeof(big) - 1); big[sizeof(big) - 1] = 0;
  log_msg("%s", big);
  notify("%s", big);
  toast(big, "%s", big);
  CHECK_INT(lines_in(LOG_FILE), 7);   /* cut, still one line each */
  log_msg("%s", "");
  CHECK_INT(lines_in(LOG_FILE), 8);
  log_sync();
}

static void
fill(int t) { char x[500]; memset(x, 'a' + t, 499); x[499] = 0; for(int i = 0; i < 250; i++) { log_msg("%d %s", i, x); if(!(i % 50)) log_sync(); } }

/* Eight threads past the size it turns over at: no line lost or cut into another. */
static void
turned_over_by_threads(void) {
  unit_run("rm -f " LOG_DIR "/*");
  unit_threads(8, fill);
  struct stat st;
  CHECK(!stat(LOG_FILE, &st) && st.st_size < LOG_ROTATE_BYTES + 1200);
  CHECK(!stat(LOG_DIR "/log.1.txt", &st) && st.st_size < LOG_ROTATE_BYTES + 1200);
  CHECK(!stat(LOG_DIR "/log.2.txt", &st));
  CHECK_INT(lines_in(LOG_FILE) + lines_in(LOG_DIR "/log.1.txt") + lines_in(LOG_DIR "/log.2.txt"), 2000);
  unit_run("awk '{ s=$5; c=substr(s,1,1); gsub(c,\"\",s); if(length(s) || length($5) != 499) exit 1 }' " LOG_DIR "/log*.txt");
}

/* Nowhere to write it: said on stdout, and nothing hangs. */
static void
no_folder(void) {
  unit_run("rm -rf " LOG_DIR "; mkdir -p " LOG_FILE "/x");
  log_msg("lost"); log_err("lost"); log_sync();
  unit_run("rm -rf " LOG_DIR " && mkdir /tmp/elsewhere && ln -s /tmp/elsewhere " LOG_DIR);
  log_msg("never through a link"); log_sync();
  CHECK(!unit_there("/tmp/elsewhere/log.txt"));
  unit_run("rm " LOG_DIR);
  long long a = mono_seconds();
  CHECK(mono_seconds() >= a);
}

/* Started by the Themes App or an ELF loader, stdout is the starter's connection, which it may stop reading without
   closing: on 2026-12-30 each thread hung at its next line once that was full. Every line still reaches the file. */
static void
nobody_reads(int in, int out) {
  int keep = dup(STDOUT_FILENO);
  unit_run("rm -rf " LOG_DIR);
  fflush(stdout);
  dup2(out, STDOUT_FILENO);
  close(out);
  log_init();
  log_msg("first");
  char got[200];
  ssize_t n = read(in, got, sizeof(got) - 1);
  alarm(30);   /* (a write that waits ends the test here) */
  unit_threads(8, fill);
  alarm(0);
  dup2(keep, STDOUT_FILENO);
  close(keep);
  close(in);
  got[n > 0 ? n : 0] = 0;
  CHECK(!strncmp(got, "[ps5-theme] 20", 14) && strstr(got, " INFO  first\n"));
  CHECK_INT(lines_in(LOG_FILE) + lines_in(LOG_DIR "/log.1.txt") + lines_in(LOG_DIR "/log.2.txt"), 2001);
}

static void
full_connection(void) { int s[2]; CHECK(!socketpair(AF_UNIX, SOCK_STREAM, 0, s)); nobody_reads(s[0], s[1]); }

static void
full_pipe(void) { int s[2]; CHECK(!pipe(s)); nobody_reads(s[0], s[1]); }

/* The starter gone: its connection refuses every line. */
static void
closed_connection(void) {
  int s[2], keep = dup(STDOUT_FILENO);
  unit_run("rm -rf " LOG_DIR);
  CHECK(!socketpair(AF_UNIX, SOCK_STREAM, 0, s));
  close(s[0]);
  fflush(stdout);
  dup2(s[1], STDOUT_FILENO);
  close(s[1]);
  log_init();
  log_msg("one"); log_err("two");
  dup2(keep, STDOUT_FILENO);
  close(keep);
  CHECK_INT(lines_in(LOG_FILE), 2);
}

int main(void) { RUN(one_line_each); RUN(turned_over_by_threads); RUN(full_connection); RUN(full_pipe); RUN(closed_connection); RUN(no_folder); return unit_done(); }
