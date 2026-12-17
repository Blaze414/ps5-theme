/* Updating in place: one running copy at a time, handing over to a newer one.

   etaHEN starts plugins at boot. After rest mode its Toolbox is often gone,
   so a plugin file copied in then would wait for the next restart. Instead
   the running copy looks for a newer copy of itself: a .plugin file (version
   in etaHEN's header) or a plain .elf (version in the marker every build
   carries), in etaHEN's plugin folders or in UPDATE_DIR, which works without
   etaHEN. It starts the newer one through the ELF loader on port 9021 (the
   standard PS5 payload loader, which etaHEN also runs). The new copy finds
   the old one holding the instance lock, asks it to step aside over the
   local web API, and carries on with the overlays that are already in place.

   Only one copy may run: the lock is an flock() on a file in BASE_DIR, held
   for the life of the process and released by the kernel when it ends. */

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "update.h"
#include "config.h"
#include "fsguard.h"
#include "log.h"
#include "platform.h"
#include "prefs.h"
#include "running.h"


#define ELF_LOADER_PORT  9021
#define PLUGIN_MAX_BYTES (32u << 20)
#define HEADER_BYTES     29          /* "etaHEN_PLUGIN\0" + 9-char title + "\0" + "x.xx\0" */
#define RETRY_SECONDS    600         /* before starting the same file again */
#define QUIET_SECONDS    10          /* unwritten this long: a copy that has finished coming in */
#define PLDMGR_PAYLOADS  "/data/pldmgr/payloads"   /* PS5 Payload Manager's payloads */

static atomic_int handoff, handoff_pid;

/* In every build, so a plain .elf of the plugin shows which version it is. */
#define MARKER "PS5THEME-VERSION:"
__attribute__((used)) static const char version_marker[] = MARKER PLUGIN_VERSION ":" TITLE_ID;


/* "1.23" -> 123; -1 if it isn't a version. */
int
version_value(const char *v) {
  int major = 0, minor = 0, n = 0;
  if(sscanf(v, "%d.%2d%n", &major, &minor, &n) != 2 || n != 4 || major < 0 || major > 9) return -1;
  return major * 100 + minor;
}


int
my_version(void) {
#ifdef TEST_HOOKS
  const char *o = getenv("PS5THEME_TEST_VERSION");
  if(o) return version_value(o);
#endif
  return version_value(PLUGIN_VERSION);
}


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


/* The version in a ps5-theme plugin file's header, or -1. */
static int
plugin_file_version(const char *path, off_t *size) {
  unsigned char h[HEADER_BYTES + 4];
  struct stat st;
  int fd = open(path, O_RDONLY);
  if(fd < 0) return -1;
  int ok = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size > HEADER_BYTES + 64 &&
           (uint64_t)st.st_size <= PLUGIN_MAX_BYTES && read(fd, h, sizeof(h)) == (ssize_t)sizeof(h);
  close(fd);
  if(!ok || memcmp(h, "etaHEN_PLUGIN", 14) || memcmp(h + 14, TITLE_ID, 10) || h[28] ||
     memcmp(h + HEADER_BYTES, "\x7f" "ELF", 4)) {
    return -1;
  }
  *size = st.st_size;
  return version_value((const char *)h + 24);
}


/* `needle` in `hay` (the console's C library has no memmem). */
static const uint8_t *
find_bytes(const uint8_t *hay, size_t n, const char *needle, size_t m) {
  for(size_t i = 0; m && i + m <= n; i++) {
    const uint8_t *p = memchr(hay + i, (unsigned char)needle[0], n - m + 1 - i);
    if(!p) return NULL;
    if(!memcmp(p, needle, m)) return p;
    i = (size_t)(p - hay);
  }
  return NULL;
}


/* The version in `marker` of a program in memory (an ELF), or -1. */
static int
marked_version(const uint8_t *buf, size_t n, const char *marker) {
  int version = -1;
  size_t mlen = strlen(marker);
  if(n <= 64 || memcmp(buf, "\x7f" "ELF", 4)) return -1;
  /* The prefix also appears on its own (it is what this code searches
     for): only "<prefix>x.xx:<title ID>" counts. */
  size_t from = 0;
  while(version < 0 && from < n) {
    const uint8_t *m = find_bytes(buf + from, n - from, marker, mlen);
    if(!m) break;
    size_t at = (size_t)(m - buf) + mlen;
    from = at;
    if(at + 5 + sizeof(TITLE_ID) <= n && buf[at + 4] == ':' && !memcmp(buf + at + 5, TITLE_ID, sizeof(TITLE_ID))) {
      char v[5];
      memcpy(v, buf + at, 4);
      v[4] = 0;
      version = version_value(v);
    }
  }
  return version;
}

/* The version in the marker of a ps5-theme program in memory (an ELF), or -1. */
static int
marker_version(const uint8_t *buf, size_t n) {
  return marked_version(buf, n, MARKER);
}


/* The version in a plain .elf of ps5-theme (its marker), or -1. Files are
   remembered by size and time, so each is read once, but not one changed in
   the last few seconds: a copy still coming in (some tools make the file its
   full size first and fill it in afterwards, all within the same second)
   would be remembered as no ps5-theme at all, and never started (1.72). */
#define FRESH_SECONDS 5
static int
elf_file_version(const char *path, const struct stat *st) {
  static struct { char path[PATH_MAX]; off_t size; time_t mtime; int version; } seen[64];
  static size_t next;
  for(size_t i = 0; i < sizeof(seen) / sizeof(*seen); i++) {
    if(!strcmp(seen[i].path, path) && seen[i].size == st->st_size && seen[i].mtime == st->st_mtime) {
      return seen[i].version;
    }
  }
  int version = -1;
  uint8_t *buf = NULL;
  int fd = -1;
  if(S_ISREG(st->st_mode) && st->st_size > 64 && (uint64_t)st->st_size <= PLUGIN_MAX_BYTES &&
     (buf = malloc(st->st_size)) && (fd = open(path, O_RDONLY)) >= 0 && read(fd, buf, st->st_size) == st->st_size) {
    version = marker_version(buf, (size_t)st->st_size);
  }
  if(fd >= 0) close(fd);
  free(buf);
  time_t now = time(NULL);
  if(st->st_mtime > now - FRESH_SECONDS) return version;   /* (or dated ahead of the clock) */
  snprintf(seen[next].path, PATH_MAX, "%s", path);
  seen[next].size = st->st_size;
  seen[next].mtime = st->st_mtime;
  seen[next].version = version;
  next = (next + 1) % (sizeof(seen) / sizeof(*seen));
  return version;
}


/* Whether a program in memory is a whole ELF: its section table, which comes last in the file, there and naming
   .text. A copy still being filled in (zeros where its end will be) isn't. */
static int
elf_whole(const uint8_t *b, size_t n) {
  if(n < 64 || memcmp(b, "\x7f" "ELF", 4) || b[4] != 2 || b[5] != 1) return 0;
  uint64_t shoff;
  uint16_t shentsize, shnum, shstrndx;
  memcpy(&shoff, b + 0x28, 8);
  memcpy(&shentsize, b + 0x3a, 2);
  memcpy(&shnum, b + 0x3c, 2);
  memcpy(&shstrndx, b + 0x3e, 2);
  if(shentsize < 64 || !shnum || shstrndx >= shnum || shoff > n || (uint64_t)shnum * shentsize > n - shoff) return 0;
  uint64_t off, size;
  memcpy(&off, b + shoff + (uint64_t)shstrndx * shentsize + 0x18, 8);
  memcpy(&size, b + shoff + (uint64_t)shstrndx * shentsize + 0x20, 8);
  if(!size || off > n || size > n - off) return 0;
  return find_bytes(b + off, (size_t)size, ".text", 6) != NULL;   /* (with its terminating zero) */
}


int
update_elf_version(const uint8_t *buf, size_t n) {
  return elf_whole(buf, n) ? marker_version(buf, n) : -1;
}


/* Hand a program (the file from `offset` on: after a .plugin header, or a
   whole .elf) to the ELF loader, which starts it as a new process, once it
   is checked to be the whole of ps5-theme `version`: never a half-copied
   file. */
static int
start_elf(const char *path, off_t offset, off_t size, int version) {
  struct sockaddr_in addr = { .sin_family = AF_INET, .sin_port = htons(ELF_LOADER_PORT) };
  struct timeval tv = { .tv_sec = 10 };
  uint8_t *buf = malloc(size);
  int ret = -1;

  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  int in = open(path, O_RDONLY);
  if(!buf || in < 0 || read(in, buf, size) != size) {
    log_err("update: could not read %s", path);
    goto done;
  }
  if(marker_version(buf + offset, (size_t)(size - offset)) != version || !elf_whole(buf + offset, (size_t)(size - offset))) {
    log_err("update: %s isn't a whole copy of ps5-theme %d.%02d (still being copied?); not started", path, version / 100, version % 100);
    ret = -2;
    goto done;
  }
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if(fd < 0) goto done;
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  plat_socket_nosigpipe(fd);
  if(connect(fd, (struct sockaddr *)&addr, sizeof(addr))) {
    log_err("update: the ELF loader (port %d) is not answering: %s", ELF_LOADER_PORT, strerror(errno));
    close(fd);
    goto done;
  }
  const uint8_t *p = buf + offset;
  size_t left = size - offset;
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
  ret = left ? -1 : 0;
  if(ret) log_err("update: sending %s to the ELF loader failed", path);

done:
  if(in >= 0) close(in);
  free(buf);
  return ret;
}


/* PS5 Payload Manager keeps each payload in a folder of its own: under payloads/ in older versions, and
   under payloads/local/ (installed from a USB drive or the console) and payloads/repo/ (downloaded) in
   newer ones, so two levels deep. Folders that are links are not followed. */
static void
each_pm_folder(void (*fn)(const char *dir, void *ctx), void *ctx) {
  fn(PLDMGR_PAYLOADS, ctx);
  DIR *top = opendir(PLDMGR_PAYLOADS);
  if(!top) return;
  struct dirent *e;
  while((e = readdir(top))) {
    char sub[PATH_MAX];
    if(e->d_name[0] == '.' || snprintf(sub, sizeof(sub), "%s/%s", PLDMGR_PAYLOADS, e->d_name) >= (int)sizeof(sub) ||
       !fs_is_dir(sub)) continue;
    fn(sub, ctx);
    DIR *mid = opendir(sub);
    if(!mid) continue;
    struct dirent *f;
    while((f = readdir(mid))) {
      char deep[PATH_MAX];
      if(f->d_name[0] == '.' || snprintf(deep, sizeof(deep), "%s/%s", sub, f->d_name) >= (int)sizeof(deep) ||
         !fs_is_dir(deep)) continue;
      fn(deep, ctx);
    }
    closedir(mid);
  }
  closedir(top);
}


/* The newest copy of ps5-theme found so far. */
typedef struct candidate {
  char path[PATH_MAX];
  int version;
  off_t size, offset;
  time_t mtime;
} candidate_t;


static void
consider_dir(const char *dirpath, candidate_t *best) {
  DIR *dir = opendir(dirpath);
  if(!dir) return;
  struct dirent *e;
  while((e = readdir(dir))) {
    size_t len = strlen(e->d_name);
    char path[PATH_MAX];
    struct stat st;
    off_t size = 0, offset = 0;
    int plugin = len > 7 && !strcmp(e->d_name + len - 7, ".plugin");
    int elf = len > 4 && !strcmp(e->d_name + len - 4, ".elf");
    if(!plugin && !elf) continue;
    if(snprintf(path, sizeof(path), "%s/%s", dirpath, e->d_name) >= (int)sizeof(path) || lstat(path, &st)) continue;
    int v;
    if(plugin) {
      v = plugin_file_version(path, &size);
      offset = HEADER_BYTES;
    } else {
      v = elf_file_version(path, &st);
      size = st.st_size;
    }
    if(v > best->version) {
      best->version = v;
      best->size = size;
      best->offset = offset;
      best->mtime = st.st_mtime;
      snprintf(best->path, sizeof(best->path), "%s", path);
    }
  }
  closedir(dir);
}


/* ---- the installed copies ----
   A copy of ps5-theme brings the installed copies up to its version once
   each time it starts (at boot, or after taking over in an update): the ones
   in etaHEN's plugin folders and PS5 Payload Manager's payload folders, which
   the console starts it from. Otherwise a restart would start the older copy
   again, and with the update folder emptied nothing would bring this one
   back. Only once per start, so a copy put back on purpose afterwards (going
   back to an older version) is left alone. */

static const char *const installed_dirs[] = { "/data/etaHEN/plugins", "/data/etahen/plugins" };

typedef void (*build_fn)(const char *path, int version, int plugin, void *ctx);

/* Each ps5-theme build (.plugin or .elf) directly in `dirpath`. */
static void
each_build_in(const char *dirpath, build_fn fn, void *ctx) {
  DIR *dir = opendir(dirpath);
  if(!dir) return;
  struct dirent *e;
  while((e = readdir(dir))) {
    size_t len = strlen(e->d_name);
    char path[PATH_MAX];
    struct stat st;
    off_t size = 0;
    int plugin = len > 7 && !strcmp(e->d_name + len - 7, ".plugin");
    int elf = len > 4 && !strcmp(e->d_name + len - 4, ".elf");
    if((!plugin && !elf) || snprintf(path, sizeof(path), "%s/%s", dirpath, e->d_name) >= (int)sizeof(path) ||
       lstat(path, &st) || !S_ISREG(st.st_mode)) continue;
    int v = plugin ? plugin_file_version(path, &size) : elf_file_version(path, &st);
    if(v > 0) fn(path, v, plugin, ctx);
  }
  closedir(dir);
}


/* The installed copies: etaHEN's plugin folders, and Payload Manager's payload folders (see each_pm_folder). */
typedef struct { build_fn fn; void *ctx; } walk_t;

static void
builds_in_pm_dir(const char *dir, void *ctx) {
  walk_t *w = ctx;
  each_build_in(dir, w->fn, w->ctx);
}


static void
each_installed_build(build_fn fn, void *ctx) {
  for(size_t i = 0; i < sizeof(installed_dirs) / sizeof(*installed_dirs); i++) each_build_in(installed_dirs[i], fn, ctx);
  walk_t w = { fn, ctx };
  each_pm_folder(builds_in_pm_dir, &w);
}


#define MAX_INSTALLED 16
typedef struct { int mine, count, plugin[MAX_INSTALLED]; char path[MAX_INSTALLED][PATH_MAX]; } copies_t;

static void
note_older(const char *path, int version, int plugin, void *ctx) {
  copies_t *c = ctx;
  if(version < c->mine && c->count < MAX_INSTALLED) {
    snprintf(c->path[c->count], PATH_MAX, "%s", path);
    c->plugin[c->count++] = plugin;
  }
}


static void
note_same(const char *path, int version, int plugin, void *ctx) {
  copies_t *c = ctx;
  if(version == c->mine && !c->count) {
    snprintf(c->path[0], PATH_MAX, "%s", path);
    c->plugin[c->count++] = plugin;
  }
}


/* The program of a ps5-theme file from `skip` on (after a .plugin's header), only if its marker is this version. */
static uint8_t *
read_program(const char *path, off_t skip, size_t *len) {
  struct stat st;
  uint8_t *buf = NULL;
  int fd = open(path, O_RDONLY);
  int ok = fd >= 0 && !fstat(fd, &st) && st.st_size > skip + 64 && (uint64_t)st.st_size <= PLUGIN_MAX_BYTES &&
           (buf = malloc(st.st_size)) && read(fd, buf, st.st_size) == st.st_size &&
           marker_version(buf + skip, (size_t)(st.st_size - skip)) == my_version();
  if(fd >= 0) close(fd);
  if(!ok) { free(buf); return NULL; }
  memmove(buf, buf + skip, (size_t)(st.st_size - skip));
  *len = (size_t)(st.st_size - skip);
  return buf;
}


/* What a replacement must be before it is put in place: this version, header and program both. */
static int
plugin_copy_ok(const char *tmp) {
  off_t size;
  size_t len;
  uint8_t *prog = plugin_file_version(tmp, &size) == my_version() ? read_program(tmp, HEADER_BYTES, &len) : NULL;
  free(prog);
  return prog != NULL;
}


static int
elf_copy_ok(const char *tmp) {
  size_t len;
  uint8_t *prog = read_program(tmp, 0, &len);
  free(prog);
  return prog != NULL;
}


/* 1 when no installed copy is older than this one, after putting this version in place of any that is. */
static int
refresh_installed(void) {
  static copies_t older, same;
  int mine = my_version();
  older.mine = same.mine = mine;
  older.count = same.count = 0;
  each_installed_build(note_older, &older);
  if(!older.count) return 1;
  /* This version's program: from a copy of it here (the update folder first). */
  each_build_in(UPDATE_DIR, note_same, &same);
  if(!same.count) each_installed_build(note_same, &same);
  size_t len = 0;
  uint8_t *prog = same.count ? read_program(same.path[0], same.plugin[0] ? HEADER_BYTES : 0, &len) : NULL;
  if(!prog) {
    log_msg("update: %d installed cop(ies) older than %d.%02d, and no copy of %d.%02d here to put in their place",
            older.count, mine / 100, mine % 100, mine / 100, mine % 100);
    return 0;
  }
  uint8_t *plugin = malloc(HEADER_BYTES + len);
  if(plugin) {
    memset(plugin, 0, HEADER_BYTES);
    memcpy(plugin, "etaHEN_PLUGIN", 14);                       /* with its terminating zero, as etaHEN reads it */
    memcpy(plugin + 14, TITLE_ID, sizeof(TITLE_ID));
    snprintf((char *)plugin + 24, 5, "%d.%02d", mine / 100, mine % 100);
    memcpy(plugin + HEADER_BYTES, prog, len);
  }
  int all = 1;
  for(int i = 0; i < older.count; i++) {
    const char *path = older.path[i];
    int ok = older.plugin[i] ? plugin && !fs_replace_payload(path, plugin, HEADER_BYTES + len, plugin_copy_ok)
                             : !fs_replace_payload(path, prog, len, elf_copy_ok);
    if(ok) log_msg("update: %s is now %d.%02d, so the console starts this version from there too", path, mine / 100, mine % 100);
    else {
      log_err("update: could not put %d.%02d in place of %s; the update folder keeps its copy", mine / 100, mine % 100, path);
      all = 0;
    }
  }
  free(plugin);
  free(prog);
  return all;
}


/* ---- the stop tool ----
   Each build carries the ps5-theme-stop of its own version (tools/stop, built first), and puts it in place of an
   older one installed where the console starts payloads from, when it brings its own installed copies up to date:
   a stop tool made for an older plugin is never left beside a newer one (on 2026-11-06 PS5 Payload Manager still had
   one from 2026-10-29 next to 1.91). Only a file that is ps5-theme-stop is changed: by its marker, or, from before
   1.93 (none), its own log prefix and the plugin's lock file in one program that isn't the plugin. */
__asm__(
  ".section .rodata\n"
  ".balign 16\n"
  ".global stop_tool, stop_tool_end\n"
  "stop_tool:\n"
  ".incbin \"" STOP_EMBED "\"\n"
  "stop_tool_end:\n"
  ".previous\n"
);
extern const uint8_t stop_tool[], stop_tool_end[];

#define STOP_MAX_BYTES (8u << 20)

/* The version of ps5-theme-stop in memory: its marker; 0 for one from before 1.93; -1 if it isn't the stop tool
   (the plugin carries one inside it, so a program with the plugin's own marker never is). */
static int
stop_version(const uint8_t *buf, size_t n) {
  if(n <= 64 || memcmp(buf, "\x7f" "ELF", 4) || marker_version(buf, n) >= 0) return -1;
  int v = marked_version(buf, n, STOP_MARKER);
  if(v >= 0) return v;
  static const char prefix[] = "[ps5-theme-stop] ";
  return find_bytes(buf, n, prefix, sizeof(prefix) - 1) && find_bytes(buf, n, INSTANCE_LOCK, sizeof(INSTANCE_LOCK)) ? 0 : -1;
}

typedef struct { int carried, count; char path[MAX_INSTALLED][PATH_MAX]; } stops_t;

/* Each copy of ps5-theme-stop older than the one carried, directly in `dirpath`. */
static void
note_old_stops(const char *dirpath, void *ctx) {
  stops_t *s = ctx;
  DIR *dir = opendir(dirpath);
  if(!dir) return;
  struct dirent *e;
  while((e = readdir(dir)) && s->count < MAX_INSTALLED) {
    size_t len = strlen(e->d_name);
    char path[PATH_MAX];
    struct stat st;
    if(len <= 4 || strcmp(e->d_name + len - 4, ".elf") || snprintf(path, sizeof(path), "%s/%s", dirpath, e->d_name) >= (int)sizeof(path) ||
       lstat(path, &st) || !S_ISREG(st.st_mode) || st.st_size <= 64 || (uint64_t)st.st_size > STOP_MAX_BYTES) continue;
    uint8_t *buf = malloc(st.st_size);
    int fd = buf ? open(path, O_RDONLY) : -1;
    int v = fd >= 0 && read(fd, buf, st.st_size) == st.st_size ? stop_version(buf, (size_t)st.st_size) : -1;
    if(fd >= 0) close(fd);
    free(buf);
    if(v >= 0 && v < s->carried) snprintf(s->path[s->count++], PATH_MAX, "%s", path);
  }
  closedir(dir);
}

/* What a replacement must be before it is put in place: the stop tool carried, byte for byte. */
static int
stop_copy_ok(const char *tmp) {
  size_t len = (size_t)(stop_tool_end - stop_tool);
  struct stat st;
  uint8_t *buf = NULL;
  int fd = open(tmp, O_RDONLY);
  int ok = fd >= 0 && !fstat(fd, &st) && (size_t)st.st_size == len && (buf = malloc(len)) &&
           read(fd, buf, len) == (ssize_t)len && !memcmp(buf, stop_tool, len);
  if(fd >= 0) close(fd);
  free(buf);
  return ok;
}

/* The installed copies of ps5-theme-stop older than the one carried: it goes in their place. */
static void
refresh_stop_tools(void) {
  static stops_t old;
  size_t len = (size_t)(stop_tool_end - stop_tool);
  old.carried = stop_version(stop_tool, len);
  old.count = 0;
  if(old.carried <= 0) {
    log_err("update: the stop tool this copy carries has no version; installed ones are left as they are");
    return;
  }
  for(size_t i = 0; i < sizeof(installed_dirs) / sizeof(*installed_dirs); i++) note_old_stops(installed_dirs[i], &old);
  each_pm_folder(note_old_stops, &old);
  for(int i = 0; i < old.count; i++) {
    if(!fs_replace_payload(old.path[i], stop_tool, len, stop_copy_ok)) {
      log_msg("update: %s is now ps5-theme-stop %d.%02d, to match the plugin", old.path[i], old.carried / 100, old.carried % 100);
    } else {
      log_err("update: could not put ps5-theme-stop %d.%02d in place of %s", old.carried / 100, old.carried % 100, old.path[i]);
    }
  }
}


/* UPDATE_DIR is only a drop box: a copy of ps5-theme there that isn't newer
   than this one has done its job (this copy came from it, or it is older), so
   it goes, once nothing has written to it for TIDY_SECONDS (not one still
   being copied in). Anything that isn't a ps5-theme build stays, and so do
   the copies in etaHEN's and PS5 Payload Manager's folders: those are the
   installed ones. */
#define TIDY_SECONDS 60

static void
tidy_update_dir(void) {
  DIR *dir = opendir(UPDATE_DIR);
  if(!dir) return;
  int mine = my_version();
  time_t now = time(NULL);
  struct dirent *e;
  while((e = readdir(dir))) {
    size_t len = strlen(e->d_name);
    char path[PATH_MAX];
    struct stat st;
    off_t size = 0;
    int plugin = len > 7 && !strcmp(e->d_name + len - 7, ".plugin");
    int elf = len > 4 && !strcmp(e->d_name + len - 4, ".elf");
    if(!plugin && !elf) continue;
    if(snprintf(path, sizeof(path), "%s/%s", UPDATE_DIR, e->d_name) >= (int)sizeof(path) || lstat(path, &st) ||
       !S_ISREG(st.st_mode) || now - st.st_mtime < TIDY_SECONDS) continue;
    int v = plugin ? plugin_file_version(path, &size) : elf_file_version(path, &st);
    if(v <= 0 || v > mine) continue;
    if(!fs_unlink(path)) log_msg("update: removed %s from the update folder (%d.%02d, not newer than this copy)", e->d_name, v / 100, v % 100);
  }
  closedir(dir);
}


static void
consider_pm_dir(const char *dir, void *ctx) { consider_dir(dir, ctx); }


/* A newer copy of ps5-theme where people keep payloads: etaHEN's plugin
   folders, UPDATE_DIR, and PS5 Payload Manager's payload folders (two levels,
   see each_pm_folder). Start the newest; 1 if it was started. */
int
update_check(void) {
  static const char *const dirs[] = { "/data/etaHEN/plugins", "/data/etahen/plugins", UPDATE_DIR };
  static int tries = 5, installed_current;
  if(tries > 0) {
    installed_current = refresh_installed();
    refresh_stop_tools();   /* (what it couldn't replace, it tries again with these) */
    tries = installed_current ? 0 : tries - 1;
  }
  if(installed_current) tidy_update_dir();     /* its copy may still be what brings this version back after a restart */
  static char tried[PATH_MAX];
  static time_t tried_mtime;
  static long long tried_at;   /* (forward-only clock) */
  candidate_t best = { .version = my_version() };

  for(size_t d = 0; d < sizeof(dirs) / sizeof(*dirs); d++) consider_dir(dirs[d], &best);
  each_pm_folder(consider_pm_dir, &best);
  char *best_path = best.path;
  int best_version = best.version;
  off_t best_size = best.size, best_offset = best.offset;
  time_t best_mtime = best.mtime;
  if(!best_path[0]) return 0;

  /* Started at once if nothing has written to it for a while (at boot, before the theme is put back); one written
     lately only once it has looked the same at two checks in a row: never a file still being copied in. */
  time_t now = time(NULL);
  static char looked[PATH_MAX];
  static off_t looked_size = -1;
  static time_t looked_mtime;
  int quiet = now - best_mtime >= QUIET_SECONDS;   /* (a file dated ahead of the clock isn't) */
  if(!quiet && (strcmp(best_path, looked) || best_size != looked_size || best_mtime != looked_mtime)) {
    snprintf(looked, sizeof(looked), "%s", best_path);
    looked_size = best_size;
    looked_mtime = best_mtime;
    return 0;
  }
  if(!strcmp(best_path, tried) && best_mtime == tried_mtime && mono_seconds() - tried_at < RETRY_SECONDS) return 0;
  snprintf(tried, sizeof(tried), "%s", best_path);
  tried_mtime = best_mtime;
  tried_at = mono_seconds();

  log_msg("update: found ps5-theme %d.%02d in %s, starting it", best_version / 100, best_version % 100, best_path);
  log_sync();
  int started = start_elf(best_path, best_offset, best_size, best_version);
  if(started == -2) return 0;   /* (said in the log; tried again once the file changes) */
  if(started) {
    notify("ps5-theme: found version %d.%02d but could not start it. Restart the console to update.",
           best_version / 100, best_version % 100);
    return 0;
  }
  if(pref_on("starts")) toast("Updating PS5 Themes", "To %d.%02d. Your theme stays on.", best_version / 100, best_version % 100);
  else log_msg("updating to %d.%02d (its notification is turned off in Settings)", best_version / 100, best_version % 100);
  return 1;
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
