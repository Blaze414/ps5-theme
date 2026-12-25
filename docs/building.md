# Building from source

Building the plugin and the tools, and where everything is in the source. Part of the [PS5 Themes](../README.md#documentation) documentation.

```bash
./build.sh
```

Produces `build/ps5-theme.plugin`, `build/ps5-theme.elf` and
`build/ps5-theme-stop.elf` in Docker, with
[ps5-payload-sdk](https://github.com/ps5-payload-dev/sdk) at commit `dfcd88c`
(after v0.50, for firmware 14.00 to 14.42), built from source, and LLVM 18
on Ubuntu 24.04. The `.plugin` file is the ELF with etaHEN's plugin header:
`etaHEN_PLUGIN`, the title ID `THEM00001` and the version
(`tools/make_plugin.py`).

The manager's page is written as separate style sheets and scripts
(`web/css/`, `web/js/`); `web/index.html` lists them in order, and
`tools/bundle_page.py` joins them into one page in `build-meta/`. That page and
the ATRAC9 module are built into the plugin twice: as they are, and compressed
with `gzip -9 -n`, for browsers that take gzip. `build-meta/` is made by the
build and never committed. `sources.mk` lists what the plugin is built from, for
both the PS5 build and the test rig.

## What the ELF says about itself

Since 1.73 the ELF (and so the `.plugin`, which wraps it) carries its own
description, for any loader or tool to read without running it: two
sections the console never loads, so they take no memory.

- `.ps5meta.json`: UTF-8 JSON, schema 1: `id` (`ps5-theme`), `name` (PS5
  Themes), `version`, `title_id`, `author` (Blaze414), `description`,
  `homepage`, `license` (GPL-3.0-or-later) and `icon` (the section below).
- `.ps5meta.icon`: the logo, the Themes App's icon as a 512 × 512 PNG (also the Themes tile's).

`tools/payload_meta.py` writes the JSON from the Makefile's version as the
plugin builds (`src/meta.c` places both), and the build checks the finished
ELF has both, unchanged and not loaded into memory, or fails. To read them:

```bash
llvm-objcopy -O binary --only-section=.ps5meta.json build/ps5-theme.elf meta.json
```

## System calls the SDK gets wrong

A few functions of the SDK's libc (`openat`, `mkdirat`, `fstatat`,
`renameat`, `unlinkat`, `linkat`, `symlinkat`, `readlink`, `statfs`,
`getfsstat`, `nmount`, `unmount` and others) make the system call
themselves and return whatever the kernel hands back. On a failure that is the
error number, as if it were the result, and `errno` stays as it was: `openat`
of a missing file returns 2, which reads as an open file. Since 1.88 the
plugin makes these calls through its own (the end of `src/platform.h`,
`src/platform_ps5.c`), which report a failure as -1 with `errno`. The build
disassembles both ELFs and fails if anything else calls one of the SDK's
(`tools/check_syscalls.py`), naming the function and the call to add. See
[Challenges](challenges.md#failures-that-looked-like-results) for what it
broke.

## PS5 Payload Manager's repository

PS5 Payload Manager shows a payload's logo, name, version, author and
description only for one installed from a repository; for one installed by
hand it shows the file's name. `tools/payload_meta.py repo` writes the two
files of a repository for a release: `repository.json` (the payload, its
version, SHA-256 and the release's download address) and `icons.json` (the
logo at 128 × 128, `assets/icon-128.png`):

```bash
python3 tools/payload_meta.py repo build/ps5-theme.elf THEM00001 1.80 pldmgr
```

They are made again for each release, from the very file attached to it
(Payload Manager checks every download against the SHA-256). Added as a
source in Payload Manager (**Settings → Manage Sources**), the repository
offers each new release as an update.


## Continuous integration

GitHub Actions (`.github/workflows/ci.yml`) runs on every push to main and
every pull request:

- the [unit tests](testing.md) of every module under AddressSanitizer and again under ThreadSanitizer, and of the page
  in Node;
- the [end-to-end tests](testing.md), in a privileged container with real
  mounts, again with mounts emulated, and again under ThreadSanitizer, which
  stops at the first data race between threads;
- the write guard raced for 30 seconds by a thread swapping a folder for a
  link to one outside (`tests/fsguard/run.sh`): nothing may land outside;
- the codec cross-checks: the ATRAC9 encoder, decoder and validator against
  LibAtrac9 and FFmpeg, and the zstd decoder against the reference `zstd`;
- every parser fuzzed for 30 seconds (libFuzzer, AddressSanitizer, UBSan),
  any finding attached to the run;
- the PS5 build, which fails if the plugin calls one of the SDK's system
  calls that hide a failure (see
  [System calls the SDK gets wrong](#system-calls-the-sdk-gets-wrong)), its
  three files and their SHA-256 sums attached to the run;
- two more builds from nothing, which must be byte for byte the same (see
  [Reproducible builds](#reproducible-builds));
- the Themes App's checks (`app/build.sh check`, see
  [Testing](testing.md)); the app itself is not built there;
- `tools/check_repo.py`: every local link and heading link in the README and
  the docs resolves, and the version is the same in the Makefile, the
  plugin, the README and the tests.

The same checks run by hand: `tests/host/run.sh` (and `emulated`, `tsan`),
`tests/fsguard/run.sh`, `tests/atrac9/run.sh`, `tests/fuzz/run.sh`, `./build.sh` and
`python3 tools/check_repo.py`.

## Reproducible builds

The same source gives the same files, byte for byte, on any machine with
Docker, today or later, so anyone can check that a release is exactly what
its source builds. Everything that decides the output is pinned in the
`Dockerfile`: the Ubuntu image by its digest, the compiler, linker and `make`
by their exact versions (Ubuntu 24.04's own, which stay in its archive), and
the PS5 Payload SDK and Mbed TLS (since 2.03) by their checksums, so a changed
download stops the build. The list of certificate authorities the updates
check GitHub against is in the repository (`assets/cacert.pem`, curl's copy of
Mozilla's, dated in its header).
The pins came after 1.80 was released; built with them, 1.80's source gives
its published files exactly. Nothing in the build reads the time: the
compressed page is made with `gzip -n`, and the ELF's description holds only
the version.

To check a release:

```bash
tools/verify-release.sh v1.80
```

It checks out the tag in a separate worktree, builds it from nothing, downloads
the release's three files and compares them. For 1.80 every file is the same
(the plugin `91b8143a…`, the ELF `e27473f0…`, the stop tool `90a1ee92…`), and
the CI builds every push twice from nothing and fails if the builds differ.

## The Themes App

The app (`app/`) is built separately, on
[ps5-homebrew-ui](https://github.com/BlackBearRevived/ps5-homebrew-ui) at a
pinned commit, and carries the plugin built above:

```bash
./build.sh && app/build.sh
```

Its move sound and music are Pixabay's and not in the repository: get them
first, as [its README](../app/README.md#sounds-and-music) says.
`app/build.sh check` runs the app's own checks; `app/build.sh shots` draws its
screens on the computer.

A release carries five files: the plugin's three, the app's update
(`PS5ThemesApp-<version>.zip`, which the updater looks for) and the app's
first install (`Themes-App-<version>-install.zip`, the whole `PPSA97103`
folder, which the plugin installs by itself where ShadowMountPlus runs).
Both app zips' names are what the plugin looks for: keep them. `tools/verify-release.sh` rebuilds the plugin's three; the app's
folder rebuilds the same too, but its zip files record the files' times.

## Project layout

| Path | What |
|---|---|
| `src/main.c` | Start-up, the plugin's threads, and the engine's main loop |
| `src/apply.c`, `src/apply_internal.h` | The theme engine: stock copies, staging, overlays, checks, re-apply at start |
| `src/watch.c` | New views the system makes after an apply, covered; an app that keeps restarting with the theme on |
| `src/status.c` | What the engine is doing (the applied theme, progress, the last outcome) and the chosen theme |
| `src/theme.c` | What a theme is: its name and `theme.ini`, its music settings, the system folders it may change |
| `src/diag.c` | What the plugin found on the console, written to its dump folder |
| `src/config.h` | The version, the port and every path the plugin uses |
| `src/shellui.c` | The home screen's lifecycle: its process found and watched, its sandbox emptied when it exits, nothing in a sandbox while it restarts |
| `src/mounts.c` | The record of the overlays the plugin mounted |
| `src/prefs.c` | The settings that aren't a theme's: which notifications the console shows |
| `src/access.c`, `src/sha256.c` | Who may open the manager: the console's own network, devices allowed with a code, their keys kept as hashes |
| `src/http.c` | The web server: connections, workers, answers, the embedded page |
| `src/routes.c` | Every route of the API, and who may ask for it |
| `src/api_*.c`, `src/api.h` | The API's answers, one file per area: themes, files, parts, icon style, mix, the console's files, diagnostics, the plugin |
| `src/store.c` | Themes' folders as the manager changes them, and the copy Discard puts back |
| `src/upload.c` | Uploads: received, checked, placed into a theme |
| `src/build.c` | What a file of ps5-theme is: its version, and whether it matches its seal |
| `src/handover.c` | One running copy at a time, and handing over to the next through the ELF loader |
| `src/installed.c` | The copies (and stop tools) the console starts, brought up to date |
| `src/update.c` | Updating: which newer copy to take, its trial, and when it is trusted |
| `src/software.c`, `src/https.c`, `src/tls_config.h` | Updates from the newest GitHub release: the release read and checked, downloads over Mbed TLS, the app's files put in place |
| `src/running.c` | Finding the running copy, and asking it over its own web port (shared with the stop tool) |
| `src/autostyle.c` | The icon styler: games installed later styled in the theme's icon style |
| `src/gamebg.c` | One background for every game: its textures, the games each apply puts it behind, games installed later |
| `src/meta.c` | The ELF's own description and logo, in sections the console never loads |
| `src/fsguard.c` | The write guard and file helpers (atomic writes, linked copies), each write made in the folder it checked |
| `src/policy.c` | What can be themed, and the checks for each kind of file |
| `src/verify.c` | Image header parsing |
| `src/svg.c` | SVG pictures: the subset the console's own use, parsed |
| `src/rco.c` | Interface resource file checks |
| `src/font.c` | The check a replacement font must pass |
| `src/jpeg.c` | The check of a whole JPEG, every block decoded |
| `src/video.c` | The check a replacement MP4 must pass |
| `src/signing.c` | Signatures on exported themes: the console's key, signing, checking |
| `src/png.c`, `src/inflate.c` | PNG pictures checked against the console's own, and the inflate they need |
| `src/texture.c` | DDS texture checks |
| `src/zstd.c` | Zstandard decoder with XXH64 |
| `src/atrac9.c`, `src/atrac9_tables.h` | ATRAC9 checks and codebooks |
| `src/tile.c` | The Themes tile |
| `src/session.c` | How the last session on the console ended, and leaving the theme off after a crash |
| `src/crash.c`, `src/log.c` | Crash reports, logging and notifications |
| `src/platform_ps5.c`, `src/platform.h` | Everything specific to the console, and the system calls the SDK's libc gets wrong |
| `web/index.html` | The manager's page: its markup, and its style sheets and scripts in order |
| `web/css/`, `web/js/` | The manager's style sheets and scripts by area: library, editor, music editor, previews, settings |
| `web/js/lib/` | The page's parts with no page in them, which the tests run too: resource files, BC7 and zstd encoders, SQLite reader, home screen layout |
| `web/atrac9.js` | ATRAC9 encoder and decoder (also the Web Worker) |
| `tools/stop/` | `ps5-theme-stop.elf`: stops the plugin and leaves the theme on |
| `tools/klog/` | `ps5-klog.elf`: the kernel log on TCP port 3232, for finding out what the system does |
| `tools/fonts/` | `ps5-fontscan.elf`: lists the font files each process has open or mapped, read-only, for the font test |
| `tools/assetwatch/` | `ps5-assetwatch.elf`: for two minutes, logs the files the home screen and the web renderer map and unmap, read-only, to find where something on screen is loaded from |
| `tools/docshots.mjs` | The manager's screenshots in `docs/screenshots/`, taken from a console's manager in a headless Chromium, read-only (every request that would change something is refused), with the console's own pictures, games' icons and the system tiles' styled icons (made from the console's own) shown as stand-ins |
| `tools/payload_meta.py` | The ELF's description, its check, and the PS5 Payload Manager repository files |
| `tools/seal.py` | Writes the SHA-256 of the whole program into it, or checks it (`check`) |
| `tools/check_syscalls.py` | Fails the build if anything calls one of the SDK's system call functions that hide a failure |
| `tools/check_includes.py` | Checks each C file includes the headers it uses and no others, and that every declared function exists |
| `tools/bundle_page.py` | Joins the manager's style sheets and scripts into one page |
| `tools/verify-release.sh` | Rebuilds a release from its tag and compares it with the published files (see [Reproducible builds](#reproducible-builds)) |
| `tools/` | Table generator, icon generator, plugin packer, repository checks (`check_repo.py`) |
| `app/` | The Themes App (see [its README](../app/README.md)): `src/screen/` its pages, `src/themes/` what talks to the plugin, `tests/` its checks, `host/` its screens on the computer |
| `.github/workflows/ci.yml` | The tests, the codec checks, the fuzzing, the build, the reproducible build, the app's checks and the repository checks on every push |
| `.github/ISSUE_TEMPLATE/`, `.github/pull_request_template.md` | The forms for bug reports and hardware test reports, and the checklist for a pull request |
| `CONTRIBUTING.md`, `docs/architecture.md`, `docs/decisions.md` | For contributors: the rules, the map of the code, and the reasons behind it |
| `tests/host/` | End-to-end tests and the fake console (`rco_fixture.py` builds resource files) |
| `tests/unit/` | Unit tests: one program per module of `src/`, `web.js` for the page, `page.mjs` for the page in a browser, `coverage.py` for what they ran |
| `tests/atrac9/`, `tests/zstd/` | Codec cross-checks |
| `tests/fsguard/` | The write guard raced by a thread swapping folders for links |
| `tests/fuzz/` | Fuzzing the parsers |
| `examples/sample-theme/` | A minimal theme |
