"use strict";

/* ---- What the Control Center shows: the home screen behind it, the look's two pieces (the theme's, else the
   console's own), the console's icons, and the colours of the default palette, which it uses with every look. */

/* The row of icons, left to right: [icon, a notification not yet seen], null where the profile picture goes. */
const CC_ROW = [["iconid_home"], ["iconid_switcher"], ["iconid_notification", true], ["iconid_game_base"], ["iconid_music"],
  ["iconid_download"], ["iconid_sound_speaking"], ["iconid_mic"], ["iconid_game_controller_1"], null, ["iconid_power"]];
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
async function ccScene(id, files, { tab, focus, look, width }) {
  const [home, top, bottom, icons, capture, colors] = await Promise.all([
    homeScene(id, files, { tab, focus, look, width }),
    ccPiece(id, files, look, "top"), ccPiece(id, files, look, "bottom"),
    Promise.all(CC_ROW.map(async x => x && { img: await homePic(themeIconUrl(x[0], id, files)), dot: !!x[1] })),
    homePic(uiIconUrl("iconid_capture_still")),
    ccColors(id, files),
  ]);
  const shot = hsTime(Date.now() - 14 * 60000);   /* the card's screenshot, taken a little earlier */
  return { home, top, bottom, icons, capture, colors, clock: hsClock(), shot: { day: `${shot.getUTCDate()}/${shot.getUTCMonth() + 1}`, time: hsClock(shot) } };
}

/* ---- The Control Center part: the drawing, then its icons ---- */

/* The row's icons in its order; the microphone and the sound have a second, muted picture. */
const CC_PICK = [["home", "Home"], ["switcher", "Switcher"], ["notification", "Notifications"], ["game_base", "Game Base"], ["music", "Music"],
  ["download", "Downloads"], ["sound_speaking", "Sound"], ["sound_mute_status", "Sound muted"], ["mic", "Microphone"], ["mic_mute_status", "Microphone muted"],
  ["game_controller_1", "Controller"], ["power", "Power"]];
const ccPart = { key: "", changed: null, draws: 0, sel: "iconid_home", scene: null, sceneOf: "" };

/* Which of those icons the theme has its own picture for, or null while finding out: each is compared with the
   console's own, once per change, so the 39 MB file isn't downloaded just to say so. */
function ccChanged() {
  const id = state.editId, files = state.files, key = `${id}|${stamp}|${files.has(UI_RCO_PATH)}`;
  if (ccPart.key === key) return ccPart.changed;
  ccPart.key = key;
  ccPart.changed = null;
  if (!files.has(UI_RCO_PATH)) return ccPart.changed = new Set();
  const read = async url => { const r = await fetch(url); return r.ok ? r.text() : ""; };
  Promise.all(CC_PICK.map(async ([k]) => {
    const icon = `iconid_${k}`;
    return await read(themeIconUrl(icon, id, files)) !== await read(uiIconUrl(icon)) && icon;
  })).then(list => {
    if (ccPart.key !== key) return;
    ccPart.changed = new Set(list.filter(Boolean));
    renderAspect(aspectById("control-center"));
  }).catch(() => { if (ccPart.key === key) ccPart.key = ""; });
  return null;
}

function ccBody() {
  if (!aspectAssets(aspectById("interface")).some(a => a.path === UI_RCO_PATH)) return `<p class="note">This firmware's Control Center icons can't be themed.</p>`;
  const changed = ccChanged() || new Set();
  setTimeout(ccDraw);
  const icons = CC_PICK.map(([k, name]) => {
    const id = `iconid_${k}`, mine = changed.has(id);
    return `<button class="cc-icon${mine ? " replaced" : ""}" data-act="cc-sel" data-id="${id}" aria-pressed="${ccPart.sel === id}" aria-label="${esc(name)}${mine ? ", your picture" : ""}"><img alt="" src="${themeIconUrl(id, state.editId, state.files)}" onerror="this.style.visibility='hidden'"><span>${esc(name)}</span></button>`;
  }).join("");
  return `<div class="pv-stage cc-stage" id="cc-stage"><div class="pv-busy">Drawing…</div></div>
    <div class="cc-icons" role="group" aria-label="Control Center icons">${icons}</div>
    <div class="cc-bar" id="cc-bar" aria-live="polite">${ccBar()}</div>
    <div class="cc-bar"><div class="text"><b>Panel artwork and colours</b><span>In Appearance themes, for the PlayStation to PlayStation 4 looks</span></div>
      <button class="btn sm" data-act="cc-art">Open</button></div>`;
}
const ccName = id => (CC_PICK.find(([k]) => `iconid_${k}` === id) || ["", ""])[1];
/* The picked icon: what it is now, and what can be done with it. */
function ccBar() {
  const id = ccPart.sel, mine = !!ccPart.changed && ccPart.changed.has(id);
  const when = id === "iconid_mic_mute_status" ? ". Shows while the microphone is muted" : id === "iconid_sound_mute_status" ? ". Shows while the sound is muted" : "";
  return `<div class="text"><b>${esc(ccName(id))}</b><span>${mine ? "Your picture" : "The console's own"}${when}. The ring in the drawing only marks your pick</span></div>
    ${mine ? `<button class="btn sm ghost" data-act="cc-reset" data-id="${id}">Use the console's</button>` : ""}
    <button class="btn sm primary" data-act="cc-pick" data-id="${id}">Choose picture</button>`;
}
/* A press picks an icon; a press on the one already picked chooses its picture. */
function ccSelect(id) {
  if (ccPart.sel === id) return ccPick(id);
  ccPart.sel = id;
  for (const b of document.querySelectorAll(".cc-icon")) b.setAttribute("aria-pressed", b.dataset.id === id);
  $("#cc-bar").innerHTML = ccBar();
  ccPaint();
}

/* The drawing with the picked icon lit, as the console lights the one it's on; a muted one takes its icon's place. */
async function ccPaint() {
  const canvas = $("#cc-stage canvas"), scene = ccPart.scene, id = ccPart.sel;
  if (!canvas || !scene || ccPart.sceneOf !== state.editId) return;
  const slot = CC_ROW.findIndex(x => x && x[0] === ({ iconid_mic_mute_status: "iconid_mic", iconid_sound_mute_status: "iconid_sound_speaking" }[id] || id));
  const img = await homePic(themeIconUrl(id, state.editId, state.files));
  if (ccPart.sel !== id || ccPart.scene !== scene) return;
  const icons = scene.icons.map((icon, i) => i === slot && icon ? { ...icon, img } : icon);
  ccScreenDraw(canvas.getContext("2d"), { ...scene, icons, sel: slot });
}

async function ccDraw() {
  const stage = $("#cc-stage");
  if (!stage) return;
  const canvas = () => `<canvas class="hs" width="1920" height="1080" role="img" aria-label="A drawing of the Control Center, ${esc(ccName(ccPart.sel))} picked"></canvas>`;
  const id = state.editId, files = state.files, turn = ++ccPart.draws;
  if (ccPart.sceneOf === id) { stage.innerHTML = canvas(); ccPaint(); }   /* the last drawing while the new one is made */
  const scene = await ccScene(id, files, { ...homeCardView(await homeRows(), files, homeIndex()), look: "default" });
  const now = $("#cc-stage");
  if (!now || turn !== ccPart.draws || state.editId !== id) return;
  ccPart.scene = scene;
  ccPart.sceneOf = id;
  if (!now.querySelector("canvas")) now.innerHTML = canvas();
  ccPaint();
}

/* The entry of one of those icons in the console's interface file. */
async function ccPicture(id) {
  const p = progressToast("Reading the console's interface file…");
  try {
    const pic = rcoPictures(await rcoStock(UI_RCO_PATH)).find(x => x.id === id);
    p.done(pic ? "" : "This firmware has no such icon.", pic ? "" : "err");
    return pic;
  } catch (e) { p.done(e.message, "err"); }
}
async function ccPick(id) {
  const theme = state.editId, file = await pickFile("image/*,.svg");   /* first: a file box opens only on the press */
  if (!file) return;
  const pic = await ccPicture(id);
  if (pic && state.editId === theme) replacePicture(UI_RCO_PATH, pic.el, file);
}
async function ccReset(id) {
  const theme = state.editId, pic = await ccPicture(id);
  if (pic && state.editId === theme) resetPicture(UI_RCO_PATH, pic.el);
}
