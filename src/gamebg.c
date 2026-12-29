/* One background for every game and app.

   The home screen shows a title's own picture (pic0) behind it while it is selected, read from the title's folder
   each time. A theme with the switch on keeps one ready texture per size the console's games use (3840x2160 and
   1920x1080 on 13.42, both BC7), made by the manager's page: game-background/<size in bytes>.dds. When the theme is
   applied they are put into the copy of each title's folder that is overlaid (apply.c), so the theme holds two
   textures and not one a game, and switching it off is removing that folder.

     - Which folder: the installation's (/user/app/<ID>/sce_sys) if it has a pic0.dds, else the metadata's
       (/user/appmeta/<ID>). That is the one the console's own record named for all 22 such titles on a 13.42 console
       (28 December 2026).
     - A title with a background of its own in the theme keeps it. One without a pic0.dds shows the home screen's
       default background anyway, which the theme changes on its own.
     - A title still installing or updating is left alone (autostyle_wait): a theme over its pictures keeps the
       console from writing them. It gets the background once it has settled (gamebg_pass).
     - The console's textures of one size differ in their headers (five on one console: flags, pitch, what the DX10
       part says of alpha), and a replacement must have the header of the file it replaces, so the texture is written
       again with it (gamebg_fit), and checked against the console's file as an upload is. */

#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <sys/stat.h>

#include "api.h"
#include "autostyle.h"
#include "config.h"
#include "fsguard.h"
#include "gamebg.h"
#include "http.h"
#include "log.h"
#include "policy.h"
#include "status.h"
#include "store.h"
#include "theme.h"

#define GAMEBG_SIZES 8     /* sizes kept for one theme at most */
#define GAMEBG_MAX   256   /* titles looked at (a theme changes files in 256 folders at most) */

/* ---- the kept textures ---- */

/* "<digits>.dds": the size of the console's file it replaces; 0 for anything else (a copy with another header). */
static long long
kept_size(const char *name) {
  char *end;
  if(name[0] < '1' || name[0] > '9') return 0;
  long long n = strtoll(name, &end, 10);
  return strcmp(end, ".dds") ? 0 : n;
}

static int
kept_sizes(const char *theme, long long out[GAMEBG_SIZES]) {
  char dir[PATH_MAX];
  int n = 0;
  snprintf(dir, sizeof(dir), "%s/%s/" GAMEBG_DIR, THEMES_DIR, theme);
  DIR *d = opendir(dir);
  struct dirent *e;
  while(d && n < GAMEBG_SIZES && (e = readdir(d))) if((out[n] = kept_size(e->d_name)) > 0) n++;
  if(d) closedir(d);
  return n;
}

int
gamebg_on(const char *theme) {
  long long sizes[GAMEBG_SIZES];
  return kept_sizes(theme, sizes);
}

/* ---- headers ---- */

/* A DDS file's header: its length (148 with a DX10 part, else 128), or 0. */
static size_t
dds_header(const char *path, uint8_t h[148]) {
  int fd = open(path, O_RDONLY);
  if(fd < 0) return 0;
  ssize_t n = pread(fd, h, 148, 0);
  close(fd);
  if(n != 148 || memcmp(h, "DDS ", 4)) return 0;
  return memcmp(h + 84, "DX10", 4) ? 128 : 148;
}

/* Whether what follows the two headers is laid out the same: height, width, mips, pixel format, and the DX10 part's
   format, dimension and array size. */
static int
same_layout(const uint8_t *a, size_t al, const uint8_t *b, size_t bl) {
  return al && al == bl && !memcmp(a + 12, b + 12, 8) && !memcmp(a + 28, b + 28, 4) && !memcmp(a + 76, b + 76, 32) &&
         (al == 128 || (!memcmp(a + 128, b + 128, 8) && !memcmp(a + 140, b + 140, 4)));
}

int
gamebg_fit(const char *base, const char *stock, char *out, size_t size) {
  static uint8_t buf[64 * 1024];   /* (main thread) */
  uint8_t want[148], have[148];
  struct stat bs, st;
  size_t hl = dds_header(stock, want);
  if(!same_layout(want, hl, have, dds_header(base, have)) || stat(base, &bs)) return -1;
  if(!memcmp(want, have, hl)) return snprintf(out, size, "%s", base) >= (int)size ? -1 : 0;

  uint32_t mark = 2166136261u;
  for(size_t i = 0; i < hl; i++) mark = (mark ^ want[i]) * 16777619u;
  int stem = (int)strlen(base) - 4;
  char part[PATH_MAX];
  if(snprintf(out, size, "%.*s-%08x.dds", stem, base, (unsigned)mark) >= (int)size ||
     snprintf(part, sizeof(part), "%s.part", out) >= (int)sizeof(part)) return -1;
  if(!stat(out, &st) && st.st_size == bs.st_size) return 0;   /* (made before; checked by its user) */
  if(fs_room_for((uint64_t)bs.st_size)) return -1;
  int in = open(base, O_RDONLY | O_CLOEXEC), to = in < 0 ? -1 : fs_open_write(part);
  int ok = to >= 0 && write(to, want, hl) == (ssize_t)hl;
  off_t at = (off_t)hl;
  while(ok && at < bs.st_size) {
    ssize_t n = pread(in, buf, sizeof(buf), at);
    ok = n > 0 && write(to, buf, (size_t)n) == n;
    at += n;
  }
  if(in >= 0) close(in);
  if(to >= 0 && close(to)) ok = 0;
  if(ok && !fs_rename(part, out)) return 0;
  if(to >= 0) fs_unlink(part);
  log_err("game background: could not write %s", out);
  return -1;
}

/* ---- which titles ---- */

/* Whether the theme has a background of its own for the title (one you chose). */
static int
has_own(const char *theme, const char *title) {
  static const char *const names[] = { "pic0.dds", "pic0.png", "pic0.jpg" };
  char p[PATH_MAX];
  for(size_t i = 0; i < sizeof(names) / sizeof(*names); i++) {
    snprintf(p, sizeof(p), "%s/%s/files%s/%s/%s", THEMES_DIR, theme, APPMETA_DIR, title, names[i]);
    if(!access(p, F_OK)) return 1;
    snprintf(p, sizeof(p), "%s/%s/files%s/%s/sce_sys/%s", THEMES_DIR, theme, APP_DIR, title, names[i]);
    if(!access(p, F_OK)) return 1;
  }
  return 0;
}

int
gamebg_collect(const char *theme, gamebg_t *out, int max, int *unmatched) {
  long long sizes[GAMEBG_SIZES];
  int nsizes = kept_sizes(theme, sizes), n = 0;
  *unmatched = 0;
  DIR *d = nsizes ? opendir(APPMETA_DIR) : NULL;
  struct dirent *e;
  while(d && (e = readdir(d))) {
    if(!style_title_ok(e->d_name) || !strcmp(e->d_name, TITLE_ID)) continue;
    char folder[64], stock[PATH_MAX];
    struct stat st;
    snprintf(folder, sizeof(folder), "%s/%.9s/sce_sys", APP_DIR, e->d_name);
    snprintf(stock, sizeof(stock), "%s/" GAMEBG_FILE, folder);
    if(stat(stock, &st) || !S_ISREG(st.st_mode)) {
      snprintf(folder, sizeof(folder), "%s/%.9s", APPMETA_DIR, e->d_name);
      snprintf(stock, sizeof(stock), "%s/" GAMEBG_FILE, folder);
      if(stat(stock, &st) || !S_ISREG(st.st_mode)) continue;
    }
    if(has_own(theme, e->d_name) || autostyle_wait(e->d_name) != 0) continue;
    if(n == max) {
      (*unmatched)++;
      continue;
    }
    int k = 0;
    while(k < nsizes && sizes[k] != (long long)st.st_size) k++;
    uint8_t want[148], have[148];
    gamebg_t *g = &out[n];
    if(k < nsizes) snprintf(g->file, sizeof(g->file), "%s/%s/" GAMEBG_DIR "/%lld.dds", THEMES_DIR, theme, sizes[k]);
    if(k == nsizes || !same_layout(want, dds_header(stock, want), have, dds_header(g->file, have))) {
      (*unmatched)++;
      continue;
    }
    snprintf(g->title, sizeof(g->title), "%.9s", e->d_name);
    snprintf(g->folder, sizeof(g->folder), "%s", folder);
    n++;
  }
  if(d) closedir(d);
  return n;
}

/* ---- installed later ---- */

static pthread_mutex_t seen_lock = PTHREAD_MUTEX_INITIALIZER;
static char seen[GAMEBG_MAX][16];
static int nseen;

void
gamebg_seen_clear(void) {
  pthread_mutex_lock(&seen_lock);
  nseen = 0;
  pthread_mutex_unlock(&seen_lock);
}

static int
seen_at(const char *title) {
  for(int i = 0; i < nseen; i++) if(!strcmp(seen[i], title)) return i;
  return -1;
}

void
gamebg_seen_add(const char *title) {
  pthread_mutex_lock(&seen_lock);
  if(seen_at(title) < 0 && nseen < GAMEBG_MAX) snprintf(seen[nseen++], sizeof(seen[0]), "%s", title);
  pthread_mutex_unlock(&seen_lock);
}

void
gamebg_seen_folder(const char *folder, const char *rel) {
  char p[PATH_MAX], title[16];
  size_t n = strlen(rel), f = strlen(GAMEBG_FILE);
  if(n <= f || strcmp(rel + n - f, GAMEBG_FILE) || snprintf(p, sizeof(p), "%s%s", folder, rel) >= (int)sizeof(p)) return;
  const char *id = !strncmp(p, APPMETA_DIR "/", sizeof(APPMETA_DIR)) ? p + sizeof(APPMETA_DIR)
                 : !strncmp(p, APP_DIR "/", sizeof(APP_DIR)) ? p + sizeof(APP_DIR) : "";
  snprintf(title, sizeof(title), "%.9s", id);
  if(style_title_ok(title)) gamebg_seen_add(title);
}

void
gamebg_pass(void) {
  char active[128], applied[128], busy[128];
  read_active(active, sizeof(active));
  if(!applied_theme(applied, sizeof(applied)) || applying_theme(busy, sizeof(busy)) || strcmp(active, applied) ||
     !gamebg_on(applied)) return;
  gamebg_t *now = malloc(sizeof(*now) * GAMEBG_MAX);
  if(!now) return;
  int unmatched, n = gamebg_collect(applied, now, GAMEBG_MAX, &unmatched), fresh = 0;
  char first[16] = "";
  pthread_mutex_lock(&seen_lock);
  for(int i = nseen - 1; i >= 0; i--) {   /* uninstalled: its next install counts as new */
    char p[PATH_MAX];
    snprintf(p, sizeof(p), "%s/%s", APPMETA_DIR, seen[i]);
    if(!fs_is_dir(p)) memmove(seen[i], seen[i + 1], sizeof(seen[0]) * (size_t)(--nseen - i));
  }
  for(int i = 0; i < n && nseen + fresh < GAMEBG_MAX; i++) {   /* (a full list asks for nothing more) */
    if(seen_at(now[i].title) >= 0) continue;
    if(!fresh++) snprintf(first, sizeof(first), "%s", now[i].title);
  }
  pthread_mutex_unlock(&seen_lock);
  free(now);
  if(!fresh) return;
  if(apply_must_wait(applied)) return;   /* (new titles are found again at the next look, or by that apply) */
  char name[96], note[240];
  title_name(first, name, sizeof(name));
  if(fresh == 1) snprintf(note, sizeof(note), "ps5-theme: %s gets the theme's background too.", name);
  else snprintf(note, sizeof(note), "ps5-theme: %s and %d more get the theme's background too.", name, fresh - 1);
  if(!reapply_quietly(applied, note)) log_msg("game background: theme %s is applied again for %d title(s) installed since", applied, fresh);
}

/* ---- the manager ---- */

static void
bg_path(const char *id, const char *file, char *out, size_t size) {
  snprintf(out, size, "%s/%s/" GAMEBG_DIR "%s%s", THEMES_DIR, id, file[0] ? "/" : "", file);
}

/* The copies with other headers made from the texture of `size` bytes (with themes_lock held). */
static void
drop_copies(const char *id, long long size) {
  char dir[PATH_MAX], stem[32], p[PATH_MAX];
  bg_path(id, "", dir, sizeof(dir));
  int n = snprintf(stem, sizeof(stem), "%lld-", size);
  DIR *d = opendir(dir);
  struct dirent *e;
  while(d && (e = readdir(d))) {
    if(strncmp(e->d_name, stem, (size_t)n)) continue;
    if(snprintf(p, sizeof(p), "%s/%s", dir, e->d_name) < (int)sizeof(p)) fs_unlink(p);
  }
  if(d) closedir(d);
}

void
api_get_game_bg(request_t *req) {
  char id[128], picture[PATH_MAX];
  long long sizes[GAMEBG_SIZES];
  strbuf_t sb = {0};
  get_param(req->query, "id", id, sizeof(id));
  if(!theme_exists(id)) return respond_error(req->fd, 404, "no such theme");
  int n = kept_sizes(id, sizes);
  preview_path(id, "gamebg", picture, sizeof(picture));
  SB_LIT(&sb, "{\"sizes\":[");
  for(int i = 0; i < n; i++) sb_printf(&sb, "%s%lld", i ? "," : "", sizes[i]);
  sb_printf(&sb, "],\"picture\":%s}", access(picture, F_OK) ? "false" : "true");
  respond_json(req->fd, 200, &sb);
}

/* One texture, made like the console's own `path` (a title's pic0.dds) and checked against it: kept for every title
   whose picture has that size. */
void
api_put_game_bg(request_t *req) {
  char id[128], asset[512], dir[PATH_MAX], stock[PATH_MAX], dst[PATH_MAX], part[PATH_MAX + 24], msg[256], crc_hex[9], file[32];
  long long sizes[GAMEBG_SIZES];
  uint32_t crc;
  uint64_t size = 0;
  struct stat st;
  get_param(req->query, "id", id, sizeof(id));
  get_param(req->query, "path", asset, sizeof(asset));
  if(!theme_exists(id)) return respond_error(req->fd, 404, "no such theme");
  snprintf(dir, sizeof(dir), "%s", asset);
  char *name = strrchr(dir, '/');
  if(name) *name++ = 0;
  if(!name || strcmp(name, GAMEBG_FILE) || !asset_path_valid(asset) || !title_folder(dir)) {
    return respond_error(req->fd, 403, "path must be a game's or app's " GAMEBG_FILE);
  }
  stock_path(asset, stock, sizeof(stock));
  if(stat(stock, &st) || !S_ISREG(st.st_mode)) return respond_error(req->fd, 404, "that game has no such picture");
  /* An uncompressed texture is exactly as long as the one it replaces: nothing else can pass the check below. */
  if(req->content_length <= 0 || (long long)req->content_length != (long long)st.st_size) {
    return respond_error(req->fd, 422, "the texture must be exactly as long as the console's");
  }
  int n = kept_sizes(id, sizes), known = 0;
  for(int i = 0; i < n; i++) known |= sizes[i] == (long long)st.st_size;
  if(!known && n == GAMEBG_SIZES) return respond_error(req->fd, 409, "too many sizes kept");
  snprintf(file, sizeof(file), "%lld.dds", (long long)st.st_size);
  bg_path(id, file, dst, sizeof(dst));
  part_name(part, sizeof(part), dst);
  if(receive_upload(req, part, &crc, crc_hex)) return;
  if(asset_validate(part, stock, msg, sizeof(msg))) {
    fs_unlink(part);
    return respond_error(req->fd, 422, msg);
  }
  /* The copies made from the old texture go before the new one is there, and after: an apply in between makes them. */
  themes_lock();
  int rc = keep_snapshot(id);
  if(!rc) drop_copies(id, (long long)st.st_size);
  themes_unlock();
  if(rc) {
    fs_unlink(part);
    return respond_error(req->fd, 500, "could not store the file");
  }
  if(place_upload(req, id, part, dst, crc, &size, 1, (uint64_t)req->content_length)) return;
  themes_lock();
  drop_copies(id, (long long)st.st_size);
  themes_unlock();
  strbuf_t sb = {0};
  sb_printf(&sb, "{\"ok\":true,\"size\":%llu,\"crc32\":\"%s\"}", (unsigned long long)size, crc_hex);
  log_msg("theme %s: background for every game kept (%s, crc %s, verified)", id, file, crc_hex);
  respond_json(req->fd, 200, &sb);
}

/* Off: the games' own backgrounds again, but for the ones the theme has pictures for. */
void
api_delete_game_bg(request_t *req) {
  char id[128], dir[PATH_MAX];
  get_param(req->query, "id", id, sizeof(id));
  if(!theme_exists(id)) return respond_error(req->fd, 404, "no such theme");
  bg_path(id, "", dir, sizeof(dir));
  themes_lock();
  int rc = fs_is_dir(dir) && (keep_snapshot(id) || fs_rm_rf_under(THEMES_DIR, dir));
  themes_unlock();
  if(rc) return respond_error(req->fd, 500, "could not remove it");
  log_msg("theme %s: games show their own backgrounds", id);
  respond_ok(req->fd);
}
