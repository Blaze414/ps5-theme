/* The console's own files, for the manager: the list of replaceable files, its app database, its interface icons,
   textures and sounds. Read-only. */

#include <dirent.h>
#include <pthread.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include <sys/stat.h>

#include "api.h"
#include "config.h"
#include "fsguard.h"
#include "http.h"
#include "media.h"
#include "policy.h"
#include "store.h"
#include "theme.h"

static int
stristr(const char *hay, const char *needle) {
  size_t n = strlen(needle);
  for(; *hay; hay++) {
    if(!strncasecmp(hay, needle, n)) return 1;
  }
  return 0;
}

static int
kind_in_list(const char *list, const char *kind) {
  size_t n = strlen(kind);
  for(const char *p = list; *p; ) {
    size_t len = strcspn(p, ",");
    if(len == n && !strncmp(p, kind, n)) return 1;
    p += len;
    if(*p) p++;
  }
  return 0;
}

/* Which titles show the pictures of which concept folder
   (CONCEPTMETA_DIR/<concept>, shared by a game's editions): the console's
   app database names the folder in each title's record right after the
   title ID, as "...titleId=PPSA01968/user/catalog_downloader/conceptmeta/
   234585/icon0.png?ts=...". Read-only; the pairs found, in `out`. */
#define APP_DB        "/system_data/priv/mms/app.db"
#define PROFILE_DIR   "/system_data/priv/cache/profile"   /* each user's pictures, in 0x<user ID> */

/* A picture as /api/asset/picture sends it: its width and height (little-endian), then its RGBA pixels. */
static void
send_picture(int fd, uint8_t *rgba, uint32_t w, uint32_t h) {
  uint8_t size[8];
  for(int i = 0; i < 4; i++) { size[i] = (uint8_t)(w >> (8 * i)); size[4 + i] = (uint8_t)(h >> (8 * i)); }
  respond_icon_after(fd, "application/octet-stream", size, sizeof(size), rgba, (size_t)w * h * 4);
  big_free(rgba);
}
#define CONCEPT_RUN   4096
#define CONCEPT_KEEP  512     /* of a longer run, read on with this much kept */
#define CONCEPT_BACK  256     /* how far before the folder's path its title ID may be */

static int
title_id_at(const char *p) {
  for(int i = 0; i < 9; i++) if(i < 4 ? p[i] < 'A' || p[i] > 'Z' : p[i] < '0' || p[i] > '9') return 0;
  return p[9] < '0' || p[9] > '9';
}

static int
cmp_concept(const void *a, const void *b) {
  const concept_t *x = a, *y = b;
  int c = strcmp(x->concept, y->concept);
  return c ? c : strcmp(x->title, y->title);
}

static int
concepts_in_run(char *run, size_t n, concept_t *out, int count) {
  static const char key[] = CONCEPTMETA_DIR "/";
  run[n] = 0;
  for(char *at = run; count < MAX_CONCEPTS && (at = strstr(at, key)); at += sizeof(key) - 1) {
    const char *num = at + sizeof(key) - 1, *title = NULL;
    size_t digits = strspn(num, "0123456789");
    if(!digits || digits >= sizeof(out->concept) || num[digits] != '/') continue;
    for(const char *p = at - 9; p >= run && at - p <= CONCEPT_BACK && !title; p--) {
      if(title_id_at(p) && (p == run || p[-1] < 'A' || p[-1] > 'Z')) title = p;
    }
    if(!title) continue;
    concept_t c;
    snprintf(c.concept, sizeof(c.concept), "%.*s", (int)digits, num);
    snprintf(c.title, sizeof(c.title), "%.9s", title);
    int seen = 0;
    for(int k = 0; k < count && !seen; k++) seen = !cmp_concept(&out[k], &c);
    if(!seen) out[count++] = c;
  }
  return count;
}

int
title_concepts(concept_t *out) {
  int fd = open(APP_DB, O_RDONLY), count = 0;
  uint8_t *buf = malloc(IO_CHUNK);
  char *run = malloc(CONCEPT_RUN + 1);
  size_t n = 0;
  ssize_t r;
  while(fd >= 0 && buf && run && (r = read(fd, buf, IO_CHUNK)) > 0) {
    for(ssize_t i = 0; i < r; i++) {
      if(buf[i] >= 0x20 && buf[i] < 0x7f) {
        run[n++] = (char)buf[i];
        if(n < CONCEPT_RUN) continue;
        count = concepts_in_run(run, n, out, count);
        memmove(run, run + n - CONCEPT_KEEP, CONCEPT_KEEP);
        n = CONCEPT_KEEP;
        continue;
      }
      count = concepts_in_run(run, n, out, count);
      n = 0;
    }
  }
  if(run) count = concepts_in_run(run, n, out, count);
  if(fd >= 0) close(fd);
  free(buf);
  free(run);
  qsort(out, count, sizeof(*out), cmp_concept);
  return count;
}

/* The Appearance look, from the system's registry (read only). In sysreg.002 each nonzero byte is XORed with a
   16-byte pattern that starts at a new place each time the file is saved; zero bytes stay zero. Its entries are
   16-byte slots: the key (4 bytes), 0x40, 0, two check bytes, then the value. Appearance is key 0x0780DD01, value
   0 (Default) to 4 (PlayStation 4), read on 13.42 by switching the look and decoding the file each time. */
#define SYSREG_FILE  "/system_data/settings/sysreg.002"
#define SYSREG_MAX   (4u << 20)
static const uint8_t sysreg_xor[16] = { 0x74, 0x33, 0x4e, 0x6f, 0x76, 0x34, 0x20, 0x04,
                                        0x11, 0x24, 0x19, 0x99, 0x08, 0x16, 0x4e, 0x61 };
static const uint8_t look_entry[6] = { 0x01, 0xdd, 0x80, 0x07, 0x40, 0x00 };
static const char *const look_names[] = { "default", "ps1", "ps2", "ps3", "ps4" };

/* The look in a copy of sysreg.002, or -1: the value of the only entry found (every slot, every start). */
static int
sysreg_look(const uint8_t *buf, size_t len) {
  int look = -1;
  for(size_t o = 16; o + 16 <= len; o += 16) {
    for(int r = 0; r < 16; r++) {
      int k = 0;
      for(; k < 6; k++) {
        uint8_t b = buf[o + k];
        if((b ? b ^ sysreg_xor[(k + r) & 15] : 0) != look_entry[k]) break;
      }
      if(k < 6) continue;
      uint32_t v = 0;
      for(int i = 3; i >= 0; i--) {
        uint8_t b = buf[o + 8 + i];
        v = v << 8 | (b ? b ^ sysreg_xor[(8 + i + r) & 15] : 0);
      }
      if(v >= sizeof(look_names) / sizeof(*look_names) || (look >= 0 && look != (int)v)) return -1;
      look = (int)v;
    }
  }
  return look;
}

void
console_look(char *out, size_t size) {
  /* read again only when the file changes: the Themes app asks for the status every second */
  static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
  static struct stat seen;
  static int look = -1;
  struct stat st;
  pthread_mutex_lock(&lock);
  if(stat(SYSREG_FILE, &st)) {
    look = -1;
    memset(&seen, 0, sizeof(seen));
  } else if(st.st_mtim.tv_sec != seen.st_mtim.tv_sec || st.st_mtim.tv_nsec != seen.st_mtim.tv_nsec ||
            st.st_size != seen.st_size || st.st_ino != seen.st_ino) {
    look = -1;
    int fd = st.st_size > 0 && (uint64_t)st.st_size <= SYSREG_MAX ? open(SYSREG_FILE, O_RDONLY) : -1;
    uint8_t *buf = fd >= 0 ? malloc((size_t)st.st_size) : NULL;
    size_t got = 0;
    ssize_t r;
    while(buf && got < (size_t)st.st_size && (r = read(fd, buf + got, (size_t)st.st_size - got)) > 0) got += (size_t)r;
    if(buf && got == (size_t)st.st_size) look = sysreg_look(buf, got);
    if(fd >= 0) close(fd);
    free(buf);
    seen = st;
  }
  snprintf(out, size, "%s", look >= 0 ? look_names[look] : "");
  pthread_mutex_unlock(&lock);
}

#define MAX_RESULTS      300
#define MAX_RESULTS_ALL  5000

void
api_assets(request_t *req) {
  char q[128], listing[PATH_MAX], line[PATH_MAX + 32];
  strbuf_t sb = {0};
  char kinds[64], lim[16];
  int first = 1, count = 0, truncated = 0, protected = 0;

  get_param(req->query, "q", q, sizeof(q));
  get_param(req->query, "kind", kinds, sizeof(kinds));   /* e.g. "image,svg" */
  get_param(req->query, "limit", lim, sizeof(lim));
  int limit = lim[0] ? atoi(lim) : MAX_RESULTS;
  if(limit < 1) limit = 1;
  if(limit > MAX_RESULTS_ALL) limit = MAX_RESULTS_ALL;
  asset_listing_path(listing, sizeof(listing));

  FILE *f = fopen(listing, "r");
  if(!f) return respond_error(req->fd, 404, "asset listing not created yet");

  SB_LIT(&sb, "{\"assets\":[");
  while(fgets(line, sizeof(line), f)) {
    line[strcspn(line, "\r\n")] = 0;
    char *path = strchr(line, '/');
    if(!path || (q[0] && !stristr(path, q))) continue;
    int kind = asset_kind(path);
    if(kind == KIND_BLOCKED) { protected++; continue; }
    if(kinds[0] && !kind_in_list(kinds, asset_kind_name(kind))) continue;
    if(count >= limit) { truncated = 1; break; }
    if(!first) SB_LIT(&sb, ",");
    first = 0;
    SB_LIT(&sb, "{\"path\":");
    sb_json_str(&sb, path);
    sb_printf(&sb, ",\"size\":%lld,\"kind\":\"%s\"}", atoll(line), asset_kind_name(kind));
    count++;
  }
  fclose(f);

  /* Installed titles come and go, so their pictures are listed live: each
     title's metadata folder, its sce_sys folder under /user/app, and the
     pictures downloaded for it and for its game (concept). */
  static const char *const title_roots[][2] = {{APPMETA_DIR, ""}, {APP_DIR, "/sce_sys"},
                                               {CATALOG_APPMETA_DIR, ""}, {CONCEPTMETA_DIR, ""}};
  for(size_t r = 0; r < sizeof(title_roots) / sizeof(*title_roots) && !truncated; r++) {
    DIR *titles = opendir(title_roots[r][0]);
    struct dirent *t;
    while(titles && !truncated && (t = readdir(titles))) {
      char dir[PATH_MAX];
      if(t->d_name[0] == '.' || snprintf(dir, sizeof(dir), "%s/%s%s", title_roots[r][0], t->d_name, title_roots[r][1]) >= (int)sizeof(dir)) continue;
      DIR *d = opendir(dir);
      struct dirent *e;
      while(d && (e = readdir(d))) {
        char path[PATH_MAX];
        struct stat st;
        if(e->d_name[0] == '.' || snprintf(path, sizeof(path), "%s/%s", dir, e->d_name) >= (int)sizeof(path)) continue;
        if(lstat(path, &st) || !S_ISREG(st.st_mode) || (q[0] && !stristr(path, q))) continue;
        int kind = asset_kind(path);
        if(kind == KIND_BLOCKED) { protected++; continue; }
        if(kinds[0] && !kind_in_list(kinds, asset_kind_name(kind))) continue;
        if(count >= limit) { truncated = 1; break; }
        if(!first) SB_LIT(&sb, ",");
        first = 0;
        SB_LIT(&sb, "{\"path\":");
        sb_json_str(&sb, path);
        sb_printf(&sb, ",\"size\":%lld,\"kind\":\"%s\"}", (long long)st.st_size, asset_kind_name(kind));
        count++;
      }
      if(d) closedir(d);
    }
    if(titles) closedir(titles);
  }
  /* Two flat folders are listed live: the console's text fonts, and the
     Appearance themes' textures and Welcome backgrounds in /system/vsh_asset. */
  static const char *const flat_dirs[] = {FONT_DIR, SYS_ASSET_DIR};
  for(size_t r = 0; r < sizeof(flat_dirs) / sizeof(*flat_dirs) && !truncated; r++) {
    DIR *flat = opendir(flat_dirs[r]);
    struct dirent *fe;
    while(flat && (fe = readdir(flat))) {
      char path[PATH_MAX];
      struct stat st;
      if(fe->d_name[0] == '.' || snprintf(path, sizeof(path), "%s/%s", flat_dirs[r], fe->d_name) >= (int)sizeof(path)) continue;
      if(lstat(path, &st) || !S_ISREG(st.st_mode) || (q[0] && !stristr(path, q))) continue;
      int kind = asset_kind(path);
      if(kind == KIND_BLOCKED) { protected++; continue; }
      if(kinds[0] && !kind_in_list(kinds, asset_kind_name(kind))) continue;
      if(count >= limit) { truncated = 1; break; }
      if(!first) SB_LIT(&sb, ",");
      first = 0;
      SB_LIT(&sb, "{\"path\":");
      sb_json_str(&sb, path);
      sb_printf(&sb, ",\"size\":%lld,\"kind\":\"%s\"}", (long long)st.st_size, asset_kind_name(kind));
      count++;
    }
    if(flat) closedir(flat);
  }
  sb_printf(&sb, "],\"truncated\":%s,\"protected\":%d,\"concepts\":{", truncated ? "true" : "false", protected);
  concept_t *concepts = malloc(sizeof(*concepts) * MAX_CONCEPTS);
  int nc = concepts ? title_concepts(concepts) : 0;
  for(int k = 0; k < nc; k++) {
    if(k && !strcmp(concepts[k].concept, concepts[k - 1].concept)) {
      sb_printf(&sb, ",\"%s\"", concepts[k].title);
      continue;
    }
    sb_printf(&sb, "%s\"%s\":[\"%s\"", k ? "]," : "", concepts[k].concept, concepts[k].title);
  }
  free(concepts);
  sb_printf(&sb, "%s}}", nc ? "]" : "");
  respond_json(req->fd, 200, &sb);
}

/* The console's app database as it is, for the manager's preview: which games and apps the home screen shows, in the
   order it shows them (most recently used first). Read-only, for allowed devices only, like every other request. */
void
api_app_db(request_t *req) {
  respond_file(req, APP_DB);
}

void
api_get_asset(request_t *req) {
  char asset[512];

  get_param(req->query, "path", asset, sizeof(asset));
  /* A title's param.json or param.sfo, and a system tile's (in an appdb folder), may be read (for its name), never
     replaced. */
  const char *base = strrchr(asset, '/');
  int title_info = (!strncmp(asset, APPMETA_DIR "/", sizeof(APPMETA_DIR)) || strstr(asset, "/appdb/")) && base &&
                   (!strcmp(base, "/param.json") || !strcmp(base, "/param.sfo"));
  if(!asset_path_valid(asset) || (asset_kind(asset) == KIND_BLOCKED && !title_info)) {
    return respond_error(req->fd, 403, "not a themable system asset");
  }
  char stock[PATH_MAX];
  stock_path(asset, stock, sizeof(stock));
  /* The system's own files change with the firmware only: going back and forth between pages doesn't ask for each
     picture again. A game's (/user) can change at any time. */
  respond_file_kept(req, stock, strncmp(asset, "/system", 7) ? 0 : 600);
}

/* The manager draws its list of a theme's parts with the console's own icons (iconid_*), read from the console's
   copy of its main interface file. The Control Center's icons are drawn from the theme's copy of that file where it
   has one, so a picture chosen there is seen. Nothing is written. */
#define UI_RCO "/system_ex/vsh_asset/Sce.PlayStation.PUI_UI3.rco"
static int
ui_icon_id(const char *id) {
  return !strncmp(id, "iconid_", 7) && id[7] && strspn(id, "abcdefghijklmnopqrstuvwxyz0123456789_") == strlen(id);
}

static const char *
ui_icon_type(const uint8_t *d, size_t n) {
  static const uint8_t png_sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
  return n >= 8 && !memcmp(d, png_sig, 8) ? "image/png" : "image/svg+xml";
}

void
api_ui_icon(request_t *req) {
  char id[64], stock[PATH_MAX];
  uint8_t *d;
  size_t n;
  get_param(req->query, "id", id, sizeof(id));
  if(!ui_icon_id(id)) return respond_error(req->fd, 400, "not an interface icon");
  stock_path(UI_RCO, stock, sizeof(stock));
  if(rco_icon(stock, id, &d, &n)) return respond_error(req->fd, 404, "no such icon on this firmware");
  respond_icon(req->fd, ui_icon_type(d, n), d, n);
  free(d);
}

/* The icon as theme `id` has it, or the console's own where the theme doesn't change the file. */
void
api_theme_ui_icon(request_t *req) {
  char id[128], icon[64], dst[PATH_MAX], stock[PATH_MAX];
  uint8_t *d;
  size_t n;
  get_param(req->query, "id", id, sizeof(id));
  get_param(req->query, "icon", icon, sizeof(icon));
  if(!theme_exists(id)) return respond_error(req->fd, 404, "no such theme");
  if(!ui_icon_id(icon)) return respond_error(req->fd, 400, "not an interface icon");
  stock_path(UI_RCO, stock, sizeof(stock));
  if((theme_file_path(id, UI_RCO, dst, sizeof(dst)) || !fs_read_within(dst, THEMES_DIR) || rco_icon(dst, icon, &d, &n)) &&
     rco_icon(stock, icon, &d, &n)) {
    return respond_error(req->fd, 404, "no such icon on this firmware");
  }
  respond_theme_icon(req->fd, ui_icon_type(d, n), d, n);
  free(d);
}

/* One texture is decoded at a time: a page drawing its previews asks for many at once, and eight workers decoding
   together would take most of the processor, and four times the memory, from whatever else the console is doing
   (a game starting, the overlays coming out as the home screen exits). */
static int
draw_texture(const char *path, uint32_t want, uint8_t **rgba, uint32_t *w, uint32_t *h) {
  static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
  pthread_mutex_lock(&lock);
  int rc = texture_preview(path, want, rgba, w, h);
  pthread_mutex_unlock(&lock);
  return rc;
}

/* A picture of one of the console's own textures (texture_preview), from its own copy: the manager's previews draw
   the console's artwork where a theme leaves it. At a quarter of its size, or as wide as `width` asks (the home screen
   pictures, drawn at 1920 x 1080). Sent as its width and height (32-bit, little-endian) followed by RGBA pixels. */
void
api_texture_picture(request_t *req) {
  char asset[512], stock[PATH_MAX];
  uint8_t *rgba;
  uint32_t w, h;
  int want = 0, present;
  get_param(req->query, "path", asset, sizeof(asset));
  if(!asset_path_valid(asset) || asset_kind(asset) != KIND_TEXTURE) return respond_error(req->fd, 403, "not a system texture");
  stock_path(asset, stock, sizeof(stock));
  if(int_param(req->query, "width", 0, 8192, &want, &present)) return respond_error(req->fd, 400, "width: 0 to 8192");
  if(draw_texture(stock, (uint32_t)want, &rgba, &w, &h)) return respond_error(req->fd, 422, "this texture can't be drawn");
  send_picture(req->fd, rgba, w, h);
}

/* The same for one of a theme's own textures. */
void
api_theme_picture(request_t *req) {
  char id[128], asset[512], dst[PATH_MAX];
  uint8_t *rgba;
  uint32_t w, h;
  int want = 0, present;
  get_param(req->query, "id", id, sizeof(id));
  get_param(req->query, "path", asset, sizeof(asset));
  if(!theme_exists(id)) return respond_error(req->fd, 404, "no such theme");
  if(asset[0] != '/' || !target_allowed(asset) || asset_kind(asset) != KIND_TEXTURE ||
     theme_file_path(id, asset, dst, sizeof(dst)) || !fs_read_within(dst, THEMES_DIR)) {
    return respond_error(req->fd, 404, "no such texture in the theme");
  }
  if(int_param(req->query, "width", 0, 8192, &want, &present)) return respond_error(req->fd, 400, "width: 0 to 8192");
  if(draw_texture(dst, (uint32_t)want, &rgba, &w, &h)) return respond_error(req->fd, 422, "this texture can't be drawn");
  send_picture(req->fd, rgba, w, h);
}

/* The profile picture the console shows: `user` (8 hex digits, as the Themes app knows it), else the one the console
   changed last, the user signed in on a console with one. Read-only. */
void
api_avatar(request_t *req) {
  char user[16] = "", path[PATH_MAX] = "";
  get_param(req->query, "user", user, sizeof(user));
  if(user[0]) {
    size_t n = strlen(user);
    if(n != 8 || strspn(user, "0123456789abcdefABCDEF") != n) return respond_error(req->fd, 400, "user: 8 hex digits");
    snprintf(path, sizeof(path), PROFILE_DIR "/0x%s/avatar.png", user);
    for(char *p = path + sizeof(PROFILE_DIR) + 2; *p && *p != '/'; p++) if(*p >= 'a' && *p <= 'f') *p -= 32;
  } else {
    DIR *d = opendir(PROFILE_DIR);
    time_t best = 0;
    struct dirent *e;
    while(d && (e = readdir(d))) {
      char p[PATH_MAX];
      struct stat st;
      if(strncmp(e->d_name, "0x", 2) || strlen(e->d_name) != 10) continue;
      snprintf(p, sizeof(p), PROFILE_DIR "/%s/avatar.png", e->d_name);
      if(!stat(p, &st) && S_ISREG(st.st_mode) && st.st_mtime >= best) { best = st.st_mtime; snprintf(path, sizeof(path), "%s", p); }
    }
    if(d) closedir(d);
  }
  struct stat st;
  if(!path[0] || stat(path, &st) || !S_ISREG(st.st_mode)) return respond_error(req->fd, 404, "no profile picture");
  respond_file(req, path);
}

/* Format of a system sound, so the builder can prepare a matching source. */
void
api_audio(request_t *req) {
  static const uint8_t atrac9[16] = {0xd2, 0x42, 0xe1, 0x47, 0xba, 0x36, 0x8d, 0x4d,
                                     0x88, 0xfc, 0x61, 0x65, 0x4f, 0x8c, 0x83, 0x6c};
  char asset[512];
  wav_info_t w;

  get_param(req->query, "path", asset, sizeof(asset));
  if(!asset_path_valid(asset) || asset_kind(asset) != KIND_AUDIO) return respond_error(req->fd, 403, "not a system sound");
  char stock[PATH_MAX];
  stock_path(asset, stock, sizeof(stock));
  if(wav_probe(stock, &w)) return respond_error(req->fd, 422, "cannot read this sound");
  const char *codec = w.format == 1 ? "PCM" : w.format == 0xfffe && !memcmp(w.subformat, atrac9, 16) ? "ATRAC9" : "other";
  strbuf_t sb = {0};
  sb_printf(&sb, "{\"codec\":\"%s\",\"channels\":%u,\"rate\":%u,\"bits\":%u}", codec, w.channels, w.rate, w.bits);
  respond_json(req->fd, 200, &sb);
}

/* Everything the builder needs to encode a replacement texture: the stock
   header bytes (reused verbatim) and the format. */
void
api_texture(request_t *req) {
  char asset[512];
  texture_info_t t;
  uint8_t header[148];

  get_param(req->query, "path", asset, sizeof(asset));
  if(!asset_path_valid(asset) || asset_kind(asset) != KIND_TEXTURE) return respond_error(req->fd, 403, "not a system texture");
  char stock[PATH_MAX];
  stock_path(asset, stock, sizeof(stock));
  int compressed = 0;
  if(texture_info(stock, &t, header, &compressed)) return respond_error(req->fd, 422, "cannot read this texture");
  uint8_t frame[16];
  size_t frame_len = compressed ? texture_frame_head(stock, frame) : 0;

  strbuf_t sb = {0};
  sb_printf(&sb, "{\"width\":%u,\"height\":%u,\"mips\":%u,\"array\":%u,\"dxgi\":%u,\"format\":",
            t.width, t.height, t.mips, t.array, t.dxgi);
  sb_json_str(&sb, texture_format_name(&t));
  sb_printf(&sb, ",\"dataLength\":%llu,\"zstd\":%s,\"header\":\"",
            (unsigned long long)t.data_len, compressed ? "true" : "false");
  /* (by the file's content: some compressed textures have a plain .dds name) */
  sb_base64(&sb, header, t.header_len);
  SB_LIT(&sb, "\",\"frame\":\"");
  sb_base64(&sb, frame, frame_len);   /* the system file's zstd frame header: a replacement starts the same */
  SB_LIT(&sb, "\"}");
  respond_json(req->fd, 200, &sb);
}
