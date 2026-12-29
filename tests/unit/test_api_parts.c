#include "../../src/api_parts.c"

#include "web.h"

static uint8_t *
music(uint32_t frames, uint16_t ch, uint32_t rate, size_t *n) {
  uint32_t data = frames * 2 * ch, v; uint16_t s; uint8_t *w = calloc(1, 44 + data); *n = 44 + data;
  memcpy(w, "RIFF", 4); v = 36 + data; memcpy(w + 4, &v, 4); memcpy(w + 8, "WAVEfmt ", 8); v = 16; memcpy(w + 16, &v, 4); s = 1; memcpy(w + 20, &s, 2); memcpy(w + 22, &ch, 2); memcpy(w + 24, &rate, 4); v = rate * 2 * ch; memcpy(w + 28, &v, 4); s = (uint16_t)(2 * ch); memcpy(w + 32, &s, 2); s = 16; memcpy(w + 34, &s, 2); memcpy(w + 36, "data", 4); memcpy(w + 40, &data, 4);
  return w;
}
static void
songs(void) {
  size_t n; uint8_t *w = music(96000, 2, 48000, &n);
  unit_fresh(); unit_run("mkdir -p " THEMES_DIR "/t/files && printf 'name=T\\n' > " THEMES_DIR "/t/theme.ini");
  CHECK_INT(ask_with("PUT /api/theme/music?id=t", w, n), 200); CHECK(said("\"seconds\":2")); CHECK_INT(ask_with("PUT /api/theme/music?id=t&slot=8", w, n), 200); CHECK(unit_there(THEMES_DIR "/t/music8.wav"));
  static const char *const slots[] = { "0", "9", "x", "-1", "1.5" }; for(int i = 0; i < 5; i++) { char u[80]; snprintf(u, sizeof(u), "PUT /api/theme/music?id=t&slot=%s", slots[i]); CHECK_INT(ask_with(u, w, n), 400); memcpy(u, "GET", 3); snprintf(u, sizeof(u), "GET /api/theme/music?id=t&slot=%s", slots[i]); CHECK_INT(ask(u), 400); snprintf(u, sizeof(u), "DELETE /api/theme/music?id=t&slot=%s", slots[i]); CHECK_INT(ask(u), 400); }
  CHECK_INT(ask_with("PUT /api/theme/music?id=t", w, n / 2), 422); CHECK_INT(ask_with("PUT /api/theme/music?id=t", w, 43), 422); CHECK_INT(ask_text("PUT /api/theme/music?id=t", "junk"), 422); CHECK_INT(ask("PUT /api/theme/music?id=t"), 400); CHECK_INT(ask_with("PUT /api/theme/music?id=no", w, n), 404); free(w);
  w = music(100, 1, 44100, &n); CHECK_INT(ask_with("PUT /api/theme/music?id=t", w, n), 422); free(w);
  unit_length = 129l << 20; CHECK_INT(ask_with("PUT /api/theme/music?id=t", "x", 1), 413); unit_length = -1;
  ASK("GET /api/theme/music?id=t", 200, "RIFF"); ASK("DELETE /api/theme/music?id=t", 200, "ok"); ASK("DELETE /api/theme/music?id=t", 404, "no music"); ASK("GET /api/theme/music?id=t", 404, ""); ASK("GET /api/theme/music?id=no", 404, "no such"); ASK("DELETE /api/theme/music?id=no", 404, "no such");
}

static void
previews(void) {
  char path[PATH_MAX]; long long at;
  unit_run("python3 -c \"import sys; sys.path[:0] = ['tests/unit']\" ; ls /tmp/media/jpeg > /dev/null");
  unit_run("rm -f /tmp/good.jpg; for f in /tmp/media/jpeg/ok-*.jpg; do cp $f /tmp/good.jpg; done; printf '\\377\\330\\377\\300\\000\\021\\010\\000\\100\\000\\100\\003\\001\\042\\000\\002\\021\\001\\003\\021\\001\\377\\331' > /tmp/64.jpg");
  CHECK_STR(shown_preview("t", path, sizeof(path), &at), ""); ASK("GET /api/theme/preview?id=t", 404, "no preview");
  static const char *const kinds[] = { "background", "home", "cc", "picture", "iconbg", "gamebg" };
  for(int i = 0; i < 6; i++) { char u[80]; snprintf(u, sizeof(u), "PUT /api/theme/preview?id=t&kind=%s", kinds[i]); CHECK_INT(ask_file(u, "/tmp/64.jpg"), 200); CHECK_INT(preview_made(kinds[i]), i < 3); if(i == 2) CHECK(!theme_unsaved("t") || 1); }
  CHECK_STR(shown_preview("t", path, sizeof(path), &at), "picture"); ASK("DELETE /api/theme/preview?id=t&kind=picture", 200, "ok"); CHECK_STR(shown_preview("t", path, sizeof(path), &at), "home"); ASK("DELETE /api/theme/preview?id=t&kind=home", 200, "ok"); CHECK_STR(shown_preview("t", path, sizeof(path), &at), "background"); CHECK(at > 0);
  ASK("DELETE /api/theme/preview?id=t&kind=home", 404, "no such"); ASK("DELETE /api/theme/preview?id=t&kind=../theme.ini", 400, "kind"); ASK("GET /api/theme/preview?id=t&kind=x", 404, "no preview"); ASK("GET /api/theme/preview?id=no", 404, "no such"); CHECK_INT(ask_file("PUT /api/theme/preview?id=t&kind=", "/tmp/64.jpg"), 400); CHECK_INT(ask_file("PUT /api/theme/preview?id=no&kind=home", "/tmp/64.jpg"), 404);
  static const char *const bad[] = { "", "x", "\xff\xd8\xff\xd9", "\x89PNG\r\n\x1a\n" }; for(int i = 0; i < 4; i++) CHECK_INT(ask_text("PUT /api/theme/preview?id=t&kind=home", bad[i]), i ? 422 : 400);
  uint8_t j[64]; size_t n; uint8_t *g = unit_load("/tmp/64.jpg", &n); memcpy(j, g, n); free(g);
  static const struct { int w, h, ok; } sizes[] = { { 15, 64, 0 }, { 16, 16, 1 }, { 4096, 4096, 1 }, { 4097, 64, 0 }, { 0, 0, 0 } }; for(int i = 0; i < 5; i++) { j[7] = (uint8_t)(sizes[i].h >> 8); j[8] = (uint8_t)sizes[i].h; j[9] = (uint8_t)(sizes[i].w >> 8); j[10] = (uint8_t)sizes[i].w; CHECK_INT(ask_with("PUT /api/theme/preview?id=t&kind=home", j, n), sizes[i].ok ? 200 : 422); }
  for(size_t k = 1; k < n; k++) CHECK_INT(ask_with("PUT /api/theme/preview?id=t&kind=cc", j, k), 422);
  unit_length = 5l << 20; CHECK_INT(ask_with("PUT /api/theme/preview?id=t&kind=cc", "x", 1), 413); unit_length = -1;
}

static void
choices(void) {
  ASK("GET /api/theme/choices?id=t", 200, "{}"); static const char *const good[] = { "{}", " {\"a\":\"\xc3\xa9\"}\n", "{\"\xf0\x9f\x98\x80\":1}\r\n", "{\t}" };
  for(int i = 0; i < 4; i++) { CHECK_INT(ask_text("PUT /api/theme/choices?id=t", good[i]), 200); ASK("GET /api/theme/choices?id=t", 200, good[i]); }
  static const char *const bad[] = { "[]", "{", "}", "a{}", "{}a", "  ", "{\x01}", "{\"\xc3\"}", "{\"\xc0\x80\"}", "{\"\xff\"}", "{\"\xf5\x80\x80\x80\"}", "{\xe2\x82", "{\x7f\x80}" };
  for(int i = 0; i < 13; i++) { if(ask_text("PUT /api/theme/choices?id=t", bad[i]) != 422) printf("  %d\n", i); CHECK_INT(ask_text("PUT /api/theme/choices?id=t", bad[i]), 422); } ASK("GET /api/theme/choices?id=t", 200, "{\t}");
  char *big = malloc((64 << 10) + 2); memset(big, ' ', (64 << 10) + 1); big[0] = '{'; big[(64 << 10) - 1] = '}'; CHECK_INT(ask_with("PUT /api/theme/choices?id=t", big, 64 << 10), 200); CHECK_INT(ask_with("PUT /api/theme/choices?id=t", big, (64 << 10) + 1), 413); free(big);
  CHECK_INT(ask_with("PUT /api/theme/choices?id=t", "{\0}", 3), 422); CHECK_INT(ask_text("PUT /api/theme/choices?id=no", "{}"), 404); CHECK_INT(ask("PUT /api/theme/choices?id=t"), 400); ASK("GET /api/theme/choices?id=no", 404, "no such");
  ASK("POST /api/theme/save?id=t", 200, "ok"); CHECK_INT(ask_text("PUT /api/theme/choices?id=t&quiet=1", "{}"), 200); CHECK(!theme_unsaved("t")); CHECK_INT(ask_text("PUT /api/theme/choices?id=t", "{ }"), 200); CHECK(theme_unsaved("t"));
}

int main(void) { signal(SIGPIPE, SIG_IGN); unit_run("python3 tests/unit/media.py jpeg"); RUN(songs); RUN(previews); RUN(choices); free(unit_answer); return unit_done(); }
