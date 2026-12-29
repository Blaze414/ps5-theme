#include "../../src/api_console.c"

#include "web.h"

static void
words(void) {
  CHECK_INT(stristr("Hello", "LL"), 1); CHECK_INT(stristr("Hello", "x"), 0); CHECK_INT(stristr("", "x"), 0); CHECK_INT(stristr("ab", "abc"), 0);
  CHECK_INT(kind_in_list("image,svg", "svg"), 1); CHECK_INT(kind_in_list("image,svg", "sv"), 0); CHECK_INT(kind_in_list("image", "image,svg"), 0); CHECK_INT(kind_in_list("", "a"), 0); CHECK_INT(kind_in_list(",,a", "a"), 1); CHECK_INT(kind_in_list("a,", "a"), 1);
  CHECK_INT(title_id_at("PPSA01234/"), 1); CHECK_INT(title_id_at("PPSA012345"), 0); CHECK_INT(title_id_at("PPS101234"), 0); CHECK_INT(title_id_at("PPSA0123"), 0); CHECK_INT(title_id_at(""), 0);
  static const char *const no[] = { "", "iconid_", "iconid_A", "iconid_a.b", "iconid_a/b", "xiconid_a" }; for(int i = 0; i < 6; i++) CHECK_INT(ui_icon_id(no[i]), 0); CHECK_INT(ui_icon_id("iconid_a_1"), 1);
}

static void
concepts(void) {
  concept_t *c = calloc(MAX_CONCEPTS, sizeof(*c)); char run[4097];
#define KEY CONCEPTMETA_DIR "/"
  static const struct { const char *s; int n; const char *concept, *title; } all[] = { { "titleId=PPSA01968" KEY "234585/icon0.png", 1, "234585", "PPSA01968" }, { KEY "1/a", 0, 0, 0 }, { "PPSA01968" KEY "/a", 0, 0, 0 }, { "PPSA01968" KEY "12", 0, 0, 0 }, { "PPSA01968" KEY "1234567890123456/a", 0, 0, 0 }, { "PPSA01968 CUSA00001" KEY "7/a", 1, "7", "CUSA00001" }, { "XPPSA01968" KEY "7/a", 0, 0, 0 } };
  for(size_t i = 0; i < sizeof(all) / sizeof(*all); i++) { strcpy(run, all[i].s); int n = concepts_in_run(run, strlen(run), c, 0); CHECK_INT(n, all[i].n); if(n) { CHECK_STR(c[0].concept, all[i].concept); CHECK_STR(c[0].title, all[i].title); } }
  unit_run("mkdir -p /system_data/priv/mms"); unlink(APP_DB); CHECK_INT(title_concepts(c), 0); ASK("GET /api/app-db", 404, "");
  unit_run("python3 -c \"import os; k='" KEY "'; d=b'\\0'.join(b'PPSA%05d' % i + k.encode() + b'%d/icon0.png' % (i // 2) for i in range(400)); open('" APP_DB "','wb').write(os.urandom(70000) + d + b'x' * 9000 + b'CUSA00001' + k.encode() + b'99999/a' + d)\"");
  int n = title_concepts(c); CHECK_INT(n, MAX_CONCEPTS); for(int i = 1; i < n; i++) CHECK(cmp_concept(&c[i - 1], &c[i]) < 0); ASK("GET /api/app-db", 200, ""); CHECK(unit_answer_len > 70000);
  unit_run("python3 -c \"k='" KEY "'; open('" APP_DB "','w').write('x' * 4090 + 'CUSA00001' + k + '99999/a')\""); CHECK_INT(title_concepts(c), 1); CHECK_STR(c[0].concept, "99999");   /* across two readings */
  free(c);
}

static void
look(void) {
  char o[16]; uint8_t b[256] = {0};
  unit_run("mkdir -p /system_data/settings"); unlink(SYSREG_FILE); console_look(o, sizeof(o)); CHECK_STR(o, "");
  for(int v = 0; v < 6; v++) for(int r = 0; r < 16; r += 5) {
    memset(b, 0, sizeof(b)); uint8_t e[16] = {0}; memcpy(e, look_entry, 6); e[8] = (uint8_t)v;
    int clash = 0; for(int i = 0; i < 16; i++) { uint8_t x = sysreg_xor[(i + r) & 15]; clash |= e[i] == x; b[48 + i] = e[i] ? e[i] ^ x : 0; }
    if(clash) continue;   /* (a byte that would come out as 0 is stored otherwise) */
    CHECK_INT(sysreg_look(b, sizeof(b)), v < 5 ? v : -1); unit_save("/tmp/sysreg", b, sizeof(b)); fs_mkdirs("/data/ps5-theme"); unit_run("mv /tmp/sysreg " SYSREG_FILE); console_look(o, sizeof(o)); CHECK_STR(o, v < 5 ? look_names[v] : "");
  }
  for(size_t n = 0; n < 70; n++) { uint8_t *c = malloc(n + !n); memcpy(c, b, n); sysreg_look(c, n); free(c); }
  CHECK_INT(sysreg_look(b, 0), -1); unlink(SYSREG_FILE); console_look(o, sizeof(o)); CHECK_STR(o, "");
}

static void
assets(void) {
  char listing[PATH_MAX]; unit_fresh(); fs_mkdirs(DUMP_DIR); asset_listing_path(listing, sizeof(listing)); ASK("GET /api/assets", 404, "listing");
  unit_run("rm -rf /user/appmeta/* && mkdir -p /user/appmeta/PPSA01234 && echo hi > /user/appmeta/PPSA01234/icon0.png && echo '{}' > /user/appmeta/PPSA01234/param.json && echo x > /user/appmeta/PPSA01234/.h.png && ln -sf /etc/passwd /user/appmeta/PPSA01234/l.png");
  unit_put(listing, "        12 /system_ex/vsh_asset/One.png\n        13 /system_ex/vsh_asset/two.sprx\nnonsense\n\n        14 /system_ex/vsh_asset/three.dds\n");
  ASK("GET /api/assets", 200, "{\"path\":\"/system_ex/vsh_asset/One.png\",\"size\":12,\"kind\":\"image\"}"); CHECK(said("/user/appmeta/PPSA01234/icon0.png\",\"size\":3")); CHECK(!said("two.sprx") && !said("l.png") && !said(".h.png")); answer_is_json();
  ASK("GET /api/assets?q=ONE.", 200, "One.png"); CHECK(!said("icon0")); ASK("GET /api/assets?kind=texture", 200, "three.dds"); CHECK(!said("One.png")); ASK("GET /api/assets?limit=1", 200, "\"truncated\":true"); answer_is_json(); static const char *const lim[] = { "0", "-5", "x", "99999999999999" }; for(int i = 0; i < 4; i++) { char u[80]; snprintf(u, sizeof(u), "GET /api/assets?limit=%s", lim[i]); ASK(u, 200, "assets"); answer_is_json(); }
  ASK("GET /api/asset?path=/user/appmeta/PPSA01234/icon0.png", 200, "hi"); ASK("GET /api/asset?path=/user/appmeta/PPSA01234/param.json", 200, "{}");
  /* a system tile's name; no other JSON of the system's */
  unit_run("mkdir -p /system_ex/rnps/apps/NPXS40037/appdb/default && echo '{}' > /system_ex/rnps/apps/NPXS40037/appdb/default/param.json && echo '{}' > /system_ex/rnps/apps/NPXS40037/appdb/default/other.json && echo '{}' > /system_ex/rnps/apps/NPXS40037/param.json");
  ASK("GET /api/asset?path=/system_ex/rnps/apps/NPXS40037/appdb/default/param.json", 200, "{}"); ASK("GET /api/asset?path=/system_ex/rnps/apps/NPXS40037/appdb/default/other.json", 403, "themable"); ASK("GET /api/asset?path=/system_ex/rnps/apps/NPXS40037/param.json", 403, "themable");
  static const char *const no[] = { "", "/etc/passwd", "/user/appmeta/PPSA01234/l.png", "/user/appmeta/PPSA01234", "/user/appmeta/../../etc/passwd", "/user/appmeta/PPSA01234/none.png" }; for(int i = 0; i < 6; i++) { char u[200]; snprintf(u, sizeof(u), "GET /api/asset?path=%s", no[i]); ASK(u, 403, "themable"); }
}

static void
pictures(void) {
  unit_run("cp /tmp/media/texture/ok-bc7.dds /user/appmeta/PPSA01234/pic0.dds && mkdir -p /system_ex/vsh_asset && cp /tmp/media/rco/stock.rco " UI_RCO " && mkdir -p " THEMES_DIR "/t/files/user/appmeta/PPSA01234 " THEMES_DIR "/t/files/system_ex/vsh_asset && cp /tmp/media/texture/ok-bc1.dds " THEMES_DIR "/t/files/user/appmeta/PPSA01234/pic0.dds");
#define PIC "/user/appmeta/PPSA01234/pic0.dds"
  ASK("GET /api/asset/picture?path=" PIC, 200, ""); uint32_t w = (uint8_t)unit_answer[0], h = (uint8_t)unit_answer[4]; CHECK_INT(unit_answer_len, 8 + (size_t)w * h * 4); ASK("GET /api/asset/picture?path=" PIC "&width=8192", 200, ""); static const char *const wide[] = { "-1", "8193", "x" }; for(int i = 0; i < 3; i++) { char u[120]; snprintf(u, sizeof(u), "GET /api/asset/picture?path=" PIC "&width=%s", wide[i]); ASK(u, 400, "width"); memmove(u + 9, "theme", 5); snprintf(u, sizeof(u), "GET /api/theme/picture?id=t&path=" PIC "&width=%s", wide[i]); ASK(u, 400, "width"); }
  ASK("GET /api/asset/picture?path=/etc/passwd", 403, "texture"); ASK("GET /api/asset/picture?path=/user/appmeta/PPSA01234/icon0.png", 403, "texture"); ASK("GET /api/theme/picture?id=t&path=" PIC, 200, ""); ASK("GET /api/theme/picture?id=t&path=/user/appmeta/PPSA01234/pic1.dds", 404, "no such"); ASK("GET /api/theme/picture?id=no&path=" PIC, 404, "no such");
  unit_run("echo junk > " THEMES_DIR "/t/files" PIC); ASK("GET /api/theme/picture?id=t&path=" PIC, 422, "drawn"); ASK("GET /api/asset/texture?path=" PIC, 200, "BC7"); answer_is_json(); ASK("GET /api/asset/texture?path=/etc/passwd", 403, "");
  ASK("GET /api/ui-icon?id=iconid_home", 200, "<svg"); ASK("GET /api/ui-icon?id=iconid_nothere", 404, "no such"); ASK("GET /api/ui-icon?id=../x", 400, "icon"); ASK("GET /api/theme/ui-icon?id=t&icon=iconid_home", 200, "<svg"); ASK("GET /api/theme/ui-icon?id=t&icon=x", 400, "icon"); ASK("GET /api/theme/ui-icon?id=no&icon=iconid_home", 404, "no such");
  ASK("GET /api/asset/audio?path=/etc/passwd", 403, "sound"); unit_run("echo junk > /system_ex/vsh_asset/u.wav"); ASK("GET /api/asset/audio?path=/system_ex/vsh_asset/u.wav", 422, "cannot");
  unit_run("rm -rf " PROFILE_DIR); ASK("GET /api/avatar", 404, "no profile"); unit_run("mkdir -p " PROFILE_DIR "/0x1A2B3C4D " PROFILE_DIR "/0xBAD && echo pic > " PROFILE_DIR "/0x1A2B3C4D/avatar.png && echo no > " PROFILE_DIR "/0xBAD/avatar.png"); ASK("GET /api/avatar", 200, "pic"); ASK("GET /api/avatar?user=1a2b3c4d", 200, "pic"); ASK("GET /api/avatar?user=00000000", 404, "no profile"); static const char *const u8[] = { "1a2b3c4", "1a2b3c4d5", "../../..", "1a2b3c4g" }; for(int i = 0; i < 4; i++) { char u[80]; snprintf(u, sizeof(u), "GET /api/avatar?user=%s", u8[i]); ASK(u, 400, "hex"); }
}

static atomic_int bad;
static void devices(int t) { char o[16]; for(int i = 0; i < 6; i++) { if(t % 2) { if(ask("GET /api/asset/picture?path=" PIC) != 200) atomic_fetch_add(&bad, 1); } else { console_look(o, sizeof(o)); if(ask("GET /api/assets") != 200) atomic_fetch_add(&bad, 1); } } free(unit_answer); unit_answer = NULL; }
static void at_once(void) { unit_threads(6, devices); CHECK_INT(atomic_load(&bad), 0); }

int main(void) { signal(SIGPIPE, SIG_IGN); unit_run("python3 tests/unit/media.py texture rco"); RUN(words); RUN(concepts); RUN(look); RUN(assets); RUN(pictures); RUN(at_once); unit_run("rm -rf /user/appmeta/PPSA01234"); free(unit_answer); return unit_done(); }
