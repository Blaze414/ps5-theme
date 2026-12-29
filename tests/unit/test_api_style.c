#include "../../src/api_style.c"

#include "web.h"

#define D THEMES_DIR "/t/icon-style"
static void
square(int side, const char *to) { char c[400]; snprintf(c, sizeof(c), "python3 -c \"import sys; sys.path.insert(0, 'tests/unit'); sys.argv = ['x']; import media; open('%s','wb').write(media.png(%d, %d))\"", to, side, side); unit_run(c); }
static void
template(void) {
  unit_fresh(); unit_run("rm -rf " APPMETA_DIR "/* && mkdir -p " APPMETA_DIR " " THEMES_DIR "/t/files && printf 'name=T\\n' > " THEMES_DIR "/t/theme.ini"); setenv("PS5THEME_TEST_AUTOSTYLE_SETTLE", "0", 1);
  ASK("GET /api/theme/icon-style?id=t", 200, "\"auto\":false,\"scale\":0,\"template\":false,\"styledList\":false,\"made\":[],\"own\":[]"); answer_is_json();
  static const int sides[] = { 127, 128, 1024, 1025 }; for(int i = 0; i < 4; i++) { square(sides[i], "/tmp/sq.png"); CHECK_INT(ask_file("PUT /api/theme/icon-style?id=t&part=base", "/tmp/sq.png"), i == 1 || i == 2 ? 200 : 422); }
  square(256, "/tmp/sq.png"); CHECK_INT(ask_file("PUT /api/theme/icon-style?id=t&part=mask", "/tmp/sq.png"), 200); CHECK_INT(ask_file("PUT /api/theme/icon-style?id=t&part=own&title=PPSA01234", "/tmp/sq.png"), 200);
  square(15, "/tmp/sm.png"); CHECK_INT(ask_file("PUT /api/theme/icon-style?id=t&part=own&title=PPSA01234", "/tmp/sm.png"), 422); CHECK_INT(ask_text("PUT /api/theme/icon-style?id=t&part=base", "junk"), 422); CHECK_INT(ask_file("PUT /api/theme/icon-style?id=t&part=what", "/tmp/sq.png"), 400); CHECK_INT(ask_file("PUT /api/theme/icon-style?id=t&part=own&title=../x", "/tmp/sq.png"), 400); CHECK_INT(ask("PUT /api/theme/icon-style?id=t&part=base"), 400); CHECK_INT(ask_file("PUT /api/theme/icon-style?id=no&part=base", "/tmp/sq.png"), 404);
  static const char *const good[] = { "PPSA01234\n", "PPSA01234", "\n", "PPSA01234\n\nCUSA00001\n" }, *const bad[] = { "PPSA0123\n", "PPSA012345\n", "ppsa01234\n", "PPSA01234\r\n", "PPSA 1234", "PPSA01234,CUSA00001" };
  for(int i = 0; i < 4; i++) CHECK_INT(ask_text("PUT /api/theme/icon-style?id=t&part=known", good[i]), 200); for(int i = 0; i < 6; i++) CHECK_INT(ask_text("PUT /api/theme/icon-style?id=t&part=styled", bad[i]), 422);
  CHECK_INT(ask_text("PUT /api/theme/icon-style?id=t&part=styled", "PPSA01234\n"), 200); unit_length = (128 << 10) + 1; CHECK_INT(ask_with("PUT /api/theme/icon-style?id=t&part=known", "x", 1), 413); unit_length = -1;
  ASK("GET /api/theme/icon-style?id=t", 200, "\"template\":true,\"styledList\":true,\"made\":[],\"own\":[\"PPSA01234\"]"); ASK("GET /api/theme/icon-style?id=t&own=PPSA01234", 200, "PNG"); ASK("GET /api/theme/icon-style?id=t&own=..", 400, "own"); ASK("GET /api/theme/icon-style?id=t&part=mask", 200, "PNG"); ASK("GET /api/theme/icon-style?id=t&part=known", 400, "part"); ASK("GET /api/theme/icon-style?id=no", 404, "no such");
}

static void
settings(void) {
  static const char *const bad[] = { "auto=2", "auto=x", "scale=39", "scale=101", "clear=2", "scale=4x" }; for(int i = 0; i < 6; i++) { char u[100]; snprintf(u, sizeof(u), "POST /api/theme/icon-style?id=t&%s", bad[i]); ASK(u, 400, "auto 0 or 1"); }
  ASK("POST /api/theme/icon-style?id=t&auto=1", 200, "ok"); CHECK_STR(unit_get(D "/style.ini"), "auto=1\nscale=72\n"); ASK("POST /api/theme/icon-style?id=t&scale=40", 200, "ok"); CHECK_STR(unit_get(D "/style.ini"), "auto=1\nscale=40\n"); ASK("POST /api/theme/icon-style?id=no&auto=1", 404, "no such");
  unit_run("echo PPSA01234 > " D "/made.txt && echo x > " D "/own/CUSA00001.png && echo x > " D "/own/keep.txt && mkdir -p " THEMES_DIR "/t/files" APPMETA_DIR "/CUSA00001 && echo x > " THEMES_DIR "/t/files" APPMETA_DIR "/CUSA00001/icon0.png"); ASK("GET /api/theme/icon-style?id=t", 200, "\"made\":[\"PPSA01234\"]");
  ASK("POST /api/theme/icon-style?id=t&forget=PPSA01234", 200, "ok"); CHECK(!unit_there(D "/own/PPSA01234.png")); ASK("POST /api/theme/icon-style?id=t&forget=PPSA01234", 200, "ok"); ASK("POST /api/theme/icon-style?id=t&forget=../../x", 400, "forget");
  unit_run("echo x > " D "/own/PPSA01234.png"); ASK("POST /api/theme/icon-style?id=t&auto=0&clear=1", 200, "ok"); CHECK(!unit_there(D "/made.txt") && !unit_there(D "/styled.txt") && !unit_there(D "/own/PPSA01234.png")); CHECK(unit_there(D "/own/CUSA00001.png"));   /* its icon is in the theme still: kept */
  unit_run("rm " D "/own/keep.txt " THEMES_DIR "/t/files" APPMETA_DIR "/CUSA00001/icon0.png"); ASK("POST /api/theme/icon-style?id=t&clear=1", 200, "ok"); CHECK(!unit_there(D "/own"));
}

static void
notes(void) {
  static const struct { const char *q; int st; const char *says; } all[] = { { "note=start&total=1", 200, "styling 1 icon in" }, { "note=start&total=5", 200, "styling 5 icons in" }, { "note=start&total=1&auto=1&title=PPSA01234", 200, "icon of PPSA01234" }, { "note=start&total=2&auto=1", 200, "2 games and apps" }, { "note=step&n=1&total=5", 200, NULL }, { "note=stopped&n=3&failed=1&total=5", 200, "2 of 5" },
    { "note=done&n=5&total=5", 200, "5 icons styled. Apply" }, { "note=done&n=5&failed=1&total=5", 200, "1 could not" }, { "note=done&n=5&failed=5&total=5", 200, "no icon could" }, { "note=done&n=5&total=5&auto=1", 200, NULL }, { "note=what&total=1", 400, NULL }, { "note=start", 400, NULL }, { "note=start&total=0", 400, NULL }, { "note=start&total=100001", 400, NULL }, { "note=start&total=5&n=6", 400, NULL }, { "note=start&total=5&failed=6", 400, NULL }, { "note=start&total=5&n=-1", 400, NULL }, { "note=start&total=1&title=x%25n", 400, NULL } };
  for(size_t i = 0; i < sizeof(all) / sizeof(*all); i++) { char u[200]; unlink("/tmp/notifications.txt"); snprintf(u, sizeof(u), "POST /api/theme/icon-style?id=t&%s", all[i].q); ASK(u, all[i].st, ""); const char *g = unit_get("/tmp/notifications.txt"); if(all[i].says ? !strstr(g, all[i].says) : strcmp(g, "(none)")) printf("  %s: %s\n", all[i].q, g); CHECK(all[i].says ? strstr(g, all[i].says) != NULL : !strcmp(g, "(none)")); }
}

int main(void) { signal(SIGPIPE, SIG_IGN); RUN(template); RUN(settings); RUN(notes); free(unit_answer); return unit_done(); }
