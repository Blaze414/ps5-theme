/* The installed copies: the files the console starts ps5-theme from, in etaHEN's plugin folders, OnionHEN's payloads
   and PS5 Payload Manager's payload folders.

   A copy that has proved itself (update.c) brings them up to its version once each time it starts. Otherwise a restart
   would start the older copy again, and with the update folder emptied nothing would bring this one back. Until then
   they are left alone: they are what the console goes back to if the new version doesn't work. Only once per start, so
   a copy put back on purpose afterwards (going back to an older version) is left alone too. */

#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "installed.h"
#include "build.h"
#include "config.h"
#include "fsguard.h"
#include "log.h"
#include "running.h"


#define PLDMGR_PAYLOADS "/data/pldmgr/payloads"   /* PS5 Payload Manager's payloads */
#define MAX_INSTALLED   16
#define SETTLED_SECONDS 60   /* unwritten this long: no longer being copied in */

static const char *const installed_dirs[] = { "/data/etaHEN/plugins", "/data/etahen/plugins", "/data/OnionHEN/payloads" };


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


void
each_build_in(const char *dirpath, build_fn fn, void *ctx) {
  DIR *dir = opendir(dirpath);
  if(!dir) return;
  struct dirent *e;
  while((e = readdir(dir))) {
    size_t len = strlen(e->d_name);
    found_t f;
    struct stat st;
    if(!build_is_plugin(e->d_name) && (len <= 4 || strcmp(e->d_name + len - 4, ".elf"))) continue;
    if(snprintf(f.path, sizeof(f.path), "%s/%s", dirpath, e->d_name) >= (int)sizeof(f.path) || lstat(f.path, &st) ||
       !S_ISREG(st.st_mode) || build_of_file(f.path, &st, &f.build)) continue;
    f.size = st.st_size;
    f.mtime = st.st_mtime;
    f.placed = st.st_ctime;
    fn(&f, ctx);
  }
  closedir(dir);
}


typedef struct { build_fn fn; void *ctx; } walk_t;

static void
builds_in_pm_dir(const char *dir, void *ctx) {
  walk_t *w = ctx;
  each_build_in(dir, w->fn, w->ctx);
}


void
each_installed_build(build_fn fn, void *ctx) {
  for(size_t i = 0; i < sizeof(installed_dirs) / sizeof(*installed_dirs); i++) each_build_in(installed_dirs[i], fn, ctx);
  walk_t w = { fn, ctx };
  each_pm_folder(builds_in_pm_dir, &w);
}


static struct { int count; char path[MAX_INSTALLED][PATH_MAX]; } outdated;

/* Older than this copy, or this version but damaged (and no longer being copied in). */
static void
note_outdated(const found_t *f, void *ctx) {
  int mine = my_version();
  int bad = f->build.version == mine && f->build.state == BUILD_DAMAGED && time(NULL) - f->mtime >= SETTLED_SECONDS;
  if((f->build.version < mine || bad) && outdated.count < MAX_INSTALLED) {
    snprintf(outdated.path[outdated.count++], PATH_MAX, "%s", f->path);
  }
}


int
installed_outdated(void) {
  outdated.count = 0;
  each_installed_build(note_outdated, NULL);
  return outdated.count;
}


/* What a replacement must be before it is put in place: this very build, header and program both. */
static int
is_this_build(const char *tmp, size_t skip) {
  /* (a name ending .ps5theme-new: the header is read here, where build_load goes by the name) */
  struct stat st;
  build_t b = {0};
  uint8_t *buf = NULL;
  int fd = open(tmp, O_RDONLY);
  int ok = fd >= 0 && !fstat(fd, &st) && (size_t)st.st_size > skip + 64 && (buf = malloc(st.st_size)) &&
           read(fd, buf, st.st_size) == st.st_size && !build_read(buf + skip, (size_t)st.st_size - skip, &b) &&
           b.state == BUILD_INTACT && !strcmp(b.digest, build_self());
  if(ok && skip) ok = !memcmp(buf, "etaHEN_PLUGIN", 14) && !buf[28] && version_value((const char *)buf + 24) == my_version();
  if(fd >= 0) close(fd);
  free(buf);
  return ok;
}

static int plugin_copy_ok(const char *tmp) { return is_this_build(tmp, BUILD_HEADER_BYTES); }
static int elf_copy_ok(const char *tmp)    { return is_this_build(tmp, 0); }


int
installed_refresh(const uint8_t *prog, size_t len) {
  int mine = my_version(), all = 1;
  uint8_t *plugin = malloc(BUILD_HEADER_BYTES + len);
  if(plugin) {
    memset(plugin, 0, BUILD_HEADER_BYTES);
    memcpy(plugin, "etaHEN_PLUGIN", 14);                       /* with its terminating zero, as etaHEN reads it */
    memcpy(plugin + 14, TITLE_ID, sizeof(TITLE_ID));
    snprintf((char *)plugin + 24, 5, "%d.%02d", mine / 100, mine % 100);
    memcpy(plugin + BUILD_HEADER_BYTES, prog, len);
  }
  for(int i = 0; i < outdated.count; i++) {
    const char *path = outdated.path[i];
    int ok = build_is_plugin(path) ? plugin && !fs_replace_payload(path, plugin, BUILD_HEADER_BYTES + len, plugin_copy_ok)
                                   : !fs_replace_payload(path, prog, len, elf_copy_ok);
    if(ok) log_msg("update: %s is now %d.%02d, so the console starts this version from there too", path, mine / 100, mine % 100);
    else {
      log_err("update: could not put %d.%02d in place of %s; the update folder keeps its copy", mine / 100, mine % 100, path);
      all = 0;
    }
  }
  free(plugin);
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
  if(n <= 64 || memcmp(buf, "\x7f" "ELF", 4) || build_marked(buf, n, "PS5THEME-VERSION:") >= 0) return -1;
  int v = build_marked(buf, n, STOP_MARKER);
  if(v >= 0) return v;
  static const char prefix[] = "[ps5-theme-stop] ";
  return build_find(buf, n, prefix, sizeof(prefix) - 1) && build_find(buf, n, INSTANCE_LOCK, sizeof(INSTANCE_LOCK)) ? 0 : -1;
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
void
installed_refresh_stop_tools(void) {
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
