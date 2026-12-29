#include "../../src/mounts.c"

#include "unit.h"

static mount_rec_t recs[MAX_RECORDS + 4];
static void forget(void) { nrecorded = -1; records_torn = 0; }

static void
there_and_back(void) {
  unit_fresh(); forget();
  CHECK_INT(read_mount_records(recs, MAX_RECORDS), 0);   /* no file */
  CHECK_INT(record_mount("/a", STAGE_DIR "/g1-a", "/system_ex/a"), 0);
  CHECK_INT(record_mount("/b b", STAGE_DIR "/g1-b", "/system_ex/b"), 0);
  CHECK_INT(record_mount("/a", STAGE_DIR "/g2-a", "/system_ex/a"), 0);   /* the same point twice */
  CHECK_INT(read_mount_records(recs, MAX_RECORDS), 3);
  CHECK_STR(recs[1].on, "/b b");
  CHECK_STR(recs[2].on, "/a");
  CHECK_STR(recs[2].src, STAGE_DIR "/g2-a");
  CHECK_STR(recs[2].real, "/system_ex/a");
  CHECK_INT(read_mount_records(recs, 2), 2);
  CHECK_INT(read_mount_records(recs, 0), 0);
  CHECK_INT(write_mount_records(recs, 2), 0);
  CHECK_INT(read_mount_records(recs, MAX_RECORDS), 2);
  CHECK_INT(write_mount_records(recs, 0), 0);
  CHECK(!unit_there(MOUNTS_FILE));
  CHECK_INT(write_mount_records(recs, 0), 0);            /* already gone */
}

static void
lines_of_other_kinds(void) {
  forget();
  unit_put(MOUNTS_FILE, "/old\n\n\r\n/one\tsrc\n/two\tsrc\treal\textra\r\n");
  CHECK_INT(read_mount_records(recs, MAX_RECORDS), 3);
  CHECK_STR(recs[0].on, "/old");
  CHECK_STR(recs[0].src, "");
  CHECK_STR(recs[1].real, "");
  CHECK_STR(recs[2].real, "real\textra");
  int torn;
  CHECK_INT(count_records(&torn), 3);
  CHECK_INT(torn, 0);
}

/* A last line cut short by a power loss is never a record, and the next one doesn't run on from it. */
static void
cut_short(void) {
  static const char whole[] = "/a\tsrc-a\treal-a\n/b\tsrc-b\treal-b\n";
  for(size_t n = 0; n < sizeof(whole); n++) {
    char part[sizeof(whole)];
    memcpy(part, whole, n);
    part[n] = 0;
    unit_put(MOUNTS_FILE, part);
    forget();
    int lines = 0;
    for(size_t i = 0; i < n; i++) lines += whole[i] == '\n';
    CHECK_INT(read_mount_records(recs, MAX_RECORDS), lines);
    CHECK_INT(record_mount("/new", "s", "r"), 0);
    CHECK_INT(read_mount_records(recs, MAX_RECORDS), lines + 1);
    CHECK_STR(recs[lines].on, "/new");
    CHECK_INT(records_torn, 0);
  }
}

static void
too_many_and_too_long(void) {
  unlink(MOUNTS_FILE); forget();
  for(int i = 0; i < MAX_RECORDS; i++) if(record_mount("/x", "s", "r")) { CHECK_INT(i, -1); break; }
  CHECK_INT(record_mount("/one-more", "s", "r"), -1);
  forget();
  CHECK_INT(record_mount("/one-more", "s", "r"), -1);
  CHECK_INT(read_mount_records(recs, MAX_RECORDS + 4), MAX_RECORDS);
  unlink(MOUNTS_FILE); forget();
  char longest[PATH_MAX + 900];
  memset(longest, 'p', sizeof(longest) - 1);
  longest[sizeof(longest) - 1] = 0;
  CHECK_INT(record_mount(longest, "s", "r"), -1);
  CHECK_INT(read_mount_records(recs, MAX_RECORDS), 0);
  CHECK_INT(record_mount("/fine", "s", "r"), 0);
  CHECK_INT(read_mount_records(recs, MAX_RECORDS), 1);
}

static void
disk_that_refuses(void) {
  unit_run("rm -rf " MOUNTS_FILE " && mkdir -p " MOUNTS_FILE "/x");
  forget();
  CHECK_INT(record_mount("/a", "s", "r"), -1);
  snprintf(recs[0].on, sizeof(recs[0].on), "/a");
  CHECK_INT(write_mount_records(recs, 1), -1);
  CHECK_INT(write_mount_records(recs, 0), -1);
  CHECK_INT(nrecorded, -1);
  unit_run("rm -rf " MOUNTS_FILE);
  CHECK_INT(record_mount("/a", "s", "r"), 0);   /* and it works again once it can */
}

int
main(void) {
  RUN(there_and_back);
  RUN(lines_of_other_kinds);
  RUN(cut_short);
  RUN(too_many_and_too_long);
  RUN(disk_that_refuses);
  return unit_done();
}
