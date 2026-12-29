#include "../../src/build.c"

#include <utime.h>

#include "unit.h"

static uint8_t *own;
static size_t own_len;

static void
versions(void) {
  static const char *const bad[] = { "", "2", "2.", "2.1", "2.1x", "22.1", "-1.00", " 1.2", "+1.2", "1.-5", "1.+2", "1 .2", "x.xx", ".123", "2,10" };
  CHECK_INT(version_value("0.00"), 0); CHECK_INT(version_value("2.15"), 215); CHECK_INT(version_value("9.99"), 999); CHECK_INT(version_value("2.09\"}"), 209);
  for(size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) { char *exact = strdup(bad[i]); if(version_value(exact) != -1) printf("  taken: \"%s\"\n", bad[i]); CHECK_INT(version_value(exact), -1); free(exact); }
  CHECK_INT(my_version(), version_value(PLUGIN_VERSION));
  setenv("PS5THEME_TEST_VERSION", "9.10", 1); CHECK_INT(my_version(), 910); unsetenv("PS5THEME_TEST_VERSION");
  CHECK(build_is_plugin("a.plugin") && !build_is_plugin(".plugin") && !build_is_plugin("a.elf") && !build_is_plugin("") && !build_is_plugin("a.plugin.part"));
}

static void
finding(void) {
  const uint8_t *h = (const uint8_t *)"aabaabaac";
  CHECK(build_find(h, 9, "aabaac", 6) == h + 3);
  CHECK(build_find(h, 9, "c", 1) == h + 8);
  CHECK(!build_find(h, 8, "c", 1));
  CHECK(!build_find(h, 9, "aabaabaacx", 10));
  CHECK(!build_find(h, 0, "a", 1));
  CHECK(!build_find(h, 9, "", 0));
}

/* This program, sealed as tools/seal.py seals a build. */
static void
make_own(void) {
  FILE *f = fopen("/proc/self/exe", "r");
  fseek(f, 0, SEEK_END);
  own_len = (size_t)ftell(f);
  rewind(f);
  own = malloc(own_len);
  if(fread(own, 1, own_len, f) != own_len) unit_failed++;
  fclose(f);
  build_t b;
  CHECK_INT(build_read(own, own_len, &b), 0);
  CHECK_INT(b.state, BUILD_UNSEALED);
  CHECK_INT(b.version, version_value(PLUGIN_VERSION));
  CHECK_STR(build_self(), "");
  uint8_t sum[32], *digits = seal_of(own, own_len);
  CHECK(digits != NULL);
  sha256(own, own_len, sum);
  char hex[65];
  for(int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", sum[i]);
  memcpy(digits, hex, 64);
}

static void
a_changed_byte(void) {
  build_t b;
  CHECK_INT(build_read(own, own_len, &b), 0);
  CHECK_INT(b.state, BUILD_INTACT);
  CHECK_INT(strlen(b.digest), 64);
  uint8_t *digits = seal_of(own, own_len);
  CHECK(digits && !memcmp(digits, b.digest, 64));   /* put back after reading */
  for(int i = 0; i < 40; i++) {
    size_t at = i == 0 ? own_len - 1 : i == 1 ? 8 : own_len / 41 * (size_t)i;
    own[at] ^= 1;
    int rc = build_read(own, own_len, &b);
    CHECK(rc || b.state != BUILD_INTACT);
    own[at] ^= 1;
  }
  CHECK(!build_read(own, own_len, &b) && b.state == BUILD_INTACT);
}

/* Cut short anywhere, in memory of exactly that size: never whole, never read past its end. */
static void
cut_short(void) {
  build_t b;
  size_t cuts[] = { 0, 1, 4, 63, 64, 65, 100, 4096, own_len / 4, own_len / 2, own_len - 5000, own_len - 64, own_len - 1 };
  for(size_t i = 0; i < sizeof(cuts) / sizeof(*cuts); i++) {
    uint8_t *part = malloc(cuts[i] ? cuts[i] : 1);
    memcpy(part, own, cuts[i]);
    int rc = build_read(part, cuts[i], &b);
    CHECK(rc || b.state == BUILD_DAMAGED);
    free(part);
  }
  uint8_t *filled = malloc(own_len);   /* its full size already, its end still zeros */
  memcpy(filled, own, own_len);
  memset(filled + own_len / 2, 0, own_len - own_len / 2);
  CHECK(build_read(filled, own_len, &b) || b.state == BUILD_DAMAGED);
  static const int fields[] = { 0x28, 0x3a, 0x3c, 0x3e };
  for(size_t i = 0; i < 4; i++) {   /* a section table that says it is elsewhere */
    memcpy(filled, own, own_len);
    memset(filled + fields[i], 0xff, fields[i] == 0x28 ? 8 : 2);
    CHECK(build_read(filled, own_len, &b) || b.state == BUILD_DAMAGED);
  }
  free(filled);
}

static void
save(const char *path, int plugin, const char *v, size_t len) {
  uint8_t h[BUILD_HEADER_BYTES] = {0};
  memcpy(h, "etaHEN_PLUGIN", 14); memcpy(h + 14, TITLE_ID, 10); snprintf((char *)h + 24, 5, "%s", v);
  FILE *f = fopen(path, "w");
  if(plugin) fwrite(h, 1, sizeof(h), f);
  fwrite(own, 1, len, f);
  fclose(f);
}

static void
files(void) {
  build_t b;
  size_t len;
  unit_fresh();
  save("/tmp/u.elf", 0, "", own_len);
  save("/tmp/u.plugin", 1, PLUGIN_VERSION, own_len);
  save("/tmp/w.plugin", 1, "0.01", own_len);
  uint8_t *p = build_load("/tmp/u.elf", &b, &len);
  CHECK(p && len == own_len && b.state == BUILD_INTACT); free(p);
  p = build_load("/tmp/u.plugin", &b, &len);
  CHECK(p && len == own_len && b.state == BUILD_INTACT && !memcmp(p, own, len)); free(p);
  p = build_load("/tmp/w.plugin", &b, &len);
  CHECK(p && b.state == BUILD_DAMAGED); free(p);   /* its header says another version */
  unit_run("ln -sf u.elf /tmp/l.elf; mkdir -p /tmp/d.elf; : > /tmp/e.elf; head -c 70 /tmp/u.plugin > /tmp/s.plugin; truncate -s 33M /tmp/big.elf");
  static const char *const none[] = { "/tmp/l.elf", "/tmp/d.elf", "/tmp/e.elf", "/tmp/s.plugin", "/tmp/big.elf", "/tmp/not-there.elf" };
  for(size_t i = 0; i < 6; i++) CHECK(!build_load(none[i], &b, &len));
}

/* Looked at while it comes in, then whole: never remembered as damaged. */
static void
a_copy_coming_in(void) {
  struct stat st;
  build_t b;
  save("/tmp/in.elf", 0, "", own_len / 2);
  stat("/tmp/in.elf", &st);
  CHECK(build_of_file("/tmp/in.elf", &st, &b) || b.state == BUILD_DAMAGED);
  save("/tmp/in.elf", 0, "", own_len);
  stat("/tmp/in.elf", &st);
  CHECK(!build_of_file("/tmp/in.elf", &st, &b) && b.state == BUILD_INTACT);
  struct utimbuf old = { 1000, 1000 };
  save("/tmp/in.elf", 0, "", own_len - 1);
  utime("/tmp/in.elf", &old);
  stat("/tmp/in.elf", &st);
  build_of_file("/tmp/in.elf", &st, &b);
  CHECK(strstr(unit_get(LOG_FILE), "isn't a whole copy") != NULL);
  size_t said = strlen(unit_get(LOG_FILE));
  build_of_file("/tmp/in.elf", &st, &b);
  CHECK_INT(b.state, BUILD_DAMAGED);
  CHECK_INT(strlen(unit_get(LOG_FILE)), said);   /* said once */
}

int
main(void) {
  RUN(versions);
  RUN(finding);
  RUN(make_own);
  RUN(a_changed_byte);
  RUN(cut_short);
  RUN(files);
  RUN(a_copy_coming_in);
  return unit_done();
}
