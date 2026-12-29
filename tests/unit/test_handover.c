#include "../../src/handover.c"

#include <sys/wait.h>

#include "unit.h"

static void
who_asks(void) {
  unit_fresh();
  CHECK_INT(handoff_due(), 0);
  request_handoff(getpid());
  CHECK(handoff_requested() && handoff_due());
  pid_t gone = fork();
  if(!gone) _exit(0);
  waitpid(gone, NULL, 0);
  request_handoff(gone);
  CHECK_INT(handoff_due(), 0);          /* it gave up waiting: this copy carries on */
  CHECK_INT(handoff_requested(), 0);
  request_handoff(-5); CHECK_INT(handoff_due(), 1);   /* it didn't say */
  request_handoff(0); CHECK_INT(handoff_due(), 1);
  CHECK_INT(stop_requested(), 0); request_stop(); CHECK_INT(stop_requested(), 1); stop_declined(); CHECK_INT(stop_requested(), 0);
}

/* Many copies started at once: one of them has the lock, and once it ends exactly one other. */
static void
one_at_a_time(void) {
  int p[2];
  unit_run("rm -f /tmp/unit-holders");
  if(pipe(p)) return;
  fflush(NULL);
  for(int i = 0; i < 8; i++) if(!fork()) {
    if(instance_lock(0)) _exit(1);
    int fd = open("/tmp/unit-holders", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if(write(fd, "x", 1) < 0) { }
    char c;
    close(p[1]);
    if(read(p[0], &c, 1) < 0) { }
    _exit(0);
  }
  int refused = 0, st;
  for(int i = 0; i < 7; i++) { wait(&st); refused += WEXITSTATUS(st) == 1; }
  CHECK_INT(refused, 7); CHECK_STR(unit_get("/tmp/unit-holders"), "x");
  CHECK_INT(instance_lock(0), -1);
  CHECK_INT(instance_lock(300), -1);
  close(p[1]);
  CHECK_INT(instance_lock(5000), 0);
  wait(&st);
  CHECK_INT(instance_lock(0), 0);       /* its own, again */
}

static void
noted(void) {
  int pid = 0, v = 0;
  unsigned long long at = 0;
  record_running();
  CHECK_INT(sscanf(unit_get(PID_FILE), "%d %llu %d", &pid, &at, &v), 3);
  CHECK(pid == getpid() && at == plat_process_start(pid) && v == my_version());
  unit_run("rm " PID_FILE " && mkdir -p " PID_FILE "/x");
  record_running();                     /* can't be written: said, nothing more */
  CHECK(strstr(unit_get(LOG_FILE), "could not write") != NULL);
}

/* A loader, or a web server, on `port` answering once: `how` 0 takes everything, 1 closes at once, 2 answers `reply`. */
static const char *reply;
static size_t took;
static atomic_int ready;
typedef struct { int port, how; } peer_t;
static void *
peer(void *a) {
  peer_t *p = a;
  int one = 1, s = socket(AF_INET, SOCK_STREAM, 0);
  struct sockaddr_in at = { .sin_family = AF_INET, .sin_port = htons((uint16_t)p->port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  if(bind(s, (struct sockaddr *)&at, sizeof(at)) || listen(s, 1)) perror("bind");
  atomic_store(&ready, 1);
  int c = accept(s, NULL, NULL);
  char b[65536];
  ssize_t n;
  took = 0;
  if(p->how == 1) { struct linger l = { 1, 0 }; setsockopt(c, SOL_SOCKET, SO_LINGER, &l, sizeof(l)); }
  else if(p->how == 2) { if(read(c, b, sizeof(b)) < 0 || write(c, reply, strlen(reply)) < 0) { } }
  else while((n = read(c, b, sizeof(b))) > 0) took += (size_t)n;
  close(c); close(s);
  return NULL;
}
static pthread_t serve(peer_t *p) { pthread_t t; atomic_store(&ready, 0); pthread_create(&t, NULL, peer, p); while(!atomic_load(&ready)) usleep(1000); return t; }

static void
the_loader(void) {
  size_t len = 3u << 20;
  uint8_t *prog = calloc(1, len);
  CHECK_INT(loader_start(prog, len), -1);              /* none there */
  peer_t all = { ELF_LOADER_PORT, 0 }, shut = { ELF_LOADER_PORT, 1 };
  pthread_t t = serve(&all);
  CHECK_INT(loader_start(prog, len), 0); pthread_join(t, NULL); CHECK_INT(took, len);
  t = serve(&shut);
  CHECK_INT(loader_start(prog, len), -1); pthread_join(t, NULL);   /* it stopped part way */
  free(prog);
}

static void
the_other_copy(void) {
  static const struct { const char *body; int v; } all[] = { { "{\"version\":\"2.10\",\"x\":1}", 210 }, { "{\"x\":1}", -1 }, { "{\"version\":\"\"}", -1 }, { "{\"version\":\"2", -1 }, { "", -1 } };
  CHECK_INT(running_version(), -1);                    /* nobody answers */
  CHECK(ask_handoff());
  for(size_t i = 0; i < sizeof(all) / sizeof(*all); i++) {
    char http[256];
    snprintf(http, sizeof(http), "HTTP/1.1 200 OK\r\nContent-Length: %zu\r\n\r\n%s", strlen(all[i].body), all[i].body);
    reply = http;
    peer_t p = { WEB_PORT, 2 };
    pthread_t t = serve(&p);
    CHECK_INT(running_version(), all[i].v);
    pthread_join(t, NULL);
  }
  reply = "HTTP/1.1 409 Conflict\r\nContent-Length: 0\r\n\r\n";
  peer_t p = { WEB_PORT, 2 };
  pthread_t t = serve(&p);
  CHECK(ask_handoff()); pthread_join(t, NULL);         /* refused */
}

int main(void) { signal(SIGPIPE, SIG_IGN); RUN(who_asks); RUN(one_at_a_time); RUN(noted); RUN(the_loader); RUN(the_other_copy); return unit_done(); }
