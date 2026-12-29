#include "../../src/update.c"

#include "unit.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>

static const char A[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", B[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
static uint8_t *own;
static size_t own_len;

/* This program with another version in it, and a seal of its own. */
static const char *
make(const char *path, const char *version) {
  static char digest[65];
  static uint8_t *b;
  if(!own) {
    FILE *f = fopen("/proc/self/exe", "r");
    fseek(f, 0, SEEK_END); own_len = (size_t)ftell(f); rewind(f);
    own = malloc(own_len); b = malloc(own_len);
    if(fread(own, 1, own_len, f) != own_len) unit_failed++;
    fclose(f);
  }
  memcpy(b, own, own_len);
  for(size_t at = 0; at < own_len;) { const uint8_t *m = build_find(b + at, own_len - at, "PS5THEME-VERSION:", 17); if(!m) break; at = (size_t)(m - b) + 17; if(b[at + 4] == ':') memcpy(b + at, version, 4); }
  uint8_t *seal = NULL, sum[32];
  for(size_t at = 0; at < own_len;) { const uint8_t *m = build_find(b + at, own_len - at, "PS5THEME-SHA256:", 16); if(!m) break; at = (size_t)(m - b) + 16; if(!memcmp(b + at, "0000000000000000", 16)) seal = b + at; }
  extern void sha256(const void *, size_t, uint8_t[32]);
  sha256(b, own_len, sum);
  for(int i = 0; i < 32; i++) snprintf(digest + 2 * i, 3, "%02x", sum[i]);
  if(seal) memcpy(seal, digest, 64); else unit_failed++;
  FILE *f = fopen(path, "w");
  fwrite(b, 1, own_len, f); fclose(f);
  return digest;
}

static void
notes(void) {
  trial_t t;
  unit_fresh(); unit_run("mkdir -p " UPDATE_DIR);
  CHECK_INT(trial_read(&t), 0);
  static const char *const steps[] = { "sent", "started", "proved" };
  for(int i = 0; i < 3; i++) { CHECK_INT(trial_write(A, steps[i]), 0); CHECK_INT(trial_read(&t), 1); CHECK_STR(t.digest, A); CHECK_STR(t.step, steps[i]); }
  CHECK(has_proved(&t, A) && !has_proved(&t, B));
  static const char *const cut[] = { "", "aaaa", " ", "\n" };
  for(int i = 0; i < 4; i++) { unit_put(UPDATE_TRIAL, cut[i]); CHECK_INT(trial_read(&t), 0); CHECK(!has_proved(&t, A)); }
  unit_run("head -c 5000 /dev/urandom | tr -d '\\0' > " UPDATE_TRIAL); trial_read(&t);
  CHECK(strlen(t.digest) < 65 && strlen(t.step) < 16);
  found_t f = { .placed = 100 };
  snprintf(f.build.digest, 65, "%s", A);
  trial_t on = { .since = 100 };
  snprintf(on.digest, 65, "%s", A); snprintf(on.step, 16, "started");
  CHECK(on_trial(&f, &on)); f.placed = 101; CHECK(!on_trial(&f, &on));   /* put there anew: another try */
  f.placed = 100; snprintf(on.step, 16, "proved"); CHECK(!on_trial(&f, &on));
}

static void
kept_ones(void) {
  size_t n;
  char p[PATH_MAX], tiny[10];
  CHECK_INT(kept_path(A, p, sizeof(p)), 0); CHECK_STR(p, VERSIONS_DIR "/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.elf");
  CHECK_INT(kept_path(A, tiny, sizeof(tiny)), -1);
  CHECK(!kept_load("", &n) && !kept_load(A, &n));
  found_t f = {0};
  char d[65];
  snprintf(d, sizeof(d), "%s", make(UPDATE_DIR "/n.elf", "9.50"));
  snprintf(f.path, sizeof(f.path), UPDATE_DIR "/n.elf"); snprintf(f.build.digest, 65, "%s", d);
  uint8_t *b = keep(&f, &n);
  CHECK(b && n == own_len); free(b);
  b = kept_load(d, &n); CHECK(b != NULL); free(b);
  make(UPDATE_DIR "/n.elf", "9.51");            /* another file by then */
  CHECK(!keep(&f, &n));
  snprintf(p, sizeof(p), "printf x | dd of=%s/%s.elf bs=1 seek=5000 conv=notrunc 2>/dev/null", VERSIONS_DIR, d);
  unit_run(p);
  CHECK(!kept_load(d, &n));                     /* a changed byte in the kept one */
  drop_other_kept();
  unit_run("[ -z \"$(ls " VERSIONS_DIR ")\" ]");
}

/* What an update folder with several copies in it comes to. */
static void
the_newest_good_one(void) {
  static look_t l;
  unit_run("rm -rf " UPDATE_DIR "/*");
  make(UPDATE_DIR "/old.elf", "1.00"); make(UPDATE_DIR "/a.elf", "9.10");
  char d[65];
  snprintf(d, sizeof(d), "%s", make(UPDATE_DIR "/b.elf", "9.30"));
  make(UPDATE_DIR "/bad.elf", "9.90"); unit_run("truncate -s -100 " UPDATE_DIR "/bad.elf");
  unit_run("echo hello > " UPDATE_DIR "/x.elf; ln -s a.elf " UPDATE_DIR "/link.elf; mkdir " UPDATE_DIR "/dir.elf; make 2>/dev/null; true");
  memset(&l, 0, sizeof(l));
  each_build_in(UPDATE_DIR, note_newer, &l);
  CHECK_INT(l.best.build.version, 930); CHECK_INT(l.failed, 0);
  snprintf(l.trial.digest, 65, "%s", d); snprintf(l.trial.step, 16, "started"); l.trial.since = time(NULL) + 5;
  l.best.path[0] = 0; l.best.build.version = 0;
  each_build_in(UPDATE_DIR, note_newer, &l);
  CHECK_INT(l.best.build.version, 910); CHECK_INT(l.failed, 930);   /* tried before: the next one down */
}

/* Only told about while the console is in use; a file still being written isn't even that. */
static void
told_not_started(void) {
  unit_run("rm -rf " UPDATE_DIR "/* /tmp/notifications.txt");
  make(UPDATE_DIR "/n.elf", "9.40");
  CHECK_INT(update_check(0), 0);
  CHECK(!unit_there("/tmp/notifications.txt"));
  unit_run("touch -d '1 minute ago' " UPDATE_DIR "/n.elf");
  CHECK_INT(update_check(0), 0); CHECK_INT(update_check(0), 0);
  const char *said = strstr(unit_get("/tmp/notifications.txt"), "9.40");
  CHECK(said && !strstr(said + 1, "9.40"));   /* once */
  CHECK_INT(update_check(1), 0);              /* no loader answers: this copy goes on, and the file isn't on trial */
  CHECK(strstr(unit_get("/tmp/notifications.txt"), "could not start it") && !unit_there(UPDATE_TRIAL));
  CHECK_INT(update_check(1), 0);
  unit_run("[ $(grep -c 'could not start it' /tmp/notifications.txt) = 1 ]");   /* not again at once */
  CHECK(unit_there(UPDATE_DIR "/n.elf"));
}

/* A loader that takes everything sent to it, and never starts it. */
static pid_t
loader(void) {
  struct sockaddr_in on = { .sin_family = AF_INET, .sin_port = htons(9021), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
  int s = socket(AF_INET, SOCK_STREAM, 0), yes = 1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
  CHECK(!bind(s, (struct sockaddr *)&on, sizeof(on)) && !listen(s, 4));
  pid_t pid = fork();
  if(!pid) {
    static char b[1 << 16];
    for(int c; (c = accept(s, NULL, NULL)) >= 0; close(c)) while(read(c, b, sizeof(b)) > 0) { }
    _exit(0);
  }
  close(s);
  return pid;
}

/* One this copy has just started isn't said to have failed until it has had its time; one from an earlier run is, at once. */
static void
coming_up(void) {
  unit_run("rm -rf " UPDATE_DIR "/* " UPDATE_TRIAL " /tmp/notifications.txt; touch /tmp/notifications.txt");
  make(UPDATE_DIR "/coming-low.elf", "9.55"); make(UPDATE_DIR "/coming.elf", "9.60");
  unit_run("touch -d '1 minute ago' " UPDATE_DIR "/*.elf");
  pid_t pid = loader();
  CHECK_INT(update_check(1), 1);
  CHECK_INT(update_check(1), 0); CHECK_INT(update_check(0), 0);   /* neither sent again nor a lower one instead */
  CHECK(!strstr(unit_get("/tmp/notifications.txt"), "didn't finish") && !strstr(unit_get("/tmp/notifications.txt"), "9.55"));
  tried_at -= RETRY_SECONDS;
  update_check(0); update_check(0);
  unit_run("[ $(grep -c \"9.60 didn't finish\" /tmp/notifications.txt) = 1 ]");
  kill(pid, SIGKILL); waitpid(pid, NULL, 0);
  trial_write(make(UPDATE_DIR "/coming-later.elf", "9.70"), "sent");
  update_check(0);
  CHECK(strstr(unit_get("/tmp/notifications.txt"), "9.70 didn't finish") != NULL);
  unit_run("rm " UPDATE_TRIAL);
}

static void
no_seal_of_its_own(void) {   /* (this program has none: it is never on trial) */
  CHECK_INT(update_trial_begins(100), 0); CHECK(!unit_there(UPDATE_TRIAL));
  trial_write(A, "started"); update_trial_ends(); CHECK(unit_there(UPDATE_TRIAL));
  size_t n; CHECK(!own_program(&n));
}

int main(void) { RUN(notes); RUN(kept_ones); RUN(the_newest_good_one); RUN(told_not_started); RUN(coming_up); RUN(no_seal_of_its_own); return unit_done(); }
