#include "../../src/access.c"

#include "unit.h"

static access_who_t who = { .peer = 0xc0a80132, .device = -1 };
static char why[200], key[65];

static void
again(void) {
  loaded = 0; ndevices = 0; mode = ACCESS_PAIRED; nasked = 0;
  memset(&code, 0, sizeof(code));
}

static void
hosts(void) {
  static const char *const good[] = { "192.168.1.20:8095", "localhost", "LOCALHOST:8095", "ps5", "ps5.local", "PS5.LAN", "a.home.arpa:1", "x.internal", "10.0.0.1" };
  static const char *const bad[] = { "", ":", ":80", "evil.com", "a.localx", ".local", "ps5:", "ps5:x", "ps5:123456", "ps5:80:80", "a_b", "a b", "[::1]:80", "192.168.1.20.evil.com", "local.com" };
  for(size_t i = 0; i < sizeof(good) / sizeof(*good); i++) { if(!host_ok(good[i])) printf("  refused: %s\n", good[i]); CHECK(host_ok(good[i])); }
  for(size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) { if(host_ok(bad[i])) printf("  taken: %s\n", bad[i]); CHECK(!host_ok(bad[i])); }
  char big[400];
  memset(big, 'a', sizeof(big) - 1); big[sizeof(big) - 1] = 0;
  CHECK(!host_ok(big));
}

static void
addresses(void) {
  static const uint32_t in[] = { 0x0a000000, 0x0affffff, 0x7f000001, 0xac100000, 0xac1fffff, 0xc0a80000, 0xc0a8ffff, 0xa9fe0001, 0x64400000, 0x647fffff };
  static const uint32_t out[] = { 0, 0x09ffffff, 0x0b000000, 0xac0fffff, 0xac200000, 0xc0a7ffff, 0xc0a90000, 0x643fffff, 0x64800000, 0x08080808, 0xffffffff };
  for(size_t i = 0; i < sizeof(in) / sizeof(*in); i++) CHECK(private_v4(in[i]));
  for(size_t i = 0; i < sizeof(out) / sizeof(*out); i++) CHECK(!private_v4(out[i]));
}

static void
pair(char *k) {
  CHECK_INT(access_pair_start(&who, why, sizeof(why)), 0);
  CHECK_INT(access_pair_finish(&who, code.digits, "Mozilla (iPhone) Safari/1", k, why, sizeof(why)), 0);
}

static void
pairing(void) {
  unit_fresh(); again();
  CHECK_INT(access_pair_finish(&who, "123456", NULL, key, why, sizeof(why)), 403);   /* none asked for */
  pair(key);
  CHECK_INT(strlen(key), 64);
  access_device_t list[DEVICES_MAX];
  CHECK_INT(access_list(list, DEVICES_MAX, &who), 1);
  CHECK_STR(list[0].name, "iPhone, Safari");
  CHECK_STR(list[0].addr, "192.168.1.50");
  CHECK_INT(access_pair_finish(&who, "000000", NULL, key, why, sizeof(why)), 403);   /* a code works once */
  char cookie[200];
  uint8_t h[32];
  snprintf(cookie, sizeof(cookie), "a=b; %s=%s", ACCESS_COOKIE, key);
  CHECK_INT(cookie_hash(cookie, h), 0);
  CHECK_INT(device_of(h), 0);
  again();
  load();   /* and from the file, after a restart */
  CHECK_INT(device_of(h), 0);
  CHECK(!strstr(unit_get(DEVICES_FILE), key));   /* only its hash is kept */
  CHECK_INT(access_list(list, 0, NULL), 0);
}

static void
cookies(void) {
  uint8_t h[32];
  char c[400];
  static const char *const bad[] = { "", "x", ACCESS_COOKIE "=", ACCESS_COOKIE "=abc", "x" ACCESS_COOKIE "=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef" };
  for(size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) CHECK_INT(cookie_hash(bad[i], h), -1);
  snprintf(c, sizeof(c), "%s=%s0", ACCESS_COOKIE, key);   /* one digit too many */
  CHECK_INT(cookie_hash(c, h), -1);
  snprintf(c, sizeof(c), "x%s=1; %s=%s", ACCESS_COOKIE, ACCESS_COOKIE, key);
  CHECK_INT(cookie_hash(c, h), 0);
}

/* Codes of every length, in memory of exactly that size: nothing past the end is read. */
static void
wrong_codes(void) {
  again(); load();
  static const char *const wrong[] = { "", "1", "12345", "1234567", "abcdef", "      " };
  for(size_t i = 0; i < sizeof(wrong) / sizeof(*wrong); i++) {
    code.digits[0] = 0;
    nasked = 0;
    access_pair_start(&who, why, sizeof(why));
    char *exact = strdup(wrong[i]);
    CHECK_INT(access_pair_finish(&who, exact, NULL, key, why, sizeof(why)), 403);
    free(exact);
  }
  nasked = 0; code.digits[0] = 0;
  access_pair_start(&who, why, sizeof(why));
  char right[7], bad[7];
  memcpy(right, code.digits, 7);
  for(int i = 0; i < 6; i++) {   /* each digit counts; and the fifth wrong one ends it */
    memcpy(bad, right, 7);
    bad[i] = bad[i] == '9' ? '0' : (char)(bad[i] + 1);
    CHECK_INT(access_pair_finish(&who, bad, NULL, key, why, sizeof(why)), 403);
    if(i == 4) { CHECK_STR(why, "too many wrong codes: ask for a new one"); break; }
  }
  CHECK_INT(access_pair_finish(&who, right, NULL, key, why, sizeof(why)), 403);
  access_who_t other = who;
  other.peer++;
  access_pair_start(&who, why, sizeof(why));
  CHECK_INT(access_pair_finish(&other, code.digits, NULL, key, why, sizeof(why)), 403);   /* another device's code */
  code.until = 0;
  CHECK_INT(access_pair_finish(&who, "123456", NULL, key, why, sizeof(why)), 403);        /* too late */
}

static void
asking_too_often(void) {
  again(); load();
  for(int i = 0; i < CODES_PER_10M; i++) { code.digits[0] = 0; CHECK_INT(access_pair_start(&who, why, sizeof(why)), 0); }
  code.digits[0] = 0;
  CHECK_INT(access_pair_start(&who, why, sizeof(why)), 429);
  for(int i = 0; i < nasked; i++) asked[i] -= 700;
  CHECK_INT(access_pair_start(&who, why, sizeof(why)), 0);
}

/* The list full: the one unused the longest makes room; when that can't be written, every device is as it was. */
static void
full_list(void) {
  unit_fresh(); again(); load();
  for(int i = 0; i < DEVICES_MAX; i++) { memset(devices[i].hash, i + 1, 32); devices[i].seen = 1000 + i; devices[i].added = 5; snprintf(devices[i].name, 48, "d%d", i); }
  devices[7].seen = 1;
  ndevices = DEVICES_MAX;
  save_devices();
  device_t before[DEVICES_MAX];
  memcpy(before, devices, sizeof(before));
  unit_run("rm " DEVICES_FILE " && mkdir -p " DEVICES_FILE "/x");
  access_pair_start(&who, why, sizeof(why));
  CHECK_INT(access_pair_finish(&who, code.digits, NULL, key, why, sizeof(why)), 500);
  CHECK_INT(ndevices, DEVICES_MAX);
  CHECK(!memcmp(before, devices, sizeof(before)));
  char id[9];
  hex(devices[3].hash, 4, id);
  CHECK_INT(access_forget(id), -1);
  CHECK_INT(access_forget("all"), -1);
  CHECK(ndevices == DEVICES_MAX && !memcmp(before, devices, sizeof(before)));
  unit_run("rm -r " DEVICES_FILE);
  pair(key);
  CHECK_INT(ndevices, DEVICES_MAX);
  uint8_t gone[32];
  memset(gone, 8, 32);
  CHECK_INT(device_of(gone), -1);
  CHECK_INT(access_forget(id), 1);
  CHECK_INT(access_forget(id), 0);
  CHECK_INT(access_forget("nobody"), 0);
  CHECK_INT(access_forget("all"), DEVICES_MAX - 1);
  CHECK_INT(ndevices, 0);
}

static void
damaged_files(void) {
  unit_put(DEVICES_FILE, "x\n\nabc\t1\t2\t1.2.3.4\tn\n"
           "00000000000000000000000000000000000000000000000000000000000000aa\t1\t2\t1.2.3.4\tone\n"
           "00000000000000000000000000000000000000000000000000000000000000ZZ\t1\t2\t1.2.3.4\tbad\n"
           "00000000000000000000000000000000000000000000000000000000000000bb\t1\t2\n"
           "00000000000000000000000000000000000000000000000000000000000000cc\t1");
  unit_put(ACCESS_FILE, "mode=everyone\nmode=\nMODE=network\n");
  again(); load();
  CHECK_INT(ndevices, 2);
  CHECK_INT(mode, ACCESS_PAIRED);   /* what makes no sense is the careful one */
  unit_run("head -c 200000 /dev/urandom > " DEVICES_FILE);
  again(); load();
  CHECK_INT(ndevices, 0);
  unit_run("rm " DEVICES_FILE);
}

static void
modes(void) {
  again();
  CHECK_INT(access_set_mode(3), -1);
  CHECK_INT(access_set_mode(-1), -1);
  CHECK_INT(access_mode_parse(NULL), -1);
  CHECK_INT(access_mode_parse("Paired"), -1);
  CHECK_STR(access_mode_name(9), "paired");
  for(int m = 0; m < 3; m++) {
    CHECK_INT(access_set_mode(m), 0);
    again();
    CHECK_INT(access_mode(), m);
    CHECK_INT(access_mode_parse(access_mode_name(m)), m);
  }
  CHECK_INT(access_pair_start(&who, why, sizeof(why)), 403);
  CHECK_INT(access_pair_finish(&who, "1", NULL, key, why, sizeof(why)), 409);
  access_set_mode(ACCESS_NETWORK);
  CHECK_INT(access_pair_start(&who, why, sizeof(why)), 0);
  unit_run("rm " ACCESS_FILE " && mkdir -p " ACCESS_FILE "/x");
  CHECK(access_set_mode(ACCESS_PAIRED));
  CHECK_INT(access_mode(), ACCESS_NETWORK);   /* it said it failed: nothing changed */
  unit_run("rm -r " ACCESS_FILE);
  access_who_t w;
  CHECK_INT(access_gate(-1, NULL, NULL, 0, &w, why, sizeof(why)), 403);
}

static void
device_names(void) {
  static const char *const ua[][2] = { { NULL, "Device" }, { "", "Device" }, { "Mozilla PlayStation 5", "PlayStation" }, { "Android Mobile Chrome/1 Safari/1", "Android phone, Chrome" },
    { "Android Chrome/1", "Android tablet, Chrome" }, { "Macintosh Edg/1 Chrome/1", "Mac, Edge" }, { "Windows Firefox/2", "Windows PC, Firefox" }, { "CrOS Linux", "Chromebook" }, { "Linux", "Linux computer" } };
  char n[48], tiny[5];
  for(size_t i = 0; i < sizeof(ua) / sizeof(*ua); i++) { device_name(ua[i][0], n, sizeof(n)); CHECK_STR(n, ua[i][1]); }
  device_name("Windows", tiny, sizeof(tiny)); CHECK_STR(tiny, "Wind");
}

static void
at_once(int t) {
  char w[200];
  access_device_t list[8];
  for(int i = 0; i < 40; i++) {
    access_mode(); access_list(list, 8, NULL);
    if(t == 0) access_set_mode(i % 3);
    if(t == 1) access_forget("all");
    if(t >= 2) { access_who_t me = { .peer = 0x0a000000u + (uint32_t)t, .device = -1 }; char k[65]; access_pair_start(&me, w, sizeof(w)); access_pair_finish(&me, "000000", "x", k, w, sizeof(w)); }
  }
}
static void
threads(void) {
  again();
  unit_threads(6, at_once);
  CHECK(ndevices >= 0 && ndevices <= DEVICES_MAX);
}

int
main(void) {
  RUN(hosts);
  RUN(addresses);
  RUN(pairing);
  RUN(cookies);
  RUN(wrong_codes);
  RUN(asking_too_often);
  RUN(full_list);
  RUN(damaged_files);
  RUN(modes);
  RUN(device_names);
  RUN(threads);
  return unit_done();
}
