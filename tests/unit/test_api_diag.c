#include "../../src/api_diag.c"

#include "web.h"

static void
reports(void) {
  unit_fresh(); fs_mkdirs(DUMP_DIR);
  static const char *const good[] = { "crash-1.txt", "crash-1766960000.txt" }, *const bad[] = { "", "crash-.txt", "crash-1.txt.txt", "crash-a.txt", "../log.txt", "crash-1/../../x.txt", "crash-1.tx", "crash-11111111111111111111111111111111111.txt" };
  for(int i = 0; i < 2; i++) CHECK_INT(crash_name_valid(good[i]), 1); for(int i = 0; i < 8; i++) { char u[200]; CHECK_INT(crash_name_valid(bad[i]), 0); snprintf(u, sizeof(u), "GET /api/crash?name=%s", bad[i]); ASK(u, 404, "no such"); }
  ASK("GET /api/crashes", 200, "[]"); unit_put(LOG_DIR "/crash-1.txt", "why\n"); unit_put(LOG_DIR "/crash-x.txt", "no\n"); ASK("GET /api/crashes", 200, "[\"crash-1.txt\"]"); ASK("GET /api/crash?name=crash-1.txt", 200, "why"); ASK("GET /api/crash?name=crash-2.txt", 404, "");
  unit_run("rm -rf " LOG_DIR); ASK("GET /api/crashes", 200, "[]"); ASK("GET /api/log", 200, ""); fs_mkdirs(LOG_DIR); unit_run("seq 200000 > " LOG_DIR "/log.txt"); ASK("GET /api/log", 200, "200000"); CHECK_INT(unit_answer_len, IO_CHUNK);   /* its end */
}

static void
looking(void) {
  ASK("GET /api/mounts", 200, "/"); ASK("GET /api/diag/procs", 200, "");
  static const char *const bad[] = { "", "PPSA0123", "PPSA012345", "ppsa01234", "../../../e" }; for(int i = 0; i < 5; i++) { char u[80]; snprintf(u, sizeof(u), "GET /api/diag/watch?id=%s&seconds=1", bad[i]); ASK(u, 400, "id"); snprintf(u, sizeof(u), "GET /api/title/where?id=%s", bad[i]); ASK(u, 400, "id"); }
  unit_run("mkdir -p /user/appmeta/PPSA01234 /system_data/priv/mms/sub && echo x > /user/appmeta/PPSA01234/icon0.png && printf 'a\\0%0400dPPSA01234%0400d\\0PPSA01234\\0PPSA01234\\0' 0 0 > /system_data/priv/mms/sub/x.db"); ASK("GET /api/title/where?id=PPSA01234", 200, "/user/appmeta/PPSA01234/icon0.png 2 "); CHECK(said("x.db: ...0") && said("x.db: PPSA01234\n")); char *one = strstr(unit_answer, "x.db: PPSA01234\n"); CHECK(one && !strstr(one + 5, "x.db: PPSA01234\n"));
  unit_run("printf 'theme\\tt\\nstage\\t0\\t/user/appmeta/PPSA01234\\t/user/appmeta/PPSA01234\\tx\\nstage\\nstage\\t0\\n' > " LIVE_FILE); ASK("GET /api/diag/watch?id=PPSA01234&seconds=1", 200, "# watching 2 file(s) of PPSA01234"); CHECK(said("# done")); unlink(LIVE_FILE);
  unit_run("rm -rf " DUMP_DIR " && echo > " DUMP_DIR); ASK("GET /api/mounts", 500, "could not"); ASK("GET /api/diag/procs", 500, "could not"); ASK("GET /api/title/where?id=PPSA01234", 500, "could not"); ASK("GET /api/diag/watch?id=PPSA01234&seconds=1", 500, "could not"); unit_run("rm " DUMP_DIR); fs_mkdirs(DUMP_DIR); ASK("GET /api/diag/watch?id=PPSA01234&seconds=1", 200, "# done");   /* (its lock was let go) */
}

static void
the_watch(void) {
  static char paths[2][PATH_MAX]; strcpy(paths[0], "/a"); strcpy(paths[1], "/b"); FILE *f = fopen("/tmp/w.txt", "w"); watch_out_t w = { f, paths, -1, 0, "", 0 };
  watch_seen(0, "open", 0, &w); watch_seen(0, "open", 10, &w); watch_seen(0, "open", 20, &w); watch_seen(1, "read", 1500, &w); watch_seen(1, "open", 1501, &w); fclose(f); CHECK_STR(unit_get("/tmp/w.txt"), "+  0.000 s  open  /a\n           (2 more)\n+  1.500 s  read  /b\n+  1.501 s  open  /b\n");
  char (*p)[PATH_MAX] = malloc(sizeof(*p) * WATCH_FILES); unit_run("mkdir -p /tmp/many && cd /tmp/many && for i in $(seq 120); do echo > $i.png; done; echo > a.txt"); CHECK_INT(watch_add_folder(p, 0, "/tmp/many"), WATCH_FILES); CHECK_INT(watch_add_folder(p, 3, "/none"), 3); free(p);
}

static atomic_int bad_n;
static void devices(int t) { static const char *const u[] = { "GET /api/mounts", "GET /api/title/where?id=PPSA01234", "GET /api/log", "GET /api/crashes" }; for(int i = 0; i < 5; i++) if(ask(u[(t + i) % 4]) != 200) atomic_fetch_add(&bad_n, 1); free(unit_answer); unit_answer = NULL; }
static void at_once(void) { unit_threads(6, devices); CHECK_INT(atomic_load(&bad_n), 0); }

int main(void) { signal(SIGPIPE, SIG_IGN); RUN(reports); RUN(looking); RUN(the_watch); RUN(at_once); unit_run("rm -rf /user/appmeta/PPSA01234"); free(unit_answer); return unit_done(); }
