#include "../../src/signing.c"

#include "unit.h"

#define D1 "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
#define D2 "1123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
static char why[200], nm[SIGN_NAME], key[SIGN_KEY], sig[SIGN_SIG], code[SIGN_CODE];

static void
names(void) {
  static const char *const good[] = { "a", "Yakuza 0", "\xc3\xa9t\xc3\xa9", "\xe6\x97\xa5", "\xf0\x9f\x98\x80", "a ", "~" };
  static const char *const bad[] = { "", " a", "a\nb", "a\tb", "\x7f", "\xff", "\x80", "\xc3", "\xc3x", "\xc0\x80", "\xc1\xbf", "\xe0\x80\x8a", "\xe0\x9f\xbf", "\xf0\x80\x80\x8a", "\xed\xa0\x80", "\xf4\x90\x80\x80", "\xf5\x80\x80\x80", "\xc2\x85", "\xe2\x80\xae" "a", "\xe2\x80\x8b", "\xef\xbb\xbf", "a\xe2\x81\xa6" };
  for(size_t i = 0; i < sizeof(good) / sizeof(*good); i++) CHECK_INT(name_ok(good[i]), 1);
  for(size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) { if(name_ok(bad[i])) printf("  %zu\n", i); CHECK_INT(name_ok(bad[i]), 0); }
  uint8_t o[2]; CHECK_INT(unhex("0aff", o, 2), 0); CHECK(o[0] == 10 && o[1] == 255); CHECK_INT(unhex("0aF0", o, 2), -1); CHECK_INT(unhex("0af", o, 2), -1); CHECK_INT(unhex("0aff0", o, 2), -1); CHECK_INT(unhex("", o, 2), -1);
}

static void
on_and_off(void) {
  signer_t s;
  unit_fresh();
  sign_status(nm, code); CHECK(!nm[0] && !code[0]);
  CHECK_INT(sign_export(D1, nm, key, sig, why, sizeof(why)), -1); CHECK_STR(why, "signing is off");
  char lng[SIGN_NAME + 1]; memset(lng, 'a', SIGN_NAME); lng[SIGN_NAME] = 0; CHECK_INT(sign_on(lng, why, sizeof(why)), -1); lng[SIGN_NAME - 1] = 0; CHECK_INT(sign_on(lng, why, sizeof(why)), 0);
  sign_status(nm, code); CHECK_STR(nm, lng); CHECK_INT(strlen(code), 19); char first[SIGN_CODE]; strcpy(first, code);
  CHECK_INT(sign_on("Me", why, sizeof(why)), 0); sign_status(nm, code); CHECK_STR(nm, "Me"); CHECK_STR(code, first);   /* another name, the same key */
  CHECK_INT(sign_export(D1, nm, key, sig, why, sizeof(why)), 0); CHECK(!strcmp(nm, "Me") && strlen(key) == 130 && strlen(sig) == 128);
  static const char *const bad[] = { "", "0", D1 "0", "X123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef" }; for(int i = 0; i < 4; i++) CHECK_INT(sign_export(bad[i], nm, key, sig, why, sizeof(why)), -1);
  sign_export(D1, nm, key, sig, why, sizeof(why));
  CHECK_INT(sign_check(D1, "Me", key, sig, &s, why, sizeof(why)), 0); CHECK(s.mine && !s.seen && !s.other[0]); CHECK_STR(s.code, first);
  CHECK_INT(sign_check(D1, "Me", key, sig, &s, why, sizeof(why)), 0); CHECK(s.seen);
  CHECK_INT(sign_check(D2, "Me", key, sig, &s, why, sizeof(why)), -1); CHECK_INT(sign_check(D1, "You", key, sig, &s, why, sizeof(why)), -1);
  for(int i = 0; i < 128; i += 9) { char c = sig[i]; sig[i] = c == '0' ? '1' : '0'; CHECK_INT(sign_check(D1, "Me", key, sig, &s, why, sizeof(why)), -1); sig[i] = c; }
  for(int i = 0; i < 130; i += 9) { char c = key[i]; key[i] = c == '0' ? '1' : '0'; CHECK_INT(sign_check(D1, "Me", key, sig, &s, why, sizeof(why)), -1); key[i] = c; }
  char z[SIGN_SIG]; memset(z, '0', 128); z[128] = 0; CHECK_INT(sign_check(D1, "Me", key, z, &s, why, sizeof(why)), -1); memset(z, 'f', 128); CHECK_INT(sign_check(D1, "Me", key, z, &s, why, sizeof(why)), -1);
  char zk[SIGN_KEY]; memset(zk, '0', 130); zk[130] = 0; zk[1] = '4'; CHECK_INT(sign_check(D1, "Me", zk, sig, &s, why, sizeof(why)), -1);
  CHECK_INT(sign_check("", "", "", "", &s, why, sizeof(why)), -1);
  char oldkey[SIGN_KEY], oldsig[SIGN_SIG]; strcpy(oldkey, key); strcpy(oldsig, sig);
  CHECK_INT(sign_off(), 0); CHECK(!unit_there(KEY_FILE)); CHECK_INT(sign_on("Me", why, sizeof(why)), 0); sign_status(nm, code); CHECK(strcmp(code, first));
  sign_export(D1, nm, key, sig, why, sizeof(why)); CHECK_INT(sign_check(D1, "Me", key, sig, &s, why, sizeof(why)), 0); CHECK_STR(s.other, first);   /* the same name with another key: said */
  CHECK_INT(sign_check(D1, "Me", oldkey, oldsig, &s, why, sizeof(why)), 0); CHECK(!s.mine);
}

static void
damaged_files(void) {
  signer_t s;
  static const char *const all[] = { "", "\n\n", D1, D1 "\n", D1 "\n\n", D1 "\n a\n", "0000000000000000000000000000000000000000000000000000000000000000\nMe\n", "ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff\nMe\n", "xyz\nMe\n" };
  for(size_t i = 0; i < sizeof(all) / sizeof(*all); i++) { unit_put(KEY_FILE, all[i]); sign_status(nm, code); CHECK(!code[0]); CHECK_INT(sign_export(D1, nm, key, sig, why, sizeof(why)), -1); }
  CHECK_INT(sign_on("Me", why, sizeof(why)), 0); sign_export(D1, nm, key, sig, why, sizeof(why));   /* a new one in its place */
  unit_run("(head -c 5000 /dev/urandom; echo; for i in $(seq 400); do printf '%064x\\tname%d\\n' $i $i; done; echo " D1 ") > " SIGNERS_FILE);
  CHECK_INT(sign_check(D1, "Me", key, sig, &s, why, sizeof(why)), 0); CHECK(!s.seen); unit_run("[ $(wc -l < " SIGNERS_FILE ") = 256 ] && tail -1 " SIGNERS_FILE " | grep -q Me && grep -q name400 " SIGNERS_FILE);
  unit_run("rm " SIGNERS_FILE " && mkdir -p " SIGNERS_FILE "/x"); CHECK_INT(sign_check(D1, "Me", key, sig, &s, why, sizeof(why)), 0);   /* can't be kept: checked all the same */
  unit_run("rm " KEY_FILE " && mkdir -p " KEY_FILE "/x"); CHECK_INT(sign_on("Me", why, sizeof(why)), -1); CHECK(why[0]); unit_run("rm -r " KEY_FILE " " SIGNERS_FILE);
}

static atomic_int bad;
static void
together(int t) {
  char n[SIGN_NAME], k[SIGN_KEY], g[SIGN_SIG], w[200], c[SIGN_CODE]; signer_t s;
  for(int i = 0; i < 6; i++) {
    if(t == 0) sign_on(i % 2 ? "One" : "Two", w, sizeof(w));
    else if(t == 1) sign_status(n, c);
    else if(!sign_export(D1, n, k, g, w, sizeof(w)) && sign_check(D1, n, k, g, &s, w, sizeof(w))) atomic_fetch_add(&bad, 1);
  }
}
static void threads(void) { sign_on("One", why, sizeof(why)); unit_threads(6, together); CHECK_INT(atomic_load(&bad), 0); }

int main(void) { unit_fresh(); RUN(names); RUN(on_and_off); RUN(damaged_files); RUN(threads); return unit_done(); }
