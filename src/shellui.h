/* shellui.c: the home screen's lifecycle: our overlays out of its sandbox as it exits (rest mode, a crash), and
   its successor's views covered as soon as it is found. */
#ifndef PS5_THEME_SHELLUI_H
#define PS5_THEME_SHELLUI_H

#include <stddef.h>

#include "platform.h"

#define SHELLUI_PROCESS  "SceShellUI"
#define SHELLUI_SANDBOX  "/mnt/sandbox/NPXS40087_"
#define SANDBOX_ROOT     "/mnt/sandbox"
/* Apps that start with the home screen and close with it at every rest (13.42): their sandboxes go with its. */
#define SHELLUI_COMPANIONS { SANDBOX_ROOT "/NPXS40101_", SANDBOX_ROOT "/NPXS40102_" }

void    *shellui_guard(void *arg);
void     crash_release(void);                  /* on a fatal signal: our overlays out of its sandbox */
int      sandbox_of(const char *on, char *out, size_t size);
int      sandbox_closed(const char *on);       /* in a sandbox whose app has exited: never covered */
unsigned sandbox_closings(const char *box);    /* how often the sandbox of that name closed (a new one each time) */
/* A look at the mount table, for sandboxes_reborn: what was closed and watched before it was read. */
typedef struct sandbox_look { unsigned seq, gen; int watched; } sandbox_look_t;
void     sandbox_look_begin(sandbox_look_t *look);
void     sandboxes_reborn(const plat_view_t *views, int n, int complete, const sandbox_look_t *look);
int      restart_hold(const char *on);         /* the home screen is restarting: no sandbox is touched */
int      closing_held(const char *on);         /* the system is closing the home screen: its /user views, /mnt/rnps held */
int      shellui_box_unwatched(const char *on);/* a home screen sandbox other than the watched one's */
int      shellui_found(void);                  /* its process has been found at least once */
int  shellui_young(void);         /* the watched home screen was there before this copy, soon after boot */
int  shellui_starting(void);      /* the watched home screen is just starting */
int      shellui_looked(void);                 /* the guard's first look is done */
int      shellui_hunting(void);                /* it exited moments ago: the next one is looked for often */
int      shellui_records_stale(void);          /* overlays were taken out: tidy the records (once) */
int      shellui_replan_due(void);             /* a new home screen: cover its views now (once) */
int      shellui_replan_pending(void);
int      shellui_closing(void);                /* rest mode, a restart or turning off began: until the next home screen */
int      shellui_rest_over(void);              /* the console woke from rest mode and has settled (once per rest) */
unsigned shellui_up_exits(void);               /* home screens that closed after being up (rest mode, not a crash) */
unsigned shellui_lost(void);                   /* home screens that closed without the system's warning (crashes) */
extern int shellui_up_ms;                      /* how long counts as up (tests shorten it) */
extern int shellui_starting_ms;
extern int shellui_boot_young_ms;
extern int shellui_rest_settle_ms;             /* how long after the wake that is (tests shorten it) */
extern int shellui_left_ms;                    /* when what closed with it is looked at, after (tests shorten it) */
extern int shellui_called_off_ms;              /* the closing flag clear this long: rest called off (tests shorten it) */

#endif
