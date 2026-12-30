# Challenges and how they were solved

The problems met while building this, and how each was solved. Part of the [PS5 Themes](../README.md#documentation) documentation.

**On this page:**

- [Writing to a read-write system partition](#writing-to-a-read-write-system-partition)
- [Overlays the home screen couldn't see](#overlays-the-home-screen-couldnt-see)
- [Stock again after rest mode](#stock-again-after-rest-mode)
- [Updating when the Toolbox is gone](#updating-when-the-toolbox-is-gone)
- [An update that didn't last](#an-update-that-didnt-last)
- [Nothing running after a restart](#nothing-running-after-a-restart)
- [The interface that wouldn't start](#the-interface-that-wouldnt-start)
- [A guard that took down every theme](#a-guard-that-took-down-every-theme)
- [Layers that piled up](#layers-that-piled-up)
- [Changing game and app icons safely](#changing-game-and-app-icons-safely)
- [PS5 game icons that stayed the same](#ps5-game-icons-that-stayed-the-same)
- [Apps that wouldn't start](#apps-that-wouldnt-start)
- [A manager that stopped answering](#a-manager-that-stopped-answering)
- [A WAV file that never finished checking](#a-wav-file-that-never-finished-checking)
- ["File name too long"](#file-name-too-long)
- [The tile on firmware without a function](#the-tile-on-firmware-without-a-function)
- [Fitting every size and format](#fitting-every-size-and-format)
- [4K textures without a texture tool](#4k-textures-without-a-texture-tool)
- [The Appearance themes' artwork](#the-appearance-themes-artwork)
- [Music no one could hear](#music-no-one-could-hear)
- [No ATRAC9 encoder](#no-atrac9-encoder)
- [The music that ticked](#the-music-that-ticked)
- [Slow encoding in some browsers](#slow-encoding-in-some-browsers)
- [Reading the system's own file while a theme is applied](#reading-the-systems-own-file-while-a-theme-is-applied)
- [Music that starts part-way through](#music-that-starts-part-way-through)
- [Interface sounds no common tool reads](#interface-sounds-no-common-tool-reads)
- [Sounds that played late](#sounds-that-played-late)
- [A beep the transition sound refused](#a-beep-the-transition-sound-refused)
- [A slow start after every reboot](#a-slow-start-after-every-reboot)
- ["It forgot my theme after a reboot"](#it-forgot-my-theme-after-a-reboot)
- [An import that lost the backgrounds](#an-import-that-lost-the-backgrounds)
- [A home screen that never came back](#a-home-screen-that-never-came-back)
- [An update copied in half](#an-update-copied-in-half)
- [A stop tool that couldn't find the plugin](#a-stop-tool-that-couldnt-find-the-plugin)
- [Ten minutes for a new game's icon](#ten-minutes-for-a-new-games-icon)
- [A theme too big to apply](#a-theme-too-big-to-apply)
- [Applies that took half a minute](#applies-that-took-half-a-minute)
- [A log that filled with one line](#a-log-that-filled-with-one-line)
- [A library that flickered](#a-library-that-flickered)
- [Changes that went to the wrong theme](#changes-that-went-to-the-wrong-theme)
- [A theme that crashed the status](#a-theme-that-crashed-the-status)
- [Discard that could empty a theme](#discard-that-could-empty-a-theme)
- [Timers that broke when the clock changed](#timers-that-broke-when-the-clock-changed)
- [A console that didn't wake (again)](#a-console-that-didnt-wake-again)
- [A check and a write that were two lookups](#a-check-and-a-write-that-were-two-lookups)
- [Failures that looked like results](#failures-that-looked-like-results)
- [Empty folders the system removed at rest mode](#empty-folders-the-system-removed-at-rest-mode)
- [The system apps' updates gone after a restart](#the-system-apps-updates-gone-after-a-restart)
- [Rests in a row taken for a crash loop](#rests-in-a-row-taken-for-a-crash-loop)
- [Views left up after every rest](#views-left-up-after-every-rest)
- [Sandbox names given again](#sandbox-names-given-again)
- [A stop tool left behind](#a-stop-tool-left-behind)
- [A panic at the fourth exit](#a-panic-at-the-fourth-exit)
- [The stop tool's own output](#the-stop-tools-own-output)
- [Other programs' mounts in closed sandboxes](#other-programs-mounts-in-closed-sandboxes)
- [The font the home screen keeps open](#the-font-the-home-screen-keeps-open)
- [An SVG check that looked for words](#an-svg-check-that-looked-for-words)
- [A manager anyone on the network could open](#a-manager-anyone-on-the-network-could-open)
- [Small things that confused people](#small-things-that-confused-people)
- [Testing without the console](#testing-without-the-console)
- [An app the console wouldn't start](#an-app-the-console-wouldnt-start)
- [An app that ran out of memory](#an-app-that-ran-out-of-memory)
- [A tile that kept its old picture](#a-tile-that-kept-its-old-picture)
- [Starting the plugin from the app](#starting-the-plugin-from-the-app)
- [A manager that stopped answering after the app started it](#a-manager-that-stopped-answering-after-the-app-started-it)
- [A preview without the console's look](#a-preview-without-the-consoles-look)
- [A shutdown as a game starts](#a-shutdown-as-a-game-starts)

## Writing to a read-write system partition

etaHEN makes `/system_ex` writable, and a theme tool that writes there can
brick a console. **Solution:** a write guard that every write must pass
(paths, symlinks and the final component all checked), and themes applied
only as read-only overlays held in memory.

## Overlays the home screen couldn't see

An overlay on the real path is correct when the path is read directly, but
ShellUI reads the system through its own sandbox views, and a mount on the
real path isn't visible through a view.
**Solution:** read the full mount table, find every view that shows a
themable folder, and overlay each one, checking every overlay afterwards.

## Stock again after rest mode

After rest mode the home screen showed stock, and etaHEN's Toolbox stopped
working too. The log showed why: two of ShellUI's apps had restarted in new
sandboxes, and their new views of the system folders had no overlays.
Re-applying fixed it, because a re-apply covers every view that exists at
that moment, but it also forced the old overlay off while those apps were
using it. **Solution:** a watcher that notices new views as soon as they
appear and covers them, with nothing taken down. `/api/mounts` returns the
live mount table, to see what the system made, and
`/api/title/where?id=<title ID>` lists where the system keeps one title's
pictures: the files named after it in the folders ShellUI can see, and the
strings in the system's databases that mention it. `/api/diag/watch?id=<title
ID>&seconds=<n>` reports which of that title's picture files, the console's
and the theme's copies, anything opens or reads in that time.

## Updating when the Toolbox is gone

After rest mode, etaHEN's Toolbox often stopped working, and it was the
only way to restart a plugin, so a new version copied to the console waited
for a full restart. Restarting the plugin also took the theme down and put it
back. **Solution:** the plugin updates itself: it notices a newer plugin
file, starts it through etaHEN's ELF loader and hands over to it, and the new
copy keeps the overlays already in place.

## An update that didn't last

A new version put in `/data/ps5-theme/update/` took over within seconds, but
only until the next start: etaHEN or PS5 Payload Manager then started the old
copy installed with them, which handed over to the new one again, and the
update folder had to keep its copy for that. Newer versions of Payload
Manager also keep imported payloads two folders down
(`payloads/local/<name>/`), where the plugin never looked. **Solution**
(1.62): once a newer copy runs, it takes the place of the older copies in
etaHEN's and Payload Manager's folders, both layouts, written beside each and
checked before it is renamed over it. Only then is the update folder emptied.
It is the one write outside the plugin's own folders, and the write guard
allows exactly that (see
[Never writing the system](how-it-works.md#never-writing-the-system)).
Confirmed on the console: Payload Manager's copy became the new build byte
for byte.

## Nothing running after a restart

After a restart, etaHEN started an older plugin while a newer one waited in
the update folder. The old copy started the newer one, but then carried on
putting the theme back, which took longer than the newer copy waited. The
newer copy gave up, and the old one then stepped aside anyway, leaving
nothing running. **Solution:** a copy that has just started a newer one
waits for it before doing anything else, the newer copy waits much longer,
and a copy steps aside only if the newer copy is still there.

## The interface that wouldn't start

The first numbered test (1.31) changed every picture in all five of the
console's interface files at once. After rest mode, ShellUI crashed each
time it started: a new sandbox every 9 seconds, ten times in 90 seconds, and
then the console gave up and stayed in rest mode until it was turned off at
the power button. Nothing was written to the system, so a restart brought
everything back. Two things in those files differed from Sony's: every PNG
had been written in full colour, while many of the console's are palette,
1-bit or greyscale pictures, and three entries declared as SVG, the app tile
placeholders, hold PNG data, which the test had replaced with SVG text.
Which of these ShellUI failed on isn't known yet. **Solution:** pictures now match the console's bit for bit apart from their
pixels, and the plugin checks that strictly; a picture's kind comes from its
bytes; the test goes one file at a time; and the plugin takes a theme down by
itself when the interface keeps restarting.

## A guard that took down every theme

The first console test of game icons (1.34) seemed to do nothing. The log
showed why: 19 seconds after the theme was applied, the plugin took it down
for an interface crash loop, and then took the next theme down the moment it
was applied. ShellUI had restarted only once. But the console keeps the
sandboxes of earlier restarts (`NPXS40087_000`, `_001` and `_002` were all
there at once), and the guard counted each of those as a fresh restart.
**Solution:** the guard takes the newest sandbox it finds when a theme is
applied as its starting point, and only newer ones count. A host test now
starts with three old sandboxes, applies a theme, and checks that a rest
mode restart is covered, that a crash loop is still caught, and that
applying again with all six sandboxes still there keeps the theme.

## Layers that piled up

The home screen keeps its interface folder open, so the plugin never pulls a
theme's overlay out from under it: it stays, and the next one goes on top.
Each switch added two layers there, a copy of the console's own files and
then the new theme; after a day of trying themes the console's mount list
showed 13 on `/system_ex/vsh_asset` (cleared at a restart). **Solution**
(1.63): the new theme goes straight on top, with the copy of the console's
files only where the new overlay doesn't go on. The first build then met a
refusal on the console: applying the same theme again reuses its unchanged
folder, which was the very folder under the overlay in use, and the
console's nullfs won't stack a folder on a view of itself ("Resource
deadlock avoided"). The fallback worked (the console's files went on top,
then the view watcher covered them again), but that made three layers. In
that case the overlay in use already shows exactly that folder, so it now
simply carries on. After a restart and four applies, the console showed one
theme layer on every folder.

## Changing game and app icons safely

Changing the icons of installed games and apps on the home screen took 20
versions (1.33 to 1.53), each tested on a PS5 with firmware 13.42. Most of
them changed something on screen, and several broke the console's ability
to start games until it was restarted. The entries below this one tell each
part in detail; this is the whole story in short.

**Where the pictures were put, and what happened.** The combination that
works is the last three rows together.

| Where the game pictures were put | Home row icons | Game Library and background | Games and apps after rest mode | Tried in |
|---|---|---|---|---|
| `/user/appmeta/<title>` in every view, with its `.dds` textures | PS4 games only | not checked | start | 1.34 to 1.36 |
| The game's installation, `/user/app/<title>/sce_sys`, on the real folder | change | change | **the themed game won't start** | 1.38 |
| The real folders only | unchanged | unchanged | other apps start; a game whose own `sce_sys` folder is overlaid doesn't (1.38) | 1.42 to 1.44 |
| `/original_user`, the system's second view of `/user` | unchanged | unchanged | start | 1.42 to 1.44 |
| The icon service's views (NPXS40102) | unchanged | unchanged | start | 1.42 to 1.44 |
| ShellUI's own view of `/user`, left in place | only after ShellUI restarts | change at once | **no game or app starts (CE-105733-9) until a restart** | 1.38 to 1.44 |
| ShellUI's own view, taken out the moment ShellUI exits | **change after rest mode** | change at once | **start** | 1.46 |
| ...plus PlayStation Network's copies, each in the format it really holds | games with PSN artwork too | change at once | start | 1.48 |
| ...taken out by a thread of the plugin's own, also in the middle of an apply | change after rest mode | change at once | start, also with rest mode during an apply | 1.53 |

**The setbacks, and what resolved each one.**

- **1.34: the theme taken down by mistake.** The crash guard counted old
  sandboxes the system keeps as app restarts. *Resolved* by counting only
  sandboxes that appear after the plugin's first look.
- **1.35 to 1.36: PS5 games' icons stayed the same**, though every view of
  their `/user/appmeta` folder was covered and their textures were written
  too. *Resolved* by a read-only lookup of every file and database string
  naming a title: the console's app database points most PS5 games at their
  installation's `sce_sys` folder.
- **1.38: the themed game wouldn't start, then no app at all.** The game
  starts from its `sce_sys` folder, and an overlay there stopped it. With the
  pictures moved out of the real folders, apps still failed (CE-105733-9),
  and stock didn't help until a restart. 1.39 and 1.40 chased other
  suspects (forced unmounts, the system apps' records), and in 1.41 game
  pictures were turned off. *Resolved* by taking the theme apart section by
  section on the console: the background alone was fine, and game pictures
  broke launching even when they were only in ShellUI's view.
- **1.42 to 1.44: four places tested one at a time.** Three were safe but
  changed nothing. ShellUI's view changed the background and the Game
  Library at once, and the home row only after ShellUI restarted, but it
  broke launching after rest mode. *Resolved* by reading the kernel log
  (`ps5-klog.elf`): at rest mode the system ends ShellUI, and its launcher
  then fails to take ShellUI's sandbox down (EBUSY) because of the overlay
  inside it.
- **1.45: the overlays were never taken out**, because the plugin couldn't
  find ShellUI's process. *Resolved* in 1.46 by reading the console's
  process records by their own size, which differs from the SDK's. That
  version changed the home row's icons after rest mode with every app still
  starting.
- **1.47: Death Stranding's pictures were refused.** Its PlayStation Network
  copies are WebP and JPEG files named `.png`. *Resolved* in 1.48 by writing
  each file in the format it really holds.
- **1.49: the manager stopped answering after rest mode**, and starting the
  plugin again couldn't replace it. *Resolved* in 1.50 and 1.51: the web
  server opens its socket again, a new copy finds the old one by the process
  ID it records and signals it to hand over, and `ps5-theme-stop.elf` stops
  it with the theme left on.
- **1.50: the stop tool did damage.** It looked for the plugin by a thread
  name the console doesn't list, took "not found" for "not running", and
  removed a running copy's overlays, leaving three without a record. The
  console had to be restarted once more. *Resolved* in 1.51: the plugin's
  lock alone says whether a copy runs, and overlays are taken out by what
  the mount table shows, not only by the records.
- **Found while tidying up for release: a gap.** The plugin watched ShellUI
  from the same loop that applies themes, so rest mode during an apply could
  leave the pictures in place. *Resolved* in 1.53 by a thread that only
  watches ShellUI, checked on the console with rest mode in the middle of an
  apply.

**Other fixes along the way (1.31 to 1.53).**

- An overlay still in use is never forced off any more: the new theme, or
  the system's own files, go on top of it, and it comes down once it's free
  (1.39). The crash guard also catches a slow restart loop: 5 restarts
  within 10 minutes.
- A sandbox the system kept from an earlier ShellUI is never covered, even
  in the moment between ShellUI exiting and its next sandbox appearing,
  when the old one briefly looks like the newest (1.49).
- A copy that starts after `ps5-theme-stop` carries on with the theme
  instead of applying it again from scratch, though old sandboxes still hold
  some of its overlays (1.52).
- Reading the mount table is safe from two threads at once: the call the
  plugin used before keeps one buffer for the whole program (1.53).
- PlayStation Network's numbered copies (`logo_00` to `logo_30`,
  `icon0_11`) count as one picture, and only installed games are listed,
  though the console keeps artwork for others too (1.48).
- WebP pictures are written in the console's own layout (a plain `VP8 `
  file without the colour profile browsers add) (1.48).
- The manager names each game picture by what it is (icon, background,
  logo), and an apply says what to do to see changes the home screen picks
  up later: rest mode for game and app icons, another app's music for the
  home music (1.53).
- `ps5-klog.elf` opens its socket again after rest mode, as the manager does.
- The parsers were fuzzed again for this release, every target clean.

**Other key findings about the console (13.42).**

- The home screen (ShellUI) reads a title's pictures by the paths in
  `/system_data/priv/mms/app.db`, through its own sandbox's view of `/user`:
  PS4 games' in `/user/appmeta/<title>`, most PS5 games' and homebrew's in
  `/user/app/<title>/sce_sys`, and some games' from PlayStation Network in
  `/user/catalog_downloader/conceptmeta/<concept>`.
- It reads the home row's icons once, as it starts; the Game Library's when
  that opens; and a game's background (`pic0`) every time its tile is
  selected. The plugin starts after ShellUI (the jailbreak runs after boot),
  so the home row needs one rest mode after a restart.
- At rest mode the system ends ShellUI, and its launcher (SceLncService)
  takes the sandbox down. An overlay inside its view of `/user` makes that
  fail and leaves the launcher stuck. Overlays in `/system_ex/vsh_asset` are
  tolerated: the system's own log shows workarounds for them.
- Forcing an overlay off while it's in use breaks the system's views on top
  of it ("Bad file descriptor"), and ShellUI then restarts about once a
  minute.
- The system keeps old sandboxes' folders, and some of their views, after
  rest mode. Their numbers (`NPXS40087_000`, `_001`, ...) only grow until a
  restart, so the newest one is the running app's.
- A game's `sce_sys` folder is part of what the console starts the game
  from: it must never be overlaid on the real folder.
- PlayStation Network's pictures are WebP and JPEG files under `.png` names,
  in numbered copies, kept per title and per concept (a game and its
  editions). The app database names the concept folder in each title's
  record; `appinfo.db` keeps the same concept in hexadecimal.
- The console's process records are larger than the SDK's, `kern.proc.all`
  doesn't exist, and every payload's process is named after the loader
  (`payload.elf`).
- Rest mode can break a payload's listening socket for good: `accept()`
  fails with error `0xA3`, as etaHEN's own servers see. The plugin's
  manager, the kernel log payload and the ELF loader all went quiet that way.

**What helped.**

- **Read-only tools in the plugin:** a lookup of every file and database
  string that names a title, a watch of which picture files any process
  opens and reads, the process list and the mount table. They found where
  the home screen reads icons from without changing anything.
- **`ps5-klog.elf`**, a small payload that serves the console's kernel log
  on TCP port 3232. It showed the launcher's failed teardown and ShellUI
  loading each background.
- **Testing on the console one change at a time**, with a restart after each
  failure, and taking a theme apart section by section to find the part
  that broke launching.
- **The plugin's own log, read over the console's FTP server**, when the
  manager couldn't be reached.
- **etaHEN's source**, for how its servers come back after rest mode.
- **A fixed set of console tests** (see [Tests on the console](testing.md#tests-on-the-console)),
  run the same way after every build.
- **The host test rig:** every failure on the console became a test, with a
  stand-in ShellUI process and sandboxes, applies held part-way, a silenced
  web server and thread names switched off as on the console. Each new test
  was also run with the fix taken out, to check that it fails then.

## PS5 game icons that stayed the same

With the guard fixed, the next test changed a PS4 game's icon but none of
the PS5 ones, although the log showed every view of their folders covered.
Listing the folders turned up an `icon0.dds` next to every `icon0.png`, so
the page learnt to write those textures too (BC7 for PS5 games, DXT1 for
PS4 ones). But a PS5 homebrew app with no texture at all hadn't changed
either, so that couldn't be the whole answer. A read-only lookup,
`/api/title/where`, then listed every file named after a title in the
folders ShellUI can see, and the lines of the system's databases that
mention it. The app database, `appinfo.db`, gives each title a
`_metadata_path`: `/user/appmeta/CUSA05070` for the PS4 game that changed,
but `/user/app/<title ID>/sce_sys` for Black Myth: Wukong, Ghost of Yōtei and
the homebrew app, a folder the plugin had never touched. **Solution:** the
pictures directly in a title's `sce_sys` folder can be themed too, and
**Change icon** writes every copy of the icon in both folders.

That build changed the icons, and the changed games then wouldn't start.
It had covered each game's real `sce_sys` folder, which the system starts
the game from. **Solution:** a title's pictures are now themed only in the
system apps' sandboxes (`/mnt/sandbox/NPXS…`), where the home screen reads
them, never on the real folders, `/original_user` or a game's own sandbox.
A copy that finds an overlay an older version left on a real folder takes
it down and applies again. The host test
gives its PS5 game an installation like Black Myth's: pictures beside
`param.json`, a license, a key file, a library in a subfolder, trophies,
and the game's package beside `sce_sys`. It checks that only the pictures
are listed and accepted, that ShellUI's sandbox shows the theme's pictures
while the real folders, `/original_user` and the game's own sandbox show the
console's, that every other file reads back unchanged and can't be written,
that an overlay left on the real folder by 1.38 is taken down, and that the
installation is byte-identical afterwards.

## Apps that wouldn't start

After 1.38, no game or app would start while Number Test was applied
(error CE-105733-9), and choosing stock didn't help until the console was
restarted. Number Test changes the interface icons, a tile background, the
system tiles' icons and game icons. With the interface icons switched off
it still happened, and the log showed where the rest had gone: the system
apps' real `appdb` folders, which hold each app's record (`param.json`)
beside its icon, the system's writable copy of them in `/mnt/rnps`, and the
sandboxes of system services other than the home screen (NPXS40000,
NPXS40094, NPXS40102). 1.40 then themed tile icons and game pictures only
inside ShellUI's sandbox: the icons stopped showing, and apps still
wouldn't start. Taking Number Test apart one section at a time on the
console found the cause: with only its background, apps started; with the
game pictures added, even only in ShellUI's sandbox, none did. The log
showed why it could matter: when the system shut down an old sandbox, it
couldn't remove a view of `/user` with one of our overlays inside it, and
new apps' sandboxes stopped being built just before `/user/home` was
mounted. **Solution:** in 1.41 games' and apps' pictures are turned off.
They're refused, a theme that has some is applied without them, nothing is
mounted in or under `/user`, and an overlay an older copy left on a game's
folder is taken down. Tile icons work as they did in 1.39. A host test
checks all of this, and fails if game folders are applied again. (1.46
brought them back safely, by taking them out of ShellUI's view the moment it
exits: see [Changing game and app icons safely](#changing-game-and-app-icons-safely).)

Along the way, 1.39 also stopped forcing off an overlay an app is still
using: every theme switch had done that to ShellUI's interface files, and
the log showed the system's own views on top of them breaking afterwards
("Bad file descriptor"), with ShellUI restarting about once a minute.
**Solution:** an overlay in use stays, with the new theme or the system's
own files on top (see [Overlays still in use](how-it-works.md#overlays-still-in-use)), and
the crash guard also catches a slower loop: 5 restarts within 10 minutes. A
host test holds a theme's picture open while switching to another theme and
then to stock: the reader keeps its file, the new theme and then the stock
picture show, the stage folder in use stays, and once the file is closed the
next switch takes every layer off. With the old forced removal put back,
that test fails. Another test restarts an app every few seconds, never 3
within the short window, and checks that the fifth restart takes the theme
down.

## A manager that stopped answering

After a few rest-mode cycles with 1.49, the manager page wouldn't open, and
starting the plugin again only said it "could not take over from the running
copy". The plugin's own log, read over the console's FTP server, showed the
running copy still at work (it took the game pictures out at the next rest
mode) but no longer answering on port 8095, even on the console itself. The
kernel log payload and the ELF loader had gone quiet at the same moment. In
etaHEN's source, its servers treat a failing `accept()` after rest mode
(error `0xA3`) as a sign to close the socket and listen again, and the
plugin's server had simply retried the broken socket every second.
**Solution:** in 1.50 the web server closes a listening socket that stops
working and opens a new one, and also tries it every 5 seconds when nothing
arrives, in case it fails silently. A new copy that gets no answer for 10
seconds signals the running one by process to step aside, so starting the
plugin again works, and `ps5-theme-stop.elf` stops it with the theme left on.

On the console, 1.50 then found nothing: both the new copy and the stop tool
looked for the plugin by its thread name, and the console's process list
didn't show it. Worse, the stop tool took "not found" for "not running" and
took the running copy's game-picture overlays out from under it, while it put
them back, and three of them ended up missing from its records. Those would
have stayed in the home screen's sandbox at the next rest mode, so the
console had to be restarted. **Solution (1.51):** each copy records its
process ID and start time when it takes the lock, and that is how it is
found; the lock alone says whether a copy runs, and the stop tool changes
nothing unless it holds the lock; and overlays are taken out by what the
mount table shows, so a missing record can't leave one behind. Host tests
break the listening socket and check that the manager comes back, silence the
web server for good and check that a new copy takes over with the theme kept
(with thread names unavailable, as on the console), run the stop tool against
a running copy, one it can't find (nothing may change) and one that was
ended, and take an overlay's record away before ShellUI exits.

## A WAV file that never finished checking

Fuzzing the parsers turned up a WAV file whose check never ended: a chunk
size near 4 GB made the step to the next chunk wrap around to zero in 32-bit
arithmetic, so the same chunk was read forever. Anyone on the network could
upload one and tie up the manager. **Solution:** the step is computed in 64
bits, a host test uploads that file, and the fuzz targets now flag any input
that takes more than 10 seconds. The measured before and after are under
[Security](security.md).

## "File name too long"

Some overlays failed with `ENAMETOOLONG`. The PS5 kernel stores a mount
point's name in an 88-byte field, and deep asset folders inside sandbox
views are longer. **Solution:** mount the nearest parent that fits, staged
with everything else in it unchanged.

## The tile on firmware without a function

The tile's registration function wasn't exported on every firmware.
**Solution:** fall back to the system's registration scan, as etaHEN's
Toolbox card does, and look every system function up at runtime so a missing
one can't stop the plugin. Loading system modules again from the plugin could
hang the dynamic linker, so the plugin only uses the libraries etaHEN's own
services already link.

## Fitting every size and format

The same icon exists in several sizes, and every system file has an exact
format. **Solution:** the browser fits one image to each size and format, and
the plugin's policy refuses anything that doesn't match the original
exactly.

## 4K textures without a texture tool

The home screen's backgrounds are 4K BC7 textures compressed with zstd, and
no browser can write either. **Solution:** a BC7 encoder in the page that
checks its own output, a zstd frame writer, and a full zstd decoder in the
plugin to verify every texture before it's used.

## The Appearance themes' artwork

With the PlayStation 2 Appearance theme selected, the Control Center has a
cloud backdrop and the clock sits in a glass capsule. Neither changed with
any theme, and the question was where they come from.

**What was observed along the way:**

1. **They looked like icons, and weren't.** The first reading of a photo of
   the two areas took them for interface icons: the search and settings
   icons, and the Control Center's row. Those are icons, but what was meant
   was the artwork behind them. How something looks on screen says little
   about where it is stored.
2. **What didn't change said the most.** The numbered test turns every
   picture in the interface's resource files into a number. On the photo of
   it, every icon, pill and badge had a number, and the capsule and the
   backdrop had none. So they are not PNG or SVG pictures in those files.
3. **Every texture already known was accounted for.** An inventory of every
   DDS texture in the folders the plugin listed found the 16 home
   backgrounds in `/system_ex/vsh_asset` (all full-screen 3840 by 2160), 14
   `.gnf` files in Sony's GPU format (particles, indicators, VR marks), the
   apps' controller and VR artwork, and the avatars, emoji and mats inside
   the interface files. None was the capsule or the panel, so they had to be
   somewhere the plugin wasn't looking.
4. **Watching what loads was blind to them.** `ps5-assetwatch` (in
   `tools/`) samples the files the home screen and the web renderer have
   mapped, twice a second for two minutes. While the Control Center, menus
   and tabs were opened it took 227 samples and saw no file appear or go
   away: the home screen had only 14 files mapped the whole time, all fonts.
   It reads its pictures and textures by loading them and closing the file,
   so a file-level tracker cannot see textures at all.

**The thought that solved it.** Every step so far had asked what the console
does: what it draws, what it loads. The turn came from a small remark: the
look was the **PlayStation 2 theme from Appearance and Sound**, one of the
console's 30th anniversary themes. If that theme can be chosen in Settings,
its artwork must already be on the console, as files, and probably named
after it. So the question became what must exist, and the search went by
name instead of by behaviour:

- The console's file lists had `30thAnniv_Settings_Preview_PS2_CC.png` and
  its siblings for each theme: the previews Settings shows of each theme's
  Control Center. Previews of the Control Center per theme meant the real
  artwork per theme existed somewhere.
- A read-only look at the console's top-level folders showed that `/system`
  has a `vsh_asset` folder of its own, beside the `/system_ex/vsh_asset` that
  holds the backgrounds and the `/preinst/vsh_asset` with the boot movie.
  Every earlier search had been aimed at the folders the plugin knew.
- In it, among the welcome pictures, were twelve textures:
  `control_center_<theme>_bottom.dds`, `control_center_<theme>_top.dds` and
  `homeui_<theme>.dds` for `ps`, `ps2`, `ps3` and `ps4`. The home screen's
  code names these paths.

Decoding them confirmed it. They start with zstd's magic although named
`.dds`; inside is BC7, 2560 by 820 for the PlayStation 2 bottom panel, 980
by 620 for its corner piece and 2560 by 800 for the artwork, with the other
themes' sizes a little different; most of each panel is clear, and the clear
pixels still carry colour. And they are plain files, so a theme can replace
them as it replaces backgrounds. **Solution:** `/system/vsh_asset` became a
themable folder, overlaid like the others, and its pieces are listed live
under **Appearance themes** with plain names.

The lesson: when watching the system can't find something, ask what has to
exist for what you see to be possible, and look for that by name. Here, the
anniversary themes being selectable at all meant their artwork had to be on
the console; that one thought replaced a search by behaviour that could not
work.

Then getting them right:

- **Byte for byte.** The files are BC7 and zstd-compressed although their
  names end in `.dds`, in three different zstd frame forms on 13.42.
  **Solution:** the page copies the system file's DDS header and frame
  header, and its XXH64 checksum when it has one, and the plugin refuses a
  texture that differs from the system file in anything but its picture.
- **Applied partly, twice.** The first strict build refused every texture
  made before it, because their frame header was of the old form. The
  next build fixed that, but still said "applied partly": the plugin
  remembers each file's check result by version, and every build said 1.56,
  so the first build's refusal was handed back. **Solution:** a texture
  right in all but its frame header is written again with the system file's
  header; remembered results carry a revision of the rules too.
- **See-through edges.** About half of a panel's pixels are clear, and
  Sony's files keep colour in them (straight alpha), so edges blend without
  dark fringes. The first encoder gave fully opaque pixels an alpha of 254.
  **Solution:** BC7 mode 6 with an alpha channel, alpha weighted far above
  colour when each block's parity bits and indices are chosen, and clear
  pixels filled with the nearest visible colour before encoding, as Sony's
  are.
- **Clouds that lost their middle.** A 16:9 cloud strip, centred on the 2560
  by 820 panel, lost its lower middle clouds and met the screen's edge flat.
  **Solution:** each piece is placed against the screen's edge it meets
  (bottom, top right, top), with **Fill**, **Fill with padding**, **Fit**
  and **Stretch**.
- **The clock that disappeared.** The same cloud on the corner piece hid the
  clock: it is white, and drawn over that piece. **Solution:** **Keep the
  clock and icons clear** leaves the top 26% of the piece empty (Sony's glass
  bar spans 7% to 22% of it, its glow 35%).
- **Options that needed the picture again.** A changed placement took
  effect only when the picture was attached again. **Solution:** the theme
  keeps the original picture (sent once for all sizes, switchable to save
  space) and the page makes the texture again from it at once; a piece
  attached before that is read back from its own texture.
- **Nothing changed after applying.** The interface reads these files as
  it starts. **Solution:** the manager and a console notification say to
  use rest mode after every change to a piece.

[Appearance themes](appearance-themes.md) is the guide, and [How the
Appearance textures are made](appearance-themes.md#how-the-appearance-textures-are-made) the
details.

## Music no one could hear

The first music feature played audio from the plugin itself, and the console
kept that silent. **Solution:** replace the home screen's own music file,
`bgm_home.at9`, so the console plays the theme's music with its own player.

## No ATRAC9 encoder

Browsers have no ATRAC9 support. **Solution:** an encoder written for this
project, using the codebooks and bitstream layout from LibAtrac9 and checked
in tests against two independent decoders (LibAtrac9 and FFmpeg).

## The music that ticked

The first encoded music played as ticks on the console, although every
decoder on a computer played it perfectly.

- First, the encoder was limited to the coding features Sony's own files
  use. Still ticks.
- Then the loop was laid out like Sony's. Lower ticks, still wrong.
- Four diagnostic themes isolated the cause: Sony's own music copied
  unchanged (played), Sony's onboarding music in its place (played), the
  encoder's music with Sony's layout (silent, and the console's audio
  stuttered), and the same music with one change, the unused bytes at the end
  of each superframe set to `0x01` as in Sony's files instead of zeros
  (played).

**Solution:** the encoder pads with `0x01`, and the plugin refuses any file
padded differently from the system file. The console's decoder evidently
reads bytes that other decoders ignore.

## Slow encoding in some browsers

Encoding was about 30 times slower in some browsers, because they throttle
timers in pages that aren't in front. **Solution:** run the encoder in a Web
Worker and yield with `MessageChannel` instead of timers.

## Reading the system's own file while a theme is applied

With a theme applied, the system path shows the theme's file, so the editor
compared new music and textures with the theme instead of the system.
**Solution:** keep a checked copy of the system's files and read the stock
version from there.

## Music that starts part-way through

After applying, the home music sometimes began near the end of the song. The
console's player keeps its place: after a game it carries on, and when the
music file changes it continues from the same point in the new file. Changing
that would mean changing how the console's own software runs. **Solution:**
the editor and README say so in plain words, and the editor describes what
plays from the start of the music.

## Interface sounds no common tool reads

The interface's own sounds (moving between items, selecting, going back and
81 more, besides 23 vibration patterns for the controller) live inside its
resource file in Sony's HE-VAG, a VAG variant with 128 predictors instead of
5 and two channels side by side. FFmpeg reads these files as plain mono VAG:
the navigation sound came out garbled and twice its length (0.83 s instead
of 0.41 s). **Solution:** the manager decodes them
with vgmstream's predictor table and writes new ones with the 5 predictors
both formats share, laid out byte for byte as Sony's (all 107 on 13.42 share
one layout), and the plugin checks that layout before a sound is accepted.
See [Interface sounds, in Sony's layout](how-it-works.md#interface-sounds-in-sonys-layout).

## Sounds that played late

The first replaced interface sounds played on the console, but late. Read
back from the console, the theme's sounds (clips from a game) got loud 180 to
325 ms after a press, after a quiet stretch 20 to 38 dB down that the
trimming of silence had kept; Sony's own get loud within 5 to 35 ms.
**Solution:** a new sound starts at its hit, keeping only the 10 ms before
it, faded in, and a sound made earlier can be trimmed the same way with
**Start at the hit**. On the console the delay was gone.

## A beep the transition sound refused

Any audio file converted for the system's ATRAC9 sounds, except a simple
tone for `sfx_transition.at9`: "the console's ATRAC9 bitrate is too low for
this encoder". That file is the only one never coded above precision 6, and
with the encoder's gradients a loud, pure tone needed 7 somewhere.
**Solution** (1.62): for such a file the encoder has steeper gradients too;
every other file encodes byte for byte as before.

## A slow start after every reboot

Even with the stock copy, putting a theme back after a reboot took about 37
seconds: every apply decompressed and checked each 4K background again,
staged about 300 MB, and re-read it through each of 15 overlays. The
console's log showed why staging was slow: hard links don't work on its
`/data`, so the stage folders held copies. **Solution:** checks against the
system files are remembered for the exact pair of files; a stage folder
built from the same files is reused as it is, after a reboot too; and each
overlay is confirmed by file identity against the folder it mounts.
Applying the same theme again now takes about a second, and a theme change
reports how far the copy has got.

## "It forgot my theme after a reboot"

It hadn't. Putting the theme back took about 30 seconds (each apply copied
the 169 MB asset folder), and the manager showed "Stock" until it finished.
**Solution:** the stock copy and hard-linked staging, preparing the new
theme before swapping, an "Applying…" state with real progress, and a console
notification when the plugin puts the theme back.

## An import that lost the backgrounds

An import brought back only the music. The importer only looked in the app
folders, not the home screen's asset folder, and a manager page left open
across an update kept running the old code. **Solution:** import takes
everything under the theme's `files/` folder, the page reloads itself when
the plugin is updated, and import and export say exactly what they contain.

## A home screen that never came back

With 1.67 and a theme with its own font, the console woke from rest mode to
nothing and stayed that way. The plugin's log showed the home screen
(ShellUI) starting twice in two seconds and never running; its guard took the
theme down, but no home screen started again until the console was
restarted. The cause was a race the plugin had always won until then: it
covered a new home screen's font folder the moment the system made it, while
the system was still building that home screen's sandbox, and this time it
covered it twice, a sign it was in the system's way. Neither home screen
started, and when the system took their sandboxes down, the plugin's overlay
was still on their font folder, so it couldn't; after that, it started no
home screen at all. The same theme had woken fine an hour earlier.
**Solution (1.68):** nothing of the theme's goes into a home screen's
sandbox until its process is running and the plugin is watching it, so
everything comes out the moment it exits. For 30 seconds after one exits,
the plugin looks for the next every 10 ms, which is early enough: the font
and the game icons still show after one wake. 1.69 then went through what
else could leave something behind there: the plugin crashing (its crash
handler now takes those overlays out first), an exit the console won't
report (the plugin no longer spins waiting for it), and a mount of the
system's over one of the plugin's (only what is exactly the plugin's comes
off). See [How it works](how-it-works.md#reaching-the-home-screen-through-its-sandbox-views).

## An update copied in half

1.72 didn't take a new version put in the update folder, though the file was
there and whole. The copy tool (ps5upload) makes a file at its full size
first and fills it in afterwards; the plugin looked while it was still being
filled, read no version in it, and remembered "not a plugin" for that size
and time. **Solution (1.73):** a file changed in the last 5 seconds is never
remembered; one written lately must look the same at two checks in a row;
and a copy is started only if it is a whole program (its section table, last
in the file, is there) with the version the plugin read in it. Uploading as
`.part` and renaming it when done is the surest way, and the docs say so.
Confirmed on the console: 1.72 took 1.73 at once.

## A stop tool that couldn't find the plugin

`ps5-theme-stop` said the plugin wasn't running when it was. It found the
plugin by its process and start time, and on the console the recorded start
time was an hour off (a time-zone difference between two clocks), while the
list of threads it fell back to wasn't available. **Solution (1.73):** the
tool first asks the plugin itself, over its own web port, from the console
only (`/api/stop`); the process check is the fallback and allows for that
hour. Confirmed on the console: it stopped the plugin over the web port, and
the next copy carried on with the theme.

## Ten minutes for a new game's icon

A game installed with the icon style on got its styled icon 10 minutes after
the install finished, which looked like nothing happening. Worse, PS5SX2's
installer dated its files an hour ahead of the console's clock, so they never
looked settled, and a download in progress (`/user/download/<title>`) wasn't
watched at all. **Solution (1.73):** the styler waits 2 minutes after the
last change, timed on the plugin's own clock: it notes when a title's files
last looked different (their size and time, whatever the dates say), not how
old the dates are; and it watches the download folder too. The console says
when an install is found and when its icon is styled. Confirmed on the
console: PS5SX2 styled 15 seconds after the update, one notification.

## A theme too big to apply

With the icon style on 22 games and the 15 system tiles, Yakuza 0 changed
files in 66 folders, and the plugin applied at most 64: the apply was
refused, and as it had already taken the previous overlays down, the console
showed its own look. The message ("could not read Yakuza 0, or it touches
more than 64 folders") didn't say which. **Solution (1.75):** up to 256
folders; the limit is in the status, the manager checks a style against it
before making it, and a refusal says plainly what to do. Confirmed on the
console: 66 folders, 217 overlays, and rest mode fine.

## Applies that took half a minute

Applying the same theme again took 36 seconds. To see where, 1.77 added the
time of each step to the apply's line in the log, and the console's own log
then showed three causes, each found from the line before:

- **12 seconds waiting on overlays the home screen never lets go of.** It
  keeps its font and interface folders open while it runs. Taking an overlay
  down waited 3 seconds for it to be free, and four such waits came with
  every apply, though the new theme goes straight on top of them anyway.
  **Solution (1.77):** one try where the next theme goes on; the 3-second
  wait only where nothing replaces it. They are no longer logged as errors.
- **30 seconds reading every game's folder.** At each apply, the copy the
  plugin keeps of a game's folder was compared with the folder, file by
  file, both ways, to notice a game update. The plugin's overlays are only
  in the home screen's view, never on the folders themselves, so this ran
  for every game, every time: about 35 folders, every file read four times.
  **Solution (1.78):** each file's identity, size and time are compared with
  what they were when the copy was last found the same; the files are read
  only when one of them changed. Kept beside the copy's mark rather than in
  it, as changing the mark would have rebuilt every prepared folder once.
- **3 seconds writing the list of overlays.** Each of 217 overlays rewrote the
  whole list and waited for the disk before the next one. **Solution
  (1.79):** one line added per overlay, without the wait: the list matters
  only while the console runs, as the overlays go with a restart. A last line
  cut short by a power loss is never read as one, and the list is written
  whole again before the next line.

Confirmed on the console: 36.3 s (1.77), 5.7 s (1.78), 2.0 s (1.79), of
which 1.7 s is the switch itself, when the home screen briefly shows its own
look.

## A log that filled with one line

After a game was installed again, the system put a view of its folder on top
of the plugin's overlay. The plugin left it as it was, as it must, but said
so again every minute: about 5,800 lines a day, which pushed what mattered
out of the log. **Solution (1.77):** each view is said once per apply; it is
still looked at every minute, quietly.

## A library that flickered

During an apply the status changes every second, and the library was rebuilt
whole each time: every card, every picture, the progress bar. The bar jumped
instead of sliding, pictures flashed, and as every response was sent with
"never keep this", each rebuild fetched every picture from the console
again, while it was busy applying. **Solution (1.77):** only what changed is
drawn again: the banner's text and percentage in place, with the bar sliding
to its new width; the cards only when the themes or what is applied change.
Pictures and the page carry a version (an `ETag`), so the browser asks and
gets "not modified" in a few bytes, and the page is sent compressed (518 KB
to 151 KB). Checked in a browser against the test rig: through an apply, the
same cards, pictures and bar, the bar moving 20 % to 80 %, and no picture
fetched again.

## Changes that went to the wrong theme

Reading the page's code for this, a set of races came out, each needing an
answer from the console to arrive at the wrong moment:

- **Opening one theme, then another, quickly:** the first could finish
  loading last and be drawn under the second's address, so a change went to
  the theme not shown. Now each theme's files are kept only if it is still
  the one open, and the editor is drawn only for it.
- **Leaving the editor while a styling run went on:** each step wrote to the
  theme open at that moment, so the rest of the run went into whichever
  theme was opened next. Now another theme doesn't open while the page is
  writing into one (the library and Settings do).
- **Going back to the library as a theme opened:** the editor appeared over
  it. **Closing Mix and match while it loaded:** an error. **Closing and
  opening the Preview quickly:** it could keep the first one's font.
- **A status request that never answered** (the console went into rest mode
  as it answered) held every later one back, and the page stopped following
  the console. It now gives up after 10 seconds.

Each was then tried in a browser against the test rig, and behaves.

## A theme that crashed the status

A theme with folders nested 100 deep (put there by hand, or a broken copy)
crashed the plugin every time the manager asked for the status, which it does
every few seconds. Each level of a folder walk kept three full paths on the
stack, and a web worker has 512 KB of it. The walks were limited to 32
levels, which wasn't enough where a path can be 4 KB long; copying a theme
for Duplicate wasn't limited at all. **Solution (1.77):** every walk keeps its
paths on the heap and stops at a depth deeper than any of the console's
folders; deleting such a theme deletes nothing and says to use FTP, rather
than leaving half of it.

## Discard that could empty a theme

A test that runs everything the manager does at once, in an order fixed by a
seed (see [Testing](testing.md)), found three failures under load in 1.77:
"no such theme", "could not store the file", and a good picture refused as
unreadable. Discard puts a theme back by moving its folder aside and the
saved copy in its place, and for that moment there was no folder: a request
arriving then found nothing, and an upload being received into the theme's
folder went aside with it. **Solution (1.77):** uploads are received in a
folder of their own and moved in under the themes lock once checked; the
swap is done under a lock of its own, and whatever finds a theme missing
waits for it and looks again.

The same test, with more seeds, then found a worse one in 1.78: an upload
made the folders for its file before it was received, outside the lock. Made
while Discard had the theme aside, they took its place, so neither the saved
copy nor the edited one could go back: the theme was left empty, its files
aside. **Solution (1.78):** a theme's folders are made only under the lock,
as the file is put in place, by the manager and the icon styler alike; and a
Discard cut off between its two steps by a crash or a power loss is put
right at the next start. The test then passed 10 times in a row, 12,000
requests in all.

## Timers that broke when the clock changed

The console sets its own clock from the network after it starts. Waits timed
on that clock (the update check, the watcher's regular look, a request's
deadline, the notes during an apply) stalled or ended early when it jumped,
and the check that takes a theme down when an app keeps crashing compared
restart times by subtraction, so a jump back made old restarts look recent.
**Solution (1.77):** waits are timed on a clock that only goes forward; the
crash check keeps the console's clock, so rest mode counts between restarts,
but never counts a gap below zero.

## A console that didn't wake (again)

With 1.79, the console went into rest mode and never woke; it had to be
switched off at its power button. The plugin's log and ShadowMountPlus's
(which records the console's power states) showed it: going into rest, the
home screen exited and the plugin took its overlays out as it should; the
system built the next home screen's sandbox, with nothing of the plugin's in
it, but that home screen never started, and without it there was nothing to
wake to. What was different from every rest before: two apps that start with
the home screen (`NPXS40101` and `NPXS40102`) started twice instead of once.
The plugin had covered their views the moment the system made them, as it
always had, while the system was still building their sandboxes and the
plugin was still taking the old home screen's overlays out. 1.68 had kept the
plugin out of a home screen's sandbox until it runs; other apps' sandboxes
had no such rule, and earlier rests had won the race by timing.
**Solution (1.80):** from the moment the home screen exits until the next one
runs, nothing goes into any app's sandbox; and a view in another app's
sandbox is covered only once it has been there 2 seconds, when the system
has finished making it. The home screen's own views still go in as soon as
it runs, as it reads the game icons as it starts. Confirmed on the console:
three rests in a row, the last a minute after the second, each woke, the two
apps covered 2 to 3 seconds after they appeared.

## A check and a write that were two lookups

A review pointed out that the write guard checked one thing and wrote to
another. It resolved the deepest existing folder of a path, checked that it
was inside the plugin's folder, then opened the path again to write. Between
the two, a folder on the way could be swapped for a link to anywhere, and the
write would follow it: `O_NOFOLLOW` protects only the last part of a path.
Only something else running on the console could make that swap, but the
guard exists precisely so that nothing depends on that. A test proved the
race real: one thread swapping a folder for a link to a folder outside, four
writing through it with the guard's functions. Against the old guard, in 15
seconds, four files were made outside and a file placed there was deleted.
**Solution (1.88):** the folder is opened from the plugin's folder down, one
part at a time, never through a link, and
the write is made relative to that open folder (`openat`, `renameat`,
`unlinkat`), so there is no second lookup to fool. Deleting a folder walks it
the same way. The same gap was closed where files are read and then used: a
theme's file is staged only if it is the very file its check passed
(identity compared on the open file), and an overlay's folder is compared
with the one built after it is mounted. Against the new guard the same test
made about 280,000 writes, renames and deletes with nothing outside touched;
it runs on every push (`tests/fsguard/`).

## Failures that looked like results

The new write guard of the 1.81 to 1.84 test builds passed every test, and on
the console no new theme could be made. 1.82 said "a folder on the way is
another filesystem", 1.83 "theme.ini: not a plain file", 1.84 nothing at all.
The console's `/data` was blamed first: 1.83 stopped trusting device numbers,
and 1.84 checked at start how folders made relative to an open folder behave,
making them by name where they looked wrong. That check passed on the
console, and new themes still failed, which pointed elsewhere.

The cause was the SDK's libc. A few of its functions, among them every call
relative to an open folder (`openat`, `mkdirat`, `fstatat`, `renameat`,
`unlinkat`, `linkat`, `symlinkat`), make the system call themselves and return
whatever the kernel hands back. On a failure that is the error number, as if
it were the result, and `errno` stays as it was. `openat` of the new theme's
folder, not there yet, returned 2 ("no such file"), which reads as open file
number 2, and the guard walked on into it. Hence another filesystem (file 2's),
"not a plain file", and a folder that was never made. A computer's libc
reports failures as POSIX says, so the tests never saw it. The first test build
didn't either, because none of its calls failed. The same functions explain a
reason the log had given since 1.80: "hard links aren't available here (No
such file or directory)", which was a left-over `errno`, not the reason. A
failure taken for an open file could also close or write to another file the
plugin had open. On the console it closed the plugin's own lock, so the fix,
sent as an update, took the running copy for one too old to hand over and
needed a restart. These were test builds on one console, never released.

**Solution (1.88):** on the PS5 those calls go through the plugin's own
(`src/platform_ps5.c`), which report a failure as -1 with `errno`, as
libkernel's own do. The build disassembles the plugin and fails if anything
calls one of the SDK's (`tools/check_syscalls.py`). Run on 1.84, it names 48
such places. What 1.83 and 1.84 changed for a console that wasn't at fault
was undone: folders are made relative to the open folder again, a file's type
is checked through its open file, and a staged file's identity includes its
device. Two changes stayed because they are right either way. A folder is
deleted only when the mount table shows nothing mounted inside it (a test
mounts a folder inside a theme and tries to delete it). And a folder is
whatever opens as one, not what its type says.

## Empty folders the system removed at rest mode

Twice on 4 November the console went into rest mode and didn't come back:
the home screen closed, and no new one started. The kernel log
(`ps5-klog.elf`, started while it hung) showed the system trying to start it
every few seconds, each time failing at its first view: "Mount failed …
target=/user/bgft … error=0x80020002", no such folder. `/user/bgft` was gone,
and so was every other empty folder at the top of `/user` and in
`/user/temp`: `common`, `priv`, `sshared`, `lost+found`, `fsroot_temp` and
more. Folders with something in them were all there, and so was everything
in `/data`. A restart made the missing folders again, and the console
started normally.

The likely cause is the one 1.44 met in another form (no game or app
starting until a restart, CE-105733-9). When the home screen exits, the
system takes its sandbox down. An overlay of ours still inside one of that
sandbox's views of `/user` keeps the system from taking that view down, and
its cleanup of the sandbox's empty folders then reaches the real `/user`
through it. The last step wasn't seen directly: the log tool started after
it. Since 1.46 the plugin has taken its overlays out the moment the home
screen's process is gone, but the system starts on the sandbox at that same
moment, so it is a race. 115 overlays took up to a second, one after another,
and the two hangs came at 939 and 1,001 ms. Earlier rests had been won.

**Narrowed in 1.88:** the plugin acts as the home screen's exit begins (the
kernel marks a process that is winding down; it is checked every 10 ms),
rather than once the process is gone. It takes its overlays out four at a
time, those inside views of folders the system can write first (`/user`,
`/original_user`, `/system_ex`, `/mnt/rnps`), and takes out what was still in
use once the process is gone. (Since 1.89 they come out in the order the
system takes the views down: see [Views left up after every
rest](#views-left-up-after-every-rest).) If no home screen starts within 20 seconds, the
log says what was left behind and whether `/user/bgft` is there. A rest with
the kernel log running shows how far ahead of the system the overlays come
out; until that is measured on more consoles, the safe way into rest mode is
with **No theme**.

On 5 November, six rests in a row on the console all woke, with every empty
folder still there: the overlays were out 319 to 416 ms after the home
screen's exit began. On the one rest where the log gave the process's end,
it came at 321 ms, two milliseconds after the last of 106 overlays was out,
and one it still had open came out then. 1.88 logged the process's end
after every rest, but looked for it only once the overlays were out, so its
figure wasn't the margin. Since 1.89 the plugin looks between overlays: "ShellUI
gone 350 ms after its exit began, 30 ms after ours were out" gives the
margin, and "before ours were all out" says the system got there first.

**Seen, and moved earlier, in 1.99:** on 6 December, with the kernel log
running through a rest on 1.97, the system logged
`unmount(/mnt/sandbox/NPXS40087_000/user) failed. 0x80020010` (busy), then
about 800 lines of `rmdir(/mnt/sandbox/NPXS40087_000//user/...)` as it went
through the real `/user` folder by folder. It logs only the folders it
couldn't remove (those with something in them), so which empty ones went is
unknown. The plugin's log for that rest said "ShellUI gone 115 ms after its
exit began, before ours were all out", and so did every rest from 4 to 6
December: the home screen was gone 34 to 152 ms after its exit began, and
ours took 79 to 745 ms. What held the view up were the game icons: about 100
overlays in the home screen's views of `/user` and `/original_user`, the
games' metadata (every fake package's icon is there) and the `sce_sys` of
games and homebrew installed as folders. Every other overlay in its sandbox
is in a view the system can't write, where a view left up can't cost a
folder. No order fits about 100 unmounts into about 100 ms, so since 1.99
those come out earlier: the system sets a flag as it begins closing the home
screen (`sceSystemStateMgrIsShellUIShutdownInProgress`, which reads a kernel
event flag), before it logs the user out and unloads the home screen's
plugins. On the console's first rest with 1.99 (6 December, 14:34) that was
7 seconds before the process exited; the 100 icons came out in 123 ms, and
the kernel log had no failed unmount of `/user` and no folders removed. The
plugin looks at it every 50 ms, takes the game icons out of the home screen's
`/user` views when it is set ("the console is going into rest mode, restarting
or turning off: N overlay(s) taken out of the home screen's view of /user"), and puts
nothing back in until the home screen has exited. A rest called off puts them
back, but only once the home screen is still running 10 seconds after the
flag cleared ("rest mode was called off"): on 6 December the home screen
exited after the system had gone into rest mode, when the flag may already be
clear, and putting them back then would bring the race back. An exit that
came without the flag says so ("the system gave no warning before"), as a
crash does. The home row shows the stock icons for those seconds, under the
rest-mode screen.

## The system apps' updates gone after a restart

`/mnt/rnps` is a volume of the system's own, which it can write: the
downloaded updates of the system apps (the PlayStation Store, PlayStation
Plus, Game Base and others), which run in place of the copies built into
`/system_ex`. The theme covers both. At a restart or when turning off, the
system takes that volume down. The kernel log of 6 and 7 December caught it
failing at 4 of 5 restarts (`UnmountUfs(mnt,rnps)`, busy), each time just
after it failed to take down the views of it in three sandboxes (the home
screen's and two apps' that start with it), and our overlays were inside
those views. The one restart where it worked had no such failures. After the
restart of 7 December at 21:08 the volume came back empty, and every apply
since said "applied partly: 10 skipped", for the 10 folders of it the theme
covers. That boot wasn't in the log, so the empty volume isn't proven to
follow from the failed unmount; it is the same kind of risk as the empty
`/user` folders above, and it's treated the same way.

Since 2.00, the flag the system sets as it begins closing the home screen
(which it also sets for a restart and turning off) takes ours in `/mnt/rnps`
out too, in every sandbox's view of it and then on the volume itself, and
nothing goes back in until the next home screen runs or the rest is called
off: "... and M out of /mnt/rnps". At a restart the plugin is ended before
the home screen exits, so this is the only chance. A folder of `/mnt/rnps`
that isn't there (no update of that app downloaded, as on this console since
7 December) is no longer counted as skipped: the app runs its built-in copy,
and that is themed. The log says "not there now". Since 2.01 a stop
(`ps5-theme-stop`) takes ours in `/mnt/rnps` out too, as it does the games'
pictures: with no copy running, nothing would take them out before a
restart.

## Rests in a row taken for a crash loop

The same six rests, the last ones 30 seconds apart, ended with the theme
taken down at the fifth: "the system app NPXS40087 restarted 3 times within
60 s, as when it crashes on start". Each rest closes the home screen and
starts the next in a new sandbox, and the crash guard (see [A guard that took
down every theme](#a-guard-that-took-down-every-theme)) counts new sandboxes.
**Solution (1.88):** a home screen that was up 20 seconds or more before it
closed was in use, and rest mode only follows one that was: its restart
starts the count again. On the console 1.88 kept the theme through eight
rests, seven of them about 28 seconds apart, but the home screens were up 24
to 28 seconds: 4 seconds above the cutoff. 1.89 lowers it to 15 seconds. One crashing as it starts never gets that far: on the
console it was replaced every 9 seconds (1.31). The log says how long each
home screen was up ("; up 30 s"). A host test rests five times in 15 seconds
and keeps the theme, then has the home screen close as it starts and sees the
theme come down at the third; with the old count it fails at the third rest.
The cost: a loop in which the home screen stays up 15 seconds or more each
time is no longer caught. The one seen, once a minute (1.39), came from
overlays forced off, which the plugin no longer does.

## Views left up after every rest

The same eight rests on 1.88 left about five more views of themable folders
in the console's mount table each time. The table showed why. The system
takes a sandbox down newest view first, and a view with an overlay of ours
still in it as it gets there stays up until the console restarts. The last
views it makes are the home screen's of `/mnt/rnps`, and those of
`/system/vsh_asset` and `/system_ex/vsh_asset` in the sandboxes of
`NPXS40101` and `NPXS40102`, two apps that close and start again with the
home screen. The plugin took its overlays out newest first by when it had
made them, so its oldest, in `/mnt/rnps`, came out last, after the system
had been there; those in the two apps' sandboxes it never took out. The
views are read-only, so nothing could be written through them, but each rest
left more behind. A rest with the theme down left only each sandbox's view
of the console's data folder, which every old sandbox keeps, also of apps the
plugin never touches.

**Solution (1.89):** the overlays come out in the order the system takes the
views down, those inside the newest view first, and the two apps' with the
home screen's. Five seconds after each rest the log says whether the system
took those sandboxes down, or which of its views stayed. A host test checks
the order (`t_overlays_come_out_newest_view_first`); the console has the last
word.

## Sandbox names given again

A rest on 1.91 left the two apps that close with the home screen without the
theme until the next rest. The console names each sandbox after its app and
a number (`NPXS40101_000`), and 13.42 gives a name again once the old
sandbox is gone: after the rest both apps came back as `_000`. 1.91 kept
every sandbox that had closed, and every one with a lower number, closed for
good, so it took the new ones for old, and the look five seconds later
counted their views as left up. The home screen can do the same: its next
sandbox can take a lower number than its last, and 1.91 watched the highest.

**Solution (1.92):** the mount table, not the number, says which sandbox is
newer: it lists mounts in the order they were made. A closed name opens again
once the system has taken its old sandbox down, once a home screen watched
since runs in it, or once a view in it was made after that home screen's
first (since 1.96, the view the system makes as it builds a sandbox: see
[Other programs' mounts in closed sandboxes](#other-programs-mounts-in-closed-sandboxes)).
After a rest the log says which names were "made again under the same
name since". The crash guard counts a restart when an app runs in a different
sandbox, or its sandbox closed and came back under the same name. Older
sandboxes of these apps that the system left up close with the one that
exits, so they never pass for the newest. A host test rests with the names
given again (`t_sandbox_names_come_back`), and still sees the theme come down
when the home screen closes as it starts, three times under one name.

## A stop tool left behind

The plugin brought its own installed copies up to date, but not the stop
tool: on 2026-11-06 PS5 Payload Manager still had a `ps5-theme-stop.elf`
from 2026-10-29, from before the fix for the SDK's file calls that report a
failure as a result (see [Failures that looked like
results](#failures-that-looked-like-results)), next to 1.91. Stopping with
it and starting 1.91 again was followed by a kernel panic. The panic also
took the log's last lines, those of the stop and of the start, which the
console hadn't written to storage yet. (The stop tool wasn't the cause: see
[A panic at the fourth exit](#a-panic-at-the-fourth-exit).)

**Solution (1.93):** each build carries the stop tool of its own version and
puts it in place of an older one wherever it puts itself, so the two always
match (`t_installed_stop_tools_kept_current`). And the log is written to
storage at once when the plugin starts, stops, hands over to a new copy,
starts an update, and after each rest, so a panic can't take those lines.

## A panic at the fourth exit

1.93, with the stop tool of its own version, panicked the same way: stopped
with it, then started again. This time the log kept the stop; the next copy
never wrote its first line, which goes to storage at once, so the panic came
between the plugin's exit and the next start. Both panics came at the same
point: the fourth time the plugin or its stop tool had exited since the
console started (two updates, each ending the older copy, then a stop,
ending the plugin and then the stop tool). No start before had reached four.

To see the console's real folders, both programs point their process's root
and jail folders at the console's root as they start. The SDK does that by
writing the pointer into the kernel's table, and takes no reference on the
folder. As a process exits, the kernel releases the folders its table points
at, so each exit released the console's root twice more than it had been
taken, and the folders the process started with were never released.

**Solution (1.94):** each program keeps the folders it started with and puts
them back as the very last thing before it exits, whichever way it ends: a
return, a hand-over, a stop, a crash or a termination signal. The kernel
then releases the folders it did take, and the console's root is left as it
was. A host test checks that every way out does it, once
(`t_exits_put_the_root_back`). The log says at start whether there is
anything to put back ("its own root folder is kept"). A program ended by
SIGKILL (etaHEN's plugin Stop, or the stop tool ending a copy that didn't
stop within two minutes) can't, so after a few of those, restart the
console.

## The stop tool's own output

On 1.94, stopped with ps5-theme-stop from PS5 Payload Manager, the plugin
exited as asked, but no copy could start afterwards: each found the lock
held, and nothing answering on the web port. The kernel log showed the
stop tool's notification go out, then a signal sent to the stop tool, and
no exit for it.

A loader on port 9021 makes the connection that sent a program its
standard output, and Payload Manager closes that connection once it has
sent the program. Printing to a closed connection goes through once; the
next time raises SIGPIPE. The plugin has always ignored it; the stop tool
didn't, so its second line (after "PS5 Themes stopped") ended it while it
held the lock, and before it put its root folder back. Only a restart
freed the lock.

**Solution (1.95):** the stop tool ignores SIGPIPE, and lets go of the lock
as soon as the pictures are out, before it notifies, prints or exits. A
host test runs it with its output on a closed connection
(`t_stop_tool_output_closed`).

SIGPIPE was not the whole story. On 1.97 the kernel log showed the same
line twice, with SIGPIPE ignored: the stop tool posted its toast (the
notification with the plugin's icon), the console's debugger caught it
("mDBG: Sending signal"), and it never exited. On 1.96, ending with a plain
notification instead, it exited as it should. Since 1.95 it held nothing by
then, so nothing else was stuck. **Solution (1.98):** the stop tool says
how it ended in a plain notification, and ends as the plugin does: its
folders back, then out at once, with nothing of the libraries' running
after.

## Other programs' mounts in closed sandboxes

1.95, taking over from 1.94, watched the home screen in a sandbox it had
closed in (`_000`) instead of the one it ran in (`_001`), took the theme
down to apply it again, and left two overlays in use in the real one, which
closed at the next rest with them in it. Another payload on the console
mounts `/user/data` into every sandbox folder it finds, closed ones
included, and had mounted into `_000` after `_001` was built. Going by the
order of the mount table, `_000` was the newest: 1.94 had called it "a new
sandbox under the name of one that closed", and 1.95, with only the table to
go on, the home screen's.

**Solution (1.96):** a sandbox is as new as the mount of its app's own
folder (`app0`), which the system makes as it builds a sandbox to run the
app and takes down with it; a closed one has none. Sandboxes with one count
as newer than those without, in the order those mounts were made, and a
closed name opens again only once the system builds a sandbox under it
again. Where the table has no such mount (another firmware), the order of
the last mounts still decides. A host test mounts into a closed home screen
sandbox and starts a new copy (`t_other_mounts_in_closed_sandboxes`).

## The font the home screen keeps open

1.96 panicked as 1.93 had: stopped with ps5-theme-stop, then started again.
The kernel log showed the plugin and the stop tool exit as they should,
then the next start, then the panic, before the new copy's first line.
Every exit since the console started had put its root folder back, so
1.94's fix was not the whole story.

What the two panics had in common was in the plugin's log. Each stop took 76
overlays of games' pictures out and left one "in use", and both times the
one left was the font in the home screen's sandbox. The home screen keeps
its font files open for as long as it runs (the only files it has mapped
are fonts, see [4K textures without a texture tool](#4k-textures-without-a-texture-tool)),
so that overlay can't come out while it runs. The plugin tried, the stop
tool tried again after it, and both exited with the font still in. The
stops that didn't panic had no font in the home screen: 1.94's (79 pictures
out, none left) and four on 1.95 (nothing to take out). A theme change
tries the same font and fails the same way, without harm, but the plugin
keeps running. A hand-over leaves the font in without trying, and the new
copy is already running.

Leaving the font behind on purpose would be no better. With nothing running,
nothing takes it out when the home screen exits at rest mode, and a font of
ours left in a home screen's sandbox once kept the next one from starting
([A home screen that never came back](#a-home-screen-that-never-came-back)).

**Solution (1.97):** nothing stops while a font of ours is in a home
screen's sandbox, even one the home screen may not have opened yet: the
plugin can't tell without trying. Asked over its web port, the plugin says
no; asked by signal, it carries on. The stop tool says so ("PS5 Themes is
still running") and never ends it. To update, start the new version: it
takes over without a stop. With a theme that has no font, or with **No
theme** after a rest, it stops as before. A copy ended outright (etaHEN's
plugin Stop) can't say no: the stop tool leaves its font as it is and says
to restart the console before starting the plugin again. A host test asks
the three ways, ends a copy outright, and stops once the home screen has
exited (`t_no_stop_while_the_home_screen_has_the_font`).

## An SVG check that looked for words

The check for SVG pictures refused a file containing `<script`,
`javascript:`, an `http` link and a few other words. A review pointed out
that a list of words isn't a parser: XML has namespaces, entities, character
references and spellings a list doesn't foresee. **Solution (1.88):** a
small parser that accepts only what the console's own SVG pictures use, and
refuses everything else by name (`src/svg.c`). To find that subset, all 1,092
SVG pictures of 13.42 were read (on a copy on a computer, and over FTP,
read-only); every one passes, and so does every icon the manager makes from
them. 54 hostile files, among them `&#106;avascript:`, an XHTML namespace,
`<set>` changing a link, `URL(` in capitals and CSS escapes, are all refused,
in the host tests and the fuzzer's seeds.

## A manager anyone on the network could open

Anyone on the network could open the manager, change themes and read the
log, and a web page could reach it through DNS rebinding (its own name made
to point at the console), which the manager's header check doesn't stop.
**Solution (1.88):** the manager answers only devices on the console's own
network, refuses requests that name the console by an internet name, and by
default opens only on devices you allow: once, with a code the console shows
(see [How it works](how-it-works.md#who-can-open-the-manager)). Any device on
the network, or only the console, can be chosen in **Settings › Devices**. The console's
own browser always opens it.

## Small things that confused people

Testing on the console turned up:

- an Apply button that only updated after leaving the page;
- a text cursor blinking in plain text;
- a separate Editor tab that duplicated the Edit buttons;
- a button that should have been hidden;
- no way to back out of changes.

Each was fixed: the edit page's buttons follow the theme, the cursor appears
only in text fields, editing lives under Library, and Save and Discard were
added.

## Testing without the console

Only the console can run the plugin, and only its owner can test on it.
**Solution:** everything except `src/platform_ps5.c` also builds for Linux.
The real code runs against a fake console tree, with read-only bind mounts
standing in for nullfs, under AddressSanitizer and UBSan. The same fake
console serves the manager for trying the page in a desktop browser.

Single tests of single features don't find races: the Discard bugs above
needed two requests to meet at the wrong moment. **Solution (1.77):** a test
of every combination (six clients at once, drawing from everything the
manager does, in an order fixed by a seed so a failure comes back the same),
checked afterwards against what must always hold: the console showing exactly
the applied theme, every overlay recorded, nothing left behind. It is run
under ThreadSanitizer too, and repeated. How the bugs of 1.77 to 1.80 were
hunted is in [Testing](testing.md#how-the-bugs-were-found).

## An app the console wouldn't start

The first Themes App was written in C# on
[SharpProspero](https://github.com/SvenGDK/SharpProspero). Its package installed, but the console said "Can't start
the game or app" (CE-100008-9). Every homebrew app that runs on the console is a plain `eboot.bin` with a
`libc.prx` beside it, mounted from `/data/homebrew/<title>`; repacking it that way still failed. The cause was
imports that bound to nothing: a few functions the console doesn't publish where the build expected them
(`waitpid` is in `libkernel`, not `libScePosix`), and every C library function landing on the stand-in
`libc.prx`'s placeholder, which returns zero. **Solution:** `app/tools/check_imports.py`, which checks every import
of an app against the console's own modules (read once, kept outside the repository); it passes the homebrew apps
that start and failed this one on four. The app was then rebuilt in C++ on
[ps5-homebrew-ui](https://github.com/BlackBearRevived/ps5-homebrew-ui), whose apps start; all its imports bind,
none from the network library.

## An app that ran out of memory

App 1.4 closed by itself on the second preview. The console's log showed an illegal instruction in `operator new`:
the app is built without C++ exceptions, so an allocation that fails stops the app there. Its heap was 64 MiB and
a preview needs about 55: a full-size picture (8.4 MB) copied while another was held. **Solution (1.5):** the kit's
128 MiB heap; a picture is resized straight from what arrived, with no copy in between, and an answer's memory is
set aside from its length once. Checked on the console: twelve previews opened and closed, memory in use flat at
about 30 MiB, the most 56 of 128.

## A tile that kept its old picture

A new app with a new tile picture, home-screen picture or sound showed the old ones. The system copies an app's
`sce_sys` into a folder of its own when the app is installed, and the home screen reads that copy, which no
program should write. **Solution:** a new tile picture or sound needs the app installed again: in ShadowMountPlus,
uninstall it (the folder in `/data/homebrew` stays), and it is registered again at its next scan, with the new
pictures. Updates from GitHub never change `sce_sys`, so they need none of this.

## Starting the plugin from the app

The app starts the plugin it carries by sending it to the payload loader on `127.0.0.1:9021`. If the loader closes
the connection early, the next write raises SIGPIPE, which ends the sending program: the app would close as it
started the plugin (the plugin's stop tool had died the same way in 1.94, holding its lock). **Solution:** the app
sends with `MSG_NOSIGNAL`, so a closed connection is an error it reports; the app's host checks close the
connection early, and without it they end with SIGPIPE (exit 141). The app also starts the plugin only when nothing answered since it opened, at most twice,
and only its own copy, checked by SHA-256 (see
[Design decisions](decisions.md#the-app-starts-only-its-own-copy-of-the-plugin)).

## A manager that stopped answering after the app started it

On 30 December 2026 a theme being applied again never finished, and after the next rest the manager stopped
answering. Nothing had crashed. The log showed each part of the plugin write one line and then nothing more: the web
server said it was listening again, and the line that always follows never came.

Each log line also goes to the program's output, and the payload loader makes that the connection the program was
sent over. Here that was the Themes App, which reads it for a moment and then closes it. A connection that nobody reads
and that doesn't fail fills up, and the next write waits for good. Why this one didn't fail once the app had closed
isn't known. **Solution (2.30):** a line for the output never waits. What doesn't fit is dropped there, and the log
file still gets every line. The unit test fills a connection and a pipe that nobody reads; before the fix it hung.

## A preview without the console's look

The console's Appearance setting (Default or a PlayStation look) changes the home screen's pieces. The app guessed
the look from the theme's files, and took Default whenever a theme changed a background, so themes made for the
PlayStation 2 look showed none of its pieces. **Solution (plugin 2.04, app 1.5):** the plugin reads the look from
the console's settings and reports it in its status (`look`), and the app draws with it (the manager's preview has
a choice of look instead). A theme made
for another look says so in the preview, with where to change it on the console.

## A shutdown as a game starts

On 28 and 29 December 2026 the author's console shut itself down three times, each time as the same game was
started. The first two, on earlier builds, left only an error in the console's history: CE-108262-9, naming
SceShellCore. The third, on 2.24, came with the kernel log recording, which holds the system's crash report: SceShellCore, the console's main system program, stopped on a
page fault in the same millisecond it was told to start the game, and the console turned off 14 seconds later.

**Where.** The address of the crash is, to the byte, the one OnionHEN had logged for the code it adds to SceShellCore
for its option **Unlock HFR/VRR attributes**, which runs each time a game or app starts. The first instruction of that
code can't fail the way the report says, so its bytes had most likely been changed since an app started normally
under three minutes earlier.

**What isn't known** is what changed them. PS5 Themes has no code that writes into another program's memory, but it was
running each time. The first two shutdowns look the same and have no report to show it. The history also names
SceShellCore once on 21 December, under a minute after a theme was applied on 2.07; why isn't known either.

**What to do.** Turn that option off in OnionHEN and restart the console: switching it off alone may leave the call in
place until the restart. With it off, the same steps (No theme, the theme again, rest mode, the game) ran once without
a crash, and the game started normally again after a rest on 2.25. Two runs don't prove it.
