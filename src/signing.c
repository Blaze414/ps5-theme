/* Signed exports. See signing.h.

   The page works out the SHA-256 of the export's list of files (checksum.js) and the plugin signs that: the page is
   served over plain HTTP, where browsers turn their own cryptography off, and the key never has to leave the
   console. What is signed is a line naming its purpose, the signer's name and the digest, so a signature can't be
   used for anything else or under another name.

   The key is in KEY_FILE and nothing serves it. Who has the console's files (over FTP, say) has the key: then sign
   off and on again, which makes a new one. SIGNERS_FILE lists whose themes were imported here. */

#include <pthread.h>
#include <stdio.h>
#include <string.h>

#include "mbedtls/ecdsa.h"
#include "mbedtls/platform_util.h"

#include "signing.h"
#include "config.h"
#include "fsguard.h"
#include "log.h"
#include "platform.h"
#include "sha256.h"

#define KEY_FILE     BASE_DIR "/signing"     /* the private key in hex, then the name */
#define SIGNERS_FILE BASE_DIR "/signers"     /* a line each: the public key's SHA-256, a tab, the name */
#define MOST_SIGNERS 256
#define POINT 65

static pthread_mutex_t sign_lock = PTHREAD_MUTEX_INITIALIZER;

static int
rng(void *ctx, unsigned char *out, size_t n) {
  (void)ctx;
  return plat_random(out, n) ? MBEDTLS_ERR_ECP_RANDOM_FAILED : 0;
}

static void
hex(const uint8_t *d, size_t n, char *out) {
  for(size_t i = 0; i < n; i++) snprintf(out + 2 * i, 3, "%02x", d[i]);
}

/* Exactly `n` bytes of lower-case hex. */
static int
unhex(const char *s, uint8_t *out, size_t n) {
  if(strlen(s) != 2 * n || strspn(s, "0123456789abcdef") != 2 * n) return -1;
  for(size_t i = 0; i < n; i++) {
    int a = s[2 * i], b = s[2 * i + 1];
    out[i] = (uint8_t)((a <= '9' ? a - '0' : a - 'a' + 10) << 4 | (b <= '9' ? b - '0' : b - 'a' + 10));
  }
  return 0;
}

/* A name in valid UTF-8 with no control characters (nor the ones that turn the text's direction around). */
static int
name_ok(const char *s) {
  const uint8_t *p = (const uint8_t *)s;
  if(!*p || *p == ' ') return 0;
  while(*p) {
    int more = *p < 0x80 ? 0 : *p >= 0xc2 && *p < 0xe0 ? 1 : (*p & 0xf0) == 0xe0 ? 2 : *p >= 0xf0 && *p < 0xf5 ? 3 : -1;
    if(more < 0 || *p < 0x20 || *p == 0x7f) return 0;
    static const uint32_t least[4] = { 0, 0x80, 0x800, 0x10000 };   /* (written longer than it needs to be: not UTF-8) */
    uint32_t c = more ? *p & (0x3f >> more) : *p;
    uint32_t from = least[more];
    for(p++; more; more--, p++) {
      if((*p & 0xc0) != 0x80) return 0;
      c = c << 6 | (*p & 0x3f);
    }
    if(c < from || (c >= 0x80 && c < 0xa0) || (c >= 0xd800 && c < 0xe000) || c > 0x10ffff || (c >= 0x200b && c <= 0x200f) ||
       (c >= 0x2028 && c <= 0x202e) || (c >= 0x2060 && c <= 0x206f) || c == 0xfeff) return 0;
  }
  return 1;
}

static void
key_code(const uint8_t id[32], char out[SIGN_CODE]) {
  snprintf(out, SIGN_CODE, "%02X%02X-%02X%02X-%02X%02X-%02X%02X", id[0], id[1], id[2], id[3], id[4], id[5], id[6], id[7]);
}

/* What is signed, hashed. */
static void
message(const char *name, const uint8_t digest[32], uint8_t out[32]) {
  char text[64 + SIGN_NAME + 65], d[65];
  hex(digest, 32, d);
  int n = snprintf(text, sizeof(text), "PS5 Themes export 1\n%s\n%s", name, d);
  sha256(text, (size_t)n, out);
}

/* The key and its name; -1 when there is none (or the file is damaged). With sign_lock. */
static int
load(mbedtls_ecp_group *g, mbedtls_mpi *d, uint8_t point[POINT], char name[SIGN_NAME]) {
  char line[160] = "";
  uint8_t secret[32];
  mbedtls_ecp_point q;
  size_t n = 0;
  int rc = -1;
  FILE *f = fopen(KEY_FILE, "r");
  if(!f) return -1;
  setvbuf(f, NULL, _IONBF, 0);   /* (no copy of the key left in a buffer) */
  mbedtls_ecp_point_init(&q);
  if(fgets(line, sizeof(line), f)) {
    line[strcspn(line, "\n")] = 0;
    if(!unhex(line, secret, 32) && fgets(line, sizeof(line), f)) {
      line[strcspn(line, "\n")] = 0;
      if(strlen(line) < SIGN_NAME && name_ok(line) && !mbedtls_ecp_group_load(g, MBEDTLS_ECP_DP_SECP256R1) &&
         !mbedtls_mpi_read_binary(d, secret, 32) && !mbedtls_ecp_check_privkey(g, d) &&
         !mbedtls_ecp_mul(g, &q, d, &g->G, rng, NULL) &&
         !mbedtls_ecp_point_write_binary(g, &q, MBEDTLS_ECP_PF_UNCOMPRESSED, &n, point, POINT) && n == POINT) {
        snprintf(name, SIGN_NAME, "%s", line);
        rc = 0;
      }
    }
  }
  fclose(f);
  mbedtls_ecp_point_free(&q);
  mbedtls_platform_zeroize(secret, sizeof(secret));
  mbedtls_platform_zeroize(line, sizeof(line));
  return rc;
}

void
sign_status(char name[SIGN_NAME], char code[SIGN_CODE]) {
  mbedtls_ecp_group g;
  mbedtls_mpi d;
  uint8_t point[POINT], id[32];
  name[0] = code[0] = 0;
  mbedtls_ecp_group_init(&g);
  mbedtls_mpi_init(&d);
  pthread_mutex_lock(&sign_lock);
  if(!load(&g, &d, point, name)) {
    sha256(point, POINT, id);
    key_code(id, code);
  }
  pthread_mutex_unlock(&sign_lock);
  mbedtls_mpi_free(&d);
  mbedtls_ecp_group_free(&g);
}

int
sign_on(const char *name, char *why, size_t len) {
  mbedtls_ecp_group g;
  mbedtls_mpi d;
  uint8_t point[POINT], secret[32];
  char old[SIGN_NAME], text[64 + 1 + SIGN_NAME + 1];
  int rc = -1;
  if(strlen(name) >= SIGN_NAME || !name_ok(name)) {
    snprintf(why, len, "a name is 1 to %d characters of ordinary text", SIGN_NAME - 1);
    return -1;
  }
  mbedtls_ecp_group_init(&g);
  mbedtls_mpi_init(&d);
  pthread_mutex_lock(&sign_lock);
  int fresh = load(&g, &d, point, old);
  if((!fresh || (!mbedtls_ecp_group_load(&g, MBEDTLS_ECP_DP_SECP256R1) && !mbedtls_ecp_gen_privkey(&g, &d, rng, NULL))) &&
     !mbedtls_mpi_write_binary(&d, secret, 32)) {
    hex(secret, 32, text);
    int n = snprintf(text + 64, sizeof(text) - 64, "\n%s\n", name);
    rc = fs_write_file(KEY_FILE, text, 64 + (size_t)n);
    if(rc) snprintf(why, len, "could not keep the signing key");
  } else {
    snprintf(why, len, "could not make a signing key");
  }
  pthread_mutex_unlock(&sign_lock);
  mbedtls_platform_zeroize(secret, sizeof(secret));
  mbedtls_platform_zeroize(text, sizeof(text));
  mbedtls_mpi_free(&d);
  mbedtls_ecp_group_free(&g);
  if(!rc) log_msg("signing: exports are signed%s", fresh ? ", with a new key" : "");
  return rc ? -1 : 0;
}

int
sign_off(void) {
  pthread_mutex_lock(&sign_lock);
  int rc = fs_unlink(KEY_FILE);
  pthread_mutex_unlock(&sign_lock);
  if(!rc) log_msg("signing: off, the key is deleted");
  return rc;
}

int
sign_export(const char *digest, char name[SIGN_NAME], char key[SIGN_KEY], char sig[SIGN_SIG], char *why, size_t len) {
  mbedtls_ecp_group g;
  mbedtls_mpi d, r, s;
  uint8_t dg[32], point[POINT], hash[32], rs[64];
  int rc = -1;
  if(unhex(digest, dg, 32)) { snprintf(why, len, "digest must be a SHA-256"); return -1; }
  mbedtls_ecp_group_init(&g);
  mbedtls_mpi_init(&d);
  mbedtls_mpi_init(&r);
  mbedtls_mpi_init(&s);
  pthread_mutex_lock(&sign_lock);
  if(load(&g, &d, point, name)) {
    snprintf(why, len, "signing is off");
  } else {
    message(name, dg, hash);
    if(mbedtls_ecdsa_sign_det_ext(&g, &r, &s, &d, hash, 32, MBEDTLS_MD_SHA256, rng, NULL) ||
       mbedtls_mpi_write_binary(&r, rs, 32) || mbedtls_mpi_write_binary(&s, rs + 32, 32)) {
      snprintf(why, len, "could not sign the export");
    } else {
      hex(point, POINT, key);
      hex(rs, 64, sig);
      rc = 0;
    }
  }
  pthread_mutex_unlock(&sign_lock);
  mbedtls_mpi_free(&s);
  mbedtls_mpi_free(&r);
  mbedtls_mpi_free(&d);
  mbedtls_ecp_group_free(&g);
  return rc;
}

/* What is known of the signer, who is then remembered (the newest MOST_SIGNERS). With sign_lock. */
static void
remember(const uint8_t id[32], const char *name, signer_t *out) {
  static char kept[MOST_SIGNERS][64 + 1 + SIGN_NAME + 1];
  char h[65], line[200];
  int n = 0;
  hex(id, 32, h);
  FILE *f = fopen(SIGNERS_FILE, "r");
  while(f && fgets(line, sizeof(line), f)) {
    uint8_t other[32];
    line[strcspn(line, "\n")] = 0;
    if(strlen(line) < 66 || line[64] != '\t' || strlen(line + 65) >= SIGN_NAME) continue;
    line[64] = 0;
    if(unhex(line, other, 32)) continue;
    if(!strcmp(line, h)) { out->seen = 1; continue; }
    if(!strcmp(line + 65, name)) key_code(other, out->other);
    if(n == MOST_SIGNERS - 1) { memmove(kept, kept + 1, sizeof(kept[0]) * (size_t)(n - 1)); n--; }
    snprintf(kept[n++], sizeof(kept[0]), "%s\t%s", line, line + 65);
  }
  if(f) fclose(f);
  snprintf(kept[n++], sizeof(kept[0]), "%s\t%s", h, name);
  static char text[sizeof(kept) + MOST_SIGNERS];
  size_t at = 0;
  for(int i = 0; i < n; i++) at += (size_t)snprintf(text + at, sizeof(text) - at, "%s\n", kept[i]);
  if(fs_write_file(SIGNERS_FILE, text, at)) log_msg("signing: could not remember a theme's signer");
}

int
sign_check(const char *digest, const char *name, const char *key, const char *sig, signer_t *out, char *why, size_t len) {
  mbedtls_ecp_group g;
  mbedtls_ecp_point q;
  mbedtls_mpi r, s, d;
  uint8_t dg[32], point[POINT], own[POINT], rs[64], hash[32], id[32];
  char mine[SIGN_NAME];
  int rc = -1;
  memset(out, 0, sizeof(*out));
  if(unhex(digest, dg, 32) || unhex(key, point, POINT) || point[0] != 4 || unhex(sig, rs, 64) ||
     strlen(name) >= SIGN_NAME || !name_ok(name)) {
    snprintf(why, len, "the signature is damaged");
    return -1;
  }
  message(name, dg, hash);
  mbedtls_ecp_group_init(&g);
  mbedtls_ecp_point_init(&q);
  mbedtls_mpi_init(&r);
  mbedtls_mpi_init(&s);
  mbedtls_mpi_init(&d);
  if(!mbedtls_ecp_group_load(&g, MBEDTLS_ECP_DP_SECP256R1) && !mbedtls_ecp_point_read_binary(&g, &q, point, POINT) &&
     !mbedtls_ecp_check_pubkey(&g, &q) && !mbedtls_mpi_read_binary(&r, rs, 32) && !mbedtls_mpi_read_binary(&s, rs + 32, 32) &&
     !mbedtls_ecdsa_verify(&g, hash, 32, &q, &r, &s)) {
    rc = 0;
  } else {
    snprintf(why, len, "the signature doesn't match the theme");
  }
  mbedtls_ecp_group_free(&g);
  if(!rc) {
    sha256(point, POINT, id);
    key_code(id, out->code);
    mbedtls_ecp_group_init(&g);
    pthread_mutex_lock(&sign_lock);
    out->mine = !load(&g, &d, own, mine) && !memcmp(own, point, POINT);
    remember(id, name, out);
    pthread_mutex_unlock(&sign_lock);
    mbedtls_ecp_group_free(&g);
  }
  mbedtls_mpi_free(&d);
  mbedtls_mpi_free(&s);
  mbedtls_mpi_free(&r);
  mbedtls_ecp_point_free(&q);
  return rc;
}
