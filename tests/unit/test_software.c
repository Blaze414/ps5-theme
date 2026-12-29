#define APP_CLOSE_SECONDS 2
#include "../../src/software.c"

#include "unit.h"

#define HEX "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
static char why[300];

static void
versions(void) {
  static const struct { const char *v; int n; } all[] = { { "1.3", 1003 }, { "0.0", 0 }, { "999.999", 999999 }, { "1.10", 1010 }, { "1", -1 }, { "", -1 }, { "1.", -1 }, { ".1", -1 }, { "1.2.3", -1 }, { "1.2 ", -1 }, { " 1.2", -1 }, { "+1.2", -1 }, { "-1.2", -1 }, { "1.-2", -1 }, { "1000.1", -1 }, { "1.x", -1 } };
  for(size_t i = 0; i < sizeof(all) / sizeof(*all); i++) CHECK_INT(app_value(all[i].v), all[i].n);
  CHECK_INT(app_value(NULL), -1);
  char v[6];
  CHECK_INT(versioned("Themes-App-1.10-install.zip", "Themes-App-", "-install.zip", v, sizeof(v)), 1); CHECK_STR(v, "1.10");
  static const char *const no[] = { "Themes-App--install.zip", "Themes-App-install.zip", "Themes-App-1.x-install.zip", "Themes-App-100.100-install.zip", "x", "", "themes-App-1.1-install.zip", "Themes-App-1.1-install.zipx" };
  for(int i = 0; i < 8; i++) CHECK_INT(versioned(no[i], "Themes-App-", "-install.zip", v, sizeof(v)), 0);
}

static int skips(const char *s) { js_t j = { s, s + strlen(s) }; return js_skip(&j, 0) == 0 && j.p == j.end; }
static void
json(void) {
  static const char *const good[] = { "1", "-1.5e+3", "true", "null", "\"\"", "\"a\\\"b\\u00e9\\n\"", "[]", "{}", "[1,[2,{\"a\":[]}],\"x\"]", " { \"a\" : 1 , \"b\" : [ ] }" };
  static const char *const bad[] = { "", " ", "\"", "\"\\", "\"\\x\"", "\"\\u12\"", "\"\\u12g4\"", "\"a\nb\"", "[", "[1", "[1,", "[1,]", "[1 2]", "{", "{\"a\"", "{\"a\":", "{\"a\":1", "{\"a\":1,}", "{a:1}", "{1:1}", "]", "*" };
  for(size_t i = 0; i < sizeof(good) / sizeof(*good); i++) { if(!skips(good[i])) printf("  %s\n", good[i]); CHECK(skips(good[i])); }
  for(size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) { if(skips(bad[i])) printf("  %s\n", bad[i]); CHECK(!skips(bad[i])); }
  char deep[100]; for(int n = 30; n < 36; n++) { memset(deep, '[', (size_t)n); memset(deep + n, ']', (size_t)n); deep[2 * n] = 0; CHECK_INT(skips(deep), n <= 33); }
  char o[4];
  js_t j = { "\"abc\"", NULL }; j.end = j.p + 5; CHECK_INT(js_str(&j, o, sizeof(o)), 0); CHECK_STR(o, "abc");
  j.p = "\"abcd\""; j.end = j.p + 6; CHECK_INT(js_str(&j, o, sizeof(o)), 1); CHECK_STR(o, "");      /* too long: none, never cut */
  j.p = "\"\\n\""; j.end = j.p + 4; CHECK_INT(js_str(&j, o, sizeof(o)), 1); CHECK_STR(o, "");
  uint64_t u; int b;
  static const struct { const char *s; int rc; uint64_t v; } n[] = { { "0", 0, 0 }, { "18446744073709551", 0, 18446744073709551ull }, { "99999999999999999999999", -1, 0 }, { "null", 0, 0 }, { "-5", 0, 0 }, { "", -1, 0 }, { "\"", -1, 0 } };
  for(int i = 0; i < 7; i++) { j.p = n[i].s; j.end = j.p + strlen(j.p); u = 0; CHECK_INT(js_u64(&j, &u), n[i].rc); if(!n[i].rc) CHECK(u == n[i].v); }
  j.p = "tru"; j.end = j.p + 3; CHECK_INT(js_bool(&j, &b), -1); j.p = "false"; j.end = j.p + 5; b = 1; CHECK_INT(js_bool(&j, &b), 0); CHECK_INT(b, 0);
}

static char rec[4000];
static const char *
record(const char *tag, const char *flags, const char *plugin, const char *more) {
  snprintf(rec, sizeof(rec), "{\"x\":[1],\"tag_name\":\"%s\",%s\"assets\":[%s%s]}", tag, flags, plugin, more);
  return rec;
}
static const char *
file(const char *name, const char *state, const char *size, const char *digest, const char *url) {
  static char o[4][600]; static int k; char *s = o[k++ % 4];
  snprintf(s, 600, "{\"name\":\"%s\",\"state\":\"%s\",\"size\":%s,\"digest\":%s,\"browser_download_url\":\"%s\"}", name, state, size, digest, url);
  return s;
}
#define AT "https://github.com/" RELEASES_REPO "/releases/download/v9.10/"
static int reads(const char *s, release_t *r) { why[0] = 0; int rc = read_release(s, strlen(s), r, why, sizeof(why)); if(rc) CHECK(why[0]); return rc; }
static void
releases(void) {
  release_t r;
  const char *D = "\"sha256:" HEX "\"", *good = file("ps5-theme.elf", "uploaded", "5000", D, AT "ps5-theme.elf");
  char keep[600]; snprintf(keep, sizeof(keep), "%s", good); good = keep;
  CHECK_INT(reads(record("v9.10", "\"draft\":false,\"prerelease\":false,", good, ""), &r), 0); CHECK(!strcmp(r.tag, "v9.10") && r.plugin.size == 5000 && !r.has_app && !r.has_full);
  char app[700]; snprintf(app, sizeof(app), ",%s", file("PS5ThemesApp-1.20.zip", "uploaded", "5000", D, AT "PS5ThemesApp-1.20.zip"));
  CHECK_INT(reads(record("v9.10", "", good, app), &r), 0); CHECK(r.has_app && !strcmp(r.app_version, "1.20"));
  snprintf(app, sizeof(app), ",%s", file("PS5ThemesApp-1.20.zip", "uploaded", "5000", D, "https://evil.example/PS5ThemesApp-1.20.zip")); CHECK_INT(reads(record("v9.10", "", good, app), &r), 0); CHECK(!r.has_app);
  static const char *const tags[] = { "", "v", "9.10", "v9.1", "v9.100", "vx.yz", "v 9.1", "v9.1\\n", "latest" };
  for(int i = 0; i < 9; i++) CHECK_INT(reads(record(tags[i], "", good, ""), &r), -1);
  CHECK_INT(reads(record("v9.10", "\"draft\":true,", good, ""), &r), -1); CHECK_INT(reads(record("v9.10", "\"prerelease\":true,", good, ""), &r), -1); CHECK_INT(reads(record("v9.10", "\"draft\":1,", good, ""), &r), -1);
  struct { const char *name, *state, *size, *digest, *url; } bad[] = { { "ps5-theme.elf", "new", "5000", D, AT "ps5-theme.elf" }, { "ps5-theme.elf", "uploaded", "10", D, AT "ps5-theme.elf" }, { "ps5-theme.elf", "uploaded", "0", D, AT "ps5-theme.elf" }, { "ps5-theme.elf", "uploaded", "999999999999", D, AT "ps5-theme.elf" }, { "ps5-theme.elf", "uploaded", "5000", "null", AT "ps5-theme.elf" },
    { "ps5-theme.elf", "uploaded", "5000", "\"sha256:abc\"", AT "ps5-theme.elf" }, { "ps5-theme.elf", "uploaded", "5000", "\"sha1:" HEX "\"", AT "ps5-theme.elf" }, { "ps5-theme.elf", "uploaded", "5000", D, AT "ps5-theme.elf?x" }, { "ps5-theme.elf", "uploaded", "5000", D, "http://github.com/a" }, { "other.elf", "uploaded", "5000", D, AT "other.elf" } };
  for(int i = 0; i < 10; i++) CHECK_INT(reads(record("v9.10", "", file(bad[i].name, bad[i].state, bad[i].size, bad[i].digest, bad[i].url), ""), &r), -1);
  record("v9.10", "", good, app); size_t n = strlen(rec);
  for(size_t k = 0; k < n; k++) { char *c = malloc(k + 1); memcpy(c, rec, k); CHECK_INT(read_release(c, k, &r, why, sizeof(why)), -1); free(c); }   /* cut short anywhere */
  static const char *const odd[] = { "", "null", "[]", "{}", "{\"assets\":{}}", "{\"tag_name\":5}", "{\"assets\":[1]}", "{\"assets\":[" };
  for(int i = 0; i < 8; i++) CHECK_INT(reads(odd[i], &r), -1);
  char *many = malloc(20000); int at = sprintf(many, "{\"tag_name\":\"v9.10\",\"assets\":[%s", good); for(int i = 0; i < 101; i++) at += sprintf(many + at, ",{}"); sprintf(many + at, "]}"); CHECK_INT(reads(many, &r), -1); free(many);
}

/* The app's zip, made by Python, and one thing wrong with it at a time. */
static int zip(const char *files, int full, zent_t *e, uint8_t **z, size_t *n) {
  char cmd[2000];
  snprintf(cmd, sizeof(cmd), "python3 -c \"import zipfile,sys\nz=zipfile.ZipFile('/tmp/u.zip','w')\nfor n,m in [%s]: z.writestr(zipfile.ZipInfo(n),n.encode()*50 if n[-1:]!='/' else b'',m)\nz.close()\"", files);
  unit_run(cmd);
  *z = unit_load("/tmp/u.zip", n);
  return zip_files(*z, *n, full, e, why, sizeof(why));
}
#define P APP_TITLE_ID "/"
static void
zips(void) {
  zent_t *e = malloc(sizeof(*e) * APP_MOST_FILES);
  uint8_t *z; size_t n;
  int c = zip("('" P "',0),('" P "eboot.bin',8),('" P "assets/a.png',0),('" P "sce_sys/param.json',8),('" P "assets/b/',0)", 0, e, &z, &n);
  CHECK_INT(c, 2); CHECK_STR(e[c - 1].rel, "eboot.bin");
  for(int i = 0; i < c; i++) { uint8_t *d = zip_read(z, &e[i]); CHECK(d && e[i].usize == 50 * (strlen(e[i].rel) + sizeof(P) - 1)); free(d); e[i].crc ^= 1; CHECK(!zip_read(z, &e[i])); e[i].crc ^= 1; if(e[i].method) { e[i].usize++; CHECK(!zip_read(z, &e[i])); e[i].usize--; } }
  CHECK_INT(zip_files(z, n, 1, e, why, sizeof(why)), 3);
  int in = 0; for(size_t k = 0; k < n; k++) { uint8_t *b = malloc(k + !k); memcpy(b, z, k); in += zip_files(b, k, 1, e, why, sizeof(why)) >= 0; free(b); } CHECK_INT(in, 0);
  for(size_t k = 0; k < n; k++) for(int v = 0; v < 3; v++) { uint8_t was = z[k]; z[k] = v == 0 ? 0xff : v == 1 ? 0 : (uint8_t)(was ^ 0x80); int m = zip_files(z, n, 1, e, why, sizeof(why)); for(int i = 0; i < m; i++) free(zip_read(z, &e[i])); z[k] = was; }
  free(z);
  static const char *const bad[] = { "('" P "assets/a',0)", "('x/eboot.bin',0)", "('" P "eboot.bin',0),('" P "../a',0)", "('" P "eboot.bin',0),('" P "assets/../../a',0)", "('" P "eboot.bin',0),('" P "assets//a',0)", "('" P "eboot.bin',0),('" P "assets/.a',0)", "('" P "eboot.bin',0),('" P "assets/a b',0)", "('" P "eboot.bin',0),('" P "other',0)", "('" P "eboot.bin',0),('" P "assets/'+'a'*300,0)", "('" P "eboot.bin',0),('" P "/etc/a',0)", "" };
  for(int i = 0; i < 11; i++) { why[0] = 0; CHECK_INT(zip(bad[i], 0, e, &z, &n), -1); CHECK(why[0]); free(z); }
  CHECK_INT(zip("('" P "eboot.bin',0),('" P "assets/a',0),('" P "assets/a',0)", 0, e, &z, &n), -1); free(z);   /* one twice */
  CHECK_INT(app_name_ok("sce_sys/a", 0), 0); CHECK_INT(app_name_ok("sce_sys/a", 1), 1); CHECK_INT(app_name_ok("sce_sys/", 1), 0); CHECK_INT(app_name_ok("assets/", 1), 0); CHECK_INT(app_name_ok("", 1), 0); CHECK_INT(app_name_ok("eboot.bin/a", 1), 0);
  free(e);
}

/* An update cut off: while its files were written, they go; once all were, it is finished. */
static void
cut_off(void) {
  unit_fresh();
  unit_run("rm -rf " APP_FOLDER " && mkdir -p " APP_FOLDER "/assets && echo old > " APP_FOLDER "/eboot.bin && echo old > " APP_FOLDER "/assets/a.png");
  static zent_t e[2]; strcpy(e[0].rel, "assets/a.png"); strcpy(e[1].rel, "eboot.bin");
  for(int i = 0; i < 2; i++) CHECK_INT(fs_app_stage(e[i].rel, "new\n", 4), 0);
  CHECK_INT(journal("stage", e, 2), 0); software_resume();
  CHECK_STR(unit_get(APP_FOLDER "/eboot.bin"), "old\n"); CHECK(!unit_there(APP_JOURNAL)); unit_run("[ $(find " APP_FOLDER " -type f | wc -l) = 2 ]");
  for(int i = 0; i < 2; i++) CHECK_INT(fs_app_stage(e[i].rel, "new\n", 4), 0);
  CHECK_INT(journal("commit", e, 2), 0); CHECK_INT(fs_app_commit(e[0].rel), 0); software_resume();   /* (one was in place already) */
  CHECK_STR(unit_get(APP_FOLDER "/eboot.bin"), "new\n"); CHECK_STR(unit_get(APP_FOLDER "/assets/a.png"), "new\n"); unit_run("[ $(find " APP_FOLDER " -type f | wc -l) = 2 ]");
  software_resume(); unit_put(APP_JOURNAL, ""); software_resume(); unit_put(APP_JOURNAL, "commit\n../../../etc/passwd\n\n/x\n"); software_resume(); CHECK(unit_there("/etc/passwd"));
}

static void
asking(void) {
  strbuf_t sb = {0};
  unit_fresh();
  CHECK_INT(last_check(), 0); unit_put(SOFTWARE_FILE, "junk"); CHECK_INT(last_check(), 0); unit_put(SOFTWARE_FILE, "123\n"); CHECK_INT(last_check(), 123);
  CHECK_INT(software_install("1.x", why, sizeof(why)), -1); CHECK_INT(software_install("", why, sizeof(why)), -1); CHECK(strstr(why, "look for an update first") != NULL);
  software_status(&sb, "1.3"); CHECK(strstr(sb.data, "\"state\":\"idle\"") && strstr(sb.data, "\"checked\":123")); free(sb.data);
  char now[32]; snprintf(now, sizeof(now), "%lld\n", (long long)time(NULL)); unit_put(SOFTWARE_FILE, now); CHECK_INT(software_check(1, why, sizeof(why)), 0); CHECK_INT(sw.busy, 0);   /* asked not long ago */
}

/* Two pages, or the page and the app, asking at once: one look, one answer to each. */
static atomic_int refused;
static void press(int t) { char w[200]; strbuf_t sb = {0}; for(int i = 0; i < 5; i++) { if(t % 2) { software_status(&sb, "1.3"); free(sb.data); sb = (strbuf_t){0}; } else if(software_check(0, w, sizeof(w)) && !strstr(w, "busy")) atomic_fetch_add(&refused, 1); } }
static void
at_once(void) {
  setenv("PS5THEME_TEST_RELEASES", "https://localhost:1/none", 1);
  unit_threads(8, press); CHECK_INT(atomic_load(&refused), 0);
  for(int i = 0; i < 500; i++) { pthread_mutex_lock(&lock); int b = sw.busy; pthread_mutex_unlock(&lock); if(!b) break; usleep(20000); }
  strbuf_t sb = {0}; software_status(&sb, ""); CHECK(strstr(sb.data, "\"state\":\"failed\"") && strstr(sb.data, "\"busy\":false")); free(sb.data);
}

/* The app's update from GitHub to its folder, and every way it can stop halfway: the app is the old one, whole, or
   what is left is finished at the next start. */
#define APP_GO  "/tmp/ps5-theme-app-open"
#define NO_DISK "/tmp/ps5-theme-fail-fsync"
static int state_now(void) { pthread_mutex_lock(&lock); int s = sw.state; pthread_mutex_unlock(&lock); return s; }
static void wait_for(int state) { for(int i = 0; i < 1000 && state_now() != state; i++) usleep(5000); }
static void *disk_goes(void *a) { (void)a; wait_for(S_WAITING); unit_put(NO_DISK, ""); unlink(APP_GO); return NULL; }
static void *console_rests(void *a) { (void)a; wait_for(S_WAITING); unit_put("/tmp/unit-closing", ""); return NULL; }
static void *in_the_way(void *a) { (void)a; wait_for(S_WAITING); unit_run("rm " APP_FOLDER "/eboot.bin && mkdir -p " APP_FOLDER "/eboot.bin/x"); unlink(APP_GO); return NULL; }
static int app_files(void) { FILE *f = popen("find " APP_FOLDER " -type f | wc -l", "r"); int n = -1; if(f) { if(fscanf(f, "%d", &n) != 1) n = -1; pclose(f); } return n; }
static int
update_app(release_t *r) {
  size_t n; uint8_t sum[32], *z = unit_load("/tmp/unit-file", &n);
  memset(r, 0, sizeof(*r)); snprintf(r->tag, sizeof(r->tag), "v9.9"); snprintf(r->app_version, sizeof(r->app_version), "9.9");
  snprintf(r->app.name, sizeof(r->app.name), "app.zip"); snprintf(r->app.url, sizeof(r->app.url), "https://localhost:18443/file"); r->app.size = n;
  sha256(z, n, sum); strcpy(r->app.digest, "sha256:"); for(int i = 0; i < 32; i++) snprintf(r->app.digest + 7 + i * 2, 3, "%02x", sum[i]);
  free(z); why[0] = 0; pthread_mutex_lock(&lock); sw.state = 0; pthread_mutex_unlock(&lock);
  return install_app(r, why, sizeof(why));
}
static void old_app(void) { pthread_mutex_lock(&lock); sw.state = 0; pthread_mutex_unlock(&lock); /* (or the next case's helper sees the last one waiting) */ unit_run("rm -rf " APP_FOLDER " && mkdir -p " APP_FOLDER "/assets && echo old > " APP_FOLDER "/eboot.bin && echo old > " APP_FOLDER "/assets/a.png"); unlink(APP_GO); unlink(NO_DISK); unlink("/tmp/unit-closing"); }
static void still_old(const char *says) { if(!strstr(why, says)) printf("  %s\n", why); CHECK(strstr(why, says) != NULL); CHECK_STR(unit_get(APP_FOLDER "/eboot.bin"), "old\n"); CHECK_STR(unit_get(APP_FOLDER "/assets/a.png"), "old\n"); CHECK_INT(app_files(), 2); CHECK(!unit_there(APP_JOURNAL)); }
static void
updates(void) {
  release_t r; pthread_t t; unit_fresh();
  unit_run("python3 -c \"import zipfile; z=zipfile.ZipFile('/tmp/unit-file','w',8); [z.writestr('PPSA97103/'+n,b'new\\n') for n in ('eboot.bin','assets/a.png','assets/b.png')]\"; python3 tests/unit/https_server.py 18443 /tmp/sw.pem > /tmp/sw.log 2>&1 & for i in $(seq 100); do grep -q ready /tmp/sw.log 2>/dev/null && break; sleep 0.1; done");
  setenv("PS5THEME_TEST_CA", "/tmp/sw.pem", 1); setenv("PS5THEME_TEST_APP_OPEN", APP_FOLDER, 1); setenv("PS5THEME_TEST_SHELL_CLOSING", "/tmp/unit-closing", 1);
  old_app(); unit_put(APP_GO, ""); CHECK_INT(update_app(&r), -1); still_old("stayed open");
  old_app(); unit_put(APP_GO, ""); pthread_create(&t, NULL, console_rests, NULL); CHECK_INT(update_app(&r), -1); pthread_join(t, NULL); still_old("began to rest");
  old_app(); unit_put(APP_GO, ""); pthread_create(&t, NULL, disk_goes, NULL); CHECK_INT(update_app(&r), -1); pthread_join(t, NULL); still_old("storage couldn't be written");
  old_app(); unit_put(NO_DISK, ""); CHECK_INT(update_app(&r), -1); still_old("storage couldn't be written");
  old_app(); CHECK_INT(update_app(&r), 0); CHECK_STR(unit_get(APP_FOLDER "/eboot.bin"), "new\n"); CHECK_STR(unit_get(APP_FOLDER "/assets/b.png"), "new\n"); CHECK_INT(app_files(), 3); CHECK(!unit_there(APP_JOURNAL));
  /* Something in the way of the last file: the record stays, and the next start finishes it. */
  old_app(); unit_put(APP_GO, ""); pthread_create(&t, NULL, in_the_way, NULL); CHECK_INT(update_app(&r), -1); pthread_join(t, NULL); CHECK(strstr(why, "restarting the console finishes it") != NULL); CHECK(unit_there(APP_JOURNAL));
  unit_run("rm -r " APP_FOLDER "/eboot.bin"); software_resume(); CHECK_STR(unit_get(APP_FOLDER "/eboot.bin"), "new\n"); CHECK(!unit_there(APP_JOURNAL)); CHECK_INT(app_files(), 3);
  /* Not what GitHub lists. */
  old_app(); size_t n; uint8_t *z = unit_load("/tmp/unit-file", &n); update_app(&r); r.app.digest[9] ^= 1; old_app(); CHECK_INT(install_app(&r, why, sizeof(why)), -1); still_old("didn't download as GitHub lists it");
  old_app(); unit_save("/tmp/unit-file", "not a zip", 9); CHECK_INT(update_app(&r), -1); still_old(""); free(z);
  /* Open or closed, by the console's own views of it. */
  unsetenv("PS5THEME_TEST_APP_OPEN"); char from[200] = ""; CHECK_INT(app_open(from, sizeof(from)), 0);
  unit_run("mkdir -p /mnt/sandbox/" APP_TITLE_ID "_000/app0 && mount --bind " APP_FOLDER " /mnt/sandbox/" APP_TITLE_ID "_000/app0"); CHECK_INT(app_open(from, sizeof(from)), 1); CHECK_STR(from, APP_FOLDER); CHECK_INT(app_open(NULL, 0), 1);
  unit_run("umount /mnt/sandbox/" APP_TITLE_ID "_000/app0"); CHECK_INT(app_open(NULL, 0), 0);
  unit_run("for p in $(pgrep -f '[h]ttps_server.py'); do kill $p 2>/dev/null; done; rm -f /tmp/sw.*"); old_app(); unsetenv("PS5THEME_TEST_SHELL_CLOSING"); unsetenv("PS5THEME_TEST_CA");
}

int main(void) { unit_fresh(); RUN(versions); RUN(json); RUN(releases); RUN(zips); RUN(cut_off); RUN(asking); RUN(updates); RUN(at_once); return unit_done(); }
