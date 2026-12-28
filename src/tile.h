/* tile.c: the Themes tile on the home screen, which opens the manager. */
#ifndef PS5_THEME_TILE_H
#define PS5_THEME_TILE_H

int tile_install(void);
/* Whether ShadowMountPlus runs, which puts /data/homebrew on the home screen (and with it the Themes App): when it is
   installed but not running yet, as at boot, it is waited for, up to three minutes. 1 or 0. */
int tile_shadowmount(void);

#endif
