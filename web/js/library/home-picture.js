"use strict";

/* ---- The picture on a theme's card in the library: its home screen, drawn here and kept with the theme (kind
   "home"), with its Control Center beside it (kind "cc", for the Themes app's full-screen preview). Drawn again a
   moment after each change to the theme from this page, and for a theme that has none. */
const homeDirty = new Set(), homeTried = new Set(), homeDrawnAt = new Map();
let homeTimer = 0, homeDrawing = false;
function homePictureSoon(id) {
  if (!id) return;
  homeDirty.add(id);
  clearTimeout(homeTimer);
  homeTimer = setTimeout(homeDrawQueued, 1200);
}
/* A change to a theme this page made (api() and uploadVerified report each): its picture is drawn again. */
function homeTouched(method, path, params) {
  if (method === "GET" || !params) return;
  if (path === "/api/theme/preview") { if (params.kind === "background") homePictureSoon(params.id); }
  else if (/^\/api\/theme\/(file|save|discard)$/.test(path) || path === "/api/themes/mix") homePictureSoon(params.id);
  else if (path === "/api/themes/duplicate") homePictureSoon(params.new_id);
}
async function homePicture(id) {
  let files;
  try { files = new Set((await api("GET", "/api/theme/files", { id })).files.map(f => f.path)); } catch (e) { return false; }
  if (!files.size) {   /* nothing in it: its card says so, rather than show the console as it is */
    const t = themeById(id);
    if (!t || (!t.homeTime && !t.ccTime)) return false;
    for (const kind of ["home", "cc"]) await api("DELETE", "/api/theme/preview", { id, kind }).catch(() => {});
    return true;
  }
  await loadAssets();
  const rows = await homeRows(), view = { ...homeCardView(rows, files, homeIndex()), look: homeLookOf(files) };
  if (!await homeKeep(id, "home", homeScreenDraw, await homeScene(id, files, view))) return false;
  /* (the card is done: a Control Center that can't be drawn only leaves the app's preview without one) */
  try { await homeKeep(id, "cc", ccScreenDraw, await ccScene(id, files, view)); }
  catch (e) { console.warn(`Control Center picture for ${id}:`, e); }
  return true;
}
/* One of them drawn at the console's size, 1920 x 1080 (the Themes app shows it pixel for pixel), and kept with the
   theme as `kind`. */
async function homeKeep(id, kind, draw, scene) {
  const c = document.createElement("canvas");
  c.width = 1920; c.height = 1080;
  const g = c.getContext("2d");
  g.imageSmoothingQuality = "high";
  draw(g, scene);
  const blob = await new Promise(r => c.toBlob(r, "image/jpeg", 0.92));
  if (!blob || !themeById(id)) return false;
  const bytes = new Uint8Array(await blob.arrayBuffer()), crc = hex8(crc32(bytes));
  const r = await api("PUT", "/api/theme/preview", { id, kind, crc }, bytes);
  return r.crc32 === crc && r.size === bytes.length;
}
async function homeDrawQueued() {
  if (homeDrawing) return;
  if (writing > 0 || $("#pv-overlay")) { homeTimer = setTimeout(homeDrawQueued, 1500); return; }   /* (after the uploads under way, or a preview being looked at) */
  homeDrawing = true;
  /* several at once (the first visit after an update, themes imported): a message says so, with how far it has got */
  let p = null, done = 0, drawn = 0;
  try {
    while (homeDirty.size) {
      const id = homeDirty.values().next().value, total = done + homeDirty.size;
      homeDirty.delete(id);
      if (!p && total > 1) p = progressToast("Drawing previews"), p.again = true;   /* (cut off, the next visit draws them) */
      if (p) p.set(`Drawing previews: ${(themeById(id) || { name: id }).name} (${done + 1} of ${total})`, done / total, (done + 1) / total);
      done++;
      let ok = false;
      try { ok = await homePicture(id); } catch (e) { console.warn(`home picture for ${id}:`, e); }
      if (!ok) continue;
      drawn++;
      homeDrawnAt.set(id, Date.now());
      await refreshStatus();
      const t = themeById(id), el = t && document.querySelector(`[data-cover="${CSS.escape(id)}"]`);
      if (el) el.outerHTML = cardPreview(t);
      if (t && state.route === "edit" && state.editId === id) {
        if ($("#cover-panel")) $("#cover-panel").innerHTML = coverPanel(t);
        syncNav("theme");
      }
    }
  } finally {
    homeDrawing = false;
    homePicsLater();
    if (p) p.done(drawn ? `Previews ready for ${plural(drawn, "theme")}: the library's cards, and Triangle in the Themes app.` : "", "ok");
  }
}
/* Once the page opens, on any page: themes with no home picture yet (made before 1.89, or imported) or no Control
   Center one (before 2.02), or one from another day (the console's games have moved on) or drawn before the drawing
   last changed (2.03: the standard look, a console tile in focus), get them, once per visit. */
const HOME_DRAWING = 1797383649;
function fillHomePictures() {
  const since = Math.max(Date.now() / 1000 - 86400, HOME_DRAWING);
  for (const t of state.status.themes) {
    if (!t.files || homeTried.has(t.id) || (t.homeTime && t.ccTime && t.homeTime > since)) continue;
    homeTried.add(t.id);
    homePictureSoon(t.id);
  }
}
