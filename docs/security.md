# Security

Who can reach the plugin, what protects the system, and the fuzzing results. Part of the [PS5 Themes](../README.md#documentation) documentation.

**On this page:**

- [Reporting a security problem](#reporting-a-security-problem)
- [Who can reach the plugin](#who-can-reach-the-plugin)
- [What protects the system](#what-protects-the-system)
- [Fuzzing results](#fuzzing-results)
- [Bugs found, and proof they're fixed](#bugs-found-and-proof-theyre-fixed)
- [What isn't covered](#what-isnt-covered)

## Reporting a security problem

If you find a way to make the plugin write where it shouldn't, run something it shouldn't, or be reached by someone
it shouldn't, report it privately: on GitHub, the repository's **Security** tab, then **Report a vulnerability**.
Please don't open a public issue or post it elsewhere until a fixed version is released. Say what you did, on which
firmware, and what happened; the log (Settings › Log) helps. Reports are answered there, and the fix credited to you if you
want.

## Who can reach the plugin

- **The devices you allow, and the console itself** (since 1.88). A phone or
  computer opens the manager once you have allowed it, with a code the
  console shows; the console's own browser always can. In **Access** you can
  instead let any device on your network open it (as before 1.88), or only
  the console. How it works:
  [Who can open the manager](how-it-works.md#who-can-open-the-manager).
- **Only your own network.** Requests from addresses outside the private
  ranges (the internet, through a forwarded port) are refused, whatever they
  carry.
- **Not web pages.** A request that names the console by an internet name is
  refused, so a page that points its own name at the console (DNS rebinding)
  gets nothing. Requests that change anything must also carry an
  `X-PS5-Theme` header, which browsers won't send from another site, and the
  allowed device's key is a cookie only the manager's own requests carry
  (`SameSite=Strict`).
- **Not other machines, for updates.** The hand-over and stop requests are
  accepted only from the console itself.
- **What an allowed device can read back.** Beyond themes and the files they
  replace: the plugin's log, the mount table, the names (not contents) of the
  files the system keeps for one game with the database lines that mention
  that game, the console's interface icons and small pictures of its system
  textures (for the manager's previews), the console's app database (the
  games and apps it has and when each was used last, which the preview's home
  screen is drawn from, since 1.89; only read), and the list of allowed devices
  (their kind of device, address and dates; never their keys).
- **What goes out to the internet.** Only requests to GitHub for this
  project's newest release and its files, over HTTPS with the server's
  certificate checked. They name the plugin's version and nothing about you or
  your console. The plugin looks when the Themes App asks (by itself at most
  once a day, or when you press **Check Now**) and installs an update only when
  you press Install. One case needs no press: since 2.07, where ShadowMountPlus
  runs and the Themes App isn't installed, the plugin downloads and installs it
  once (while the download fails, it asks again every 30 minutes). **Check for updates automatically** (the manager's Settings > About, or the
  app's Settings) stops the looks it makes by itself and that first install.
  It is on until you turn it off, so the first install can happen before you
  reach the switch.

  A download must match the size and SHA-256 GitHub lists for it, and the plugin's own seal (since 2.15). That shows
  the file arrived as listed, not who published it: whoever can publish a
  release in this repository decides what these updates install.

**Why this matters:** to mount overlays, the plugin runs as root, with
system-level rights and outside the console's sandbox. A memory bug in the
code that reads uploads could let someone on your network run code on the
console with those rights. So that code gets the most testing.

## What protects the system

- Every write goes through the write guard and stays inside
  `/data/ps5-theme/` and the tile's folder (see
  [Never writing the system](how-it-works.md#never-writing-the-system), including what it
  doesn't cover). Since 1.88 each write is made in the folder that was
  checked, opened one folder at a time and never through a link, so nothing
  swapped in between can send it elsewhere (a test races a swapping thread
  against it on every push), and the log, crash reports and the record of
  checks go through it too. Mix and match copies files only between themes, under
  `/data/ps5-theme/themes/`, each path checked as an upload's is and kept
  inside its theme's folder. The exceptions are the plugin bringing its own older
  installed copies in etaHEN's, OnionHEN's and PS5 Payload Manager's folders up to date
  after an update, the Themes App's own update (since 2.03: only its
  `eboot.bin` and `assets/` in `/data/homebrew/PPSA97103/`, never its
  `sce_sys` or `sce_module`), and its first install where ShadowMountPlus
  runs (since 2.07: the whole folder, written in `/data/ps5-theme/` and moved
  to `/data/homebrew/PPSA97103` by one rename, only while nothing is there,
  each name checked to stay inside it); all are limited to those files and
  checked the same way. The Themes App itself writes only its one settings file.
- Themes are read-only overlays held in memory, so a restart always brings
  back the stock console.
- The storage the plugin writes to is the console's own, shared with saves,
  app data and the system's records. Every upload and every copy (staging a
  theme's folders, Mix and match) first checks that 1 GB stays free, and is
  refused before anything is written when it wouldn't (since 1.66).
- The icon style for games installed later (since 1.66) reads a newly
  installed title's icon, which a homebrew package can supply, so it is
  untrusted input: only 8-bit PNGs of at most 2048 pixels a side are read,
  through the same inflate the checks use, and every file made from it is
  checked as an upload is before it goes into a theme.
- Only media can be replaced, never code, and each file is checked against
  the system file it replaces (see
  [What the checks cover, and what they don't](how-it-works.md#what-the-checks-cover-and-what-they-dont)).
  What is staged and mounted is the very file and folder that passed (since
  1.88: compared by identity on the open file, and on the overlay after it
  goes on).
- SVG pictures, which the console's interface draws, are parsed, and only
  the subset its own pictures use is accepted: no scripts, event handlers,
  other namespaces, entities, animation, or links outside the picture, in
  any spelling (since 1.88; before, a list of refused words). See
  [SVG pictures](how-it-works.md#svg-pictures).

## Fuzzing results

The plugin's parsers for uploaded files were fuzzed with libFuzzer,
AddressSanitizer and UBSan (`tests/fuzz/run.sh`) on 12 October 2026 (the font
check on 13 October). Video isn't listed: only its first bytes are read. These
are the numbers from those runs, made after the fixes below:

| Parser | Inputs tried | Result |
|---|---|---|
| Font check | 7,279,891 in 2 min | no findings |
| DDS textures, with the frame checks (14 October) | 182,011 in 2 min | no findings |
| zstd decoder | 495,977 in 60 s | no findings |
| DDS textures | 473,116 in 5 min | no findings |
| ATRAC9 | 202,175 in 5 min | no findings |
| WAV | 3,781,560 in 60 s | no findings |
| PNG / JPEG / WebP headers | 7,098,883 in 3 min | no findings |
| SVG check (the list of refused words, before 1.88) | 24,814,338 in 3 min | no findings |
| SVG parser, the console's subset (1.87, 3 November) | 8,502,642 in 2 min | no findings |
| PNG pictures against the console's own (with the plugin's inflate) | 26,897,248 in 3 min | no findings |
| Interface resource files, with the sound checks (26 October) | 10,444,860 in 3 min | no findings |
| Interface resource files, structure kept (only pointers and embedded files vary), with the sound checks (26 October) | 7,377,665 in 3 min | no findings |
| Texture pictures for the previews: BC7 in all eight modes, BC1, RGBA (29 October) | 1,598,218 in 2 min | no findings |
| Interface icons by id, from a damaged or hostile interface file (29 October) | 14,216,034 in 2 min | no findings |
| A title's icon decoded, written back in the same form and decoded again, the pixels compared (29 October) | 4,828,964 in 2 min | no findings |
| PNG pictures against the console's own, past the checksums (29 October) | 17,399,801 in 2 min | no findings |
| Textures written like the console's (BC7, BC1, every mip), then read back (29 October) | 1,128,718 in 2 min | no findings |
| Whole pictures: PNG (animated and interlaced too), JPEG with every block decoded, WebP (2.18, 28 December) | 42,904,193 in 2.5 min, four at once | no findings |
| MP4 videos' boxes and tables (2.18, 28 December) | 7,824,518 in 2 min | no findings |
| Fonts, with their outlines (2.18, 28 December) | 3,885,738 in 2 min | no findings |
| PNG pictures against the console's own, still and moving (2.19, 28 December) | 6,209,347 in 2 min | no findings |

"No findings" means no crash, no sanitizer report and no input taking more
than 10 seconds. Since 29 October the fuzz build gets past PNG checksums (the
`FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION` convention; never in a real build),
so the fuzzer reaches the image data instead of stopping at the checksum. The runs used a Linux x86-64 build of the same source, not
the console's build.

## Bugs found, and proof they're fixed

Each fix has a host test, and each test was also run against the old code to
make sure it catches the bug.

| Bug | Found by | Old code | Fixed |
|---|---|---|---|
| **The write guard checked one lookup and wrote through another** (time of check to time of use). It resolved a path's folder, checked it, then opened the path again; a folder swapped for a link in between was followed. | Review (a reader's, after 1.80) | `tests/fsguard/race.c`, one thread swapping a folder for a link to one outside, four writing through it: in 15 s, 4 files made outside and a file placed there deleted. | Each write is made relative to the folder opened and checked (1.88). The same test: about 280,000 guarded writes, renames and deletes, nothing outside touched. It runs on every push. |
| **A WAV file whose check never ended.** A chunk size of `0xFFFFFFF7` made the step to the next chunk wrap to 0 in 32-bit arithmetic. | Fuzzing: the WAV target stopped making progress, spinning at full CPU on a 181-byte file. | The test's 48-byte upload got no answer (timed out after 30 s) and tied up one of the manager's 4 worker threads for good. Four such uploads would leave it unable to serve anyone. | Refused at once: "not a valid WAV file". |
| **A texture unpacked with no limit.** A 25-byte file claiming to unpack to 200 MB. | Review | Room for 200 MB was set aside before the file was found to be invalid ("not a valid zstd-compressed texture"). | Refused before unpacking: "larger than the system texture". The texture fuzz target ran about 17 times faster afterwards (93 to 1,577 inputs a second). |
| **A file left open when saving failed.** `fsync(fd) \|\| close(fd)` skipped the close when `fsync` failed. | Review | 25 failed saves raised the plugin's open files from 8 to 33, one leaked per failure. | No file left open (the test allows a margin of 3 for open connections), `theme.ini` intact, no temporary file left behind. |
| **The interface crashing on start with numbered pictures** (1.31's test). | Console log | ShellUI restarted 10 times in 90 s (new sandboxes `NPXS40087_001` to `_010`) and the console stayed in rest mode. | Not yet confirmed on the console. That copy's pictures are refused by the new check (on 13.42's real file: "its size or pixel format differs", and Sony's `<svg>` opening not kept), while the new test copies are accepted. A host test shows a theme taken down after 3 restarts; with the guard switched off it fails ("the theme was not taken down"). |
| **No plugin running after a restart.** An older copy started by etaHEN started a newer one, then kept the newer one waiting while it put the theme back. | Console log | 13:49:43 newer copy starts; 13:50:03 it gives up; 13:50:31 the old copy steps aside anyway. Nothing ran until it was started again at 14:14. The host test fails: "the old copy applied before handing over". | On the console with 1.30: the old copy started 1.30 at 15:41:58, finished putting the theme back at 15:42:45 and handed over at 15:42:46, and 1.30 kept running. |
| **Two uploads of the same file at once wrote into one temporary file.** Every upload was received into `<file>.part`, so a second upload of the same file truncated and overwrote the first one's half-received bytes. | Console log: four uploads of the interface file failed together ("500 could not store the file", 14 October 18:42:48) when several palette buttons were pressed while a save was still running; the manager showed "empty or unreadable file" and "not a resource file (.rco) of this kind", the checks having read the other upload's half-written file. | Two simultaneous uploads in the host test both failed: `[500, 500]`. | Each upload is received into a temporary file of its own. Six rounds of two simultaneous uploads all succeed, the file ends up as one of them whole, and no temporary file is left (1.59). |

Also fixed in 1.59 after a review of the whole plugin and manager page:

- **A file that didn't read back as sent stayed in the theme.** After moving an
  upload into place, the plugin reads it back; when that failed it removed the
  temporary name, which no longer existed, and left the bad file. It is now
  removed. (No test can force a read-back failure.)
- **Too-long requests were cut, not refused.** An address longer than the
  server's fields was cut silently, and a value longer than its field (a path
  over 511 characters) was cut to a shorter one, which is a different path.
  Both are refused now ("414: the request's address is too long", or an empty
  value that every check refuses). Host test: a 2,100-character address gets
  414, and 660-character paths that start with a real file's path aren't read
  as that file.
- **"The same picture as" failed on the console.** Keeping one original for a
  picture attached at several sizes used a hard link, which the console's
  `/data` doesn't have (its log: "hard links aren't available here"), and
  bypassed the write guard. It now links through the guard where it can and
  otherwise copies the file on the console, so the picture still crosses the
  network once. Host test: with hard links switched off, the second original
  is a copy, byte for byte.
- **The manager page's memory only grew.** It kept a parsed copy of the
  interface file (up to 40 MB) for every change made to a theme, and every
  texture it had made (up to 16 MB each). It keeps one copy per file and the
  last four textures now. (Checked in the page's code; no automated test.)
- **Failures nothing caught were silent.** An action failing where no code
  caught it left the button doing nothing. The page now says what went wrong.
- **Interface file changes could undo each other** (two palette buttons
  pressed while a save was running): they are queued in the page, each
  starting from the file as the one before left it, and the plugin no longer
  mixes the uploads either (above).
- **The refit could read another theme's picture** if you switched themes
  while it ran. It now reads from the theme it started with.
- **Refusals weren't in the log.** Checks the plugin refused (and other
  conflicts) now show in the log as "web: refused (code): reason".
- **Discard could bring back an upload's temporary file.** The copy of a theme
  that Discard goes back to is made at its first change, which is an upload
  still in its temporary `.part` file; the copy took that file too, and after
  a Discard every apply skipped it ("applied partly", seen on the console).
  Copies (Discard's and Duplicate's) leave temporary files out, an apply
  ignores them, and removes one untouched for an hour (an upload that was
  cut off). Host test: a Discard, a duplicate and two applies with such
  files in the theme.
- **"Applied partly" counted the wrong things, and was cut short.** It said
  "107 of 27 folders" (overlays against folders), and with every hint
  (pictures, font, artwork, music) the message stopped mid-sentence. It now
  says what was skipped in plain words, with room for every hint.

## What isn't covered

- **Fuzzing makes bugs less likely, not impossible.** It ran for minutes,
  not days.
- **The HTTP server is not fuzzed.** Request handling (`src/http.c`, `src/routes.c`) is tested
  with malformed, oversized and slow requests in the host suite.
- **A file that passes can still upset the console's own decoders.** The
  checks are about format and structure, not proof that every decoder
  handles a file safely. Since 2.18 they go through the whole file (see
  [What the checks cover](how-it-works.md#what-the-checks-cover-and-what-they-dont)),
  but a WebP's or video's compressed data and a font's glyph programs
  still reach the console unread.
- **A signature says who signed a theme, not that it is safe.** The name in it
  is whatever the signer typed; the code is what identifies the key. Someone
  can take a signature off a theme (it then says it isn't signed) or export
  another's theme under their own. The key is a file on the console
  (`/data/ps5-theme/signing`): anyone who can read the console's files, over
  FTP for example, can copy it and sign as you. **Stop signing**, then sign
  again, makes a new key.
- **Another program on the console with full rights** could get around the
  write guard, but such a program can write the system directly anyway.
- **Rest mode can make the system remove folders.** The plugin never writes
  outside its own folders, but an overlay of its own still in the home
  screen's sandbox as the system takes it down can lead the system to remove
  empty folders of the real `/user` (seen twice on 13.42: no home screen until
  a restart, which made them again). Since 1.88 the overlays come out as the
  home screen's exit begins, which narrows this; to rule it out, choose
  **No theme** before rest mode. See
  [Challenges](challenges.md#empty-folders-the-system-removed-at-rest-mode).
- **The connection isn't encrypted.** The manager is plain HTTP on your
  network: someone who can watch your network's traffic could see an allowed
  device's key and use it. Forget a device in **Settings › Devices** to make its key
  useless.
- **An allowed device stays allowed** until you forget it (or it is the one
  used least, when 32 are allowed); anyone using that browser can open the
  manager.
