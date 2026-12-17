/* https.c: HTTPS GET for PS5 Themes' own updates (software.c), with Mbed TLS. The server's certificate is checked
   against Mozilla's list of authorities built in (assets/cacert.pem) and against its name; a redirect is followed only
   to GitHub's own hosts. */
#ifndef PS5_THEME_HTTPS_H
#define PS5_THEME_HTTPS_H

#include <stddef.h>
#include <stdint.h>

/* Called as the body comes in: the bytes so far and the whole (0 when the server didn't say). Non-zero stops it. */
typedef int (*https_progress)(void *ctx, uint64_t done, uint64_t total);

/* GET `url` (https:// on one of GitHub's hosts) into *body (malloc'd, a 0 after it; NULL for an answer that isn't
   200), at most `max` bytes. The final HTTP status, or -1 with `err` saying why in a few words. */
int https_get(const char *url, const char *accept, size_t max, char **body, size_t *len, https_progress progress,
              void *ctx, char *err, size_t errlen);

/* Whether a redirect may go to `host`. */
int https_host_ok(const char *host);

#endif
