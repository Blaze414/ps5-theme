#include "../../src/crash.c"

#include <sys/wait.h>

#include "unit.h"

static int times;

static void slow_clean_up(void) { times++; usleep(700 * 1000); int fd = open("/tmp/unit-cleaned", O_WRONLY | O_CREAT | O_APPEND, 0644); if(write(fd, "x", 1) < 0) { } close(fd); }

/* `fn` in a program of its own; how it ended (its exit code, or 1000 + the signal), and the report it left. */
static char report[65536];
static int
ends(void (*fn)(void)) {
  unit_run("rm -f /tmp/unit-cleaned " LOG_DIR "/*");
  fflush(NULL);
  pid_t pid = fork();
  if(!pid) {
    crash_install(); crash_ready(); crash_on_fatal(slow_clean_up);
    crumb(CRUMB_MAIN, "doing %s", "this");
    fn();
    _exit(99);
  }
  int st;
  waitpid(pid, &st, 0);
  report[0] = 0;
  const char *path = unit_get(LAST_CRASH);
  if(strcmp(path, "(none)")) snprintf(report, sizeof(report), "%s", unit_get(path));
  return WIFEXITED(st) ? WEXITSTATUS(st) : 1000 + WTERMSIG(st);
}

static void by_abort(void) { raise(SIGABRT); }
static void by_bus(void) { raise(SIGBUS); }
static void by_fpe(void) { raise(SIGFPE); }
static void by_ill(void) { raise(SIGILL); }
static void by_sys(void) { raise(SIGSYS); }
static void by_segv(void) { raise(SIGSEGV); }

static void
each_signal(void) {
  static const struct { void (*fn)(void); const char *name; } all[] = { { by_segv, "SIGSEGV" }, { by_abort, "SIGABRT" }, { by_bus, "SIGBUS" }, { by_fpe, "SIGFPE" }, { by_ill, "SIGILL" }, { by_sys, "SIGSYS" } };
  for(size_t i = 0; i < sizeof(all) / sizeof(*all); i++) {
    CHECK_INT(ends(all[i].fn), 70);
    CHECK_STR(unit_get("/tmp/unit-cleaned"), "x");
    CHECK(strstr(report, all[i].name) && strstr(report, "main (theme engine): doing this") && strstr(report, "version:   " PLUGIN_VERSION) &&
          strstr(report, "overlays in the home screen's sandbox were taken out") && strstr(report, "backtrace"));
  }
}

/* Two threads, or eight, at the same moment: one report, and the clean-up done once, to its end. */
static void *raises(void *a) { pthread_barrier_wait(a); raise(SIGSEGV); return NULL; }
static void
many(int n) {
  pthread_barrier_t b;
  pthread_t t;
  pthread_barrier_init(&b, NULL, (unsigned)n + 1);
  for(int i = 0; i < n; i++) pthread_create(&t, NULL, raises, &b);
  pthread_barrier_wait(&b);
  sleep(20);
}
static void by_two(void) { many(2); }
static void by_eight(void) { many(8); }
static void
at_once(void) {
  for(int i = 0; i < 4; i++) {
    CHECK_INT(ends(i % 2 ? by_eight : by_two), 70);
    CHECK_STR(unit_get("/tmp/unit-cleaned"), "x");
    CHECK(strstr(report, "backtrace") != NULL);
  }
}

static void crash_again(void) { raise(SIGSEGV); }
static void by_clean_up(void) { crash_on_fatal(crash_again); raise(SIGSEGV); }
static void by_clean_up_unmasked(void) {
  struct sigaction sa;
  sigaction(SIGSEGV, NULL, &sa);
  sa.sa_flags |= SA_NODEFER;
  sigaction(SIGSEGV, &sa, NULL);
  by_clean_up();
}
static void by_term(void) { raise(SIGTERM); }
static void by_int(void) { raise(SIGINT); }
static void by_pipe(void) { raise(SIGPIPE); _exit(5); }
static void by_hand_over(void) { raise(SIGUSR1); _exit(handoff_requested() ? 6 : 7); }
static void by_stop(void) { raise(SIGUSR2); _exit(stop_requested() ? 6 : 7); }
static void
other_ends(void) {
#ifndef __SANITIZE_THREAD__   /* (which holds a signal back while its handler runs) */
  CHECK_INT(ends(by_clean_up_unmasked), 71);   /* the report itself crashed: ends at once */
#endif
  CHECK_INT(ends(by_term), 0);
  CHECK_INT(ends(by_int), 0);
  CHECK_INT(ends(by_pipe), 5);
  CHECK_INT(ends(by_hand_over), 6);
  CHECK_INT(ends(by_stop), 6);
}

static void
numbers(void) {
  int p[2];
  char b[200] = "";
  if(pipe(p)) return;
  out_t o = { p[1] };
  put_dec(&o, 0); put(&o, " "); put_dec(&o, UINT64_MAX); put(&o, " "); put_hex(&o, 0); put(&o, " "); put_hex(&o, UINT64_MAX); put(&o, "");
  ssize_t n = read(p[0], b, sizeof(b) - 1);
  b[n > 0 ? n : 0] = 0;
  CHECK_STR(b, "0 18446744073709551615 0x0000000000000000 0xffffffffffffffff");
  CHECK_STR(slot_name(-1), "other"); CHECK_STR(slot_name(CRUMB_COUNT), "other");
  for(int i = 0; i < CRUMB_COUNT; i++) CHECK(slot_name(i)[0]);
  CHECK_STR(signal_name(12345), "fatal signal");
}

static void
said_at_the_next_start(void) {
  unit_run("rm -f /tmp/notifications.txt");
  unit_put(LAST_CRASH, LOG_DIR "/crash-1.txt");
  crash_report_previous();
  CHECK(strstr(unit_get("/tmp/notifications.txt"), "crash-1.txt") != NULL);
  CHECK(!unit_there(LAST_CRASH));
  unit_run("rm -f /tmp/notifications.txt");
  crash_report_previous();
  unit_put(LAST_CRASH, "");
  crash_report_previous();
  CHECK(!unit_there("/tmp/notifications.txt"));
}

static void comes_and_goes(int t) { crash_thread_init(CRUMB_WEB + t); crumb(CRUMB_WEB + t, "x%d", t); crash_thread_exit(CRUMB_WEB + t); crash_thread_exit(CRUMB_WEB + t); }
static void threads_that_finish(void) { for(int i = 0; i < 20; i++) unit_threads(WEB_WORKERS, comes_and_goes); CHECK(!own_stack[CRUMB_WEB]); }

int
main(void) {
  unit_fresh();
  RUN(each_signal);
  RUN(at_once);
  RUN(other_ends);
  RUN(numbers);
  RUN(said_at_the_next_start);
  RUN(threads_that_finish);
  return unit_done();
}
