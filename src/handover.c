/* One running copy at a time, and one handing over to the next.

   Only one copy may run: the lock is an flock() on a file in BASE_DIR, held for the life of the process and released
   by the kernel when it ends. A newer copy is started through the ELF loader on port 9021 (the standard PS5 payload
   loader, which etaHEN also runs). It finds the old one holding the lock, asks it to step aside over the local web
   API, and carries on with the overlays that are already in place. */

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "handover.h"
#include "build.h"
#include "config.h"
#include "fsguard.h"
#include "log.h"
#include "platform.h"
#include "running.h"


#define ELF_LOADER_PORT  9021

static atomic_int handoff, handoff_pid;


int
instance_lock(int wait_ms) {
  static int fd = -1;
  if(fd < 0) fd = fs_open_write(INSTANCE_LOCK);
  if(fd < 0) return -1;
  for(int waited = 0;; waited += 200) {
    if(!flock(fd, LOCK_EX | LOCK_NB)) return 0;
    if(waited >= wait_ms) return -1;
    usleep(200 * 1000);
  }
}


int
running_version(void) {
  char reply[4096];
  if(local_request("GET", "/api/status", reply, sizeof(reply))) return -1;
  const char *v = strstr(reply, "\"version\":\"");
  return v ? version_value(v + 11) : -1;
}


/* The pid lets the running copy check that this one is still waiting when
   it gets round to stepping aside. */
int
ask_handoff(void) {
  char reply[1024], path[64];
  snprintf(path, sizeof(path), "/api/handoff?pid=%d", (int)getpid());
  return local_request("POST", path, reply, sizeof(reply));
}


void
request_handoff(int pid) {
  atomic_store(&handoff_pid, pid > 0 ? pid : 0);
  atomic_store(&handoff, 1);
}


int handoff_requested(void) { return atomic_load(&handoff); }


static atomic_int stop_flag;

void request_stop(void) { atomic_store(&stop_flag, 1); }

int stop_requested(void) { return atomic_load(&stop_flag); }

void stop_declined(void) { atomic_store(&stop_flag, 0); }


/* For another program to find this copy (running_copy): its pid, start
   time and version (since 2.03), written once it holds the lock. */
void
record_running(void) {
  char line[64];
  int n = snprintf(line, sizeof(line), "%d %llu %d\n", (int)getpid(), plat_process_start(getpid()), my_version());
  if(fs_write_file(PID_FILE, line, (size_t)n)) log_err("could not write %s", PID_FILE);
}


/* Step aside only for a newer copy that is still there: one that gave up
   waiting (this copy was busy applying for longer than it waits) has
   exited, and stepping aside then would leave nothing running. A request
   without a pid (from 1.23 to 1.28) is taken as it is. */
int
handoff_due(void) {
  if(!atomic_load(&handoff)) return 0;
  int pid = atomic_load(&handoff_pid);
  /* "No such process" counts only where this copy can see other processes
     at all (the first process, pid 1, always runs). */
  int visible = !kill(1, 0) || errno != ESRCH;
  if(pid > 0 && visible && kill(pid, 0) && errno == ESRCH) {
    atomic_store(&handoff, 0);
    log_msg("the newer copy that asked to take over (pid %d) is gone; this copy carries on", pid);
    return 0;
  }
  return 1;
}


int
loader_start(const uint8_t *prog, size_t len) {
  struct sockaddr_in addr = { .sin_family = AF_INET, .sin_port = htons(ELF_LOADER_PORT) };
  struct timeval tv = { .tv_sec = 10 };
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if(fd < 0) return -1;
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  plat_socket_nosigpipe(fd);
  if(connect(fd, (struct sockaddr *)&addr, sizeof(addr))) {
    log_err("update: the ELF loader (port %d) is not answering: %s", ELF_LOADER_PORT, strerror(errno));
    close(fd);
    return -1;
  }
  const uint8_t *p = prog;
  size_t left = len;
  while(left) {
    ssize_t n = send(fd, p, left, 0);
    if(n < 0 && errno == EINTR) continue;
    if(n <= 0) break;
    p += n;
    left -= n;
  }
  shutdown(fd, SHUT_WR);
  /* The loader may keep the connection as the new copy's output: don't wait
     on it, so a hand-over request is answered at once. */
  struct timeval brief = { .tv_sec = 1 };
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &brief, sizeof(brief));
  char sink[256];
  while(recv(fd, sink, sizeof(sink), 0) > 0) { /* what the loader says, briefly */ }
  close(fd);
  if(left) log_err("update: the ELF loader stopped taking the program part way");
  return left ? -1 : 0;
}


#define HANDOFF_WAIT_MS  180000    /* for an older copy to step aside (it may be applying) */

/* Ask the running copy to step aside: over the web API when it answers (`running`, its version, is then known), and
   otherwise by SIGUSR1 to its process, found by its main thread's name (rest mode can leave its web server down for
   a while). Copies before 1.50 end on that signal, which leaves their overlays in place, as stepping aside does.
   0 once this copy holds the lock. */
int
take_over(int running) {
  if(running >= 0) {
    log_msg("taking over from the running copy (%d.%02d)", running / 100, running % 100);
    if(!ask_handoff()) return instance_lock(HANDOFF_WAIT_MS);
  }
  int pid = running_copy(getpid());
  if(pid <= 0) {
    /* What this copy saw, to find out why. */
    int fd = !fs_mkdirs(DUMP_DIR) ? fs_open_write(DUMP_DIR "/takeover.txt") : -1;
    FILE *f = fd >= 0 ? fdopen(fd, "w") : NULL;
    if(f) {
      plat_dump_threads(f);
      fclose(f);
    } else if(fd >= 0) {
      close(fd);
    }
    log_err("the running copy doesn't answer on port %d and can't be found (threads listed in %s/takeover.txt)",
            WEB_PORT, DUMP_DIR);
    return -1;
  }
  if(kill(pid, SIGUSR1)) {
    log_err("could not signal the running copy (pid %d): %s", pid, strerror(errno));
    return -1;
  }
  log_msg("taking over from the running copy (pid %d), which doesn't answer on port %d: asked it by a signal", pid, WEB_PORT);
  return instance_lock(HANDOFF_WAIT_MS);
}
