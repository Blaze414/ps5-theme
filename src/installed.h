/* installed.c: the files the console starts ps5-theme (and its stop tool) from. */
#ifndef PS5_THEME_INSTALLED_H
#define PS5_THEME_INSTALLED_H

#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#include <time.h>

#include "build.h"

/* A file of ps5-theme in one of the folders. */
typedef struct found {
  char path[PATH_MAX];
  build_t build;
  off_t size;
  time_t mtime;
  time_t placed;   /* when the file was last written, renamed or put there, whatever date it carries */
} found_t;
typedef void (*build_fn)(const found_t *f, void *ctx);

void each_build_in(const char *dirpath, build_fn fn, void *ctx);   /* directly in that folder */
void each_installed_build(build_fn fn, void *ctx);
int  installed_outdated(void);                           /* how many are older than this copy, or damaged */
int  installed_refresh(const uint8_t *prog, size_t len); /* this copy's program in place of those: 1 when all are */
void installed_refresh_stop_tools(void);

#endif
