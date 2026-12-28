/* build.c: what a file of ps5-theme is: its version, and whether every byte is as it was built. */
#ifndef PS5_THEME_BUILD_H
#define PS5_THEME_BUILD_H

#include <stddef.h>
#include <stdint.h>
#include <sys/stat.h>

#define BUILD_HEADER_BYTES 29   /* a .plugin's: "etaHEN_PLUGIN\0" + 9-char title + "\0" + "x.xx\0", then the program */

enum { BUILD_INTACT, BUILD_UNSEALED, BUILD_DAMAGED };   /* unsealed: whole, but from before 2.15 */
typedef struct build {
  int version;        /* 215 for 2.15 */
  int state;
  char digest[65];    /* its seal, which is its identity; "" without one */
} build_t;

int  version_value(const char *v);   /* "1.23" -> 123, or -1 */
int  my_version(void);
const char *build_self(void);        /* this copy's own digest */

/* Each 0 when it is a program of ps5-theme (*b says which, and in what state), or -1. */
int  build_read(uint8_t *buf, size_t n, build_t *b);   /* in memory (written to while it is read, and put back) */
int  build_of_file(const char *path, const struct stat *st, build_t *b);   /* a .plugin or .elf, remembered; main thread only */
/* The program in a .plugin or .elf (malloc'd), always read afresh; NULL when it isn't ps5-theme's. */
uint8_t *build_load(const char *path, build_t *b, size_t *len);
int  build_is_plugin(const char *path);

const uint8_t *build_find(const uint8_t *hay, size_t n, const char *needle, size_t m);
int  build_marked(const uint8_t *buf, size_t n, const char *marker);   /* the version after "<marker>", or -1 */

#endif
