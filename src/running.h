/* running.c: finding the running copy and taking overlays out; shared with ps5-theme-stop. */
#ifndef PS5_THEME_RUNNING_H
#define PS5_THEME_RUNNING_H

#include <stddef.h>

/* In every build of ps5-theme-stop (tools/stop) as "<marker>x.xx:<title ID>": the plugin finds older installed copies by it
   and puts its own in their place (update.c). */
#define STOP_MARKER "PS5THEME-STOP-VERSION:"

int running_copy(int self);
int locked_copy_version(int *seconds_before);   /* as the copy holding the lock recorded it, or -1 */
/* One request to the copy answering on this console's web port (`out`: its reply); 0 on a 200 reply. */
int local_request(const char *method, const char *path, char *out, size_t size);
int title_mount_point(const char *on);
int font_mount_point(const char *on);   /* a sandbox view of the fonts folder */
/* A font of ours is in a home screen's sandbox, where it is in use while the home screen runs: no stop then (1: one is,
   or it can't be told). */
int home_screen_font(void);
#define STOP_DECLINED "the home screen is using the theme's font"   /* /api/stop's 409 */
int stop_mount_point(const char *on);   /* what a stop takes out: games' and apps' pictures, /mnt/rnps */
int rnps_mount_point(const char *on);   /* in /mnt/rnps or a sandbox's view of it */
/* Overlays of ours under `under` that `match`, newest view first: how many came out (*stuck: how many stayed). */
int release_overlays(const char *under, int (*match)(const char *on), char (*recorded)[1024], int nrecorded, int *stuck);
/* The same from the mount table only, looking for process `pid` to be gone meanwhile (*gone: when, ms; 0: not seen). */
int release_watching(const char *under, int (*match)(const char *on), int pid, long long *gone, int *stuck);

#endif
