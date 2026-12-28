/* What a file of ps5-theme is: whether it is one, its version, and whether every byte of it is as it was built.

   A build says which version it is in a marker, and carries a seal: the SHA-256 of the whole program, taken with the
   seal's own digits as zeros and written in after linking (tools/seal.py). A copy cut short, one with a changed byte
   anywhere, or one still being copied in doesn't match its seal. The seal is also the build's identity: two files
   with the same seal are the same program. It finds damage; it is no signature, as whoever can write these folders
   can start any program anyway. */

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "build.h"
#include "config.h"
#include "log.h"
#include "sha256.h"


#define BUILD_MAX_BYTES (32u << 20)
#define FRESH_SECONDS   5

/* In every build, so a plain .elf of the plugin shows which version it is. */
#define MARKER "PS5THEME-VERSION:"
__attribute__((used)) static const char version_marker[] = MARKER PLUGIN_VERSION ":" TITLE_ID;

/* In assembly, so the compiler never takes the zeros for what this copy will read there. */
#define SEAL        "PS5THEME-SHA256:"
#define SEAL_DIGITS 64
__asm__(
  ".section .rodata\n"
  ".global build_seal\n"
  "build_seal:\n"
  ".ascii \"" SEAL "\"\n"
  ".fill 64, 1, 0x30\n"
  ".byte 0\n"
  ".previous\n"
);
extern const char build_seal[];


int
version_value(const char *v) {
  int major = 0, minor = 0, n = 0;
  if(sscanf(v, "%d.%2d%n", &major, &minor, &n) != 2 || n != 4 || major < 0 || major > 9) return -1;
  return major * 100 + minor;
}


int
my_version(void) {
#ifdef TEST_HOOKS
  const char *o = getenv("PS5THEME_TEST_VERSION");
  if(o) return version_value(o);
#endif
  return version_value(PLUGIN_VERSION);
}


const char *
build_self(void) {
  const char *digits = build_seal + sizeof(SEAL) - 1;
  return strspn(digits, "0") == SEAL_DIGITS ? "" : digits;
}


/* `needle` in `hay` (the console's C library has no memmem). */
const uint8_t *
build_find(const uint8_t *hay, size_t n, const char *needle, size_t m) {
  for(size_t i = 0; m && i + m <= n; i++) {
    const uint8_t *p = memchr(hay + i, (unsigned char)needle[0], n - m + 1 - i);
    if(!p) return NULL;
    if(!memcmp(p, needle, m)) return p;
    i = (size_t)(p - hay);
  }
  return NULL;
}


/* The version in `marker` of a program in memory (an ELF), or -1. */
int
build_marked(const uint8_t *buf, size_t n, const char *marker) {
  int version = -1;
  size_t mlen = strlen(marker);
  if(n <= 64 || memcmp(buf, "\x7f" "ELF", 4)) return -1;
  /* The prefix also appears on its own (it is what this code searches
     for): only "<prefix>x.xx:<title ID>" counts. */
  size_t from = 0;
  while(version < 0 && from < n) {
    const uint8_t *m = build_find(buf + from, n - from, marker, mlen);
    if(!m) break;
    size_t at = (size_t)(m - buf) + mlen;
    from = at;
    if(at + 5 + sizeof(TITLE_ID) <= n && buf[at + 4] == ':' && !memcmp(buf + at + 5, TITLE_ID, sizeof(TITLE_ID))) {
      char v[5];
      memcpy(v, buf + at, 4);
      v[4] = 0;
      version = version_value(v);
    }
  }
  return version;
}

/* Whether a program in memory is a whole ELF: its section table, which comes last in the file, there and naming
   .text. A copy still being filled in (zeros where its end will be) isn't. */
static int
elf_whole(const uint8_t *b, size_t n) {
  if(n < 64 || memcmp(b, "\x7f" "ELF", 4) || b[4] != 2 || b[5] != 1) return 0;
  uint64_t shoff;
  uint16_t shentsize, shnum, shstrndx;
  memcpy(&shoff, b + 0x28, 8);
  memcpy(&shentsize, b + 0x3a, 2);
  memcpy(&shnum, b + 0x3c, 2);
  memcpy(&shstrndx, b + 0x3e, 2);
  if(shentsize < 64 || !shnum || shstrndx >= shnum || shoff > n || (uint64_t)shnum * shentsize > n - shoff) return 0;
  uint64_t off, size;
  memcpy(&off, b + shoff + (uint64_t)shstrndx * shentsize + 0x18, 8);
  memcpy(&size, b + shoff + (uint64_t)shstrndx * shentsize + 0x20, 8);
  if(!size || off > n || size > n - off) return 0;
  return build_find(b + off, (size_t)size, ".text", 6) != NULL;   /* (with its terminating zero) */
}


/* The digits of the seal in a program in memory, or NULL: the prefix also appears on its own, as what this looks for. */
static uint8_t *
seal_of(uint8_t *buf, size_t n) {
  size_t m = sizeof(SEAL) - 1;
  for(size_t from = 0; from < n;) {
    const uint8_t *p = build_find(buf + from, n - from, SEAL, m);
    if(!p) return NULL;
    size_t at = (size_t)(p - buf) + m, i = 0;
    while(i < SEAL_DIGITS && at + i < n && buf[at + i] && strchr("0123456789abcdef", buf[at + i])) i++;
    if(i == SEAL_DIGITS && at + i < n && !buf[at + i]) return buf + at;
    from = at;
  }
  return NULL;
}


int
build_read(uint8_t *buf, size_t n, build_t *b) {
  memset(b, 0, sizeof(*b));
  b->version = build_marked(buf, n, MARKER);
  if(b->version < 0) return -1;
  b->state = BUILD_DAMAGED;
  if(!elf_whole(buf, n)) return 0;
  uint8_t *digits = seal_of(buf, n), sum[32];
  if(!digits) {
    b->state = BUILD_UNSEALED;
    return 0;
  }
  memcpy(b->digest, digits, SEAL_DIGITS);
  memset(digits, '0', SEAL_DIGITS);
  sha256(buf, n, sum);
  memcpy(digits, b->digest, SEAL_DIGITS);
  char hex[SEAL_DIGITS + 1];
  for(int i = 0; i < 32; i++) snprintf(hex + i * 2, 3, "%02x", sum[i]);
  if(strspn(b->digest, "0") == SEAL_DIGITS) b->state = BUILD_UNSEALED;
  else if(!strcmp(hex, b->digest)) b->state = BUILD_INTACT;
  return 0;
}


int
build_is_plugin(const char *path) {
  size_t len = strlen(path);
  return len > 7 && !strcmp(path + len - 7, ".plugin");
}


uint8_t *
build_load(const char *path, build_t *b, size_t *len) {
  struct stat st;
  uint8_t *buf = NULL;
  size_t skip = build_is_plugin(path) ? BUILD_HEADER_BYTES : 0;
  int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
  int ok = fd >= 0 && !fstat(fd, &st) && S_ISREG(st.st_mode) && (uint64_t)st.st_size > skip + 64 &&
           (uint64_t)st.st_size <= BUILD_MAX_BYTES && (buf = malloc(st.st_size)) &&
           read(fd, buf, st.st_size) == st.st_size;
  if(fd >= 0) close(fd);
  size_t n = ok ? (size_t)st.st_size - skip : 0;
  char v[5] = "";
  if(ok && skip) {
    ok = !memcmp(buf, "etaHEN_PLUGIN", 14) && !memcmp(buf + 14, TITLE_ID, 10) && !buf[28];
    memcpy(v, buf + 24, 4);
  }
  if(ok) memmove(buf, buf + skip, n);
  if(!ok || build_read(buf, n, b)) {
    free(buf);
    return NULL;
  }
  if(skip && version_value(v) != b->version) b->state = BUILD_DAMAGED;   /* (the header isn't the program's) */
  *len = n;
  return buf;
}


/* Files are remembered by size and time, so each is read once, but not one changed in the last few seconds: a copy
   still coming in (some tools make the file its full size first and fill it in afterwards, all within the same second)
   would be remembered as damaged, and never started (1.72). By a hash of the path, and many of them: with more files
   than it holds, every look would read them all again. */
int
build_of_file(const char *path, const struct stat *st, build_t *b) {
  static struct { uint64_t path; off_t size; time_t mtime; build_t build; } seen[512];
  static size_t next;
  uint64_t key = 1469598103934665603ull;
  for(const char *p = path; *p; p++) key = (key ^ (unsigned char)*p) * 1099511628211ull;
  for(size_t i = 0; i < sizeof(seen) / sizeof(*seen); i++) {
    if(seen[i].path == key && seen[i].size == st->st_size && seen[i].mtime == st->st_mtime) {
      *b = seen[i].build;
      return b->version < 0 ? -1 : 0;
    }
  }
  size_t len;
  uint8_t *prog = build_load(path, b, &len);
  if(!prog) b->version = -1;
  free(prog);
  if(st->st_mtime > time(NULL) - FRESH_SECONDS) return b->version < 0 ? -1 : 0;   /* (or dated ahead of the clock) */
  seen[next].path = key;
  seen[next].size = st->st_size;
  seen[next].mtime = st->st_mtime;
  seen[next].build = *b;
  next = (next + 1) % (sizeof(seen) / sizeof(*seen));
  if(b->version < 0) return -1;
  if(b->state == BUILD_DAMAGED) {
    log_err("update: %s isn't a whole copy of ps5-theme %d.%02d (damaged, or still being copied in); it is never started",
            path, b->version / 100, b->version % 100);
  } else if(b->state == BUILD_UNSEALED && b->version > my_version()) {
    log_err("update: %s says it is ps5-theme %d.%02d but carries no checksum to check it by; it is never started",
            path, b->version / 100, b->version % 100);
  }
  return 0;
}
