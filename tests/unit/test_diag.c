#include "../../src/diag.c"

#include "unit.h"

static void
listings(void) {
  unit_fresh(); unit_run("mkdir -p " DUMP_DIR " /system_ex/vsh_asset/sub && echo hello > /system_ex/vsh_asset/sub/unit.txt && ln -sfn /system_ex /system_ex/vsh_asset/loop");
  dump_shell_files(); unit_run("grep -q '         6 /system_ex/vsh_asset/sub/unit.txt' " DUMP_DIR "/shell-files.txt && ! grep -q loop " DUMP_DIR "/shell-files.txt");
  char path[PATH_MAX]; asset_listing_path(path, sizeof(path));
  dump_assets_once(); CHECK(unit_there(path));
  unit_put(path, "kept\n"); dump_assets_once(); CHECK_STR(unit_get(path), "kept\n");   /* once */
  dump_mount_table(); CHECK(strstr(unit_get(DUMP_DIR "/mounts.txt"), "view(s) of themable folders") != NULL);
  unit_run("[ -z \"$(find " DUMP_DIR " -name '*.tmp')\" ]");
}

static void
not_written(void) {
  char path[PATH_MAX]; asset_listing_path(path, sizeof(path)); unlink(path);
  FILE *f = fopen("/dev/full", "w"); fputs("some lines", f); unit_put(DUMP_DIR "/a.tmp", "cut");       /* the disk is full */
  CHECK_INT(finish_dump(f, DUMP_DIR "/a.tmp", path), -1); CHECK(!unit_there(path)); CHECK(!unit_there(DUMP_DIR "/a.tmp"));
  unit_run("rm -rf " DUMP_DIR " && echo > " DUMP_DIR); dump_shell_files(); dump_assets_once(); dump_mount_table(); unit_run("rm " DUMP_DIR " && mkdir " DUMP_DIR);
  dump_assets_once(); CHECK(unit_there(path));
  char deep[2000] = "/tmp/deep"; for(int i = 0; i < 40; i++) strcat(deep, "/d"); fs_mkdirs("/data/ps5-theme/x"); char cmd[2100]; snprintf(cmd, sizeof(cmd), "mkdir -p %s && touch %s/f", deep, deep); unit_run(cmd);
  f = fopen("/tmp/unit-out", "w"); dump_listing("/tmp/deep", f, 0); dump_listing("/none", f, 0); fclose(f); CHECK_STR(unit_get("/tmp/unit-out"), "");
}

int main(void) { RUN(listings); RUN(not_written); return unit_done(); }
