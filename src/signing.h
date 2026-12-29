/* signing.c: a theme's export can carry its author's signature (ECDSA, P-256), so whoever imports it can tell it
   came from the same author as one before, unchanged. It says who signed, not that the theme is harmless. */
#ifndef PS5_THEME_SIGNING_H
#define PS5_THEME_SIGNING_H

#include <stddef.h>

#define SIGN_NAME 64        /* a signer's name, with its 0 */
#define SIGN_KEY  131       /* a public key in hex: an uncompressed point */
#define SIGN_SIG  129       /* a signature in hex: r, then s */
#define SIGN_CODE 20        /* a key's short code, "1A2B-3C4D-5E6F-7081" */

/* The name exports are signed with and its key's code; both "" while signing is off. */
void sign_status(char name[SIGN_NAME], char code[SIGN_CODE]);
/* Sign from now on, as `name`: a key is made unless there is one. 0, or -1 with a reason. */
int  sign_on(const char *name, char *why, size_t len);
/* Stop, and delete the key. */
int  sign_off(void);
/* The signature of an export whose list of files has the SHA-256 `digest` (64 hex digits). */
int  sign_export(const char *digest, char name[SIGN_NAME], char key[SIGN_KEY], char sig[SIGN_SIG], char *why, size_t len);

typedef struct {
  char code[SIGN_CODE];
  int  mine;                /* signed with this console's own key */
  int  seen;                /* a theme by the same key was imported here before */
  char other[SIGN_CODE];    /* the code of another key seen here under the same name, "" if none */
} signer_t;
/* Whether `sig` is `key`'s for `digest` and `name`: 0 (and the signer is remembered), or -1 with a reason. */
int  sign_check(const char *digest, const char *name, const char *key, const char *sig, signer_t *out, char *why, size_t len);

#endif
