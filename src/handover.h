/* handover.c: one running copy at a time, and one handing over to the next. */
#ifndef PS5_THEME_HANDOVER_H
#define PS5_THEME_HANDOVER_H

#include <stddef.h>
#include <stdint.h>

int  instance_lock(int wait_ms);     /* 0 once this copy holds the lock */
void record_running(void);           /* PID_FILE, once this copy holds the lock */
int  running_version(void);          /* of the copy answering locally, or -1 */
int  loader_start(const uint8_t *prog, size_t len);   /* a program (ELF), as a new process: 0 once the loader has it all */
int  take_over(int running);         /* ask the running copy to step aside: 0 once this copy holds the lock */
int  ask_handoff(void);
void request_handoff(int pid);       /* pid of the newer copy, or 0 if it didn't say */
int  handoff_requested(void);
int  handoff_due(void);              /* asked, and the newer copy is still there */
void request_stop(void);             /* ps5-theme-stop asked (async-signal-safe) */
int  stop_requested(void);
void stop_declined(void);            /* not now (home_screen_font): asked again, it is looked at again */

#endif
