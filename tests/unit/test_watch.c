#include "../../src/watch.c"

#include "unit.h"

static void fresh(void) { napps_seen = 0; looks = 1; crash_app[0] = 0; }
static int see(const char *box, int look, time_t now) { char on[128]; looks = (unsigned)look; snprintf(on, sizeof(on), "/mnt/sandbox/%s/vsh_asset", box); return note_view(on, now); }

static void
a_loop(void) {
  fresh();
  CHECK_INT(see("NPXS1_000", 1, 100), 0);       /* where it starts from */
  CHECK_INT(see("NPXS1_000", 2, 101), 0);       /* the same one */
  CHECK_INT(see("NPXS1_001", 3, 110), 0);
  CHECK_INT(see("NPXS1_002", 4, 120), 0);
  CHECK_INT(see("NPXS1_003", 5, 170), 1);       /* three within 60 s, the last one just */
  CHECK_STR(watch_crash_app(), "NPXS1"); CHECK_INT(crash_window, CRASH_WINDOW);
  fresh();
  see("NPXS1_000", 1, 100); see("NPXS1_001", 2, 110); see("NPXS1_002", 3, 120);
  CHECK_INT(see("NPXS1_003", 4, 171), 0);       /* 61 s */
}

static void
a_slow_loop(void) {
  fresh();
  see("A_000", 1, 0);
  for(int i = 1; i <= 4; i++) { char b[16]; snprintf(b, sizeof(b), "A_%03d", i); CHECK_INT(see(b, 1 + i, i * 150), 0); }
  CHECK_INT(see("A_005", 9, 750), 1);           /* five within 600 s */
  CHECK_INT(crash_window, CRASH_SLOW_WINDOW);
  fresh();
  see("A_000", 1, 0);
  for(int i = 1; i <= 12; i++) { char b[16]; snprintf(b, sizeof(b), "A_%03d", i); CHECK_INT(see(b, 1 + i, i * 151), 0); }
}

static void
not_a_loop(void) {
  fresh();
  for(int i = 0; i < 6; i++) { char b[16]; snprintf(b, sizeof(b), "A_%03d", i); CHECK_INT(see(b, 1, 100), 0); }   /* old ones left up, all at the first look */
  fresh();
  see("A_000", 1, 1000); see("A_001", 2, 1001); see("A_002", 3, 1002);
  CHECK_INT(see("A_003", 4, 500), 0);           /* the clock set back */
  fresh();                                      /* two apps are counted each on their own */
  see("A_000", 1, 0); see("AB_000", 1, 0); see("A_001", 2, 1); see("AB_001", 2, 1); see("A_002", 3, 2);
  CHECK_INT(see("AB_002", 3, 2), 0);
  CHECK_INT(napps_seen, 2);
}

static void
odd_names(void) {
  fresh();
  static const char *const on[] = { "", "/mnt/sandbox/", "/mnt/sandbox/_000/a", "/mnt/sandbox/A_/a", "/mnt/sandbox/A_0", "/mnt/sandbox/A/a_0/b", "/user/A_000/a", "/mnt/sandbox/AAAAAAAAAAAAAAAA_000/a" };
  for(size_t i = 0; i < sizeof(on) / sizeof(*on); i++) CHECK_INT(note_view(on[i], 1), 0);
  CHECK(napps_seen <= 1);   /* ("A/a_0/b": an app of that name at most, never past its field) */
  fresh();
  for(int i = 0; i < 200; i++) { char b[16]; snprintf(b, sizeof(b), "N%d_000", i); CHECK_INT(see(b, 1, 1), 0); }
  CHECK_INT(napps_seen, 64);
}

static void
settling(void) {
  nyoung = 0;
  CHECK_INT(view_settling("/system_ex/a", 0), 0);
  CHECK_INT(view_settling("/mnt/sandbox/NPXS40087_000/a", 0), 0);
  CHECK_INT(view_settling("/mnt/sandbox/A_000/a", 1000), 1);
  CHECK_INT(view_settling("/mnt/sandbox/A_000/a", 2999), 1);
  CHECK_INT(view_settling("/mnt/sandbox/A_000/a", 3000), 0);
  for(int i = 0; i < 100; i++) { char on[64]; snprintf(on, sizeof(on), "/mnt/sandbox/B%d_000/a", i); CHECK_INT(view_settling(on, 4000 + i), 1); }
  CHECK_INT(nyoung, 64);
}

static void
waiting_and_said(void) {
  memset(watch_refused, 0, sizeof(watch_refused));
  CHECK_INT(watch_waiting("/a", 5), 0);
  watch_refuse("/a", 5);
  CHECK_INT(watch_waiting("/a", 5), 1); CHECK_INT(watch_waiting("/a", 64), 1); CHECK_INT(watch_waiting("/a", 65), 0); CHECK_INT(watch_waiting("/b", 5), 0);
  for(int i = 0; i < 40; i++) { char on[16]; snprintf(on, sizeof(on), "/r%d", i); watch_refuse(on, 5); }
  CHECK_INT(watch_waiting("/r39", 6), 1); CHECK_INT(watch_waiting("/r24", 6), 1); CHECK_INT(watch_waiting("/r23", 6), 0);
  nwatch_said = 0;
  CHECK_INT(watch_said("/a"), 0); CHECK_INT(watch_said("/a"), 1);
  for(int i = 0; i < 100; i++) { char on[16]; snprintf(on, sizeof(on), "/s%d", i); CHECK_INT(watch_said(on), 0); }
  CHECK_INT(nwatch_said, 64);
  CHECK_INT(watch_views(1), 0); CHECK_INT(watch_views(0), 0);   /* no theme on */
  CHECK_INT(nwatch_said, 0);
}

int main(void) { unit_fresh(); RUN(a_loop); RUN(a_slow_loop); RUN(not_a_loop); RUN(odd_names); RUN(settling); RUN(waiting_and_said); return unit_done(); }
