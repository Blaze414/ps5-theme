"use strict";

/* ---- What the Control Center shows: the home screen behind it, the look's two pieces (the theme's, else the
   console's own), the console's icons, and the colours of the default palette, which it uses with every look. */

/* The row of icons, left to right: [icon, a notification not yet seen], null where the profile picture goes. */
const CC_ROW = [["iconid_home"], ["iconid_switcher"], ["iconid_notification", true], ["iconid_game_base"], ["iconid_music"],
  ["iconid_download"], ["iconid_sound_speaking"], ["iconid_mic_mute"], ["iconid_game_controller_1"], null, ["iconid_power"]];
const CC_COLORS = { backdrop: 0xff020408, card: 0xa3020408 };   /* 13.42's own, 0xAARRGGBB */

/* The backdrop and card colours with theme `id`'s edits (its files: `files`). The interface file is read only when
   the theme changes it: the console's own colours are known. */
async function ccColors(id, files) {
  const path = rcoPaths()[0];
  if (!path || !files.has(path)) return CC_COLORS;
  try {
    const r = await rcoStock(path);
    const pal = r && rcoColors(r).find(p => p.id === "color_default");
    if (!pal) return CC_COLORS;
    const edit = (await rcoChanges(path, id, files)).get(`${pal.f.el}\t${pal.f.attr}`);
    const values = new Map(edit ? [...new TextDecoder().decode(edit).matchAll(COLOR_PAIR)].map(m => [m[2], Number(m[3])]) : pal.values);
    const named = (name, fb) => values.has(name) ? values.get(name) >>> 0 : fb;
    return { backdrop: named("base-mat.overlay.enabled", CC_COLORS.backdrop), card: named("radio-button.overlay.fill.enabled", CC_COLORS.card) };
  } catch (e) { return CC_COLORS; }
}

/* One of the look's pieces with its size on the console, or null when there is none. The console's own comes
   decoded at full size (the pieces are 2560 wide at most, drawn at three quarters). */
async function ccPiece(id, files, look, which) {
  const path = apPath(look, which);
  if (!files.has(path) && !(state.assets || []).some(a => a.path === path)) return null;
  const img = await homeFile(id, files, path, 8192);
  if (!img) return null;
  return { img, w: img.naturalWidth || img.width, h: img.naturalHeight || img.height };
}

/* Everything ccScreenDraw needs, for theme `id` (its files: `files`), the home screen behind with tile `focus` of
   row `tab` selected, and the pieces of look `look`. */
async function ccScene(id, files, { tab, focus, look }) {
  const [home, top, bottom, icons, capture, colors] = await Promise.all([
    homeScene(id, files, { tab, focus, look }),
    ccPiece(id, files, look, "top"), ccPiece(id, files, look, "bottom"),
    Promise.all(CC_ROW.map(async x => x && { img: await homePic(uiIconUrl(x[0])), dot: !!x[1] })),
    homePic(uiIconUrl("iconid_capture_still")),
    ccColors(id, files),
  ]);
  const shot = hsTime(Date.now() - 14 * 60000);   /* the card's screenshot, taken a little earlier */
  return { home, top, bottom, icons, capture, colors, clock: hsClock(), shot: { day: `${shot.getUTCDate()}/${shot.getUTCMonth() + 1}`, time: hsClock(shot) } };
}
