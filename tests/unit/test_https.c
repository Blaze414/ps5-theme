#include "../../src/https.c"

#include "unit.h"

static void
addresses(void) {
  char h[32], p[32]; int port;
  static const struct { const char *url, *host, *path; int port; } good[] = { { "https://github.com/a", "github.com", "/a", 443 }, { "HTTPS://GitHub.com", "github.com", "/", 443 }, { "https://a/?q#frag", "a", "/?q", 443 }, { "https://a:65535/", "a", "/", 65535 } };
  for(int i = 0; i < 4; i++) { CHECK_INT(split(good[i].url, h, sizeof(h), &port, p, sizeof(p)), 0); CHECK_STR(h, good[i].host); CHECK_STR(p, good[i].path); CHECK_INT(port, good[i].port); }
  static const char *const bad[] = { "", "http://github.com/", "https://", "https:///a", "https://a@b/", "https://a:0/", "https://a:65536/", "https://a:/", "https://a:1x/", "https://a?b", "https://a/ b", "https://a/\n", "https://a/\x80", "https://a_b/", "https://[::1]/", "https://aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/", "https://a/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "//github.com/" };
  for(size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) { if(!split(bad[i], h, sizeof(h), &port, p, sizeof(p))) printf("  %s\n", bad[i]); CHECK_INT(split(bad[i], h, sizeof(h), &port, p, sizeof(p)), -1); }
  static const char *const no[] = { "", "github.com.evil.example", "evilgithub.com", "gist.github.com", "githubusercontent.com", "GITHUB.COM" };
  for(int i = 0; i < 6; i++) CHECK_INT(https_host_ok(no[i]), 0);
  CHECK_INT(https_host_ok("api.github.com"), 1); CHECK_INT(https_host_ok("release-assets.githubusercontent.com"), 1);
}

#define AT "https://localhost:18443"
static char *body, err[200];
static size_t len;
static int ask(const char *path, size_t max) { char u[300]; snprintf(u, sizeof(u), "%s%s", path[0] == '/' ? AT : "", path); free(body); body = NULL; int rc = https_get(u, "x/y", max, &body, &len, NULL, NULL, err, sizeof(err)); CHECK((rc == 200) == (body != NULL)); CHECK(rc != -1 || err[0]); return rc; }
static void
answers(void) {
  static const struct { const char *path; int rc; const char *body; } all[] = { { "/hello", 200, "hello" }, { "/empty", 200, "" }, { "/lf", 200, "hi" }, { "/close", 200, "until the end" }, { "/more", 200, "hello" }, { "/continue", 200, "hi" }, { "/drip", 200, "hello" }, { "/chunked", 200, "hello world" }, { "/chunk-none", 200, "" },
    { "/short", -1, 0 }, { "/len-minus", -1, 0 }, { "/len-word", -1, 0 }, { "/len-huge", -1, 0 }, { "/len-over", -1, 0 }, { "/chunk-word", -1, 0 }, { "/chunk-minus", -1, 0 }, { "/chunk-huge", -1, 0 }, { "/chunk-most", -1, 0 }, { "/chunk-tail", -1, 0 }, { "/chunk-cut", -1, 0 }, { "/chunk-noend", -1, 0 }, { "/chunk-trail", -1, 0 },
    { "/nohttp", -1, 0 }, { "/status", -1, 0 }, { "/nothing", -1, 0 }, { "/half", -1, 0 }, { "/headers", -1, 0 }, { "/line", -1, 0 }, { "/404", 404, 0 }, { "/500", 500, 0 }, { "/204", 204, 0 },
    { "/to-hello", 200, "hello" }, { "/to-full", 200, "hello" }, { "/hop5", 200, "hello" }, { "/hop6", -1, 0 }, { "/to-loop", -1, 0 }, { "/to-http", -1, 0 }, { "/to-evil", -1, 0 }, { "/to-slashes", -1, 0 }, { "/to-none", -1, 0 }, { "/to-space", -1, 0 }, { "/to-long", -1, 0 }, { "/to-word", -1, 0 },
    { "https://evil.example/", -1, 0 }, { "http://localhost/", -1, 0 }, { "https://localhost:1/", -1, 0 } };
  for(size_t i = 0; i < sizeof(all) / sizeof(*all); i++) {
    int rc = ask(all[i].path, 200000);
    if(rc != all[i].rc) printf("  %s: %s\n", all[i].path, err);
    CHECK_INT(rc, all[i].rc); if(rc == 200) { CHECK_STR(body, all[i].body); CHECK_INT(len, strlen(all[i].body)); }
  }
  CHECK_INT(ask("/big", 102400), 200); CHECK_INT(len, 102400); int same = 1; for(size_t i = 0; body && i < len; i++) same &= (uint8_t)body[i] == (i & 255); CHECK(same);
  CHECK_INT(ask("/big", 102399), -1); CHECK_INT(ask("/chunk-big", 102400), 200); CHECK_INT(len, 102400); CHECK_INT(ask("/chunk-big", 102399), -1); CHECK_INT(ask("/close", 12), -1); CHECK_INT(ask("/close", 13), 200); CHECK_INT(ask("/empty", 0), 200);
  CHECK_INT(ask("/request", 200000), 200); CHECK(body && strstr(body, "User-Agent: ps5-theme/") && strstr(body, "Host: localhost\r\n") && strstr(body, "Accept: x/y\r\n"));
}

static int stops(void *ctx, uint64_t done, uint64_t total) { uint64_t *most = ctx; (void)total; return done > *most; }
static void
stopped(void) {
  uint64_t most = 1000; char *b; size_t n; CHECK_INT(https_get(AT "/big", "x", 200000, &b, &n, stops, &most, err, sizeof(err)), -1); CHECK(!b); CHECK_STR(err, "stopped");
}

/* A server whose certificate isn't signed by an authority, or is for another name. */
static void
certificates(void) {
  CHECK_INT(ask("https://localhost:18444/hello", 100), -1); CHECK(strstr(err, "certificate") != NULL);
  CHECK_INT(ask("https://localhost:18445/hello", 100), -1); CHECK(strstr(err, "certificate") != NULL);
  CHECK_INT(ask("https://localhost:18453/hello", 100), -1); CHECK(strstr(err, "the secure connection failed (") != NULL);
  CHECK_INT(ask(AT "/garbage", 1000), -1); CHECK(strstr(err, "the connection broke (") != NULL);
}

static atomic_int bad;
static void several(int t) { char *b, e[200]; size_t n; (void)t; for(int i = 0; i < 4; i++) { if(https_get(i % 2 ? AT "/hello" : AT "/chunked", "x", 1000, &b, &n, NULL, NULL, e, sizeof(e)) != 200) atomic_fetch_add(&bad, 1); free(b); } }
static void threads(void) { unit_threads(6, several); CHECK_INT(atomic_load(&bad), 0); }

int
main(void) {
  unit_run("for a in '18443 /tmp/gh.pem' '18444 /tmp/other.pem' '18445 /tmp/name.pem elsewhere.example'; do set -- $a; python3 tests/unit/https_server.py $1 $2 $3 > $2.log 2>&1 & done; for i in $(seq 100); do [ $(cat /tmp/*.pem.log | grep -c ready) = 3 ] && break; sleep 0.1; done; cat /tmp/gh.pem /tmp/name.pem > /tmp/ca.pem");
  setenv("PS5THEME_TEST_CA", "/tmp/ca.pem", 1);
  RUN(addresses); RUN(answers); RUN(stopped); RUN(certificates); RUN(threads); free(body);
  unit_run("for p in $(pgrep -f '[h]ttps_server.py'); do kill $p 2>/dev/null; done; rm -f /tmp/*.pem.log");
  return unit_done();
}
