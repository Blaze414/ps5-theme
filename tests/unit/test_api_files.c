#include "../../src/api_files.c"

#include "web.h"

#define P "/tmp/media/png/"
#define ICON "/user/appmeta/PPSA01234/icon0.png"
#define F THEMES_DIR "/t/files" ICON
static void
files(void) {
  unit_fresh(); unit_run("mkdir -p /user/appmeta/PPSA01234 " THEMES_DIR "/t/files && echo 1 > /user/appmeta/PPSA01234/pic0.png && printf 'name=T\\n' > " THEMES_DIR "/t/theme.ini && cp " P "ok-6-8-0.png " ICON);
  CHECK_INT(ask_file("PUT /api/theme/file?id=t&path=" ICON, P "ok-filter4.png"), 200); CHECK(said("\"width\":9")); answer_is_json(); unit_run("cmp " P "ok-filter4.png " F);
  ASK("GET /api/theme/check?id=t&path=" ICON, 200, "\"ok\":true"); ASK("GET /api/theme/file?id=t&path=" ICON, 200, ""); size_t n; uint8_t *b = unit_load(P "ok-filter4.png", &n); CHECK(n == unit_answer_len && !memcmp(b, unit_answer, n)); free(b);
  CHECK_INT(ask_file("PUT /api/theme/file?id=t&path=" ICON, P "ok-1x1-6-8-0.png"), 422); CHECK_INT(ask_file("PUT /api/theme/file?id=t&path=" ICON, P "no-adler.png"), 422); unit_run("cmp " P "ok-filter4.png " F);   /* refused: the one before stays */
  CHECK_INT(ask("PUT /api/theme/file?id=t&path=" ICON), 400); CHECK_INT(ask_file("PUT /api/theme/file?id=no&path=" ICON, P "ok-filter4.png"), 404);
  static const char *const bad[] = { "", "/etc/passwd", "/user/appmeta/../../etc/a.png", "/user/appmeta/PPSA01234/", "/user/appmeta/PPSA01234/param.json", "/user/appmeta/PPSA01234/.hidden.png", "relative.png", "/system/x.sprx", "/user/appmeta/PPSA01234//icon0.png" };
  for(int i = 0; i < 9; i++) { char u[200]; snprintf(u, sizeof(u), "PUT /api/theme/file?id=t&path=%s", bad[i]); CHECK_INT(ask_file(u, P "ok-filter4.png"), 403); snprintf(u, sizeof(u), "GET /api/theme/file?id=t&path=%s", bad[i]); CHECK_INT(ask(u), 404); snprintf(u, sizeof(u), "GET /api/theme/check?id=t&path=%s", bad[i]); CHECK_INT(ask(u), 404); }
  unit_length = 900l << 20; CHECK_INT(ask_with("PUT /api/theme/file?id=t&path=" ICON, "x", 1), 413); unit_length = 5000; CHECK_INT(ask_with("PUT /api/theme/file?id=t&path=" ICON, "x", 1), 400); unit_length = -1;
  unit_run("rm " F " && ln -s /etc/passwd " F); CHECK_INT(ask("GET /api/theme/file?id=t&path=" ICON), 404);   /* a link out of the theme */
  unit_run("rm " F " && echo junk > " F); ASK("GET /api/theme/check?id=t&path=" ICON, 200, "\"ok\":false");
  ASK("DELETE /api/theme/file?id=t&path=" ICON, 200, "ok"); CHECK(!unit_there(F)); ASK("DELETE /api/theme/file?id=t&path=" ICON, 404, "not in"); ASK("DELETE /api/theme/file?id=t&path=/etc/passwd", 403, "bad"); ASK("DELETE /api/theme/file?id=no&path=" ICON, 404, "no such"); CHECK(theme_unsaved("t"));
}

static void
originals(void) {
  char kept[PATH_MAX], other[PATH_MAX]; source_path("t", ICON, kept, sizeof(kept)); source_path("t", "/user/appmeta/PPSA01234/pic0.png", other, sizeof(other));
  CHECK_INT(source_kind_ok("/a.png"), 1); CHECK_INT(source_kind_ok("/a.dds"), 1); CHECK_INT(source_kind_ok("/a.svg"), 1); CHECK_INT(source_kind_ok("/a.wav"), 0); CHECK_INT(source_kind_ok(""), 0);
  CHECK_INT(ask_file("PUT /api/theme/source?id=t&path=" ICON, P "ok-1x1-6-8-0.png"), 200); CHECK(unit_there(kept)); CHECK_INT(ask_text("PUT /api/theme/source?id=t&path=" ICON, "not a picture"), 422); CHECK(unit_there(kept));
  ASK("GET /api/theme/source?id=t&path=" ICON, 200, "PNG"); ASK("GET /api/theme/source?id=t&path=/etc/passwd", 404, "no picture"); CHECK_INT(ask_file("PUT /api/theme/source?id=t&path=/etc/passwd", P "ok-1x1-6-8-0.png"), 403);
  ASK("PUT /api/theme/source?id=t&path=/user/appmeta/PPSA01234/pic0.png&same_as=" ICON, 200, "ok"); CHECK(unit_there(other)); ASK("PUT /api/theme/source?id=t&path=" ICON "&same_as=" ICON, 200, "ok"); CHECK(unit_there(kept));
  ASK("PUT /api/theme/source?id=t&path=" ICON "&same_as=/user/appmeta/PPSA01234/pic1.png", 404, "no picture"); CHECK(unit_there(kept));     /* nothing to take: what was kept stays */
  uint64_t one = sources_bytes("t"); struct stat st; stat(kept, &st); CHECK(one == (uint64_t)st.st_size || one == 2 * (uint64_t)st.st_size);
  ASK("GET /api/theme/sources?id=t&paths=" ICON ",/etc/passwd,," , 200, "\"have\":[\"" ICON "\"]"); answer_is_json(); fs_mkdirs(THEMES_DIR "/t/files/user/appmeta/PPSA01234"); unit_put(F, "x"); ASK("GET /api/theme/sources?id=t", 200, ICON); CHECK(!said("pic0")); ASK("GET /api/theme/sources?id=no", 404, "no such");
  ASK("DELETE /api/theme/file?id=t&path=" ICON, 200, "ok"); CHECK(!unit_there(kept));      /* its original goes with it */
  unit_put(THEMES_DIR "/t/originals-off", "1\n"); CHECK_INT(ask_file("PUT /api/theme/source?id=t&path=" ICON, P "ok-1x1-6-8-0.png"), 409); ASK("GET /api/theme/sources?id=t", 200, "\"keep\":false"); unlink(THEMES_DIR "/t/originals-off");
  unit_length = 33l << 20; CHECK_INT(ask_with("PUT /api/theme/source?id=t&path=" ICON, "x", 1), 413); unit_length = -1; ASK("DELETE /api/theme/sources?id=t", 200, "ok"); CHECK_INT(sources_bytes("t"), 0); CHECK_INT(sources_bytes("none"), 0); ASK("DELETE /api/theme/sources?id=no", 404, "no such");
}

static atomic_int bad;
static void
devices(int t) {
  for(int i = 0; i < 8; i++) {
    int st = t % 4 == 0 ? ask_file("PUT /api/theme/file?id=t&path=" ICON, P "ok-filter4.png") : t % 4 == 1 ? ask("GET /api/theme/file?id=t&path=" ICON) : t % 4 == 2 ? ask("DELETE /api/theme/file?id=t&path=" ICON) : ask("GET /api/theme/sources?id=t");
    if(st != 200 && st != 404) { printf("  %d: %s\n", st, unit_answer); atomic_fetch_add(&bad, 1); }
  }
  free(unit_answer); unit_answer = NULL;
}
static void at_once(void) { unit_threads(8, devices); CHECK_INT(atomic_load(&bad), 0); unit_run("[ -z \"$(ls " INCOMING_DIR ")\" ]"); }

int main(void) { signal(SIGPIPE, SIG_IGN); unit_run("python3 tests/unit/media.py png"); RUN(files); RUN(originals); RUN(at_once); unit_run("rm -rf /user/appmeta/PPSA01234"); free(unit_answer); return unit_done(); }
