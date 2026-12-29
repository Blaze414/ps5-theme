#include "../../src/api_mix.c"

#include "web.h"

#define ICON "/user/appmeta/PPSA01234/icon0.png"
static void
themes(void) {
  unit_fresh(); unit_run("mkdir -p /user/appmeta/PPSA01234 /user/appmeta/CUSA00001 && echo 1 > " ICON " && echo 1 > /user/appmeta/PPSA01234/pic0.png && echo 1 > /user/appmeta/CUSA00001/icon0.png");
  unit_run("for t in a b; do d=" THEMES_DIR "/$t; mkdir -p $d/files/user/appmeta/PPSA01234 $d/icon-style/own $d/sources; printf 'name=%s\\nmusic_gain=5\\n' $t > $d/theme.ini; echo $t > $d/files" ICON "; echo $t > $d/preview.jpg; echo $t > $d/music.wav; echo $t > $d/music8.wav; echo $t > $d/icon-style/base.png; echo $t > $d/icon-style/own/PPSA01234.png; done");
  char s[PATH_MAX], c[PATH_MAX + 20]; source_path("b", ICON, s, sizeof(s)); snprintf(c, sizeof(c), "echo src > %s", s); unit_run(c);
}
static int mix(const char *list) { unit_run("rm -rf " THEMES_DIR "/m"); int st = ask_text("POST /api/themes/mix?id=m&name=M%0Ax", list); CHECK_INT(unit_there(THEMES_DIR "/m"), st == 200); CHECK(!unit_there(THEMES_DIR "/.mix-m")); return st; }
static void
parts(void) {
  themes();
  CHECK_INT(mix("file\ta\t" ICON "\r\nmusic\tb\t1\nmusic\ta\t8\nsource\tb\t" ICON "\nsettings\tb\npreview\ta\n\nstyle\tb\nown\ta\tPPSA01234"), 200); CHECK(said("\"files\":1"));
  CHECK_STR(unit_get(THEMES_DIR "/m/files" ICON), "a\n"); CHECK_STR(unit_get(THEMES_DIR "/m/music.wav"), "b\n"); CHECK_STR(unit_get(THEMES_DIR "/m/music8.wav"), "a\n"); CHECK_STR(unit_get(THEMES_DIR "/m/preview.jpg"), "a\n"); CHECK_STR(unit_get(THEMES_DIR "/m/icon-style/base.png"), "b\n"); CHECK_STR(unit_get(THEMES_DIR "/m/icon-style/own/PPSA01234.png"), "a\n");
  CHECK(strstr(unit_get(THEMES_DIR "/m/theme.ini"), "name=M x\n") && strstr(unit_get(THEMES_DIR "/m/theme.ini"), "music_gain=5\n"));
  CHECK_INT(mix("\n"), 200); CHECK_INT(mix("file\ta\t" ICON "\nfile\tb\t" ICON), 200); CHECK_STR(unit_get(THEMES_DIR "/m/files" ICON), "b\n");   /* the last one said */
}
static void
refused(void) {
  static const char *const bad[] = { "file", "file\t", "file\ta", "file\tnone\t" ICON, "file\t..\t" ICON, "file\tm\t" ICON, "file\ta\t/etc/passwd", "file\ta\t/user/appmeta/../../etc/passwd", "file\ta\t/user/appmeta/PPSA01234/param.json", "file\ta\t/user/appmeta/PPSA01234/pic0.png", "source\ta\t" ICON, "music\ta\t0", "music\ta\t9", "music\ta\t2", "music\ta\t1x", "music\ta\t", "music\ta",
    "settings\ta\tx", "own\ta\tPPSA0123", "own\ta\t../a.png1", "own\ta\tPPSA09999", "what\ta", "\ta", "x" };
  for(size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) { char l[300]; snprintf(l, sizeof(l), "preview\ta\n%s\n", bad[i]); CHECK_INT(mix(l), 422); CHECK(said("line 2")); answer_is_json(); }
  unit_run("ln -sf /etc/passwd " THEMES_DIR "/a/files/user/appmeta/PPSA01234/pic0.png && ln -sfn /etc " THEMES_DIR "/a/files/user/appmeta/CUSA00001 && ln -sf /etc/passwd " THEMES_DIR "/a/music2.wav");
  CHECK_INT(mix("file\ta\t/user/appmeta/PPSA01234/pic0.png"), 422); CHECK_INT(mix("file\ta\t/user/appmeta/CUSA00001/icon0.png"), 422); CHECK_INT(mix("music\ta\t2"), 422);
  ASK("POST /api/themes/mix?id=m", 400, "nothing"); ASK("POST /api/themes/mix?id=a%2Fb", 400, "id"); CHECK_INT(ask_text("POST /api/themes/mix?id=a", "preview\tb"), 409);
  unit_length = 2l << 20; CHECK_INT(ask_with("POST /api/themes/mix?id=m", "x", 1), 413); unit_length = -1;
  char *many = malloc(11 * 8194); int at = 0; for(int i = 0; i < 8193; i++) at += sprintf(many + at, "preview\ta\n"); CHECK_INT(mix(many), 422); CHECK(said("8192")); many[at - 10] = 0; CHECK_INT(mix(many), 200); free(many);
  CHECK_INT(ask_with("POST /api/themes/mix?id=nul", "preview\ta\0junk", 14), 200);
}
static void
full(void) { unit_free_bytes(0); int st = mix("file\ta\t" ICON); unit_free_bytes(100ull << 30); CHECK_INT(st, 507); }

int main(void) { signal(SIGPIPE, SIG_IGN); RUN(parts); RUN(refused); RUN(full);  unit_run("rm -rf /user/appmeta/PPSA01234 /user/appmeta/CUSA00001"); free(unit_answer); return unit_done(); }
