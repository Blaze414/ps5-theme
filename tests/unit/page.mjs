/* The manager in a real browser, against the test console (tests/host/run.sh serve): it is allowed in with a code,
   makes themes, puts a file of every kind everywhere one can go, presses every kind of button on every page, and
   checks what the console was left with. Any error the page throws fails it.
     NOTES='docker exec <container> cat /tmp/notifications.txt' node tests/unit/page.mjs http://localhost:18095
   BROWSER: any Chromium. WEB_RAN: what tests/unit/web.js wrote with WEB_COV=<file>, to say what neither ran. */
import { spawn, execFileSync, execSync } from "node:child_process";
import { mkdtempSync, writeFileSync, readFileSync, readdirSync, existsSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, dirname } from "node:path";
import { fileURLToPath } from "node:url";
import zlib from "node:zlib";
import assert from "node:assert/strict";

const URL_ = process.argv[2], HERE = dirname(fileURLToPath(import.meta.url)), DIR = mkdtempSync(join(tmpdir(), "page-")), PORT = +process.env.PORT || 9347, NAME = `Page <b>"${PORT}"`;
const BROWSER = process.env.BROWSER || "/Applications/Brave Browser.app/Contents/MacOS/Brave Browser";
if (!/^http:\/\/(localhost|127\.0\.0\.1):/.test(URL_ || "")) { console.log("usage: page.mjs http://localhost:18095   (a test console only: it changes everything it finds)"); process.exit(2); }
const sleep = ms => new Promise(r => setTimeout(r, ms));

/* ---- files to put in */
const chunk = (t, d) => { const b = Buffer.concat([Buffer.from(t), d]), n = Buffer.alloc(4), c = Buffer.alloc(4); n.writeUInt32BE(d.length); c.writeUInt32BE(zlib.crc32(b)); return Buffer.concat([n, b, c]); };
function png(w, h, px, frames) {
  const head = Buffer.alloc(13), at = (n, v) => { const b = Buffer.alloc(4 * v.length); v.forEach((x, i) => b.writeUInt32BE(x, i * 4)); return b; }; head.writeUInt32BE(w, 0); head.writeUInt32BE(h, 4); head[8] = 8; head[9] = 6;
  const data = f => { const r = Buffer.alloc((w * 4 + 1) * h); for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) r.set(px(x, y, f), y * (w * 4 + 1) + 1 + x * 4); return zlib.deflateSync(r); };
  const out = [Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk("IHDR", head)];
  if (!frames) out.push(chunk("IDAT", data(0)));
  else { out.push(chunk("acTL", at(0, [frames, 0]))); let q = 0; for (let f = 0; f < frames; f++) { out.push(chunk("fcTL", Buffer.concat([at(0, [q++, w, h, 0, 0]), Buffer.from([0, 1, 0, 10, 0, 0])]))); out.push(f ? chunk("fdAT", Buffer.concat([at(0, [q++]), data(f)])) : chunk("IDAT", data(f))); } }
  return Buffer.concat([...out, chunk("IEND", Buffer.alloc(0))]);
}
function wav(sec, f) { const n = sec * 48000, b = Buffer.alloc(44 + n * 4); b.write("RIFF"); b.writeUInt32LE(36 + n * 4, 4); b.write("WAVEfmt ", 8); b.writeUInt32LE(16, 16); b.writeUInt16LE(1, 20); b.writeUInt16LE(2, 22); b.writeUInt32LE(48000, 24); b.writeUInt32LE(192000, 28); b.writeUInt16LE(4, 32); b.writeUInt16LE(16, 34); b.write("data", 36); b.writeUInt32LE(n * 4, 40); for (let i = 0; i < n; i++) { const v = 9000 * Math.sin(2 * Math.PI * f * i / 48000); b.writeInt16LE(v, 44 + i * 4); b.writeInt16LE(v, 46 + i * 4); } return b; }
const put = (n, b) => { writeFileSync(join(DIR, n), b); return join(DIR, n); };
const F = {
  image: put("picture.png", png(640, 360, (x, y) => [x & 255, y & 255, 120, 255])), moving: put("moving.png", png(64, 64, (x, y, f) => [f * 60, x * 3, y * 3, 255], 4)),
  svg: put("mark.svg", '<svg xmlns="http://www.w3.org/2000/svg" width="64" height="64" viewBox="0 0 64 64"><circle cx="32" cy="32" r="20" fill="#fff"/></svg>'), audio: put("song.wav", wav(30, 330)), audio2: put("two.wav", wav(12, 520)),
  notpicture: put("broken.png", Buffer.from("this is not a picture")), notsound: put("broken.wav", Buffer.from("nor is this a sound")), font: join(DIR, "own.ttf") };
execFileSync("python3", ["-c", `import sys; sys.path.insert(0, ${JSON.stringify(join(HERE, "../host"))}); import font_fixture as F; open(sys.argv[1], "wb").write(F.${process.env.FONT_FN || "font()"})`, F.font]);

/* ---- the browser */
const proc = spawn(BROWSER, ["--headless=new", `--remote-debugging-port=${PORT}`, `--user-data-dir=${join(DIR, "profile")}`, "--no-first-run", "--mute-audio", "--autoplay-policy=no-user-gesture-required", "--window-size=1400,1000", "about:blank"], { stdio: "ignore" });
process.on("exit", () => { proc.kill(); try { rmSync(DIR, { recursive: true, force: true, maxRetries: 5, retryDelay: 100 }); } catch { /* its profile, still closing */ } });
let target; for (let i = 0; i < 100 && !target; i++) { try { target = (await (await fetch(`http://127.0.0.1:${PORT}/json/list`)).json()).find(t => t.type === "page"); } catch { /* starting */ } if (!target) await sleep(100); }
const ws = new WebSocket(target.webSocketDebuggerUrl); await new Promise(r => { ws.onopen = r; });
let seq = 0, next = [], opened = 0; const waiting = new Map(), errors = [];
const send = (method, params = {}) => new Promise((ok, no) => { waiting.set(++seq, { ok, no }); ws.send(JSON.stringify({ id: seq, method, params })); });
const fileFor = accept => next.length ? next.shift() : /ttf|otf/.test(accept) ? F.font : /zip/.test(accept) ? null : /audio|wav/.test(accept) && !/image/.test(accept) ? F.audio2 : /video\/mp4/.test(accept) && !/image/.test(accept) ? null : F.image;
ws.onmessage = async e => {
  const m = JSON.parse(e.data), w = m.id && waiting.get(m.id);
  if (w) { waiting.delete(m.id); return m.error ? w.no(new Error(m.error.message)) : w.ok(m.result); }
  if (m.method === "Runtime.exceptionThrown") errors.push(m.params.exceptionDetails.exception?.description || m.params.exceptionDetails.text);
  if (m.method === "Page.javascriptDialogOpening") send("Page.handleJavaScriptDialog", { accept: true });
  if (m.method === "Page.fileChooserOpened") { opened++; const f = fileFor(await run("$('#picker').accept")); if (f) await send("DOM.setFileInputFiles", { files: [f], backendNodeId: m.params.backendNodeId }); }
};
const run = async (code, userGesture = true) => { const r = await send("Runtime.evaluate", { expression: code, awaitPromise: true, returnByValue: true, userGesture }); if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description || r.exceptionDetails.text); return r.result.value; };
const until = async (code, why, ms = 20000) => { const t = Date.now(); for (;;) { let v; try { v = await run(code); } catch { /* the page is loading */ } if (v) return v; if (Date.now() - t > ms) throw new Error(`never: ${why || code}\n${await run("(($(\"#pane\") || document.body).innerText + JSON.stringify([...rcoFailed])).slice(0, 700)").catch(() => "")}`); await sleep(40); } };
const idle = async (ms = 60000) => { await sleep(60); await until("!writing && !progressStack.length && !styling && !autoRun && !document.querySelector('.busy, #view .loading, .game-bg [data-v=picture]:disabled')", "the page came to rest", ms); };
const go = async h => { await run(`location.hash = ${JSON.stringify(h)}`); await idle(); };
const press = async (sel, file) => { if (file) next.push(file); assert.ok(await run(`(e => { if (!e) return false; e.click(); return true; })(document.querySelector(${JSON.stringify(sel)}))`), `nothing to press: ${sel}`); await idle(); };
const set = async (sel, v, ev = "change") => { await run(`(e => { ${typeof v === "boolean" ? `e.checked = ${v}` : `e.value = ${JSON.stringify(String(v))}`}; e.dispatchEvent(new Event("input", { bubbles: true })); ${ev === "change" ? 'e.dispatchEvent(new Event("change", { bubbles: true }))' : ""}; })(document.querySelector(${JSON.stringify(sel)}))`); await idle(); };
const api = (m, p, a = {}, body) => run(`api(${JSON.stringify(m)}, ${JSON.stringify(p)}, ${JSON.stringify(a)}${body === undefined ? "" : `, ${JSON.stringify(body)}`})`);
const files = async id => (await api("GET", "/api/theme/files", { id })).files.map(f => f.path || f).sort();
const theme = id => run(`refreshStatus().then(() => themeById(${JSON.stringify(id)}))`);
const said = () => run("[...document.querySelectorAll('.toast')].map(t => t.innerText.trim()).join(' | ')");

let failed = 0; const only = process.env.ONLY && new RegExp(process.env.ONLY);   /* (so several can run at once, each with a PORT and a theme of its own) */
async function test(name, fn) { if (only && !only.test(name) && !name.startsWith("*")) return; const t = Date.now(), e0 = errors.length; next = []; try { await fn(); assert.deepEqual(errors.slice(e0), [], "the page threw"); console.log(`ok    ${name}  (${Date.now() - t} ms)`); } catch (e) { failed++; console.log(`FAIL  ${name}\n  ${String(e.stack).split("\n").slice(0, 10).join("\n  ")}\n  toasts: ${await said().catch(() => "")}`); } }

for (const d of ["Page", "Runtime", "DOM", "Profiler"]) await send(`${d}.enable`);
await send("Page.setInterceptFileChooserDialog", { enabled: true }); await send("Browser.setDownloadBehavior", { behavior: "allow", downloadPath: DIR });
await send("Profiler.startPreciseCoverage", { callCount: true, detailed: false });
/* which functions ran, kept across reloads (each load is a new script) */
const ran = new Map(); const tally = async () => { for (const s of (await send("Profiler.takePreciseCoverage")).result) if (s.url.startsWith(URL_)) for (const f of s.functions) if (f.functionName) ran.set(f.functionName, (ran.get(f.functionName) || 0) + f.ranges[0].count); };

await test("*a device is let in with the console's code", async () => {
  await send("Page.navigate", { url: URL_ }); await until("!!document.querySelector('.gate, #library, .lib, [data-act=new]')");
  if (!await run("!!document.querySelector('.gate')")) return;   /* (let in before) */
  await run("pairFinish()"); assert.match(await run("$('#pair-msg').innerText"), /6 digits/);
  await run("document.querySelector('[data-act=pair-start]').click()"); await until("!$('#pair').hidden");
  await run("$('#pair-code').value = '000000'; pairFinish()"); assert.ok(await run("$('#pair-msg').classList.contains('err')"));
  await run("document.querySelector('[data-act=pair-start]').click()"); await sleep(300);
  const code = execSync(process.env.NOTES).toString().match(/\b(\d{3}) ?(\d{3})\b(?![\s\S]*\b\d{3} ?\d{3}\b)/); await tally();
  await run(`$('#pair-code').value = '${code[1]} ${code[2]}'; document.querySelector('#pair button').click()`); await until("typeof state !== 'undefined' && !!state.status && !document.querySelector('.gate')", "let in"); await idle();
});
await test("*a theme is made", async () => {
  await go("#/library"); await press("[data-act=new]"); await set("#new-name", NAME, "input"); await run("document.querySelector('#create').requestSubmit()"); await until("state.route === 'edit'"); await idle();
  assert.ok((await run("themeById(state.editId).name")).startsWith(NAME)); assert.ok(!await run(`[...document.querySelectorAll("b")].some(b => b.textContent === '"${PORT}"')`), "the name was read as HTML"); globalThis.id = await run("state.editId");
});
if (!globalThis.id) { console.log("no theme to go on with"); process.exit(1); }
/* What each part of the editor takes, and that the console has it afterwards. */
const sections = ["background", "icons", "music", "sounds", "fonts", "animations", "video", "appearance", "textures", "tiles", "control-center", "titles", "interface", "images"];
await test("a background goes to every area", async () => {
  await go(`#/edit/${id}/background`); const n = (await files(id)).length; await press("[data-act=attach-aspect]", F.image); const now = await files(id); assert.ok(now.length > n && now.some(f => /bg_hub_default/.test(f)), now.join());
  await until("!!document.querySelector('[data-act=reset-all]')", "the button to reset it");   /* drawn after the status is read again */
  await press("[data-act=reset-all]"); await press("[data-act=cancel-off]"); assert.equal((await files(id)).length, now.length); await press("[data-act=reset-all]"); await press("[data-act=confirm-off]"); assert.ok(!(await files(id)).some(f => /bg_hub_default/.test(f)));
  await press("[data-act=attach-aspect]", F.image);
});
await test("a file that isn't what it says is refused, and nothing changes", async () => {
  for (const [part, f] of [["background", F.notpicture], ["music", F.notsound], ["fonts", F.notpicture]]) { await go(`#/edit/${id}/${part}`); const was = await files(id); await run("document.querySelectorAll('.toast').forEach(t => t.remove())"); await press("#pane [data-act=attach-aspect], #pane [data-act=attach-group], #pane [data-act=fonts-latin]", f); assert.deepEqual(await files(id), was, part); assert.ok(await run("!!document.querySelector('.toast.err')"), `${part}: ${await said()}`); }
});
await test("home music, its part and its playlist", async () => {
  await go(`#/edit/${id}/music`); await press("#pane [data-act=attach-aspect]", F.audio); if (!await run("!!state.trim")) await until("!!state.trim", "the part editor opened");
  for (const o of ["loop-first", "alternate", "music-first", "music"]) { await set("#trim-order", o); await run("drawTrim()"); }
  for (const k of ["ArrowRight", "ArrowLeft", "PageUp", "PageDown", "Home", "End"]) await run(`document.querySelector('#h-start, [id*=start]').dispatchEvent(new KeyboardEvent("keydown", { key: "${k}", bubbles: true }))`);
  await set("#trim-start-time", "0:02.5"); await set("#trim-end-time", "0:12"); for (let i = 0; i < await run("$('#trim-loop').options.length"); i++) await set("#trim-loop", i); await press("[data-act=trim-play]"); await press("[data-act=trim-play]"); await press("[data-act=trim-seam]"); await run("stopPreview()");
  await press("[data-act=trim-save]"); await until("!state.trim"); await idle(); assert.ok((await theme(id)).music, "no music kept");
  await press("[data-act=song-add]", F.audio2); if (await run("!!state.trim")) await press("[data-act=trim-save]"); await idle(); assert.equal((await theme(id)).musicSequence?.length, 2, JSON.stringify(await theme(id)));
  await press("[data-act=song-down]"); await press("[data-act=pl-play]"); await run("stopPreview()"); await press("[data-act=pl-seam]"); await run("stopPreview()"); for (const v of [1, 2, 0]) await set("#pl-join", v); await set("#pl-end", "loop-last"); await set("#pl-end", "loop-all"); await press("[data-act=song-part]"); await press("[data-act=trim-save]"); await press("[data-act=song-replace]", F.audio); if (await run("!!state.trim")) await press("[data-act=trim-save]");
  await set("#music-gain", 3); await press("[data-act=song-remove]"); assert.ok(((await theme(id)).musicSequence || []).length < 2);
  await go("#/library"); if (await run("!!document.querySelector('[data-act=wav-play]')")) { await press("[data-act=wav-play]"); await press("[data-act=wav-play]"); }
});
/* Every kind of button (and one of each choice it offers), every field, on every part, twice around: some show only
   once others were used. Each starts from the part's own page. */
const skip = new Set(["delete", "export", "sign-off", "access-mode", "access-forget", "import", "apply", "discard"]), pressed = new Set();
async function around(hash) {
  for (let round = 0; round < 2; round++) {
    await go(hash);
    const acts = await run(`[...document.querySelectorAll("#view [data-act], #view .tile")].map(e => [e.dataset.act || "tile", e.dataset.v || e.dataset.view || "", e.dataset.aspect || ""]).filter((x, i, a) => a.findIndex(y => y.join() === x.join()) === i)`);
    for (const [act, v, asp] of acts) {
      const key = `${act}|${v}|${asp}|${round}`; if (skip.has(act) || pressed.has(key)) continue; pressed.add(key);
      if (await run("location.hash") !== hash) await go(hash);
      const sel = (act === "tile" ? "#view .tile" : `#view [data-act="${act}"]`) + (v ? `[data-v="${v}"]` : "") + (asp ? `[data-aspect="${asp}"]` : "") + ":not([disabled])";
      if (!await run(`!!document.querySelector(${JSON.stringify(sel)}) || !!document.querySelector(${JSON.stringify(sel.replace("data-v", "data-view"))})`)) continue;
      try { await run(`(document.querySelector(${JSON.stringify(sel)}) || document.querySelector(${JSON.stringify(sel.replace("data-v", "data-view"))})).click()`); await idle(); } catch (e) { throw new Error(`${hash} ${key}: ${e.message}`); }
      if (await run("!!document.querySelector('#pv-overlay')")) { for (const s of ["cc", "home"]) if (await run(`!!document.querySelector('[data-act=pv-view][data-view=${s}]')`)) await press(`[data-act=pv-view][data-view=${s}]`); await press("[data-act=pv-refresh]"); await press("[data-act=pv-close]"); }
      if (await run("typeof bge !== 'undefined' && !!bge")) { for (const a of ["bge-zoom", "bge-reset", "bge-file", "bge-fromtheme", "bge-save"]) if (await run(`!!document.querySelector('[data-act=${a}]')`)) await press(`[data-act=${a}]`); await run("bgeClose()"); }
    }
    await go(hash);
    for (const f of await run(`[...document.querySelectorAll("#view input:not([type=file]), #view select")].filter(e => e.id !== "keep-originals" || true).map(e => [e.id ? "#" + e.id : e.dataset.pad ? "[data-pad]" : e.dataset.keep ? "[data-keep]" : e.dataset.place ? "[data-place]" : e.dataset.filterAspect ? "[data-filter-aspect]" : "", e.type, e.tagName === "SELECT" ? [...e.options].map(o => o.value) : e.value]).filter((x, i, a) => x[0] && a.findIndex(y => y[0] === x[0]) === i)`)) {
      const there = () => run(`!!document.querySelector(${JSON.stringify(f[0])})`);
      if (f[1] === "checkbox") { const c = await run(`document.querySelector(${JSON.stringify(f[0])})?.checked`); for (const x of [!c, c]) if (await there()) await set(f[0], x); }
      else if (Array.isArray(f[2])) { for (const x of f[2].slice(0, 5).concat(f[2][0])) if (await there()) await set(f[0], x); }
      else if (f[1] === "range" || f[1] === "number") { for (const x of ["40", f[2]]) if (await there()) await set(f[0], x); }
      else if (f[1] === "color") { if (await there()) await set(f[0], "#336699"); }
      else if (await there() && !/pair|sign/.test(f[0])) { await set(f[0], "a"); await sleep(270); if (await there()) await set(f[0], f[2]); }
    }
  }
}
for (const s of sections) await test(`every button of ${s}`, () => around(`#/edit/${id}/${s}`));
await test("the theme's own page and settings", async () => { await around(`#/edit/${id}`); for (const p of await run("[...new Set(['', ...[...document.querySelectorAll('[href^=\"#/settings\"]')].map(a => a.getAttribute('href').split('/')[2] || '')])]")) await around(`#/settings/${p}`); for (const p of ["devices", "log", "storage", "signing", "about", "software"]) await around(`#/settings/${p}`); });
await test("an apply that fails twice in the same words is told both times", async () => {   /* (it waited 3 minutes for other words) */
  await go("#/library"); const empty = await run(`createTheme(uniqueName("Empty"), "any")`); for (let i = 0; i < 2; i++) { await run("document.querySelectorAll('.toast').forEach(t => t.remove())"); await run(`applyTheme(${JSON.stringify(empty)})`); await idle(10000); assert.match(await said(), /not applied/); } await run(`applyTheme("none")`); await idle(20000);
});
await test("save, discard and apply", async () => {
  await go(`#/edit/${id}`); await run(`applyPressed(${JSON.stringify(id)})`); await until("state.status && !state.status.applying", "applied", 60000); await idle(); const t = await theme(id); assert.equal(await run("state.status.active"), id, await run("state.status.result")); assert.ok(!t.unsaved, "still unsaved after Save and apply");
  await go(`#/edit/${id}/background`); await press("[data-act=attach-aspect]", F.image); await press("[data-act=reset-all]"); await press("[data-act=confirm-off]"); assert.ok((await theme(id)).unsaved, "the change isn't told of"); await go(`#/edit/${id}`); await press("[data-act=discard]"); assert.ok((await theme(id)).unsaved, "discarded at the first press"); await press("[data-act=discard]"); assert.ok(!(await theme(id)).unsaved, "discarded, and still unsaved");
});
await test("taking a theme off says so once it is off", async () => {   /* (it said the last outcome's words, while the overlays were still coming off) */
  await go("#/library"); await run(`applyTheme(${JSON.stringify(id)})`); await until(`state.status.applied === ${JSON.stringify(id)} && !state.status.applying`, "applied", 60000); await idle(); await run("document.querySelectorAll('.toast').forEach(t => t.remove())");
  await run(`applyTheme("none")`); await idle(20000); assert.match(await said(), /No theme: the console's own look/); assert.equal(await run("state.status.applied"), "");
});
await test("export, import, duplicate, mix", async () => {
  await go(`#/edit/${id}/background`); await press("[data-act=attach-aspect]", F.image); await run(`(async () => { const c = document.createElement("canvas"); c.width = 64; c.height = 36; await uploadVerified("/api/theme/preview", { id: ${JSON.stringify(id)}, kind: "picture" }, await new Promise(r => c.toBlob(r, "image/jpeg"))); })()`); await go(`#/edit/${id}/titles`); await press("[data-act=gamebg][data-v=theme]"); await go("#/library"); const before = readdirSync(DIR), mine = await files(id); await run(`exportTheme(${JSON.stringify(id)})`); let z; for (let i = 0; i < 200 && !z; i++) { z = readdirSync(DIR).find(f => f.endsWith(".zip") && !before.includes(f)); await sleep(50); } assert.ok(z, "nothing was downloaded"); await idle();
  const had = await run("state.status.themes.map(t => t.id)"), ours = `state.status.themes.filter(t => !${JSON.stringify(had)}.includes(t.id) && t.name.startsWith(${JSON.stringify(NAME)}))`;   /* (other browsers make themes meanwhile) */
  await press("[data-act=import]", join(DIR, z)); await until(`${ours}.length === 1`, "imported"); await idle(); const copy = await run(`${ours}[0].id`); assert.deepEqual(await files(copy), mine);
  const bad = readFileSync(join(DIR, z)); bad[bad.length >> 1] ^= 255; await press("[data-act=import]", put("bad.zip", bad)); await sleep(500); await idle(); await run("refreshStatus()"); assert.equal(await run(`${ours}.length`), 1, "a damaged export was kept");
  await run(`duplicateTheme(${JSON.stringify(id)})`); await idle(); await until(`${ours}.length === 2`, "duplicated"); await go("#/library"); await press("[data-act=new]"); await press("[data-act=new-start][data-v=mix]"); await until("!!state.mix", "mix opened");
  await until("!state.mix.loading && !!document.querySelector('[data-act=mix-fill]')", "the themes were read"); await press(`[data-act=mix-fill][data-v="${id}"]`); for (const p of ["rco", "tiles", "background"]) if (await run(`!!document.querySelector('[data-act=mix-elements][data-part="${p}"]')`)) { await press(`[data-act=mix-elements][data-part="${p}"]`); if (await run("!!document.querySelector('[data-act=mix-elem-pick]')")) await press("[data-act=mix-elem-pick]"); await press(`[data-act=mix-elements][data-part="${p}"]`); }
  await press(`[data-act=mix-fill][data-v="${id}"]`);
  await set("#new-name", "Mixed", "input"); await run("document.querySelector('#create').requestSubmit()"); await until("state.status.themes.some(t => t.name === 'Mixed')", `mixed: ${await said()}`, 60000); await idle(); const mixed = await run("state.status.themes.filter(t => /^Mixed/.test(t.name)).at(-1).id"); assert.deepEqual(await files(mixed), mine, "a mix of everything from one theme isn't that theme"); assert.ok((await api("GET", "/api/theme/game-background", { id: mixed })).sizes?.length, "the background behind games stayed behind");
});
await test("dropped files", async () => {
  await go("#/library"); const drop = (sel, name, type, data) => run(`(() => { const d = new DataTransfer(), t = document.querySelector(${JSON.stringify(sel)}) || document.body; d.items.add(new File([Uint8Array.from(atob("${data.toString("base64")}"), c => c.charCodeAt(0))], "${name}", { type: "${type}" })); for (const k of ["dragenter", "dragover", "dragleave", "dragenter", "drop"]) t.dispatchEvent(new DragEvent(k, { bubbles: true, cancelable: true, dataTransfer: d })); })()`);
  await drop("body", "x.txt", "text/plain", Buffer.from("x")); await idle(); assert.ok(!await run("$('#drop').classList.contains('on')")); await go(`#/edit/${id}/background`); await drop("[data-drop]", "p.png", "image/png", readFileSync(F.image)); await sleep(300); await idle();
});
await test("every page at phone size, one after another without waiting", async () => {
  await send("Emulation.setDeviceMetricsOverride", { width: 390, height: 844, deviceScaleFactor: 2, mobile: true });
  for (let k = 0; k < 3; k++) for (const h of ["#/library", ...sections.map(s => `#/edit/${id}/${s}`), "#/settings", "#/settings/log", `#/edit/${id}`]) { await run(`location.hash = ${JSON.stringify(h)}`); await sleep(k * 25); }
  await idle(); for (const h of ["#/library", `#/edit/${id}`, ...sections.map(s => `#/edit/${id}/${s}`), "#/settings", "#/settings/devices"]) { await go(h); const w = await run("document.documentElement.scrollWidth"); assert.ok(w <= 391, `${h} is ${w} px wide on a 390 px phone`); }
  await send("Emulation.clearDeviceMetricsOverride");
});
await test("tiles and games are listed by name, beside many buttons too", async () => {   /* (2.18 to 2.24 said "(no name)", and five buttons left a game's name no width) */
  await send("Emulation.setDeviceMetricsOverride", { width: 1024, height: 768, deviceScaleFactor: 1, mobile: false });
  await go(`#/edit/${id}/tiles`); await until("!document.querySelector('#pane').textContent.includes('Reading…')", "the tiles' names were read"); assert.match(await run("document.querySelector('#pane').textContent"), /PlayStation Plus/);
  await go(`#/edit/${id}/titles`); await until("!!document.querySelector('#pane .row-item .acts')", "the games were read"); await run("document.querySelectorAll('#pane .row-item .acts').forEach(a => { while (a.children.length < 5) a.append(Object.assign(document.createElement('button'), { className: 'btn sm', textContent: 'Change other artwork (pic1)' })); })");
  const w = await run("Math.min(...[...document.querySelectorAll('#pane .row-item .info')].map(e => e.getBoundingClientRect().width))"); assert.ok(w >= 100, `a name has ${w} px`); assert.ok(await run("document.documentElement.scrollWidth <= innerWidth"), "the page is wider than the window");
  await send("Emulation.clearDeviceMetricsOverride");
});
await test("a card's More", async () => {
  const other = await run(`createTheme(uniqueName("Kept"), "any")`); await go("#/settings"); await go("#/library");
  const more = `document.querySelector('[data-act=delete][data-id="${other}"]').closest('.more')`, del = `[data-act=delete][data-id="${other}"]`, open = () => run(`${more}.open`), seen = () => run(`document.querySelector('${del}').checkVisibility()`);
  const tall = () => run("[...document.querySelectorAll('.card')].map(c => Math.round(c.getBoundingClientRect().height)).join()"), was = await tall();
  assert.ok(!await seen(), "Delete shows before More is pressed"); await run(`${more}.querySelector('summary').click()`); assert.ok(await seen()); assert.equal(await tall(), was, "opening it moved the cards");
  await run("document.querySelector('.more:not([open]) summary')?.click()"); assert.ok(!await open(), "two open at once"); await run(`${more}.querySelector('summary').click()`);
  await press(del); assert.ok(await open(), "closed at the first press of Delete"); assert.match(await run(`document.querySelector('${del}').textContent`), /Press again/);
  await run("document.dispatchEvent(new KeyboardEvent('keydown', { key: 'Escape', bubbles: true }))"); await sleep(50); assert.ok(!await open()); assert.ok(await run(`document.activeElement === ${more}.querySelector('summary')`));
  await run(`${more}.querySelector('summary').click()`); assert.equal(await run(`document.querySelector('${del}').textContent`), "Delete"); await press(del); await run("renderLibrary()"); await run(`${more}.querySelector('summary').click()`); await press(del); assert.ok(await theme(other), "deleted at one press of Delete");
  await run("document.querySelector('h1').click()"); assert.ok(!await open(), "a press elsewhere leaves it open");
});
await test("the console goes away and comes back", async () => {
  await go("#/library"); await send("Network.enable"); await send("Network.emulateNetworkConditions", { offline: true, latency: 0, downloadThroughput: 0, uploadThroughput: 0 }); await sleep(2500); await run("Promise.allSettled([refreshStatus(), openThemePart(state.status.themes[0].id)])");
  await send("Network.emulateNetworkConditions", { offline: false, latency: 0, downloadThroughput: -1, uploadThroughput: -1 }); await sleep(2500); assert.ok(await run("!!state.status && state.status.themes.length > 0 && !document.querySelector('.gate')")); await idle();
});
await test("who can open it, signing, deleting", async () => {
  await go("#/settings/devices"); for (const v of await run("[...document.querySelectorAll('[data-act=access-mode]')].map(e => e.dataset.v || e.dataset.mode).filter(v => v !== 'console')")) await run(`(document.querySelector('[data-act=access-mode][data-v="${v}"], [data-act=access-mode][data-mode="${v}"]') || { click() {} }).click()`).then(() => idle());
  for (const p of ["", "signing", "themes"]) { await go(`#/settings/${p}`); if (await run("!!document.querySelector('#sign input')")) { await run("document.querySelector('#sign input').value = 'Tester'; document.querySelector('#sign').requestSubmit()"); await idle(); await run(`exportTheme(${JSON.stringify(id)})`); await idle(); await run("document.querySelector('[data-act=sign-off]')?.click()"); await idle(); break; } }
  await go("#/settings/devices"); if (await run("document.querySelectorAll('[data-act=access-forget]').length > 1")) { const d = await run("[...document.querySelectorAll('[data-act=access-forget]')].map(e => e.dataset.v).find(v => !state.access.devices.find(d => d.id === v)?.thisOne)"), b = `[data-act=access-forget][data-v="${d}"]`; await press(b); assert.ok(await run(`!!document.querySelector('${b}')`), "forgotten at the first press"); await press(b); assert.ok(!await run(`!!document.querySelector('${b}')`)); }
  const other = await run(`createTheme(uniqueName("Goes"), "any")`); await go("#/library"); await run("render()"); const b = `[data-act=delete][data-id="${other}"]`; await press(b); assert.ok(await theme(other), "deleted at the first press"); await press(b); await until(`!themeById(${JSON.stringify(other)})`, "deleted");
});

const has = sel => run(`!!document.querySelector(${JSON.stringify(sel)})`), rco = "/system_ex/vsh_asset/Sce.PlayStation.PUI_UI3.rco";
/* A part's buttons that take a file or change what the one before left. */
await test("colours, corners and icons of the interface file", async () => {
  const kept = async () => (await files(id)).includes(rco); await go(`#/edit/${id}/appearance`); await until("!!document.querySelector('[data-act=colors-edit]')", "the colours were read");
  await press("[data-act=colors-edit]"); await press("[data-act=colors-close]"); await press("[data-act=colors-edit]"); await run("document.querySelectorAll('[data-color-edit]').forEach(e => { e.value = '#22aa44'; e.dispatchEvent(new Event('input', { bubbles: true })); })"); await press("[data-act=colors-save]"); assert.ok(await kept());
  for (const a of ["colors-test", "colors-panel", "colors-reset"]) { await until(`!!document.querySelector('[data-act=${a}]:not([disabled])')`, a); await press(`[data-act=${a}]:not([disabled])`); }
  await go(`#/edit/${id}/interface`); await until("!!document.querySelector('[data-act=shapes-save]')", "the corners were read"); await run("document.querySelectorAll('[data-shape]').forEach(e => { e.value = +e.value + 1; e.dispatchEvent(new Event('input', { bubbles: true })); })"); await press("[data-act=shapes-save]"); assert.ok(await kept()); await until("!!document.querySelector('[data-act=shapes-reset]')", "the corners can be put back"); await press("[data-act=shapes-reset]");
  await set("#rco-lookup", "iconid", "input"); for (const f of [F.svg, F.image, F.notpicture]) { await until("!!document.querySelector('[data-act=rco-pick]')", "the icons were read"); await press("[data-act=rco-pick]", f); } await until("!!document.querySelector('[data-act=rco-unpick]')", "an icon can be put back"); await press("[data-act=rco-unpick]");
});
await test("icons that move", async () => {
  await go(`#/edit/${id}/animations`); await until("!!document.querySelector('[data-act=mv-sel]')", "the moving icons were read"); await press("[data-act=mv-sel]");
  for (const f of [F.moving, F.svg, F.image]) { await press("[data-act=mv-pick]", f); await until("!!document.querySelector('[data-act=mv-use]:not([disabled])')", "a moving icon was made"); for (const v of await run("[...document.querySelectorAll('[data-act=mv-motion]')].map(e => e.dataset.v)")) await press(`[data-act=mv-motion][data-v="${v}"]`); }
  await press("[data-act=mv-cancel]"); await press("[data-act=mv-pick]", F.image); await until("!!document.querySelector('[data-act=mv-use]:not([disabled])')", "made again"); await press("[data-act=mv-use]"); assert.ok((await files(id)).includes(rco)); await until("!!document.querySelector('[data-act=mv-reset]')", "it can be put back"); await press("[data-act=mv-reset]");
});
await test("interface sounds", async () => {
  await go(`#/edit/${id}/sounds`); await until("!!document.querySelector('[data-act=uisnd-pick]')", "the sounds were read"); const late = wav(1, 700); late.fill(0, 44, 44 + 48000); for (let i = 44; i < 24000; i += 4) late.writeInt16LE(200, i); await press("[data-act=uisnd-pick]", put("late.wav", late)); await press("[data-act=uisnd-play]"); if (await has("[data-act=uisnd-hit]")) await press("[data-act=uisnd-hit]"); await run(`(async () => { const f = await uiSoundFile(), s = uiSounds(f.r)[0], stock = rcoData(f.r, s.f), n = vagMaxSamples(stock), c = new Float32Array(n).map((_, i) => (i > n * 0.8 ? 0.8 : 0.02) * Math.sin(i / 7)), changes = await rcoChanges(f.path); changes.set(s.f.el + "\\t" + s.f.attr, vagEncode(stock, Array(vagInfo(stock).channels).fill(c)).bytes); await rcoSave(f.path, changes); })()`); await go("#/library"); await go(`#/edit/${id}/sounds`); await until("!!document.querySelector('[data-act=uisnd-pick]')", "read again"); if (await has("[data-act=uisnd-hit]")) await press("[data-act=uisnd-hit]"); await press("[data-act=uisnd-pick]", F.notsound); await until("!!document.querySelector('[data-act=uisnd-reset]')", "a sound can be put back"); await press("[data-act=uisnd-reset]");
});
await test("icon style and one background behind games", async () => {
  await go(`#/edit/${id}/background`); await press("[data-act=attach-aspect]", F.image); await go(`#/edit/${id}/titles`); await until("!!document.querySelector('[data-act=gamebg]')", "the games were read");
  for (const v of ["theme", "off", "picture", "theme", "off"]) { next = [F.image]; await press(`[data-act=gamebg][data-v=${v}]`); assert.equal(await run(`document.querySelector('[data-act=gamebg][data-v=${v}]').getAttribute("aria-pressed")`), "true", `${v}: ${await said()}`); const g = await api("GET", "/api/theme/game-background", { id }); assert.equal(JSON.stringify(g).includes('"on":true') || (g.sizes || []).length > 0, v !== "off", `${v}: ${JSON.stringify(g)}`); if (v === "picture") await press("[data-act=gamebg-picture]", F.image); }
  await run("keptWas = iconBackdropKept; iconBackdropKept = async () => false");   /* (another test may have given the theme a picture: then none is asked for) */
  await press("[data-act=istyle-shape][data-v=circle]"); next = [F.image]; await run("document.querySelector('[data-act=istyle-behind][data-v=picture]').click()"); await until("!!bge", "the picture is placed"); for (const a of ["bge-zoom", "bge-reset", "bge-fromtheme", "bge-cancel"]) if (await has(`[data-act=${a}]`)) await press(`[data-act=${a}]`);
  next = [F.image]; await run("document.querySelector('[data-act=istyle-behind][data-v=picture]').click()"); await until("!!bge && !!document.querySelector('[data-act=bge-save]')", "the picture is placed again"); await run("(c => { const b = c.getBoundingClientRect(); for (const [t, x] of [['pointerdown', 40], ['pointermove', 60], ['pointerup', 60]]) c.dispatchEvent(new PointerEvent(t, { bubbles: true, pointerId: 1, clientX: b.x + x, clientY: b.y + 40 })); })(document.querySelector('#bge canvas, .bge canvas, [id*=bge] canvas') || document.body)").catch(() => {}); await run("document.querySelector('[data-act=bge-save]').click()"); await until("!bge", "the picture was kept"); await idle();
  await run("iconBackdropKept = keptWas"); await until("!!document.querySelector('[data-act=istyle-adjust]')", "it can be adjusted"); await run("document.querySelector('[data-act=istyle-adjust]').click()"); await until("!!bge", "adjusting"); await run("bgeClose()"); if (await has("[data-act=istyle-run]")) await press("[data-act=istyle-run]"); await until("!!document.querySelector('[data-act=istyle-remove]')", "the style can be removed"); const n = (await files(id)).length; await press("[data-act=istyle-remove]"); assert.ok((await files(id)).length < n, "the styled icons stayed");
  await press("[data-act=title-pic]", F.image); await until("!!document.querySelector('[data-act=title-reset]')", "a game's picture can be put back"); await press("[data-act=title-reset]");
});
await test("a picture's placement is changed, and its original is gone", async () => {
  await go(`#/edit/${id}/appearance`); await press("#pane [data-act=attach-group]", F.image); const p = await run("[...state.files.keys()].find(p => /vsh_asset.*(ps\\d|control_center|homeui)/.test(p))"); assert.ok(p, "nothing was put in"); await until("!!document.querySelector('.row-item > .opts.place')", "its placements"); for (const w of [1024, 390]) { await send("Emulation.setDeviceMetricsOverride", { width: w, height: 800, deviceScaleFactor: 1, mobile: false }); assert.ok(await run("(e => e.getBoundingClientRect().top >= e.parentElement.querySelector('.info').getBoundingClientRect().bottom - 1)(document.querySelector('.row-item > .opts.place'))"), `the placements are beside the name at ${w}`); } await send("Emulation.clearDeviceMetricsOverride"); for (const v of await run("[...new Set([...document.querySelectorAll('[data-act=place-pick]')].map(e => e.dataset.v))]")) await press(`[data-act=place-pick][data-path="${p}"][data-v="${v}"]`);
  await run(`setChoice(c => { pieceChoice(c, ${JSON.stringify(p)}).place = "pad"; }), placementChanged(${JSON.stringify(p)}, true)`); await idle(); if (await has("[data-act=remove-originals]")) { await press("[data-act=remove-originals]"); await press("[data-act=remove-originals]"); assert.equal(await run("state.sources.size"), 0); }
  await run(`setChoice(c => { pieceChoice(c, ${JSON.stringify(p)}).place = "fill"; }), placementChanged(${JSON.stringify(p)}, true)`); await idle(); assert.ok(await run(`state.sources.has(${JSON.stringify(p)})`), `not read back from the texture: ${await said()}`);
});
await test("each way New theme starts", async () => {
  await go("#/library"); await press("[data-act=new]"); await press("[data-act=new-start][data-v=copy]"); if (await has("[data-act=new-copy]")) await press("[data-act=new-copy]"); await set("#new-name", "Copied", "input"); await run("document.querySelector('#create').requestSubmit()"); await until("state.route === 'edit' && /^Copied/.test(themeById(state.editId).name)", "copied"); await idle();
  await go("#/library"); await press("[data-act=new]"); await press("[data-act=new-start][data-v=empty]").catch(() => {}); await press("[data-act=new-anyfw]"); await press("[data-act=new-anyfw]"); await press("[data-act=cancel-new]"); assert.ok(!await run("!!state.creating")); await press("[data-act=new]"); await run("document.body.dispatchEvent(new KeyboardEvent('keydown', { key: 'Escape', bubbles: true }))"); assert.ok(!await run("!!state.creating"));
  await go("#/edit/not-there"); if (await has("[data-act=new-from-editor]")) await press("[data-act=new-from-editor]"); await go("#/library"); const n = await run("state.status.themes.length"); await press("[data-act=duplicate]"); await until(`state.status.themes.length === ${n + 1}`, "duplicated");
});
await test("the preview by keyboard and pointer, and the part editor by pointer", async () => {
  await go(`#/edit/${id}`); await press("[data-act=preview]"); await until("!!document.querySelector('canvas.hs')", "the home screen was drawn"); await idle(); for (const k of ["ArrowRight", "ArrowRight", "ArrowLeft"]) { await run(`document.dispatchEvent(new KeyboardEvent("keydown", { key: "${k}", bubbles: true }))`); await idle(); } await run("(c => { const b = c.getBoundingClientRect(); for (let x = 0.02; x < 1; x += 0.13) for (const y of [0.05, 0.2]) c.dispatchEvent(new MouseEvent('click', { bubbles: true, clientX: b.x + b.width * x, clientY: b.y + b.height * y })); })(document.querySelector('canvas.hs'))"); await idle(); await run("document.dispatchEvent(new KeyboardEvent('keydown', { key: 'Escape', bubbles: true }))"); assert.ok(!await has("#pv-overlay"));
  await go(`#/edit/${id}/music`); if (!(await theme(id)).music) { await press("#pane [data-act=attach-aspect]", F.audio); await until("!!state.trim", "the part editor"); await press("[data-act=trim-save]"); } if (await has("[data-act=choose-part]")) await press("[data-act=choose-part]"); else await press("[data-act=song-part]"); await until("!!state.trim", "the part editor"); await run("(w => { const b = w.getBoundingClientRect(); for (const [t, x] of [['pointerdown', 0.1], ['pointermove', 0.2], ['pointerup', 0.2]]) w.dispatchEvent(new PointerEvent(t, { bubbles: true, pointerId: 1, button: 0, clientX: b.x + b.width * x, clientY: b.y + 20 })); })($('#wave-canvas'))"); await set("#trim-order", "alternate"); if (await has("#trim-joint:not([hidden])")) { await press("[data-act=trim-joint]"); await run("stopPreview()"); } await press("[data-act=trim-cancel]"); await press("[data-act=remove-music]"); assert.ok(!(await theme(id)).music);
});
await test("what is asked twice, tried again or put back", async () => {
  await go(`#/edit/${id}/control-center`); await until("!!document.querySelector('[data-act=cc-pick]')", "the Control Center"); await press("[data-act=cc-sel]"); await press("[data-act=cc-pick]", F.svg); await until("!!document.querySelector('[data-act=cc-reset]')", "its icon can be put back"); await press("[data-act=cc-reset]");
  await run(`(async () => { const r = await rcoStock(${JSON.stringify(rco)}), p = rcoColors(r).find(x => x.id !== "color_default"), c = await rcoChanges(${JSON.stringify(rco)}); c.set(p.f.el + "\\t" + p.f.attr, new TextEncoder().encode(colorsText(p.text, [[p.values[0][0], 0xff010203]]))); await rcoSave(${JSON.stringify(rco)}, c); })()`); await go(`#/edit/${id}/appearance`); await until("!!document.querySelector('[data-act=colors-reset-others]')", "an earlier edit of a look's own colours is told of"); await press("[data-act=colors-reset-others]"); assert.ok(!await has("[data-act=colors-reset-others]"));
  await run(`state.rco.delete(${JSON.stringify(rco)}); rcoFailed.set(${JSON.stringify(rco)}, "it could not be read")`); await go(`#/edit/${id}/animations`); await until("!!document.querySelector('[data-act=rco-retry]')", "it can be tried again"); await press("[data-act=rco-retry]"); await until("!!document.querySelector('[data-act=mv-sel]')", "read after all");
  await go(`#/edit/${id}/appearance`); await press("#pane [data-act=attach-group]", F.image); const p = await run("[...state.sources.keys()].filter(p => p.endsWith('.dds')).at(-1)"); assert.ok(p); await api("DELETE", "/api/theme/sources", { id }); await run("loadOriginals()"); assert.ok(!await run(`state.sources.has(${JSON.stringify(p)})`)); await run(`recoverSource(${JSON.stringify(p)})`); assert.ok(await run(`loadOriginals().then(() => state.sources.has(${JSON.stringify(p)}))`), "the picture wasn't read back out of the texture");
  await run("showTip(document.querySelector('.help, [data-tip]') || document.querySelector('button'))").catch(() => {});
  await go("#/settings/storage"); if (await has("[data-act=storage-clean]")) { await press("[data-act=storage-clean]"); await press("[data-act=storage-clean]"); assert.ok(!await has("[data-act=storage-clean]")); }
});
await test("four writes of one file at once", async () => {
  await go(`#/edit/${id}/icons`); const r = await run(`Promise.allSettled([0, 1, 2, 3].map(k => uploadVerified("/api/theme/preview", { id: ${JSON.stringify(id)}, kind: "background" }, new Blob([Uint8Array.from(atob("${readFileSync(F.image).toString("base64")}"), c => c.charCodeAt(0))])))).then(a => a.map(x => x.status))`); assert.ok(r.includes("fulfilled") || r.every(x => x === "rejected")); assert.equal(await run("writing"), 0);
});

await tally();
const acts = new Set(execSync(`grep -rhoE 'data-act="[a-z-]+' ${join(HERE, "../../web/js")}`).toString().trim().split("\n").map(x => x.slice(10))), did = new Set([...pressed].map(k => k.split("|")[0])), src = readFileSync(fileURLToPath(import.meta.url), "utf8");
console.log(`buttons never pressed: ${[...acts].filter(a => !did.has(a) && !new RegExp(`data-act=${a}\\b`).test(src) && !src.includes(`"${a}"`)).join(" ") || "none"}`);
const before = process.env.WEB_RAN && existsSync(process.env.WEB_RAN) ? new Set(JSON.parse(readFileSync(process.env.WEB_RAN))) : new Set(), names = [...ran.keys()], no = names.filter(n => !ran.get(n)); if (process.env.RAN) writeFileSync(process.env.RAN, JSON.stringify(names.filter(n => ran.get(n))));
console.log(`functions run here: ${names.length - no.length} of ${names.length}; run neither here nor by web.js: ${no.filter(n => !before.has(n)).length}\n  ${no.filter(n => !before.has(n)).join(" ")}`);
console.log(failed ? `${failed} failed` : "all passed"); process.exit(failed ? 1 : 0);
