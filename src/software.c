/* Updates from the project's GitHub releases. See software.h.

   The rules for a release follow PS5SX2's (ps5/frontend/fe_update.cpp and its installer; GPL-3.0, swordpdf): the
   newest release that isn't a draft, its tag a version, and each file of it taken only when GitHub's record says it
   is uploaded, gives its size and SHA-256, and names it at the address GitHub gives every release's files. The file
   is then checked against that size and SHA-256 before anything is written. Nothing the client sends picks an
   address, a file or a checksum.

   The release carries this plugin as ps5-theme.elf (its tag is the plugin's version) and may carry the app as
   PS5ThemesApp-<version>.zip, its folder (PPSA97103/eboot.bin, PPSA97103/assets/...). The app's update is written
   beside its files first; once the app is closed each is put in place by a rename, eboot.bin last, with a record
   (APP_JOURNAL) that lets a cut-off update finish at the next start. The plugin's is dropped into UPDATE_DIR, where
   the running copy finds it and hands over (update.c), the same way a copy put there by hand is taken. */

#include <ctype.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "config.h"
#include "fsguard.h"
#include "http.h"
#include "https.h"
#include "log.h"
#include "media.h"
#include "platform.h"
#include "prefs.h"
#include "sha256.h"
#include "software.h"
#include "update.h"

#define RELEASE_MAX_BYTES  (1u << 20)      /* GitHub's record of a release */
#define PLUGIN_MAX         (32u << 20)
#define APP_ZIP_MAX        (64u << 20)
#define APP_UNZIPPED_MAX   (128u << 20)
#define APP_MOST_FILES     512
#define APP_CLOSE_SECONDS  90               /* for the app to close after asking for its update */
#define CHECK_EVERY        (24 * 60 * 60)

/* ---------------- GitHub's record of a release: only the fields read, each only where it belongs ---------------- */

typedef struct {
  char     name[96], state[16], digest[80], url[512];
  uint64_t size;
} asset_t;

typedef struct {
  char    tag[16];
  int     draft, prerelease;
  asset_t plugin, app;
  int     has_plugin, has_app;
  char    app_version[16];
} release_t;

typedef struct { const char *p, *end; } js_t;

static void
js_ws(js_t *j) {
  while(j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\n' || *j->p == '\r')) j->p++;
}

/* A string, into `out` when given: 0; 1 when it is one but not usable (an escape other than \" \\ \/, or too long:
   `out` is then empty); -1 when it isn't a string. */
static int
js_str(js_t *j, char *out, size_t size) {
  if(j->p >= j->end || *j->p != '"') return -1;
  j->p++;
  size_t o = 0;
  int unusable = 0;
  while(j->p < j->end && *j->p != '"') {
    unsigned char c = (unsigned char)*j->p++;
    if(c < 0x20) return -1;
    if(c == '\\') {
      if(j->p >= j->end) return -1;
      c = (unsigned char)*j->p++;
      if(c == 'u') {
        if(j->end - j->p < 4) return -1;
        for(int i = 0; i < 4; i++) if(!isxdigit((unsigned char)j->p[i])) return -1;
        j->p += 4;
        unusable = 1;
        continue;
      }
      if(c != '"' && c != '\\' && c != '/' && c != 'b' && c != 'f' && c != 'n' && c != 'r' && c != 't') return -1;
      if(c != '"' && c != '\\' && c != '/') unusable = 1;
    }
    if(out && o + 1 < size) out[o++] = (char)c;
    else if(out) unusable = 1;
  }
  if(j->p >= j->end) return -1;
  j->p++;
  if(out) out[unusable ? 0 : o] = 0;
  return unusable;
}

static int
js_skip(js_t *j, int depth) {
  js_ws(j);
  if(j->p >= j->end || depth > 32) return -1;
  char c = *j->p;
  if(c == '"') return js_str(j, NULL, 0) < 0 ? -1 : 0;
  if(c == '{' || c == '[') {
    char close = c == '{' ? '}' : ']';
    j->p++;
    js_ws(j);
    if(j->p < j->end && *j->p == close) return j->p++, 0;
    for(;;) {
      if(c == '{') {
        js_ws(j);
        if(js_str(j, NULL, 0) < 0) return -1;
        js_ws(j);
        if(j->p >= j->end || *j->p++ != ':') return -1;
      }
      if(js_skip(j, depth + 1)) return -1;
      js_ws(j);
      if(j->p >= j->end) return -1;
      if(*j->p == ',') { j->p++; continue; }
      if(*j->p++ == close) return 0;
      return -1;
    }
  }
  const char *s = j->p;
  while(j->p < j->end && (isalnum((unsigned char)*j->p) || *j->p == '+' || *j->p == '-' || *j->p == '.')) j->p++;
  return j->p > s ? 0 : -1;
}

static int
js_bool(js_t *j, int *out) {
  js_ws(j);
  if(j->end - j->p >= 4 && !memcmp(j->p, "true", 4)) return j->p += 4, *out = 1, 0;
  if(j->end - j->p >= 5 && !memcmp(j->p, "false", 5)) return j->p += 5, *out = 0, 0;
  if(j->end - j->p >= 4 && !memcmp(j->p, "null", 4)) return j->p += 4, *out = 0, 0;
  return -1;
}

static int
js_u64(js_t *j, uint64_t *out) {
  js_ws(j);
  const char *s = j->p;
  uint64_t v = 0;
  while(j->p < j->end && *j->p >= '0' && *j->p <= '9') {
    if(v > (UINT64_MAX - 9) / 10) return -1;
    v = v * 10 + (uint64_t)(*j->p++ - '0');
  }
  if(j->p == s) return js_skip(j, 0) ? -1 : (*out = 0, 0);   /* (null, or a number that isn't a count: 0) */
  *out = v;
  return 0;
}

/* Each key of an object in turn: fn reads (or skips) its value. */
static int
js_object(js_t *j, int (*fn)(js_t *j, const char *key, void *ctx), void *ctx) {
  js_ws(j);
  if(j->p >= j->end || *j->p++ != '{') return -1;
  js_ws(j);
  if(j->p < j->end && *j->p == '}') return j->p++, 0;
  for(;;) {
    char key[32];
    js_ws(j);
    if(js_str(j, key, sizeof(key)) < 0) return -1;
    js_ws(j);
    if(j->p >= j->end || *j->p++ != ':') return -1;
    js_ws(j);
    if(fn(j, key, ctx)) return -1;
    js_ws(j);
    if(j->p >= j->end) return -1;
    if(*j->p == ',') { j->p++; continue; }
    if(*j->p++ == '}') return 0;
    return -1;
  }
}

static int
asset_field(js_t *j, const char *key, void *ctx) {
  asset_t *a = ctx;
  if(!strcmp(key, "name")) return js_str(j, a->name, sizeof(a->name)) < 0 ? -1 : 0;
  if(!strcmp(key, "state")) return js_str(j, a->state, sizeof(a->state)) < 0 ? -1 : 0;
  if(!strcmp(key, "digest")) return *j->p == '"' ? (js_str(j, a->digest, sizeof(a->digest)) < 0 ? -1 : 0) : js_skip(j, 1);
  if(!strcmp(key, "browser_download_url")) return js_str(j, a->url, sizeof(a->url)) < 0 ? -1 : 0;
  if(!strcmp(key, "size")) return js_u64(j, &a->size);
  return js_skip(j, 1);
}

/* An app version, "1.3": major * 1000 + minor, or -1. */
static int
app_value(const char *v) {
  int major = 0, minor = 0, n = 0;
  if(!v || sscanf(v, "%3d.%3d%n", &major, &minor, &n) != 2 || v[n] || major < 0 || minor < 0 || !isdigit((unsigned char)v[0]) ||
     strspn(v, "0123456789.") != strlen(v)) return -1;
  return major * 1000 + minor;
}

static void
take_asset(release_t *r, const asset_t *a) {
  static const char app_prefix[] = "PS5ThemesApp-";
  size_t n = strlen(a->name);
  if(!strcmp(a->name, "ps5-theme.elf") && !r->has_plugin) {
    r->plugin = *a;
    r->has_plugin = 1;
  } else if(!r->has_app && n > sizeof(app_prefix) + 3 && !strncmp(a->name, app_prefix, sizeof(app_prefix) - 1) &&
            !strcmp(a->name + n - 4, ".zip") && n - 4 - (sizeof(app_prefix) - 1) < sizeof(r->app_version)) {
    snprintf(r->app_version, sizeof(r->app_version), "%.*s", (int)(n - 4 - (sizeof(app_prefix) - 1)),
             a->name + sizeof(app_prefix) - 1);
    if(app_value(r->app_version) < 0) return;
    r->app = *a;
    r->has_app = 1;
  }
}

static int
release_field(js_t *j, const char *key, void *ctx) {
  release_t *r = ctx;
  if(!strcmp(key, "tag_name")) return js_str(j, r->tag, sizeof(r->tag)) < 0 ? -1 : 0;
  if(!strcmp(key, "draft")) return js_bool(j, &r->draft);
  if(!strcmp(key, "prerelease")) return js_bool(j, &r->prerelease);
  if(strcmp(key, "assets")) return js_skip(j, 1);
  if(j->p >= j->end || *j->p++ != '[') return -1;
  js_ws(j);
  if(j->p < j->end && *j->p == ']') return j->p++, 0;
  for(int count = 0;; count++) {
    asset_t a;
    memset(&a, 0, sizeof(a));
    if(count > 100 || js_object(j, asset_field, &a)) return -1;
    take_asset(r, &a);
    js_ws(j);
    if(j->p >= j->end) return -1;
    if(*j->p == ',') { j->p++; js_ws(j); continue; }
    if(*j->p++ == ']') return 0;
    return -1;
  }
}

static const char *
download_prefix(void) {
#ifdef TEST_HOOKS
  if(getenv("PS5THEME_TEST_DOWNLOADS")) return getenv("PS5THEME_TEST_DOWNLOADS");
#endif
  return "https://github.com/" RELEASES_REPO "/releases/download/";
}

/* Whether an asset may be taken: uploaded, of a size from `least` to `most`, a SHA-256 given, at the address GitHub
   gives this release's files. */
static int
asset_ok(const release_t *r, const asset_t *a, uint64_t least, uint64_t most) {
  char url[sizeof(a->url) + 1];
  if(strcmp(a->state, "uploaded") || a->size < least || a->size > most) return 0;
  if(strncmp(a->digest, "sha256:", 7) || strlen(a->digest) != 7 + 64 || strspn(a->digest + 7, "0123456789abcdef") != 64) return 0;
  int n = snprintf(url, sizeof(url), "%s%s/%s", download_prefix(), r->tag, a->name);
  return n > 0 && n < (int)sizeof(url) && !strcmp(url, a->url);
}

/* GitHub's record of the newest release read into *r: 0, or -1 with `why`. The plugin's file is required; the app's
   is dropped when it doesn't pass. */
static int
read_release(const char *json, size_t len, release_t *r, char *why, size_t whylen) {
  js_t j = { json, json + len };
  memset(r, 0, sizeof(*r));
  if(js_object(&j, release_field, r)) return snprintf(why, whylen, "GitHub's answer couldn't be read"), -1;
  if(r->tag[0] != 'v' || strlen(r->tag) != 5 || version_value(r->tag + 1) < 0) {
    return snprintf(why, whylen, "the newest release isn't named as a version"), -1;
  }
  if(r->draft || r->prerelease) return snprintf(why, whylen, "the newest release isn't finished"), -1;
  if(!r->has_plugin || !asset_ok(r, &r->plugin, 1024, PLUGIN_MAX)) {
    return snprintf(why, whylen, "the newest release has no usable ps5-theme.elf"), -1;
  }
  if(r->has_app && !asset_ok(r, &r->app, 1024, APP_ZIP_MAX)) r->has_app = 0;
  return 0;
}

/* ---------------- the app's zip ---------------- */

typedef struct {
  char     rel[208];
  uint32_t crc, csize, usize, data;
  uint16_t method;
} zent_t;

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* The files of the app in the zip: eboot.bin and those under assets/ (its folders, sce_sys and sce_module are left
   as installed). eboot.bin comes last. The count, or -1 with `why`. */
static int
zip_files(const uint8_t *z, size_t n, zent_t *e, char *why, size_t whylen) {
  static const char top[] = APP_TITLE_ID "/";
  if(n < 22) return snprintf(why, whylen, "the app's download isn't a zip"), -1;
  size_t at = n - 22, stop = n - 22 > 65535 ? n - 22 - 65535 : 0;
  while(le32(z + at) != 0x06054b50) {
    if(at == stop) return snprintf(why, whylen, "the app's download isn't a zip"), -1;
    at--;
  }
  uint16_t here = le16(z + at + 8), total = le16(z + at + 10);
  uint32_t cdsize = le32(z + at + 12), cdoff = le32(z + at + 16);
  if(le16(z + at + 4) || le16(z + at + 6) || here != total || cdoff > at || cdsize > at - cdoff) {
    return snprintf(why, whylen, "the app's zip is of a kind this can't read"), -1;
  }
  size_t p = cdoff, end = (size_t)cdoff + cdsize;
  uint64_t unzipped = 0;
  int count = 0, eboot = -1;
  for(unsigned t = 0; t < total; t++) {
    if(end - p < 46 || le32(z + p) != 0x02014b50) return snprintf(why, whylen, "the app's zip is damaged"), -1;
    uint16_t flags = le16(z + p + 8), method = le16(z + p + 10), nl = le16(z + p + 28);
    uint32_t crc = le32(z + p + 16), cs = le32(z + p + 20), us = le32(z + p + 24), lo = le32(z + p + 42);
    size_t whole = 46u + nl + le16(z + p + 30) + le16(z + p + 32);
    if(end - p < whole) return snprintf(why, whylen, "the app's zip is damaged"), -1;
    const char *name = (const char *)z + p + 46;
    p += whole;
    if(nl < sizeof(top) - 1 || memcmp(name, top, sizeof(top) - 1) || memchr(name, 0, nl)) {
      return snprintf(why, whylen, "the zip isn't Themes App's folder"), -1;
    }
    size_t rl = nl - (sizeof(top) - 1);
    if(rl >= sizeof(e->rel)) return snprintf(why, whylen, "a name in the app's zip is too long"), -1;
    char rel[sizeof(e->rel)];
    memcpy(rel, name + sizeof(top) - 1, rl);
    rel[rl] = 0;
    if(!rl || rel[rl - 1] == '/' || !strncmp(rel, "sce_sys/", 8) || !strncmp(rel, "sce_module/", 11)) continue;
    if((flags & 1) || (method != 0 && method != 8) || cs == 0xffffffffu || us == 0xffffffffu || lo == 0xffffffffu) {
      return snprintf(why, whylen, "the app's zip is of a kind this can't read"), -1;
    }
    if(lo > n - 30 || le32(z + lo) != 0x04034b50) return snprintf(why, whylen, "the app's zip is damaged"), -1;
    size_t data = (size_t)lo + 30 + le16(z + lo + 26) + le16(z + lo + 28);
    if(data > n || cs > n - data || (method == 0 && cs != us)) return snprintf(why, whylen, "the app's zip is damaged"), -1;
    if(count == APP_MOST_FILES || (unzipped += us) > APP_UNZIPPED_MAX) {
      return snprintf(why, whylen, "the app's zip is larger than an app"), -1;
    }
    for(int i = 0; i < count; i++) {
      if(!strcmp(e[i].rel, rel)) return snprintf(why, whylen, "the app's zip has a file twice"), -1;
    }
    if(!strcmp(rel, "eboot.bin")) eboot = count;
    memcpy(e[count].rel, rel, rl + 1);
    e[count].crc = crc;
    e[count].csize = cs;
    e[count].usize = us;
    e[count].data = (uint32_t)data;
    e[count].method = method;
    count++;
  }
  if(eboot < 0) return snprintf(why, whylen, "the app's zip has no eboot.bin"), -1;
  zent_t last = e[eboot];
  memmove(e + eboot, e + eboot + 1, sizeof(*e) * (size_t)(count - eboot - 1));
  e[count - 1] = last;
  return count;
}

/* One file of the zip, checked against its CRC-32: malloc'd, or NULL. */
static uint8_t *
zip_read(const uint8_t *z, const zent_t *e) {
  uint8_t *out = malloc(e->usize ? e->usize : 1);
  if(!out) return NULL;
  size_t used;
  if(e->method == 0) memcpy(out, z + e->data, e->usize);
  else if(inflate_raw(z + e->data, e->csize, &used, out, e->usize, 32768) != (long)e->usize) goto bad;
  if(crc32_update(0, out, e->usize) == e->crc) return out;
bad:
  free(out);
  return NULL;
}

/* ---------------- what it knows, and the one worker ---------------- */

enum { S_IDLE, S_CHECKING, S_CURRENT, S_AVAILABLE, S_FAILED, S_DOWNLOADING, S_WAITING, S_INSTALLING, S_DONE };
static const char *const state_names[] = { "idle", "checking", "current", "available", "failed", "downloading",
                                           "waiting", "installing", "done" };

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
  int       state, busy, known;   /* known: rel holds the newest release read */
  release_t rel;
  char      error[200], doing[8], app_target[16];
  uint64_t  done, total;
  long long checked;
} sw;

static long long
last_check(void) {
  long long t = 0;
  FILE *f = fopen(SOFTWARE_FILE, "r");
  if(f) {
    if(fscanf(f, "%lld", &t) != 1) t = 0;
    fclose(f);
  }
  return t;
}

static void
finish(int state, const char *error) {
  pthread_mutex_lock(&lock);
  sw.state = state;
  sw.busy = 0;
  sw.doing[0] = 0;
  snprintf(sw.error, sizeof(sw.error), "%s", error ? error : "");
  pthread_mutex_unlock(&lock);
}

static int
progress(void *ctx, uint64_t done, uint64_t total) {
  (void)ctx;
  pthread_mutex_lock(&lock);
  sw.done = done;
  sw.total = total;
  pthread_mutex_unlock(&lock);
  return plat_shell_closing();   /* (rest mode, a restart or turning off: stopped, and tried again later) */
}

/* A file of the release, checked against GitHub's size and SHA-256: malloc'd, or NULL with `why`. */
static uint8_t *
fetch(const asset_t *a, const char *doing, char *why, size_t whylen) {
  pthread_mutex_lock(&lock);
  snprintf(sw.doing, sizeof(sw.doing), "%s", doing);
  sw.done = 0;
  sw.total = a->size;
  pthread_mutex_unlock(&lock);
  char *body = NULL, err[160];
  size_t len = 0;
  int status = https_get(a->url, "application/octet-stream", (size_t)a->size, &body, &len, progress, NULL, err, sizeof(err));
  if(status != 200) {
    if(status > 0) snprintf(why, whylen, "GitHub answered %d for %s", status, a->name);
    else snprintf(why, whylen, "%s couldn't be downloaded: %s", a->name, err);
    free(body);
    return NULL;
  }
  uint8_t sum[32];
  char hex[65];
  sha256(body, len, sum);
  for(int i = 0; i < 32; i++) snprintf(hex + i * 2, 3, "%02x", sum[i]);
  if(len != a->size || strcmp(hex, a->digest + 7)) {
    snprintf(why, whylen, "%s didn't download as GitHub lists it", a->name);
    free(body);
    return NULL;
  }
  return (uint8_t *)body;
}

static void *
check_worker(void *arg) {
  (void)arg;
  char url[256], err[160], why[200];
#ifdef TEST_HOOKS
  if(getenv("PS5THEME_TEST_RELEASES")) snprintf(url, sizeof(url), "%s", getenv("PS5THEME_TEST_RELEASES"));
  else
#endif
  snprintf(url, sizeof(url), "https://api.github.com/repos/%s/releases/latest", RELEASES_REPO);
  char *body = NULL;
  size_t len = 0;
  int status = https_get(url, "application/vnd.github+json", RELEASE_MAX_BYTES, &body, &len, NULL, NULL, err, sizeof(err));
  release_t r;
  if(status == 200 && !read_release(body, len, &r, why, sizeof(why))) {
    char text[32];
    long long now = (long long)time(NULL);
    int n = snprintf(text, sizeof(text), "%lld\n", now);
    if(fs_write_file(SOFTWARE_FILE, text, (size_t)n)) log_err("software: couldn't keep the time of this look");
    int newer = version_value(r.tag + 1) > my_version();
    pthread_mutex_lock(&lock);
    sw.rel = r;
    sw.known = 1;
    sw.checked = now;
    pthread_mutex_unlock(&lock);
    log_msg("software: the newest release is %s%s%s", r.tag, r.has_app ? ", with the app " : "", r.has_app ? r.app_version : "");
    finish(newer || r.has_app ? S_AVAILABLE : S_CURRENT, NULL);   /* (whether the app is newer, the app asks) */
  } else {
    if(status == 200) (void)0;   /* (read_release said why) */
    else if(status == 404) snprintf(why, sizeof(why), "there is no release on GitHub yet");
    else if(status == 403 || status == 429) snprintf(why, sizeof(why), "GitHub is turning away requests from this network for now: try again in an hour");
    else if(status > 0) snprintf(why, sizeof(why), "GitHub answered %d", status);
    else snprintf(why, sizeof(why), "%s", err);
    log_err("software: couldn't look for an update: %s", why);
    finish(S_FAILED, why);
  }
  free(body);
  return NULL;
}

/* Whether Themes App is open: 1 (its folder, where its app0 view comes from, in `from`), 0 closed. */
static int
app_open(char *from, size_t size) {
#ifdef TEST_HOOKS
  if(getenv("PS5THEME_TEST_APP_OPEN")) {
    int open = !access("/tmp/ps5-theme-app-open", F_OK);
    if(open && from) snprintf(from, size, "%s", getenv("PS5THEME_TEST_APP_OPEN"));
    return open;
  }
#endif
  static const char prefix[] = "/mnt/sandbox/" APP_TITLE_ID "_";
  plat_view_t *v = malloc(sizeof(*v) * PLAT_MAX_VIEWS);
  if(!v) return 0;
  int n = plat_list_views(v, PLAT_MAX_VIEWS), open = 0;
  for(int i = 0; i < n && !open; i++) {
    if(strncmp(v[i].on, prefix, sizeof(prefix) - 1) || !plat_is_app0(v[i].on + sizeof(prefix) - 1)) continue;
    open = 1;
    if(from) snprintf(from, size, "%s", v[i].from);
  }
  free(v);
  return open;
}

/* The record of an app update: its phase ("stage": files being written beside the old; "commit": all written, being
   put in place), then each file, eboot.bin last. */
static int
journal(const char *phase, const zent_t *e, int count) {
  strbuf_t sb = {0};
  sb_printf(&sb, "%s\n", phase);
  for(int i = 0; i < count; i++) sb_printf(&sb, "%s\n", e[i].rel);
  int rc = sb.data ? fs_write_file(APP_JOURNAL, sb.data, sb.len) : -1;
  free(sb.data);
  return rc;
}

static void
discard_all(const zent_t *e, int count) {
  for(int i = 0; i < count; i++) fs_app_discard(e[i].rel);
  fs_unlink(APP_JOURNAL);
}

/* The app's update: 0, or -1 with `why`. */
static int
install_app(const release_t *r, char *why, size_t whylen) {
  toast("Updating Themes App", "Downloading %s. Keep the console on.", r->app_version);
  uint8_t *zip = fetch(&r->app, "app", why, whylen);
  if(!zip) return -1;
  zent_t *e = malloc(sizeof(*e) * APP_MOST_FILES);
  int count = e ? zip_files(zip, (size_t)r->app.size, e, why, whylen) : -1;
  if(!e) snprintf(why, whylen, "out of memory");
  int rc = count > 0 ? 0 : -1;
  pthread_mutex_lock(&lock);
  sw.state = S_INSTALLING;
  pthread_mutex_unlock(&lock);
  if(!rc && journal("stage", e, count)) rc = -1, snprintf(why, whylen, "the console's storage couldn't be written");
  for(int i = 0; !rc && i < count; i++) {
    uint8_t *data = zip_read(zip, &e[i]);
    if(!data) rc = -1, snprintf(why, whylen, "the app's zip is damaged (%s)", e[i].rel);
    else if(fs_app_stage(e[i].rel, data, e[i].usize)) rc = -1, snprintf(why, whylen, "%s couldn't be written", e[i].rel);
    free(data);
  }
  free(zip);
  if(rc) {
    if(count > 0) discard_all(e, count);
    free(e);
    return -1;
  }
  /* Put in place once the app is closed (it closes itself after asking). */
  pthread_mutex_lock(&lock);
  sw.state = S_WAITING;
  pthread_mutex_unlock(&lock);
  int waited = 0;
  while(app_open(NULL, 0) && waited < APP_CLOSE_SECONDS && !plat_shell_closing()) {
    sleep(1);
    waited++;
  }
  if(waited >= APP_CLOSE_SECONDS || plat_shell_closing()) {
    snprintf(why, whylen, waited >= APP_CLOSE_SECONDS ? "Themes App stayed open: close it, then install again" : "the console began to rest");
    discard_all(e, count);
    free(e);
    return -1;
  }
  pthread_mutex_lock(&lock);
  sw.state = S_INSTALLING;
  pthread_mutex_unlock(&lock);
  if(journal("commit", e, count)) {
    snprintf(why, whylen, "the console's storage couldn't be written");
    discard_all(e, count);
    free(e);
    return -1;
  }
  for(int i = 0; i < count; i++) {
    if(fs_app_commit(e[i].rel)) {
      snprintf(why, whylen, "%s couldn't be put in place: restarting the console finishes it", e[i].rel);
      log_err("software: %s", why);
      free(e);
      return -1;   /* (the record stays: the next start finishes it) */
    }
  }
  fs_unlink(APP_JOURNAL);
  free(e);
  log_msg("software: Themes App is now %s", r->app_version);
  toast("Themes App updated", "%s is ready. Open it from the home screen.", r->app_version);
  return 0;
}

static int
install_plugin(const release_t *r, char *why, size_t whylen) {
  uint8_t *elf = fetch(&r->plugin, "plugin", why, whylen);
  if(!elf) return -1;
  int rc = -1;
  pthread_mutex_lock(&lock);
  sw.state = S_INSTALLING;
  pthread_mutex_unlock(&lock);
  if(update_elf_version(elf, (size_t)r->plugin.size) != version_value(r->tag + 1)) {
    snprintf(why, whylen, "ps5-theme.elf of %s isn't PS5 Themes %s", r->tag, r->tag + 1);
  } else if(fs_mkdirs(UPDATE_DIR) || fs_write_file(UPDATE_DIR "/ps5-theme.elf", elf, (size_t)r->plugin.size)) {
    snprintf(why, whylen, "the console's storage couldn't be written");
  } else {
    log_msg("software: PS5 Themes %s downloaded; the running copy hands over to it", r->tag + 1);
    rc = 0;
  }
  free(elf);
  return rc;
}

static void *
install_worker(void *arg) {
  (void)arg;
  char why[200] = "";
  pthread_mutex_lock(&lock);
  release_t r = sw.rel;
  int app = sw.app_target[0] != 0;
  pthread_mutex_unlock(&lock);
  int plugin = version_value(r.tag + 1) > my_version();
  int rc = app ? install_app(&r, why, sizeof(why)) : 0;
  if(!rc && plugin) rc = install_plugin(&r, why, sizeof(why));   /* (last: it ends this copy) */
  if(rc) {
    log_err("software: the update didn't finish: %s", why);
    if(app) notify("Themes App couldn't be updated: %s", why);
  }
  finish(rc ? S_FAILED : S_DONE, rc ? why : NULL);
  return NULL;
}

static int
start(void *(*fn)(void *), int state) {
  pthread_attr_t attr;
  pthread_t t;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 512 * 1024);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  sw.busy = 1;
  sw.state = state;
  sw.error[0] = 0;
  sw.done = sw.total = 0;
  int rc = pthread_create(&t, &attr, fn, NULL);
  pthread_attr_destroy(&attr);
  if(rc) sw.busy = 0, sw.state = S_FAILED;
  return rc ? -1 : 0;
}

int
software_check(int automatic, char *why, size_t whylen) {
  if(automatic) {
    long long now = (long long)time(NULL), last = last_check();
    if(!pref_on("updates") || (last <= now && now - last < CHECK_EVERY)) return 0;
  }
  pthread_mutex_lock(&lock);
  int rc = 0;
  if(sw.busy) snprintf(why, whylen, "it is busy with an update"), rc = sw.state == S_CHECKING ? 0 : -1;
  else if(start(check_worker, S_CHECKING)) snprintf(why, whylen, "couldn't start looking"), rc = -1;
  pthread_mutex_unlock(&lock);
  return rc;
}

int
software_install(const char *app, char *why, size_t whylen) {
  char from[512] = "";
  int app_now = app[0] ? app_value(app) : -1;
  if(app[0] && app_now < 0) return snprintf(why, whylen, "app must be a version, like 1.3"), -1;
  int open = app[0] ? app_open(from, sizeof(from)) : 0;
  pthread_mutex_lock(&lock);
  int rc = -1;
  int app_newer = sw.known && sw.rel.has_app && app_now >= 0 && app_value(sw.rel.app_version) > app_now;
  int plugin_newer = sw.known && version_value(sw.rel.tag + 1) > my_version();
  if(sw.busy) snprintf(why, whylen, "it is busy with an update");
  else if(!sw.known) snprintf(why, whylen, "look for an update first");
  else if(!app_newer && !plugin_newer) snprintf(why, whylen, "nothing newer to install");
  else if(app_newer && !open) snprintf(why, whylen, "Themes App asks for its own update while it is open");
  else if(app_newer && strcmp(from, APP_FOLDER)) {
    snprintf(why, whylen, "this Themes App runs from %s: it updates itself only from " APP_FOLDER, from);
  } else {
    snprintf(sw.app_target, sizeof(sw.app_target), "%s", app_newer ? sw.rel.app_version : "");
    rc = start(install_worker, S_DOWNLOADING);
    if(rc) snprintf(why, whylen, "couldn't start the update");
  }
  pthread_mutex_unlock(&lock);
  return rc;
}

void
software_status(strbuf_t *sb, const char *app) {
  int app_now = app && app[0] ? app_value(app) : -1;
  pthread_mutex_lock(&lock);
  int plugin_newer = sw.known && version_value(sw.rel.tag + 1) > my_version();
  int app_newer = sw.known && sw.rel.has_app && app_now >= 0 && app_value(sw.rel.app_version) > app_now;
  int state = sw.state;
  if(state == S_AVAILABLE && !plugin_newer && !app_newer) state = S_CURRENT;
  sb_printf(sb, "{\"running\":\"%d.%02d\",\"state\":\"%s\",\"busy\":%s,\"checked\":%lld,\"automatic\":%s,",
            my_version() / 100, my_version() % 100, state_names[state], sw.busy ? "true" : "false", sw.checked ? sw.checked : last_check(),
            pref_on("updates") ? "true" : "false");
  if(sw.known) {
    sb_printf(sb, "\"latest\":\"%s\",\"plugin_newer\":%s,\"plugin_bytes\":%llu,", sw.rel.tag + 1,
              plugin_newer ? "true" : "false", (unsigned long long)sw.rel.plugin.size);
  } else {
    SB_LIT(sb, "\"latest\":null,\"plugin_newer\":false,");
  }
  if(sw.known && sw.rel.has_app) {
    sb_printf(sb, "\"app_latest\":\"%s\",\"app_newer\":%s,\"app_bytes\":%llu,", sw.rel.app_version,
              app_newer ? "true" : "false", (unsigned long long)sw.rel.app.size);
  } else {
    SB_LIT(sb, "\"app_latest\":null,\"app_newer\":false,");
  }
  SB_LIT(sb, "\"downloading\":");
  if(sw.doing[0]) sb_json_str(sb, sw.doing);
  else SB_LIT(sb, "null");
  sb_printf(sb, ",\"done\":%llu,\"total\":%llu,\"error\":", (unsigned long long)sw.done, (unsigned long long)sw.total);
  if(sw.error[0]) sb_json_str(sb, sw.error);
  else SB_LIT(sb, "null");
  SB_LIT(sb, "}");
  pthread_mutex_unlock(&lock);
}

void
software_resume(void) {
  FILE *f = fopen(APP_JOURNAL, "r");
  if(!f) return;
  char line[256], phase[16] = "";
  int done = 0, failed = 0, first = 1;
  while(fgets(line, sizeof(line), f)) {
    line[strcspn(line, "\r\n")] = 0;
    if(first) {
      snprintf(phase, sizeof(phase), "%s", line);
      first = 0;
      continue;
    }
    if(!line[0]) continue;
    int rc = !strcmp(phase, "commit") ? fs_app_commit(line) : fs_app_discard(line);
    if(rc) failed++;
    else done++;
  }
  fclose(f);
  if(!strcmp(phase, "commit")) log_msg("software: finished putting Themes App's update in place (%d file(s), %d failed)", done, failed);
  else log_msg("software: removed a Themes App update that was cut off before it was complete (%d file(s))", done);
  if(!failed) fs_unlink(APP_JOURNAL);
}
