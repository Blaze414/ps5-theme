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

/* Held while an overlay goes on or comes off, from the look at what is mounted there to the change itself. The engine
   and the ShellUI guard can want the same one out at the same moment, and an unmount goes by name: the second took
   what was under it, a view of the system's (up to 2.22). Held for good by a copy about to exit, so it never ends with
   the guard half way. */
void overlays_lock(void);
void overlays_unlock(void);
void overlays_lock_crashed(void);   /* for the crash handler: a second at most, as the thread that crashed may hold it */
/* The overlay of ours on top at `on`, tried `tries` times 200 ms apart while it is in use (the lock let go of between).
   0 out; 1 nothing of ours on top there; -1 with errno. */
int  take_out(const char *on, int tries);

#endif
