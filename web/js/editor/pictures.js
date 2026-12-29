"use strict";

/* ---------------------------------------------------------------- your own pictures */

/* Your image as RGBA pixels at w x h (fitted as chosen above the sections),
   transparent where it doesn't reach. */
async function imageRgba(file, w, h) {
  return fittedRgba(await openPicture(file), w, h);
}
async function openPicture(file) {
  const url = URL.createObjectURL(file);
  try { return await loadImage(url); } finally { URL.revokeObjectURL(url); }
}
/* `img` as pixels; `place` moves the canvas before it is drawn (moving-icons.js). */
function fittedRgba(img, w, h, place = null) {
  const c = document.createElement("canvas");
  c.width = w; c.height = h;
  const g = c.getContext("2d", { colorSpace: "srgb", willReadFrequently: true });
  g.imageSmoothingQuality = "high";
  if (place) place(g);
  const iw = img.naturalWidth || img.width, ih = img.naturalHeight || img.height;
  let dw = w, dh = h;
  if (state.fit !== "stretch") {
    const sc = (state.fit === "cover" ? Math.max : Math.min)(w / iw, h / ih);
    dw = iw * sc; dh = ih * sc;
  }
  g.drawImage(img, (w - dw) / 2, (h - dh) / 2, dw, dh);
  return new Uint8Array(g.getImageData(0, 0, w, h).data.buffer);
}

/* Your image for one console picture, in exactly its format: a PNG written
   like the console's (pngFormat; bytes made already go in as they are), or the console's SVG with your image in
   it as a PNG at twice the SVG's size (at most 512 pixels). */
async function pictureFromImage(file, stock, kind) {
  if (file instanceof Uint8Array) return file;
  if (kind === "png") {
    const f = pngFormat(stock);
    if (!f || !f.writable) throw new Error("this picture's format can't be written");
    if (pngFrames(stock)) return movingPicture(file, stock, "still");   /* every frame, or the console's own would show after yours */
    return encodePng(await imageRgba(file, f.w, f.h), f, zlibDeflate);
  }
  const text = new TextDecoder().decode(stock), end = svgRootEnd(text);
  if (!end) throw new Error("this picture can't be replaced");
  const [, , vw, vh] = svgBox(text.slice(text.lastIndexOf("<svg", end), end));
  const scale = Math.min(512 / Math.max(vw, vh), 2 * Math.max(1, 128 / Math.max(vw, vh)));
  const w = Math.max(1, Math.round(vw * scale)), h = Math.max(1, Math.round(vh * scale));
  const c = document.createElement("canvas");
  c.width = w; c.height = h;
  c.getContext("2d").putImageData(new ImageData(new Uint8ClampedArray(await imageRgba(file, w, h)), w, h), 0, 0);
  return new TextEncoder().encode(svgWithImage(text, c.toDataURL("image/png")));
}

/* The theme's changes to a resource file: entry ("element\tattribute") ->
   bytes, for every embedded picture that differs from the console's. */
/* The theme's copy of each resource file, parsed: one per file (a resource file is up to 40 MB; keeping one per
   change would fill the browser's memory, the console's own browser first). */
const rcoThemeCache = new Map();
function rcoThemeCacheSet(key, value) {
  const file = key.slice(0, key.lastIndexOf("|") + 1);
  for (const k of [...rcoThemeCache.keys()]) if (k.slice(0, k.lastIndexOf("|") + 1) === file) rcoThemeCache.delete(k);
  rcoThemeCache.set(key, value);
}
/* Whether the theme's copy of a file is at hand (rcoChanges then needs no download). */
const rcoThemeReady = path => !state.files.has(path) || rcoThemeCache.has(`${state.editId}|${path}|${stamp}`);
const rcoThemeReading = new Map();
/* Whether two runs of bytes are the same, four at a time: a theme's interface file is 39 MB, and comparing it byte by
   byte through a callback stopped a phone's browser for over 4 seconds. */
function sameBytes(a, b) {
  if (a.length !== b.length) return false;
  let i = 0;
  if (a.byteOffset % 4 === 0 && b.byteOffset % 4 === 0) {
    const n = a.length >> 2, x = new Uint32Array(a.buffer, a.byteOffset, n), y = new Uint32Array(b.buffer, b.byteOffset, n);
    for (let k = 0; k < n; k++) if (x[k] !== y[k]) return false;
    i = n * 4;
  }
  for (; i < a.length; i++) if (a[i] !== b[i]) return false;
  return true;
}
const rcoFound = new WeakMap();   /* the theme's file, parsed -> a promise of what it changes, found once */
async function rcoDiffer(r, t) {
  const out = new Map(), theirs = new Map(t.files.map(f => [`${f.el}\t${f.attr}`, f]));
  let since = performance.now();
  for (const f of r.files) {
    const k = `${f.el}\t${f.attr}`, o = theirs.get(k);
    if (!o) continue;
    const b = rcoData(t, o);
    if (!sameBytes(rcoData(r, f), b)) out.set(k, b);
    if (performance.now() - since > 30) { await sleep(0); since = performance.now(); }   /* the page's turn */
  }
  return out;
}
/* What theme `id` (its files: `files`; the one being edited unless said) changes in interface file `path`. */
async function rcoChanges(path, id = state.editId, files = state.files) {
  const r = await rcoStock(path), out = new Map();
  if (!r || !files.has(path)) return out;
  const cacheKey = `${id}|${path}|${stamp}`;
  let t;
  if (rcoThemeCache.has(cacheKey)) t = rcoThemeCache.get(cacheKey);
  else {
    if (!rcoThemeReading.has(cacheKey)) {
      const key = `theme:${path}`, url = `/api/theme/file?${q({ id, path })}&v=${stamp}`;
      rcoThemeReading.set(cacheKey, (async () => {
        loadProgress(key, 0);
        await stoodStill();
        let res;
        try { res = await fetch(url); } catch (e) { throw new Error("the console could not be reached"); }
        const parsed = res.ok ? rcoParse(await readBytes(res, f => loadProgress(key, f))) : null;
        rcoThemeCacheSet(cacheKey, parsed);
        return parsed;
      })().finally(() => rcoThemeReading.delete(cacheKey)));
    }
    /* the file as read, even if a newer one has replaced it in the cache since */
    t = await rcoThemeReading.get(cacheKey);
  }
  if (!t) return out;
  if (!rcoFound.has(t)) rcoFound.set(t, rcoDiffer(r, t));
  return new Map(await rcoFound.get(t));   /* (a copy: callers add their own changes to it) */
}

async function rcoSave(path, changes) {
  let made = null;
  if (!changes.size) await resetAssets([{ path }]);
  else {
    made = rcoRebuild(await rcoStock(path), changes);
    await uploadVerified("/api/theme/file", { id: state.editId, path }, new Blob([made]));
    state.files.add(path);
  }
  stamp = Date.now();
  /* the file just sent is the theme's now: the next change starts from it without fetching it again */
  if (made) rcoThemeCacheSet(`${state.editId}|${path}|${stamp}`, rcoParse(made));
  await refreshStatus();
}

/* Changes to a resource file, one at a time: each reads the theme's file as the change before it left it (a
   change started meanwhile would otherwise start from the old file and undo the other when it is sent). */
let rcoWork = Promise.resolve(), rcoWaiting = 0;
function rcoQueued(label, fn, ownProgress = false) {
  const waiting = rcoWaiting++ > 0;
  const p = waiting || !ownProgress ? progressToast(waiting ? `${label}: waiting for the change before it…` : `${label}…`) : null;
  const run = rcoWork.then(async () => {
    if (p && ownProgress) { p.done("", ""); }
    else if (p) p.set(`${label}…`, 0.3);
    try { return await fn(); } finally { rcoWaiting--; if (p && !ownProgress) p.done("", ""); }
  });
  rcoWork = run.catch(() => {});
  return run;
}

function replacePicture(path, el, file) { return rcoQueued("Adding your picture", () => replacePictureNow(path, el, file), true); }
async function replacePictureNow(path, el, file) {
  const r = await rcoStock(path), pic = rcoPictures(r).find(p => p.el === el);
  if (!pic) return;
  const name = pic.files.length === 1 && pngFrames(rcoData(r, pic.files[0])) ? movingName(pic.id) : pic.id;
  const p = progressToast(`Adding your picture as ${name}…`);
  let ok = false;
  try {
    const changes = await rcoChanges(path);
    for (const f of pic.files) {
      if (!f.kind) throw new Error("this picture can't be replaced");
      changes.set(`${f.el}\t${f.attr}`, await pictureFromImage(file, rcoData(r, f), f.kind));
    }
    p.set(`Sending ${baseName(path)} to the console…`, 0.6);
    await rcoSave(path, changes);
    p.done(`${name} replaced and verified${pic.kind === "svg" ? " (a vector icon: your picture is drawn inside the console's own SVG)" : ""}. Apply the theme, then put the console in rest mode and wake it.`, "ok");
    ok = true;
  } catch (e) {
    p.done(`${name}: ${e.message}`, "err");
  }
  renderAspect(aspectById("interface"));
  return ok;
}

function resetPicture(path, el) { return rcoQueued("Putting the console's picture back", () => resetPictureNow(path, el)); }
async function resetPictureNow(path, el) {
  const r = await rcoStock(path), pic = rcoPictures(r).find(p => p.el === el);
  const changes = await rcoChanges(path);
  for (const f of pic.files) changes.delete(`${f.el}\t${f.attr}`);
  try { await rcoSave(path, changes); toast(`${pic.id} is back to the console's own.`, "ok"); }
  catch (e) { toast(e.message, "err"); }
  renderAspect(aspectById("interface"));
}
