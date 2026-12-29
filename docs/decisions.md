# Design decisions

The hard choices in the plugin and the Themes App, each with what forced it, what else was considered, and what it costs. For
contributors weighing a change: if it undoes one of these, the reasons are here. The parts and threads are in
[Architecture](architecture.md); the problems met along the way, in [Challenges](challenges.md). Part of the
[PS5 Themes](../README.md#documentation) documentation.

**On this page:**

- [Overlays, never writes](#overlays-never-writes)
- [A write is made in the folder that was checked](#a-write-is-made-in-the-folder-that-was-checked)
- [Only media, each checked against the file it replaces](#only-media-each-checked-against-the-file-it-replaces)
- [SVG: the console's own subset, parsed](#svg-the-consoles-own-subset-parsed)
- [Whole folders, copied once and reused](#whole-folders-copied-once-and-reused)
- [No code in the home screen](#no-code-in-the-home-screen)
- [Nothing in a sandbox while the system builds it](#nothing-in-a-sandbox-while-the-system-builds-it)
- [An overlay in use is never forced off](#an-overlay-in-use-is-never-forced-off)
- [The media work in the browser](#the-media-work-in-the-browser)
- [One process, plain C, its own web server](#one-process-plain-c-its-own-web-server)
- [Devices allowed with a code the console shows](#devices-allowed-with-a-code-the-console-shows)
- [Notifications as the system's own, said once](#notifications-as-the-systems-own-said-once)
- [Updating by hand-over](#updating-by-hand-over)
- [Telling files apart by identity, not content](#telling-files-apart-by-identity-not-content)
- [A list of overlays that is appended, not synced](#a-list-of-overlays-that-is-appended-not-synced)
- [Discard by swapping folders, under a lock of its own](#discard-by-swapping-folders-under-a-lock-of-its-own)
- [Two clocks](#two-clocks)
- [Screenshots for the docs, read-only and without Sony's pictures](#screenshots-for-the-docs-read-only-and-without-sonys-pictures)
- [A native app, and only a remote control](#a-native-app-and-only-a-remote-control)
- [The app works offline, at one fixed address](#the-app-works-offline-at-one-fixed-address)
- [The app starts only its own copy of the plugin](#the-app-starts-only-its-own-copy-of-the-plugin)
- [The preview drawn twice, kept the same by a check](#the-preview-drawn-twice-kept-the-same-by-a-check)
- [Updates checked against GitHub's checksums, not a key](#updates-checked-against-githubs-checksums-not-a-key)
- [Themes signed inside the zip, by the plugin](#themes-signed-inside-the-zip-by-the-plugin)
- [The app installed by the plugin, once, where ShadowMountPlus runs](#the-app-installed-by-the-plugin-once-where-shadowmountplus-runs)
- [Sounds and music the project may ship](#sounds-and-music-the-project-may-ship)

## Overlays, never writes

**Context.** The console's interface reads its pictures, sounds and fonts from `/system` and `/system_ex`. A jailbreak
can make those writable, and early theme tools wrote into them.

**Decision.** The system is never written. A theme is shown by mounting a read-only folder (nullfs) over the folder
the console reads, and over every view of it the system makes in apps' sandboxes. Removing the theme is unmounting;
a restart removes everything.

**Considered.** Writing the files (what a failed write or a bad file does to a console is permanent, and a tool that
writes there can brick one: see [Challenges](challenges.md#writing-to-a-read-write-system-partition)); one mount on the
real folder only (the home screen reads through its own sandbox views, where that isn't seen: see
[Challenges](challenges.md#overlays-the-home-screen-couldnt-see)).

**Costs.** An overlay replaces a whole folder, so every overlay holds a full copy of it (see the next decisions); the
console's 88-character mount point limit; every new view the system makes has to be found and covered.

## A write is made in the folder that was checked

**Context.** The write guard is what stands between the plugin and a system partition etaHEN made writable. Until
1.80 it resolved a path, checked where it led, and wrote by the path again; a folder swapped for a link in between
was followed ([Challenges](challenges.md#a-check-and-a-write-that-were-two-lookups)).

**Decision.** The folder a write lands in is opened from its root one part at a time, each as a folder, never through
a link, and the write is made relative to the open folder (`openat`, `renameat`,
`unlinkat`, `linkat`, `mkdirat`). Deleting walks folders the same way, deleting links rather than following them, and never starts where the
mount table shows something mounted inside.
What is read and then used is checked on what was opened: a theme's file is staged only if it is the file its check
passed, an overlay's top folder must be the stage folder built.

**Considered.** Resolving the path once more just before the write (narrows the gap, doesn't close it); FreeBSD's
`O_BENEATH` or `O_RESOLVE_BENEATH` (not in the console's kernel, which is FreeBSD 11's); holding the plugin's folder
open for its whole run (a folder replaced from outside would leave writes going to one that is gone).

**Costs.** A few more system calls per write (one open per folder on the way, about as many as resolving the path
took); the plugin's folder can't itself be a link to another place. On the PS5 these calls go through the plugin's
own, as the SDK's report a failure as if it were the result (see [Challenges](challenges.md#failures-that-looked-like-results));
the build fails if anything calls one of the SDK's.

## Only media, each checked against the file it replaces

**Context.** An overlay can show any file. A broken interface file or a program in the wrong place could stop the
console from starting its interface.

**Decision.** Only pictures, textures, sounds, fonts and the interface's resource files can be themed, never code or
libraries (816 such system files are refused outright), and each file is checked against the one it replaces: the
same format, size and structure, down to the texture's compression and the sound's frame layout. Checked when it is
uploaded, again when it is applied, and read back through the live overlay.

**Considered.** Trusting the browser (a page from anywhere could send anything); checking only the format (a picture
of the wrong size breaks the interface's layout).

**Costs.** Every file kind needs a parser, which is where most of the fuzzing goes; some things a theme could change
are refused because their checks don't exist yet.

## SVG: the console's own subset, parsed

**Context.** The console's interface draws SVG, and a theme can replace its SVG pictures. Until 1.80 a file was
refused if it contained one of a list of words (`<script`, `javascript:` and others): XML's namespaces, entities,
character references and spellings are more than a list foresees.

**Decision.** A parser (`src/svg.c`) that accepts only what the console's own 1,092 SVG pictures use, and refuses
anything else by name: no DOCTYPE or entities, one SVG root in the SVG namespace, drawing elements only, presentation
and geometry attributes only, links inside the picture only, embedded PNG or JPEG only, plain style rules only.
Character references are decoded before anything is checked.

**Considered.** A complete XML parser with a sanitiser that removes what's unsafe (far more code with the console's
privileges, and a file changed on its way in is no longer the one its author checked); converting every SVG to a
PNG (the console's own icons scale with the screen; a PNG wouldn't).

**Costs.** An SVG from a drawing tool may use something outside the subset (text, another filter) and be refused;
the message says what. A firmware whose own pictures use more would need the subset widened, which its own SVGs
would show at once in the tests.

## Whole folders, copied once and reused

**Context.** An overlay hides the whole folder under it, so it must hold every file of the folder, not only the
changed ones. The home screen's asset folder is 169 MB.

**Decision.** A verified copy of each system folder is kept once per firmware; each apply builds a stage folder from
it plus the theme's files; a stage folder built from the very same files is reused as it is, after a restart too.
The previous theme's are kept to switch back. The console's `/data` can't hard-link, so stage folders are copies.

**Considered.** Per-file overlays (thousands of mounts, and the 88-character limit); copying at every apply (30
seconds, with the stock look showing all that time).

**Since 2.16, the copy follows the folder.** It was taken to change only with the firmware, but HENs keep files of
their own in `/system_ex/vsh_asset`: a copy made while AniketosHEN's logo was there showed it over OnionHEN's for as long
as a theme was on. Files added, removed or changed are now brought into the copy, at an apply that finds the folder
uncovered (after the console restarts).

**Costs.** Storage: one copy of each touched folder per firmware, and two themes' stage folders. 1 GB of the console's
storage is always left free.

## No code in the home screen

**Context.** Hooking or injecting into the home screen's process (ShellUI) would allow more: its layout, its colours
at run time, changes shown without rest mode.

**Decision.** Nothing runs inside another process. Everything the plugin does is files, mounts and the system's own
notifications and app registration.

**Considered.** Hooking ShellUI for live reloads and layout changes.

**Costs.** Some changes show only after rest mode (the home row's icons, fonts, the Appearance artwork), and the
layout can't be themed. In return a theme can't crash the home screen by anything but its files, which the checks
cover, and a firmware update can't turn a hook into a crash.

## Nothing in a sandbox while the system builds it

**Context.** At rest mode and on waking, the system starts the home screen and the apps that go with it again, each in
a new sandbox it builds view by view. Twice, the plugin covering views as they were made kept the console from
waking: the home screen's font in 1.67, two apps' views in 1.79
([Challenges](challenges.md#a-console-that-didnt-wake-again)).

**Decision.** Nothing goes into the home screen's sandbox until its process runs and is watched, and everything comes
out the moment it exits (1.68): in the order the system takes the views down, newest first, and with the two apps
that close with it (1.89). From its exit until the next one is watched, nothing goes into any sandbox; and a view in
any other app's sandbox is covered only once it has been there 2 seconds (1.80).

**Considered.** Covering as fast as possible (what the home screen reads as it starts would then always be themed:
that is why its own views still go in at once); waiting for each app's process (the system doesn't say which process
a sandbox belongs to, apart from the home screen's).

**Costs.** An app that reads a picture in its first 2 seconds shows the console's own until it reads it again; rest
mode, not speed, is what decides when a change shows.

## An overlay in use is never forced off

**Context.** The home screen keeps its font and interface folders open while it runs. Forcing an overlay off under an
open file broke the system's views stacked on it ("Bad file descriptor"), and apps wouldn't start until a restart.

**Decision.** An overlay that is in use stays. The next theme goes straight on top; where nothing replaces it (No
theme), a copy of the system's own folder goes on top; it comes off once free. Where the next theme goes on, the
plugin tries once rather than waiting (1.77).

**Considered.** Forced unmounts; waiting until free (the home screen never lets go while it runs).

**Costs.** Layers can stack until the next restart; the overlay list allows a mount point more than once.

## The media work in the browser

**Context.** Themes need 4K BC7 textures, zstd frames, ATRAC9 audio and rebuilt resource files. No ready tool does
all of it on the console, and the plugin must stay small and safe.

**Decision.** The manager's page does the encoding (in a Web Worker for audio), with its own encoders written for
this project; the plugin only checks what arrives. Each encoder is cross-checked against a reference decoder in the
tests (LibAtrac9 and FFmpeg for ATRAC9, the real `zstd`).

**Considered.** Encoders in the plugin (more code running with the console's privileges, and slower than a
computer's browser); requiring desktop tools (a theme couldn't be made from a phone).

**Costs.** A large page (about 520 KB, sent compressed as 151 KB); encoding speed depends on the browser.

## One process, plain C, its own web server

**Context.** A payload runs with the console's privileges, in a sandboxed toolchain with a small C library.

**Decision.** One process with a few threads, written in C with no outside libraries; its own small HTTP server with a
fixed number of workers and a bounded queue; every answer closes its connection.

**Considered.** A general web server or framework (more code, more to go wrong, not built for the console);
keep-alive connections (a few slow clients could hold every worker).

**Costs.** Parsers, decoders and the server are this project's own, so they are fuzzed and tested; eight workers
answer one request each at a time.

## Devices allowed with a code the console shows

**Context.** Until 1.80 anyone on the network could open the manager, change themes and read the log, and a web page
could reach it through DNS rebinding. The manager must still open from a phone with no setup, and on the console with
a controller.

**Decision.** Only addresses on the console's own network, and no internet names for the console. By default only
devices allowed once with a six-digit code the console shows in a notification; the device gets a random key (a
cookie the manager's own requests only carry), kept by the console as its hash. The console's own browser is always
allowed. Any device on the network, or only the console, can be chosen instead.

**Considered.** A password (one more thing to set up and forget, typed with a controller on the console, and the
same for every device); a code printed in the log or a file (anyone who can read the log over the network could
use it); HTTPS (the console has no certificate a browser trusts, and a self-signed one teaches people to click
through warnings).

**Costs.** The first visit from each device takes a code. The connection is plain HTTP: someone who can watch the
network's traffic could see a key, and forgetting the device is the remedy.

## Notifications as the system's own, said once

**Context.** The plugin's notifications were plain text, and many: "starting" then "ready" two seconds apart, and
after an apply "applied" and then one per thing to do (rest mode for icons, for the font, for the artwork; the
music), up to five on the TV for one press. etaHEN's show its icon beside two lines.

**Decision.** The system's notification service (`sceNotificationSend`), as etaHEN uses it: the plugin's icon, a
first line, a second line. One notification where there were several: "PS5 Themes is ready", "Theme applied" with
what to do on its second line, "PS5 Themes stopped" said once by the stop tool. Which ones appear is a setting;
failures always do. `libSceNotification` is linked at start like the other system libraries, and its function looked
up, so a firmware without it gets the plain notification instead.

**Considered.** Loading the library while running (loading a system module again from a spawned process can hang the
dynamic linker for every thread); keeping the plain notifications (the console's own and etaHEN's don't look like
that); an action button opening the manager on the notification (its deep link to a web page isn't one the console
is known to follow; not worth a broken button).

**Costs.** The plugin now needs `libSceNotification` to load at start, as the SDK's own notification sample does; the
icon is a file the service reads from the plugin's folder.

## Updating by hand-over

**Context.** etaHEN's Toolbox, the usual way to restart a plugin, is often gone after rest mode, and restarting the
console takes the theme off for a while.

**Decision.** A newer copy, started any way (the update folder, Payload Manager, etaHEN), asks the running one to
step aside; the running one finishes what it is doing and exits leaving every overlay in place; the new one carries on
with them. It then replaces the older copies in etaHEN's and Payload Manager's folders.

**Considered.** Asking for a restart; killing the old copy (mid-apply, its overlays and records would be half done).

**Costs.** A copy that never answers needs `ps5-theme-stop`; a file copied in slowly has to be told apart from a
whole one ([Challenges](challenges.md#an-update-copied-in-half)).

**Since 2.13, after rest mode or at start.** On 2026-12-26 the console went down about two seconds after a running 2.08 started
2.09 by itself, before 2.09 wrote a line; 2.09 started by hand on a fresh console ran fine. The cause is not proven.
From 2.10 to 2.12 a running copy looked for a newer one only when it started, so an update waited for a restart or
`ps5-theme-stop`. Now it asks for rest mode, and starts the newer copy once the console has been awake again for
20 seconds, by the system's own power state (the new home screen starts before the console sleeps, so it says nothing
about the wake). Not as the console goes into rest mode: with no copy running then, nothing would take the overlays
out of the closing home screen. Rest mode is a quieter moment, not a proven cure. A copy started by hand still asks
the running one to step aside.

**Since 2.15, on trial first.** Until then the new version replaced every installed copy within seconds of starting, so
one that didn't work destroyed what the console could go back to. Now it does so only after 2 minutes of running and
answering, and one that never got there isn't started again until its file is put there anew. Every build carries a
SHA-256 of itself, checked before it is started or installed. *Considered:* a program that watches over the update and
starts the old version again by itself (one more thing running as root, and no help when the whole console goes down);
signed builds (whoever can write the payload folders or reach the loader can start anything anyway); keeping several
old versions. *Costs:* restarting the console in those 2 minutes counts as a failure, and a version copied by hand over
the installed one has nothing to go back to.

## Telling files apart by identity, not content

**Context.** Reading files to see whether they changed is slow on the console: a game's folder compared both ways at
every apply took 30 seconds.

**Decision.** Theme, stock and stage files are only ever replaced, never changed in place, so a file's identity
(inode, size, time) stands for its content. Stage folders are reused, checks remembered, and a game's folder checked
for an update, by identity; the content is read only when that changed.

**Considered.** Content hashes every time (correct, but the 30 seconds); trusting dates alone (installers date files
ahead of the clock).

**Costs.** A file changed in place, keeping its size and time, wouldn't be noticed; nothing the console or the plugin
does writes that way.

## A list of overlays that is appended, not synced

**Context.** The plugin must know which overlays are its own, after a crash or a hand-over too. Rewriting and syncing
the whole list after each of 217 overlays took seconds of every switch.

**Decision.** One line is added per overlay, without waiting for the disk. The list matters only while the console
runs: a crash leaves what was written to the kernel, and a power loss takes the overlays with it. A last line cut
short is ignored, and the list is written whole again before the next line (1.79).

**Considered.** Syncing each write (the seconds); keeping the list in memory only (a crash would leave overlays nobody
knows about, which in the home screen's sandbox keeps the console from waking).

**Costs.** None found on the console; the cut-short line has a test.

## Discard by swapping folders, under a lock of its own

**Context.** Discard puts back the theme as it was at its last save. The quickest whole replacement is renaming
folders, and for that moment the theme has no folder.

**Decision.** Discard swaps the folders holding a lock of its own to write; whatever finds a theme missing waits for
it and looks again; the status and short reads hold it to read. Uploads are received outside the theme and placed
under the themes lock, which is also the only place a theme's folders are made (1.77, 1.78).

**Considered.** Copying the saved files over the edited ones (slow, and a crash midway leaves a mix); one lock for
everything (a long upload would hold every read up).

**Costs.** Two locks with a fixed order, and a rule that no read takes the themes lock; both checked by tests and by
ThreadSanitizer.

## Two clocks

**Context.** The console sets its clock from the network after it starts, so the clock can jump.

**Decision.** Waits and intervals are timed on a clock that only goes forward. App restarts, for the crash-loop
check, are timed on the console's clock, so rest mode counts between them, and a gap below zero never counts. How long
a home screen was up, which tells a rest from a crash for that check (since 1.88), takes the longer of the two.

**Considered.** One clock for both (forward-only would count a rest as no time between restarts; the console's would
stall waits).

**Costs.** Two kinds of time in the code, each named for which it is.

## Screenshots for the docs, read-only and without Sony's pictures

**Context.** The docs need screenshots of the manager as it is used, which means a console's own themes and
pictures. The console's interface icons and artwork, and games' icons, are other people's and must never be in this
repository.

**Decision.** `tools/docshots.mjs` takes them from a console's manager in a headless browser, refusing every request
that would change something, and answers every picture of the console's, every game's, and every system tile's icon
styled from the console's own, with a striped stand-in; the account's profile picture with a plain disc; and a theme's
kept home screen and Control Center pictures, drawn from all of those, with the theme's own background (2.06).

**Considered.** Screenshots by hand (one forgotten picture is enough); mock data (the docs would show what the
manager doesn't do).

**Costs.** The stand-ins show where a picture would be, not the picture.

## A native app, and only a remote control

**Context.** The manager is a web page: on the console it opens in the browser behind the Themes tile, with a
pointer moved by the stick, and choosing a theme from the sofa meant a phone or a computer. People wanted to pick,
preview and apply a theme with the controller, the way the console's own Settings work, without opening the manager
separately.

**Decision.** The Themes App (`app/`) is a native app, title PPSA97103, built on
[ps5-homebrew-ui](https://github.com/BlackBearRevived/ps5-homebrew-ui) (OpenGL, on the
[PS5 Payload SDK](https://github.com/ps5-payload-dev/sdk), both pinned by the kit), installed as homebrew by
[ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus). It is only a remote control: it reads the plugin's
status and asks it to apply or to change a setting over the same HTTP API the manager uses. It has no kernel access,
makes no mounts and writes nothing of the system's; the plugin stays the only program that does, with every rule on
this page.

**Considered.** A better page in the console's browser (still a pointer, and no sounds or focus like the console's
own). The UI inside the plugin, drawn in the home screen (code in the home screen: see
[No code in the home screen](#no-code-in-the-home-screen)). A C# app on
[SharpProspero](https://github.com/SvenGDK/SharpProspero), tried first: its packages didn't start on the test console
(see [An app the console wouldn't start](challenges.md#an-app-the-console-wouldnt-start)), and its runtime runs on a
borrowed thread.

**Costs.** A second program to build, test and release, on a kit pinned to one commit. Installing it needs
ShadowMountPlus. The app can do only what the API offers, and the plugin must be running (the app starts it when it
isn't: see [The app starts only its own copy of the plugin](#the-app-starts-only-its-own-copy-of-the-plugin)).

## The app works offline, at one fixed address

**Context.** With **Connect to the Internet** off, the console also leaves the local network, so a phone can't reach
the manager. A remote control that needs a network, a name lookup or a Sony server would fail exactly then.

**Decision.** The app talks only to `127.0.0.1:8095`, the plugin on the same console, an address fixed in its code
and not a setting. Every request has a timeout and a size cap, and an answer that is cut short or isn't the JSON
expected counts as no answer. Its code, sounds and fallback font (Inter) are inside it; pictures, icons and the
console's own font come from the console, through the plugin or its font folder. The plugin treats a
request from the console itself as the console's (see [Security](security.md#who-can-reach-the-plugin)), so no code
or device list is involved.

**Considered.** A setting for the address (one more thing to get wrong, and a way to point the app at another
machine).

**Costs.** No feature that needs the internet in the app itself; updates from GitHub are the plugin's work, done
only when asked (see [Updates checked against GitHub's checksums, not a key](#updates-checked-against-githubs-checksums-not-a-key)).

## The app starts only its own copy of the plugin

**Context.** A plugin started from a payload loader runs until the console restarts. After a restart without etaHEN's
auto-start, or after the plugin stopped, the app has nothing to talk to.

**Decision.** The app carries the plugin it was built with (`assets/payload/ps5-theme.elf`); its SHA-256 and version
are built into the app and checked before every start. After about three seconds with no answer, the app hands it to
the payload loader on `127.0.0.1:9021`, at most twice while it is open. It does this only when the plugin never
answered since the app opened: a plugin seen and then lost (stopped on purpose, or taken down by its crash guard) is
reported, and started only when Cross is pressed. The plugin decides whether it may run: a copy started while another
is starting, or while a newer one runs, leaves it alone and exits (2.03).

**Considered.** Starting whatever `ps5-theme.elf` is found on the console (any file there would run as the plugin);
starting it over and over (fighting a crash guard or a deliberate stop).

**Costs.** The app's copy is as new as the app; a newer plugin is never replaced by it, and an older one only when
Cross is pressed.

## The preview drawn twice, kept the same by a check

**Context.** The manager draws a theme's home screen and Control Center from the console's own pictures, rows and
fonts (`web/js/lib/homescreen.js`, `web/js/preview/control-center.js`). The app needs the same preview, full screen,
with no browser.

**Decision.** The app draws it itself, live, by the same rules (`app/src/screen/live_draw.cpp`,
`app/src/themes/home.cpp`), from the same answers of the plugin: the console's app database, its pictures at 1920
wide, the theme's files and font, the account's profile picture and the console's time. `app/tools/check_scene.py`
compares the 80 measured values the two share (positions, sizes, opacities, colours, the Control Center's icons) and
fails until both sides agree.

**Considered.** Showing the pictures the manager keeps (2.02: correct only once the manager had opened since the
theme changed, which needed a phone again); a web view (the kit has no browser engine).

**Costs.** Two drawings to keep in step; the check catches a changed number, not a changed rule.

## Updates checked against GitHub's checksums, not a key

**Context.** Updating meant copying files by FTP. The manager and the app needed to install a new release
themselves, from a console with no other tools, safely.

**Decision.** Modelled on [PS5SX2](https://github.com/Swordpdf/PS5SX2)'s updater (by Swordpdf, GPL-3.0): the newest release, not a draft or a
pre-release, with a version for a tag; each file taken only with the size and SHA-256 GitHub lists for it, and
checked against both before anything is written; downloads over [Mbed TLS](https://github.com/Mbed-TLS/mbedtls),
pinned by checksum in the `Dockerfile`, against Mozilla's list of certificate authorities
([curl's copy](https://curl.se/docs/caextract.html)). The app's update is written beside its files and renamed into
place after the app has closed, `eboot.bin` last, with a record that finishes a cut-off update at the next start. The
write guard allows nothing else under `/data/homebrew` (see
[Updates from GitHub](how-it-works.md#updates-from-github)).

**Considered.** Signing releases with a key of the project's (a key to keep safe for good, and no updates at all if
it is lost); downloads over plain HTTP (anyone on the network could swap a file).

**Costs.** Whoever controls the repository's releases controls the updates; no update installs without a press
(the app's first install is the one exception, below).

## Themes signed inside the zip, by the plugin

**Context.** An export's checksums show that nothing changed since it was made, but whoever changes a file can
rewrite the checksums too. Nothing said who a shared theme came from.

**Decision** (2.18). The export stays an ordinary `.zip`. With signing turned on, the author's name, public key and
signature (ECDSA, P-256) go in `checksums.json`, where 2.03 to 2.17 pass over them. The plugin signs and checks with
the Mbed TLS it already has; the key is made on the console and nothing serves it. An unsigned theme still imports.
The first import from a signer is taken on trust and remembered, so a later theme under the same name with another
key is pointed out.

**Considered.** A format of our own (no safer, and every older theme and tool left behind); a separate signature
file (2.03 to 2.17 refuse a zip with a file their list doesn't have); signing in the page (browsers turn their
cryptography off over plain HTTP); signing every export (it would tie all of someone's themes together unasked).

**Costs.** Names aren't checked by anyone. A key lost or copied can only be replaced, not withdrawn.

## The app installed by the plugin, once, where ShadowMountPlus runs

**Context.** The app needs [ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus) to show on the home screen,
and copying a folder to `/data/homebrew` by FTP is a step many never take. Where the app is installed, the Themes
tile is a second icon that does the same thing worse.

**Decision.** Since 2.07, the plugin looks for ShadowMountPlus at each start, the way ShadowMountPlus finds its own
copy (the name its thread gives itself, read from the same place), or by its web API answering. Where it runs, and
the app isn't installed (its folder isn't there, and the system has no record of it), the plugin downloads the app's install zip from the newest release, checked as an
update is, writes the whole folder in its own folder and moves it into `/data/homebrew` by one rename; then it makes
no tile. Without ShadowMountPlus, or while the app isn't there (offline, its automatic updates turned off, or deleted),
the tile, as before, so there is always a way in. It is done once, remembered in `/data/ps5-theme/app-installed`
(see [The app's first install](how-it-works.md#the-apps-first-install)).

**Considered.** The app inside the plugin (the plugin's file would grow from about 3 MB to over 20, and every update
of either would carry both); installing without ShadowMountPlus (nothing would show it on the home screen); asking
first (the plugin has no screen of its own to ask on before the app exists, and a notification can't take an
answer); removing a tile made before (a write the person didn't ask for; it stays until they delete it).

**Costs.** One download nobody pressed for, from the same releases the updates trust. Found by its thread's name
and its port, so a ShadowMountPlus that renames either, or starts more than three minutes after the plugin, is
missed: then the tile is made, as without it. An app deleted after its install isn't put back. A tile made while the
app couldn't be installed stays beside it once it is, until deleted; an app installed from another drive (or a custom
ShadowMountPlus folder) has the tile beside it too. The system's record is all the plugin checks there: an app in a
custom ShadowMountPlus folder that the system doesn't know yet would get a second copy.

## Games' pictures and fonts only into a starting home screen

**Context.** On 2026-12-21 the console went black and off shortly after a theme with games' icons and a font was
applied with the home screen up for an hour and a half. The cause is not known.

**Decision.** Overlays for games' and apps' pictures and for fonts go into the home screen only in the first 15
seconds after it starts (`HOME_STARTING_MS`), never into a running one. Everything else applies as before.

**Considered.** Leaving it: the home screen reads most of them only as it starts anyway.

**Costs.** New game pictures no longer show in the Game Library or as backgrounds until rest mode, and after the
plugin restarts they stay away until then. Not shown to prevent the shutdown.

**Not live from the app, and the first minutes after boot (2.12).** 2.09 to 2.11 tried putting pictures into the
running home screen on request: first a global switch, then an apply from the Themes App while it was in front. On
the console (2026-12-26, 202 overlays in a home screen that had been up 4 minutes) nothing changed on screen until
rest mode: the home screen reads game pictures as it starts. That path is gone. What stays: a home screen already
running when the plugin starts counts as starting while the console has been up under 3 minutes (the autoloader),
for pictures only, never the font. Before 2.08 a copy started then showed the pictures at once; this is that case.

## Sounds and music the project may ship

**Context.** The app needs sounds for moving, selecting and going back, like the console's own. The console's are
Sony's (read from `PUI_UI3.rco`) and can't be shipped. Sounds made from code, tried in 1.7 and 1.8, were judged
artificial.

**Decision.** Six sounds from [Kenney](https://kenney.nl)'s Interface Sounds (CC0), a move sound and background music
from [Pixabay](https://pixabay.com) (Universfield's "UI Interface 03" and AudioPapkin's "Atmosphere soundscape"), each
set to the console's levels as measured from its own sounds. The
[Pixabay Content License](https://pixabay.com/service/license-summary/) allows them inside the app but not on their
own, so the release's app carries them and the repository doesn't
([Sounds and music](../app/README.md#sounds-and-music) says where to get them). The kit's 3 % pitch jitter is off:
each sound plays at its own pitch.

**Considered.** The console's own sounds read at run time through the plugin (Sony's sounds playing in another
program); packs whose licences forbid redistribution or ask for terms not read.

**Costs.** A build from the repository needs two downloads first.
