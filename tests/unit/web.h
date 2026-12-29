/* The manager's requests, for the tests of its handlers: one goes through route() as from the console itself, over
   the network, while another thread sends its body and reads the answer. */
#ifndef PS5_THEME_UNIT_WEB_H
#define PS5_THEME_UNIT_WEB_H

#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>

#include "http.h"
#include "unit.h"

typedef struct { int fd; const void *body; size_t len; char *got; size_t n; } unit_client_t;
static _Thread_local char *unit_answer;   /* the last answer's body, a 0 after it */
static _Thread_local size_t unit_answer_len;
static long unit_length = -1;             /* what the next request says its body measures, when not what it does */

static void *
unit_client(void *arg) {
  unit_client_t *c = arg;
  size_t cap = 65536;
  ssize_t r;
  for(size_t at = 0; at < c->len;) { r = send(c->fd, (const char *)c->body + at, c->len - at, MSG_NOSIGNAL); if(r <= 0) break; at += (size_t)r; }
  shutdown(c->fd, SHUT_WR);
  c->got = malloc(cap + 1);
  while((r = recv(c->fd, c->got + c->n, cap - c->n, 0)) > 0) if((c->n += (size_t)r) == cap) c->got = realloc(c->got, (cap *= 2) + 1);
  c->got[c->n] = 0;
  close(c->fd);
  return NULL;
}

static inline int
unit_pair(int p[2]) {
  struct sockaddr_in at = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
  socklen_t n = sizeof(at);
  int l = socket(AF_INET, SOCK_STREAM, 0), rc = -1;
  if(!bind(l, (struct sockaddr *)&at, n) && !listen(l, 1) && !getsockname(l, (struct sockaddr *)&at, &n)) {
    p[1] = socket(AF_INET, SOCK_STREAM, 0);
    rc = connect(p[1], (struct sockaddr *)&at, n);
    p[0] = rc ? -1 : accept(l, NULL, NULL);
  }
  close(l);
  return rc;
}

/* "GET /api/x?a=b" with a body: the answer's status. */
static inline int
ask_with(const char *what, const void *body, size_t len) {
  int p[2], status = 0;
  request_t r;
  pthread_t t;
  memset(&r, 0, sizeof(r));
  if(unit_pair(p)) { printf("  no connection\n"); unit_failed++; return -1; }
  const char *sp = strchr(what, ' '), *q = strchr(sp, '?');
  snprintf(r.method, sizeof(r.method), "%.*s", (int)(sp - what), what);
  snprintf(r.path, sizeof(r.path), "%.*s", q ? (int)(q - sp - 1) : (int)strlen(sp + 1), sp + 1);
  snprintf(r.query, sizeof(r.query), "%s", q ? q + 1 : "");
  strcpy(r.host, "127.0.0.1");
  r.fd = p[0]; r.has_host = r.has_token = 1; r.io = malloc(IO_CHUNK); r.body = r.io; r.content_length = unit_length >= 0 ? unit_length : (long)len;
  unit_client_t c = { p[1], body, len, NULL, 0 };
  pthread_create(&t, NULL, unit_client, &c);
  route(&r);
  shutdown(p[0], SHUT_WR);
  char rest[4096]; while(recv(p[0], rest, sizeof(rest), 0) > 0) { }   /* (a body it refused: read away, so the answer isn't lost) */
  pthread_join(t, NULL);
  close(p[0]);
  free(r.io);
  free(unit_answer);
  unit_answer = c.got; unit_answer_len = 0;
  char *end = strstr(c.got, "\r\n\r\n");
  if(end && !strncmp(c.got, "HTTP/1.1 ", 9)) { status = atoi(c.got + 9); unit_answer_len = c.n - (size_t)(end + 4 - c.got); memmove(c.got, end + 4, unit_answer_len + 1); }
  return status;
}
static inline int ask(const char *what) { return ask_with(what, "", 0); }
static inline int ask_text(const char *what, const char *body) { return ask_with(what, body, strlen(body)); }
static inline int ask_file(const char *what, const char *path) { size_t n; uint8_t *b = unit_load(path, &n); int rc = ask_with(what, b, n); free(b); return rc; }
static inline int said(const char *text) { return unit_answer && strstr(unit_answer, text) != NULL; }

/* A request and its answer: the status, and words that must be in it. */
#define ASK(what, status, words) do { int st_ = ask(what); unit_checks++; if(st_ != (status) || !said(words)) { unit_failed++; \
  printf("  %s:%d: %s: %d, not %d: %.300s\n", __FILE__, __LINE__, what, st_, (status), unit_answer ? unit_answer : ""); } } while(0)
/* The answer is JSON, as Python reads it. */
static inline void
answer_is_json(void) {
  unit_save("/tmp/answer.json", unit_answer, unit_answer_len);
  unit_run("python3 -c \"import json; json.load(open('/tmp/answer.json'))\"");
}
#endif
