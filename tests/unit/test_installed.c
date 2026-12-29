#include "../../src/installed.c"

#include "unit.h"

#define E "/data/etaHEN/plugins"
#define P "/data/pldmgr/payloads"

static int seen;
static void count(const found_t *f, void *ctx) { seen++; if(ctx) snprintf(ctx, PATH_MAX, "%s", f->path); }

static void
where_it_looks(void) {
  unit_fresh();
  unit_run("rm -rf /data/etaHEN /data/OnionHEN /data/pldmgr; mkdir -p " E "/sub /data/OnionHEN/payloads " P "/local/a/deep " P "/.hidden && cp /proc/$PPID/exe /tmp/me");
  static const char *const in[] = { E "/a.elf", "/data/OnionHEN/payloads/b.elf", P "/c.elf", P "/local/d.elf", P "/local/a/e.elf" };
  static const char *const out[] = { E "/sub/f.elf", P "/local/a/deep/g.elf", P "/.hidden/h.elf", E "/i.txt", E "/.elf" };
  char cmd[300];
  for(int i = 0; i < 5; i++) { snprintf(cmd, sizeof(cmd), "cp /tmp/me %s", in[i]); unit_run(cmd); snprintf(cmd, sizeof(cmd), "cp /tmp/me %s", out[i]); unit_run(cmd); }
  unit_run("ln -s /tmp/me " E "/l.elf; ln -s " E " " P "/linked; echo no > " E "/n.elf; : > " E "/z.elf");
  seen = 0; each_installed_build(count, NULL); CHECK_INT(seen, 5);
  seen = 0; each_build_in("/none", count, NULL); CHECK_INT(seen, 0);
}

static void
older_ones(void) {
  CHECK_INT(installed_outdated(), 0);
  setenv("PS5THEME_TEST_VERSION", "9.99", 1);
  CHECK_INT(installed_outdated(), 5);
  /* This program carries no seal, so no copy of it passes as this very build: nothing is replaced. */
  uint8_t junk[200] = {0};
  CHECK_INT(installed_refresh(junk, sizeof(junk)), 0);
  unit_run("cmp /tmp/me " E "/a.elf");
  unit_run("cd " E " && cp /tmp/me m0.elf && for i in $(seq 30); do ln m0.elf m$i.elf; done");
  CHECK_INT(installed_outdated(), MAX_INSTALLED);
  unsetenv("PS5THEME_TEST_VERSION");
}

static void
the_stop_tool(void) {
  size_t len = (size_t)(stop_tool_end - stop_tool);
  CHECK_INT(stop_version(stop_tool, len), version_value(PLUGIN_VERSION));
  uint8_t *b = malloc(len);
  static const size_t cuts[] = { 0, 1, 64, 65, 500 };
  for(int i = 0; i < 5; i++) { uint8_t *c = malloc(cuts[i] + 1); memcpy(c, stop_tool, cuts[i]); CHECK_INT(stop_version(c, cuts[i]), -1); free(c); }
  memcpy(b, stop_tool, len);
  for(size_t at = 0;;) { const uint8_t *m = build_find(b + at, len - at, STOP_MARKER, strlen(STOP_MARKER)); if(!m) break; at = (size_t)(m - b) + strlen(STOP_MARKER); if(at + 4 < len && b[at + 4] == ':') memcpy(b + at, "1.98", 4); }
  CHECK_INT(stop_version(b, len), 198);
  FILE *f = fopen("/tmp/old-stop", "w"); fwrite(b, 1, len, f); fclose(f);
  free(b);
  unit_run("rm " E "/*; cp /tmp/old-stop " E "/stop.elf; cp /tmp/old-stop " P "/local/a/stop.elf; cp /tmp/me " E "/a.elf; ln -s /tmp/old-stop " E "/l.elf; cp /tmp/old-stop " E "/stop.txt");
  installed_refresh_stop_tools();
  CHECK_INT(stop_copy_ok(E "/stop.elf"), 1); CHECK_INT(stop_copy_ok(P "/local/a/stop.elf"), 1);
  unit_run("cmp /tmp/old-stop " E "/stop.txt; cmp /tmp/me " E "/a.elf; [ -L " E "/l.elf ]");
  CHECK_INT(stop_copy_ok("/tmp/old-stop"), 0); CHECK_INT(stop_copy_ok("/none"), 0); CHECK_INT(stop_copy_ok("/tmp"), 0);
  CHECK(!elf_copy_ok("/none") && !elf_copy_ok("/tmp/me") && !plugin_copy_ok("/tmp/me"));
}

int main(void) { RUN(where_it_looks); RUN(older_ones); RUN(the_stop_tool); unit_run("rm -rf /data/etaHEN /data/OnionHEN /data/pldmgr"); return unit_done(); }
