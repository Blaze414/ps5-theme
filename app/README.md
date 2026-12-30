<p align="center">
  <img src="../docs/icon-rounded.png" alt="The Themes App icon" width="128">
</p>

# Themes App

Choose and apply a theme with the controller, on the console, with no phone and no browser. Version 1.19, title
PPSA97103, built on [ps5-homebrew-ui](https://github.com/BlackBearRevived/ps5-homebrew-ui) (the kit Streambert
Native runs on). It needs PS5 Themes 2.01 or newer, and carries 2.30, which it starts when none is running. To install it, see
[Themes App](../README.md#themes-app) in the main README.

![The Themes page: your themes in a row, the one in focus behind them, and a code that opens it in the manager on a phone](../docs/screenshots/app-themes.jpg)

Two pages, on L1 and R1:

- **Themes.** Your themes in a row, the focused one's picture behind it, Cross to apply. Beside it, a code to
  scan with a phone: it opens that theme in the web manager (or a new theme, on No theme). Triangle shows the
  theme full screen, on the home screen and in the Control Center (L1, R1), drawn by the app itself as the web
  manager draws it: your games and apps in the order you played them, the console's own pictures, icons and
  profile picture, the theme's pictures and font, the console's time. With PS5 Themes 2.03; with 2.02, the pictures
  the web manager kept (the Control Center's since 2.02). The Control Center's icons are the theme's own where it
  changes them (with PS5 Themes 2.13).
  When something fails, the reason stays at the bottom of this page until you dismiss it (Square) or apply a
  theme (since 1.13; an Activity page listed everything before).
- **Settings.** The web manager's settings, from the console: notifications, who can open the manager, storage,
  the plugin's log, updates from GitHub and versions; and the app's own, its background music (Sound).

| Applying | Settings |
|---|---|
| ![A theme being applied: what the console is doing, and how far it has got](../docs/screenshots/app-applying.jpg) | ![Settings, Sound: the app's background music, on](../docs/screenshots/app-settings-sound.jpg) |

These screens are drawn on a computer by `build.sh shots`, with a made-up address and device, the kit's own button
pictures in place of the console's, and Inter in place of the console's font.

Its buttons are the console's own icons, read from the plugin. Its interface sounds are Kenney's Interface Sounds
(CC0, [kenney.nl](https://kenney.nl)), and its move sound is Universfield's "UI Interface 03". Its background music is
AudioPapkin's "Atmosphere soundscape" (Settings, Sound turns it off). See [Sounds and music](#sounds-and-music).

When PS5 Themes isn't running as the app opens, the app starts it: it carries a copy of the plugin and, after about
three seconds with no answer, hands it to the jailbreak's payload loader on `127.0.0.1:9021` (etaHEN's, for one). If
there is no loader, or the plugin doesn't answer within a minute, it says so and Cross tries again. If PS5 Themes
stops while the app is open (stopped on purpose, or taken down by its own crash guard), the app doesn't start it by
itself: it says so, and Cross starts it. If an older PS5 Themes answers, Cross starts the app's copy, which takes
over from it until the console restarts.

## The rules

- **Works offline.** The app only talks to the plugin at `127.0.0.1:8095`, on the console itself. It needs no DNS,
  no Sony server and no internet setting. Fonts and code are inside the app. Pictures come from the plugin.
- **A remote control, nothing more.** The plugin does everything that touches the system. The app reads its
  status and asks it to apply or to change a setting. It writes one file of its own, whether its music plays
  (`/data/ps5-themes-app/settings.bin`, from 1.10), and the kit keeps a log in the app's own storage. No cache on
  disk. Close it at any time and nothing is
  left half done.
- **Starts only its own copy.** The plugin the app starts is the one it was built with: its SHA-256 is built into
  the app and checked before every start. The app starts it at most twice while it is open, so a plugin that keeps
  stopping isn't started over and over. The plugin decides if it may run: a copy started while another one is
  starting, or while a newer one runs, leaves it alone and exits (PS5 Themes 2.03 and newer).
- **Fixed, checked, timed.** The address is in the code, not a setting. The plugin must be 2.01 or newer. Every
  request has a timeout and a size cap, and an answer that is cut short or malformed counts as no answer.
- **Pinned.** The base image (digest), the compiler (version) and the kit (commit) are pinned, so the same
  sources build the same app.

## Layout

| File | What it does |
|---|---|
| `src/themes/json.cpp` | A small, strict JSON reader for the plugin's answers |
| `src/themes/plugin.cpp` | One request to the plugin (`ask`), and reading its status |
| `src/themes/link.cpp` | The thread that talks to the plugin: its answers, actions and what came of them (also sent to the console's log) |
| `src/themes/starter.cpp` | Starts the app's copy of the plugin: checks its SHA-256, hands it to the payload loader |
| `src/themes/qr.cpp` | QR codes (byte mode, versions 1 to 10) |
| `src/themes/svg.cpp` | Draws the console's button icons (the few shapes they use) |
| `src/screen/screen.cpp` | The two pages and what the buttons do on them |
| `src/main.cpp` | The console's side: display, controller, sounds and music, the music setting, the console's log |
| `tests/core_check.cpp` | Checks for `src/themes`, against a stand-in plugin; QR codes are read back with zbar |
| `host/shots.cpp` | Draws the pages on the PC, from answers saved from the plugin |
| `tools/make_presentation.js` | Makes the icon, the home-screen picture, the jingle and the interface sounds |
| `tools/check_scene.py` | Checks the live preview's numbers against the web manager's |
| `tools/check_imports.py` | Checks that every import of a build binds on your console, before a test on it |

## Building

```bash
./build.sh
```

Builds in Docker into `out/PPSA97103/`, the folder that goes to `/data/homebrew/PPSA97103/` on the console. It
carries the plugin this repository builds (`../build/ps5-theme.elf`, from `./build.sh` at its top), or the one
`PLUGIN_ELF` names. It needs the two sounds that aren't in the repository first (see
[Sounds and music](#sounds-and-music)).
`out/plain/eboot.bin` is the same program unsigned, for `tools/check_imports.py`.
For a release on GitHub, `out/Themes-App-<version>-install.zip` is the whole folder, for a first install (PS5 Themes
2.07 or newer installs it by itself where ShadowMountPlus runs, once), and `out/PS5ThemesApp-<version>.zip` is the
app's update: `PPSA97103/eboot.bin` and `PPSA97103/assets/`, which is all an update replaces (an update never writes
the app's `sce_sys` or `sce_module`).

```bash
./build.sh check
```

Runs the checks on Linux with the address and undefined-behaviour sanitizers.

```bash
./build.sh shots <answers> <out>
```

Draws the pages into `<out>` as PNG files, with Mesa's software OpenGL. `<answers>` holds what the plugin
answered (`status.json`, `settings.out`, `access.out`, `storage.out`, `log.out`, `preview/<id>`,
`icon/<iconid>`). They hold the console's own icons and your devices' names, so keep them outside the project.
Anything else is asked of a plugin at 127.0.0.1:8095: with `SHOTS_NETWORK=container:<name>` the screens run beside
a test plugin in that container (`../tests/host/run.sh serve`), and `SHOTS_LIVE=1` draws only the live
preview of its last theme.

```bash
python3 tools/check_scene.py
```

Checks that the live preview's numbers (positions, sizes, colours, the Control Center's icons) are still the web
manager's, in this repository.

## Sounds and music

`assets/pic0.dds` (behind the app's tile on the home screen, and while it starts) and `assets/snd0.at9` (a 20 s
piece that loops while the tile is focused) are made from code. The interface sounds in `assets/sfx/glass/` (one
per kind of press) are Kenney's Interface Sounds (CC0; the six used and the pack's licence are in
`assets/sfx/kenney/`) and, for a move, Universfield's "UI Interface 03" (`assets/sfx/`), set to the console's levels
by the same script:

```bash
node tools/make_presentation.js
```

It uses this repository's own BC7 and ATRAC9 encoders, and ffmpeg to read the sounds.

The background music, `assets/music/atmosphere-soundscape.ogg`, is AudioPapkin's "Atmosphere soundscape" made
ready once: 8.2 dB quieter (-18 LUFS, as the kit asks of its songs), 48 kHz Ogg Vorbis at libvorbis quality 0.4.
The app plays it on a loop, with a 1.5 s pause between plays.

The move sound and the music are under the
[Pixabay Content License](https://pixabay.com/service/license-summary/): free to use in the app, with no credit
required, but not to be handed out on their own. The release's app carries them; this repository doesn't, and
`build.sh` stops until they are in place:

1. Download [UI Interface 03](https://pixabay.com/sound-effects/ui-interface-03-277552/) into `assets/sfx/` (as
   `universfield-ui-interface-03-277552.mp3`) and run `node tools/make_presentation.js`, which writes
   `assets/sfx/glass/focus_01.wav` with the others.
2. Download [Atmosphere soundscape](https://pixabay.com/sound-effects/atmosphere-soundscape-302345/) and make the
   song with an ffmpeg that has libvorbis:

   ```bash
   ffmpeg -i audiopapkin-atmosphere-soundscape-302345.mp3 -af volume=-8.2dB -ar 48000 -ac 2 \
     -c:a libvorbis -q:a 4 assets/music/atmosphere-soundscape.ogg
   ```

## Known gaps

- Theme names in scripts other than Latin, Greek and Cyrillic (Japanese, for one) draw with gaps.
- A plugin the app started runs until the console restarts, like one started from a payload loader. To
  have the theme back right after a restart, keep starting PS5 Themes the way you do now (etaHEN's plugins folder
  or Payload Manager); the app only covers for it when it isn't running.
- The app keeps no history of its own: the plugin's log (Settings, Log) does.
- The preview is drawn at 1920 x 1080 like the app: pixel for pixel on a 1080p TV, scaled up on a 4K one, where the
  console's own screen is drawn at 4K.
- The app's own text is the console's SST (Roman and Medium, read from `/preinst/common/font` when it opens), with
  Inter for any character SST lacks; where SST can't be read it is Inter throughout. The preview's text is the
  theme's font, TrueType or OpenType (CFF), else the console's SST Light, as the web manager draws it.
- Its update (Settings, Software Update) installs only while it runs from `/data/homebrew/PPSA97103`: a copy
  elsewhere is updated by copying the new folder by hand.
- Its Control Center is in the console's own colours: a theme's colours for it (in its interface file) show in the
  web manager's drawing only.
- With PS5 Themes 2.02 or older it shows the pictures the web manager kept, made once the manager has opened after
  the theme changed, on a phone or computer.

## Why it is built this way

The reasons, the problems met and how it is checked are in the main documentation:

- [Design decisions](../docs/decisions.md#a-native-app-and-only-a-remote-control): why a native app, and why only a
  remote control; why offline at one fixed address; why it starts only its own copy of the plugin; why the preview is
  drawn twice and checked; how updates are checked; which sounds it may ship.
- [Architecture](../docs/architecture.md#the-themes-app): its parts, threads, limits, and what it asks of the plugin.
- [Challenges](../docs/challenges.md#an-app-the-console-wouldnt-start): an app the console wouldn't start, one that
  ran out of memory, a tile that kept its old picture, starting the plugin, and the console's look.
- [Testing](../docs/testing.md): `build.sh check`, `check_scene.py` and `check_imports.py`.

## References and credits

- [ps5-homebrew-ui](https://github.com/BlackBearRevived/ps5-homebrew-ui), by BlackBearReloaded (GPL-3.0-or-later):
  the kit the app is built on (drawing, sound, controller, packaging), with the
  [PS5 Payload SDK](https://github.com/ps5-payload-dev/sdk) and Sean Barrett's
  [stb](https://github.com/nothings/stb) (stb_truetype and stb_image) it brings.
- [ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus), by drakmor: installs the app from
  `/data/homebrew`. PS5 Themes finds it running the way it finds its own copy (its `find_pid_by_name`).
- etaHEN, by LightningMods and its contributors ([GronedWaffel's unified build](https://github.com/GronedWaffel/etahen-11.00-13.60)),
  and its ELF loader on port 9021, through which the app starts the plugin.
- Updates: modelled on [PS5SX2](https://github.com/Swordpdf/PS5SX2)'s updater, by Swordpdf (GPL-3.0); downloaded by
  the plugin with [Mbed TLS](https://github.com/Mbed-TLS/mbedtls), trusting Mozilla's certificate authorities as
  [curl's CA bundle](https://curl.se/docs/caextract.html) has them.
- [Inter](https://github.com/rsms/inter), by Rasmus Andersson (SIL Open Font License, `Inter-LICENSE.txt` beside the
  fonts): the app's text where the console's font can't be read.
- QR codes: ISO/IEC 18004, laid out as
  [Project Nayuki's QR Code generator](https://www.nayuki.io/page/qr-code-generator-library) does it; read back in the
  checks with [ZBar](https://github.com/mchehab/zbar).
- Sounds: [Kenney](https://kenney.nl)'s Interface Sounds (CC0); "UI Interface 03" by Universfield and "Atmosphere
  soundscape" by AudioPapkin, on [Pixabay](https://pixabay.com) (see [Sounds and music](#sounds-and-music)); the
  music made ready with [FFmpeg](https://ffmpeg.org/) and libvorbis.
- The look: measured on the console itself (13.42), from its own Settings and home screen and the pictures and
  sounds in its interface file, read with PS5 Themes. None of the console's files are in the app: its pictures,
  icons and fonts are read from the console while the app runs.
