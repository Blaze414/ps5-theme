/* gamebg.c: one background for every game and app (a theme's game-background/). */
#ifndef PS5_THEME_GAMEBG_H
#define PS5_THEME_GAMEBG_H

#include <limits.h>
#include <stddef.h>

#define GAMEBG_DIR  "game-background"   /* in the theme's folder: <size of the console's file>.dds, one per size */
#define GAMEBG_FILE "pic0.dds"

/* A game or app that shows the theme's background, and the file it gets it from. */
typedef struct gamebg {
  char title[16], folder[64];
  char file[PATH_MAX];
} gamebg_t;

int  gamebg_on(const char *theme);   /* how many textures the theme has for it (0: off) */
/* The installed titles that get it now, up to max; `unmatched`: those the theme has no texture of the right form for. */
int  gamebg_collect(const char *theme, gamebg_t *out, int max, int *unmatched);
/* The texture headed as the console's own `stock` is, made once and kept beside it. 0 with its path in `out`. */
int  gamebg_fit(const char *base, const char *stock, char *out, size_t size);
/* The titles the applied theme has already been applied for (apply.c), so the watch never asks twice. */
void gamebg_seen_clear(void);
void gamebg_seen_add(const char *title);
void gamebg_seen_folder(const char *folder, const char *rel);   /* the same, from a record of an overlay's file */
/* Titles installed since: the theme is applied again for them. Run by the icon styler's thread at each of its looks. */
void gamebg_pass(void);

#endif
