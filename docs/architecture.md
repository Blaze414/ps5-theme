# Architecture

How the plugin and the Themes App are put together: their parts, the plugin's threads and what they share, what it
keeps on the console, and what happens when something fails. For contributors; the reasons behind each choice are in
[Design decisions](decisions.md), and the user-facing explanation in [How it works](how-it-works.md). Part of the
[PS5 Themes](../README.md#documentation) documentation.

**On this page:**

- [The parts](#the-parts)
- [Threads](#threads)
- [What it keeps on the console](#what-it-keeps-on-the-console)
- [Starting, running, handing over, stopping](#starting-running-handing-over-stopping)
- [Applying a theme](#applying-a-theme)
- [The home screen's sandbox](#the-home-screens-sandbox)
- [Locks, and the order they are taken in](#locks-and-the-order-they-are-taken-in)
- [A request through the web server](#a-request-through-the-web-server)
- [The Themes App](#the-themes-app)
- [When something fails](#when-something-fails)
- [What must always hold](#what-must-always-hold)

## The parts

```
 browser (phone, computer, the console's own)            the console
 ┌───────────────────────────────┐                        ┌───────────────────────────────────────────────┐
 │ web/ (one page)               │   HTTP, port 8095      │ ps5-theme (one process, plain C, no libraries)│
 │  the manager: library, editor │ ─────────────────────► │  web server ──► /data/ps5-theme (themes, ...) │
 │  encoders: BC7, ATRAC9, zstd, │   JSON API, uploads    │  theme engine ─► stock copies ─► stage folders │
 │  PNG; resource-file editing   │ ◄───────────────────── │       │                                       │
 └───────────────────────────────┘                        │       └─► read-only nullfs overlays on the     │
                                                          │           system's folders and its sandbox views│
 ps5-theme-stop.elf ── /api/stop (from the console only) ─►│  ShellUI guard, icon styler, tile installer   │
                                                          └───────────────────────────────────────────────┘
```

- **The manager** (`web/`) runs in the browser and does all the media work: fitting pictures, encoding BC7
  textures, zstd frames, PNG, ATRAC9 audio, and editing interface resource files. It sends finished files, each with
  its checksum. It is written as style sheets (`web/css/`) and scripts by area (`web/js/core`, `library`, `editor`,
  `convert`, `preview`, `music`, `settings`), joined into one page by the build (`tools/bundle_page.py`).
  `web/js/lib/` holds the parts with no page in them (file formats, encoders), which the tests run on their own.
- **The plugin** (`src/`) stores those files, checks each against the system file it replaces, and shows them with
  read-only overlays. It never writes the system, and never runs code in another process. Each module is a `.c` file
  and a header declaring what it offers; a module keeps its state to itself and others reach it through those
  functions only.
  - The engine, on the main thread: `main.c` starts the threads and runs the main loop; `apply.c` applies a theme
    and takes it down; `watch.c` covers the views the system makes after an apply; `status.c` keeps what the engine
    is doing for the page; `theme.c` says what a theme is and which system folders it may change; `shellui.c`
    follows the home screen's lifecycle (its process, its sandbox); `mounts.c` keeps the record of the overlays;
    `diag.c` writes down what the plugin found, for finding out why.
  - Updating, on the main thread: `build.c` says what a file of ps5-theme is and whether every byte is right;
    `handover.c` keeps one copy running and passes on to the next; `installed.c` looks after the files the console
    starts it from; `update.c` decides, from finding a newer version to trusting it.
  - The manager's side: `http.c` is the web server; `routes.c` lists every route and who may ask for it;
    `access.c` decides who may ask anything; `api_*.c` answer, one file per area; `store.c` keeps themes' folders
    and the copy Discard puts back; `upload.c` receives files.
  - Everywhere: `fsguard.c` makes every write; `prefs.c` keeps the settings that aren't a theme's; `policy.c`,
    `svg.c`, `rco.c`, `texture.c`, `atrac9.c`, `font.c`, `video.c`, `jpeg.c` and `png.c` check what arrives.
- **The stop tool** (`tools/stop/`) asks a running copy to stop and leave its theme, over the web port, or by a
  signal when that doesn't answer.
- **The Themes App** (`app/`) is a remote control on the console itself, over the same API from `127.0.0.1`: see
  [The Themes App](#the-themes-app).

Which file does what is in [Building](building.md#project-layout).

## Threads

| Thread | Started in | Does |
|---|---|---|
| main (theme engine) | `main()` | applies themes, covers new sandbox views (the watcher), takes a theme down if an app keeps crashing with it, leaves one off after the console went down with it (`session.c`), looks for updates, hands over, stops |
| web listener | `web_server_thread` (`http.c`) | accepts connections, queues them (32), answers `503 busy` when full; listens again if rest mode breaks the socket |
| web workers (8) | `start_workers` | read a request, route it, answer; uploads, settings, Save/Discard, the status |
| ShellUI guard | `shellui_guard` (`shellui.c`) | finds the home screen's process, watches it exit, takes the theme's overlays out of its sandbox at once |
| icon styler | `autostyle_thread` | notices games installed later, styles their icons and gives them the theme's one background (`gamebg.c`) once the install settles, asks for a quiet re-apply |
| tile installer | `tile_thread` | looks for ShadowMountPlus (waits up to 3 minutes when it is installed but not running); with it, installs the Themes App once (tries again every 30 minutes, offline); without it, or while the app isn't there, registers the Themes tile; then ends |

The crash handler (`src/crash.c`) runs on whichever thread faults, on its own stack, using only system calls and
static memory. Whole textures, interface files and decoded pictures (8 to 40 MB
each) are mapped and unmapped by `big_alloc` and `big_free` (`texture.c`, since 2.22), so that memory goes back to the
console at once: from `malloc` it stayed with the web worker that used it (178 MB after heavy use of the Linux test build, 11 MB with this).

## What it keeps on the console

Everything under `/data/ps5-theme/` (`BASE_DIR`), the only place the write guard (`src/fsguard.c`) allows writes,
apart from the tile's folder, the plugin's own copies in etaHEN's and Payload Manager's folders when it updates
them, and the Themes App's folder in `/data/homebrew`, for its first install and its updates.

| Path | What | Written by |
|---|---|---|
| `themes/<id>/` | a theme: `theme.ini`, `files/<system path>`, music, `choices.json`, `icon-style/`, `game-background/` (one texture per size, for every game), kept originals | web workers, styler (under the themes lock) |
| `snapshots/<id>/` | the theme as it was at its last save, for Discard | web workers |
| `incoming/` | uploads being received; emptied at each start | web workers, styler |
| `stock/<firmware>/<path>` | a verified copy of each system folder a theme touches, per firmware; `.complete/<path>.ok` marks a whole one, `.ok.fp` holds a game folder's fingerprint | main |
| `stage/g<generation>-<n>/` | the folders actually mounted: the stock copy plus the theme's files | main |
| `mounts` | one line per overlay mounted: mount point, source, system folder; appended as each goes on | main |
| `live`, `spare` | the applied theme's stage folders and their fingerprints; the previous theme's, kept to switch back | main |
| `active` | the theme chosen ("none" for the console's own look) | web workers |
| `session` | how this copy's time on the console is going, in one line: `running`, `applying`, `closing` or `stopped`, and whether the system has been seen warning before it closes the home screen (since 2.23) | main, ShellUI guard (its own lock) |
| `held` | the theme left off after a crash, and why, until you choose one | main; removed by web workers |
| `checked` | remembered results of the file checks, by each file's identity | any thread (its own lock) |
| `update/` | a newer `ps5-theme.elf` or `.plugin` to take over | you |
| `versions/<seal>.elf` | the build being updated to, or running, as it was checked | main |
| `update-trial` | the update that hasn't proved itself yet: its seal, and `sent` or `started` | main |
| `logs/` | `log.txt` (rotated at 512 KB), crash reports: the plugin's own, and the log up to the console going down | any thread (its own lock) |
| `dump/` | the mount table and asset listings, for diagnosing | main, web workers |
| `instance.lock`, `pid` | one running copy at a time, and how another program finds it | main |
| `access` | who may open the manager (`mode=paired`, `network` or `console`) | web workers |
| `devices` | the devices allowed: each key's SHA-256, when it was allowed and last used, its address, its kind | web workers (the access lock) |
| `settings` | which notifications the console shows (`starts`, `tips`, `progress`) | web workers (its own lock) |
| `icon.png` | the plugin's logo, beside its notifications | main, at start |
| `app-new/`, `app-installed` | the Themes App's first install, written before it is moved to `/data/homebrew`; the note that it was done (or found there), so it is never done again | tile installer |

Files are written whole: a temporary name of its own, synced, renamed over the old one (`fs_write_file`), both in the
folder the guard opened and checked, so nothing renamed or linked meanwhile can send the write elsewhere. Theme,
stock and stage files are only ever replaced, never changed in place, which is what lets a file's identity (inode,
size, time) stand for its content; a theme's file is staged only if it is the very file its check passed.

## Starting, running, handing over, stopping

**Start** (`main()`): privileges; the write guard; the log; take the instance lock, or, with a copy already running,
ask it to hand over if this one is newer, and exit if not; record the pid; read how the last session ended, and leave the theme off if the console went down with it (see
[After a crash](how-it-works.md#after-a-crash-of-the-console)); empty `incoming/`; put back a theme a Discard left aside; start the
ShellUI guard and let it look once; start the web server, the styler and the tile; then the main loop. The first pass
puts the chosen theme back, carrying on with a previous copy's overlays when they are all there and the same.

**The main loop**, once a second or when the mount table changes: hand over if a newer copy asked; stop if asked; look
in the update folders (once, at start); apply if the chosen theme changed or a re-apply was asked for; tidy the
overlay list after the guard took some out; cover new sandbox views; wait.

**Hand-over:** a newer copy asks over `/api/handoff` (from the console only), with its pid. The running copy finishes
what it is doing, checks that copy still exists, and exits leaving every overlay in place; the new copy takes the lock
and carries on with them. **Stop** is the same, but the home screen's games' and apps' pictures, and ours in the system apps' update folder
(`/mnt/rnps`), come out first.

**Every exit** puts the process's own root and jail folders back as its last step (`plat_leave`, since 1.94): the
privileges step points them at the console's root by writing the kernel's table, which takes no reference, and the
kernel releases what they point at as a process exits (see
[Challenges](challenges.md#a-panic-at-the-fourth-exit)). The stop tool does the same.

## Applying a theme

`apply_theme()` in `src/apply.c`, on the main thread:

1. **Targets:** every folder the theme changes files in (`collect_targets`), at most 256.
2. **Jobs:** each target, and every view of it the system has made, as a mount point (`plan_jobs`). A game's folder is
   only ever overlaid in the home screen's own view.
3. **Stock copies:** made once per firmware, then checked against the folder at each apply that finds it uncovered: a
   game's by fingerprint first, by content only when that changed; a system folder's by size and date, and only the
   files that changed are copied again.
4. **Stage folders,** while the previous theme still shows: the stock copy plus the theme's files, each checked. One
   built from the very same files as before is reused as it is.
5. **Swap:** the previous overlays come down (newest first; one still in use stays and the new one goes on top) and
   the new ones go up, each added to `mounts` as it does.
6. **Check:** every file read back through every live mount, as the home screen will see it.
7. Save `live`, say the result, and log how long each step took.

## The home screen's sandbox

The home screen (`SceShellUI`, sandbox `/mnt/sandbox/NPXS40087_<n>`) is restarted by the system at rest mode and when
it crashes. The guard and the engine follow it:

```
 looking ──found──► watching <n> ──exit──► between: overlays out of <n>, nothing into any sandbox
    ▲                                         │
    └──────────── found the next one ◄────────┘   (looked for every 10 ms for 30 s)
```

- Into the home screen's sandbox: only while its process is watched, and only the watched instance's.
- Into any app's sandbox: never between instances of the home screen; otherwise once a view has been there 2 seconds.
- Out: the guard takes everything of ours out of the home screen's sandbox the moment its process exits; the crash
  handler does the same if the plugin dies.

See [How it works](how-it-works.md#reaching-the-home-screen-through-its-sandbox-views) and
[Design decisions](decisions.md#nothing-in-a-sandbox-while-the-system-builds-it).

## Locks, and the order they are taken in

| Lock | Kind | Guards |
|---|---|---|
| `themes_mutex` (`themes_lock()`) | mutex | a theme's files and folders: every write, an apply, Save, Discard, Duplicate, the styler's placing |
| `swap_lock` | rwlock | a theme's folder being moved aside and back (Discard writes it); the status and short reads of a theme read it |
| `state_lock` | mutex | the applying/applied/progress/result fields of the status, read together (`apply_state()`), and the quiet-apply note. A theme being taken off stays `applied`, with progress, until it is off; `results` counts the outcomes, so the page notices one in the same words as the last |
| `access_lock` | mutex | who may open the manager, the allowed devices, the code being shown (`access.c`); `devices` is written while it is held, and nothing is taken inside it but the log's own lock |
| `overlay_change` (`overlays_lock()`) | mutex | the mount table between a look at it and the change made because of it (`running.c`): without it, two threads taking the same overlay out also took out the system's own view under it. Taken inside `themes_lock`; a crash waits for it a second at most |
| `walks_lock`, `checked_lock`, `queue_lock`, `log_lock`, `seen_lock`, `awaiting_lock`, `dead_lock` | mutex | one cache or queue each, held briefly, nothing taken inside |

The order: `themes_lock` before `swap_lock`. No request that only reads takes `themes_lock` (checked by walking the
call graph of every read-only route), so a reader holding `swap_lock` never waits on it. A thread that holds
`swap_lock` to read marks itself (`swap_reading`, thread-local) and never takes it again. Everything the engine keeps
(the overlay list, stage folders, the watcher's tables) is main-thread only; flags shared with other threads are
atomics. ThreadSanitizer runs the whole suite on every push.

## A request through the web server

1. The listener accepts, sets per-read timeouts (5 s receiving, 15 s sending), queues it.
2. A worker reads the request line and headers: 16 KB at most, 10 seconds in all.
3. Who is asking (`access_gate`, before anything else): an address in the private ranges, a name for the console
   that isn't an internet name, and, by default, the key of a device allowed with a code (the console itself
   always). The page itself and asking for a code are open to a device not allowed yet; nothing else is.
4. Routing (`route()`): `GET`s read; anything that changes something needs the `X-PS5-Theme` header (a page from
   another site can't send it), and `/api/handoff` and `/api/stop` must come from the console itself.
5. **Uploads:** received into `incoming/` with a running CRC32, checked against the browser's checksum, then against
   the system file (format, size, structure), then moved into the theme under the themes lock, its folders made
   there.
6. Every answer closes the connection. The page and pictures carry an `ETag` and are answered "not modified" when
   unchanged; the page is sent compressed to a browser that takes it.

## The Themes App

```
 the console
 ┌──────────────────────────────────────────┐   HTTP, 127.0.0.1:8095   ┌──────────────────────────┐
 │ Themes App (PPSA97103, C++, native)      │ ───────────────────────► │ ps5-theme (the plugin)   │
 │  screen: pages, focus, sounds, music     │  status, apply, settings,│  the same API the        │
 │  link: status every 1.5 s, apply, start  │  pictures, files, icons  │  manager uses            │
 │  preview loader: home + Control Center   │ ◄─────────────────────── │                          │
 │  picture worker, log writer              │                          └──────────────────────────┘
 └──────────────┬───────────────────────────┘
                └─ its copy of the plugin ──► payload loader, 127.0.0.1:9021 (when nothing answers)
```

A native app, built with [ps5-homebrew-ui](https://github.com/BlackBearRevived/ps5-homebrew-ui) and installed as
homebrew by [ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus), which registers
`/data/homebrew/PPSA97103/` as a tile. It has no kernel access, makes no mounts and doesn't write the system; why it
is built this way is in [Design decisions](decisions.md#a-native-app-and-only-a-remote-control).

- **Its parts** (`app/src/`): `main.cpp` runs the app (pages, controller, interface sounds, music, its one setting);
  `screen/` draws the two pages and the full-screen preview (`live.cpp` reads what the preview needs,
  `live_draw.cpp` draws it, `font_bake.cpp` makes a theme's font drawable); `themes/` talks to the plugin and reads
  what it sends: `link.cpp` (the connection, applying, starting the plugin), `plugin.cpp` (one HTTP exchange),
  `json.cpp`, `picture.cpp` (pictures and the console's Settings background), `svg.cpp` (the console's icons),
  `outline.cpp` (SST, the console's font), `home.cpp` and `sqlite.cpp` (the console's games and apps, in its order),
  `qr.cpp`, and `starter.cpp` (its copy of the plugin).
- **Its threads.** The screen's (drawing, the controller, sounds and music); the link, the only thread that asks
  the plugin for its status (every 1.5 s, every 0.4 s while a theme is being applied) or applies; the preview's
  loader, started when the preview opens; the kit's picture worker; and one thread that writes the log, as a line
  costs the console about 170 ms and the screen never waits for one.
- **Its limits.** Every request has a timeout and a size cap (10 s for the preview's reads, pictures at most
  12 MiB). Pictures on the GPU have a 48 MiB budget; the heap is 128 MiB (64 MiB ran out in 1.4: see
  [Challenges](challenges.md#an-app-that-ran-out-of-memory)).
- **What it calls.** `GET /api/status`, `/api/theme/preview`, `/api/theme/files`, `/api/theme/file`,
  `/api/theme/picture`, `/api/assets`, `/api/asset`, `/api/asset/picture`, `/api/app-db`, `/api/avatar`,
  `/api/ui-icon`, `/api/theme/ui-icon`, `/api/settings`, `/api/access`, `/api/storage`, `/api/log`, `/api/software`; and to change
  something, `POST /api/apply`, `/api/settings`, `/api/access`, `/api/storage/clean`, `/api/software/check` and
  `/api/software/install`, and `DELETE /api/access/devices` (a device no longer allowed). Requests from the console itself are always allowed (see
  [Who can reach the plugin](security.md#who-can-reach-the-plugin)).
- **What it keeps.** One file, `/data/ps5-themes-app/settings.bin` (the music switch). Its own update is written by
  the plugin, beside the app's files, and put in place after the app closes (see
  [Updates from GitHub](how-it-works.md#updates-from-github)).
- **What it needs.** PS5 Themes 2.01 or newer; 2.02 for the Control Center preview; 2.03 for the live preview and
  updates; 2.04 for the console's Appearance look.

## When something fails

| What | What happens |
|---|---|
| The plugin crashes | the crash handler takes the theme's overlays out of the home screen's sandbox, writes a report; the next start carries on |
| It is killed outright | overlays stay; the next start carries on with them or takes them down and applies again; its root folder can't be put back, so after a few of these, restart the console |
| Power loss | overlays go with it; the next start applies the chosen theme; a half-written record line is ignored; a Discard cut off is put right |
| The home screen keeps crashing | 3 restarts in 60 s, or 5 in 10 minutes: the theme is taken down and not put back at the next start |
| An overlay is in use | never forced; the next one goes on top; it comes off once free |
| Storage nearly full | 1 GB is always left for the console; uploads, copies and stage folders that would eat into it are refused |
| An update copied in half, or damaged | not started until whole, matching its own SHA-256 and unchanged at two looks |
| An update that crashes, or takes the console down | the installed copies stay the older version until it has run for 2 minutes; it isn't started again until its file is put there anew |
| A request that never finishes | cut off after 10 s (headers) or a read that waits 5 s |
| The console's clock jumps | waits use a clock that only goes forward |
| A theme folder too deep to walk | never walked; not deleted in part |

## What must always hold

The tests check these after every combination of actions ([Testing](testing.md)):

- Every overlay is read-only; nothing under `/system` or `/system_ex` is ever opened for writing, nor anything
  outside the plugin's folders, whatever is renamed or linked meanwhile.
- Every overlay is recorded, and every record is mounted.
- The console shows exactly the applied theme's file, or its own.
- Nothing of a theme is in a home screen's sandbox that isn't being watched, or in any sandbox while the home screen
  restarts.
- No temporary file, stage folder or upload is left behind.
- A theme's file is only ever replaced whole, never changed in place.
