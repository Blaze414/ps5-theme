#include "../../src/theme.c"

#include "unit.h"

#define INI THEMES_DIR "/t/theme.ini"

static void
names(void) {
  static const char *const good[] = { "a", "Night_2-b", "0", "NONE", "none1",
    "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" /* 64 */ };
  static const char *const bad[] = { "", "none", ".", "..", "a/b", "a b", "a.b", "é", "a\n", "../x", "a%", "\x7f",
    "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" /* 65 */ };
  for(size_t i = 0; i < sizeof(good) / sizeof(*good); i++) CHECK(theme_name_valid(good[i]));
  for(size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) { if(theme_name_valid(bad[i])) printf("  taken: %s\n", bad[i]); CHECK(!theme_name_valid(bad[i])); }
}

static void
firmwares(void) {
  CHECK(fw_matches("any", "13.42"));
  CHECK(fw_matches("13.42", "13.42"));
  CHECK(fw_matches("12.00, 13.42", "13.42"));
  CHECK(fw_matches(" ,,13.42 ", "13.42"));
  CHECK(!fw_matches("13.4", "13.42"));
  CHECK(!fw_matches("13.420", "13.42"));
  CHECK(!fw_matches("113.42", "13.42"));
  CHECK(!fw_matches("", "13.42"));
  CHECK(!fw_matches(",", ""));
  CHECK(!fw_matches("Any", "13.42"));
  char fw[16];
  setenv("FAKE_FW", "0x09600000", 1);
  fw_string(fw, sizeof(fw)); CHECK_STR(fw, "9.60");
  setenv("FAKE_FW", "0x13000000", 1);
  fw_string(fw, sizeof(fw)); CHECK_STR(fw, "13.00");
  setenv("FAKE_FW", "0", 1);
  fw_string(fw, sizeof(fw)); CHECK_STR(fw, "unknown");
  unsetenv("FAKE_FW");
}

static void
where_a_theme_may_reach(void) {
  static const char *const in[] = { "/system_ex/rnps/apps/X/a.png", "/system_ex/vsh_asset/x.rco", "/mnt/rnps/apps/x",
    "/user/appmeta/PPSA00001/icon0.png", "/user/app/PPSA00001/sce_sys/icon0.png", "/preinst/common/font/SST.otf",
    "/system/vsh_asset/a.dds", CONCEPTMETA_DIR "/123/a.png" };
  static const char *const out[] = { "", "/", "/etc/passwd", "/system_ex/rnps/appsX/a", "/system_ex/rnps/apps", "system_ex/rnps/apps/a",
    "/system_ex/rnps/apps/../../../etc/x", "/system_ex/rnps/apps/./a", "/system_ex/rnps/apps//a", "/user/app/PPSA00001/eboot.bin",
    "/user/app/PPSA00001/sce_sysx/a.png", "/user/app/" TITLE_ID "/sce_sys/icon0.png", "/user/app//sce_sys/a.png",
    "/system/common/lib/a", "/data/x", "/user/appmetax/a" };
  for(size_t i = 0; i < sizeof(in) / sizeof(*in); i++) { if(!target_allowed(in[i])) printf("  refused: %s\n", in[i]); CHECK(target_allowed(in[i])); }
  for(size_t i = 0; i < sizeof(out) / sizeof(*out); i++) { if(target_allowed(out[i])) printf("  allowed: %s\n", out[i]); CHECK(!target_allowed(out[i])); }
  for(size_t i = 0; i < NPREFIXES; i++) CHECK(theme_folder(i) && theme_folder(i)[strlen(theme_folder(i)) - 1] == '/');
  CHECK(!theme_folder(NPREFIXES));
  CHECK(title_target("/user/appmeta/X") && title_target("/user/app/X/sce_sys") && title_target(CATALOG_DIR "/appmeta/X"));
  CHECK(!title_target("/user/appmeta") && !title_target("/user"));
  CHECK(font_target("/preinst/common/font") && font_target("/preinst/common/font/a") && !font_target("/preinst/common/fonts"));
  CHECK(artwork_target("/system/vsh_asset") && !artwork_target("/system/vsh_assets"));
  CHECK(home_view_only("/preinst/common/font") && home_view_only("/user/appmeta/X") && !home_view_only("/system/vsh_asset"));
}

/* A real file, and one whose real place is elsewhere. */
static void
links_out(void) {
  unit_run("mkdir -p /system_ex/vsh_asset/unit && echo x > /system_ex/vsh_asset/unit/a.png && ln -sf /etc/passwd /system_ex/vsh_asset/unit/link.png && ln -sf a.png /system_ex/vsh_asset/unit/near.png");
  CHECK(asset_path_valid("/system_ex/vsh_asset/unit/a.png"));
  CHECK(asset_path_valid("/system_ex/vsh_asset/unit/near.png"));
  CHECK(!asset_path_valid("/system_ex/vsh_asset/unit/link.png"));
  CHECK(!asset_path_valid("/system_ex/vsh_asset/unit"));
  CHECK(!asset_path_valid("/system_ex/vsh_asset/unit/none.png"));
  CHECK(!asset_path_valid(""));
  char longest[600] = "/system_ex/vsh_asset/unit/";
  memset(longest + 26, 'a', 520);
  CHECK(!asset_path_valid(longest));
  char out[PATH_MAX];
  unit_fresh();
  stock_path("/system_ex/vsh_asset/unit/a.png", out, sizeof(out));
  CHECK_STR(out, "/system_ex/vsh_asset/unit/a.png");
  unit_run("mkdir -p " STOCK_DIR "/13.42/system_ex/vsh_asset/unit && echo y > " STOCK_DIR "/13.42/system_ex/vsh_asset/unit/a.png");
  stock_path("/system_ex/vsh_asset/unit/a.png", out, sizeof(out));
  CHECK_STR(out, STOCK_DIR "/13.42/system_ex/vsh_asset/unit/a.png");
  unit_run("rm -r /system_ex/vsh_asset/unit");
}

static void
ini_values(void) {
  unit_run("mkdir -p " THEMES_DIR "/t");
  char v[128];
  unit_put(INI, "name=A=B\r\nnames=no\nempty=\n name=spaced\nlast=end");
  CHECK_INT(read_ini_value(INI, "name", v, sizeof(v)), 0); CHECK_STR(v, "A=B");
  CHECK_INT(read_ini_value(INI, "empty", v, sizeof(v)), 0); CHECK_STR(v, "");
  CHECK_INT(read_ini_value(INI, "last", v, sizeof(v)), 0); CHECK_STR(v, "end");
  CHECK_INT(read_ini_value(INI, "nam", v, sizeof(v)), -1);
  CHECK_INT(read_ini_value(INI, "gone", v, sizeof(v)), -1);
  CHECK_INT(read_ini_value(THEMES_DIR "/none", "name", v, sizeof(v)), -1);
  char small[4];
  CHECK_INT(read_ini_value(INI, "last", small, sizeof(small)), 0); CHECK_STR(small, "end");
  theme_title("t", v, sizeof(v)); CHECK_STR(v, "A=B");
  theme_title("nobody", v, sizeof(v)); CHECK_STR(v, "nobody");
  /* A line longer than is read at once: its rest is never taken for a line of its own. */
  char big[600];
  memset(big, 'x', sizeof(big));
  memcpy(big, "junk=", 5);
  memcpy(big + 255, "gain=9\n", 8);
  unit_put(INI, big);
  CHECK_INT(read_ini_value(INI, "gain", v, sizeof(v)), -1);
}

static int
in_range(const music_settings_t *m) {
  int ok = m->gain >= GAIN_MIN && m->gain <= GAIN_MAX && m->start_ms >= 0 && m->start_ms <= MUSIC_MAX_MS &&
           (!m->end_ms || (m->end_ms > m->start_ms && m->end_ms <= MUSIC_MAX_MS)) && m->play_from_ms >= -1 &&
           (m->play_from_ms < 0 || (m->play_from_ms >= m->start_ms && (!m->end_ms || m->play_from_ms < m->end_ms))) &&
           ((m->loop_start_ms == -1 && m->loop_end_ms == -1) || (m->loop_start_ms >= 0 && (!m->loop_end_ms || m->loop_end_ms > m->loop_start_ms))) &&
           m->blend_ms >= 0 && m->blend_ms <= BLEND_MAX_MS && m->tracks >= 1 && m->tracks <= MUSIC_MAX_TRACKS &&
           music_order_valid(m->order) && music_loop_valid(m->loop) && music_loop_valid(m->between) && music_end_mode_valid(m->end_mode);
  for(int i = 0; ok && i < m->tracks; i++) ok = m->seq[i] >= 1 && m->seq[i] <= MUSIC_MAX_TRACKS;
  for(int i = 0; ok && i < MUSIC_MAX_TRACKS; i++) ok = m->track_start_ms[i] >= 0 && (!m->track_end_ms[i] || m->track_end_ms[i] > m->track_start_ms[i]);
  return ok;
}

static void
music_defaults_and_bad_values(void) {
  music_settings_t m;
  read_music_settings("nobody", &m);
  CHECK(in_range(&m));
  CHECK_INT(m.gain, 0); CHECK_INT(m.blend_ms, 2000); CHECK_INT(m.tracks, 1); CHECK_INT(m.seq[0], 1); CHECK_INT(m.play_from_ms, -1);
  CHECK_STR(m.order, "music"); CHECK_STR(m.loop, "crossfade"); CHECK_STR(m.end_mode, "loop-all");
  static const char *const files[] = {
    "music_gain=99\nmusic_start=5000\nmusic_end=5000\nmusic_blend=-4\nmusic_sequence=0,9,,,x,3\nmusic_loop=boo\n",
    "music_gain=-99\nmusic_start=-1\nmusic_end=99999999999999\nmusic_play_from=3599999\nmusic_loop_start=7\nmusic_loop_end=7\n",
    "music_start=3600000\nmusic_end=1\nmusic_play_from=1\nmusic_sequence=\nmusic_order=alternate\n",
    "music_sequence=8,7,6,5,4,3,2,1,1,1,1,1\nmusic2_start=9\nmusic2_end=3\nmusic8_end=-2\n",
    "music_loop_start=1\nmusic_loop_end=0\nmusic_order=loop-first\nmusic_between=\nmusic_end_mode=\n",
    "music_sequence=-1,2147483648,99999999999999999999,2\nmusic_gain=abc\n", "\n\n\n====\n=\n", "" };
  for(size_t i = 0; i < sizeof(files) / sizeof(*files); i++) {
    unit_put(INI, files[i]);
    read_music_settings("t", &m);
    if(!in_range(&m)) printf("  settings %zu are out of range\n", i);
    CHECK(in_range(&m));
  }
  unit_put(INI, files[3]);
  read_music_settings("t", &m);
  CHECK_INT(m.tracks, 8); CHECK_INT(m.seq[0], 8); CHECK_INT(m.seq[7], 1);
  unit_put(INI, files[0]);
  read_music_settings("t", &m);
  CHECK_INT(m.tracks, 1); CHECK_INT(m.seq[0], 3); CHECK_INT(m.end_ms, 0);
}

/* What is written reads back the same, for every setting at its ends. */
static void
written_and_read_back(void) {
  music_settings_t m, r;
  memset(&m, 0, sizeof(m));
  m.gain = GAIN_MIN; m.start_ms = 3599990; m.end_ms = 3600000; m.play_from_ms = 3599995;
  m.loop_start_ms = 3599991; m.loop_end_ms = 3599999; m.blend_ms = BLEND_MAX_MS; m.tracks = MUSIC_MAX_TRACKS;
  snprintf(m.order, sizeof(m.order), "music-first"); snprintf(m.loop, sizeof(m.loop), "cut");
  snprintf(m.between, sizeof(m.between), "fade"); snprintf(m.end_mode, sizeof(m.end_mode), "loop-last");
  for(int i = 0; i < MUSIC_MAX_TRACKS; i++) { m.seq[i] = MUSIC_MAX_TRACKS - i; m.track_start_ms[i] = 3599990; m.track_end_ms[i] = 3600000; }
  char name[65];
  memset(name, 'n', 64); name[64] = 0;
  CHECK_INT(write_theme_ini("t", name, "9.00, 9.60, 10.01, 13.42", &m), 0);
  read_music_settings("t", &r);
  CHECK(in_range(&r));
  CHECK_INT(r.gain, m.gain); CHECK_INT(r.start_ms, m.start_ms); CHECK_INT(r.end_ms, m.end_ms); CHECK_INT(r.play_from_ms, m.play_from_ms);
  CHECK_INT(r.loop_start_ms, m.loop_start_ms); CHECK_INT(r.loop_end_ms, m.loop_end_ms); CHECK_INT(r.blend_ms, m.blend_ms);
  CHECK_INT(r.tracks, m.tracks); CHECK(!memcmp(r.seq, m.seq, sizeof(m.seq)));
  CHECK(!memcmp(r.track_start_ms, m.track_start_ms, sizeof(m.track_start_ms)) && !memcmp(r.track_end_ms, m.track_end_ms, sizeof(m.track_end_ms)));
  CHECK_STR(r.order, m.order); CHECK_STR(r.loop, m.loop); CHECK_STR(r.between, m.between); CHECK_STR(r.end_mode, m.end_mode);
  CHECK_INT(write_theme_ini("t", "New", NULL, NULL), 0);   /* the rest stays */
  char v[64];
  read_ini_value(INI, "fw", v, sizeof(v)); CHECK_STR(v, "9.00, 9.60, 10.01, 13.42");
  read_music_settings("t", &r); CHECK_INT(r.gain, GAIN_MIN);
  char huge[2000];
  memset(huge, 'h', sizeof(huge) - 1); huge[sizeof(huge) - 1] = 0;
  char before[2000];
  snprintf(before, sizeof(before), "%s", unit_get(INI));
  CHECK_INT(write_theme_ini("t", huge, NULL, NULL), -1);   /* too long: refused, the file as it was */
  CHECK_STR(unit_get(INI), before);
  unit_free_bytes(1000);
  write_theme_ini("t", "Full", NULL, NULL);
  unit_free_bytes(100ull << 30);
  CHECK(!strcmp(unit_get(INI), before) || strstr(unit_get(INI), "name=Full\n"));   /* whole, whichever */
  CHECK(write_theme_ini("no/../../x", "a", NULL, NULL));
}

static void
small_things(void) {
  char f[24];
  music_source_file(1, f, sizeof(f)); CHECK_STR(f, "music.wav");
  music_source_file(0, f, sizeof(f)); CHECK_STR(f, "music.wav");
  music_source_file(8, f, sizeof(f)); CHECK_STR(f, "music8.wav");
  CHECK(!music_loop_valid("") && !music_order_valid("") && !music_end_mode_valid("loop"));
  asset_listing_path(f, sizeof(f));   /* cut to size, never past it */
  CHECK_INT(strlen(f), sizeof(f) - 1);
}

int
main(void) {
  RUN(names);
  RUN(firmwares);
  RUN(where_a_theme_may_reach);
  RUN(links_out);
  RUN(ini_values);
  RUN(music_defaults_and_bad_values);
  RUN(written_and_read_back);
  RUN(small_things);
  return unit_done();
}
