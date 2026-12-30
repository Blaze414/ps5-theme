<p align="center">
  <img src="docs/icon-rounded.png" alt="The PS5 Themes logo" width="128">
</p>

# PS5 Themes (ps5-theme)

Custom home-screen themes for jailbroken PS5 consoles on firmware 13.60 and
below, as an [etaHEN](https://github.com/GronedWaffel/etahen-11.00-13.60)
plugin or a standalone payload, with an app on the console to choose them.
Change the home screen's backgrounds, icons, sounds, fonts and home music,
keep as many themes as you like, and switch between them with the
controller in the [Themes App](#themes-app), or from a phone or a computer.
The plugin never writes the system: every theme is a
read-only overlay held in memory, so the console is stock again the moment
the plugin stops, and the plugin puts your theme back each time etaHEN starts.
(One way the system can still lose folders, at rest mode, is described under
[Rest mode](#what-it-does).)

![A theme on the console: Yakuza 0's home background and font, and the icon style on every tile of the home row, the console's own All Apps tile too](docs/screenshots/console-home.jpg)

![The theme library](docs/screenshots/library.png)

Version 2.30. Themes App 1.19. Developed and tested on a PS5 with firmware
13.42, with etaHEN 2.5B (unified build) and on its own from PS5 Payload
Manager; the builds since 2.05 with Payload Manager and OnionHEN (1.0.0-beta10).

> **About the screenshots.** They were taken from the author's own console.
> The test themes in them use Peanuts and Yakuza 0 artwork, and the games
> shown in the photos use their publishers' artwork; all of it belongs to its
> rights holders and is not part of this project. In the manager's screenshots
> the console's own pictures (its interface icons and artwork) and games' and
> apps' icons are shown as plain striped stand-ins on purpose, and so is the
> profile picture: system files and your account stay on the console. A
> theme's card shows its own background. The photos of the
> console's screen show its interface as it appears. The Themes App's
> screens are drawn on a computer by the app's own code (`app/build.sh shots`),
> with a made-up address and device, plain discs in place of the console's
> button icons, and Inter in place of the console's font.

## Contents

- [What it does](#what-it-does)
- [Requirements](#requirements)
- [Install](#install)
- [Running without etaHEN](#running-without-etahen)
- [Themes App](#themes-app): choosing and applying themes with the controller
- [Your first theme](#your-first-theme)
- [Documentation](#documentation): the guides and the technical pages in [`docs/`](docs/)
- [Firmware support and known limits](#firmware-support-and-known-limits)
- [Removing](#removing)
- [Development Approach](#development-approach)
- [Acknowledgements](#acknowledgements)
- [Licences and trademarks](#licences-and-trademarks)

## What it does

- **On the home screen, and a web manager.** Where
  [ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus) runs, the
  plugin installs the **Themes App** by itself; without it, or until the app
  is installed, a **Themes** tile opens the manager in the console's browser. The same manager works from any
  phone or computer on your network at `http://<console-ip>:8095`, once you
  have allowed it with a code the console shows (see
  [Settings › Devices](docs/manager.md#devices)).
- **Themes App** (new with 2.05). Choose and apply a theme with the
  controller, see it full screen first, follow what was done and change the
  manager's settings, with no phone and no browser (see
  [Themes App](#themes-app)).
- **Build a theme from parts.** Pick a part from the list, as in the
  console's Settings, and add a file: background, icons, home music, system
  sounds, fonts, animations, video, textures and other images, the home
  screen's own tiles and the interface's icons. Each part in the list shows
  a small picture of what the theme puts there, and Previous, Next and the
  browser's Back step between parts.
- **Icon style.** Give every game's and app's icon one look: its own icon in
  a circle, rounded square, hexagon or other shape over a colour, the
  theme's background or a picture of yours, and the home screen's own tiles
  (PlayStation Store, Game Library, Media Gallery and the rest) with them.
  Games installed later are styled
  by the plugin itself once their install is over, and a game installed again
  gets the theme's pictures back by itself (see
  [Games and apps](docs/manager.md#games-and-apps)).
- **One background for every game.** Show the theme's background, or a picture of
  yours, behind every game and app on the home screen, games installed later
  included (see [One background for every game](docs/games-and-apps.md#one-background-for-every-game)).
- **Game and app icons.** Change the icon, background and logo of any
  installed game or app, homebrew and PlayStation Network artwork included.
  The Game Library shows them at once, and the home screen after rest mode;
  games and apps keep starting as before (see
  [Changing game and app icons safely](docs/challenges.md#changing-game-and-app-icons-safely)).
- **Any file, fitted for you.** One image fills every size of an asset. Any
  audio file is converted to the exact format and loudness of the sound it
  replaces, including the console's ATRAC9 home music. The browser does this,
  and the console checks every file again.
- **Appearance themes.** Replace the Control Center's bottom panel, the
  corner piece by the clock and the home screen artwork of the PlayStation,
  PlayStation 2, 3 and 4 themes, with placement and see-through parts, and a
  preview drawn from the very textures the console will use (see
  [Appearance themes](docs/appearance-themes.md)).
- **Interface icons, still and moving.** Your own pictures for the icons of
  the menus, Settings and the Control Center, and for the 42 that move:
  batteries charging, downloads, Wi-Fi connecting and so on (see
  [Interface icons that move](docs/manager.md#interface-icons-that-move)).
- **Fonts.** Replace the text fonts the home screen and Settings draw with,
  for the home screen only (see [Fonts](docs/fonts.md)).
- **Home music editor.** Pick the part of a song to use, an optional loop
  part, the order they play in, how the joints sound and the loudness, then
  hear it before you apply it. Or make a [playlist](docs/home-music.md#playlists)
  of up to 8 songs that play one after another.
- **Wake-up sound.** Replace the sound the console plays as it wakes from
  rest mode (see [The wake-up sound](docs/home-music.md#the-wake-up-sound)).
- **Interface sounds.** Replace the sounds of moving between items,
  selecting, going back and the rest, and the PlayStation 1 to 4 Appearance
  themes' own, from any audio file, written in Sony's own sound format and
  layout (see [Sounds](docs/manager.md#sounds)).
- **Preview pictures.** Each theme's card shows its background, or any
  picture you choose, so you can tell themes apart at a glance.
- **Save and Discard.** Changes are kept as unsaved until you save them, and
  Discard puts the theme back as it was.
- **Clear progress.** Applying shows what the console is doing and how far it
  has got.
- **Mix and match.** Make a new theme from parts of the ones you have: each
  part, or each element of it (a background area, a game's icon, one
  interface sound), taken from the theme you choose (see
  [Mix and match](docs/manager.md#mix-and-match)).
- **Library tools.** Duplicate, export to a `.zip`, import a `.zip` or a folder
  (drag it in), and delete.
- **Updates from GitHub.** Settings, Software Update, in the manager or the
  app, finds the newest release and installs the plugin and the app, each
  file checked against the checksum GitHub lists (see
  [Updates from GitHub](docs/how-it-works.md#updates-from-github)).
- **Comes back by itself.** The applied theme is put back every time etaHEN
  starts the plugin, after a reboot or an update. Only **No theme**
  stops it.
- **Careful after a crash.** If the console went down with a theme on, the
  theme stays off at the next start until you put it back (since 2.23, see
  [After a crash of the console](docs/how-it-works.md#after-a-crash-of-the-console)).
- **Leaves room for the console.** The plugin keeps 1 GB of the console's
  storage free for its own saves and records, and refuses a file that would
  eat into it (see
  [When the console's storage is nearly full](docs/manager.md#when-the-consoles-storage-is-nearly-full)).
- **Rest mode.** Nothing of a theme goes into the home screen while the
  console is starting it, nor into any app's sandbox while the home screen
  restarts, and all of it comes out as the home screen begins to close (since
  1.88), the plugin crashing included (see
  [A home screen that never came back](docs/challenges.md#a-home-screen-that-never-came-back)
  and [A console that didn't wake (again)](docs/challenges.md#a-console-that-didnt-wake-again)).
  That was a race with the system, and the plugin lost it: twice on 13.42,
  before 1.88, the system removed empty folders of `/user` and the console
  didn't come back from rest mode until it was restarted, which made them
  again, and the kernel log caught it removing folders again on 1.97. Since
  1.99 the game icons, the overlays in the home screen's view of `/user`, come
  out as soon as the system begins closing it, a few seconds earlier (see
  [Empty folders the system removed at rest mode](docs/challenges.md#empty-folders-the-system-removed-at-rest-mode)).
  Until that is confirmed on more consoles, choose **No theme** before rest
  mode to rule it out. If the console ever
  doesn't wake, hold its power button until it beeps twice and switches off,
  then start it: the theme comes back with the plugin. Send the log (the
  manager's Settings, then **Log**) with what happened.
- **Never writes the system.** Nothing under `/system` or `/system_ex` is
  opened for writing, only media files can be themed, and every file is
  checked against the system file it replaces (see
  [what the checks cover](docs/how-it-works.md#what-the-checks-cover-and-what-they-dont)).

## Requirements

- A PS5 on firmware 13.60 or below, jailbroken, running etaHEN or any
  jailbreak with the standard ELF loader (see
  [Running without etaHEN](#running-without-etahen)). Tested on 13.42 with
  [etaHEN 2.5B unified](https://github.com/GronedWaffel/etahen-11.00-13.60/releases/tag/v2.5B-unified.1),
  which covers 11.00 to 13.60 except 11.40.
- A phone or computer on the same network is the easiest way to add files.
  The console's own browser works for applying and switching themes.
- To build from source: Docker. Nothing else on the host.

## Install

1. Copy `ps5-theme.plugin` to `/data/etaHEN/plugins/` on the console.
2. Turn on auto-start, so it runs whenever etaHEN runs. Either:
   - create an empty file `/data/etaHEN/plugins/ps5-theme.plugin.auto_start`, or
   - turn on auto-start for it in the etaHEN Toolbox plugin list.
3. Start it from the Toolbox, or jailbreak again.

On its first start the plugin lists the home screen's own assets (before any
theme is mounted), starts the manager on port **8095**, adds the **Themes**
tile, and shows a notification with the address to open from a phone or
computer.

**Updating:** copy the new `.plugin` file over the old one in
`/data/etaHEN/plugins/`. The console says "PS5 Themes update ready": put it in
rest mode and wake it, and about 20 seconds later the new version takes over.
Your theme stays on. Restarting the console finishes the update too. An open
manager page reloads itself with the new version. (From 2.10, 2.11 or 2.12,
restart the console once: those don't update after rest mode.) A newer
`ps5-theme.elf` or `.plugin` in `/data/ps5-theme/update/` works the same way,
with or without etaHEN. Once the new version has run for 2 minutes (since 2.15), it also takes the place of
the older copies installed in etaHEN's plugin folder and PS5 Payload
Manager's payload folders, so the next start runs the new version too, and
then the file in the update folder is removed (since 1.62). An older
`ps5-theme-stop.elf` there is replaced with the one of the new version too
(since 1.93), so the two always match.

**If an update goes wrong** (since 2.15): a damaged or incomplete file is never
started. A new version that stops within its first 2 minutes, or takes the
console down, isn't started again by itself: after a restart the version you
had comes back and says so. That needs the older version still in place where
your loader starts it, so put updates in `/data/ps5-theme/update/` rather than
over the old file. To give the new version another try, copy it there again.

**Updating from the app** (since 2.03): Settings, Software Update, in the
Themes App looks at the newest release on GitHub and installs it: the app
first, then the plugin, which hands over as above. See
[Updates from GitHub](docs/how-it-works.md#updates-from-github) for what is
checked.

**If the manager can't be reached:** start ps5-theme again (from the Toolbox
or PS5 Payload Manager). The new copy takes over from the running one even
when that one doesn't answer, and keeps your theme. (Since 2.03 it waits
until the running copy has had 2 minutes to start, and never replaces a
newer one.) If that doesn't help,
start `ps5-theme-stop.elf` from a payload loader or PS5 Payload Manager, then
start ps5-theme again. It stops the running copy and leaves your theme on the
screen, apart from the games' and apps' pictures until ps5-theme runs again
(see [Stopping without a restart](docs/how-it-works.md#stopping-without-a-restart)). No restart
is needed in either case. While the home screen is using your theme's font,
the plugin doesn't stop (since 1.97): taking the font out then has crashed
the console. Starting ps5-theme again still takes over.

## Running without etaHEN

The plugin doesn't need etaHEN, only a jailbreak: a kernel exploit and the
standard PS5 ELF loader (port 9021) that ps5-payload-sdk programs run under.
It gets its own privileges, and everything else is its own code. Every
release has both files, which contain the same program:

- `ps5-theme.elf`: for any ELF loader, such as
  [PS5 Payload Manager](https://github.com/itsPLK/ps5-payload-manager);
- `ps5-theme.plugin`: for etaHEN, the same program with etaHEN's header.

**With PS5 Payload Manager:**

- **Install it from its repository** (from 1.73 on): in Payload Manager,
  **Settings → Manage Sources**, add
  `https://raw.githubusercontent.com/Blaze414/ps5-theme/main/pldmgr/repository.json`.
  PS5 Themes then shows with its logo, version, author and description, and
  each new release appears as an update (see
  [Building](docs/building.md#ps5-payload-managers-repository)).
- **Or start it by hand:** put `ps5-theme.elf` in a folder under
  `/data/pldmgr/payloads/` (or import it from USB) and launch it from the
  manager. It then does everything it does under etaHEN: the web manager,
  the Themes App or tile, and putting the selected theme back.
- **Start it after every jailbreak:** add it to the manager's autoload list.
- **Update it:** put the newer `ps5-theme.elf` in `/data/ps5-theme/update/`
  (or replace the installed one). Within about 20 seconds the running copy
  finds it, starts it through the ELF loader and hands over, keeping your
  theme on the screen. The new version then takes the place of the copy
  Payload Manager starts (`/data/pldmgr/payloads/local/ps5-theme/` on newer
  versions of Payload Manager), so autoload starts the new version next
  time; copies in `/data/OnionHEN/payloads/` are brought up to date too. Every build carries its version inside the program, which is how a
  plain `.elf` is recognised.

**Keeping both as a backup:** you can set up `ps5-theme.elf` in Payload
Manager and `ps5-theme.plugin` with auto-start in etaHEN at the same time.
Only one copy ever runs: when the second one starts, it finds the first, and
it exits if it isn't newer or takes over if it is. So whichever way starts
first, you get one copy, and the newest one.

**What's different without etaHEN:** nothing starts it at boot unless your
jailbreak or Payload Manager does. Both ways have been run on a PS5 with
13.42: `ps5-theme.elf` from PS5 Payload Manager, and `ps5-theme.plugin` from
etaHEN. If something works differently on your setup, the log (Settings › Log) says
what happened.

## Themes App

![The Themes App: your themes in a row, the one in focus behind them, and a code that opens it in the manager on a phone](docs/screenshots/app-themes.jpg)

An app on the home screen for your themes, used with the controller. Two
pages, on L1 and R1:

- **Themes:** your themes in a row. Cross applies the one in focus;
  Triangle shows it full screen first, on the home screen and in the Control
  Center. The code beside it opens that theme in the manager on your phone.
- **Settings:** the manager's notifications, who can open it, storage, the
  plugin's log, updates from GitHub, and the app's background music.

It talks only to the plugin, on the console itself, so it works with the
internet off. When the plugin isn't running, the app starts the copy it
carries.

**Install.** It needs [ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus),
which adds the apps in `/data/homebrew/` to the home screen (tested with
1.7beta12). Where it runs, PS5 Themes (2.07 or newer) installs the app by
itself the first time it starts: it downloads `Themes-App-<version>-install.zip`
from the newest release, checked as its updates are, and the **Themes App**
tile shows on the home screen within about 15 seconds. It does this once: an
app you delete isn't put back. Without ShadowMountPlus, or while the app isn't
there (offline, with its automatic updates turned off, or deleted), the
**Themes** tile opens the manager instead. To install the app by hand:

1. Unzip `Themes-App-<version>-install.zip` from the release.
2. Copy its `PPSA97103` folder to `/data/homebrew/` on the console.

**Updating:** in the app, Settings, Software Update. Or copy the new
`PPSA97103` folder over the old one.

| Applying | Settings |
|---|---|
| ![A theme being applied: what the console is doing, and how far it has got](docs/screenshots/app-applying.jpg) | ![Settings, Sound: the app's background music, on](docs/screenshots/app-settings-sound.jpg) |

How it is built and what it may do: [`app/README.md`](app/README.md).

## Your first theme

1. Open `http://<console-ip>:8095` on a phone or computer, or the
   **Themes** tile where there is one. The first time on a phone or
   computer, press **Show a code on the console** and type the six digits
   the console shows.
2. Press **New theme**, give it a name, keep **Nothing yet** and press **Create**.
3. Its edit page opens. Choose **Background** in the list and drop in a
   picture. Add home music, icons or sounds the same way. The guides to
   [backgrounds](docs/backgrounds.md) and [home music](docs/home-music.md)
   go step by step.
4. Press **Save** in the bar at the bottom, then **Apply**.
5. Give it a few seconds. The home screen may show the console's own look
   for a moment while it switches.
6. **To hear new home music,** move to a game or app on the home screen that
   has its own music, so the console switches to that music, then come back.
   The console keeps playing the music it already had loaded and only picks
   up the theme's music when it starts the home music again.

To change only the music, make a theme with just **Home music**. Everything
else stays stock.

## Documentation

<a id="appearance-themes"></a><a id="fonts"></a><a id="tests-on-the-console"></a><a id="changing-game-and-app-icons-safely"></a>

| Page | What's in it |
|---|---|
| [Backgrounds](docs/backgrounds.md) | Changing the home screen's backgrounds: a step-by-step guide, where each background is used, what it needs, and how they are made |
| [Home music](docs/home-music.md) | Giving the home screen your own music (one song or a playlist): a step-by-step guide to the music editor, when you hear it, what it needs, and how it is made; and your own [wake-up sound](docs/home-music.md#the-wake-up-sound) |
| [Changing game and app icons](docs/games-and-apps.md) | Installed games' and apps' icons, backgrounds and logos; the console's own tiles; interface icons |
| [Appearance themes](docs/appearance-themes.md) | The Control Center's panels and the home screen artwork of the PlayStation 1 to 4 themes: a step-by-step guide, what it needs, how it depends on the anniversary assets, and how they are made and stored |
| [Fonts](docs/fonts.md) | Replacing the console's text fonts, and which ones the home screen uses |
| [A tour of the manager](docs/manager.md) | Every page and control of the web manager |
| [How it works, and why](docs/how-it-works.md) | Overlays instead of writing the system, sandbox views, checks, staging, updating and stopping |
| [Theme format](docs/theme-format.md) | What a theme folder and its export contain |
| [Challenges and how they were solved](docs/challenges.md) | The problems met on the console and their solutions, including [changing game and app icons safely](docs/challenges.md#changing-game-and-app-icons-safely) and [finding the Appearance artwork](docs/challenges.md#the-appearance-themes-artwork) |
| [Testing](docs/testing.md) | The automated tests, the [tests on the console](docs/testing.md#tests-on-the-console), and [each problem found on the console with the test that keeps it fixed](docs/testing.md#problems-found-on-the-console-and-the-tests-that-keep-them-fixed) |
| [Testing on your own console](docs/hardware-testing.md) | Trying a release on your PS5: the steps, what you should see, how to get back if something goes wrong, and how to report it |
| [Building from source](docs/building.md) | Building the plugin and the tools, [checking that a release is exactly what its source builds](docs/building.md#reproducible-builds), and the project layout |
| [Security](docs/security.md) | Who can reach the plugin, what protects the system, fuzzing, [reporting a security problem](docs/security.md#reporting-a-security-problem) |
| [Architecture](docs/architecture.md) | For contributors: the parts, threads and locks, what the plugin keeps on the console, applying a theme step by step, and what happens when something fails |
| [Design decisions](docs/decisions.md) | The hard choices, each with what forced it, what else was considered and what it costs |
| [Themes App](app/README.md) | The app on the console: its pages, the rules it keeps, how it is built and checked, its sounds and music |
| [Contributing](CONTRIBUTING.md) | The rules no change may break, how to make and test a change, and how to report bugs |

Links to this page's old sections (from earlier release notes) land here;
the table says where each one is now.

## Firmware support and known limits

- Built for firmware up to 13.60; tested on 13.42 only.
- On other firmware, the asset list, sandbox views and tile registration are
  all discovered on the console, but they haven't been tried there. If a
  theme doesn't show, leave and re-enter the home screen, or jailbreak again;
  the theme is put back at start either way.
- New home music is heard only once the console starts its home music again:
  move to a game or app that has its own music, then come back (see
  [Home music](docs/home-music.md#when-you-hear-it)). Its position is kept by the console (see
  [Music that starts part-way through](docs/challenges.md#music-that-starts-part-way-through)).
- After rest mode, the plugin covers the new views ShellUI's restarted apps
  make (see [Stock again after rest mode](docs/challenges.md#stock-again-after-rest-mode)). An
  app that read its background before the overlay arrived may show stock
  until it reloads; **Apply again** brings it back at once. etaHEN's own Toolbox
  stopping after rest mode is outside this plugin.
- Background and icon sorting is by file name. Anything it misses is under
  **Other images**.
- The home screen's layout can't be themed (it is code). Its colours are in
  the interface's palettes: **Edit colours** changes the widgets, the Control
  Center, the button hints, the text and the accent (see
  [Colours](docs/appearance-themes.md#colours)).
- The sound when the console is switched on plays before the jailbreak, so a
  theme can't change it. The sound as it wakes from rest mode can.
- Interface pictures: the console reads its resource files when the
  interface starts, so changed ones show after rest mode or a restart. The
  numbered test drew nothing beside the **Games** and **Media** tabs on 13.42.
- **With OnionHEN, turn off Unlock HFR/VRR attributes** (Game Tools, 120Hz &
  HFR/VRR), then restart the console. With it on, the author's console shut
  down as a game started, and the console's crash report points into the code
  that option adds. What damaged that code isn't known, and PS5 Themes was
  running too, so it isn't ruled out (see
  [A shutdown as a game starts](docs/challenges.md#a-shutdown-as-a-game-starts)).
- etaHEN's plugin **Stop** ends the plugin at once, with no chance to tidy
  up: overlays stay until you choose **No theme** in the library, start the
  plugin again, or reboot. It also can't put the plugin's root folder back
  as it ends (see [Challenges](docs/challenges.md#a-panic-at-the-fourth-exit)),
  so after stopping it that way a few times, restart the console. With games' icons in the theme, choose
  **No theme** (or use `ps5-theme-stop`) before stopping it that way: an
  overlay left in the home screen's own folders when it restarts at rest mode
  can keep it, or every app, from starting until the console restarts. With a
  font in the theme, restart the console before starting the plugin again:
  twice, the start after a stop that left the font in the home screen crashed
  the console (see [Challenges](docs/challenges.md#the-font-the-home-screen-keeps-open)).

## Removing

1. Choose **No theme** in the library.
2. Delete `/data/etaHEN/plugins/ps5-theme.plugin*` and `/data/ps5-theme/`.
3. Delete the **Themes** tile from the home screen.

## Development Approach

This project explores AI-assisted development for PS5 homebrew, with an
emphasis on practical validation rather than accepting generated code at face
value.

Claude Code was used to assist with implementation, debugging and iterative
improvements. Development was guided by testing on physical PS5 hardware,
examining application logs, investigating observed failures and verifying
fixes on the console.

The project combines hardware testing with host-side automated tests to
exercise application behaviour, error handling and recovery scenarios. The aim
is to evaluate how AI-assisted development can be used to build a useful
console utility while maintaining a focus on reliability, safety and
reproducibility.

AI assistance does not replace testing or eliminate the need for continued
review. Firmware compatibility and known limitations are documented
separately.

## Acknowledgements

This project stands on the work of people who share what they learn with
everyone. My deepest gratitude to each of them. Without their work, their
openness and the time they gave freely, none of this would exist.

- **etaHEN**, by LightningMods and its contributors, and
  **[GronedWaffel](https://github.com/GronedWaffel)** for the
  [11.00–13.60 unified build](https://github.com/GronedWaffel/etahen-11.00-13.60)
  this was built and tested on. etaHEN is the foundation everything here runs
  on: the plugin format, auto-start and the Toolbox card installer, whose
  approach the Themes tile follows; the Themes App starts the plugin through
  its payload loader.
- **[ps5-payload-dev/sdk](https://github.com/ps5-payload-dev/sdk)**, by John
  Törnblom and contributors: the toolchain, the kernel access and the
  examples the whole plugin is built with.
- **[kstuff-lite](https://github.com/EchoStretch/kstuff-lite)**, by
  EchoStretch, which ships with the etaHEN build this was developed on.
- **[LibAtrac9](https://github.com/Thealexbarney/LibAtrac9)**, by Alex Barney
  (MIT License): the ATRAC9 codebooks and bitstream layout behind the
  encoder and the plugin's checks, and one of the two reference decoders in
  the tests. Without it, home music would not have been possible.
- **[FFmpeg](https://ffmpeg.org/)** and its ATRAC9 decoder, the second
  independent reference in the codec tests.
- **[vgmstream](https://github.com/vgmstream/vgmstream)**, by Adam Gashlin,
  bnnm and contributors (ISC licence): its HE-VAG decoder and predictor table
  are how the manager plays the interface's sounds and writes new ones.
- **[ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus)** by
  drakmor, **[PS5-File-Explorer](https://github.com/juma-sayeh/PS5-File-Explorer)**
  by juma-sayeh and **[onionHEN](https://github.com/aydencharles/onionHEN)**
  by aydencharles, whose home-screen app registration and navigation work
  etaHEN's Toolbox card builds on, and through it the Themes tile.
  ShadowMountPlus is also what installs the Themes App, and the plugin finds
  it running the way it finds its own copy (its `find_pid_by_name`, GPL-3.0).
- **[ps5-webkit-autoloader](https://github.com/itsPLK/ps5-webkit-autoloader)**
  by itsPLK, which showed that a home-screen app can open a page served by a
  payload on the console itself.
- **[PSDevWiki](https://www.psdevwiki.com/ps5/)** and everyone who documents
  the PS5 there, in particular `param.json` and its `deeplinkUri`.
- **Zstandard and xxHash**, by Yann Collet and the zstd contributors: the
  format specification (RFC 8878) and the educational decoder that the
  plugin's decoder follows.
- **Microsoft's Direct3D documentation** of the BC7 format, which the texture
  encoder follows.
- **[PS5Themes](https://github.com/MasterPS0/PS5Themes)** by MasterPS0, whose
  theme packs showed which files hold the home screen's tab icons, tile icons
  and per-tile backgrounds.
- **[PS5SX2](https://github.com/Swordpdf/PS5SX2)** by Swordpdf and
  **[ATRACTool-Reloaded](https://github.com/XyLe-GBP/ATRACTool-Reloaded)** by
  XyLe-GBP, studied while working out how to get music onto the home screen.
- **Updates from GitHub** are modelled on PS5SX2's updater, by Swordpdf
  (GPL-3.0; `ps5/frontend/fe_update.cpp` and its installer): which release
  and which files are taken, each only with the size and SHA-256 GitHub
  gives for it, and TLS of its own on the console. They are downloaded with
  **[Mbed TLS](https://github.com/Mbed-TLS/mbedtls)**, by the Mbed TLS
  Contributors, and trust the certificate authorities in Mozilla's list,
  as [curl's CA bundle](https://curl.se/docs/caextract.html) extracts it.
- **[ps5-homebrew-ui](https://github.com/BlackBearRevived/ps5-homebrew-ui)**
  by BlackBearReloaded (GPL-3.0-or-later), the kit the Themes App is built
  on: its drawing, sound, controller and packaging, on ps5-opengl, Mesa and
  the PS5 Payload SDK; and through it Sean Barrett's
  **[stb](https://github.com/nothings/stb)** (stb_truetype, stb_image), with
  which the app reads fonts and pictures.
- **[Inter](https://github.com/rsms/inter)**, by Rasmus Andersson (SIL Open
  Font License), the Themes App's text wherever the console's own font can't
  be read; **[Project Nayuki's QR Code generator](https://www.nayuki.io/page/qr-code-generator-library)**,
  whose layout of the QR standard's steps the app's codes follow; and
  **[ZBar](https://github.com/mchehab/zbar)**, which reads them back in the
  app's checks.
- **[Kenney](https://kenney.nl)**, whose Interface Sounds (CC0) are the
  Themes App's sounds; **Universfield**, whose "UI Interface 03" is its move
  sound; and **AudioPapkin**, whose "Atmosphere soundscape" is its music
  (both on [Pixabay](https://pixabay.com)).
- Everyone in the PS5 homebrew community who tests, reports and explains:
  your write-ups and answers made the hard parts possible.

## Licences and trademarks

Copyright (C) 2026 Blaze414

- **ps5-theme is free software under the GNU General Public License,
  version 3 or (at your option) any later version** (GPL-3.0-or-later). The
  full text is in [`LICENSE`](LICENSE). You may use, study, change and share
  it; if you share a changed version, it must stay under the same licence
  with its source available. It comes with no warranty.
- Why the GPL: the plugin is built with
  [ps5-payload-sdk](https://github.com/ps5-payload-dev/sdk), whose kernel
  interface is GPL-3.0-or-later (© John Törnblom), so the plugin as built is
  under the same terms.
- The ATRAC9 tables are generated from LibAtrac9, © 2018 Alex Barney, MIT
  License (`licenses/LibAtrac9.txt`), which allows their use in a GPL
  project.
- The HE-VAG predictor table is from vgmstream, © 2008-2025 Adam Gashlin et
  al., ISC licence (`licenses/vgmstream.txt`), which allows the same.
- Updates over HTTPS use Mbed TLS, © The Mbed TLS Contributors, under the
  Apache License 2.0 (`licenses/mbedtls.txt`), and the list of certificate
  authorities Mozilla publishes, as curl extracts it (`assets/cacert.pem`,
  Mozilla Public License 2.0, its notice kept in the file).
- The Themes App (`app/`) is under the same licence. It is built on
  ps5-homebrew-ui, © 2026 BlackBearReloaded, GPL-3.0-or-later, which brings
  stb (public domain or MIT). Its QR codes follow Project Nayuki's QR Code
  generator (MIT License, its notice in `app/src/themes/qr.cpp`). Its package
  carries the Inter typeface (SIL Open Font License 1.1, its licence beside
  it), Kenney's sounds (CC0, `app/assets/sfx/kenney/License.txt`), and two
  sounds under the [Pixabay Content License](https://pixabay.com/service/license-summary/),
  which allows them inside the app but not on their own, so they are not in
  this repository (see [Sounds and music](app/README.md#sounds-and-music)).
- No system files are included. The plugin works with the files on your own
  console, and the stock copies it keeps never leave it.
- "PlayStation", "PS5" and "ATRAC" are trademarks of Sony Interactive
  Entertainment Inc. or Sony Group Corporation. This project is not
  affiliated with or endorsed by Sony.
- The screenshots in `docs/screenshots/` show the author's own test themes.
  The Peanuts characters and the Yakuza 0 artwork in them belong to their
  rights holders, are not part of this project and are not covered by its
  licence.
