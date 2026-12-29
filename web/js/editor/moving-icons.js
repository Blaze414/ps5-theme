"use strict";

/* ---- The interface's moving icons: battery, download, trophies and the like (Animations)

   Animated PNGs in the interface file. Your picture takes the place of every frame, still or with a movement made
   here, or an animated PNG of yours plays in its own way; how many frames there are and how long each shows stay the
   console's (lib/apng.js; the plugin checks it). */
const MOTIONS = [["still", "Still"], ["pulse", "Pulse"], ["spin", "Spin"], ["bounce", "Bounce"], ["fade", "Fade"]];
const MOVING_MAX = 8 << 20;   /* the plugin's limit for one picture (RCO_PICTURE_MAX) */
const mvPart = { sel: "", motion: "still", file: null, own: false, draft: null, url: "", turn: 0, theme: "", key: "", changed: null };

/* Moves the canvas for a movement `p` of the way through (0 and 1 are the picture at rest, so it loops). */
function moveCanvas(g, motion, p, w, h) {
  const swing = (1 - Math.cos(2 * Math.PI * p)) / 2;   /* 0, 1 half way, 0 */
  if (motion === "fade") { g.globalAlpha = 1 - 0.75 * swing; return; }
  g.translate(w / 2, h / 2);
  if (motion === "pulse") g.scale(1 - 0.22 * swing, 1 - 0.22 * swing);
  if (motion === "spin") { g.rotate(2 * Math.PI * p); g.scale(0.8, 0.8); }                 /* its corners stay inside */
  if (motion === "bounce") { g.translate(0, h * (0.09 - 0.18 * Math.abs(Math.sin(Math.PI * p)))); g.scale(0.82, 0.82); }
  g.translate(-w / 2, -h / 2);
}

/* An animated PNG's frames as they show, each w x h pixels: { ms: [time], pictures: [RGBA] }. */
async function openMoving(bytes, w, h) {
  const frames = pngFrames(bytes), f = pngFormat(bytes);
  if (!frames || !f || frames.length > 600 || f.w * f.h * frames.length > 1 << 28) throw new Error("this animation is damaged or too large");
  const canvas = document.createElement("canvas");
  canvas.width = f.w; canvas.height = f.h;
  const g = canvas.getContext("2d", { colorSpace: "srgb", willReadFrequently: true }), pictures = [];
  for (const fr of frames) {
    if (fr.x + fr.w > f.w || fr.y + fr.h > f.h) throw new Error("this animation is damaged or too large");
    const before = fr.dispose === 2 ? g.getImageData(fr.x, fr.y, fr.w, fr.h) : null;
    const img = await openPicture(new Blob([framePng(bytes, fr)], { type: "image/png" }));
    if (!fr.blend) g.clearRect(fr.x, fr.y, fr.w, fr.h);
    g.drawImage(img, fr.x, fr.y);
    pictures.push(fittedRgba(canvas, w, h));
    if (fr.dispose === 1) g.clearRect(fr.x, fr.y, fr.w, fr.h);
    if (before) g.putImageData(before, fr.x, fr.y);
  }
  return { ms: frames.map(fr => fr.ms || 10), pictures };
}

/* Your picture as one of the console's moving ones. An animation of yours is spread over the console's
   frames, a whole number of times, as near its own speed as that allows. */
async function movingPicture(file, stock, motion) {
  const f = pngFormat(stock), frames = pngFrames(stock), bytes = new Uint8Array(await file.arrayBuffer());
  if (!f || !f.writable || !frames) throw new Error("this picture's format can't be written");
  const n = frames.length;
  let made;
  if (pngMoves(bytes)) {
    const mine = await openMoving(bytes, f.w, f.h), sum = a => a.reduce((x, y) => x + y, 0);
    const times = Math.max(1, Math.round(sum(frames.map(x => x.ms)) / sum(mine.ms)));
    made = frames.map((_, k) => mine.pictures[frameAt(mine.ms, k * times / n % 1)]);
  } else {
    const img = await openPicture(file), one = motion === "still" ? fittedRgba(img, f.w, f.h) : null;
    made = frames.map((_, k) => one || fittedRgba(img, f.w, f.h, g => moveCanvas(g, motion, k / n, f.w, f.h)));
  }
  const out = await encodeMoving(made, f, zlibDeflate);
  if (out.length > MOVING_MAX) throw new Error(`with ${n} frames it comes to more than 8 MB: choose a simpler picture`);
  return out;
}

/* The console's moving icons: [{ pic, file, stock, frames }], or null until the interface file is read. */
let mvList = null;
function movingIcons() {
  const r = state.rco && state.rco.get(UI_RCO_PATH);
  if (!r) return null;
  if (mvList && mvList.r === r) return mvList.icons;
  const icons = [];
  for (const pic of rcoPictures(r)) {
    if (pic.kind !== "png" || pic.files.length !== 1) continue;
    const stock = rcoData(r, pic.files[0]), frames = pngMoves(stock) ? pngFrames(stock) : null, f = frames && pngFormat(stock);
    if (f && f.writable) icons.push({ pic, stock, frames, f, key: `${pic.files[0].el}\t${pic.files[0].attr}`, name: movingName(pic.id), light: pic.id.endsWith("@inverted") });
  }
  icons.sort((a, b) => a.name.localeCompare(b.name, undefined, { numeric: true }));
  mvList = { r, icons };
  return icons;
}
function movingName(id) {
  const light = id.endsWith("@inverted");
  let s = id.replace(/@inverted$/, "").replace(/^iconid_animation_|^image_/, "");
  const rank = /^trophy_rank_levelup_(\d+)to(\d+)$/.exec(s);
  if (rank) s = `trophy level up ${+rank[1]} to ${+rank[2]}`;
  s = s.replace("trophy_rank_levelup", "trophy level up").replace("trophy_grade1", "trophy").replace("busy_indicator", "loading").replace("disc_in_drawer", "disc")
    .replace("download_upload", "download and upload").replace(/_/g, " ").replace("wifi", "Wi-Fi");
  return s[0].toUpperCase() + s.slice(1) + (light ? " (on light)" : "");
}

function movingBox() {
  if (!aspectAssets(aspectById("interface")).some(a => a.path === UI_RCO_PATH)) return "";
  const head = `<h3 class="sub-head">Interface icons that move</h3>`, icons = movingIcons();
  if (!icons) {
    if (!rcoFailed.has(UI_RCO_PATH)) {
      setTimeout(() => rcoStock(UI_RCO_PATH).catch(e => rcoFailed.set(UI_RCO_PATH, e.message)).finally(() => renderAspect(aspectById("animations"))));
      return head + loadingMarker(`stock:${UI_RCO_PATH}`, "Reading the console's interface file…", "Read once while this page stays open.");
    }
    return `${head}<div class="banner err" role="alert">${esc(rcoFailed.get(UI_RCO_PATH))}. <button class="btn sm" data-act="rco-retry">Try again</button></div>`;
  }
  if (!icons.length) return "";
  if (mvPart.theme !== state.editId) mvDrop({ theme: state.editId, key: "", changed: null });
  if (!icons.some(i => i.pic.id === mvPart.sel)) mvPart.sel = icons[0].pic.id;
  mvRead();
  return `${head}<p class="note">Pick one, then choose a picture and how it moves. An animated PNG plays its own pictures. The pace is always the console's.</p>
    <div class="cc-bar" id="mv-bar">${mvBar()}</div>
    <div class="cc-icons mv-icons" role="group" aria-label="Interface icons that move">${icons.map(i => {
      const mine = mvPart.changed && mvPart.changed.get(i.key);
      return `<button class="cc-icon${mine ? " replaced" : ""}${i.light ? " light" : ""}" data-act="mv-sel" data-id="${esc(i.pic.id)}" aria-pressed="${mvPart.sel === i.pic.id}"><img alt="" src="${mvUrl(mine || i.stock)}"><span>${esc(i.name)}${mine ? `<span class="visually-hidden">, your picture</span>` : ""}</span></button>`;
    }).join("")}</div>`;
}
const mvUrls = new Map();   /* the same bytes keep their address, so the pictures don't start again at every drawing */
function mvUrl(bytes) {
  if (!mvUrls.has(bytes)) mvUrls.set(bytes, URL.createObjectURL(new Blob([bytes], { type: "image/png" })));
  return mvUrls.get(bytes);
}
/* The editor was left: their pictures go, and with them the theme's file each is a piece of. */
function mvLeft() {
  mvDrop({ key: "", changed: null });
  for (const url of mvUrls.values()) URL.revokeObjectURL(url);
  mvUrls.clear();
}
/* Which of them this theme changes, read once for each state of the theme. */
function mvRead() {
  const key = `${state.editId}|${stamp}`;
  if (mvPart.key === key) return;
  mvPart.key = key;
  rcoChanges(UI_RCO_PATH).then(changes => {
    if (mvPart.key !== key) return;
    mvPart.changed = changes;
    /* the pictures of the theme's earlier file: each would keep all of that file in memory */
    const now = new Set([...changes.values(), ...(movingIcons() || []).map(i => i.stock)]);
    for (const [bytes, url] of mvUrls) if (!now.has(bytes)) { URL.revokeObjectURL(url); mvUrls.delete(bytes); }
    renderAspect(aspectById("animations"));
  }).catch(() => { if (mvPart.key === key) mvPart.key = ""; });
}
/* How many of them the theme changes, as far as that has been read. */
const movingChanged = () => mvPart.changed && mvPart.theme === state.editId ? (movingIcons() || []).filter(i => mvPart.changed.has(i.key)).length : 0;
const mvPicked = () => (movingIcons() || []).find(i => i.pic.id === mvPart.sel);
function mvDrop(more = {}) {
  if (mvPart.url) URL.revokeObjectURL(mvPart.url);
  Object.assign(mvPart, { motion: "still", file: null, own: false, draft: null, url: "", turn: mvPart.turn + 1 }, more);
}
function mvBar() {
  const i = mvPicked(), mine = mvPart.changed && mvPart.changed.get(i.key), secs = i.frames.reduce((a, x) => a + x.ms, 0) / 1000;
  const what = mvPart.file ? (mvPart.draft ? "Not in the theme yet" : "Making it…") : mine ? "Your picture" : "The console's own";
  const motions = !mvPart.file ? "" : mvPart.own ? `<p class="note mv-motions">Plays your animated PNG at the console's pace.</p>`
    : `<div class="opts mv-motions" role="radiogroup" aria-label="How it moves">${MOTIONS.map(([v, name]) =>
        `<button type="button" class="opt" role="radio" aria-checked="${mvPart.motion === v}" data-act="mv-motion" data-v="${v}">${name}</button>`).join("")}</div>`;
  return `<div class="thumb mv-thumb${i.light ? " light" : ""}"><img alt="" src="${mvPart.url || mvUrl(mine || i.stock)}"></div>
    <div class="text"><b>${esc(i.name)}</b><span>${what} · ${plural(i.frames.length, "frame")} in ${secs.toFixed(1)} s · ${i.f.w}×${i.f.h}${i.f.ctype === 3 ? " · drawn in the console's few colours" : ""}</span></div>
    <div class="acts">${mvPart.file ? `<button class="btn sm ghost" data-act="mv-cancel">Cancel</button>` : mine ? `<button class="btn sm ghost" data-act="mv-reset">Use the console's</button>` : ""}
    <button class="btn sm" data-act="mv-pick">${mvPart.file ? "Another picture" : "Choose picture"}</button>
    ${mvPart.file ? `<button class="btn sm primary" data-act="mv-use"${mvPart.draft ? "" : " disabled"}>Use it</button>` : ""}</div>${motions}`;
}
function mvPaint() { const bar = $("#mv-bar"); if (bar) bar.innerHTML = mvBar(); }
function mvSelect(id) {
  if (mvPart.sel === id) return;
  mvDrop({ sel: id });
  for (const b of document.querySelectorAll(".mv-icons .cc-icon")) b.setAttribute("aria-pressed", b.dataset.id === id);
  mvPaint();
}
async function mvPick() {
  const id = mvPart.sel, file = await pickFile("image/*,.png,.apng,.svg");
  if (!file || mvPart.sel !== id) return;
  mvDrop({ file, motion: mvPart.motion });
  mvPart.own = pngMoves(new Uint8Array(await file.arrayBuffer()));
  return mvMake();
}
function mvMotion(v) {
  mvPart.motion = v;
  const made = mvMake(), again = document.querySelector(`[data-act="mv-motion"][data-v="${v}"]`);
  if (again) again.focus();
  return made;
}
/* The preview: what would go into the theme, playing. A newer choice made meanwhile wins. */
async function mvMake() {
  const turn = ++mvPart.turn, i = mvPicked();
  mvPart.draft = null;
  mvPaint();
  try {
    const bytes = await movingPicture(mvPart.file, i.stock, mvPart.motion);
    if (turn !== mvPart.turn) return;
    if (mvPart.url) URL.revokeObjectURL(mvPart.url);
    mvPart.draft = bytes;
    mvPart.url = URL.createObjectURL(new Blob([bytes], { type: "image/png" }));
  } catch (e) {
    if (turn !== mvPart.turn) return;
    mvDrop();
    toast(`That picture can't be used: ${e.message}.`, "err");
  }
  const focus = document.activeElement && document.activeElement.dataset.v;
  mvPaint();
  const again = focus && document.querySelector(`[data-act="mv-motion"][data-v="${focus}"]`);
  if (again) again.focus();
}
async function mvUse() {
  const i = mvPicked(), bytes = mvPart.draft;
  if (!bytes) return;
  if (!await replacePicture(UI_RCO_PATH, i.pic.el, bytes)) return;   /* it said why; the picture stays, to try again */
  if (mvPart.draft === bytes) { mvDrop(); mvPaint(); }
}
