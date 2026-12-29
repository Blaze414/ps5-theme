"use strict";

/* ---- One background for every game and app ----

   Instead of each game's own picture behind the home screen while it is selected: the theme's background, or a
   picture of yours. This page makes one texture per size the console's games use (two on 13.42) and keeps them with
   the theme; the plugin puts them behind each installed game as it applies the theme, and behind games installed
   later (src/gamebg.c). A game you gave a background by hand keeps it. Your picture is kept as a 4K JPEG, so another
   size can be made from it later; while the theme has one, that is the picture used. */
const GAMEBG_W = 3840, GAMEBG_H = 2160;
let gameBg = { id: null, sizes: [], picture: false };
const gameBgOn = () => gameBg.id === state.editId && gameBg.sizes.length > 0;
const gameBgPictureUrl = id => `/api/theme/preview?${q({ id, kind: "gamebg" })}&v=${stamp}`;

async function readGameBg(id) {
  try { return { id, ...await api("GET", "/api/theme/game-background", { id }) }; }
  catch (e) { return { id, sizes: [], picture: false }; }
}
async function loadGameBg(id = state.editId) {
  const got = await readGameBg(id);
  if (id === state.editId) gameBg = got;
}

/* Each title with a background texture of its own, and the file the console shows: the installation's if it has one,
   else the metadata's (as src/gamebg.c chooses). `yours`: the theme has a background you chose for it. */
function gameBgTitles() {
  const out = [];
  for (const g of titleGroups()) {
    const set = g.sets.find(x => x.stem === "pic0"), at = dir => set && set.files.find(a => a.path === `${dir}/pic0.dds`);
    const asset = at(`/user/app/${g.title}/sce_sys`) || at(`/user/appmeta/${g.title}`);
    if (asset) out.push({ title: g.title, asset, yours: set.files.some(a => /^\/user\/app/.test(a.path) && state.files.has(a.path)) });
  }
  return out;
}

/* The room an apply needs for this, as the console's storage can't share files between folders: each folder's
   pictures are made ready again beside the ones shown, and the console's own are kept too, which they are already
   where the theme changes the folder. */
function gameBgCost(titles) {
  const had = new Set([...state.files].map(dirName)), dirs = new Set(titles.filter(t => !t.yours).map(t => dirName(t.asset.path)));
  return state.assets.reduce((n, a) => n + (dirs.has(dirName(a.path)) ? a.size * (had.has(dirName(a.path)) ? 1 : 2) : 0), 0);
}

/* The theme's background file as it is now, told apart from an earlier one by its size and time. */
async function gameBgThemeFile(id) {
  const { files } = await api("GET", "/api/theme/files", { id });
  const path = backgroundFile(files.map(f => f.path)), f = files.find(x => x.path === path);
  return f ? { path, is: `${path}|${f.size}|${f.time}` } : null;
}

/* The theme's background was changed since the textures were made from it (or taken out: null). */
const gameBgStale = (bg, choices) => !bg || bg.is !== choices.gameBg;

/* What the textures are made from: a theme's picture kept for this (`bg` null), or its background file. */
async function gameBgFile(id, bg) {
  if (!bg) {
    const res = await fetch(gameBgPictureUrl(id));
    if (!res.ok) throw new Error("your picture could not be read");
    return new File([await res.blob()], "background.jpg", { type: "image/jpeg", lastModified: Date.now() });
  }
  const kept = id === state.editId && state.sources.has(bg.path) ? await sourceFile(bg.path) : null;
  if (kept) return kept;
  const [src, w, h] = await backgroundPicture(id, bg.path), c = document.createElement("canvas");
  c.width = w; c.height = h;
  c.getContext("2d").drawImage(src, 0, 0, w, h);
  return new File([await new Promise(r => c.toBlob(r, "image/png"))], "background.png", { type: "image/png", lastModified: Date.now() });
}

/* One game's file for each size the console's games use. */
function gameBgSizes() {
  const sizes = new Map();
  for (const t of gameBgTitles()) if (!sizes.has(t.asset.size)) sizes.set(t.asset.size, t.asset);
  return sizes;
}

/* The textures of `sizes` made from `file`, all before `ready` (the old ones go), then sent to the theme. */
async function putGameBg(id, file, sizes, p, ready = async () => {}) {
  if (!sizes.size) throw new Error("no installed game or app has a background of its own");
  const made = [];
  for (const asset of sizes.values()) {
    const at = made.length;
    made.push([asset, await textureForAsset(file, asset.path, f => p.set("Making the background for every game…", (at + f) / sizes.size * 0.7))]);
  }
  await ready();
  for (let i = 0; i < made.length; i++) {
    p.set("Sending the background to the console…", 0.7 + 0.3 * i / made.length, 0.7 + 0.3 * (i + 1) / made.length);
    await uploadVerified("/api/theme/game-background", { id, path: made[i][0].path }, made[i][1]);
  }
}

/* For the open theme, from your picture or the theme's background. `missing`: only the sizes it hasn't yet (a game
   installed later). */
async function makeGameBg(p, missing = false) {
  const id = state.editId, sizes = gameBgSizes(), bg = gameBg.picture ? null : await gameBgThemeFile(id);
  if (!gameBg.picture && !bg) throw new Error("the theme has no background: give it one in Background first");
  if (bg && gameBgStale(bg, state.choices)) missing = false;   /* never two pictures at once */
  if (missing) for (const n of gameBg.sizes) sizes.delete(n);
  await putGameBg(id, await gameBgFile(id, bg), sizes, p, async () => {
    if (state.editId !== id) throw new Error("another theme was opened");
    if (!missing) await api("DELETE", "/api/theme/game-background", { id });
  });
  await setChoice(c => { if (bg) c.gameBg = bg.is; else delete c.gameBg; });
  await loadGameBg(id);
}

/* Mix and match: the same choice in the new theme `id` as in `from` (what mixThemeInfo read of it). Your picture
   comes along; "the theme's background" is the new theme's own. The background it was made from, for the choices. */
async function carryGameBg(from, id, p) {
  let bg = null;
  if (from.gameBg.picture) {
    const file = await gameBgFile(from.id, null);
    await uploadVerified("/api/theme/preview", { id, kind: "gamebg" }, file);
    await putGameBg(id, file, gameBgSizes(), p);
  } else {
    bg = await gameBgThemeFile(id);
    if (!bg) throw new Error("this mix has no background to put behind them");
    await putGameBg(id, await gameBgFile(id, bg), gameBgSizes(), p);
  }
  return bg ? bg.is : "";
}

async function gameBgDone() {
  stamp = Date.now();
  await refreshStatus();
  await loadGameBg();
  renderAspect(aspectById("titles"));
}

/* "off", "theme" or "picture" (`file`: the picture, when it is a new one). */
async function setGameBg(how, file = null) {
  const id = state.editId, was = gameBg, titles = gameBgTitles();
  if (how === "off") {
    if (gameBgOn()) {
      try { await api("DELETE", "/api/theme/game-background", { id }); } catch (e) { toast(e.message, "err"); }
    }
    await gameBgDone();
    return toast("Each game and app shows its own background again. Apply the theme to see it.", "ok");
  }
  const need = gameBgCost(titles), room = state.status && state.status.room;
  if (typeof room === "number" && need > room) {
    renderAspect(aspectById("titles"));
    return toast(`The console needs ${sizeOf(need)} free for this, and has ${sizeOf(room)}.`, "err", 9000);
  }
  const p = progressToast("Making the background for every game…");
  try {
    if (file) {
      const url = URL.createObjectURL(file);
      try {
        const [img, w, h] = await previewSource(url, false);
        await uploadVerified("/api/theme/preview", { id, kind: "gamebg" }, await previewJpeg(img, w, h, state.fit, GAMEBG_W, GAMEBG_H));
      } finally { URL.revokeObjectURL(url); }
      stamp = Date.now();
      gameBg = { ...gameBg, picture: true };
    } else if (how === "theme" && gameBg.picture) gameBg = { ...gameBg, picture: false };
    await makeGameBg(p);
    if (how === "theme" && was.picture) await api("DELETE", "/api/theme/preview", { id, kind: "gamebg" });
    p.done(`${how === "theme" ? "The theme's background" : "Your picture"} is behind ${plural(titles.filter(t => !t.yours).length, "game or app", "games and apps")}. Apply the theme to see it.`, "ok");
  } catch (e) {
    if (file && !was.picture) await api("DELETE", "/api/theme/preview", { id, kind: "gamebg" }).catch(() => {});
    p.done(`The background could not be made: ${e.message}.`, "err");
  }
  await gameBgDone();
}

/* Before a save: textures made from a background that is no longer the theme's. It never keeps the rest from being
   saved. A theme saved from the library isn't open here, so there it is only said. */
async function gameBgCatchUp(id) {
  let p = null;
  try {
    const open = id === state.editId && gameBg.id === id, on = open ? gameBg : await readGameBg(id);
    if (!on.sizes.length || on.picture) return;
    const bg = await gameBgThemeFile(id);
    if (!gameBgStale(bg, open ? state.choices : await api("GET", "/api/theme/choices", { id }))) return;
    if (!bg) {
      await api("DELETE", "/api/theme/game-background", { id });
      toast("The theme has no background any more, so each game and app shows its own.", "warn");
    } else if (open) await makeGameBg(p = progressToast("Making the background for every game…"));
    else return toast("The games still show the background from before. Open the theme, and in Games and apps choose The theme's background again.", "warn", 9000);
    if (open) await gameBgDone();
  } catch (e) { toast(`The background behind games and apps could not be made again: ${e.message}.`, "warn", 9000); }
  if (p) p.done();
}

/* A game installed later whose picture has a size the theme has no texture for yet: made as the theme is open. */
let gameBgRun = null, gameBgTried = "";
function autoGameBg() {
  if (!gameBgRun) gameBgRun = autoGameBgNow().catch(e => toast(`The background for a new game could not be made: ${e.message}.`, "err")).finally(() => { gameBgRun = null; });
  return gameBgRun;
}
async function autoGameBgNow() {
  if (state.route !== "edit" || !gameBgOn() || !gameBgTitles().some(t => !t.yours && !gameBg.sizes.includes(t.asset.size))) return;
  const id = state.editId, key = `${id}|${gameBgTitles().map(x => x.asset.size).sort()}`;
  if (gameBgTried === key) return;   /* (said once if it can't be made, not at every look) */
  gameBgTried = key;
  const t = themeById(id), yours = !!(t && t.unsaved), p = progressToast("Making the background for a new game…");
  try { await makeGameBg(p, true); } finally { p.done(); }
  if (!yours) await api("POST", "/api/theme/save", { id });   /* (applies it again if it is on the console) */
  await gameBgDone();
}

function gameBgHtml() {
  const titles = gameBgTitles();
  if (!titles.length) return "";
  setTimeout(autoGameBg);
  const on = gameBgOn(), how = !on ? "off" : gameBg.picture ? "picture" : "theme";
  const all = titles.filter(t => !t.yours).length, yours = titles.length - all;
  const hasBg = !!aspectReplaced(aspectById("background"));
  const folders = themeFolders(titles.filter(t => !t.yours).map(t => t.asset.path)), cost = gameBgCost(titles);
  const chip = (v, label, off = false) => `<button type="button" class="btn sm chip" data-act="gamebg" data-v="${v}" aria-pressed="${how === v}"${off ? " disabled" : ""}>${esc(label)}</button>`;
  const notes = [
    on ? `Behind ${plural(all, "game or app", "games and apps")}. Ones installed later get it about 2 minutes after the install.` : "",
    yours ? `${plural(yours, "game or app", "games and apps")} with a background you chose ${yours === 1 ? "keeps" : "keep"} it.` : "",
    cost && (!on || (themeById(state.editId) || {}).unsaved) ? `Applying this needs about ${sizeOf(cost)} free, for copies of their pictures.` : "",
    folders > maxFolders() ? `A theme can change ${maxFolders()} folders at most, and this one would need ${folders}: the rest keep their own background.` : "",
  ].filter(Boolean).join(" ");
  return `<section class="panel game-bg">
    <div class="form-title"><h3 class="sub-head" style="margin:0">Background behind games and apps</h3><span class="note">Shown on the home screen while a game or app is selected.</span></div>
    <div class="pv-tabs" style="flex-wrap:wrap;margin-bottom:12px" role="group" aria-label="Background behind games and apps">${chip("off", "Each one's own")}${chip("theme", "The theme's background", !hasBg)}${chip("picture", "A picture of yours")}${
      how === "picture" ? `<button class="btn sm ghost" type="button" data-act="gamebg-picture">Choose another</button>` : ""}</div>
    ${hasBg ? "" : `<p class="note">The theme's background: give this theme one in <b>Background</b> first.</p>`}
    ${notes ? `<p class="note">${esc(notes)}</p>` : ""}
  </section>`;
}
