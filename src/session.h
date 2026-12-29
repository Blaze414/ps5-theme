/* session.c: how this copy's time on the console ended, noted as it goes, so that the next start can tell a normal
   end from a crash, and leaves the theme off after one. */
#ifndef PS5_THEME_SESSION_H
#define PS5_THEME_SESSION_H

#include <stddef.h>

/* At start, before the home screen's guard: 1 when theme `active` must stay off, with why in a sentence. The choice
   is then "none", the theme is kept in HELD_FILE, and the log's end is saved as a crash report. */
int  session_begins(const char *active, char *why, size_t size);
void session_closing(int closing);   /* the guard's: the system is closing the home screen, or has called it off */
void session_applying(int applying);
void session_ends(void);             /* handed over, or stopped on request */
int  session_warned(void);           /* the system has been seen saying so before it closes the home screen */

/* The theme left off and why. 0 when none is, or it has been deleted since. */
int  session_held(char *id, size_t id_size, char *why, size_t why_size);
void session_release(void);          /* a theme, or none, was chosen */

#endif
