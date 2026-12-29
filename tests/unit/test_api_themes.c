#include "../../src/api_themes.c"

#include "web.h"

#define TH(id) THEMES_DIR "/" id
static void
making(void) {
  unit_fresh();
  ASK("POST /api/themes?id=one&name=My%20One", 200, "ok"); CHECK(strstr(unit_get(TH("one") "/theme.ini"), "name=My One\n") != NULL);
  ASK("POST /api/themes?id=one", 409, "exists");
  static const char *const bad[] = { "", "a%20b", "..", ".x", "a/b", "%0a", "none", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" };
  for(int i = 0; i < 8; i++) { char u[300]; snprintf(u, sizeof(u), "POST /api/themes?id=%s", bad[i]); ASK(u, 400, "id"); }
  ASK("POST /api/themes?id=two&name=a%0Afw=9%3Db%0D&fw=1%0A2", 200, "ok"); CHECK_STR(unit_get(TH("two") "/theme.ini"), "name=a fw 9 b \nfw=1 2\nmusic_gain=0\n");   /* no line of its own */
  ASK("GET /api/status", 200, "\"id\":\"one\""); CHECK(said("\"id\":\"two\"")); answer_is_json();
  /* a disk that takes nothing: no half a theme left in the way */
  unit_run("rm -rf " TH("three")); setenv("PS5THEME_TEST_FREE_BYTES", UNIT_FREE, 1); unit_run("touch /tmp/ps5-theme-fail-fsync"); int st = ask("POST /api/themes?id=three"); unlink("/tmp/ps5-theme-fail-fsync");
  CHECK_INT(st, 500); CHECK(!unit_there(TH("three"))); ASK("POST /api/themes?id=three", 200, "ok");
}

static void
copying(void) {
  unit_run("mkdir -p " TH("one") "/files/a && echo one > " TH("one") "/files/a/x.png && mkdir -p " SNAP_DIR "/copy && echo old > " SNAP_DIR "/copy/theme.ini");
  ASK("POST /api/themes/duplicate?id=one&new_id=copy&name=Second", 200, "ok"); CHECK_STR(unit_get(TH("copy") "/files/a/x.png"), "one\n"); CHECK(strstr(unit_get(TH("copy") "/theme.ini"), "name=Second\n") != NULL);
  CHECK(!theme_unsaved("copy"));   /* never another theme's changes to go back to */
  ASK("POST /api/themes/duplicate?id=one&new_id=copy", 409, "exists"); ASK("POST /api/themes/duplicate?id=none&new_id=b", 404, "no such"); ASK("POST /api/themes/duplicate?id=one&new_id=..", 400, "new_id"); ASK("POST /api/themes/duplicate?id=one&new_id=one", 409, "exists");
  unit_put("/data/ps5-theme/new", "changed\n"); fs_rename("/data/ps5-theme/new", TH("copy") "/files/a/x.png");   /* (files are always replaced, never written into) */
  CHECK_STR(unit_get(TH("one") "/files/a/x.png"), "one\n");
  unit_run("mkdir -p " TH(".mix-cut") "/files && echo half > " TH(".mix-cut") "/files/half"); ASK("GET /api/status", 200, "themes"); CHECK(!said(".mix")); ASK("POST /api/themes/duplicate?id=one&new_id=cut", 200, "ok"); CHECK(!unit_there(TH("cut") "/files/half"));
  unit_free_bytes(0); int st = ask("POST /api/themes/duplicate?id=one&new_id=full"); unit_free_bytes(100ull << 30); CHECK(st == 507 || st == 200); CHECK_INT(unit_there(TH("full")), st == 200); CHECK(!unit_there(TH(".mix-full")));
}

static void
choosing(void) {
  ASK("POST /api/apply?id=nothere", 404, "no such"); ASK("POST /api/apply?id=one", 200, "ok"); CHECK_STR(unit_get(ACTIVE_FILE), "one\n"); CHECK_INT(status_take_request(), 1);
  ASK("DELETE /api/themes?id=one", 409, "switch"); ASK("POST /api/apply?id=none", 200, "ok"); ASK("POST /api/apply?id=one&styled=PPSA01234,bad", 400, "styled"); ASK("POST /api/apply?id=one&styled=PPSA01234,CUSA09999", 200, "ok");
  ASK("POST /api/apply?id=none", 200, "ok"); unit_run("rm " ACTIVE_FILE " && mkdir -p " ACTIVE_FILE "/x"); ASK("POST /api/apply?id=one", 500, "selection"); unit_run("rm -r " ACTIVE_FILE); status_take_request();
  ASK("DELETE /api/themes?id=copy", 200, "ok"); CHECK(!unit_there(TH("copy"))); ASK("DELETE /api/themes?id=copy", 404, "no such"); ASK("DELETE /api/themes?id=..", 404, "no such"); ASK("DELETE /api/themes", 404, "no such"); CHECK(unit_there(THEMES_DIR));
}

static void
settings(void) {
  static const char *const bad[] = { "gain=13", "gain=-13", "gain=x", "gain=1.5", "gain=99999999999999999999", "start=-1", "end=3600001", "start=10&end=10", "blend=8001", "play_from=-2", "loop_start=5", "loop_start=9&loop_end=3", "keep_originals=2", "tracks=0", "tracks=9", "loop=x", "order=x", "order=alternate", "between=x", "end_mode=x", "start2=5&end2=5", "start9=-1&end8=-1", "sequence=0", "sequence=9", "sequence=a", "sequence=,,", "play_from=5&start=10" };
  for(size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) { char u[200]; snprintf(u, sizeof(u), "POST /api/theme/settings?id=one&%s", bad[i]); ASK(u, 400, "error"); }
  CHECK(!theme_unsaved("one"));   /* nothing refused changed anything */
  ASK("POST /api/theme/settings?id=one&gain=-12&start=0&end=3600000&blend=8000&play_from=-1&loop_start=0&loop_end=5&order=alternate&loop=cut&sequence=2,%201,8&start2=1&end2=9&between=fade&end_mode=loop-last", 200, "ok"); CHECK(theme_unsaved("one"));
  music_settings_t m; read_music_settings("one", &m); CHECK(m.gain == -12 && m.end_ms == 3600000 && m.blend_ms == 8000 && m.loop_end_ms == 5 && m.tracks == 3 && m.seq[0] == 2 && m.seq[1] == 1 && m.seq[2] == 8 && m.track_end_ms[1] == 9 && !strcmp(m.order, "alternate") && !strcmp(m.end_mode, "loop-last"));
  ASK("GET /api/status", 200, "\"musicSequence\":[2,1,8]"); answer_is_json();
  ASK("POST /api/theme/discard?id=one", 200, "ok"); read_music_settings("one", &m); CHECK_INT(m.gain, 0); ASK("POST /api/theme/discard?id=one", 409, "no changes"); ASK("POST /api/theme/discard?id=no", 409, "no changes");
  ASK("POST /api/theme/settings?id=one&keep_originals=0", 200, "ok"); CHECK(unit_there(TH("one") "/originals-off")); ASK("POST /api/theme/settings?id=one&keep_originals=1", 200, "ok"); CHECK(!unit_there(TH("one") "/originals-off"));
  ASK("POST /api/theme/settings?id=no&gain=1", 404, "no such"); ASK("POST /api/theme/save?id=one", 200, "\"reapplied\":false"); CHECK(!theme_unsaved("one")); ASK("POST /api/theme/save?id=no", 404, "no such");
  ASK("POST /api/apply?id=one", 200, "ok"); status_take_request(); ASK("POST /api/theme/settings?id=one&name=%3D%0A", 200, "ok"); unit_put(TH("one") "/files/a/y.png", "y"); ASK("POST /api/theme/save?id=one", 200, "\"reapplied\":true"); CHECK_INT(status_take_request(), 1);
  unit_run("rm -r " TH("one") "/files/a"); ASK("POST /api/theme/settings?id=one&name=x", 200, "ok"); ASK("POST /api/theme/save?id=one", 200, "\"empty\":true"); CHECK_INT(status_take_request(), 0);
}

static void
listing(void) {
  unit_run("mkdir -p '" TH("one") "/files/d/e' && echo 1 > '" TH("one") "/files/d/e/q\"uote.png' && echo 1 > " TH("one") "/files/d/cut.png.part && ln -sf /etc/passwd " TH("one") "/files/d/link.png");
  ASK("GET /api/theme/files?id=one", 200, "q\\\"uote.png"); CHECK(!said(".part") && !said("link.png")); answer_is_json(); ASK("GET /api/theme/files?id=no", 404, "no such");
  unit_run("d=" TH("one") "/files; for i in $(seq 40); do d=$d/x; done; mkdir -p $d && echo 1 > $d/deep.png"); ASK("GET /api/theme/files?id=one", 200, "files"); CHECK(!said("deep.png"));
  ASK("GET /api/status", 200, "\"held\":null"); answer_is_json(); setenv("TZ", "Australia/Sydney", 1);
  unit_run("rm -rf " THEMES_DIR); ASK("GET /api/status", 200, "\"themes\":[]"); answer_is_json(); fs_mkdirs(THEMES_DIR);
  for(int i = 0; i < 140; i++) { char c[200]; snprintf(c, sizeof(c), THEMES_DIR "/t%d/files", i); fs_mkdirs(c); } ASK("GET /api/status", 200, "\"id\":\"t139\""); ASK("GET /api/status", 200, "\"id\":\"t0\""); answer_is_json();   /* more than it keeps walks of */
}

/* Pages of several devices at once: making, copying, reading, saving and deleting the same few themes. */
static atomic_int bad;
static void
devices(int t) {
  static const char *const what[] = { "POST /api/themes?id=s", "POST /api/themes/duplicate?id=s&new_id=s2", "GET /api/status", "POST /api/theme/settings?id=s&gain=3", "POST /api/theme/discard?id=s", "DELETE /api/themes?id=s2", "GET /api/theme/files?id=s", "POST /api/theme/save?id=s" };
  for(int i = 0; i < 12; i++) { int st = ask(what[(t + i) % 8]); if(st != 200 && st != 404 && st != 409) { printf("  %s: %d %s\n", what[(t + i) % 8], st, unit_answer); atomic_fetch_add(&bad, 1); } }
  free(unit_answer); unit_answer = NULL;
}
static void
at_once(void) {
  unit_fresh(); ASK("POST /api/themes?id=s", 200, "ok"); unit_threads(8, devices); CHECK_INT(atomic_load(&bad), 0);
  ASK("GET /api/status", 200, "\"id\":\"s\""); answer_is_json(); CHECK(strstr(unit_get(TH("s") "/theme.ini"), "name=s") != NULL); unit_run("[ -z \"$(ls -A " THEMES_DIR " | grep '^\\.')\" ]");
}

int main(void) { signal(SIGPIPE, SIG_IGN); RUN(making); RUN(copying); RUN(choosing); RUN(settings); RUN(listing); RUN(at_once); free(unit_answer); return unit_done(); }
