"use strict";

/* ---- The console's own pictures, for the previews ----

   Where a theme leaves something as it is, the previews draw the console's own: its default home background and the
   Appearance themes' artwork (textures the browser can't read, decoded by the plugin to a picture at least `width`
   wide, else a quarter of its size: /api/asset/picture), the system tiles' icons, its interface icons (/api/ui-icon) and its SST font. All read from
   the console as the page runs; nothing of Sony's is in this page. */
const consolePics = new Map();   /* "width|path" -> a promise of an object URL, or null if it can't be drawn */
/* `theme` ({ id, v }): that theme's own texture, decoded the same way (/api/theme/picture, since 2.03), as the Themes
   app reads it too. */
function consoleTexture(path, width = 0, theme = null) {
  if (!path) return Promise.resolve(null);
  const key = `${width}|${path}${theme ? `|${theme.id}|${theme.v}` : ""}`;
  if (!consolePics.has(key)) consolePics.set(key, (async () => {
    try {
      const res = await fetch(theme ? `/api/theme/picture?${q(width ? { id: theme.id, path, width } : { id: theme.id, path })}&v=${theme.v}`
        : `/api/asset/picture?${q(width ? { path, width } : { path })}`);
      if (!res.ok) return null;
      const b = new Uint8Array(await res.arrayBuffer()), dv = new DataView(b.buffer);
      const w = dv.getUint32(0, true), h = dv.getUint32(4, true);
      if (!w || !h || b.length !== 8 + w * h * 4) return null;
      const c = document.createElement("canvas");
      c.width = w; c.height = h;
      c.getContext("2d").putImageData(new ImageData(new Uint8ClampedArray(b.buffer, 8, w * h * 4), w, h), 0, 0);
      return await new Promise(r => c.toBlob(x => r(x ? URL.createObjectURL(x) : null), "image/png"));
    } catch (e) { return null; }
  })());
  return consolePics.get(key);
}
const uiIconUrl = id => `/api/ui-icon?${q({ id })}`;
/* An icon as theme `id` (its files: `files`) has it: the console's own unless the theme changes the interface file. */
const UI_RCO_PATH = "/system_ex/vsh_asset/Sce.PlayStation.PUI_UI3.rco";
const themeIconUrl = (icon, id, files) => files.has(UI_RCO_PATH) ? `/api/theme/ui-icon?${q({ id, icon })}&v=${stamp}` : uiIconUrl(icon);
/* The console's interface font, loaded once under its own name. */
let consoleFontLoading = null;
function consoleFont() {
  if (consoleFontLoading) return consoleFontLoading;
  const a = (state.assets || []).find(x => /^SST-(Roman|Regular|Light)\.otf$/i.test(baseName(x.path)));
  if (!a || typeof FontFace !== "function") return (consoleFontLoading = Promise.resolve(null));
  return (consoleFontLoading = new FontFace("console-sst", `url("/api/asset?${q({ path: a.path })}")`).load()
    .then(f => { document.fonts.add(f); return "console-sst"; }).catch(() => null));
}
