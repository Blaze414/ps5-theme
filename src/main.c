/* ps5-theme: custom home-screen themes on a jailbroken PS5 (etaHEN plugin).

   main() starts the plugin's threads (the home screen's guard, the web server, the icon styler, the tile) and then
   runs the engine: whenever the chosen theme changes it applies it (apply.c), and between applies it covers the
   views the system makes after one (watch.c). */

#include <limits.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "api.h"
#include "apply.h"
#include "autostyle.h"
#include "build.h"
#include "config.h"
#include "crash.h"
#include "diag.h"
#include "fsguard.h"
#include "handover.h"
#include "http.h"
#include "log.h"
#include "platform.h"
#include "prefs.h"
#include "running.h"
#include "session.h"
#include "shellui.h"
#include "software.h"
#include "status.h"
#include "store.h"
#include "theme.h"
#include "tile.h"
#include "update.h"
#include "watch.h"

#define POLL_SECONDS     1
#define UPDATE_CHECK_SECONDS 10
static int update_while_running;   /* (tests only: PS5THEME_TEST_UPDATE_WHILE_RUNNING) */
#define HANDOFF_ASK_SECONDS  30    /* for a newer copy this one started to ask to take over */

#define TAKEOVER_ASK_SECONDS 10    /* for the running copy's web server to answer */
#define STARTING_SECONDS     120   /* a copy younger than this that doesn't answer yet is starting, not stuck */
#define HOME_CRASHES      3              /* the home screen crashing this often within this long takes the theme down */
#define HOME_CRASH_WINDOW (24 * 60 * 60)
#define WEB_STACK_SIZE   (1024 * 1024)

#define APP_RETRY_SECONDS (30 * 60)   /* between tries of the Themes App's first install (offline, say) */

static atomic_int tile_done;
static atomic_llong tile_since;   /* when the tile's registration began; 0 before, or when there is no tile */

/* The Themes App's first install: 0 done (or not needed), 1 to try again later, -1 not this time. */
static int
first_app(void) {
  char why[200];
  int rc;
  crumb(CRUMB_TILE, "installing Themes App");
  while((rc = software_first_app(why, sizeof(why))) == 2) sleep(5);   /* (a look for updates under way) */
  return rc;
}

/* The way in from the home screen: with ShadowMountPlus, the Themes App, installed once from GitHub; without it, or
   until the app can be installed (offline, say), the Themes tile. */
static void *
tile_thread(void *arg) {
  (void)arg;
  crash_thread_init(CRUMB_TILE);
  crumb(CRUMB_TILE, "looking for ShadowMountPlus");
  int smp = tile_shadowmount(), rc = smp ? first_app() : -1;
  if(rc) {
    if(smp) log_msg("Themes App isn't installed: the Themes tile meanwhile");
    atomic_store(&tile_since, mono_seconds());
    crumb(CRUMB_TILE, "registering the home-screen tile");
    tile_install();
  }
  atomic_store(&tile_done, 1);
  while(rc > 0) {
    sleep(APP_RETRY_SECONDS);
    rc = first_app();
  }
  crumb(CRUMB_TILE, "done");
  crash_thread_exit(CRUMB_TILE);
  return NULL;
}

static int run(void);

/* Every way out of the program puts its own root and jail folders back (plat_leave): returns here, plat_exit in the
   hand-over, the stop and the signal handlers. */
int
main(void) {
  int rc = run();
  plat_leave();
  return rc;
}

static int
run(void) {
  char fw[16], active[128], current[128] = {0}, taken_down[320] = "";
  pthread_t web;
  pthread_attr_t attr;

  /* Visible before anything can fail, so a silent start is impossible. */
  crash_install();
  crash_on_fatal(crash_release);
  /* (one notification when it is ready, not one now and another two seconds later; failures before then say so) */
  plat_klog("[ps5-theme] " PLUGIN_VERSION " starting\n");

  /* Privileges first: until then the process may only see a sandbox. */
  crumb(CRUMB_MAIN, "raising privileges");
  if(plat_init()) {
    plat_notify("ps5-theme: could not get privileges. Is the console jailbroken?");
    plat_klog("[ps5-theme] could not raise privileges\n");
    return 1;
  }
  if(fs_guard_init()) {
    plat_notify("ps5-theme: cannot create " BASE_DIR);
    plat_klog("[ps5-theme] cannot create " BASE_DIR "\n");
    return 1;
  }
  log_init();
  crash_ready();
  {   /* the icon of its notifications, beside the text as etaHEN's own (TOAST_ICON) */
    extern const char web_icon[], web_icon_end[];
    size_t len = (size_t)(web_icon_end - web_icon);
    uint32_t have = 0;
    uint64_t size = 0;
    if(fs_crc32_file(TOAST_ICON, &have, &size) || size != len || have != crc32_update(0, web_icon, len)) {
      fs_write_file(TOAST_ICON, web_icon, len);
    }
  }
  fw_string(fw, sizeof(fw));
  log_msg("ps5-theme %s starting, pid %d, firmware %s", PLUGIN_VERSION, getpid(), fw);
  int borrowed = plat_root_borrowed();
  if(borrowed > 0) log_msg("its own root folder is kept, and put back when this copy exits");
  else if(!borrowed) log_msg("its root folder was the console's already when it started (the loader's); nothing to put back when it exits");
  else log_err("its own root folder couldn't be read, so it can't be put back when this copy exits; restart the console after a few updates or stops");
  log_sync();
int starting_s = STARTING_SECONDS;
#ifdef TEST_HOOKS
  /* Shorter crash-loop windows ("fast,slow" seconds, and how long a home
     screen is up for its exit to count as rest mode), so the tests needn't
     wait minutes. */
  const char *windows = getenv("PS5THEME_TEST_CRASH_WINDOWS");
  int fast_s = -1, slow_s = -1, up_s = -1, left_s = -1;
  if(windows) sscanf(windows, "%d,%d,%d,%d", &fast_s, &slow_s, &up_s, &left_s);
  if(fast_s > 0 && slow_s > 0) watch_set_windows(fast_s, slow_s);
  if(up_s >= 0) shellui_up_ms = up_s * 1000;
  const char *home_ms = getenv("PS5THEME_TEST_HOME_STARTING_MS");   /* (the rig's home screen counts as starting this long) */
  if(home_ms) shellui_starting_ms = atoi(home_ms);
  const char *young = getenv("PS5THEME_TEST_BOOT_YOUNG_MS");   /* (how long after boot a home screen found at start counts as starting) */
  if(young) shellui_boot_young_ms = atoi(young);
  const char *grace = getenv("PS5THEME_TEST_UPLOAD_GRACE");   /* (seconds an upload gets before its speed counts) */
  if(grace) upload_grace_s = atoi(grace);
  const char *settle = getenv("PS5THEME_TEST_REST_SETTLE_MS");   /* (how long after a wake a newer copy is started) */
  if(settle) shellui_rest_settle_ms = atoi(settle);
  const char *again = getenv("PS5THEME_TEST_UPDATE_WHILE_RUNNING");
  update_while_running = again && *again == '1';   /* (the rig's tests of updates) */
  if(left_s > 0) shellui_left_ms = left_s * 1000;
  const char *called_off = getenv("PS5THEME_TEST_CALLED_OFF_MS");   /* (and how long before a rest counts as called off) */
  if(called_off && atoi(called_off) > 0) shellui_called_off_ms = atoi(called_off);
  const char *starting = getenv("PS5THEME_TEST_STARTING_S");          /* (and how young a silent copy is starting) */
  if(starting) starting_s = atoi(starting);
#endif

  /* One copy at a time. A newer copy takes over from an older one (an
     update); an older or equal one leaves the running copy alone. */
  if(instance_lock(0)) {
    /* Its web server may be starting, or coming back after rest mode. */
    int running = running_version(), mine = my_version();
    for(int i = 0; running < 0 && i < TAKEOVER_ASK_SECONDS; i++) {
      sleep(1);
      running = running_version();
    }
    if(running >= mine) {
      log_msg("ps5-theme %d.%02d is already running; this copy exits", running / 100, running % 100);
      return 0;
    }
    /* Not answering: stuck, or still starting (sent twice, by the Themes app and a loader, say). A newer copy is
       never replaced by this one, nor one of the same version that started less than STARTING_SECONDS ago. */
    int before = 0, locked = running < 0 ? locked_copy_version(&before) : -1;
    if(locked > mine || (locked == mine && before < starting_s)) {
      log_msg("ps5-theme %d.%02d holds the lock (started %d s before this copy) and doesn't answer yet; this copy "
              "exits", locked / 100, locked % 100, before);
      return 0;
    }
    /* From an older version: this one is on trial until it has run for a while (update.c). */
    int older = running >= 0 ? running : locked;
    if(older != mine && update_trial_begins(older)) return 0;
    if(take_over(running)) {
      update_trial_ends();
      log_err("the running copy did not hand over; this copy exits");
      notify("ps5-theme: the running copy did not hand over.\nStart ps5-theme-stop, then ps5-theme again.");
      return 1;
    }
  } else if(running_version() >= 0) {
    /* A copy from before 1.23 holds no lock and can't hand over. */
    log_err("an older copy without hand-over is running; this copy exits");
    notify("ps5-theme: an older copy is still running.\nRestart the console to finish the update.");
    return 1;
  }
  record_running();
  plat_set_name(TITLE_ID);   /* the name etaHEN knows a running plugin by */
  /* Before the home screen's guard, which keeps the note this reads, and before a crash of the last copy is said. */
  read_active(active, sizeof(active));
  int held = session_begins(active, taken_down, sizeof(taken_down));
  if(held) snprintf(current, sizeof(current), "%s", active);   /* (off even if "none" could not be written) */
  software_resume();         /* an update of the app cut off by the last copy's end */
  /* Uploads cut off by the last copy's end (a crash, a power loss): none is being received now, as only the copy
     holding the lock receives any. */
  if(fs_is_dir(INCOMING_DIR) && fs_rm_rf_under(BASE_DIR, INCOMING_DIR)) log_err("could not clear %s", INCOMING_DIR);
  snapshots_recover();

  /* ShellUI is watched from the start: overlays a previous copy left in
     its view must come out if it exits while this one starts up. */
  pthread_t guard;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 256 * 1024);
  if(pthread_create(&guard, &attr, shellui_guard, NULL)) {
    log_err("could not start watching ShellUI; games' and apps' pictures stay off");
  } else {
    pthread_detach(guard);
  }
  pthread_attr_destroy(&attr);
  crash_report_previous();

  fs_mkdirs(THEMES_DIR);
  fs_mkdirs(STAGE_DIR);
  /* What the storage check works from, so a figure that looks wrong can be seen in Activity. */
  uint64_t avail = plat_free_bytes(BASE_DIR);
  if(avail == UINT64_MAX) log_msg("storage: the free space can't be told; nothing is refused for room");
  else log_msg("storage: %llu MB free, %llu MB of it kept for the console", (unsigned long long)(avail >> 20),
               (unsigned long long)(FS_RESERVE >> 20));
  fs_mkdirs(DUMP_DIR);
  fs_mkdirs(UPDATE_DIR);

  /* 1.09's audio output choice; the plugin no longer plays audio itself. */
  if(!access(BASE_DIR "/audio-route", F_OK)) fs_unlink(BASE_DIR "/audio-route");
  /* 1.42 to 1.52's choice of where games' pictures go: there is one way now. */
  if(!access(BASE_DIR "/title-placement", F_OK)) fs_unlink(BASE_DIR "/title-placement");

  /* Overlays from a previous copy (an update, or plugin Stop, which is a hard
     kill) are kept when they are complete and for the selected theme;
     otherwise they are taken down and the theme is applied again. */
  char listing[PATH_MAX];
  asset_listing_path(listing, sizeof(listing));
  read_active(active, sizeof(active));
  int adopted = !held && strcmp(active, "none") && !access(listing, F_OK) && !adopt_live(active);
  if(adopted) {
    char title[128];
    theme_title(active, title, sizeof(title));
    status_adopted(active);
    snprintf(current, sizeof(current), "%s", active);
    set_result("%s is applied (kept through the plugin's restart).", title);
  } else {
    apply_after_reboot();
  }
  dump_mount_table();

  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, WEB_STACK_SIZE);
  if(pthread_create(&web, &attr, web_server_thread, NULL)) {
    log_err("could not start the web server");
  } else {
    pthread_detach(web);
  }
  pthread_attr_destroy(&attr);

  /* Stock listing for the editor; runs before any theme is mounted. */
  dump_assets_once();
  dump_shell_files();

  /* The icon style for titles installed later: it looks every minute, and works only between applies. */
  pthread_t styler;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 256 * 1024);
  if(pthread_create(&styler, &attr, autostyle_thread, NULL)) log_err("could not start the icon styler");
  else pthread_detach(styler);
  pthread_attr_destroy(&attr);

  /* System app registration can block; keep it off the engine thread. The Themes App's first install downloads over
     TLS and unzips here: as much stack as the update worker has for the same (software.c). */
  pthread_t tile;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 512 * 1024);
  if(pthread_create(&tile, &attr, tile_thread, NULL)) {
    log_err("could not start the tile installer");
  } else {
    pthread_detach(tile);
  }
  pthread_attr_destroy(&attr);

  if(held) notify("%s\nPut it back in the manager when you're ready.", taken_down);
  int off = 0;            /* a theme taken down whose choice couldn't be written: off all the same */
  unsigned lost = 0;      /* home screens that crashed, counted so far, and when the last ones did */
  time_t lost_at[HOME_CRASHES] = {0};
  int tile_warned = 0;
  char ip[32];
  lan_address(ip, sizeof(ip));
  if(!pref_on("starts")) log_msg("ready (its notification is turned off in Settings)");
  else if(ip[0]) toast("PS5 Themes is ready", "Open Themes on the home screen, or %s:%d on a phone or computer.", ip, WEB_PORT);
  else toast("PS5 Themes is ready", "Open Themes on the home screen.");
  crumb(CRUMB_MAIN, "idle");

  /* The guard's first look decides whether games' pictures may go into
     ShellUI's view in the first apply. */
  for(int i = 0; i < 20 && !shellui_looked(); i++) usleep(100 * 1000);

  long long last_update_check = -1000000;   /* (looked at once at start) */
  int looked_for_update = 0;
  for(;;) {
    /* Not while the home screen closes: with no copy running, nothing would take ours out of it. */
    if(!shellui_closing() && handoff_due()) {
      overlays_lock();   /* for good: the guard never ends half way */
      log_msg("handing over to the new copy; the theme stays as it is");
      session_ends();
      log_sync();
      plat_exit(0);   /* the overlays stay; the lock is released with the process */
    }
    if(stop_requested() && home_screen_font()) {
      stop_declined();
      log_msg("asked to stop; this copy keeps running, as the home screen is using the theme's font (taking it out now "
              "can crash the console)");
    } else if(stop_requested()) {
      int stuck, out = release_titles(&stuck);
      log_msg("stopping on request: the theme stays; %d overlay(s) of games' and apps' pictures taken out; they go back when the home screen next starts", out);
      if(stuck) log_err("%d overlay(s) of games' and apps' pictures are in use and stay", stuck);
      overlays_lock();   /* as above */
      update_trial_ends();
      session_ends();
      log_sync();
      plat_exit(0);   /* (the stop tool, which asked, says so on the console) */
    }
    /* A newer copy found in a payload folder is started at this copy's start, or once the console has woken from
       rest mode; found at any other time, it is only told about: the console went down 2 s after a running copy
       started its successor (2026-12-26). A copy started by hand still takes over. */
    int rested = shellui_rest_over();
    if(rested) result_rested();
    if(rested || mono_seconds() - last_update_check >= UPDATE_CHECK_SECONDS) {
      int start = rested || !looked_for_update || update_while_running;
      looked_for_update = 1;
      last_update_check = mono_seconds();
      if(update_check(start)) {
        /* The newer copy asks to take over as soon as it is up. Wait for
           that instead of starting an apply (at boot, putting the theme
           back) that it would then have to wait for. */
        for(int i = 0; i < HANDOFF_ASK_SECONDS * 10 && !handoff_requested(); i++) usleep(100 * 1000);
        continue;
      }
    }
    /* Say so if the system is slow to register the tile; nothing else waits on it. */
    long long since = atomic_load(&tile_since);
    if(!tile_warned && !atomic_load(&tile_done) && since && mono_seconds() - since > 45) {
      tile_warned = 1;
      log_err("tile: registration has not finished after 45 s");
      if(ip[0]) notify("ps5-theme: the Themes tile is slow to register. The manager works now at http://%s:%d", ip, WEB_PORT);
      else notify("ps5-theme: the Themes tile is slow to register; the theme manager still works.");
    }
    int forced = status_take_request();   /* (first: the choice is written before it is asked for) */
    read_active(active, sizeof(active));
    if(forced) off = 0;
    if(off) snprintf(active, sizeof(active), "none");

    if(forced || strcmp(active, current)) {
      int theme = strcmp(active, "none") != 0;
      session_applying(theme);
      status_apply_begins(theme ? active : "", current[0] != 0);
      if(theme) {
        set_progress(0, "Starting");
        /* Say on the console what is happening: at start it shows stock until the theme is back. */
        char title[128];
        theme_title(active, title, sizeof(title));
        if(!pref_on("progress")) { /* (said only when it is done) */ }
        else if(!current[0]) notify("ps5-theme: putting '%s' back...", title);
        else if(!status_apply_quiet()) notify("ps5-theme: applying '%s'...", title);
        themes_lock();
        int rc = apply_theme(active);
        if(!rc) applied_files_record(active);
        else applied_files_forget();
        themes_unlock();
        status_apply_ends(active, !rc);
      } else {
        apply_none();
        themes_lock();
        applied_files_forget();
        themes_unlock();
        if(taken_down[0]) {
          set_result("%s", taken_down);
          taken_down[0] = 0;
        } else {
          set_result("No theme: the console's own look.");
          if(current[0]) notify("ps5-theme: stock theme restored");
        }
        status_apply_ends("", 1);
      }
      if(strcmp(active, current)) memset(lost_at, 0, sizeof(lost_at));   /* (another theme's crashes) */
      snprintf(current, sizeof(current), "%s", active);
      if(theme) session_applying(0);
      crumb(CRUMB_MAIN, "idle");
      watch_views(1);
    }
    if(shellui_records_stale()) tidy_records();
    if(shellui_replan_due()) watch_look_now();
    /* The home screen crashing now and then, too slowly for the watcher's count: by the console's clock, so rest mode
       counts between them. Before its successor's views are covered. */
    int often = 0;
    for(; lost != shellui_lost(); lost++) {
      memmove(lost_at, lost_at + 1, sizeof(lost_at) - sizeof(*lost_at));
      lost_at[HOME_CRASHES - 1] = strcmp(current, "none") ? time(NULL) : 0;
      often = lost_at[0] && lost_at[HOME_CRASHES - 1] - lost_at[0] <= HOME_CRASH_WINDOW;
    }
    if(often) {
      char title[128];
      theme_title(current, title, sizeof(title));
      memset(lost_at, 0, sizeof(lost_at));
      snprintf(taken_down, sizeof(taken_down), "%s was taken down: the home screen crashed %d times within a day with it applied.",
               title, HOME_CRASHES);
      log_err("%s", taken_down);
      notify("%s", taken_down);
      if((off = write_active("none") != 0)) log_err("could not select the stock theme; it stays off until a theme is chosen");
      continue;
    }
    if(watch_views(0)) {
      /* The console's interface keeps crashing with this theme: back to stock at once, and not again at the next
         start. */
      char title[128];
      theme_title(current, title, sizeof(title));
      snprintf(taken_down, sizeof(taken_down),
               "%s was taken down: the console's interface kept restarting with it applied (%s).", title,
               watch_crash_app());
      notify("ps5-theme: '%s' was taken down because the console's interface kept restarting with it", title);
      if((off = write_active("none") != 0)) log_err("could not select the stock theme; it stays off until a theme is chosen");
      continue;
    }
    /* Wait for the next second or a mount change: a new view to cover at
       once (ShellUI reads the home row's icons as it starts). Right after
       ShellUI exited, a few times a second: its successor's views are
       covered as soon as the guard has found its process. */
    plat_wait_events(-1, shellui_replan_pending() ? 0 : shellui_hunting() ? 20 : POLL_SECONDS * 1000);
  }
  return 0;
}
