#include "../../src/fsguard.c"

#include "unit.h"

#define D BASE_DIR "/u"

/* Every way to write, at `path`: all refused, and nothing there after. */
static void
refused(const char *path) {
  char other[] = D "/file";
  int fd;
  CHECK((fd = fs_open_write(path)) < 0); if(fd >= 0) close(fd);
  CHECK((fd = fs_open_append(path, 1)) < 0); if(fd >= 0) close(fd);
  CHECK(fs_write_file(path, "x", 1));
  CHECK(fs_append_file(path, "x", 1));
  CHECK(fs_rename(other, path));
  CHECK(fs_link(other, path));
  CHECK(fs_symlink("x", path));
  CHECK(fs_copy_file(other, path));
  CHECK_STR(unit_get(other), "kept");
}

static void
nowhere_else(void) {
  unit_fresh();
  unit_run("rm -rf /tmp/out && mkdir -p " D "/dir /tmp/out && echo safe > /tmp/out/there && ln -sfn /tmp/out " D "/link && ln -sf /tmp/out/there " D "/dir/file-link");
  unit_put(D "/file", "kept");
  static const char *const bad[] = { "/etc/unit", "/data/ps5-themex/a", "/data/a", "relative", "", D "/../../a", D "//a", D "/./a", D "/a/", D "/link/new", D "/link/there", D "/none/a", D "/.", D "/.." };
  for(size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) refused(bad[i]);
  CHECK(fs_open_write(D "/dir/file-link") < 0);   /* the last part is a link itself */
  CHECK(fs_append_file(D "/dir/file-link", "x", 1));
  CHECK_STR(unit_get("/tmp/out/there"), "safe\n");
  CHECK(!unit_there("/tmp/out/new") && !unit_there("/etc/unit") && !unit_there("/data/a"));
  static const char *const gone[] = { "/tmp/out/there", D "/link/there", D "/../../tmp/out/there" };
  for(size_t i = 0; i < 3; i++) { CHECK(fs_unlink(gone[i])); CHECK(fs_rmdir(gone[i])); CHECK(fs_rm_rf_under(D, gone[i])); }
  CHECK(fs_mkdirs("/tmp/out/new")); CHECK(fs_mkdirs(D "/link/new")); CHECK(fs_mkdirs("")); CHECK(fs_mkdirs(NULL)); CHECK(fs_mkdirs(D "/file/x"));
  CHECK_INT(fs_mkdirs("/tmp/out"), 0);
  char deep[PATH_MAX + 100];
  memset(deep, 'a', sizeof(deep)); memcpy(deep, D "/", sizeof(D)); deep[sizeof(deep) - 1] = 0;
  refused(deep);
  deep[sizeof(D) + 300] = 0;
  refused(deep);
  CHECK(fs_mkdirs(deep));
  CHECK_STR(unit_get("/tmp/out/there"), "safe\n");
}

static void
reading(void) {
  static const char *const no[] = { D "/link/there", D "/dir/file-link", D "/dir", D "/none", "/tmp/out/there", BASE_DIR, D "/../u/file", "" };
  for(size_t i = 0; i < sizeof(no) / sizeof(*no); i++) CHECK(!fs_read_within(no[i], BASE_DIR));
  CHECK(!fs_read_within(D "/file", BASE_DIR "/other") && !fs_read_within(NULL, BASE_DIR) && !fs_read_within(D "/file", NULL));
  CHECK(fs_read_within(D "/file", BASE_DIR) && fs_read_within(D "/file", D));
  unit_run("mkfifo " D "/pipe");
  CHECK(!fs_read_within(D "/pipe", BASE_DIR));   /* at once, never waiting on it */
  CHECK(fs_open_write(D "/pipe") < 0);
  CHECK(fs_link(D "/pipe", D "/pipe2"));
  int fd = fs_open_dir(D);
  CHECK(fd >= 0); close(fd);
  CHECK(fs_open_dir(D "/link") < 0 && fs_open_dir(D "/file") < 0 && fs_open_dir("/tmp") < 0);
}

static void
writing(void) {
  unsigned g = fs_generation();
  CHECK_INT(fs_write_file(D "/a", "one", 3), 0);
  CHECK(fs_generation() != g);
  CHECK_INT(fs_write_file(D "/a", "", 0), 0); CHECK_STR(unit_get(D "/a"), "");
  CHECK_INT(fs_append_file(D "/a", "x", 1), 0); CHECK_INT(fs_append_file(D "/a", "", 0), 0); CHECK_STR(unit_get(D "/a"), "x");
  CHECK_INT(fs_write_synced(D "/a", "two", 3), 0); CHECK_STR(unit_get(D "/a"), "two");
  unit_put("/tmp/ps5-theme-fail-fsync", "");
  CHECK_INT(fs_write_file(D "/a", "lost", 4), -1);   /* a disk that fails: the old file stays, nothing left beside it */
  CHECK_INT(fs_write_synced(D "/a", "lost", 4), -1);
  unlink("/tmp/ps5-theme-fail-fsync");
  CHECK_STR(unit_get(D "/a"), "two");
  CHECK_INT(fs_write_file(D "/dir", "x", 1), -1);
  unit_run("[ -z \"$(find " D " -name '*.part')\" ]");
  char name[300];
  snprintf(name, sizeof(name), D "/%0250d", 0);
  CHECK_INT(fs_write_file(name, "x", 1), -1);   /* no room for its temporary name */
  CHECK_INT(fs_copy_file(D "/a", D "/b"), 0); CHECK_STR(unit_get(D "/b"), "two");
  CHECK_INT(fs_copy_file(D "/none", D "/c"), -1); CHECK(!unit_there(D "/c"));
  CHECK_INT(fs_rename(D "/b", D "/c"), 0); CHECK(!unit_there(D "/b"));
  CHECK_INT(fs_unlink(D "/c"), 0); CHECK_INT(fs_unlink(D "/c"), -1);
  CHECK_INT(fs_mkdirs(D "/x/y/z"), 0); CHECK_INT(fs_mkdirs(D "/x/y/z"), 0);
  CHECK_INT(fs_rmdir(D "/x/y"), -1); CHECK_INT(fs_rmdir(D "/x/y/z"), 0);
}

static void
room(void) {
  unit_free_bytes(FS_RESERVE); CHECK_INT(fs_room_for(0), -1); CHECK_INT(errno, ENOSPC);
  unit_free_bytes(FS_RESERVE + 10); CHECK_INT(fs_room_for(10), 0); CHECK_INT(fs_room_for(11), -1); CHECK_INT(fs_room_for(UINT64_MAX), -1);
  unit_free_bytes(0); CHECK_INT(fs_room_for(1), -1);
  CHECK_INT(fs_copy_file(D "/a", D "/full"), -1); CHECK(!unit_there(D "/full"));
  unit_free_bytes(100ull << 30);
}

static void
trees(void) {
  unit_run("mkdir -p " D "/t/s && echo 12345 > " D "/t/s/f && echo cut > " D "/t/g.part && ln -s /tmp/out " D "/t/l && mkfifo " D "/t/p");
  CHECK_INT(fs_copy_tree(D "/t", D "/t2"), 0);
  CHECK_STR(unit_get(D "/t2/s/f"), "12345\n");
  CHECK(!unit_there(D "/t2/g.part") && !unit_there(D "/t2/l") && !unit_there(D "/t2/p"));
  CHECK_INT(fs_copy_tree(D "/t", D "/t2"), -1);
  CHECK_INT(fs_copy_tree("/tmp/out", D "/t3"), -1); CHECK_INT(fs_copy_tree(D "/link", D "/t3"), -1);
  CHECK_INT(fs_link_tree(D "/t", D "/t4"), 0);
  struct stat a, b;
  CHECK(!stat(D "/t/s/f", &a) && !stat(D "/t4/s/f", &b) && a.st_ino == b.st_ino);
  setenv("PS5THEME_TEST_NO_LINKS", "1", 1);
  CHECK_INT(fs_link_tree(D "/t", D "/t5"), 0); CHECK_STR(unit_get(D "/t5/s/f"), "12345\n");
  unsetenv("PS5THEME_TEST_NO_LINKS");
  CHECK_INT(fs_tree_bytes(D "/t2"), 6); CHECK_INT(fs_tree_bytes(D "/none"), 0); CHECK_INT(fs_tree_bytes("/tmp/out"), 0);
  CHECK_INT(fs_rm_rf_under(D, D "/t"), 0);
  CHECK(!unit_there(D "/t") && unit_there("/tmp/out/there"));   /* a link goes, never what it points to */
  CHECK_INT(fs_rm_rf_under(D, D "/t"), 0);
  CHECK(fs_rm_rf_under(D, D)); CHECK(fs_rm_rf_under(D, D "/")); CHECK(fs_rm_rf_under(D, BASE_DIR "/themes"));
}

static void
too_deep_or_mounted(void) {
  unit_run("p=" D "/deep; for i in $(seq 70); do p=$p/d; done; mkdir -p $p && echo x > " D "/deep/first");
  CHECK_INT(fs_rm_rf_under(D, D "/deep"), -1); CHECK_INT(errno, ELOOP);
  CHECK(unit_there(D "/deep/first"));   /* none of it, rather than part */
  CHECK_INT(fs_copy_tree(D "/deep", D "/deep2"), -1);
  unit_run("rm -rf " D "/deep " D "/deep2; mkdir -p " D "/m/in && mount --bind /tmp/out " D "/m/in");
  CHECK_INT(fs_rm_rf_under(D, D "/m"), -1);
  CHECK(unit_there("/tmp/out/there") && unit_there(D "/m"));
  unit_run("umount " D "/m/in");
  CHECK_INT(fs_rm_rf_under(D, D "/m"), 0);
}

static int yes(const char *p) { return unit_there(p); }
static int no(const char *p) { (void)p; return 0; }
static void
installed_copies(void) {
  unit_run("rm -rf /data/etaHEN /data/OnionHEN /data/pldmgr && mkdir -p /data/etaHEN/plugins/sub /data/OnionHEN/payloads /data/pldmgr/payloads/local/x/y && cd /data && touch etaHEN/plugins/a.plugin etaHEN/plugins/a.txt etaHEN/plugins/sub/b.elf OnionHEN/payloads/c.elf pldmgr/payloads/local/x/d.elf pldmgr/payloads/local/x/y/e.elf && ln -s /tmp/out/there etaHEN/plugins/l.elf");
  CHECK_INT(fs_replace_payload("/data/etaHEN/plugins/a.plugin", "new", 3, yes), 0); CHECK_STR(unit_get("/data/etaHEN/plugins/a.plugin"), "new");
  CHECK_INT(fs_replace_payload("/data/OnionHEN/payloads/c.elf", "new", 3, NULL), 0);
  CHECK_INT(fs_replace_payload("/data/pldmgr/payloads/local/x/d.elf", "new", 3, yes), 0);
  CHECK_INT(fs_replace_payload("/data/etaHEN/plugins/a.plugin", "bad", 3, no), -1); CHECK_STR(unit_get("/data/etaHEN/plugins/a.plugin"), "new");
  static const char *const bad[] = { "/data/etaHEN/plugins/a.txt", "/data/etaHEN/plugins/none.elf", "/data/etaHEN/plugins/sub/b.elf", "/data/etaHEN/plugins/l.elf",
    "/data/pldmgr/payloads/local/x/y/e.elf", "/data/etaHEN/plugins", "/data/etaHEN/plugins/../a.elf", "/tmp/a.elf", "", D "/x.elf", "/data/etaHEN/plugins/.elf/" };
  for(size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) CHECK(fs_replace_payload(bad[i], "x", 1, NULL));
  CHECK(fs_replace_payload(NULL, "x", 1, NULL));
  unit_run("[ -z \"$(find /data -name '*ps5theme-new')\" ] && rm -rf /data/etaHEN /data/OnionHEN /data/pldmgr");
}

static void
the_apps_files(void) {
  static const char *const good[] = { "eboot.bin", "assets/a", "assets/a/b.png" };
  static const char *const bad[] = { "", "eboot.bin/", "assets/", "assets", "assets/../eboot.bin", "assets/.x", "assets//a", "sce_sys/param.json", "/eboot.bin", "assets/a b", "assets/a/" };
  for(size_t i = 0; i < 3; i++) CHECK(app_rel_ok(good[i]));
  for(size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) CHECK(!app_rel_ok(bad[i]));
  CHECK(!app_rel_ok(NULL));
  unit_run("rm -rf " APP_FOLDER);
  CHECK(fs_app_stage("eboot.bin", "x", 1));   /* no app there */
  CHECK(fs_app_install());                     /* nothing to install */
  unit_run("mkdir -p " APP_NEW_DIR "/assets && echo e > " APP_NEW_DIR "/eboot.bin");
  CHECK_INT(fs_app_install(), 0);
  struct stat st;
  CHECK(!stat(APP_FOLDER "/eboot.bin", &st) && (st.st_mode & 0777) == 0755);
  unit_run("mkdir -p " APP_NEW_DIR " && echo f > " APP_NEW_DIR "/eboot.bin");
  CHECK(fs_app_install());                     /* never over one that is there */
  CHECK_INT(fs_app_stage("assets/n/a.png", "one", 3), 0); CHECK(!unit_there(APP_FOLDER "/assets/n/a.png"));
  CHECK_INT(fs_app_commit("assets/n/a.png"), 0); CHECK_STR(unit_get(APP_FOLDER "/assets/n/a.png"), "one");
  CHECK_INT(fs_app_commit("assets/n/a.png"), 0);   /* again: in place already */
  CHECK_INT(fs_app_stage("eboot.bin", "two", 3), 0); CHECK_INT(fs_app_discard("eboot.bin"), 0); CHECK_INT(fs_app_discard("eboot.bin"), 0);
  CHECK_STR(unit_get(APP_FOLDER "/eboot.bin"), "e\n");
  CHECK(fs_app_commit("assets/none")); CHECK_INT(fs_app_discard("assets/q/none"), 0);
  unit_run("rm -rf " APP_FOLDER "/assets && ln -s /tmp/out " APP_FOLDER "/assets");
  CHECK(fs_app_stage("assets/a", "x", 1)); CHECK(!unit_there("/tmp/out/a.ps5theme-new"));
  unit_run("rm -rf " APP_FOLDER);
}

static void
checksums(void) {
  uint32_t c = 0; uint64_t n = 9;
  CHECK_INT(crc32_update(0, "", 0), 0);
  CHECK_INT(crc32_update(0, "123456789", 9), 0xcbf43926);
  CHECK_INT(crc32_update(crc32_update(0, "1234", 4), "56789", 5), 0xcbf43926);
  unit_put(D "/crc", "123456789");
  CHECK_INT(fs_crc32_file(D "/crc", &c, &n), 0); CHECK_INT(c, 0xcbf43926); CHECK_INT(n, 9);
  CHECK_INT(fs_crc32_file(D "/crc", &c, NULL), 0);
  CHECK(fs_crc32_file(D "/none", &c, &n)); CHECK(fs_crc32_file(D, &c, &n));
  struct stat st;
  fs_id_t a, b;
  stat(D, &st); CHECK(fs_id_of(&st, &a));
  stat(D "/crc", &st); CHECK(!fs_id_of(&st, &a) && !fs_id_of(&st, &b) && fs_id_same(&a, &b));
  b.mtime_ns++; CHECK(!fs_id_same(&a, &b));
}

/* One file written by many threads: always one of them whole; and a folder swapped for a link under a writer. */
static atomic_int swapping_done, torn;
static void
write_one(int t) {
  char mine[3000];
  memset(mine, 'a' + t, sizeof(mine));
  if(!t) {
    for(int i = 0; i < 800; i++) {
      const char *g = unit_get(D "/shared");
      if(strcmp(g, "(none)")) { size_t n = strlen(g); if(n != sizeof(mine)) atomic_fetch_add(&torn, 1); for(size_t k = 1; k < n; k++) if(g[k] != g[0]) { atomic_fetch_add(&torn, 1); break; } }
    }
  } else for(int i = 0; i < 60; i++) fs_write_file(D "/shared", mine, sizeof(mine));
}
static void
swap_folder(int t) {
  if(!t) {
    for(int i = 0; i < 400; i++) { rename(D "/sw", D "/sw-real"); if(symlink("/tmp/out", D "/sw")) { } unlink(D "/sw"); rename(D "/sw-real", D "/sw"); }
    atomic_store(&swapping_done, 1);
  } else while(!atomic_load(&swapping_done)) { char p[64]; snprintf(p, sizeof(p), D "/sw/new%d", t); fs_write_file(p, "x", 1); fs_append_file(p, "y", 1); fs_mkdirs(D "/sw/made"); fs_unlink(D "/sw/there"); }
}
static void
threads(void) {
  unit_threads(6, write_one);
  CHECK_INT(atomic_load(&torn), 0);
  unit_run("mkdir -p " D "/sw");
  unit_threads(4, swap_folder);
  unit_run("[ \"$(ls /tmp/out)\" = there ]");   /* nothing written, made or deleted through the link */
}

static void
start(void) {
  CHECK_INT(fs_guard_init(), 0);
  unit_run("rm -rf " BASE_DIR " && ln -s /tmp/out " BASE_DIR);
  CHECK_INT(fs_guard_init(), -1);
  unit_run("rm " BASE_DIR);
  CHECK_INT(fs_guard_init(), 0);
  CHECK(fs_is_dir(BASE_DIR) && !fs_is_dir("/none"));
}

int
main(void) {
  RUN(nowhere_else);
  RUN(reading);
  RUN(writing);
  RUN(room);
  RUN(trees);
  RUN(too_deep_or_mounted);
  RUN(installed_copies);
  RUN(the_apps_files);
  RUN(checksums);
  RUN(threads);
  RUN(start);
  return unit_done();
}
