/* https.c: HTTPS GET for PS5 Themes' own updates. See https.h.

   The connection, its time limits and Mbed TLS's setup follow PS5SX2's installer (ps5/installer/src/net.c, tls.c and
   http.c; GPL-3.0, swordpdf), made smaller: GET only, one request a connection, the whole answer in memory. */

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "mbedtls/ctr_drbg.h"
#include "mbedtls/entropy.h"
#include "mbedtls/error.h"
#include "mbedtls/net_sockets.h" /* (its error numbers only: the module isn't built) */
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"
#include "psa/crypto.h"

#include "config.h"
#include "https.h"
#include "platform.h"

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#ifndef CACERT_EMBED
#define CACERT_EMBED "assets/cacert.pem"
#endif

#define CONNECT_MS     15000
#define IO_MS          30000
#define MOST_REDIRECTS 5
#define LINE_MAX_BYTES 8192
#define URL_MAX        4096   /* (GitHub's download redirects are about 900 bytes) */
#define MOST_HEADERS   100

/* Mozilla's certificate authorities, as curl publishes them (assets/cacert.pem), with a 0 after them. */
__asm__(
  ".section .rodata\n"
  ".balign 16\n"
  ".global https_cacert, https_cacert_end\n"
  "https_cacert:\n"
  ".incbin \"" CACERT_EMBED "\"\n"
  ".byte 0\n"
  "https_cacert_end:\n"
  ".previous\n"
);
extern const unsigned char https_cacert[], https_cacert_end[];

/* One request at a time: the random number generator is shared, and Mbed TLS is built without its own locks. */
static pthread_mutex_t get_lock = PTHREAD_MUTEX_INITIALIZER;
static int ready;
static mbedtls_entropy_context entropy;
static mbedtls_ctr_drbg_context drbg;
static mbedtls_x509_crt authorities;
static mbedtls_ssl_config conf;

static void
say(char *err, size_t errlen, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(err, errlen, fmt, ap);
  va_end(ap);
}

static void
say_tls(char *err, size_t errlen, const char *what, int rc) {
  char why[120];
  mbedtls_strerror(rc, why, sizeof(why));
  say(err, errlen, "%s (%s)", what, why);
}

/* Mbed TLS's only source of random numbers (MBEDTLS_ENTROPY_HARDWARE_ALT, MBEDTLS_NO_PLATFORM_ENTROPY). */
int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen);
int
mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen) {
  (void)data;
  if(plat_random(output, len)) {
    *olen = 0;
    return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
  }
  *olen = len;
  return 0;
}

static int
setup(char *err, size_t errlen) {
  int rc = 0;
  if(!ready) {
    static const char personal[] = "ps5-theme";
    mbedtls_entropy_init(&entropy);
    mbedtls_ctr_drbg_init(&drbg);
    mbedtls_x509_crt_init(&authorities);
    mbedtls_ssl_config_init(&conf);
    if(psa_crypto_init() != PSA_SUCCESS) {
      say(err, errlen, "the secure connection couldn't be set up (no random numbers from the console)");
      rc = -1;
    } else if((rc = mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy, (const unsigned char *)personal,
                                          sizeof(personal) - 1))) {
      say_tls(err, errlen, "the secure connection couldn't be set up", rc);
    } else if((rc = mbedtls_x509_crt_parse(&authorities, https_cacert, (size_t)(https_cacert_end - https_cacert))) < 0) {
      say_tls(err, errlen, "the list of certificate authorities couldn't be read", rc);
    } else {
      rc = 0;
#ifdef TEST_HOOKS
      /* The rig's own authority, for its stand-in GitHub on this computer. */
      const char *extra = getenv("PS5THEME_TEST_CA");
      FILE *f = extra ? fopen(extra, "rb") : NULL;
      if(f) {
        static unsigned char pem[16384];
        size_t n = fread(pem, 1, sizeof(pem) - 1, f);
        fclose(f);
        pem[n] = 0;
        mbedtls_x509_crt_parse(&authorities, pem, n + 1);
      }
#endif
      if((rc = mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
                                           MBEDTLS_SSL_PRESET_DEFAULT))) {
        say_tls(err, errlen, "the secure connection couldn't be set up", rc);
      } else {
        mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_REQUIRED);
        mbedtls_ssl_conf_ca_chain(&conf, &authorities, NULL);
        mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &drbg);
        mbedtls_ssl_conf_min_tls_version(&conf, MBEDTLS_SSL_VERSION_TLS1_2);
        ready = 1;
      }
    }
    if(!ready) {   /* (all set up again on the next try) */
      mbedtls_ssl_config_free(&conf);
      mbedtls_x509_crt_free(&authorities);
      mbedtls_ctr_drbg_free(&drbg);
      mbedtls_entropy_free(&entropy);
      if(!rc) rc = -1;
    }
  }
  return rc ? -1 : 0;
}

int
https_host_ok(const char *host) {
  static const char *const hosts[] = { "api.github.com", "github.com", "objects.githubusercontent.com",
                                       "release-assets.githubusercontent.com" };
  for(size_t i = 0; i < sizeof(hosts) / sizeof(*hosts); i++)
    if(!strcmp(host, hosts[i])) return 1;
#ifdef TEST_HOOKS
  if(!strcmp(host, "localhost")) return 1;
#endif
  return 0;
}

/* "https://host[:port]/path" into its parts; 0 when it is one. A port is only for the rig's stand-in GitHub. */
static int
split(const char *url, char *host, size_t hostlen, int *port, char *path, size_t pathlen) {
  if(strncasecmp(url, "https://", 8)) return -1;
  const char *h = url + 8, *e = h;
  while(*e && *e != '/' && *e != ':' && *e != '?' && *e != '#') e++;
  size_t n = (size_t)(e - h);
  if(!n || n >= hostlen) return -1;
  for(size_t i = 0; i < n; i++) {
    host[i] = (char)tolower((unsigned char)h[i]);
    if(!isalnum((unsigned char)host[i]) && host[i] != '.' && host[i] != '-') return -1;
  }
  host[n] = 0;
  *port = 443;
  if(*e == ':') {
#ifdef TEST_HOOKS
    char *end;
    long p = strtol(e + 1, &end, 10);
    if(end == e + 1 || p < 1 || p > 65535) return -1;
    *port = (int)p;
    e = end;
#else
    return -1;
#endif
  }
  if(*e && *e != '/') return -1;
  size_t m = strcspn(e, "#");
  if(!m) e = "/", m = 1;
  if(m >= pathlen) return -1;
  for(size_t i = 0; i < m; i++)
    if((unsigned char)e[i] <= 0x20 || (unsigned char)e[i] >= 0x7f) return -1;
  memcpy(path, e, m);
  path[m] = 0;
  return 0;
}

typedef struct {
  int fd;
  mbedtls_ssl_context ssl;
  size_t pos, len;
  unsigned char buf[16384];
} conn_t;

static int
bio_send(void *ctx, const unsigned char *b, size_t n) {
  conn_t *c = ctx;
  for(;;) {
    ssize_t w = send(c->fd, b, n, MSG_NOSIGNAL);
    if(w >= 0) return (int)w;
    if(errno == EINTR) continue;
    return errno == EAGAIN || errno == EWOULDBLOCK ? MBEDTLS_ERR_SSL_TIMEOUT : MBEDTLS_ERR_NET_SEND_FAILED;
  }
}

static int
bio_recv(void *ctx, unsigned char *b, size_t n) {
  conn_t *c = ctx;
  for(;;) {
    ssize_t r = recv(c->fd, b, n, 0);
    if(r >= 0) return (int)r;
    if(errno == EINTR) continue;
    return errno == EAGAIN || errno == EWOULDBLOCK ? MBEDTLS_ERR_SSL_TIMEOUT : MBEDTLS_ERR_NET_RECV_FAILED;
  }
}

/* A connected socket to one of `host`'s addresses, or -1. */
static int
tcp_connect(const char *host, int port, char *err, size_t errlen) {
  struct addrinfo hints, *res = NULL;
  memset(&hints, 0, sizeof(hints));
  hints.ai_family = AF_INET;   /* (the console resolves IPv4) */
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_protocol = IPPROTO_TCP;
  char service[8];
  snprintf(service, sizeof(service), "%d", port);
  if(getaddrinfo(host, service, &hints, &res) || !res) {
    say(err, errlen, "%s couldn't be found: is the console online?", host);
    return -1;
  }
  int fd = -1;
  for(struct addrinfo *ai = res; ai && fd < 0; ai = ai->ai_next) {
    fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if(fd < 0) continue;
#ifdef SO_NOSIGPIPE
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
    int flags = fcntl(fd, F_GETFL, 0), rc = -1;
    if(flags >= 0 && !fcntl(fd, F_SETFL, flags | O_NONBLOCK)) {
      rc = connect(fd, ai->ai_addr, ai->ai_addrlen);
      if(rc && errno == EINPROGRESS) {
        struct pollfd p = { .fd = fd, .events = POLLOUT };
        int ready_fds;
        do ready_fds = poll(&p, 1, CONNECT_MS);
        while(ready_fds < 0 && errno == EINTR);
        int soerr = 0;
        socklen_t sl = sizeof(soerr);
        rc = ready_fds == 1 && !getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &sl) && !soerr ? 0 : -1;
      }
    }
    if(!rc && !fcntl(fd, F_SETFL, flags)) {
      struct timeval tv = { .tv_sec = IO_MS / 1000 };
      setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
      setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
      int one = 1;
      setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    } else {
      close(fd);
      fd = -1;
    }
  }
  freeaddrinfo(res);
  if(fd < 0) say(err, errlen, "%s doesn't answer", host);
  return fd;
}

static void
conn_close(conn_t *c) {
  if(c->fd >= 0) {
    mbedtls_ssl_close_notify(&c->ssl);
    close(c->fd);
  }
  mbedtls_ssl_free(&c->ssl);
  free(c);
}

static conn_t *
conn_open(const char *host, int port, char *err, size_t errlen) {
  conn_t *c = calloc(1, sizeof(*c));
  if(!c) {
    say(err, errlen, "out of memory");
    return NULL;
  }
  mbedtls_ssl_init(&c->ssl);
  if((c->fd = tcp_connect(host, port, err, errlen)) < 0) {
    conn_close(c);
    return NULL;
  }
  int rc = mbedtls_ssl_setup(&c->ssl, &conf);
  if(!rc) rc = mbedtls_ssl_set_hostname(&c->ssl, host);
  if(rc) {
    say_tls(err, errlen, "the secure connection couldn't be set up", rc);
    conn_close(c);
    return NULL;
  }
  mbedtls_ssl_set_bio(&c->ssl, c, bio_send, bio_recv, NULL);
  while((rc = mbedtls_ssl_handshake(&c->ssl))) {
    if(rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
    uint32_t flags = mbedtls_ssl_get_verify_result(&c->ssl);
    if(rc == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED &&
       (flags & (MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE)))
      say(err, errlen, "%s's certificate wasn't accepted: is the console's date and time right?", host);
    else if(rc == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED)
      say(err, errlen, "%s's certificate wasn't accepted", host);
    else
      say_tls(err, errlen, "the secure connection failed", rc);
    conn_close(c);
    return NULL;
  }
  return c;
}

/* More bytes into the buffer: >0, 0 when the server closed, -1 on an error. */
static int
fill(conn_t *c, char *err, size_t errlen) {
  if(c->pos == c->len) c->pos = c->len = 0;
  if(c->len == sizeof(c->buf)) {
    if(!c->pos) return say(err, errlen, "the server sent a line that is too long"), -1;
    memmove(c->buf, c->buf + c->pos, c->len - c->pos);
    c->len -= c->pos;
    c->pos = 0;
  }
  for(;;) {
    int rc = mbedtls_ssl_read(&c->ssl, c->buf + c->len, sizeof(c->buf) - c->len);
    if(rc > 0) {
      c->len += (size_t)rc;
      return rc;
    }
    if(rc == 0 || rc == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || rc == MBEDTLS_ERR_SSL_CONN_EOF) return 0;
    if(rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE ||
       rc == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) continue;
    if(rc == MBEDTLS_ERR_SSL_TIMEOUT) say(err, errlen, "the server stopped answering");
    else say_tls(err, errlen, "the connection broke", rc);
    return -1;
  }
}

/* One line, without its CR LF. 0, or -1. */
static int
line(conn_t *c, char *out, size_t size, char *err, size_t errlen) {
  for(;;) {
    unsigned char *nl = memchr(c->buf + c->pos, '\n', c->len - c->pos);
    if(nl) {
      size_t n = (size_t)(nl - (c->buf + c->pos)), m = n;
      if(m && c->buf[c->pos + m - 1] == '\r') m--;
      if(m >= size) return say(err, errlen, "the server sent a line that is too long"), -1;
      memcpy(out, c->buf + c->pos, m);
      out[m] = 0;
      c->pos += n + 1;
      return 0;
    }
    int f = fill(c, err, errlen);
    if(f == 0) say(err, errlen, "the server closed the connection early");
    if(f <= 0) return -1;
  }
}

typedef struct {
  char  *data;
  size_t len, room, max;
  uint64_t total;
  https_progress progress;
  void  *ctx;
} body_t;

/* `n` bytes of the buffer onto the body (which grows by doubling, as far as its most). */
static int
take(conn_t *c, body_t *b, size_t n, char *err, size_t errlen) {
  if(n > b->max - b->len) return say(err, errlen, "the file is larger than expected"), -1;
  if(b->len + n > b->room) {
    size_t room = b->room;
    while(room < b->len + n) room = room < 4096 ? 4096 : room > b->max / 2 ? b->max : room * 2;
    char *more = realloc(b->data, room + 1);
    if(!more) return say(err, errlen, "out of memory"), -1;
    b->data = more;
    b->room = room;
  }
  memcpy(b->data + b->len, c->buf + c->pos, n);
  b->len += n;
  c->pos += n;
  if(b->progress && b->progress(b->ctx, b->len, b->total)) return say(err, errlen, "stopped"), -1;
  return 0;
}

/* `want` bytes of body (or, when `want` is UINT64_MAX, all until the server closes). */
static int
read_bytes(conn_t *c, body_t *b, uint64_t want, char *err, size_t errlen) {
  while(want) {
    if(c->pos == c->len) {
      int f = fill(c, err, errlen);
      if(f < 0) return -1;
      if(f == 0) {
        if(want == UINT64_MAX) return 0;
        return say(err, errlen, "the download ended early"), -1;
      }
    }
    size_t n = c->len - c->pos;
    if(want != UINT64_MAX && n > want) n = (size_t)want;
    if(take(c, b, n, err, errlen)) return -1;
    if(want != UINT64_MAX) want -= n;
  }
  return 0;
}

static int
read_chunked(conn_t *c, body_t *b, char *err, size_t errlen) {
  char l[LINE_MAX_BYTES];
  for(;;) {
    if(line(c, l, sizeof(l), err, errlen)) return -1;
    char *end;
    errno = 0;
    unsigned long long size = strtoull(l, &end, 16);
    if(end == l || errno || (*end && *end != ';' && *end != ' ')) return say(err, errlen, "the server sent a bad chunk"), -1;
    if(!size) {
      for(int i = 0; i < MOST_HEADERS; i++) {
        if(line(c, l, sizeof(l), err, errlen)) return -1;
        if(!l[0]) return 0;
      }
      return say(err, errlen, "the server sent too many trailing lines"), -1;
    }
    if(size > b->max - b->len) return say(err, errlen, "the file is larger than expected"), -1;
    if(read_bytes(c, b, size, err, errlen) || line(c, l, sizeof(l), err, errlen)) return -1;
    if(l[0]) return say(err, errlen, "the server sent a bad chunk"), -1;
  }
}

static int
get(const char *url, const char *accept, size_t max, char **body, size_t *len, https_progress progress, void *ctx,
    char *err, size_t errlen) {
  if(setup(err, errlen)) return -1;
  char where[URL_MAX];
  if(snprintf(where, sizeof(where), "%s", url) >= (int)sizeof(where)) return say(err, errlen, "address too long"), -1;
  for(int hop = 0; hop <= MOST_REDIRECTS; hop++) {
    char host[256], path[URL_MAX];
    int port;
    if(split(where, host, sizeof(host), &port, path, sizeof(path))) return say(err, errlen, "not an address this follows"), -1;
    if(!https_host_ok(host)) return say(err, errlen, "%s isn't one of GitHub's servers", host), -1;
    conn_t *c = conn_open(host, port, err, errlen);
    if(!c) return -1;
    char request[URL_MAX + 512];
    int n = snprintf(request, sizeof(request),
                     "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: ps5-theme/" PLUGIN_VERSION "\r\nAccept: %s\r\n"
                     "Accept-Encoding: identity\r\nConnection: close\r\n\r\n", path, host, accept);
    int rc = n > 0 && n < (int)sizeof(request) ? 0 : -1;
    for(size_t sent = 0; !rc && sent < (size_t)n;) {
      int w = mbedtls_ssl_write(&c->ssl, (const unsigned char *)request + sent, (size_t)n - sent);
      if(w == MBEDTLS_ERR_SSL_WANT_READ || w == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
      if(w < 0) rc = -1, say_tls(err, errlen, "the request couldn't be sent", w);
      else sent += (size_t)w;
    }
    /* The status line and the headers; a 1xx answer is skipped. */
    char l[LINE_MAX_BYTES], location[URL_MAX] = "";
    int status = 0, chunked = 0;
    long long length = -1;
    while(!rc) {
      if(line(c, l, sizeof(l), err, errlen)) {
        rc = -1;
        break;
      }
      const char *sp = strchr(l, ' ');
      if(strncmp(l, "HTTP/1.", 7) || !sp || !isdigit((unsigned char)sp[1]) || !isdigit((unsigned char)sp[2]) ||
         !isdigit((unsigned char)sp[3])) {
        say(err, errlen, "the server's answer isn't HTTP");
        rc = -1;
        break;
      }
      status = (sp[1] - '0') * 100 + (sp[2] - '0') * 10 + (sp[3] - '0');
      chunked = 0, length = -1, location[0] = 0;
      for(int h = 0; !rc; h++) {
        if(h > MOST_HEADERS) {
          say(err, errlen, "the server sent too many headers");
          rc = -1;
        } else if(line(c, l, sizeof(l), err, errlen)) {
          rc = -1;
        } else if(!l[0]) {
          break;
        } else {
          char *colon = strchr(l, ':');
          if(!colon) continue;
          *colon = 0;
          char *v = colon + 1;
          while(*v == ' ' || *v == '\t') v++;
          if(!strcasecmp(l, "content-length")) {
            char *end;
            errno = 0;
            length = strtoll(v, &end, 10);
            if(end == v || errno || length < 0) length = -2;
          } else if(!strcasecmp(l, "transfer-encoding")) {
            for(const char *w = v; *w && !chunked; w++) chunked = !strncasecmp(w, "chunked", 7);
          } else if(!strcasecmp(l, "location")) {
            if(snprintf(location, sizeof(location), "%s", v) >= (int)sizeof(location)) {
              say(err, errlen, "the server moved the file to an address too long");
              rc = -1;
            }
          }
        }
      }
      if(status >= 200) break;
    }
    if(rc) {
      conn_close(c);
      return -1;
    }
    if(status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
      conn_close(c);
      if(!location[0]) return say(err, errlen, "the server moved the file without saying where"), -1;
      int n2 = -1;
      if(location[0] == '/' && location[1] != '/') {
        if(port == 443) n2 = snprintf(where, sizeof(where), "https://%s%s", host, location);
        else n2 = snprintf(where, sizeof(where), "https://%s:%d%s", host, port, location);
      } else if(!strncasecmp(location, "https://", 8)) {
        n2 = snprintf(where, sizeof(where), "%s", location);
      }
      if(n2 < 0 || n2 >= (int)sizeof(where)) return say(err, errlen, "the server moved the file somewhere this doesn't follow"), -1;
      continue;
    }
    if(status != 200) {
      conn_close(c);
      return status;
    }
    if(length == -2) {
      conn_close(c);
      return say(err, errlen, "the server sent a bad length"), -1;
    }
    if(length > 0 && (unsigned long long)length > max) {
      conn_close(c);
      return say(err, errlen, "the file is larger than expected"), -1;
    }
    size_t room = length >= 0 ? (size_t)length : max < (1u << 20) ? max : (1u << 20);
    body_t b = { .data = malloc(room + 1), .room = room, .max = max, .total = length > 0 ? (uint64_t)length : 0,
                 .progress = progress, .ctx = ctx };
    if(!b.data) {
      conn_close(c);
      return say(err, errlen, "out of memory"), -1;
    }
    rc = chunked ? read_chunked(c, &b, err, errlen)
                 : read_bytes(c, &b, length >= 0 ? (uint64_t)length : UINT64_MAX, err, errlen);
    conn_close(c);
    if(rc) {
      free(b.data);
      return -1;
    }
    b.data[b.len] = 0;
    *body = b.data;
    *len = b.len;
    return 200;
  }
  return say(err, errlen, "too many redirects"), -1;
}


int
https_get(const char *url, const char *accept, size_t max, char **body, size_t *len, https_progress progress,
          void *ctx, char *err, size_t errlen) {
  *body = NULL;
  *len = 0;
  err[0] = 0;
  pthread_mutex_lock(&get_lock);
  int rc = get(url, accept, max, body, len, progress, ctx, err, errlen);
  pthread_mutex_unlock(&get_lock);
  return rc;
}
