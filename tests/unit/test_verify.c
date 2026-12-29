#include "../../src/verify.c"

#include "unit.h"

static int one(const char *path, const uint8_t *b, size_t n, char *why) { image_info_t i; (void)path; if(image_probe_mem(b, n, &i)) { strcpy(why, "not a picture"); return -1; } return image_check_mem(b, n, i.format, why, 300); }
static void whole(void) { unit_media("webp", ".webp", one); unit_media("png", ".png", one); unit_media("jpeg", ".jpg", one); }

static void
looked_at(void) {
  image_info_t i;
  static const struct { const char *path; int format; uint32_t w, h; } all[] = { { "/tmp/media/webp/ok-lossy.webp", IMG_WEBP, 64, 64 }, { "/tmp/media/webp/ok-lossless.webp", IMG_WEBP, 16, 8 }, { "/tmp/media/webp/ok-ext.webp", IMG_WEBP, 64, 32 }, { "/tmp/media/png/ok-6-8-0.png", IMG_PNG, 9, 7 }, { "/tmp/media/jpeg/ok-96x54.jpg", IMG_JPEG, 96, 54 } };
  for(int k = 0; k < 5; k++) { CHECK_INT(image_probe(all[k].path, &i), 0); CHECK(i.format == all[k].format && i.width == all[k].w && i.height == all[k].h); }
  CHECK_INT(image_probe("/none", &i), -1); CHECK_INT(image_probe("/tmp", &i), -1); CHECK_INT(image_probe("/dev/null", &i), -1);
  static const struct { const char *path; int format; } names[] = { { "/a.png", IMG_PNG }, { "/a.PNG", IMG_PNG }, { "/a.jpg", IMG_JPEG }, { "/a.JPEG", IMG_JPEG }, { "/a.webp", IMG_WEBP }, { "/a", IMG_NONE }, { "/a.png/b", IMG_NONE }, { "/a.pngx", IMG_NONE }, { "", IMG_NONE }, { ".", IMG_NONE } };
  for(int k = 0; k < 10; k++) CHECK_INT(image_format_for_path(names[k].path), names[k].format);
  for(int k = 0; k < 6; k++) CHECK(image_format_name(k)[0]);
}

static int use(const uint8_t *b, size_t n) { char why[300]; image_info_t i; return image_probe_mem(b, n, &i) || image_check_mem(b, n, i.format, why, sizeof(why)); }
static void
damaged(void) {
  static const char *const f[] = { "ok-lossy.webp", "ok-lossless.webp", "ok-ext.webp" };
  for(int i = 0; i < 3; i++) { char p[100]; size_t n; int cut; snprintf(p, sizeof(p), "/tmp/media/webp/%s", f[i]); uint8_t *b = unit_load(p, &n); unit_hurt(b, n, 1, use, &cut); CHECK_INT(cut, 0); free(b); }
}

int main(void) { unit_run("python3 tests/unit/media.py webp png jpeg"); RUN(whole); RUN(looked_at); RUN(damaged); return unit_done(); }
