#include "../../src/sha256.c"

#include "unit.h"

static const char *
hexed(const void *d, size_t n) {
  static char s[65];
  uint8_t out[32];
  sha256(d, n, out);
  for(int i = 0; i < 32; i++) snprintf(s + 2 * i, 3, "%02x", out[i]);
  return s;
}

/* FIPS 180-4's own examples. */
static void
known_ones(void) {
  CHECK_STR(hexed("", 0), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK_STR(hexed("abc", 3), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK_STR(hexed("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56), "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
  char *a = malloc(1000000);
  memset(a, 'a', 1000000);
  CHECK_STR(hexed(a, 1000000), "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
  free(a);
}

/* Every length around the padding's edges, against sha256sum. */
static void
every_length(void) {
  for(size_t n = 0; n <= 200; n++) {
    uint8_t *d = malloc(n ? n : 1);   /* (exactly as long: nothing past its end is read) */
    for(size_t i = 0; i < n; i++) d[i] = (uint8_t)(i * 7 + n);
    FILE *f = fopen("/tmp/unit-sha", "w");
    if(n) fwrite(d, 1, n, f);
    fclose(f);
    char want[65] = "";
    f = popen("sha256sum /tmp/unit-sha", "r");
    if(fscanf(f, "%64s", want) != 1) want[0] = 0;
    pclose(f);
    CHECK_STR(hexed(d, n), want);
    free(d);
  }
}

int main(void) { RUN(known_ones); RUN(every_length); return unit_done(); }
