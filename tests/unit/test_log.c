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

int main(void) { RUN(one_line_each); RUN(turned_over_by_threads); RUN(no_folder); return unit_done(); }
