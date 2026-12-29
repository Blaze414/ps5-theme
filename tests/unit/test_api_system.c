#include "../../src/api_system.c"

#include "web.h"

static void
who(void) {
  unit_fresh(); ASK("GET /api/access", 200, "\"here\":\"console\",\"allowed\":true"); answer_is_json(); static const char *const no[] = { "", "x", "PAIRED", "paired%20" }; for(int i = 0; i < 4; i++) { char u[80]; snprintf(u, sizeof(u), "POST /api/access?mode=%s", no[i]); ASK(u, 400, "mode"); }
  static const char *const m[] = { "network", "console", "paired" }; for(int i = 0; i < 3; i++) { char u[80], w[80]; snprintf(u, sizeof(u), "POST /api/access?mode=%s", m[i]); snprintf(w, sizeof(w), "\"mode\":\"%s\"", m[i]); ASK(u, 200, w); ASK("GET /api/access", 200, w); }
  static const char *const id[] = { "", "1234567", "123456789", "1234567g", "ALL", "../../.." }; for(int i = 0; i < 6; i++) { char u[80]; snprintf(u, sizeof(u), "DELETE /api/access/devices?id=%s", id[i]); ASK(u, 400, "no such"); } ASK("DELETE /api/access/devices?id=12345678", 200, "\"forgotten\":0"); ASK("DELETE /api/access/devices?id=all", 200, "ok");
  CHECK(ask("POST /api/pair/start") != 0); static const char *const code[] = { "", "1", "123456", "abcdef", "12345678901234567890" }; for(int i = 0; i < 5; i++) { char u[80]; snprintf(u, sizeof(u), "POST /api/pair/finish?code=%s", code[i]); CHECK(ask(u) >= 400); }
}

static void
settings(void) {
  ASK("GET /api/settings", 200, "\"updates\":"); answer_is_json(); for(int i = 0; pref_name(i); i++) for(int on = 0; on < 2; on++) { char u[100], w[60]; snprintf(u, sizeof(u), "POST /api/settings?name=%s&on=%d", pref_name(i), on); snprintf(w, sizeof(w), "\"%s\":%s", pref_name(i), on ? "true" : "false"); ASK(u, 200, w); }
  ASK("POST /api/settings?name=none&on=1", 400, "no such"); ASK("POST /api/settings?name=updates&on=2", 400, "on must"); ASK("POST /api/settings?name=updates", 400, "on must"); ASK("POST /api/settings?on=1", 400, "no such");
}

static void
signing(void) {
#define DG "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
  ASK("GET /api/signing", 200, "{\"name\":\"\",\"code\":\"\"}"); ASK("POST /api/signing/export?digest=" DG, 409, "off"); ASK("POST /api/signing", 400, "name"); ASK("POST /api/signing?name=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", 400, "name"); ASK("POST /api/signing?name=A%20%22b%22", 200, "\"A \\\"b\\\"\"");
  ASK("POST /api/signing/export?digest=" DG, 200, "\"sig\":"); answer_is_json(); char key[131], sig[129], u[500]; memcpy(key, strstr(unit_answer, "\"key\":\"") + 7, 130); key[130] = 0; memcpy(sig, strstr(unit_answer, "\"sig\":\"") + 7, 128); sig[128] = 0;
  snprintf(u, sizeof(u), "POST /api/signing/check?digest=" DG "&name=A%%20%%22b%%22&key=%s&sig=%s", key, sig); ASK(u, 200, "\"mine\":true"); answer_is_json(); snprintf(u, sizeof(u), "POST /api/signing/check?digest=" DG "&name=B&key=%s&sig=%s", key, sig); ASK(u, 422, "match"); snprintf(u, sizeof(u), "POST /api/signing/check?digest=" DG "&name=B&key=%s0&sig=%s", key, sig); ASK(u, 422, "damaged"); ASK("POST /api/signing/check", 422, "damaged"); ASK("POST /api/signing/export?digest=12", 409, "SHA");
  ASK("DELETE /api/signing", 200, "\"name\":\"\""); ASK("DELETE /api/signing", 200, "\"name\":\"\"");
}

static void
storage(void) {
  char fw[16]; fw_string(fw, sizeof(fw)); char c[300]; snprintf(c, sizeof(c), "mkdir -p " STOCK_DIR "/9.99/a " STOCK_DIR "/8.88 " STOCK_DIR "/%s " STOCK_DIR "/a-name-too-long-to-be-a-firmware && head -c 5000 /dev/zero > " STOCK_DIR "/9.99/a/f && echo > " STOCK_DIR "/file", fw); unit_run(c);
  ASK("GET /api/storage", 200, "\"9.99\""); CHECK(said("\"8.88\"")); CHECK(!strstr(strstr(unit_answer, "otherFirmware"), fw)); answer_is_json(); unit_put(MOUNTS_FILE, "/x\t" STOCK_DIR "/8.88/a\t0\n");
  ASK("POST /api/storage/clean", 400, "only"); ASK("POST /api/storage/clean?what=themes", 400, "only"); ASK("POST /api/storage/clean?what=firmware", 200, "\"removed\":1,\"kept\":1"); CHECK(!unit_there(STOCK_DIR "/9.99") && unit_there(STOCK_DIR "/8.88")); snprintf(c, sizeof(c), STOCK_DIR "/%s", fw); CHECK(unit_there(c)); unlink(MOUNTS_FILE);   /* one in use stays */
  unit_free_bytes(0); ASK("GET /api/storage", 200, "\"room\":0"); unit_free_bytes(100ull << 30); unit_run("rm -rf " STOCK_DIR); ASK("GET /api/storage", 200, "\"otherFirmware\":[]");
}

static void
software(void) {
  ASK("GET /api/software", 200, "\"state\":\"idle\""); answer_is_json(); ASK("GET /api/software?app=x", 200, "\"app_newer\":false"); ASK("POST /api/software/install", 409, "look for"); ASK("POST /api/software/install?app=1.x", 409, "version");
  ASK("POST /api/stop", 200, "ok"); CHECK_INT(stop_requested(), 1); ASK("POST /api/handoff?pid=junk", 200, "ok"); CHECK_INT(handoff_requested(), 1); ASK("POST /api/handoff", 200, "ok");
}

int main(void) { signal(SIGPIPE, SIG_IGN); RUN(who); RUN(settings); RUN(signing); RUN(storage); RUN(software); free(unit_answer); return unit_done(); }
