#include "../../src/gamebg.c"

#include "web.h"

#define T THEMES_DIR "/t"
#define G T "/" GAMEBG_DIR
#define META APPMETA_DIR "/"
static uint8_t *tex; static size_t tn;   /* 16x16 BC7, a DX10 part */

static void
sizes(void) {
  static const struct { const char *n; long long v; } all[] = { { "1.dds", 1 }, { "8294548.dds", 8294548 }, { "0.dds", 0 }, { "01.dds", 0 }, { "-1.dds", 0 }, { "+1.dds", 0 }, { " 1.dds", 0 }, { "1-0a.dds", 0 }, { "1.dds.part", 0 }, { "1", 0 }, { "", 0 }, { ".dds", 0 }, { "1.DDS", 0 } };
  for(size_t i = 0; i < sizeof(all) / sizeof(*all); i++) CHECK_INT(kept_size(all[i].n), all[i].v);
  long long s[GAMEBG_SIZES]; unit_fresh(); CHECK_INT(kept_sizes("t", s), 0); unit_run("mkdir -p " G); CHECK_INT(gamebg_on("t"), 0); unit_run("cd " G " && for i in $(seq 1 12); do echo > $i.dds; done; echo > 1-00.dds"); CHECK_INT(kept_sizes("t", s), GAMEBG_SIZES);
}

static void
headers(void) {
  uint8_t h[148]; unit_save("/tmp/a.dds", tex, tn); CHECK_INT(dds_header("/tmp/a.dds", h), 148); CHECK_INT(dds_header("/tmp/none", h), 0); unit_save("/tmp/b.dds", tex, 147); CHECK_INT(dds_header("/tmp/b.dds", h), 0); unit_put("/tmp/b.dds", ""); CHECK_INT(dds_header("/tmp/b.dds", h), 0); CHECK_INT(dds_header("/tmp/media/texture/ok-dxt5.dds", h), 128);
  uint8_t *c = malloc(200); memset(c, 'x', 200); unit_save("/tmp/b.dds", c, 200); free(c); CHECK_INT(dds_header("/tmp/b.dds", h), 0);
  for(int i = 0; i < 148; i++) { memcpy(h, tex, 148); h[i] ^= 1; int kept = (i >= 12 && i < 20) || (i >= 28 && i < 32) || (i >= 76 && i < 108) || (i >= 128 && i < 136) || (i >= 140 && i < 144); CHECK_INT(same_layout(tex, 148, h, 148), !kept); if(i < 128) CHECK_INT(same_layout(tex, 128, h, 128), !kept); }
  CHECK_INT(same_layout(tex, 0, tex, 0), 0); CHECK_INT(same_layout(tex, 148, tex, 128), 0); CHECK_INT(same_layout(tex, 0, tex, 148), 0);
}

static void
fitting(void) {
  char out[PATH_MAX], base[PATH_MAX]; unit_fresh(); fs_mkdirs(G); snprintf(base, sizeof(base), G "/%zu.dds", tn); unit_save(base, tex, tn); CHECK_INT(gamebg_fit(base, "/tmp/a.dds", out, sizeof(out)), 0); CHECK_STR(out, base);
  uint8_t *o = malloc(tn); memcpy(o, tex, tn); o[20] = 7; o[144] = 3; memset(o + 148, 9, tn - 148); unit_save("/tmp/o.dds", o, tn); CHECK_INT(gamebg_fit(base, "/tmp/o.dds", out, sizeof(out)), 0); CHECK(strcmp(out, base)); size_t n; uint8_t *g = unit_load(out, &n); CHECK(n == tn && !memcmp(g, o, 148) && !memcmp(g + 148, tex + 148, tn - 148)); free(g);
  struct stat a, b; stat(out, &a); CHECK_INT(gamebg_fit(base, "/tmp/o.dds", out, sizeof(out)), 0); stat(out, &b); CHECK_INT(a.st_ino, b.st_ino); unit_put(out, "cut"); CHECK_INT(gamebg_fit(base, "/tmp/o.dds", out, sizeof(out)), 0); g = unit_load(out, &n); CHECK_INT(n, tn); free(g);   /* made once; one cut short is made again */
  unlink(out); unit_free_bytes(0); CHECK_INT(gamebg_fit(base, "/tmp/o.dds", out, sizeof(out)), -1); CHECK(!unit_there(out)); unit_free_bytes(100ull << 30); CHECK_INT(gamebg_fit(base, "/tmp/o.dds", out, 20), -1); CHECK_INT(gamebg_fit(base, "/tmp/a.dds", out, 5), -1); CHECK_INT(gamebg_fit(base, "/tmp/none", out, sizeof(out)), -1); CHECK_INT(gamebg_fit("/tmp/none.dds", "/tmp/o.dds", out, sizeof(out)), -1); CHECK_INT(gamebg_fit(base, "/tmp/media/texture/ok-dxt5.dds", out, sizeof(out)), -1);
  CHECK_INT(gamebg_fit(base, "/tmp/o.dds", out, sizeof(out)), 0); char c[PATH_MAX * 2]; snprintf(c, sizeof(c), "rm %s && mkdir -p %s/x", out, out); unit_run(c); CHECK_INT(gamebg_fit(base, "/tmp/o.dds", out, sizeof(out)), -1); unit_run("[ -z \"$(ls " G " | grep part)\" ]"); free(o);
}

static void game(const char *id, const char *pic) { char c[400]; snprintf(c, sizeof(c), "mkdir -p " META "%s && cp /tmp/a.dds " META "%s/icon0.png && { [ -z '%s' ] || cp '%s' " META "%s/pic0.dds; }", id, id, pic, pic, id); unit_run(c); }
static void
theme(void) {
  char p[PATH_MAX]; unit_fresh(); fs_mkdirs(LOG_DIR); gamebg_seen_clear(); unit_run("rm -rf " APPMETA_DIR "/* " APP_DIR "/* && mkdir -p " APPMETA_DIR " " APP_DIR " " T "/files " G " && printf 'name=T\\n' > " T "/theme.ini"); snprintf(p, sizeof(p), G "/%zu.dds", tn); unit_save(p, tex, tn);
  status_apply_begins("t", 0); status_apply_ends("t", 1); write_active("t"); while(status_take_request()) { }
}

static void
collecting(void) {
  gamebg_t *g = calloc(8, sizeof(*g)); int un; theme(); CHECK_INT(gamebg_collect("t", g, 8, &un), 0); CHECK_INT(un, 0);
  game("PPSA00001", "/tmp/a.dds"); CHECK_INT(gamebg_collect("t", g, 8, &un), 1); CHECK_STR(g[0].title, "PPSA00001"); CHECK_STR(g[0].folder, META "PPSA00001"); CHECK_INT(gamebg_collect("none", g, 8, &un), 0);
  unit_run("mkdir -p " APP_DIR "/PPSA00001/sce_sys && cp /tmp/a.dds " APP_DIR "/PPSA00001/sce_sys/pic0.dds"); gamebg_collect("t", g, 8, &un); CHECK_STR(g[0].folder, APP_DIR "/PPSA00001/sce_sys");
  game("PPSA00002", ""); game("PPSA00003", "/tmp/media/texture/ok-dxt5.dds"); game(TITLE_ID, "/tmp/a.dds"); unit_run("mkdir -p " META "junk && cp /tmp/a.dds " META "junk/pic0.dds"); CHECK_INT(gamebg_collect("t", g, 8, &un), 1); CHECK_INT(un, 1);
  uint8_t *o = malloc(tn); memcpy(o, tex, tn); o[128] = 99; unit_save("/tmp/f.dds", o, tn); free(o); game("PPSA00004", "/tmp/f.dds"); CHECK_INT(gamebg_collect("t", g, 8, &un), 1); CHECK_INT(un, 2);   /* the size alone isn't enough */
  static const char *const own[] = { T "/files" META "PPSA00001/pic0.dds", T "/files" META "PPSA00001/pic0.png", T "/files" APP_DIR "/PPSA00001/sce_sys/pic0.jpg" }; for(int i = 0; i < 3; i++) { char d[PATH_MAX]; snprintf(d, sizeof(d), "%s", own[i]); *strrchr(d, '/') = 0; fs_mkdirs(d); unit_put(own[i], "x"); CHECK_INT(has_own("t", "PPSA00001"), 1); CHECK_INT(gamebg_collect("t", g, 8, &un), 0); unlink(own[i]); }
  game("PPSA00005", "/tmp/a.dds"); game("PPSA00006", "/tmp/a.dds"); CHECK_INT(gamebg_collect("t", g, 2, &un), 2); CHECK_INT(un, 3); CHECK_INT(gamebg_collect("t", g, 0, &un), 0); CHECK_INT(un, 5); setenv("PS5THEME_TEST_AUTOSTYLE_SETTLE", "1000", 1); CHECK_INT(gamebg_collect("t", g, 8, &un), 0); setenv("PS5THEME_TEST_AUTOSTYLE_SETTLE", "0", 1); free(g);
}

static void
later(void) {
  theme(); gamebg_pass(); CHECK_INT(status_take_request(), 0); game("PPSA00001", "/tmp/a.dds");
  status_apply_begins("", 1); gamebg_pass(); CHECK_INT(status_take_request(), 0); status_apply_ends("", 1); status_adopted("t");   /* being taken off, its choice not cleared: not asked for again */
  gamebg_pass(); CHECK_INT(status_take_request(), 1); status_apply_begins("t", 1); status_apply_ends("t", 1); gamebg_seen_add("PPSA00001"); gamebg_pass(); CHECK_INT(status_take_request(), 0);
  unit_run("rm -r " META "PPSA00001"); gamebg_pass(); CHECK_INT(nseen, 0); game("PPSA00001", "/tmp/a.dds"); game("PPSA00002", "/tmp/a.dds"); keep_snapshot("t"); gamebg_pass(); CHECK_INT(status_take_request(), 0); unit_run("rm -r " SNAP_DIR "/t"); write_active("none"); while(status_take_request()) { } gamebg_pass(); CHECK_INT(status_take_request(), 0); write_active("t"); while(status_take_request()) { } gamebg_pass(); CHECK_INT(status_take_request(), 1);
  gamebg_seen_clear(); static const struct { const char *f, *r; int in; } all[] = { { META "PPSA00001", "/pic0.dds", 1 }, { APP_DIR, "/PPSA00002/sce_sys/pic0.dds", 1 }, { META "PPSA00003", "/icon0.png", 0 }, { "/x/PPSA00004", "/pic0.dds", 0 }, { META "PPSA0", "/pic0.dds", 0 }, { "", "/pic0.dds", 0 }, { META, "pic0.dds", 0 }, { META "PPSA00001", "", 0 } };
  for(size_t i = 0; i < sizeof(all) / sizeof(*all); i++) { gamebg_seen_clear(); gamebg_seen_folder(all[i].f, all[i].r); CHECK_INT(nseen, all[i].in); }
  gamebg_seen_clear(); for(int i = 0; i < 300; i++) { char id[16]; snprintf(id, sizeof(id), "FULL%05d", i); gamebg_seen_add(id); gamebg_seen_add(id); } CHECK_INT(nseen, GAMEBG_MAX); gamebg_pass(); CHECK_INT(nseen, 0);   /* none of them is installed */
  for(int i = 0; i < GAMEBG_MAX; i++) { char p[64]; snprintf(p, sizeof(p), META "FULL%05d", i); mkdir(p, 0777); gamebg_seen_add(p + sizeof(META) - 1); } while(status_take_request()) { } status_apply_begins("t", 1); status_apply_ends("t", 1); gamebg_pass(); CHECK_INT(nseen, GAMEBG_MAX); CHECK_INT(status_take_request(), 0);   /* a full list asks for nothing, over and over */
}

static void
the_page(void) {
  char u[300], kept[PATH_MAX]; theme(); game("PPSA00001", "/tmp/a.dds"); snprintf(kept, sizeof(kept), G "/%zu.dds", tn); unit_run("rm -r " G); snprintf(u, sizeof(u), "PUT /api/theme/game-background?id=t&path=" META "PPSA00001/pic0.dds");
  ASK("GET /api/theme/game-background?id=t", 200, "{\"sizes\":[],\"picture\":false}"); CHECK_INT(ask_file(u, "/tmp/a.dds"), 200); CHECK(unit_there(kept)); snprintf(u + 200, 60, "{\"sizes\":[%zu]", tn); ASK("GET /api/theme/game-background?id=t", 200, u + 200); answer_is_json();
  char copy[PATH_MAX]; snprintf(copy, sizeof(copy), G "/%zu-0a0b0c0d.dds", tn); unit_put(copy, "old"); unit_put(G "/9-0a0b0c0d.dds", "other size"); CHECK_INT(ask_file(u, "/tmp/a.dds"), 200); CHECK(!unit_there(copy)); CHECK(unit_there(G "/9-0a0b0c0d.dds")); CHECK_INT(ask_file(u, "/tmp/f.dds"), 422); CHECK_INT(ask_file(u, "/tmp/media/texture/ok-dxt5.dds"), 422); CHECK_INT(ask(u), 422);
  static const char *const no[] = { "", "/etc/passwd", META "PPSA00001/icon0.png", META "PPSA00001/../PPSA00001/pic0.dds", META "PPSA09999/pic0.dds", "pic0.dds", "/pic0.dds" }; for(int i = 0; i < 7; i++) { snprintf(u, sizeof(u), "PUT /api/theme/game-background?id=t&path=%s", no[i]); CHECK_INT(ask_file(u, "/tmp/a.dds"), 403); } CHECK_INT(ask_file("PUT /api/theme/game-background?id=no&path=" META "PPSA00001/pic0.dds", "/tmp/a.dds"), 404);
  snprintf(u, sizeof(u), "rm " G "/*.dds && for i in 1 2 3 4 5 6 7 8; do echo > " G "/$i.dds; done"); unit_run(u); CHECK_INT(ask_file("PUT /api/theme/game-background?id=t&path=" META "PPSA00001/pic0.dds", "/tmp/a.dds"), 409);
  ASK("DELETE /api/theme/game-background?id=t", 200, "ok"); CHECK(!unit_there(G)); ASK("DELETE /api/theme/game-background?id=t", 200, "ok"); ASK("DELETE /api/theme/game-background?id=no", 404, "no such"); ASK("GET /api/theme/game-background?id=no", 404, "no such"); ASK("POST /api/theme/discard?id=t", 200, "ok");
}

static void devices(int t) { for(int i = 0; i < 40; i++) { char id[16]; snprintf(id, sizeof(id), "THRD%05d", i % 9 + t); if(t == 0) gamebg_pass(); else if(t == 1) gamebg_seen_clear(); else if(t == 2) gamebg_on("t"); else gamebg_seen_add(id); } }
static void at_once(void) { theme(); game("PPSA00001", "/tmp/a.dds"); unit_threads(8, devices); gamebg_seen_clear(); CHECK_INT(nseen, 0); }

int main(void) { signal(SIGPIPE, SIG_IGN); unit_run("python3 tests/unit/media.py texture"); setenv("PS5THEME_TEST_AUTOSTYLE_SETTLE", "0", 1); tex = unit_load("/tmp/media/texture/ok-bc7.dds", &tn); RUN(sizes); RUN(headers); RUN(fitting); RUN(collecting); RUN(later); RUN(the_page); RUN(at_once); free(tex); unit_run("rm -rf " APPMETA_DIR "/* " APP_DIR "/*"); free(unit_answer); return unit_done(); }
