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
/* The Themes App's first install, where ShadowMountPlus puts APP_HOME on the home screen: the whole folder from the
   newest release's Themes-App-<version>-install.zip, written beside and moved into place by one rename. Once: after
   it, or with the app there already, never again, so an app deleted stays deleted. Not with looking for updates
   turned off, nor while the system has it installed from elsewhere. 0 when done or not needed (the app in
   APP_FOLDER), 1 to try again later (offline, a download that failed), 2 in a few seconds (a look for updates under
   way), -1 not this time (the release has no app to install, its zip or the install was refused, looking is off, the
   app was deleted after its install, or it is installed from elsewhere). */
int  software_first_app(char *why, size_t whylen);
/* At start: an update of the app cut off (the console turned off) is finished, or a half-downloaded one removed. */
void software_resume(void);

#endif
