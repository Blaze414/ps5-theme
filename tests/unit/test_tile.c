#include "../../src/tile.c"

#include "unit.h"

static size_t icon_len(void) { return (size_t)(web_icon_end - web_icon); }
static void
installing(void) {
  unit_fresh(); unit_run("rm -rf " TILE_DIR " && mkdir -p /user/app");
  CHECK_INT(tile_install(), 0); CHECK_STR(unit_get(TILE_PARAM), param); CHECK(equals_file(TILE_ICON, web_icon, icon_len())); CHECK(unit_there(TILE_RECEIPT)); CHECK(strstr(unit_get("/tmp/notifications.txt"), "tile added") != NULL);
  unlink("/tmp/notifications.txt"); CHECK_INT(tile_install(), 0); CHECK(!unit_there("/tmp/notifications.txt"));   /* there already: nothing said */
  unit_put(TILE_PARAM, "{}"); CHECK_INT(tile_install(), 0); CHECK_STR(unit_get(TILE_PARAM), param);
  unlink(TILE_ICON); CHECK_INT(tile_install(), 0); CHECK(unit_there(TILE_ICON));
  unit_run("python3 -c \"import json; json.load(open('" TILE_PARAM "'))\"");
}

static void
not_ours(void) {
  static const char *const set[] = { "mkdir " TILE_DIR, "mkdir " TILE_DIR " && echo other > " TILE_OWNER, "echo file > " TILE_DIR, "ln -s /tmp " TILE_DIR, "mkdir " TILE_DIR " && printf 'ps5-theme tile v1' > " TILE_OWNER };
  for(int i = 0; i < 5; i++) { unit_run("rm -rf " TILE_DIR); unit_run(set[i]); CHECK_INT(tile_install(), -1); CHECK(!unit_there("/tmp/sce_sys")); }
  unit_run("rm -rf " TILE_DIR); CHECK_INT(tile_install(), 0);
  unit_run("rm " TILE_PARAM " && mkdir -p " TILE_PARAM "/x"); CHECK_INT(tile_install(), -1); CHECK(!unit_there(TILE_RECEIPT)); unit_run("rm -rf " TILE_DIR);
}

static void
comparing(void) {
  char big[9000]; memset(big, 'x', sizeof(big)); unit_save("/tmp/big", big, sizeof(big));
  CHECK_INT(equals_file("/tmp/big", big, 9000), 1); CHECK_INT(equals_file("/tmp/big", big, 8999), 0); big[8999] = 'y'; CHECK_INT(equals_file("/tmp/big", big, 9000), 0);
  unit_put("/tmp/empty", ""); CHECK_INT(equals_file("/tmp/empty", "", 0), 1); CHECK_INT(equals_file("/tmp/empty", "a", 1), 0); CHECK_INT(equals_file("/none", "", 0), 0); CHECK_INT(equals_file("/tmp", "a", 1), 0);
}

static void
shadowmount(void) {
  unit_run("rm -rf " SMP_FOLDER); CHECK_INT(tile_shadowmount(), 0);                                /* not installed: no wait */
  int s = socket(AF_INET, SOCK_STREAM, 0), one = 1; struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(SMP_API_PORT) }; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one)); CHECK_INT(bind(s, (struct sockaddr *)&a, sizeof(a)), 0); listen(s, 4);
  CHECK_INT(port_answers(SMP_API_PORT), 1); CHECK_INT(tile_shadowmount(), 1); close(s); CHECK_INT(port_answers(SMP_API_PORT), 0);
}

int main(void) { RUN(installing); RUN(not_ours); RUN(comparing); RUN(shadowmount); unit_run("rm -rf " TILE_DIR); return unit_done(); }
