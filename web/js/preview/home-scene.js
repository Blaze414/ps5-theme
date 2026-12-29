"use strict";

/* ---- What the home screen shows: the console's own rows (its app database), each title's name and icon, and the
   selected one's background, with the theme's pictures and font where it has them. All read as the page runs. */
let homeDb = null;   /* { at, rows }: read again after a minute, as games are played */
async function homeRows() {
  if (homeDb && Date.now() - homeDb.at < 60000) return homeDb.rows;
  let rows = null;
  try {
    const res = await fetch(`/api/app-db?v=${Date.now()}`);
    if (res.ok) rows = homeRowsOf(sqliteTable(new Uint8Array(await res.arrayBuffer()), "tbl_iconinfo_"));
  } catch (e) { /* a database this page can't read: the games the editor lists, in its order */ }
  if (!rows) rows = { games: ["NPXS40047", ...titleGroups().slice(0, 12).map(g => g.title), "NPXS40071"], media: ["NPXS40056", "NPXS40139"], apps: new Set(), names: new Map() };
  homeDb = { at: Date.now(), rows };
  return rows;
}
/* The console's pictures by title, read once per drawing: tile icons, games' pictures, tiles' own backgrounds. */
function homeIndex() {
  const bgs = new Map();
  let def = "";
  for (const a of state.assets || []) {
    const m = /\/vsh_asset\/bg_(NPXS\d+)\.dds(\.zst)?$/.exec(a.path);
    if (m) bgs.set(m[1], a.path);
    else if (!def && areaOf(a.path) === "Home: default background") def = a.path;
  }
  return { tiles: new Map(tileGroups().map(g => [g.title, g])), titles: new Map(titleGroups().map(g => [g.title, g])), bgs, def };
}
/* One of a title's pictures (icon0, pic0): the theme's copy if it has one, else the console's, PNG first. */
function homeTitlePicture(ix, T, stem, files) {
  const set = ((ix.titles.get(T) || {}).sets || []).find(x => x.stem === stem);
  if (!set) return stem === "icon0" ? `/user/appmeta/${T}/icon0.png` : "";
  const png = a => /\.png$/i.test(a.path), own = set.files.filter(a => files.has(a.path));
  return (own.find(png) || own[0] || set.files.find(a => a.path === `/user/appmeta/${T}/${stem}.png`) || set.files.find(png) || set.files[0]).path;
}
function homeIconPath(ix, T, files) {
  const g = ix.tiles.get(T);
  return g ? (g.icons.find(a => files.has(a.path)) || g.icons[0]).path : homeTitlePicture(ix, T, "icon0", files);
}
/* The background a title shows when selected: a system tile's own, a game's or app's picture, else the default one. */
function homeBgPath(ix, T, files) {
  return (/^NPXS/.test(T) ? ix.bgs.get(T) : homeTitlePicture(ix, T, "pic0", files)) || ix.def;
}
const homePics = new LimitedCache(80);   /* url -> a promise of something to draw (a picture or a canvas), or null */
/* The last few of those as large as a background: 8 MB each to draw. An older one is read again (the browser has it). */
const homeBig = new LimitedCache(8, key => homePics.map.delete(key));
/* Let go a while after they were last needed: going back and forth between pages finds them still there. */
let homeFree = 0;
function homePicsLater() {
  clearTimeout(homeFree);
  homeFree = setTimeout(() => {
    if (homeDrawing || $("#pv-overlay") || $("#ap-stage")) return homePicsLater();
    homeBig.clear();
    homePics.clear();
  }, 20000);
}
/* How wide a background is read for a drawing shown in `stage`: half the screen's 1920 is plenty on a phone. */
const stageWidth = stage => stage && stage.clientWidth <= 480 ? 960 : 1920;
/* What make() gives to draw, kept under `key`; null when it can't be read. */
function homeKept(key, make) {
  if (homeBig.has(key)) homeBig.set(key, key);   /* (used again: the newest) */
  return homePics.once(key, async () => {
    try {
      const pic = await make();
      if (pic && (pic.naturalWidth || pic.width) * (pic.naturalHeight || pic.height) > 5e5) homeBig.set(key, key);
      return pic;
    } catch (e) { return null; }
  });
}
/* A texture is kept no wider than `width` (a 4K one is 33 MB as a canvas, more than a phone's page may hold). */
function homePic(url, dds = false, width = 0) {
  if (!url) return Promise.resolve(null);
  return homeKept(`${width}|${url}`, async () => {
    if (!dds) return loadPicture(url, width || 1920);
    const res = await fetch(url);
    if (!res.ok) return null;
    let b = new Uint8Array(await res.arrayBuffer());
    if (b[0] === 0x28 && b[1] === 0xb5 && b[2] === 0x2f && b[3] === 0xfd) b = unzstdStored(b);
    const c = await ddsCanvas(b, true);
    if (!width || c.width <= width) return c;
    const small = document.createElement("canvas"), g = small.getContext("2d");
    small.width = width; small.height = Math.round(c.height * width / c.width);
    g.imageSmoothingQuality = "high";
    g.drawImage(c, 0, 0, small.width, small.height);
    return small;
  });
}
/* A file as the theme has it, or the console's own: a texture at least `width` wide (drawn at that width: the
   pictures kept with the theme are 1920 x 1080), else at a quarter of its size. */
async function homeFile(id, files, path, width = 0) {
  if (!path) return null;
  const dds = /\.dds(\.zst)?$/i.test(path);
  if (files.has(path)) {
    /* a texture through the plugin's decoder, which reads every frame the console's do (the page's reads only stored
       ones); the page's own if it can't */
    const own = dds ? await consoleTexture(path, width, { id, v: stamp }) : null;
    return own || homePic(`/api/theme/file?${q({ id, path })}&v=${stamp}`, dds, width);
  }
  if (dds) return consoleTexture(path, width);
  return homePic(`/api/asset?${q({ path })}`);
}
/* A background, at the screen's width: the theme's own through the picture made from it when it was added (quick to
   read), unless that is smaller (made before 2.02) and the file is a picture this page can read; else the file. */
async function homeBg(id, files, path, width = 1920) {
  const own = path && files.has(path) && backgroundFile([...files]) === path;
  const made = own ? await homePic(`/api/theme/preview?${q({ id, kind: "background" })}&v=${stamp}`) : null;
  if (made && ((made.naturalWidth || made.width) >= PREVIEW_W || /\.(mp4|webm|m4v)$/i.test(path))) return made;
  return (await homeFile(id, files, path, width)) || made;
}
/* The theme's font as the home screen uses it, loaded once per change of it; else the console's. */
const homeFonts = new Map();   /* theme -> { key, face, family } */
async function homeFont(id, files) {
  const fonts = [...files].filter(p => /\.otf$/i.test(p) && (FONT_LATIN.test(baseName(p)) || FONT_HOME.test(baseName(p))))
    .sort((a, b) => (FONT_LATIN.test(baseName(a)) ? 0 : 1) - (FONT_LATIN.test(baseName(b)) ? 0 : 1));
  if (!fonts.length || typeof FontFace !== "function") return (await consoleFont()) || "";
  const key = `${fonts[0]}|${stamp}`, had = homeFonts.get(id);
  if (had && had.key === key) return had.family;
  try {
    const family = `hs-${id}-${Date.now()}`, face = new FontFace(family, `url("/api/theme/file?${q({ id, path: fonts[0] })}&v=${stamp}")`);
    await face.load();
    document.fonts.add(face);
    if (had) try { document.fonts.delete(had.face); } catch (e) { /* gone */ }
    homeFonts.set(id, { key, face, family });
    return family;
  } catch (e) { return (await consoleFont()) || ""; }
}
/* The Appearance theme a theme's pictures are for: the standard one when it changes a background (a theme with
   both was seen on the console in the standard one), else the first whose home screen artwork it changes. */
const homeLookOf = files => backgroundFile([...files]) ? "default"
  : ["ps", "ps2", "ps3", "ps4"].find(l => files.has(apPath(l, "homeui"))) || "default";
/* The console's time (its time zone, from 2.03's status), as its home screen and the Themes app show it; else this
   device's. hsTime(ms) is a Date whose UTC fields are that time. */
const hsTime = (ms = Date.now()) => {
  const tz = state.status && Number.isInteger(state.status.tz) ? state.status.tz : -new Date(ms).getTimezoneOffset() * 60;
  return new Date(ms + tz * 1000);
};
const hsClock = (d = hsTime()) => `${d.getUTCHours()}:${String(d.getUTCMinutes()).padStart(2, "0")}`;
/* Where the card's picture looks: the tile whose background the theme changes, or a tile showing the default
   background when that is the one it changes (one of the console's own, if any), else the game played last. */
function homeCardView(rows, files, ix) {
  const bg = backgroundFile([...files]), tile = bg && /bg_(NPXS\d+)\./.exec(bg);
  for (const tab of ["games", "media"]) {
    const i = tile ? rows[tab].indexOf(tile[1]) : -1;
    if (i >= 0) return { tab, focus: i };
  }
  if (bg && bg === ix.def) {
    /* one of the console's own tiles showing one of the theme's pictures first: a game's name and Play button
       would sit over the background */
    const own = T => /^NPXS/.test(T) && files.has(homeBgPath(ix, T, files)), plain = T => homeBgPath(ix, T, files) === ix.def;
    for (const ok of [own, plain])
      for (const tab of ["games", "media"]) {
        const i = rows[tab].findIndex(ok);
        if (i >= 0) return { tab, focus: i };
      }
  }
  return { tab: "games", focus: rows.games.length > 2 ? 1 : 0 };
}
/* Everything homeScreenDraw needs, for theme `id` (its files: `files`) with tile `focus` of row `tab` selected. */
/* `width`: how wide the background is read, less than the screen's 1920 where it is shown small (a phone). */
async function homeScene(id, files, { tab, focus, look, width = 1920 }) {
  await loadAssets();
  const rows = await homeRows(), ix = homeIndex(), list = rows[tab] || rows.games;
  focus = Math.max(0, Math.min(focus, list.length - 1));
  const T = list[focus];
  const name = x => rows.names.get(x) || (state.tileNames && state.tileNames.get(x)) || (state.titleNames && state.titleNames.get(x)) || x;
  /* one background for every game: instead of the game's own texture, unless you chose that one by hand */
  const own = ((ix.titles.get(T) || {}).sets || []).find(x => x.stem === "pic0");
  const all = own && own.files.some(a => /\.dds$/.test(a.path)) && !own.files.some(a => files.has(a.path)) ? await readGameBg(id) : null;
  const shared = !!(all && all.sizes.length);
  const [tiles, bg, art, search, settings, font, avatar] = await Promise.all([
    Promise.all(list.map(async x => ({ id: x, name: name(x), img: await homeFile(id, files, homeIconPath(ix, x, files), HS.row.big) }))),
    shared && all.picture ? homePic(gameBgPictureUrl(id), false, width) : homeBg(id, files, shared ? ix.def : homeBgPath(ix, T, files), width),
    look && look !== "default" ? homeFile(id, files, apPath(look, "homeui"), 1920) : null,
    homePic(uiIconUrl("iconid_search")), homePic(uiIconUrl("iconid_settings")),
    homeFont(id, files),
    homePic("/api/avatar"),
  ]);
  const hubOf = x => x && !/^NPXS/.test(x) ? { name: name(x), button: rows.apps.has(x) ? "Start" : "Play" } : null;
  return { bg, art, avatar, tab, tabs: ["Games", "Media"], tiles, focus, clock: hsClock(), search, settings, font, hub: hubOf(T), hubOf };
}
