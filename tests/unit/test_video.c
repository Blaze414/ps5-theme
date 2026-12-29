#include "../../src/video.c"

#include "unit.h"

static int one(const char *path, const uint8_t *b, size_t n, char *why) { (void)b; (void)n; return video_check(path, why, 300) < 0 ? -1 : 0; }
static void
whole(void) {
  char why[300];
  unit_media("video", ".mp4", one);
  CHECK_INT(video_check("/tmp/media/video/ok-avc3.mp4", why, sizeof(why)), VIDEO_H264); CHECK_INT(video_check("/tmp/media/video/ok-hev1.mp4", why, sizeof(why)), VIDEO_HEVC);
  CHECK_INT(video_check("/none", why, sizeof(why)), -1); CHECK_INT(video_check("/tmp", why, sizeof(why)), -1);
  static const uint8_t b8[8] = { 1, 2, 3, 4, 5, 6, 7, 0xff }; CHECK(be64(b8) == 0x01020304050607ffull);
}

/* co64: the same table with 8 bytes a chunk, one past the end of the file. */
static void
far_chunks(void) {
  size_t n, at = 0;
  char why[300];
  uint8_t *b = unit_load("/tmp/media/video/ok-avc1.mp4", &n), *w = calloc(1, n + 4);
  for(size_t i = 0; i + 4 < n; i++) if(!memcmp(b + i, "stco", 4)) at = i;
  /* stco: size type version count offset -> co64 with a wider offset; every box around it 4 bytes longer. */
  memcpy(w, b, at + 12); memcpy(w + at, "co64", 4); memcpy(w + at + 16, b + at + 12, n - at - 12);
  static const char *const around[] = { "moov", "trak", "mdia", "minf", "stbl", "co64" };
  for(int k = 0; k < 6; k++) for(size_t i = 4; i < at + 8; i++) if(!memcmp(w + i, around[k], 4)) { w[i - 1] = (uint8_t)(w[i - 1] + 4); if(w[i - 1] < 4) w[i - 2]++; }
  unit_save("/tmp/w.mp4", w, n + 4);
  int rc = video_check("/tmp/w.mp4", why, sizeof(why)); if(rc < 0) printf("  %s\n", why); CHECK_INT(rc, VIDEO_H264);
  w[at + 12] = 0xff; unit_save("/tmp/w.mp4", w, n + 4); CHECK_INT(video_check("/tmp/w.mp4", why, sizeof(why)), -1);
  free(b); free(w);
}

static int use(const uint8_t *b, size_t n) { char why[300]; unit_save("/dev/shm/unit.mp4", b, n); return video_check("/dev/shm/unit.mp4", why, sizeof(why)) < 0; }
static void
damaged(void) {
  static const char *const f[] = { "ok-avc1.mp4", "ok-hvc1.mp4", "ok-stss.mp4", "ok-ctts.mp4" };
  for(int i = 0; i < 4; i++) { char p[100]; size_t n; int cut; snprintf(p, sizeof(p), "/tmp/media/video/%s", f[i]); uint8_t *b = unit_load(p, &n); unit_hurt(b, n, 1, use, &cut); CHECK_INT(cut, 0); free(b); }
}

int main(void) { unit_run("python3 tests/unit/media.py video"); RUN(whole); RUN(far_chunks); RUN(damaged); return unit_done(); }
