# Changing game and app icons

How to change installed games' and apps' icons, backgrounds and logos, and the console's own tiles and interface icons. Part of the [PS5 Themes](../README.md#documentation) documentation.

Any installed game or app, homebrew included, can get its own icon,
background and logo in a theme.

1. Open the manager and press **Edit** on a theme, or create one first.
2. Open **Games and apps** in the list of parts. Your installed games and
   apps are listed by name; when there are many, type in the search box.
3. Press the button for the picture you want to change:
   - **Change icon**: the game's tile on the home screen and in the Game
     Library.
   - **Change background**: the picture shown behind the home screen while
     the game is selected.
   - **Change logo**: the game's name as artwork, where the game has one.
   - **Change other artwork**: other pictures some games keep.

   Hold the pointer over a button to see where its picture appears.
4. Choose an image. Any size works: it's fitted as set in **Pictures of
   another shape** under **Name and picture** (fill, fit or stretch), then written in
   exactly the console's format into every file that holds that picture. The
   message says how many files were changed.
5. Do the same for other games, then press **Save** and **Apply**.
6. **Put the console in rest mode and wake it** to see the new pictures, on
   the home screen, in the Game Library and as backgrounds; the notification
   after applying says so too. They, and a theme's font, go into the home
   screen only as it starts, never into one that is already running. After a console
   restart it's the same: the home row picks the icons up after the first
   rest mode.

![A game on the console with its own icon and background from a theme](screenshots/console-game.jpg)

*Black Myth: Wukong with an icon and a background chosen in a theme. The
game's artwork belongs to its publisher.*

![The Games and apps part of the manager: Icon style, then the background behind games and apps; the list of games follows](screenshots/manager-games.png)

**To undo** one game's pictures, press **Reset** on its row, then **Save**
and **Apply**. **No theme** in the library takes the whole theme off.

**Good to know:**

- Before installing an update for a game whose pictures the theme changes,
  choose **No theme** in the library, then apply the theme again afterwards: while the
  theme is applied, the console can't update that game's pictures.
- Some games' pictures come from PlayStation Network as WebP files. Safari
  can't make those, so use Chrome, Edge or Firefox for them.
- When two editions of a game share their PlayStation Network artwork, the
  row says "shares pictures with" the other, and changing one changes both.
- Games and apps keep starting while their pictures are changed. [Changing
  game and app icons safely](challenges.md#changing-game-and-app-icons-safely) explains
  how.

## One background for every game

Instead of each game's own picture behind the home screen while it is selected, a theme can show one
for all of them (since 2.20). In **Games and apps**, under **Background behind games and apps**, choose:

- **Each one's own:** as the console has it.
- **The theme's background:** the one from the theme's **Background** part. Change that later and the
  games' is made again at the next **Save**.
- **A picture of yours:** any picture; it is cut to the screen's shape as the theme's other pictures are.

Then press **Save** and **Apply**, and use rest mode if the console says to.

![Background behind games and apps: each one's own, the theme's background or a picture of yours](screenshots/game-background.png)

- **A background you gave one game by hand** stays. That is also how to leave a game out.
- **Games installed later** get it by themselves about 2 minutes after the install, while the theme is applied.
  While the theme has unsaved changes they wait until you save or discard them.
- **Updates:** a game can't be updated while the theme shows a picture over its own. Choose **No theme**,
  update, then apply the theme again.
- **Room:** the console keeps copies of each of those games' pictures: about 1.1 GB for the 22 games and apps of the
  console it was measured on, half of it there already with an icon style on. The page says how much is needed, and
  doesn't start without the room.
- **What it leaves out:** games without a background texture (`pic0.dds`), which show the console's own or a
  plain picture, and games past the 256 folders a theme can change. The result of the apply says how many.
- An exported theme carries your picture, but never the switch: whoever imports it chooses for their own games.
- **Mix and match** carries it, as a part of its own: a picture of yours comes along, and "the theme's background" is
  the new theme's.
- Worked out on firmware 13.42. Other firmware may read its games' pictures another way.

## One look for every icon: Icon style

![Icon style: the shapes drawn on the theme's background, the size of the icon, what is behind it, games and apps, and the console's own tiles, each drawn as it will look](screenshots/icon-style.png)

Icon style puts every game's and app's icon in the same shape, over the same
colour or picture, without choosing each one by hand (since 1.66), and the
console's own home screen tiles too (since 1.74).

1. In **Games and apps**, choose a shape: circle, rounded square, square,
   diamond, hexagon or triangle. Each is drawn on one of your own games'
   icons, with what will be behind it.
2. Choose the size of the icon in the shape, and what's behind it: **A
   colour**, **The theme's background**, or **A picture of yours**.
3. For a picture, place it as you would a profile picture: drag it (or use
   the arrow keys or D-pad) and zoom until the bright square shows the part
   you want, then press **Use this picture**. The icon is shown on it at the
   sizes the home screen and the Game Library use.

   ![The picture behind the icons: the bright square is what shows, the rest dimmed, with the icon at home-screen and Game Library sizes](screenshots/picture-editor.png)

4. Press **Style N icons**, then **Save** and **Apply**, and use rest mode to
   see the home row.

![On the console after rest mode: every tile of the home row in the rounded square over Yakuza 0's background, the console's own All Apps tile too](screenshots/console-icon-style.jpg)

- **System tiles:** the console's own tiles the home screen shows (Welcome,
  PlayStation Store, PlayStation Plus, Game Library, Media Gallery, the
  Media home's tiles and the disc tiles) get the shape too, each a card
  under **System tiles** drawn as it will look. Choosing one off puts it
  back.
- **Icons you changed by hand** are styled too: your picture goes in the
  shape. Turn off **The N icons you changed by hand too** to leave them as
  they are.
- **Games installed later:** with **Style ones installed later** (under **Games and apps**)
  on, the plugin styles a new game by itself while the theme is applied,
  2 minutes after its install or download has finished, then applies the
  theme again, even with a game open. The console says so by the game's
  name, once when it sees the install and once when the icon is in place.
  The manager, if open, shows the new game at once and does the same; it
  also styles any the console couldn't. While the theme has unsaved changes,
  new games wait until you save or discard them.
- **A styled icon the page had lost track of** (before 1.71) is recognised
  and counted as the style's again, so styling again never puts it inside a
  second shape.
- **A game installed again** gets the theme's pictures back by itself, in
  the style as it is then.
- **While icons are being styled**, another theme doesn't open (the library
  and Settings do): each icon is written to the theme open as it is made, so
  the rest would have gone into the other one. Wait, or press **Stop
  styling**.
- **Remove the style** puts back each icon as it was: your own picture where
  you had changed one, the console's icon for the rest. A game not installed
  just then with your picture in the style keeps it until it's installed
  again; press **Remove the style** again then.
- **In a mix:** [Mix and match](manager.md#mix-and-match) brings the style of
  the theme most of the icons come from (since 1.88).

The [manager tour](manager.md#games-and-apps) has the details.

## The console's own tiles and interface icons

- **Home screen tiles** (PlayStation Store, Game Library, the Media tab's
  tiles and others): open **Tiles** in the list of parts, then press **Change
  icon** or **Change background** on a tile. Not sure which tile is which?
  **Number tile icons** turns each icon into the number shown in front of its
  name.
- **Control Center icons**: open **Control Center**. Pick an icon (home,
  switcher, notifications, game base, music, downloads, sound, microphone,
  controller, power), then **Choose picture**; there is nothing to look up.
  The drawing shows the picked icon in its place. **Use the console's** puts
  one icon back. The microphone and the sound have a second picture each for
  when they're muted (the muted sound one is not yet confirmed on a console).
  Apply the theme, then use rest mode. The panel behind the icons and its
  colours are part of **Appearance themes**.
- **Other interface icons** (search, settings and more):
  open **Interface icons**, type a picture's name (search, settings,
  power and so on) in the lookup box, then choose an image. To find a
  picture by sight, use **Number icons**: apply the theme, use rest
  mode, then type the number you see into the lookup box.
- **Fonts**: in **Fonts**, replace the text fonts the home screen and Settings
  use. **Use one font for all Latin interface text** changes the Latin text
  in one step; fonts marked **Home screen** are the ones it draws with. See
  [Fonts](fonts.md).
- **Corner shapes**: in **Interface icons**, change how round the
  interface's buttons, switches, menus and other parts are, part by part
  (0 makes a part square-cornered), then press **Use these shapes**. The
  home screen's tiles keep their shape.
- **Colours**: in **Appearance themes**, **Edit colours** sets the Welcome
  widgets and pills, the Control Center, the button hints, the text and the
  accent. For the widgets, turn off **Use System Appearance for Widgets** in
  the Welcome hub's settings. See
  [Colours](appearance-themes.md#colours).
- **Appearance themes** (the Control Center's bottom panel and top-right
  piece, and the home screen artwork of the PlayStation 1 to 4 themes): see
  [Appearance themes](appearance-themes.md).
- Like game icons, all of these show on the home screen after rest mode.

![The Welcome tile on the console with its own icon from a theme](screenshots/console-welcome-tile.jpg)

![The Home screen tiles part of the manager, with Number tile icons](screenshots/manager-tiles.png)

![The Interface icons part of the manager: the interface's resource files, numbering, the picture lookup and corner shapes](screenshots/manager-interface.png)
