#include "../../src/policy.c"

#include "unit.h"

static void
kinds_of_files(void) {
  static const struct { const char *path; int kind; } all[] = {
    { "/a/b.png", KIND_IMAGE }, { "/a/b.PNG", KIND_IMAGE }, { "/a/b.jpg", KIND_IMAGE }, { "/a/b.svg", KIND_SVG }, { "/a/b.wav", KIND_AUDIO }, { "/a/b.dds", KIND_TEXTURE }, { "/a/b.rco", KIND_RCO },
    { "/a/b.otf", KIND_FONT }, { "/a/b.mp4", KIND_VIDEO }, { "/a/.png", KIND_BLOCKED }, { "/a/png", KIND_BLOCKED }, { "", KIND_BLOCKED }, { "/a/b.elf", KIND_BLOCKED }, { "/a/b.prx", KIND_BLOCKED },
    { "/a/b.js", KIND_BLOCKED }, { "/a/b.json", KIND_BLOCKED }, { "/a/b.png.js", KIND_BLOCKED }, { "/a/b.png/", KIND_BLOCKED },
    { "/user/appmeta/PPSA00001/icon0.png", KIND_IMAGE }, { "/user/appmeta/PPSA00001/pic0.dds", KIND_TEXTURE }, { "/user/appmeta/PPSA00001/param.json", KIND_BLOCKED }, { "/user/appmeta/PPSA00001/snd0.at9", KIND_BLOCKED },
    { "/user/appmeta/PPSA00001/a.svg", KIND_BLOCKED }, { "/user/app/PPSA00001/sce_sys/icon0.png", KIND_IMAGE }, { "/user/app/PPSA00001/sce_sys/sub/icon0.png", KIND_BLOCKED }, { "/user/app/PPSA00001/icon0.png", KIND_BLOCKED },
    { "/user/app/PPSA00001/sce_sysx/icon0.png", KIND_BLOCKED }, { "/user/app/" TITLE_ID "/sce_sys/icon0.png", KIND_BLOCKED }, { "/user/app/" TITLE_ID "x/sce_sys/icon0.png", KIND_IMAGE }, { "/user/app//sce_sys/a.png", KIND_BLOCKED },
    { CATALOG_DIR "/appmeta/P/icon0.png", KIND_IMAGE }, { CATALOG_DIR "/appmeta/P/s/icon0.png", KIND_BLOCKED }, { CATALOG_DIR "/appmeta/icon0.png", KIND_BLOCKED }, { CATALOG_DIR "/other/P/icon0.png", KIND_BLOCKED },
    { STOCK_DIR "/13.42/user/app/PPSA00001/eboot.png", KIND_BLOCKED } };
  for(size_t i = 0; i < sizeof(all) / sizeof(*all); i++) { if(asset_kind(all[i].path) != all[i].kind) printf("  %s\n", all[i].path); CHECK_INT(asset_kind(all[i].path), all[i].kind); }
  CHECK(title_folder("/user/appmeta/X") && title_folder("/user/app/X/sce_sys") && title_folder(CATALOG_DIR "/conceptmeta/9"));
  CHECK(!title_folder("/user/appmeta/") && !title_folder("/user/appmeta") && !title_folder("/user/appmeta/X/y") && !title_folder("/user/app/X") && !title_folder(CATALOG_DIR "/appmeta") && !title_folder(CATALOG_DIR "/appmeta/") && !title_folder(""));
  CHECK(app_path_ok("/elsewhere") && app_path_ok("/user/app/X/sce_sys/a") && !app_path_ok("/user/app/X/sce_sys") && !app_path_ok("/user/app/X/eboot.bin") && !app_path_ok("/user/app/"));
  for(int k = -1; k < 12; k++) { CHECK(asset_kind_name(k)[0]); CHECK((asset_size_limit(k) > 0) == (k >= KIND_IMAGE && k <= KIND_RCO)); }
}

static uint8_t w[600];
static size_t
wav(uint32_t fmt_size, uint16_t format, uint16_t ch, uint32_t rate, uint16_t bits, uint32_t data) {
  memset(w, 0, sizeof(w));
  memcpy(w, "RIFF\0\0\0\0WAVEfmt ", 16); memcpy(w + 16, &fmt_size, 4); memcpy(w + 20, &format, 2); memcpy(w + 22, &ch, 2); memcpy(w + 24, &rate, 4); memcpy(w + 34, &bits, 2);
  size_t at = 20 + fmt_size;
  if(at + 8 > sizeof(w)) at = 60;
  memcpy(w + at, "data", 4); memcpy(w + at + 4, &data, 4);
  return at + 8;
}
static void save(const char *p, const void *d, size_t n) { FILE *f = fopen(p, "w"); fwrite(d, 1, n, f); fclose(f); }

static void
sounds(void) {
  wav_info_t i;
  char why[200];
  size_t n = wav(16, 1, 2, 48000, 16, 100);
  save("/tmp/w.wav", w, n + 100);
  CHECK_INT(wav_probe("/tmp/w.wav", &i), 0);
  CHECK(i.format == 1 && i.channels == 2 && i.rate == 48000 && i.bits == 16 && i.data_offset == 44 && i.data_size == 100);
  CHECK_INT(music_wav_ok("/tmp/w.wav", &i, why, sizeof(why)), 0); CHECK_STR(why, "music is too short");
  save("/tmp/w.wav", w, n + 99); CHECK_INT(wav_probe("/tmp/w.wav", &i), -1);   /* one byte short of what it says */
  for(size_t k = 0; k <= n; k++) { save("/tmp/w.wav", w, k); wav_probe("/tmp/w.wav", &i); if(k < n) CHECK_INT(wav_probe("/tmp/w.wav", &i), -1); }
  static const uint32_t sizes[] = { 0, 15, 17, 0x7fffffff, 0xfffffff8, 0xffffffff };
  for(size_t k = 0; k < 6; k++) { n = wav(16, 1, 2, 48000, 16, 10); memcpy(w + 16, &sizes[k], 4); save("/tmp/w.wav", w, sizeof(w)); CHECK_INT(wav_probe("/tmp/w.wav", &i), -1); }
  n = wav(16, 1, 2, 48000, 16, 0xffffffff); save("/tmp/w.wav", w, n + 100); CHECK_INT(wav_probe("/tmp/w.wav", &i), -1);
  n = wav(16, 1, 0, 48000, 16, 10); save("/tmp/w.wav", w, n + 100); CHECK_INT(wav_probe("/tmp/w.wav", &i), -1);
  n = wav(16, 1, 2, 0, 16, 10); save("/tmp/w.wav", w, n + 100); CHECK_INT(wav_probe("/tmp/w.wav", &i), -1);
  CHECK_INT(wav_probe("/tmp/none.wav", &i), -1); CHECK_INT(wav_probe("/tmp", &i), -1);
  static const struct { int f, ch, r, b; } odd[] = { { 3, 2, 48000, 16 }, { 1, 1, 48000, 16 }, { 1, 2, 44100, 16 }, { 1, 2, 48000, 24 } };
  for(int k = 0; k < 4; k++) { n = wav(16, (uint16_t)odd[k].f, (uint16_t)odd[k].ch, (uint32_t)odd[k].r, (uint16_t)odd[k].b, 100); save("/tmp/w.wav", w, n + 100); CHECK_INT(music_wav_ok("/tmp/w.wav", &i, why, sizeof(why)), 0); }
  uint8_t *big = calloc(1, 44 + 19200);
  n = wav(16, 1, 2, 48000, 16, 19200); memcpy(big, w, 44); save("/tmp/m.wav", big, 44 + 19200);
  CHECK_INT(music_wav_ok("/tmp/m.wav", &i, why, sizeof(why)), 1);
  free(big);
}

static void
containers(void) {
  CHECK_INT(font_container((const uint8_t *)"\0\1\0\0", 4), 1); CHECK_INT(font_container((const uint8_t *)"OTTO", 4), 2); CHECK_INT(font_container((const uint8_t *)"OTT", 3), 0); CHECK_INT(font_container((const uint8_t *)"", 0), 0);
  CHECK_INT(font_container((const uint8_t *)"ttcf", 4), 3); CHECK_INT(font_container((const uint8_t *)"wOFF", 4), 4); CHECK_INT(font_container((const uint8_t *)"wOF2", 4), 5);
  CHECK_INT(video_container((const uint8_t *)"\0\0\0\0ftypisom", 12), 1); CHECK_INT(video_container((const uint8_t *)"\0\0\0\0ftypiso", 11), 0); CHECK_INT(video_container((const uint8_t *)"\x1a\x45\xdf\xa3", 4), 2);
}

static void
forget(void) { free(checked); checked = NULL; nchecked = checked_loaded = checked_lines = 0; asset_checks_remembered(); }

/* A small picture in the console's place, and one that fits, doesn't, or isn't one. */
#define PNG(path, wd, ht) "python3 -c \"import zlib,struct;c=lambda t,d:struct.pack('>I',len(d))+t+d+struct.pack('>I',zlib.crc32(t+d));" \
  "open('" path "','wb').write(b'\\x89PNG\\r\\n\\x1a\\n'+c(b'IHDR',struct.pack('>IIBBBBB'," #wd "," #ht ",8,6,0,0,0))+c(b'IDAT',zlib.compress(b'\\0'*((" #wd "*4+1)*" #ht ")))+c(b'IEND',b''))\""
static void
remembered(void) {
  char why[200];
  fs_id_t id;
  unit_fresh(); forget();
  unit_run("rm -rf /tmp/p && mkdir -p /tmp/p && " PNG("/tmp/p/stock.png", 8, 8) " && " PNG("/tmp/p/a.png", 8, 8) " && " PNG("/tmp/p/b.png", 9, 8) " && cp /tmp/p/a.png /tmp/p/c.png && truncate -s -20 /tmp/p/c.png");
  CHECK_INT(asset_validate_id("/tmp/p/a.png", "/tmp/p/stock.png", why, sizeof(why), &id), 0); CHECK(id.ino != 0);
  CHECK_INT(asset_validate("/tmp/p/b.png", "/tmp/p/stock.png", why, sizeof(why)), -1); CHECK(strstr(why, "9x8") != NULL);
  CHECK_INT(asset_validate("/tmp/p/c.png", "/tmp/p/stock.png", why, sizeof(why)), -1);
  CHECK_INT(asset_checks_remembered(), 0);
  char again[200];
  CHECK_INT(asset_validate("/tmp/p/a.png", "/tmp/p/stock.png", again, sizeof(again)), 0);
  CHECK_INT(asset_validate("/tmp/p/c.png", "/tmp/p/stock.png", again, sizeof(again)), -1); CHECK_STR(again, why);
  CHECK_INT(asset_checks_remembered(), 2); CHECK_INT(asset_checks_remembered(), 0);
  forget();
  CHECK_INT(asset_validate("/tmp/p/c.png", "/tmp/p/stock.png", again, sizeof(again)), -1); CHECK_STR(again, why);
  CHECK_INT(asset_checks_remembered(), 1);   /* from the file, after a restart */
  unit_run("cp /tmp/p/a.png /tmp/p/n && mv /tmp/p/n /tmp/p/c.png");
  CHECK_INT(asset_validate("/tmp/p/c.png", "/tmp/p/stock.png", why, sizeof(why)), 0);   /* another file under the name */
  CHECK_INT(asset_checks_remembered(), 0);
  unit_run("sed -i 's/^" PLUGIN_VERSION "r/0.01r/' " CHECKED_FILE);
  forget();
  CHECK_INT(asset_validate("/tmp/p/a.png", "/tmp/p/stock.png", why, sizeof(why)), 0); CHECK_INT(asset_checks_remembered(), 0);   /* another version's word isn't taken */
  static const char *const no[] = { "/tmp/p/none.png", "/tmp/p", "/dev/null" };
  for(size_t i = 0; i < 3; i++) CHECK_INT(asset_validate(no[i], "/tmp/p/stock.png", why, sizeof(why)), -1);
  CHECK_INT(asset_validate("/tmp/p/a.png", "/tmp/p/none.png", why, sizeof(why)), -1);
  CHECK_INT(asset_validate("/tmp/p/a.png", "/tmp/p/a.elf", why, sizeof(why)), -1);
  CHECK_INT(asset_validate("/tmp/p/a.png", "/user/app/X/a.png", why, sizeof(why)), -1);
}

static void
a_damaged_memory(void) {
  char why[200];
  unit_run("head -c 300000 /dev/urandom > " CHECKED_FILE); forget();
  CHECK_INT(asset_validate("/tmp/p/a.png", "/tmp/p/stock.png", why, sizeof(why)), 0);
  unit_run("rm " CHECKED_FILE "; mkdir -p " CHECKED_FILE "/x"); forget();   /* it can't be kept: checked all the same */
  CHECK_INT(asset_validate("/tmp/p/a.png", "/tmp/p/stock.png", why, sizeof(why)), 0);
  CHECK_INT(asset_validate("/tmp/p/b.png", "/tmp/p/stock.png", why, sizeof(why)), -1);
  unit_run("rm -r " CHECKED_FILE); forget();
  checked_t c = { .ok = 1 };
  for(int i = 0; i < CHECKED_MAX + 10; i++) { c.cand.ino = (unsigned long long)i + 1; checked_add(&c); }
  CHECK_INT(nchecked, CHECKED_MAX / 2 + 10); CHECK_INT(checked[nchecked - 1].cand.ino, CHECKED_MAX + 10);
  for(int i = 0; i < 10; i++) { c.cand.ino = CHECKED_MAX + 10; checked_add(&c); }
  CHECK_INT(nchecked, CHECKED_MAX / 2 + 10);
  checked_lines = 1 << 20; c.cand.ino = 1; checked_save(&c);   /* written afresh, shorter */
  CHECK_INT(checked_lines, nchecked);
  forget();
}

static atomic_int wrong;
static void
checks(int t) {
  char why[200];
  static const char *const f[] = { "/tmp/p/a.png", "/tmp/p/b.png", "/tmp/p/c.png" };
  for(int i = 0; i < 60; i++) { int k = (t + i) % 3; if((asset_validate(f[k], "/tmp/p/stock.png", why, sizeof(why)) == 0) != (k != 1)) atomic_fetch_add(&wrong, 1); }
}
static void threads(void) { forget(); unit_run("rm -f " CHECKED_FILE); unit_threads(8, checks); CHECK_INT(atomic_load(&wrong), 0); CHECK(nchecked == 3); }

int main(void) { RUN(kinds_of_files); RUN(sounds); RUN(containers); RUN(remembered); RUN(a_damaged_memory); RUN(threads); return unit_done(); }
