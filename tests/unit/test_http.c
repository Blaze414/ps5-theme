#include "../../src/http.c"

#include <signal.h>

#include "unit.h"

static void
text_buffer(void) {
  strbuf_t sb = {0};
  sb_json_str(&sb, "a\"b\\c\n\x01\xc3\xa9");
  CHECK_STR(sb.data, "\"a\\\"b\\\\c\\u000a\\u0001\xc3\xa9\""); free(sb.data);
  static const char *const b64[] = { "", "Zg==", "Zm8=", "Zm9v", "Zm9vYg==" };
  for(size_t n = 0; n < 5; n++) { sb = (strbuf_t){0}; sb_append(&sb, "", 0); sb_base64(&sb, (const uint8_t *)"foob", n); CHECK_STR(sb.data, b64[n]); free(sb.data); }
  sb = (strbuf_t){0};
  char big[3000]; memset(big, 'x', sizeof(big)); big[2999] = 0;
  sb_printf(&sb, "%s", big); CHECK_INT(sb.len, 1023);          /* cut, never past its buffer */
  for(int i = 0; i < 3000; i++) sb_append(&sb, big, 1);
  CHECK_INT(sb.len, 4023); CHECK_INT(strlen(sb.data), 4023); free(sb.data);
  sb = (strbuf_t){ .failed = 1 }; sb_append(&sb, "x", 1); CHECK(!sb.data && !sb.len);
}

static void
parameters(void) {
  char v[8];
  static const struct { const char *q, *key, *want; int rc; } all[] = {
    { "a=1&b=2", "b", "2", 0 }, { "a=1&b=2", "c", "", -1 }, { "", "a", "", -1 }, { "a", "a", "", -1 }, { "a=", "a", "", 0 }, { "aa=1&a=2", "a", "2", 0 }, { "a=1&a=2", "a", "1", 0 },
    { "a=%41%zz+%4", "a", "A%zz %4", 0 }, { "a=1234567", "a", "1234567", 0 }, { "a=12345678", "a", "", -2 }, { "a=%41%41%41%41%41%41%41", "a", "AAAAAAA", 0 }, { "a=%00b", "a", "", 0 }, { "&&a=1", "a", "1", 0 }, { "a=1%", "a", "1%", 0 } };
  for(size_t i = 0; i < sizeof(all) / sizeof(*all); i++) { CHECK_INT(get_param(all[i].q, all[i].key, v, sizeof(v)), all[i].rc); CHECK_STR(v, all[i].want); }
  static const struct { const char *q; int rc, present, out; } ints[] = { { "", 0, 0, 7 }, { "n=", 0, 0, 7 }, { "n=0", 0, 1, 0 }, { "n=100", 0, 1, 100 }, { "n=101", -1, 1, 7 }, { "n=-1", -1, 1, 7 }, { "n=1x", -1, 1, 7 }, { "n=x", -1, 1, 7 },
    { "n=99999999999999", -1, 1, 7 }, { "n=99999999999999999999999", -1, 1, 7 } };
  for(size_t i = 0; i < sizeof(ints) / sizeof(*ints); i++) { int out = 7, there; CHECK_INT(int_param(ints[i].q, "n", 0, 100, &out, &there), ints[i].rc); CHECK_INT(there, ints[i].present); CHECK_INT(out, ints[i].out); }
}

static void
headers(void) {
  static const struct { const char *v; int gz; } enc[] = { { " gzip, br\r\nX: y", 1 }, { "GZIP", 1 }, { "br\r\nX: gzip", 0 }, { "gzip;q=0", 0 }, { "gzip;q=0.5", 1 }, { "gzip, br;q=0", 1 }, { "gzip;q=0.000, br", 0 }, { "", 0 } };
  for(size_t i = 0; i < 8; i++) CHECK_INT(accepts_gzip(enc[i].v), enc[i].gz);
  char v[5];
  CHECK_INT(header_value(" \tabcd \t\r\nx", v, sizeof(v)), 0); CHECK_STR(v, "abcd");
  CHECK_INT(header_value("abcde\r\n", v, sizeof(v)), -1); CHECK_STR(v, "");
  CHECK_INT(header_value("   \r\n", v, sizeof(v)), 0); CHECK_STR(v, "");
  char h[] = "a\r\n\r\nb"; CHECK(header_end(h, 5) == h + 1); CHECK(!header_end(h, 4)); CHECK(!header_end(h, 0));
  static const char *const types[][2] = { { "/a.PNG", "image/png" }, { "/a.jpeg", "image/jpeg" }, { "/a.svg", "image/svg+xml" }, { "/a.b/c", "application/octet-stream" }, { "/a", "application/octet-stream" }, { "/a.html", "application/octet-stream" }, { "/a.txt", "text/plain; charset=utf-8" } };
  for(size_t i = 0; i < 7; i++) CHECK_STR(content_type(types[i][0]), types[i][1]);
}

/* A connection over the network, both its ends. */
static int
connection(int p[2]) {
  struct sockaddr_in at = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
  socklen_t n = sizeof(at);
  int l = socket(AF_INET, SOCK_STREAM, 0);
  if(bind(l, (struct sockaddr *)&at, n) || listen(l, 1) || getsockname(l, (struct sockaddr *)&at, &n)) return -1;
  p[1] = socket(AF_INET, SOCK_STREAM, 0);
  if(connect(p[1], (struct sockaddr *)&at, n)) return -1;
  p[0] = accept(l, NULL, NULL);
  close(l);
  return 0;
}

/* What a worker answers to these bytes, sent `step` at a time. */
static worker_t w;
typedef struct { int fd; const char *b; size_t n, step; } sender_t;
static void *send_it(void *a) { sender_t *s = a; for(size_t i = 0; i < s->n; i += s->step) if(send(s->fd, s->b + i, s->n - i < s->step ? s->n - i : s->step, MSG_NOSIGNAL) < 0) break; shutdown(s->fd, SHUT_WR); return NULL; }
static char answer[1 << 20];
static int
ask(const char *b, size_t n, size_t step) {
  int p[2];
  pthread_t t;
  if(connection(p)) return -1;
  sender_t s = { p[1], b, n, step };
  pthread_create(&t, NULL, send_it, &s);
  struct timeval tv = { 5, 0 };
  setsockopt(p[0], SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)); setsockopt(p[0], SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
  pthread_t r;
  static int from; from = p[1];
  extern void *collect(void *); pthread_create(&r, NULL, collect, &from);
  memset(&w, 0xa5, sizeof(w)); w.slot = CRUMB_WEB;
  handle(&w, p[0]);
  close(p[0]);
  pthread_join(r, NULL); pthread_join(t, NULL);
  close(p[1]);
  int status = 0;
  sscanf(answer, "HTTP/1.1 %d", &status);
  return status;
}
void *collect(void *a) { size_t n = 0; ssize_t r; while(n < sizeof(answer) - 1 && (r = read(*(int *)a, answer + n, sizeof(answer) - 1 - n)) > 0) n += (size_t)r; answer[n] = 0; return NULL; }
static int asks(const char *s) { return ask(s, strlen(s), 1 << 20); }
#define H "\r\nHost: 127.0.0.1:8095\r\n"

static void
requests(void) {
  CHECK_INT(asks("GET /api/ping HTTP/1.1" H "\r\n") > 0, 1);
  CHECK_INT(asks("GET / HTTP/1.1" H "\r\n"), 200); CHECK(strstr(answer, "ETag:") != NULL);
  char etag[96] = "", req[400];
  const char *at = strstr(answer, "ETag: ");
  if(at) sscanf(at + 6, "%95[^\r]", etag);
  snprintf(req, sizeof(req), "GET / HTTP/1.1" H "If-None-Match: %s\r\n\r\n", etag); CHECK_INT(asks(req), 304);
  CHECK_INT(asks("GET / HTTP/1.1" H "If-None-Match: *\r\n\r\n"), 304);
  CHECK_INT(asks("GET / HTTP/1.1" H "Accept-Encoding: gzip\r\n\r\n"), 200); CHECK(strstr(answer, "Content-Encoding: gzip") != NULL);
  const char *one = "GET / HTTP/1.1" H "\r\n";
  CHECK_INT(ask(one, strlen(one), 1), 200);                     /* a byte at a time */
  static const char *const bad[] = { "\r\n\r\n", "GET\r\n\r\n", "GET \r\n\r\n", " \r\n\r\n", "\r\n\r\nGET / HTTP/1.1\r\n\r\n" };
  for(int i = 0; i < 5; i++) CHECK_INT(asks(bad[i]), 400);
  for(size_t n = 0; n < strlen(one); n += 7) CHECK_INT(ask(one, n, 4096), 0);   /* it stopped part way: no answer, no harm */
  CHECK_INT(ask("GET /\0x HTTP/1.1\r\n\r\n", 21, 100), 400);
  CHECK(asks("LONGMETHODNAME / HTTP/1.1" H "\r\n") >= 400);
  static char lng[40000];
  static const struct { size_t path, query; int over; } sizes[] = { { 255, 0, 0 }, { 256, 0, 1 }, { 3000, 0, 1 }, { 5, 2047, 0 }, { 5, 2048, 1 }, { 5, 9000, 1 }, { 255, 2047, 1 } };
  for(size_t i = 0; i < 7; i++) {
    int n = sprintf(lng, "GET /"); memset(lng + n, 'a', sizes[i].path - 1); n += (int)sizes[i].path - 1;
    if(sizes[i].query) { lng[n++] = '?'; memset(lng + n, 'q', sizes[i].query); n += (int)sizes[i].query; }
    n += sprintf(lng + n, " HTTP/1.1" H "\r\n");
    int st = ask(lng, (size_t)n, 40000);
    if(i < 6) CHECK_INT(st == 414, sizes[i].over); else CHECK(st >= 400);   /* the end of an address that is too long is never dropped */
  }
  memset(lng, 'a', sizeof(lng)); memcpy(lng, "GET / HTTP/1.1\r\nX: ", 19); CHECK_INT(ask(lng, sizeof(lng), 40000), 400);
  int n = sprintf(lng, "GET / HTTP/1.1\r\nHost: "); memset(lng + n, 'h', 300); sprintf(lng + n + 300, "\r\n\r\n");
  CHECK(asks(lng) >= 400);                                       /* a name too long to look at is refused, not cut */
  CHECK(asks("GET / HTTP/1.1\r\nHost: evil.example\r\n\r\n") >= 400);
  static const char *const lens[] = { "-1", "999999999999999999999999", "abc", "", "0", "9223372036854775807" };
  for(int i = 0; i < 6; i++) { snprintf(req, sizeof(req), "POST /api/upload?theme=x&path=/a.png HTTP/1.1" H "X-PS5-Theme: 1\r\nContent-Length: %s\r\n\r\nabc", lens[i]); CHECK(asks(req) >= 400); }
}

static void
a_refused_upload(void) {   /* its reason arrives, though most of the body was never read */
  size_t n = 3 << 20;
  char *b = malloc(n);
  memset(b, 'x', n);
  int h = snprintf(b, 300, "POST /api/nothing HTTP/1.1" H "X-PS5-Theme: 1\r\nContent-Length: %zu\r\n\r\n", n);
  b[h] = 'x';
  CHECK(ask(b, n, 65536) >= 400); CHECK(strstr(answer, "\"error\"") != NULL);
  free(b);
}

static void
files(void) {
  unit_fresh();
  unit_put(BASE_DIR "/a.txt", "hello"); unit_run("ln -sf /etc/passwd " BASE_DIR "/link.txt; mkdir -p " BASE_DIR "/dir; mkfifo /tmp/unit-pipe 2>/dev/null; true");
  static const struct { const char *path; int status; } all[] = { { BASE_DIR "/a.txt", 200 }, { BASE_DIR "/link.txt", 404 }, { BASE_DIR "/dir", 404 }, { BASE_DIR "/none", 404 }, { "/tmp/unit-pipe", 404 }, { "/etc/hostname", 200 } };
  request_t r = { .io = w.io };
  char tag[96];
  for(int k = 0; k < 7; k++) {
    int p[2], st = 0;
    if(socketpair(AF_UNIX, SOCK_STREAM, 0, p)) return;
    r.fd = p[0];
    if(k == 6) snprintf(r.if_none_match, sizeof(r.if_none_match), "%s", tag);
    if(k == 5) respond_file_kept(&r, all[k].path, 60); else respond_file(&r, all[k % 6].path);
    close(p[0]); collect(&p[1]); close(p[1]);
    sscanf(answer, "HTTP/1.1 %d", &st);
    CHECK_INT(st, k == 6 ? 304 : all[k].status);
    if(!k) { sscanf(strstr(answer, "ETag: ") + 6, "%95[^\r]", tag); CHECK(strstr(answer, "\r\n\r\nhello") != NULL); }
    if(k == 5) CHECK(strstr(answer, "max-age=60") != NULL);
  }
}

static atomic_int got[64];
static void waiting(int t) {
  if(t < 4) for(int i = 0; i < 16; i++) while(enqueue(t * 16 + i)) usleep(100);
  else for(int i = 0; i < 16; i++) atomic_fetch_add(&got[dequeue()], 1);
}
static void
the_queue(void) {   /* every connection to one worker, none twice */
  for(int i = 0; i < QUEUE_SIZE; i++) CHECK_INT(enqueue(i), 0);
  CHECK_INT(enqueue(99), -1);
  for(int i = 0; i < QUEUE_SIZE; i++) CHECK_INT(dequeue(), i);
  unit_threads(8, waiting);
  for(int i = 0; i < 64; i++) CHECK_INT(atomic_load(&got[i]), 1);
}

/* The real server under everybody at once. */
static atomic_int served, wrong;
static void
visitors(int t) {
  for(int i = 0; i < 20; i++) {
    struct sockaddr_in at = { .sin_family = AF_INET, .sin_port = htons(WEB_PORT), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    static const char *const say[] = { "GET /icon.png HTTP/1.1" H "\r\n", "GET /nothing HTTP/1.1" H "\r\n", "GET / HT", "" };
    int s = socket(AF_INET, SOCK_STREAM, 0), k = (t + i) % 4;
    if(connect(s, (struct sockaddr *)&at, sizeof(at))) { atomic_fetch_add(&wrong, 1); close(s); continue; }
    if(send(s, say[k], strlen(say[k]), MSG_NOSIGNAL) < 0) { }
    shutdown(s, SHUT_WR);
    char b[64] = "", rest[4096];
    ssize_t n = read(s, b, sizeof(b) - 1);
    while(read(s, rest, sizeof(rest)) > 0) { }
    int st = 0; if(n > 0) sscanf(b, "HTTP/1.1 %d", &st);
    if(k == 0 && st == 200) atomic_fetch_add(&served, 1);
    else if(!(k == 0 && st == 503) && !(k == 1 && (st == 404 || st == 503)) && !(k > 1 && (st == 0 || st == 503))) atomic_fetch_add(&wrong, 1);
    close(s);
  }
}
static void
the_server(void) {
  pthread_t t;
  pthread_create(&t, NULL, web_server_thread, NULL);
  for(int i = 0; i < 200 && atomic_load(&listen_fd) < 0; i++) usleep(20000);
  unit_threads(12, visitors);
  CHECK_INT(atomic_load(&wrong), 0); CHECK(atomic_load(&served) > 30);
  char ip[64]; lan_address(ip, sizeof(ip)); CHECK(!ip[0] || strchr(ip, '.'));
}

int main(void) { signal(SIGPIPE, SIG_IGN); unit_fresh(); RUN(text_buffer); RUN(parameters); RUN(headers); RUN(requests); RUN(a_refused_upload); RUN(files); RUN(the_queue); RUN(the_server); return unit_done(); }
