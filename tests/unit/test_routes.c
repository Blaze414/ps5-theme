#include "../../src/routes.c"

#include "web.h"

static void
the_table(void) {
  int n = sizeof(routes) / sizeof(*routes);
  for(int i = 0; i < n; i++) {
    CHECK(routes[i].fn != NULL && routes[i].path[0] == '/'); CHECK(!strcmp(routes[i].method, "GET") || changes(routes[i].method));
    for(int k = 0; k < i; k++) CHECK(strcmp(routes[i].path, routes[k].path) || strcmp(routes[i].method, routes[k].method));
    CHECK(routes[i].open == ACCESS_OPEN_NOT || !strncmp(routes[i].path, "/api/pair/", 10) || !changes(routes[i].method));   /* nothing changed by a device not allowed */
    CHECK(!(routes[i].flags & THEME_READ) || !changes(routes[i].method));
  }
  CHECK_INT(changes("GET"), 0); CHECK_INT(changes("HEAD"), 0); CHECK_INT(changes("PUT"), 1); CHECK_INT(changes(""), 0);
}

static int
raw(const char *method, const char *path, const char *host, int token, int from_afar) {
  int p[2], st = 0; request_t r; char got[4096] = "";
  memset(&r, 0, sizeof(r)); if(unit_pair(p)) return -1;
  strcpy(r.method, method); strcpy(r.path, path); if(host) strcpy(r.host, host), r.has_host = 1;
  r.fd = p[0]; r.has_token = token; r.io = malloc(IO_CHUNK); (void)from_afar;
  route(&r); shutdown(p[0], SHUT_WR);
  size_t n = 0; ssize_t k; while((k = recv(p[1], got + n, sizeof(got) - 1 - n, 0)) > 0) n += (size_t)k;
  sscanf(got, "HTTP/1.1 %d", &st); close(p[0]); close(p[1]); free(r.io); return st;
}

static void
who_and_what(void) {
  unit_fresh();
  CHECK_INT(raw("GET", "/api/settings", "127.0.0.1", 0, 0), 200); CHECK_INT(raw("GET", "/api/none", "127.0.0.1", 0, 0), 404); CHECK_INT(raw("GET", "", "127.0.0.1", 0, 0), 404); CHECK_INT(raw("GET", "/api/settings/", "127.0.0.1", 0, 0), 404); CHECK_INT(raw("GET", "/API/settings", "127.0.0.1", 0, 0), 404);
  CHECK_INT(raw("POST", "/api/settings", "127.0.0.1", 0, 0), 403);    /* another site's form can't send the header */
  CHECK_INT(raw("POST", "/api/settings", "127.0.0.1", 1, 0), 400); CHECK_INT(raw("POST", "/api/none", "127.0.0.1", 0, 0), 403); CHECK_INT(raw("PATCH", "/api/settings", "127.0.0.1", 1, 0), 404); CHECK_INT(raw("DELETE", "/", "127.0.0.1", 1, 0), 404);
  int st = raw("GET", "/api/settings", "evil.example", 0, 0); CHECK(st == 403 || st == 421 || st == 401);   /* a name that isn't the console's (DNS rebinding) */
  st = raw("GET", "/", "evil.example", 0, 0); CHECK(st >= 400);
}

int main(void) { signal(SIGPIPE, SIG_IGN); RUN(the_table); RUN(who_and_what); return unit_done(); }
