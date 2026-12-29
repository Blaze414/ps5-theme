#define titles_awaiting_install unit_awaiting   /* (apply.c's own list, given here) */
#include "../../src/autostyle.c"

#include "store.h"
#include "unit.h"

static char awaits[64][16];
static int nawaits;
int unit_awaiting(char (*out)[16], int max) { int n = nawaits < max ? nawaits : max; memcpy(out, awaits, sizeof(*out) * (size_t)n); return n; }

#define T THEMES_DIR "/t"
#define META APPMETA_DIR "/"
static void picture(int w, int h, const char *to) { char c[400]; snprintf(c, sizeof(c), "python3 -c \"import sys; sys.path.insert(0, 'tests/unit'); sys.argv = ['x']; import media; open('%s','wb').write(media.png(%d, %d))\"", to, w, h); unit_run(c); }
static void game(const char *id) { char c[300]; snprintf(c, sizeof(c), "mkdir -p " META "%s && cp /tmp/icon.png " META "%s/icon0.png", id, id); unit_run(c); }
static const char *notes(void) { return unit_get("/tmp/notifications.txt"); }

static void
lists(void) {
  idlist_t l = { .n = 0 }; char id[16];
  CHECK_INT(in_list(&l, "A"), 0); CHECK_INT(mark_list(&l, "A", 0), 0); CHECK_INT(mark_list(&l, "A", 1), 1); CHECK_INT(mark_list(&l, "A", 1), 1); CHECK_INT(l.n, 1); CHECK_INT(mark_list(&l, "B", 1), 1); CHECK_INT(mark_list(&l, "A", 0), 0); CHECK_INT(in_list(&l, "A"), 0); CHECK_INT(in_list(&l, "B"), 1);
  for(int i = 0; i < 100; i++) { snprintf(id, sizeof(id), "T%d", i); CHECK_INT(mark_list(&l, id, 1), i < 63); }
  CHECK_INT(l.n, 64); CHECK_INT(mark_list(&l, "T62", 0), 0); CHECK_INT(l.n, 63); CHECK_INT(in_list(&l, "T61"), 1);
  ntried = 0; for(int i = 0; i < 600; i++) { snprintf(id, sizeof(id), "T%d", i); mark_tried(id); mark_tried(id); } CHECK_INT(ntried, AUTOSTYLE_TRIED); CHECK_INT(was_tried("T511"), 1); CHECK_INT(was_tried("T512"), 0); ntried = 0;
  static const struct { const char *text; int in; } all[] = { { "PPSA01234", 1 }, { "PPSA01234\n", 1 }, { "PPSA01234\r\n", 1 }, { "x\nPPSA01234", 1 }, { "", 0 }, { "\n\n", 0 }, { "PPSA0123", 0 }, { "PPSA012345\n", 0 }, { " PPSA01234", 0 }, { "xPPSA01234\n", 0 }, { "PPSA0123\n4", 0 } };
  for(size_t i = 0; i < sizeof(all) / sizeof(*all); i++) { size_t n = strlen(all[i].text); char *b = malloc(n + !n); memcpy(b, all[i].text, n); CHECK_INT(listed(b, n, "PPSA01234"), all[i].in); free(b); }
  static const char *const no[] = { "", "PPSA0123", "PPSA012345", "ppsa01234", "PPSA 1234", "../../../x", TITLE_ID }; for(int i = 0; i < 7; i++) CHECK_INT(title_id_valid(no[i]), 0); CHECK_INT(title_id_valid("PPSA01234"), 1);
}

static void
strings(void) {
  static const struct { const char *in, *out; } all[] = { { "", "" }, { "a", "a" }, { "\xc3\xa9", "\xc3\xa9" }, { "a\xc3", "a" }, { "a\xe2\x82", "a" }, { "a\xf0\x9f\x98", "a" }, { "\xf0\x9f\x98\x80", "\xf0\x9f\x98\x80" }, { "\x80\x80", "" }, { "\xc3", "" } };
  for(size_t i = 0; i < sizeof(all) / sizeof(*all); i++) { char b[16]; strcpy(b, all[i].in); utf8_whole(b); CHECK_STR(b, all[i].out); }
  static const struct { const char *in, *out; } js[] = { { "\"a\"", "a" }, { "\"\"", "" }, { "\"\\u00e9\"", "\xc3\xa9" }, { "\"\\ud83d\\ude00\"", "\xf0\x9f\x98\x80" }, { "\"\\ud83d\"", "\xef\xbf\xbd" }, { "\"\\ude00x\"", "\xef\xbf\xbdx" }, { "\"\\ud83d\\u0041\"", "\xef\xbf\xbd" "A" }, { "\"\\u0000b\"", " b" }, { "\"a\\n\\tb\"", "a  b" }, { "\"\\\"\\\\\\/\"", "\"\\/" }, { "\"\\u20AC\"", "\xe2\x82\xac" }, { "\"1\n2\"", "1 2" },
    { "", NULL }, { "a", NULL }, { "\"", NULL }, { "\"a", NULL }, { "\"a\\", NULL }, { "\"\\u12\"", NULL }, { "\"\\u12g4\"", NULL }, { "\"\\u", NULL } };
  for(size_t i = 0; i < sizeof(js) / sizeof(*js); i++) { size_t n = strlen(js[i].in); char *b = malloc(n + !n), out[64]; memcpy(b, js[i].in, n); const char *p = b; int rc = json_string(&p, b + n, out, sizeof(out)); CHECK_INT(rc, js[i].out ? 0 : -1); if(!rc && js[i].out) { CHECK_STR(out, js[i].out); CHECK(p == b + n); } free(b); }
  for(size_t size = 1; size < 12; size++) { const char *s = "\"a\\u00e9\\ud83d\\ude00\xe2\x82\xac" "b\"", *p = s; char *out = malloc(size); CHECK_INT(json_string(&p, s + strlen(s), out, size), 0); CHECK(strlen(out) < size); char t[16]; strcpy(t, out); utf8_whole(t); CHECK_STR(t, out); free(out); }   /* cut between characters, whatever the room */
}

static void
sfo(uint32_t keys, uint32_t data, uint32_t count, uint32_t len, uint32_t at, const char *name, uint8_t *b, size_t *n) {
  memset(b, 0, 200); memcpy(b, "\0PSF", 4); memcpy(b + 8, &keys, 4); memcpy(b + 12, &data, 4); memcpy(b + 16, &count, 4); memcpy(b + 24, &len, 4); memcpy(b + 32, &at, 4); memcpy(b + 36, "TITLE\0", 6); strcpy((char *)b + 44, name); *n = 44 + strlen(name) + 1;
}

static void
names(void) {
  uint8_t b[200]; size_t n; char o[96];
  sfo(36, 44, 1, 6, 0, "Blood", b, &n); CHECK_INT(sfo_title(b, n, o, sizeof(o)), 0); CHECK_STR(o, "Blood"); CHECK_INT(sfo_title(b, n, o, 4), 0); CHECK_STR(o, "Blo"); CHECK_INT(sfo_title(b, n, o, 0), -1);
  for(size_t k = 0; k < n; k++) { uint8_t *c = malloc(k + !k); memcpy(c, b, k); sfo_title(c, k, o, sizeof(o)); free(c); }
  static const uint32_t bad[][5] = { { 36, 44, 0, 6, 0 }, { 0xffffffff, 44, 1, 6, 0 }, { 36, 0xffffffff, 1, 6, 0 }, { 36, 44, 1, 0xffffffff, 0 }, { 36, 44, 1, 6, 0xffffffff }, { 36, 44, 1, 7, 0 }, { 36, 44, 1, 0, 0 }, { 0, 44, 0xffffffff, 6, 0 } };
  for(int i = 0; i < 8; i++) { sfo(bad[i][0], bad[i][1], bad[i][2], bad[i][3], bad[i][4], "Blood", b, &n); uint8_t *c = malloc(n); memcpy(c, b, n); CHECK_INT(sfo_title(c, n, o, sizeof(o)), -1); free(c); }
  unit_run("rm -rf " APPMETA_DIR "/* " APP_DIR "/* && mkdir -p " META "PPSA01234"); title_name("PPSA01234", o, sizeof(o)); CHECK_STR(o, "PPSA01234"); title_name("../x", o, sizeof(o)); CHECK_STR(o, "../x");
#define J META "PPSA01234/param.json"
  static const struct { const char *json, *name; } js[] = { { "{\"localizedParameters\":{\"defaultLanguage\":\"ja-JP\",\"en-US\":{\"titleName\":\"En\"},\"ja-JP\":{\"titleName\":\"Ja\"}}}", "Ja" }, { "{\"localizedParameters\":{\"defaultLanguage\":\"fr-FR\",\"de-DE\":{\"titleName\":\"De\"},\"en-US\":{\"titleName\":\"En\"}}}", "En" }, { "{\"localizedParameters\":{\"de-DE\":{\"titleName\":\"De\"}}}", "De" }, { " { \"a\" : [ 1 , { \"titleName\" : \"No\" } , [ ] , true ] , \"localizedParameters\" : { \"x\" : { \"titleName\" : \"X\" } } } ", "X" },
    { "{\"titleName\":\"No\"}", "PPSA01234" }, { "{", "PPSA01234" }, { "[]", "PPSA01234" }, { "{\"a\"}", "PPSA01234" }, { "{\"localizedParameters\":{\"en-US\":{\"titleName\":\"\"}}}", "PPSA01234" }, { "[[[[[[[[[[[[[[[[[[[[[[]]]]]]]]]]]]]]]]]]]]]]", "PPSA01234" }, { "\"x\"", "PPSA01234" }, { "{\"localizedParameters\":{\"en-US\":{\"titleName\":\"Cut\"}", "PPSA01234" } };
  for(size_t i = 0; i < sizeof(js) / sizeof(*js); i++) { unit_put(J, js[i].json); title_name("PPSA01234", o, sizeof(o)); CHECK_STR(o, js[i].name); }
  char big[4000], *p = big; p += sprintf(p, "{\"localizedParameters\":{\"defaultLanguage\":\"L39\""); for(int i = 0; i < 40; i++) p += sprintf(p, ",\"L%d\":{\"titleName\":\"N%d\"}", i, i); strcpy(p, "}}"); unit_put(J, big); title_name("PPSA01234", o, sizeof(o)); CHECK_STR(o, "N0");   /* more languages than it keeps */
  unlink(J); sfo(36, 44, 1, 6, 0, "Blood", b, &n); unit_save(META "PPSA01234/param.sfo", b, n); title_name("PPSA01234", o, sizeof(o)); CHECK_STR(o, "Blood"); char small[4]; title_name("PPSA01234", small, sizeof(small)); CHECK_STR(small, "Blo");
  static const char ids[][16] = { "PPSA01234", "AAAA00001", "AAAA00002", "AAAA00003", "AAAA00004" }; static const char *const want[] = { "", "Blood", "Blood and AAAA00001", "Blood, AAAA00001 and AAAA00002", "Blood, AAAA00001 and 2 more", "Blood, AAAA00001 and 3 more" };
  for(int i = 0; i < 6; i++) { char out[320]; names_of(ids, i, out, sizeof(out)); CHECK_STR(out, want[i]); }
  char m[400]; autostyle_note(m, sizeof(m), ids, 1, NULL, 0); CHECK_STR(m, "ps5-theme: icon styled for Blood.\nRest mode shows it."); autostyle_note(m, sizeof(m), ids, 2, NULL, 0); CHECK(strstr(m, "icons styled") && strstr(m, "shows them")); autostyle_note(m, sizeof(m), ids, 0, ids, 1); CHECK_STR(m, "ps5-theme: the theme's pictures are back for Blood.\nRest mode shows them."); autostyle_note(m, sizeof(m), ids, 1, ids + 1, 1); CHECK(strstr(m, "icon styled for Blood; the theme's pictures are back for AAAA00001") != NULL); autostyle_note(m, 10, ids, 1, NULL, 0); CHECK_INT(strlen(m), 9);
}

static void
waiting(void) {
  unit_run("rm -rf " APPMETA_DIR "/* " APP_DIR "/* " DOWNLOAD_DIR " " PATCH_DIR); setenv("PS5THEME_TEST_AUTOSTYLE_SETTLE", "100", 1); time_t now = mono_now();
  CHECK_INT(autostyle_settle(), 100); setenv("PS5THEME_TEST_AUTOSTYLE_SETTLE", "-1", 1); CHECK_INT(autostyle_settle(), AUTOSTYLE_SETTLE); setenv("PS5THEME_TEST_AUTOSTYLE_SETTLE", "100", 1);
  CHECK_INT(autostyle_wait("PPSA01234"), -1); CHECK_INT(autostyle_wait("junk"), -1); game("PPSA01234"); int w = autostyle_wait("PPSA01234"); CHECK(w > 95 && w <= 100);
  game("AAAA00001"); unit_run("touch -d '1 hour ago' " META "AAAA00001/icon0.png " META "AAAA00001"); CHECK_INT(autostyle_wait("AAAA00001"), 0); unit_run("touch -d '1 hour' " META "AAAA00001/icon0.png"); w = autostyle_wait("AAAA00001"); CHECK(w > 95 && w <= 100);   /* dated ahead of the clock: no longer than the wait */
  time_t t; uint64_t a, b; static const char *const what[] = { "echo x > " META "PPSA01234/param.json", "mkdir -p " APP_DIR "/PPSA01234 && echo x > " APP_DIR "/PPSA01234/app.pkg", "echo xx > " APP_DIR "/PPSA01234/app.pkg", "mkdir -p " PATCH_DIR "/PPSA01234", "mkdir -p " DOWNLOAD_DIR "/PPSA01234 && echo x > " DOWNLOAD_DIR "/PPSA01234/f", "echo xx > " DOWNLOAD_DIR "/PPSA01234/f", "rm -r " DOWNLOAD_DIR "/PPSA01234" };
  look_at("PPSA01234", &t, &a); for(int i = 0; i < 7; i++) { unit_run(what[i]); CHECK_INT(look_at("PPSA01234", &t, &b), 0); CHECK(a != b); a = b; } CHECK_INT(look_at("PPSA01234", &t, &b), 0); CHECK(a == b);
  CHECK(quiet_since("Q", time(NULL) - 50, 1) <= now - 48); time_t s = quiet_since("Q", time(NULL) - 500, 2); CHECK(s >= now); CHECK_INT(quiet_since("Q", 0, 2), s); for(int i = 0; i < 300; i++) { char id[16]; snprintf(id, sizeof(id), "M%d", i); quiet_since(id, time(NULL), 1); } CHECK(quiet_since("M299", 0, 1) >= now);
  char one[64], two[64]; titles_stamp(one, sizeof(one)); titles_stamp(two, sizeof(two)); CHECK_STR(one, two); game("AAAA00002"); titles_stamp(two, sizeof(two)); CHECK(strcmp(one, two)); unit_run("rm -r " META "AAAA00002"); titles_stamp(two, sizeof(two)); CHECK_STR(one, two); atomic_fetch_add(&changes, 1); titles_stamp(two, sizeof(two)); CHECK(strcmp(one, two));
}

static void
drawing(void) {
  uint8_t src[4 * 4] = { 0, 0, 0, 0, 100, 0, 0, 0, 0, 100, 0, 0, 100, 100, 0, 255 }, px[4];
  bilinear(src, 2, 2, 0.5, 0.5, px); CHECK(px[0] == 50 && px[1] == 50 && px[3] == 64); bilinear(src, 2, 2, -5, -5, px); CHECK_INT(px[0], 0); bilinear(src, 2, 2, 9, 9, px); CHECK(px[0] == 100 && px[3] == 255); bilinear(src, 1, 1, 0, 0, px); CHECK_INT(px[0], 0);
  uint8_t base[4 * 4 * 4], mask[4 * 4 * 4], icon[4] = { 200, 100, 0, 255 }; memset(base, 10, sizeof(base)); memset(mask, 0, sizeof(mask)); mask[3] = 255; mask[7] = 128;
  uint8_t *o = compose(base, mask, 4, 100, icon, 1, 1); CHECK(o[0] == 200 && o[1] == 100 && o[3] == 255); CHECK(o[4] == (200 * 128 + 10 * 127 + 127) / 255); CHECK(o[8] == 10 && o[11] == 10); uint8_t *r = resized(o, 4, 1, 1), *big = resized(o, 4, 9, 5); CHECK(r && big); free(r); free(big); free(o);
}

/* ---- a pass ---- */

static void
theme(int on) {
  unit_fresh(); fs_mkdirs(LOG_DIR); ntried = 0; told.n = backed.n = nawaits = 0; said_template[0] = 0; unit_run("rm -rf " APPMETA_DIR "/* " APP_DIR "/* " DOWNLOAD_DIR " " PATCH_DIR " && mkdir -p " T "/files " T "/icon-style/own && printf 'name=T\\n' > " T "/theme.ini && cp /tmp/base.png " T "/icon-style/base.png && cp /tmp/base.png " T "/icon-style/mask.png && echo OLDD00001 > " T "/icon-style/known.txt");
  unit_put(T "/icon-style/style.ini", on ? "auto=1\nscale=72\n" : "auto=0\nscale=72\n"); status_apply_begins("t", 0); status_apply_ends("t", 1); write_active("t"); while(status_take_request()) { }
}
#define MADE(id) T "/files" META id "/icon0.png"
static void
passes(void) {
  theme(1); game("OLDD00001"); game("NEWW00001"); autostyle_pass(0); CHECK(unit_there(MADE("NEWW00001")) && !unit_there(MADE("OLDD00001"))); CHECK_STR(unit_get(T "/icon-style/made.txt"), "NEWW00001\n"); CHECK_INT(status_take_request(), 1);
  char why[256]; CHECK_INT(asset_validate(MADE("NEWW00001"), META "NEWW00001/icon0.png", why, sizeof(why)), 0); status_apply_begins("t", 1); status_apply_ends("t", 1); autostyle_pass(0); CHECK_INT(status_take_request(), 0);
  unlink(MADE("NEWW00001")); ntried = 0; autostyle_pass(0); CHECK(!unit_there(MADE("NEWW00001")));   /* put back by hand: never styled again */
  game("NEWW00002"); autostyle_pass(1000); CHECK(strstr(notes(), "NEWW00002 is installing. Its icon gets") != NULL); unlink("/tmp/notifications.txt"); autostyle_pass(1000); CHECK_STR(notes(), "(none)"); CHECK(!unit_there(MADE("NEWW00002")));
  unit_run("rm -r " META "NEWW00002"); autostyle_pass(1000); game("NEWW00002"); autostyle_pass(1000); CHECK(strstr(notes(), "NEWW00002") != NULL);   /* installed anew: said anew */
  theme(0); game("NEWW00001"); autostyle_pass(0); CHECK(!unit_there(MADE("NEWW00001"))); static const char *const ini[] = { "auto=1\n", "auto=1\nscale=39\n", "auto=1\nscale=101\n", "auto=1\nscale=x\n", "" }; for(int i = 0; i < 5; i++) { unit_put(T "/icon-style/style.ini", ini[i]); autostyle_pass(0); CHECK(!unit_there(MADE("NEWW00001"))); }
  theme(1); game("NEWW00001"); status_apply_begins("", 1); autostyle_pass(0); CHECK(!unit_there(MADE("NEWW00001"))); CHECK_INT(status_take_request(), 0); status_apply_ends("", 1); status_adopted("t");   /* being taken off */
  write_active("none"); while(status_take_request()) { } autostyle_pass(0); CHECK(!unit_there(MADE("NEWW00001"))); write_active("t"); status_apply_begins("t", 1); autostyle_pass(0); CHECK(!unit_there(MADE("NEWW00001"))); status_apply_ends("t", 1);   /* another theme chosen; an apply under way */
  while(status_take_request()) { } keep_snapshot("t"); autostyle_pass(0); CHECK(!unit_there(MADE("NEWW00001"))); CHECK_INT(was_tried("NEWW00001"), 0); unit_run("rm -r " SNAP_DIR "/t"); autostyle_pass(0); CHECK(unit_there(MADE("NEWW00001")));   /* changes not saved: it waits, and isn't forgotten */
}

static void
can_not(void) {
  theme(1); unlink(T "/icon-style/known.txt"); game("NEWW00001"); autostyle_pass(0); autostyle_pass(0); CHECK(!unit_there(MADE("NEWW00001"))); CHECK_STR(said_template, "t");
  theme(1); unit_put(T "/icon-style/mask.png", "junk"); game("NEWW00001"); autostyle_pass(0); CHECK(strstr(notes(), "NEWW00001's icon can't be styled") != NULL); CHECK_INT(status_take_request(), 0);
  theme(1); unit_run("cp /tmp/icon.png " T "/icon-style/mask.png"); game("NEWW00001"); autostyle_pass(0); CHECK(!unit_there(MADE("NEWW00001")));   /* a mask of another size */
  theme(1); game("NEWW00001"); unit_run("cp /tmp/media/texture/ok-rgba.dds " META "NEWW00001/icon0.dds"); autostyle_pass(0); CHECK(!unit_there(MADE("NEWW00001"))); unit_run("[ -z \"$(ls " INCOMING_DIR ")\" ]"); CHECK(strstr(notes(), "can't be styled") != NULL);
  theme(1); game("NEWW00001"); unit_run("cp /tmp/media/texture/ok-bc7.dds " META "NEWW00001/icon0.dds && mkdir -p " APP_DIR "/NEWW00001/sce_sys && cp /tmp/icon.png " APP_DIR "/NEWW00001/sce_sys/icon0.png"); autostyle_pass(0); CHECK(unit_there(T "/files" META "NEWW00001/icon0.dds") && unit_there(T "/files" APP_DIR "/NEWW00001/sce_sys/icon0.png"));
  theme(1); game("NEWW00001"); unit_put(META "NEWW00001/icon0.png", "junk"); autostyle_pass(0); CHECK(!unit_there(MADE("NEWW00001")));
  theme(1); game("NEWW00001"); unit_free_bytes(1000); autostyle_pass(0); CHECK(!unit_there(MADE("NEWW00001"))); CHECK(!unit_there(T "/icon-style/made.txt")); unit_free_bytes(100ull << 30);
  theme(1); unit_run("mkdir -p " T "/icon-style/made.txt/x"); remember_made(T "/icon-style", "NEWW00001"); unit_run("rm -r " T "/icon-style/made.txt && yes OLDD00002 | head -n 30000 > " T "/icon-style/made.txt"); remember_made(T "/icon-style", "NEWW00001"); struct stat st; CHECK(!stat(T "/icon-style/made.txt", &st) && st.st_size == 300000);   /* a list too long to read is left whole */
  theme(1); char many[AUTOSTYLE_MAX + 4][16]; for(int i = 0; i < AUTOSTYLE_MAX + 4; i++) { snprintf(many[i], 16, "MANY%05d", i); game(many[i]); } autostyle_pass(0); int n = 0; for(int i = 0; i < AUTOSTYLE_MAX + 4; i++) { char p[PATH_MAX]; snprintf(p, sizeof(p), T "/files" META "%s/icon0.png", many[i]); n += unit_there(p); } CHECK_INT(n, AUTOSTYLE_MAX); status_take_request(); status_apply_begins("t", 1); status_apply_ends("t", 1); autostyle_pass(0); n = 0; for(int i = 0; i < AUTOSTYLE_MAX + 4; i++) { char p[PATH_MAX]; snprintf(p, sizeof(p), T "/files" META "%s/icon0.png", many[i]); n += unit_there(p); } CHECK_INT(n, AUTOSTYLE_MAX + 4);   /* the rest at the next look */
}

static void
put_back(void) {
  theme(1); game("BACK00001"); unit_run("mkdir -p " T "/files" META "BACK00001 && echo mine > " MADE("BACK00001")); strcpy(awaits[0], "BACK00001"); strcpy(awaits[1], "GONE00001"); nawaits = 2;
  autostyle_pass(1000); CHECK(strstr(notes(), "BACK00001 is installing again") != NULL); autostyle_pass(0); CHECK_INT(status_take_request(), 1); CHECK_STR(unit_get(MADE("BACK00001")), "mine\n"); status_apply_begins("t", 1); status_apply_ends("t", 1); autostyle_pass(0); CHECK_INT(status_take_request(), 0);   /* once each install */
  unit_run("rm -r " META "BACK00001"); autostyle_pass(0); game("BACK00001"); unit_put(T "/icon-style/styled.txt", "BACK00001\n"); autostyle_pass(0); CHECK_INT(status_take_request(), 1); CHECK(strcmp(unit_get(MADE("BACK00001")), "mine\n"));   /* the style's own: made again */
  status_apply_begins("t", 1); status_apply_ends("t", 1); size_t n1, n2; uint8_t *a = unit_load(MADE("BACK00001"), &n1); backed.n = 0; picture(50, 50, T "/icon-style/own/BACK00001.png"); autostyle_pass(0); uint8_t *b = unit_load(MADE("BACK00001"), &n2); CHECK(n1 != n2 || memcmp(a, b, n1)); free(a); free(b); CHECK_INT(status_take_request(), 1);   /* from your own picture */
}

static void
devices(int t) {
  char s[96]; for(int i = 0; i < 40; i++) { if(t == 0) { ntried = 0; autostyle_pass(0); } else if(t == 1) { char p[PATH_MAX]; snprintf(p, sizeof(p), META "THRD%05d", i); mkdir(p, 0777); rmdir(p); } else if(t % 2) titles_stamp(s, sizeof(s)); else { autostyle_wait("NEWW00001"); title_name("NEWW00001", s, sizeof(s)); } }
}
static void at_once(void) { theme(1); game("NEWW00001"); unit_threads(6, devices); CHECK(unit_there(MADE("NEWW00001"))); CHECK_STR(unit_get(T "/icon-style/made.txt"), "NEWW00001\n"); }

int main(void) { unit_fresh(); fs_mkdirs(APPMETA_DIR); fs_mkdirs(APP_DIR); unit_run("python3 tests/unit/media.py texture"); picture(64, 64, "/tmp/icon.png"); picture(128, 128, "/tmp/base.png"); RUN(lists); RUN(strings); RUN(names); RUN(waiting); setenv("PS5THEME_TEST_AUTOSTYLE_SETTLE", "0", 1); RUN(drawing); RUN(passes); RUN(can_not); RUN(put_back); RUN(at_once); unit_run("rm -rf " APPMETA_DIR "/* " APP_DIR "/*"); return unit_done(); }
