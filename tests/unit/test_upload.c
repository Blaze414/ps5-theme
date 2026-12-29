#include "../../src/upload.c"

#include "web.h"

static int
receive(const char *query, const void *body, size_t len, long says, const char *part, uint32_t *crc) {
  int p[2]; request_t r; pthread_t t; char hex[9];
  memset(&r, 0, sizeof(r)); if(unit_pair(p)) return -9;
  snprintf(r.query, sizeof(r.query), "%s", query); r.fd = p[0]; r.io = malloc(IO_CHUNK); r.body = r.io; r.content_length = says;
  size_t first = len < 3 ? len : 3; memcpy(r.body, body, first); r.body_len = first;     /* (some of it came with the headers) */
  unit_client_t c = { p[1], (const char *)body + first, len - first, NULL, 0 }; pthread_create(&t, NULL, unit_client, &c);
  int rc = receive_upload(&r, part, crc, hex);
  if(!rc) { char want[9]; snprintf(want, sizeof(want), "%08x", *crc); CHECK_STR(hex, want); }
  shutdown(p[0], SHUT_WR); char rest[4096]; while(recv(p[0], rest, sizeof(rest), 0) > 0) { }
  pthread_join(t, NULL); close(p[0]); free(r.io); CHECK((rc != 0) == (c.n > 0)); free(c.got); return rc;
}

static void
receiving(void) {
  char part[PATH_MAX], other[PATH_MAX]; uint32_t crc; size_t n = 200000; char *b = malloc(n); for(size_t i = 0; i < n; i++) b[i] = (char)(i * 7);
  unit_fresh(); part_name(part, sizeof(part), "/x/y/a.png"); part_name(other, sizeof(other), "/x/y/a.png"); CHECK(strcmp(part, other)); CHECK(strstr(part, "-a.png.part") != NULL); part_name(other, sizeof(other), "bare"); CHECK(strstr(other, "-bare.part") != NULL);
  static const size_t sizes[] = { 1, 2, 3, 4, 65535, 65536, 65537, 200000 };
  for(int i = 0; i < 8; i++) { char q[40]; snprintf(q, sizeof(q), "crc=%08X", crc32_update(0, b, sizes[i])); CHECK_INT(receive(q, b, sizes[i], (long)sizes[i], part, &crc), 0); size_t m; uint8_t *g = unit_load(part, &m); CHECK(m == sizes[i] && !memcmp(g, b, m)); free(g); }
  unlink(part);
  CHECK_INT(receive("crc=00000001", b, 5000, 5000, part, &crc), -1); CHECK(!unit_there(part));
  CHECK_INT(receive("", b, 5000, 5001, part, &crc), -1); CHECK(!unit_there(part));            /* cut off */
  CHECK_INT(receive("", b, 5000, 4000, part, &crc), 0); struct stat st; CHECK(!stat(part, &st) && st.st_size == 4000); unlink(part);   /* never more than it said */
  unit_free_bytes(1000); CHECK_INT(receive("", b, 5000, 5000, part, &crc), -1); CHECK(!unit_there(part)); unit_free_bytes(100ull << 30);
  unit_run("rm -rf " INCOMING_DIR " && echo > " INCOMING_DIR); CHECK_INT(receive("", b, 10, 10, part, &crc), -1); unit_run("rm " INCOMING_DIR);
  upload_grace_s = -100; CHECK_INT(receive("", b, n, (long)n, part, &crc), -1); CHECK(!unit_there(part)); upload_grace_s = 60;   /* too slow */
  free(b);
}

static int
place(const char *id, const char *text, const char *dst, uint32_t crc, uint64_t length, int keep) {
  int p[2]; request_t r; uint64_t size = 0; memset(&r, 0, sizeof(r)); if(unit_pair(p)) return -9;
  r.fd = p[0]; fs_mkdirs(INCOMING_DIR); unit_put(INCOMING_DIR "/p.part", text);
  int rc = place_upload(&r, id, INCOMING_DIR "/p.part", dst, crc, &size, keep, length);
  CHECK(!unit_there(INCOMING_DIR "/p.part")); CHECK(rc || size == strlen(text)); close(p[0]); close(p[1]); return rc;
}
#define DST THEMES_DIR "/t/files/a/b.txt"
static void
placing(void) {
  unit_fresh(); unit_run("mkdir -p " THEMES_DIR "/t/files"); unit_put(THEMES_DIR "/t/theme.ini", "name=T\n");
  uint32_t crc = crc32_update(0, "hello", 5);
  CHECK_INT(place("t", "hello", DST, crc, 5, 1), 0); CHECK_STR(unit_get(DST), "hello"); CHECK(theme_unsaved("t"));
  CHECK_INT(place("t", "hello", DST, crc + 1, 5, 1), -1); CHECK(!unit_there(DST)); CHECK_INT(place("t", "hello", DST, crc, 6, 1), -1); CHECK(!unit_there(DST));
  CHECK_INT(place("gone", "hello", THEMES_DIR "/gone/files/a", crc, 5, 1), -1); CHECK(!unit_there(THEMES_DIR "/gone"));   /* deleted meanwhile: never made again */
  unit_run("mkdir -p " DST "/x"); CHECK_INT(place("t", "hello", DST, crc, 5, 0), -1);
}

/* Eight uploads of one file at once, with the theme discarded and copied under them: always one of them, whole. */
static atomic_int bad;
static void
many(int t) {
  char part[PATH_MAX], text[3000]; memset(text, 'a' + t, sizeof(text)); uint32_t crc = crc32_update(0, text, sizeof(text));
  for(int i = 0; i < 15; i++) {
    if(t == 7) { themes_lock(); if(theme_unsaved("t")) restore_snapshot("t"); themes_unlock(); continue; }
    int p[2]; request_t r; uint64_t size = 0; memset(&r, 0, sizeof(r)); if(unit_pair(p)) { atomic_fetch_add(&bad, 1); continue; }
    r.fd = p[0]; part_name(part, sizeof(part), DST); fs_mkdirs(INCOMING_DIR);
    FILE *f = fopen(part, "w"); fwrite(text, 1, sizeof(text), f); fclose(f);
    if(place_upload(&r, "t", part, DST, crc, &size, 1, sizeof(text))) atomic_fetch_add(&bad, 1);
    close(p[0]); close(p[1]);
  }
}
static void
at_once(void) {
  unit_run("rm -rf " DST); unit_threads(8, many); CHECK_INT(atomic_load(&bad), 0);
  if(unit_there(DST)) { size_t n; uint8_t *b = unit_load(DST, &n); int same = n == 3000; for(size_t i = 1; i < n; i++) same &= b[i] == b[0]; CHECK(same); free(b); }
  CHECK(unit_there(THEMES_DIR "/t/theme.ini")); unit_run("[ -z \"$(ls " INCOMING_DIR ")\" ]");
}

int main(void) { signal(SIGPIPE, SIG_IGN); RUN(receiving); RUN(placing); RUN(at_once); return unit_done(); }
