#include "../../src/apply.c"

#include <sys/mount.h>

#include "unit.h"

#define V "/system_ex/vsh_asset"
#define T THEMES_DIR "/t"
#define F T "/files"
static const char *result(void) { static char r[RESULT_MAX]; last_result(r, sizeof(r)); return r; }
static int same(const char *a, const char *b) { char c[PATH_MAX * 2]; snprintf(c, sizeof(c), "cmp -s '%s' '%s'", a, b); return !system(c); }
static int listed_in(const char *dir) { int n = 0; DIR *d = opendir(dir); struct dirent *e; while(d && (e = readdir(d))) n += e->d_name[0] != '.'; if(d) closedir(d); return n; }

/* A system folder with two pictures and a link, and a theme with another picture for one of them. */
static void
rig(void) {
  revert_mounts(NULL, NULL, 0, NULL); forget_live(1); nkept_stages = 0; unit_fresh(); fs_mkdirs(LOG_DIR); fs_mkdirs(STAGE_DIR);
  unit_run("rm -rf " V " /user/appmeta /user/app && mkdir -p " V "/sub /user/appmeta /user/app " F V "/sub && cp /tmp/media/png/ok-filter1.png " V "/a.png && cp /tmp/media/png/ok-filter1.png " V "/sub/b.png && echo own > " V "/keep.txt && ln -s a.png " V "/link && printf 'name=T\\nfw=any\\n' > " T "/theme.ini && cp /tmp/media/png/ok-filter4.png " F V "/a.png && touch -d '1 hour ago' " V "/a.png " V "/keep.txt " V "/sub/b.png");
}

static void
measuring(void) {
  copy_meter_t m; char s[200]; meter_begin(&m, 10, 20, 8 << 20, 2, "Doing"); CHECK_INT(apply_progress(s, sizeof(s)), 10); copy_meter = &m; copy_meter_add(1); CHECK_INT(apply_progress(s, sizeof(s)), 10); CHECK(strstr(s, "Doing: 0 of 8 MB") != NULL);
  copy_meter_add(8 << 20); CHECK_INT(apply_progress(s, sizeof(s)), 15); copy_meter_add(1ull << 40); CHECK_INT(apply_progress(s, sizeof(s)), 20); CHECK(strstr(s, "8 of 8 MB") != NULL); meter_begin(&m, 1, 2, 0, 1, "x"); copy_meter_add(5); CHECK_INT(apply_progress(s, sizeof(s)), 20); /* (the bar never goes back) */ copy_meter = NULL; copy_meter_add(5); set_progress(-1, " ");
  CHECK_INT(rel_depth(""), 0); CHECK_INT(rel_depth("/a/b"), 2);
}

static void
copying(void) {
  rig(); uint64_t room = 1 << 20; char d[] = STAGE_DIR "/c"; fs_mkdirs(d); CHECK_INT(copy_file(V "/keep.txt", STAGE_DIR "/c/k", &room, NULL), 0); CHECK_INT(room, (1 << 20) - 4); CHECK_STR(unit_get(STAGE_DIR "/c/k"), "own\n");
  CHECK_INT(copy_file(V "/keep.txt", STAGE_DIR "/c/k", &room, NULL), 0); room = 3; CHECK_INT(copy_file(V "/keep.txt", STAGE_DIR "/c/n", &room, NULL), -1); CHECK(!unit_there(STAGE_DIR "/c/n")); room = 4; CHECK_INT(copy_file(V "/keep.txt", STAGE_DIR "/c/n", &room, NULL), 0); room = 1 << 20;
  CHECK_INT(copy_file("/none", STAGE_DIR "/c/n", &room, NULL), -1); CHECK_INT(copy_file(V, STAGE_DIR "/c/n", &room, NULL), -1); CHECK_INT(copy_file(V "/keep.txt", "/tmp/outside", &room, NULL), -1); CHECK(!unit_there("/tmp/outside")); fs_mkdirs(STAGE_DIR "/c/dir"); CHECK_INT(copy_file(V "/keep.txt", STAGE_DIR "/c/dir", &room, NULL), -1);
  unit_run("ln -s " V "/keep.txt " STAGE_DIR "/c/l"); CHECK_INT(copy_file(V "/sub/b.png", STAGE_DIR "/c/l", &room, NULL), 0); CHECK_STR(unit_get(V "/keep.txt"), "own\n");   /* never through a link */
  unit_free_bytes(0); CHECK_INT(copy_file(V "/keep.txt", STAGE_DIR "/c/m", &room, NULL), -1); unit_free_bytes(100ull << 30);
  struct stat st; fs_id_t id; stat(V "/keep.txt", &st); fs_id_of(&st, &id); CHECK_INT(copy_file(V "/keep.txt", STAGE_DIR "/c/i", &room, &id), 0); CHECK_INT(link_or_copy(V "/keep.txt", STAGE_DIR "/c/j", &room, &id), 0); CHECK_INT(copy_file(V "/sub/b.png", STAGE_DIR "/c/x", &room, &id), -1); CHECK_INT(link_or_copy(STAGE_DIR "/c/k", STAGE_DIR "/c/y", &room, &id), -1); CHECK(!unit_there(STAGE_DIR "/c/x") && !unit_there(STAGE_DIR "/c/y")); id.ino = 0; CHECK_INT(copy_file(V "/sub/b.png", STAGE_DIR "/c/x", &room, &id), 0);   /* only the file that was checked */
  CHECK_INT(copy_tree(V, STAGE_DIR "/tree", &room, 0), 0); CHECK_INT(same_tree(V, STAGE_DIR "/tree", 0), 0); CHECK_INT(same_tree(STAGE_DIR "/tree", V, 0), 0); CHECK_INT(copy_tree(V, STAGE_DIR "/tree", &room, 1), 0); CHECK_INT(copy_tree("/none", STAGE_DIR "/tree2", &room, 0), -1); room = 5; CHECK_INT(copy_tree(V, STAGE_DIR "/tree3", &room, 0), -1); unit_put(STAGE_DIR "/file", "x"); room = 1 << 20; CHECK_INT(copy_tree(V, STAGE_DIR "/file", &room, 0), -1);
  CHECK_INT(tree_size(V, 0), 2 * st.st_size * 0 + tree_size(STAGE_DIR "/tree", 0)); CHECK_INT(tree_size("/none", 0), 0); CHECK_INT(tree_size(V, 33), 0); CHECK_INT(same_tree(V, "/none", 0), -1); CHECK_INT(same_tree("/none", V, 0), -1); CHECK_INT(same_tree(V, STAGE_DIR "/tree", 33), -1);
  static const char *const change[] = { "echo owN > keep.txt", "echo longer > keep.txt", "rm keep.txt", "ln -sf b.png link", "rm link && echo x > link", "echo x > sub/b.png" }; for(int i = 0; i < 6; i++) { char c[200]; snprintf(c, sizeof(c), "rm -rf " STAGE_DIR "/d && cp -a " V " " STAGE_DIR "/d && cd " STAGE_DIR "/d && %s", change[i]); unit_run(c); CHECK_INT(same_tree(V, STAGE_DIR "/d", 0), -1); }
}

static void
plans(void) {
  plan_t p = {0}; int n = 0; rig(); for(; n < PLAN_MAX_FILES; n++) if(plan_push(&p, "/x")) break; CHECK_INT(n, PLAN_MAX_FILES); CHECK_INT(plan_push(&p, "/x"), -1); CHECK_INT(p.count, PLAN_MAX_FILES); plan_free(&p); CHECK(!p.rel && !p.count); plan_free(&p);
  char o[PATH_MAX]; plan_push(&p, "/a"); plan_path(&p, 0, "/b", 1, o, sizeof(o)); CHECK_STR(o, "/b/a"); p.from[0] = "/c"; plan_path(&p, 0, "/b", 1, o, sizeof(o)); CHECK_STR(o, "/c"); plan_path(&p, 0, "/b", 0, o, sizeof(o)); CHECK_STR(o, "/b/a"); plan_free(&p);
  unit_run("cd " F V " && cp /tmp/media/png/ok-1x1-6-8-0.png sub/b.png && echo x > none.png && ln -s /etc/passwd c.png && echo x > new.png.part && echo x > old.png.part && touch -d '2 hours ago' old.png.part && cp a.png link && echo x > keep.txt");
  CHECK_INT(plan_files(F V, V, V, "", &p), 0); CHECK_INT(p.count, 1); CHECK_STR(p.rel[0], "/a.png"); CHECK_INT(p.skipped, 5); CHECK(p.id[0].ino != 0); CHECK(unit_there(F V "/new.png.part") && !unit_there(F V "/old.png.part"));
  CHECK_INT(verify_plan(&p, F V, F V, "same"), 0); CHECK_INT(verify_plan(&p, F V, V, "other"), -1); unit_run("cp " F V "/a.png /tmp/a.png"); CHECK_INT(verify_plan(&p, F V, "/tmp", "content"), 0); CHECK_INT(verify_plan(&p, F V, "/none", "none"), -1); CHECK_INT(same_file(V "/a.png", V "/link"), 1); CHECK_INT(same_file(V, V), 0); CHECK_INT(same_file("/none", "/none"), 0);
  unsigned long long a = plan_fp(&p, F V, 1, NULL); CHECK(a == plan_fp(&p, F V, 1, NULL)); CHECK(a != plan_fp(&p, F V, 1, V "/keep.txt")); CHECK(a != plan_fp(&p, V, 1, NULL)); CHECK(plan_fp(&p, "/none", 1, NULL) == plan_fp(&p, "/none2", 1, NULL)); plan_free(&p);
  CHECK_INT(plan_files("/none", V, V, "", &p), -1); char deep[200] = ""; for(int i = 0; i < 33; i++) strcat(deep, "/x"); CHECK_INT(plan_files(F V, V, V, deep, &p), 0); CHECK_INT(p.skipped, 1); plan_free(&p);
}

static void
targeted(void) {
  int n = 0; char (*w)[16] = malloc(16 * 100); rig(); CHECK_INT(collect_targets(F, "", targets, &n), 0); CHECK_INT(n, 1); CHECK_STR(targets[0], V); n = 0; CHECK_INT(collect_targets("/none", "", targets, &n), -1);
  unit_run("mkdir -p " F "/user/appmeta/GONE00001 " F "/user/app/GONE00001/sce_sys " F "/user/appmeta/HERE00001 " F "/user/app/HERE00001/sce_sys /user/appmeta/HERE00001 && for d in appmeta/GONE00001 app/GONE00001/sce_sys appmeta/HERE00001 app/HERE00001/sce_sys; do echo x > " F "/user/$d/icon0.png; done; mkdir -p " F "/part && echo x > " F "/part/a.part");
  awaiting_clear(); n = 0; CHECK_INT(collect_targets(F, "", targets, &n), 0); CHECK_INT(n, 2); CHECK_INT(titles_awaiting_install(w, 100), 1); CHECK_STR(w[0], "GONE00001"); CHECK_INT(titles_awaiting_install(w, 0), 0);   /* once, and not for a folder of an installed one */
  static const char *const odd[] = { "", "/x", "/user/appmeta/", "/user/appmeta/SHORT", "/user/appmeta/TOOLONG0001", "/user/app/", "/user/catalog/ABCD00001" }; for(int i = 0; i < 7; i++) awaiting_note(odd[i]); CHECK_INT(titles_awaiting_install(w, 100), 1);
  for(int i = 0; i < 100; i++) { char p[64]; snprintf(p, sizeof(p), "/user/appmeta/MANY%05d", i); awaiting_note(p); } CHECK_INT(titles_awaiting_install(w, 100), 64); awaiting_clear(); CHECK_INT(titles_awaiting_install(w, 100), 0); free(w);
  unit_run("rm -rf " F " && mkdir -p " F "/m && cd " F "/m && for i in $(seq 257); do mkdir d$i && echo > d$i/a; done"); n = 0; CHECK_INT(collect_targets(F, "", targets, &n), -1); CHECK_INT(targets_overflow, 1); CHECK_INT(n, MAX_TARGETS); CHECK_INT(max_theme_folders(), MAX_TARGETS); unit_run("rm -r " F "/m/d257"); n = 0; CHECK_INT(collect_targets(F, "", targets, &n), 0); CHECK_INT(n, MAX_TARGETS); CHECK_INT(targets_overflow, 0);
  unit_run("rm -rf " F " && d=" F "; for i in $(seq 34); do d=$d/x; done; mkdir -p $d && echo > $d/a"); n = 0; CHECK_INT(collect_targets(F, "", targets, &n), 0); CHECK_INT(n, 0); ntargets = 0;
}

static void
views(void) {
  static const char *const yes[] = { "/", "/system_ex", V, "/mnt/rnps", "/user", "/user/appmeta", "/user/appmeta/PPSA01234", "/user/app/PPSA01234" }, *const no[] = { "/system_ex/vsh_assetx", "/user/app/PPSA01234/other", "/data", "/user/home", "/etc" };
  for(int i = 0; i < 8; i++) CHECK_INT(view_relevant(yes[i]), 1); for(int i = 0; i < 5; i++) CHECK_INT(view_relevant(no[i]), 0);
  static plat_view_t all[3]; char f[PATH_MAX]; strcpy(all[0].from, "/user"); strcpy(all[0].on, "/original_user"); strcpy(all[1].from, "/system"); strcpy(all[1].on, "/user"); static const char *const io[][2] = { { "/original_user/appmeta", "/user/appmeta" }, { "/original_user", "/user" }, { "/original_userx", "/original_userx" }, { "/user/app", "/user/app" }, { "", "" } };
  for(int i = 0; i < 5; i++) { strcpy(f, io[i][0]); view_source(all, 2, f, sizeof(f)); CHECK_STR(f, io[i][1]); } strcpy(all[2].from, "/user/a"); strcpy(all[2].on, "/user"); strcpy(f, "/user/x"); view_source(all, 3, f, sizeof(f)); CHECK(strlen(f) < 40);   /* a view of itself: not followed for good */
  static plat_view_t v[4]; strcpy(v[0].on, "/mnt/sandbox/AAAA00001_000/x"); strcpy(v[1].on, "/mnt/sandbox/AAAA00001_001/x"); strcpy(v[2].on, "/mnt/sandbox/AAAA00001_000/y"); strcpy(v[3].on, "/else"); CHECK_INT(sandbox_current(v, 2, v[0].on), 0); CHECK_INT(sandbox_current(v, 2, v[1].on), 1); CHECK_INT(sandbox_current(v, 4, v[0].on), 1); CHECK_INT(sandbox_current(v, 4, v[1].on), 0); CHECK_INT(sandbox_current(v, 4, "/else"), 1); CHECK_INT(sandbox_current(v, 0, v[0].on), 1);
}

static void
mirrors(void) {
  char dir[PATH_MAX], mark[PATH_MAX], c[PATH_MAX * 3], p[PATH_MAX * 2]; rig(); mirror_paths(V, dir, sizeof(dir), mark, sizeof(mark)); CHECK_INT(mirror_ready(V), 0); CHECK_INT(ensure_mirror(V, dir, sizeof(dir)), 0); CHECK_INT(mirror_ready(V), 1); CHECK_INT(same_tree(V, dir, 0), 0); CHECK_INT(mirror_changes(V, dir, 0, 0), 0);
  unit_run("echo new > " V "/new.txt && rm " V "/keep.txt && echo OWN > " V "/sub/b.png && mkdir " V "/more && echo 1 > " V "/more/1"); CHECK_INT(mirror_changes(V, dir, 0, 0), 4); CHECK_INT(ensure_mirror(V, dir, sizeof(dir)), 0); CHECK_INT(same_tree(V, dir, 0), 0); CHECK_INT(same_tree(dir, V, 0), 0); CHECK_INT(mirror_ready(V), 1); CHECK_INT(mirror_changes(V, dir, 0, 0), 0); CHECK_INT(mirror_changes(V, dir, 0, 33), -1); CHECK_INT(mirror_changes(V, "/none", 0, 0), -1);
  unit_run("rm " V "/new.txt && mkdir " V "/new.txt"); CHECK_INT(mirror_changes(V, dir, 0, 0), -1); CHECK_INT(ensure_mirror(V, dir, sizeof(dir)), 0); snprintf(p, sizeof(p), "%s/new.txt", dir); struct stat st; CHECK(!stat(p, &st) && S_ISREG(st.st_mode));   /* can't be compared: stays as it is */
  unit_run("rm -r " V "/new.txt && echo changed > " V "/more/1"); unit_free_bytes(0); CHECK_INT(ensure_mirror(V, dir, sizeof(dir)), -1); CHECK_INT(mirror_ready(V), 0); unit_free_bytes(100ull << 30); CHECK_INT(ensure_mirror(V, dir, sizeof(dir)), 0); CHECK_INT(same_tree(V, dir, 0), 0); CHECK_INT(ensure_mirror("/none", dir, sizeof(dir)), -1);
#define G APPMETA_DIR "/PPSA01234"
  unit_run("mkdir -p " G " && echo 1 > " G "/icon0.png"); CHECK_INT(ensure_mirror(G, dir, sizeof(dir)), 0); mirror_paths(G, dir, sizeof(dir), mark, sizeof(mark)); uint64_t fp = read_fingerprint(mark); CHECK(fp && fp == live_fingerprint(G)); CHECK_INT(live_fingerprint("/none"), 0); CHECK_INT(read_fingerprint("/none"), 0);
  unit_run("echo 22 > " G "/icon0.png"); CHECK_INT(ensure_mirror(G, dir, sizeof(dir)), 0); CHECK_INT(same_tree(G, dir, 0), 0); CHECK(read_fingerprint(mark) != fp); snprintf(c, sizeof(c), "echo junk > %s.fp", mark); unit_run(c); CHECK_INT(read_fingerprint(mark), 0); CHECK_INT(ensure_mirror(G, dir, sizeof(dir)), 0); CHECK(read_fingerprint(mark) == live_fingerprint(G)); snprintf(c, sizeof(c), "> %s.fp", mark); unit_run(c); CHECK_INT(read_fingerprint(mark), 0);
}

static void
prints(void) {
  rig(); CHECK_INT(applied_files_unchanged("t"), 0); applied_files_record("t"); CHECK_INT(applied_files_unchanged("t"), 1); CHECK_INT(applied_files_unchanged("other"), 0); unit_put(F V "/up.png.part", "x"); CHECK_INT(applied_files_unchanged("t"), 1); unit_put(F V "/new.png", "x"); CHECK_INT(applied_files_unchanged("t"), 0); unlink(F V "/new.png"); CHECK_INT(applied_files_unchanged("t"), 1); fs_mkdirs(T "/" GAMEBG_DIR); unit_put(T "/" GAMEBG_DIR "/9.dds", "x"); CHECK_INT(applied_files_unchanged("t"), 0); applied_files_record("t"); applied_files_forget(); CHECK_INT(applied_files_unchanged("t"), 0); applied_files_record("none"); CHECK_INT(applied_files_unchanged("none"), 1);
  CHECK_INT(theme_has_files("t"), 1); unlink(F V "/a.png"); CHECK_INT(theme_has_files("t"), 1); unlink(T "/" GAMEBG_DIR "/9.dds"); CHECK_INT(theme_has_files("t"), 0); unit_run("ln -s /etc/passwd " F V "/l.png"); CHECK_INT(theme_has_files("t"), 0); CHECK_INT(theme_has_files("none"), 0);
  unit_run("rm -rf " STAGE_DIR " && mkdir -p " STAGE_DIR "/g7-0 " STAGE_DIR "/g41-3 " STAGE_DIR "/gx-1 " STAGE_DIR "/junk"); unsigned g = next_generation(); CHECK(g >= 42); CHECK_INT(next_generation(), g + 1);
}

static void
applied(void) {
  char dir[PATH_MAX], mark[PATH_MAX]; rig(); CHECK_INT(apply_theme("t"), 0); CHECK(same(V "/a.png", F V "/a.png")); CHECK(same(V "/sub/b.png", "/tmp/media/png/ok-filter1.png")); CHECK_STR(unit_get(V "/keep.txt"), "own\n"); CHECK_INT(open(V "/a.png", O_WRONLY), -1); CHECK(strstr(result(), "T applied: 1 file checked") != NULL); CHECK_STR(live_theme_name(), "t"); CHECK_INT(live_stage_count(), 1); CHECK(live_stage_for(V) != NULL); CHECK(!live_stage_for("/none")); CHECK_INT(covered_by_us(V "/sub"), 1); CHECK_INT(covered_by_us("/system_ex"), 0); CHECK_INT(recorded_over(V "/sub"), 1); CHECK_INT(recorded_over(V "x"), 0);
  mirror_paths(V, dir, sizeof(dir), mark, sizeof(mark)); CHECK(same("/tmp/media/png/ok-filter1.png", V "/sub/b.png")); char p[PATH_MAX * 2]; snprintf(p, sizeof(p), "%s/a.png", dir); CHECK(same(p, "/tmp/media/png/ok-filter1.png"));   /* what is kept is the system's own */
  int before = stages_reused; (void)before; CHECK_INT(apply_theme("t"), 0); CHECK_INT(stages_reused, 1); mount_rec_t r[4]; CHECK_INT(read_mount_records(r, 4), 1);
  CHECK_INT(adopt_live("other"), -1); CHECK_INT(adopt_live("t"), 0); CHECK_STR(live_theme_name(), "t"); CHECK_INT(live_stage_for(V)->plan.count, 1); static const char *const cut[] = { "stage\t0\n", "stage\t0\t/etc\t" V "\t1\t1\n", "stage\t0\t" STAGE_DIR "/none\t" V "\t1\t1\n", "junk\n" }; size_t n; uint8_t *live = unit_load(LIVE_FILE, &n);
  for(int i = 0; i < 4; i++) { FILE *f = fopen(LIVE_FILE, "a"); fputs(cut[i], f); fclose(f); CHECK_INT(adopt_live("t"), i < 3 ? -1 : 0); unit_save(LIVE_FILE, live, n); } for(size_t k = 0; k < n; k++) { unit_save(LIVE_FILE, live, k); adopt_live("t"); } unit_save(LIVE_FILE, live, n); CHECK_INT(adopt_live("t"), 0); free(live);
  apply_none(); CHECK(same(V "/a.png", "/tmp/media/png/ok-filter1.png")); CHECK_INT(live_stage_count(), 0); CHECK(!unit_there(LIVE_FILE)); CHECK_INT(listed_in(STAGE_DIR), 1); CHECK_INT(adopt_live("t"), -1); CHECK_INT(apply_theme("t"), 0); CHECK_INT(stages_reused, 1);   /* the folder kept as a spare */
  unit_put("/data/ps5-theme/new", "junk"); fs_rename("/data/ps5-theme/new", F V "/a.png"); CHECK_INT(apply_theme("t"), -1); CHECK(same(V "/a.png", "/tmp/media/png/ok-filter1.png")); CHECK(strstr(result(), "was not applied") != NULL); apply_after_reboot(); CHECK_INT(read_mount_records(r, 4), 0);
}

static void
refused(void) {
  static const struct { const char *cmd, *name, *says; } all[] = { { "true", "../x", "Invalid" }, { "true", "", "Invalid" }, { "true", "none", "Invalid" }, { "true", "gone", "no theme.ini" }, { "printf 'name=T\\n' > " T "/theme.ini", "t", "no theme.ini with a fw=" }, { "printf 'name=T\\nfw=1.00\\n' > " T "/theme.ini", "t", "is for firmware 1.00" }, { "rm -r " F, "t", "none of its files" }, { "rm -r " F " && mkdir -p " F "/no/such && echo > " F "/no/such/a.png", "t", "none of its files" }, { "mkdir -p " F "/m && cd " F "/m && for i in $(seq 257); do mkdir d$i && echo > d$i/a; done", "t", "more than 256 folders" } };
  for(size_t i = 0; i < sizeof(all) / sizeof(*all); i++) { rig(); apply_theme("t"); CHECK(same(V "/a.png", F V "/a.png")); unit_run(all[i].cmd); CHECK_INT(apply_theme(all[i].name), -1); if(!strstr(result(), all[i].says)) printf("  %d: %s\n", (int)i, result()); CHECK(strstr(result(), all[i].says) != NULL); CHECK(same(V "/a.png", "/tmp/media/png/ok-filter1.png")); CHECK_INT(live_stage_count(), 0); }   /* refused: the console's own look, whatever was on */
  rig(); unit_run("cp /tmp/media/png/ok-1x1-6-8-0.png " F V "/sub/b.png"); CHECK_INT(apply_theme("t"), 0); CHECK(strstr(result(), "applied partly: 1 file checked, 1 skipped") != NULL);
  rig(); unit_free_bytes(0); CHECK_INT(apply_theme("t"), -1); CHECK(same(V "/a.png", "/tmp/media/png/ok-filter1.png")); CHECK(strstr(result(), "was not applied: the console's storage is nearly full") != NULL); unit_free_bytes(100ull << 30); CHECK_INT(apply_theme("t"), 0); CHECK(strstr(result(), "nearly full") == NULL);
  unit_put("/data/ps5-theme/new", "junk"); fs_rename("/data/ps5-theme/new", F V "/a.png"); CHECK_INT(apply_theme("t"), -1); CHECK(strstr(result(), "none of its files passed the checks") != NULL);   /* a bad file is still told as one */
}

static void
not_recorded(void) {   /* an overlay the record doesn't have could never be taken down again */
  rig(); unit_run("mkdir -p " MOUNTS_FILE "/x"); CHECK_INT(apply_theme("t"), -1); CHECK(same(V "/a.png", "/tmp/media/png/ok-filter1.png")); CHECK_INT(covered_by_us(V), 0); unit_run("rm -r " MOUNTS_FILE); CHECK_INT(apply_theme("t"), 0); CHECK(same(V "/a.png", F V "/a.png"));
  rig(); mount_rec_t *all = calloc(MAX_RECORDS, sizeof(*all)); for(int i = 0; i < MAX_RECORDS; i++) snprintf(all[i].on, sizeof(all[i].on), "/x%d", i); write_mount_records(all, MAX_RECORDS); fs_mkdirs(STAGE_DIR "/s"); CHECK_INT(overlay_recorded(STAGE_DIR "/s", V, V), -1); CHECK_INT(errno, ENOSPC); CHECK_INT(covered_by_us(V), 0); write_mount_records(all, MAX_RECORDS - 1); CHECK_INT(overlay_recorded(STAGE_DIR "/s", V, V), 0); CHECK_INT(covered_by_us(V), 1); free(all); revert_mounts(NULL, NULL, 0, NULL); CHECK_INT(covered_by_us(V), 0); CHECK(!unit_there(MOUNTS_FILE));
}

static void
in_use(void) {   /* a file of the theme's held open, as the home screen holds its font and pictures */
  rig(); CHECK_INT(apply_theme("t"), 0); int fd = open(V "/a.png", O_RDONLY); CHECK(fd >= 0); apply_none(); CHECK(same(V "/a.png", "/tmp/media/png/ok-filter1.png")); mount_rec_t r[8]; CHECK_INT(read_mount_records(r, 8), 2); CHECK(!strncmp(r[1].src, STOCK_DIR, strlen(STOCK_DIR)));   /* it stays, under the system's own */
  CHECK_INT(apply_theme("t"), 0); CHECK(same(V "/a.png", F V "/a.png")); CHECK_INT(apply_theme("t"), 0); CHECK(same(V "/a.png", F V "/a.png")); close(fd); apply_none(); CHECK_INT(covered_by_us(V), 0); CHECK(!unit_there(MOUNTS_FILE)); CHECK(same(V "/a.png", "/tmp/media/png/ok-filter1.png"));
  CHECK_INT(mount_overlay("/none", V), -1); CHECK_INT(mount_overlay(STAGE_DIR "/none", V), -1); fs_mkdirs(STAGE_DIR "/s"); CHECK_INT(mount_overlay(STAGE_DIR "/s", "/none"), -1); CHECK_INT(mount_overlay(STAGE_DIR "/s", SHELLUI_SANDBOX "000/user/appmeta/PPSA01234"), 1);   /* not a watched home screen */
  int stuck; CHECK_INT(release_titles(&stuck), 0); tidy_records();
}

static void
placed(void) {
  static job_t jobs[MAX_JOBS]; int failed = 0; rig(); ntargets = 0; CHECK_INT(plan_jobs(jobs, &failed, 1), 0); strcpy(targets[0], V "/sub"); strcpy(targets[1], V); strcpy(targets[2], APPMETA_DIR "/PPSA01234"); ntargets = 3; CHECK_INT(plan_jobs(jobs, &failed, 0), 1); CHECK_STR(jobs[0].on, V); CHECK_INT(failed, 0);   /* one inside another once; a game's never on the real folder */
  unit_run("mkdir -p /mnt/sandbox/UNIT00001_000/v && mount --bind " V " /mnt/sandbox/UNIT00001_000/v"); ntargets = 2; int n = plan_jobs(jobs, &failed, 0); CHECK_INT(n, 2); CHECK_STR(jobs[0].on, "/mnt/sandbox/UNIT00001_000/v"); CHECK_INT(jobs[0].view, 1); CHECK_STR(jobs[0].real, V); CHECK_INT(apply_theme("t"), 0); CHECK(same("/mnt/sandbox/UNIT00001_000/v/a.png", F V "/a.png")); apply_none(); CHECK(same("/mnt/sandbox/UNIT00001_000/v/a.png", "/tmp/media/png/ok-filter1.png"));
  setenv("FAKE_MNAMELEN", "21", 1); strcpy(targets[0], V "/sub"); ntargets = 1; n = plan_jobs(jobs, &failed, 0); CHECK(n >= 1); for(int i = 0; i < n; i++) { CHECK(strlen(jobs[i].on) <= 21); } setenv("FAKE_MNAMELEN", "4", 1); failed = 0; CHECK_INT(plan_jobs(jobs, &failed, 0), 0); CHECK_INT(failed, 1); unsetenv("FAKE_MNAMELEN"); ntargets = 0; unit_run("umount /mnt/sandbox/UNIT00001_000/v");
}

static void devices(int t) { char w[64][16], s[200]; for(int i = 0; i < 6; i++) { if(!t) { themes_lock(); apply_theme(i % 2 ? "t" : "u"); applied_files_record("t"); themes_unlock(); } else if(t == 1) { for(int k = 0; k < 200; k++) titles_awaiting_install(w, 64); } else if(t == 2) { for(int k = 0; k < 200; k++) apply_progress(s, sizeof(s)), last_result(s, sizeof(s)); } else { themes_lock(); theme_has_files("t"); applied_files_unchanged("t"); themes_unlock(); } } }
static void at_once(void) { rig(); unit_run("cp -a " T " " THEMES_DIR "/u && mkdir -p " F "/user/appmeta/GONE00001 && echo x > " F "/user/appmeta/GONE00001/icon0.png"); unit_threads(6, devices); CHECK(same(V "/a.png", F V "/a.png")); rig(); }

static void
renamed_stages(void) {   /* a held overlay's record follows its folder's new name, and only then */
  rig(); mount_rec_t r[3] = {0}, now[8]; fs_mkdirs(STAGE_DIR "/there");
  for(int i = 0; i < 3; i++) { snprintf(r[i].on, sizeof(r[i].on), "%s", i == 1 ? "/other" : V); snprintf(r[i].real, sizeof(r[i].real), "%s", i == 1 ? "/other" : V); snprintf(r[i].src, sizeof(r[i].src), STAGE_DIR "/%s", i == 1 ? "there" : i ? "gone" : "older"); }
  write_mount_records(r, 3);
  follow_renamed_stage("/none", STAGE_DIR "/new", V); follow_renamed_stage("/other", STAGE_DIR "/new", "/other"); follow_renamed_stage(V, STAGE_DIR "/new", "/another");
  CHECK_INT(read_mount_records(now, 8), 3); for(int i = 0; i < 3; i++) CHECK_STR(now[i].src, r[i].src);   /* not recorded; its folder is there; another real folder */
  follow_renamed_stage(V, STAGE_DIR "/new", V); CHECK_INT(read_mount_records(now, 8), 3); CHECK_STR(now[0].src, STAGE_DIR "/older"); CHECK_STR(now[1].src, STAGE_DIR "/there"); CHECK_STR(now[2].src, STAGE_DIR "/new");
  unlink(MOUNTS_FILE);
}

int main(void) { unit_run("python3 tests/unit/media.py png"); RUN(measuring); RUN(copying); RUN(plans); RUN(targeted); RUN(views); RUN(mirrors); RUN(prints); RUN(applied); RUN(refused); RUN(not_recorded); RUN(in_use); RUN(placed); RUN(at_once); RUN(renamed_stages); return unit_done(); }
