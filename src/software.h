/* software.c: updates of PS5 Themes (this plugin) and its Themes App from the project's newest release on GitHub,
   as PS5SX2 does it: nothing is taken but what GitHub's own record of the release names, and each file only with
   the size and SHA-256 GitHub gives for it. */
#ifndef PS5_THEME_SOFTWARE_H
#define PS5_THEME_SOFTWARE_H

#include "http.h"

/* What it knows, as JSON (see api_software), for an app of version `app` ("1.3"; "" when not asked by the app). */
void software_status(strbuf_t *sb, const char *app);
/* Look at the newest release, in the background. With `automatic`, only when "updates" is on and the last look was
   more than a day ago. 0 when it is looking (or needn't), else -1 with `why`. */
int  software_check(int automatic, char *why, size_t whylen);
/* Download and put in place what is newer: the app first (`app` its version, "" for none: it must be open, and be
   closed once this answers), then this plugin, which then hands over to the new copy. 0 when started. */
int  software_install(const char *app, char *why, size_t whylen);
/* At start: an update of the app cut off (the console turned off) is finished, or a half-downloaded one removed. */
void software_resume(void);

#endif
