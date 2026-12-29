"use strict";
/* The page's own code (web/js), every script loaded as the browser loads it (index.html's order, main.js left out: it
   starts the page), with a stand-in for the browser. What needs a real one (canvas, audio, layout) is not tested here.
     node tests/unit/web.js          every test
     WEB_COV=1 node tests/unit/web.js     and which functions ran, file by file */
const fs = require("fs"), path = require("path"), vm = require("vm"), zlib = require("zlib"), crypto = require("crypto"), os = require("os");
const assert = require("assert").strict, { execFileSync } = require("child_process"), inspector = require("inspector");
const ROOT = path.join(__dirname, "../.."), WEB = path.join(ROOT, "web");
const ok = assert.ok, ours = v => Array.isArray(v) ? Array.from(v, ours) : v;   /* (the page's own arrays are another realm's) */
const eq = (a, b, m) => assert.deepEqual(ours(a), ours(b), m);

/* ---- the stand-in: any element, asked for anything, answers with another such element */
const thing = () => new Proxy(function () {}, {
  get: (t, k) => k === Symbol.toPrimitive ? () => "" : k === Symbol.iterator ? undefined : k === "then" ? undefined : k in t && k !== "name" && k !== "length" ? t[k] : (t[k] = k === "length" ? 0 : k === "isConnected" ? false : thing()),
  set: (t, k, v) => (Object.defineProperty(t, k, { value: v, writable: true, configurable: true }), true), apply: () => thing(), construct: () => thing(), has: () => true });
const kept = new Map(), answers = [], asked = [];
const localStorage = { getItem: k => kept.has(k) ? kept.get(k) : null, setItem: (k, v) => kept.set(k, String(v)), removeItem: k => kept.delete(k), key: i => [...kept.keys()][i] ?? null, get length() { return kept.size; } };
const reply = (status, body, type = "application/json") => ({ status, ok: status >= 200 && status < 300, headers: { get: () => type }, body: null,
  json: async () => JSON.parse(typeof body === "string" ? body : JSON.stringify(body)), text: async () => String(body), arrayBuffer: async () => Uint8Array.from(body).buffer, blob: async () => new Blob([body]) });
/* Each request takes the next answer: a reply, an error to throw, or a function of the request. */
const fetch = async (url, opts = {}) => { asked.push([opts.method || "GET", url, opts]); const a = answers.length ? answers.shift() : reply(200, {}); if (a instanceof Error) throw a; return typeof a === "function" ? a(url, opts) : a; };
const box = vm.createContext({ console, setTimeout, clearTimeout, setInterval: () => 0, clearInterval: () => {}, TextDecoder, TextEncoder, Blob, File: require("buffer").File || class extends Blob { constructor(p, n, o) { super(p, o); this.name = n; } }, Response, CompressionStream,
  DecompressionStream: class { constructor(f) { if (f !== "deflate-raw") throw new TypeError(f); return require("stream").Duplex.toWeb(zlib.createInflateRaw()); } },   /* (Node 18 has no "deflate-raw") */
  MessageChannel, AbortController, URL, URLSearchParams, atob, btoa, performance, localStorage, fetch, document: thing(), navigator: { userAgent: "" }, location: { hash: "", hostname: "localhost" }, history: thing(),
  addEventListener: () => {}, removeEventListener: () => {}, matchMedia: () => ({ matches: false, addEventListener() {} }), requestAnimationFrame: f => setTimeout(f, 0), Image: thing(), IntersectionObserver: thing(), ResizeObserver: thing(), MutationObserver: thing() });
/* the byte arrays of both sides are the same classes, so what the page makes compares with what is made here */
for (const n of ["Uint8Array", "Int8Array", "Uint16Array", "Int16Array", "Uint32Array", "Int32Array", "Float32Array", "Float64Array", "ArrayBuffer", "DataView", "Map", "Set", "Array", "Object", "Error", "RangeError", "Promise"]) box[n] = globalThis[n];
box.window = box.self = box;
const session = new inspector.Session(); session.connect();
const post = (m, p) => { let r; session.post(m, p, (e, x) => { if (e) throw e; r = x; }); return r; };
if (process.env.WEB_COV) { post("Profiler.enable"); post("Profiler.startPreciseCoverage", { callCount: true, detailed: true }); }
const scripts = [...fs.readFileSync(path.join(WEB, "index.html"), "utf8").matchAll(/<script src="([^"]+)"/g)].map(m => m[1]).filter(f => f !== "js/main.js");
for (const f of scripts) vm.runInContext(fs.readFileSync(path.join(WEB, f), "utf8"), box, { filename: f });
const P = expr => vm.runInContext(expr, box);
const $ = new Proxy({}, { get: (_, n) => P(n) });   /* $.crc32 is the page's crc32 */
const plain = v => JSON.parse(JSON.stringify(v));

const tests = [], test = (name, fn) => tests.push([name, fn]);
const says = async (fn, words) => { try { await fn(); } catch (e) { ok(String(e.message).includes(words), `it said "${e.message}", not "${words}"`); return; } assert.fail(`nothing thrown (${words})`); };
/* A reader given every beginning of a file, and the file with each byte changed three ways: it answers or says what is
   wrong in words of its own, and is never the browser's "Offset is outside the bounds" where `words` asks for that. */
const own = /outside the bounds|undefined|null|not iterable|is not a function|Invalid (typed )?array/i;
async function hurt(bytes, read, { step = 1, most = 4000, words = true } = {}) {
  const t0 = Date.now(), one = async b => { try { await read(b); } catch (e) { if (words && own.test(e.message)) throw new Error(`a damaged file said "${e.message}"`); } };
  for (let n = 0; n < Math.min(bytes.length, most); n += step) await one(bytes.slice(0, n));
  for (let i = 0; i < Math.min(bytes.length, most); i += step) for (const v of [0, 255, bytes[i] ^ 0x80]) { const b = bytes.slice(); b[i] = v; await one(b); }
  ok(Date.now() - t0 < 30000, "damaged files took too long");
}
let seed = 7; const rnd = () => (seed = (seed * 1103515245 + 12345) & 0x7fffffff) / 0x7fffffff;
const noise = n => Uint8Array.from({ length: n }, () => rnd() * 256);
const sine = (n, f, a = 0.5, rate = 48000) => Float32Array.from({ length: n }, (_, i) => a * Math.sin(2 * Math.PI * f * i / rate));

/* ---- files made by Python: an interface file, a database */
const tmp = fs.mkdtempSync(path.join(os.tmpdir(), "web-"));
process.on("exit", () => fs.rmSync(tmp, { recursive: true, force: true }));
execFileSync("python3", ["-c", `
import sys, json, sqlite3, zlib, struct
sys.path.insert(0, ${JSON.stringify(path.join(ROOT, "tests/host"))}); out = sys.argv[1]
import rco_fixture as R
def png(w, h):
    raw = b"".join(b"\\0" + bytes([x * 9 & 255, y * 7 & 255, 90, 255] * 1) for y in range(h) for x in range(1)) if 0 else b"".join(b"\\0" + b"".join(bytes([x * 9 & 255, y * 7 & 255, 90, 255 - x]) for x in range(w)) for y in range(h))
    return b"\\x89PNG\\r\\n\\x1a\\n" + R.png_chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) + R.png_chunk(b"IDAT", zlib.compress(raw)) + R.png_chunk(b"IEND", b"")
svg = lambda: b'<?xml version="1.0"?><svg width="64px" height="32px" viewBox="0 0 64 32" xmlns="http://www.w3.org/2000/svg"><path d="M0 0h9v9z"/></svg>'
col = lambda **k: json.dumps({"text.primary.enabled": 0xffffffff, "text.secondary.enabled": 0xb2ffffff, "text.dark.enabled": 0xff000000, "focus.ring": 0xff112233, "accent.main": 0xff0070d1, "accent.dark": 0xff003868, "menu.fill.enabled": 0x80202020, "base-mat.overlay.enabled": 0x99000000, **k}).encode()
frames = b"".join(R.png_chunk(b"fcTL", struct.pack(">IIIIIHHBB", 2 * i, 8, 8, 0, 0, 1, 10, 0, 0)) + (R.png_chunk(b"IDAT", zlib.compress((b"\\0" + bytes([i, 2, 3, 255] * 8)) * 8)) if not i else R.png_chunk(b"fdAT", struct.pack(">I", 2 * i - 1) + zlib.compress((b"\\0" + bytes([i * 9, 2, 3, 255] * 8)) * 8))) for i in range(3))
moving = b"\\x89PNG\\r\\n\\x1a\\n" + R.png_chunk(b"IHDR", struct.pack(">IIBBBBB", 8, 8, 8, 6, 0, 0, 0)) + R.png_chunk(b"acTL", struct.pack(">II", 3, 0)) + frames + R.png_chunk(b"IEND", b"")
w = lambda n, b: open(out + "/" + n, "wb").write(b)
w("ui.rco", R.sample(png, svg, R.hevag(), col(), col(**{"accent.main": 0xff1d3f9e, "accent.dark": 0xff0e1f4f}), moving)); w("moving.png", moving); w("still.png", png(20, 10)); w("sound.vag", R.hevag()); w("mono.vag", R.hevag(20, channels=1))
w("palette.png", R.palette_png(20, 20)); w("palette8.png", R.palette_png(9, 5, depth=8))
db = sqlite3.connect(out + "/app.db"); db.execute("PRAGMA page_size=512")
db.execute('CREATE TABLE tbl_iconinfo_1 ("titleId" TEXT, titleName TEXT, lastAccessIndex INTEGER, dispLocation INTEGER, visible INTEGER, num NUMERIC(10,2), data BLOB, PRIMARY KEY(titleId))')
rows = [("PPSA%05d" % i, "Game %d" % i, i, 138 if i % 2 else 188, 1, -i * 70000 - 0.5 if i % 3 else -i, bytes([i & 255]) * (i % 900)) for i in range(400)] + [("NPXS40063", "Welcome", 0, 0, 1, None, b""), ("PPSA99999", "Hidden", 9999, 138, 0, 1 << 40, None), ("bad id", None, 1, 138, 1, 0, b"x"), ("PPSA88888", "\\u00e9" * 700, 5000, 154, 1, 1.5, b"")]
db.executemany("INSERT INTO tbl_iconinfo_1 VALUES(?,?,?,?,?,?,?)", rows); db.commit(); db.close()
json.dump([[r[0], r[1], r[2], r[3], r[4], r[5], None if r[6] is None else len(r[6])] for r in rows], open(out + "/rows.json", "w"))
`, tmp]);
const file = n => new Uint8Array(fs.readFileSync(path.join(tmp, n)));

/* ================================================================ core */
test("words and numbers", () => {
  eq($.esc(`<a href="x">'&'</a>`), "&lt;a href=&quot;x&quot;&gt;&#39;&amp;&#39;&lt;/a&gt;"); eq($.esc(null), "null"); eq($.esc(0), "0");
  eq($.q({ a: "x y&=", b: "/é", c: 0 }), "a=x%20y%26%3D&b=%2F%C3%A9&c=0"); eq($.q({}), "");
  eq([0, 1023, 1024, 10239, 10240, 1048576].map($.fmtSize), ["0 B", "1023 B", "1.0 KB", "10.0 KB", "10 KB", "1.0 MB"]);
  eq([0, 59.4, 59.6, 3600].map($.fmtTime), ["0:00", "0:59", "1:00", "60:00"]);
  eq([-1, 0, 9.94, 59.94, 59.97, 119.99, 600].map($.fmtClock), ["0:00.0", "0:00.0", "0:09.9", "0:59.9", "1:00.0", "2:00.0", "10:00.0"]);
  eq(["1:02.5", " 7 ", "0:90", "3.", "", "x", "1:", "-1", "1:2:3"].map($.parseClock), [62.5, 7, 90, 3, NaN, NaN, NaN, NaN, NaN]);
  eq([$.plural(1, "song"), $.plural(0, "song"), $.plural(2, "box", "boxes")], ["1 song", "0 songs", "2 boxes"]);
  eq(["/a/B.PNG", "/a.b/c", "x.dds.zst", ""].map($.ext), ["png", "", "zst", ""]); eq([$.baseName("/a/b.c"), $.baseName("b"), $.dirName("/a/b.c"), $.dirName("b")], ["b.c", "b", "/a", ""]);
  eq([0, 5e5, 1.4e6, 1.44e9, 12e9].map($.sizeOf), ["None", "Under 1 MB", "1 MB", "1.4 GB", "12 GB"]);
  eq([$.gainLabel(0), $.gainLabel(3), $.gainLabel(-2)], ["same loudness as the console's music", "+3 dB", "−2 dB"]);
  eq($.hex8(0), "00000000"); eq($.hex8(0xffffffff), "ffffffff"); eq($.isLocal(), true);
});
test("checksums", () => {
  eq($.crc32(Buffer.from("123456789")), 0xcbf43926); eq($.crc32(new Uint8Array(0)), 0);
  for (const n of [0, 1, 3, 55, 56, 57, 63, 64, 65, 119, 120, 128, 1000, 70001]) { const b = noise(n); eq($.sha256Hex(b), crypto.createHash("sha256").update(b).digest("hex")); }
});
test("a cache of the newest few", async () => {
  const gone = [], C = $.LimitedCache, c = new C(2, v => gone.push(v));
  c.set("a", 1); c.set("b", 2); c.set("a", 3); c.set("c", 4); eq(gone, [2]); eq([c.has("b"), c.get("a"), c.get("c")], [false, 3, 4]); c.clear(); eq(gone, [2, 3, 4]); ok(!c.has("a"));
  let made = 0; const d = new C(2), make = () => { made++; return made === 1 ? Promise.reject(new Error("no")) : Promise.resolve(made); };
  await says(() => d.once("k", make), "no"); await 0; eq(await d.once("k", make), 2); eq(await d.once("k", make), 2); eq(made, 2);
  const two = new C(2); let n = 0; await Promise.all([1, 2, 3].map(() => two.once("k", async () => ++n))); eq(n, 1);   /* asked at once: made once */
});
test("asking the console", async () => {
  asked.length = 0; answers.push(reply(200, { a: 1 })); eq(plain(await $.api("GET", "/api/x", { id: "a b" })), { a: 1 }); eq(asked[0].slice(0, 2), ["GET", "/api/x?id=a%20b"]); eq(asked[0][2].headers["X-PS5-Theme"], undefined);
  answers.push(reply(200, "hi", "text/plain")); eq(await $.api("POST", "/api/x"), "hi"); eq(asked[1][2].headers["X-PS5-Theme"], "1");
  answers.push(reply(400, { error: "no room" })); await says(() => $.api("POST", "/api/x"), "no room"); answers.push(reply(500, "x", "text/plain")); await says(() => $.api("GET", "/api/x"), "HTTP 500");
  answers.push(reply(503, {}), reply(200, { b: 2 })); eq(plain(await $.api("GET", "/api/x")), { b: 2 });   /* busy: asked again */
  answers.push(new Error("gone")); await says(() => $.api("PUT", "/api/x"), "gone"); eq(P("writing"), 0);      /* never left "writing" */
  answers.push((u, o) => new Promise((_, no) => o.signal.addEventListener("abort", () => no(Object.assign(new Error("x"), { name: "AbortError" }))))); await says(() => $.api("GET", "/api/x", {}, undefined, { timeout: 30 }), "didn't answer in time");
  answers.push(reply(200, "{cut")); await says(() => $.api("GET", "/api/x"), "JSON");
});
test("uploads are checked", async () => {
  const b = new Blob(["hello"]), crc = $.hex8($.crc32(Buffer.from("hello"))); answers.length = 0;
  answers.push(reply(200, { crc32: crc, size: 5 })); eq((await $.uploadVerified("/api/f", { id: "t" }, b)).size, 5); ok(asked[asked.length - 1][1].endsWith(`crc=${crc}`));
  for (const r of [{ crc32: crc, size: 4 }, { crc32: "00000000", size: 5 }, {}]) { answers.push(reply(200, r)); await says(() => $.uploadVerified("/api/f", {}, b), "something different"); } eq(P("writing"), 0);
  P("state.status.room = 4"); const n = asked.length; await says(() => $.uploadVerified("/api/f", {}, b), "nearly full"); eq(asked.length, n); P("delete state.status.room");
});
test("addresses", () => {
  const go = h => { box.location.hash = h; P("parseRoute()"); return [P("state.route"), P("state.settingsPart"), P("state.editId"), P("state.section")]; };
  eq(go(""), ["library", "", "", ""]); eq(go("#/edit/night/background"), ["edit", "", "night", "background"]); eq(go("#/edit/%"), ["edit", "", "night", ""]); eq(go("#/edit/a%20b/nothing"), ["edit", "", "a b", ""]);
  eq(go("#/activity").slice(0, 2), ["settings", "log"]); eq(go("#/access").slice(0, 2), ["settings", "devices"]); for (const h of ["constructor", "toString", "__proto__", "//", "nowhere/x"]) eq(go("#/" + h).slice(0, 2), ["library", ""]);
  eq(go("#/settings/constructor").slice(0, 2), ["settings", ""]); go("#/library/new"); ok(P("state.creating")); go("#/library"); eq(P("state.creating"), false); P("state.editId = ''");
});
test("what an apply said", () => {
  eq(plain($.applyResultParts("Night applied: 12 files checked on the console. Rest it.")), { said: "Night applied.", rest: "Rest it." }); eq(plain($.applyResultParts("A applied: 1 file checked on the console.")), { said: "A applied.", rest: "" }); eq($.applyResultParts("Night could not"), null); eq($.applyResultParts(""), null);
  const T = '<b>&"', s = o => { P("state").status = { themes: [{ id: "n", name: T }], ...o }; return $.resultBanner(); };
  eq(s({}), ""); eq(s({ result: "No theme: x" }), ""); ok(s({ result: "x could not y" }).includes('banner err')); ok(s({ result: "x applied partly: 1 file checked, 2 skipped" }).includes("banner warn"));
  let h = s({ applying: "n", progress: { text: "<i>", percent: 40 } }); ok(h.includes("40%") && !h.includes(T) && !h.includes("<i>:") && h.includes("&lt;i&gt;")); ok(s({ applying: "gone" }).includes("gone"));
  h = s({ held: { id: "n", why: "<why>" } }); ok(h.includes('data-id="n"') && h.includes('data-id="none"') && h.includes("&lt;why&gt;") && !h.includes(T)); ok(s({ held: { id: "gone", why: "x" }, result: "r" }).includes("Put gone back"));
  eq([$.applyLabel({ unsaved: 1 }, 1), $.applyLabel({}, 1), $.applyLabel({}, 0)], ["Save and apply", "Apply again", "Apply"]);
  P("state.titleNames = new Map([['A1','One'],['A2','Two'],['A3','Three'],['A4','Four']])"); eq([[], ["A1"], ["A1", "A2"], ["A1", "A2", "A3"], ["A1", "A2", "A3", "A4"]].map($.namesOf), ["", "One", "One and Two", "One, Two and Three", "One, Two and 2 more"]);
});

/* ================================================================ library */
const zipOf = async files => new Uint8Array(await $.makeZip(files).arrayBuffer());
const zipIn = b => $.readZip({ arrayBuffer: async () => b.slice().buffer });
test("zips", async () => {
  const files = [{ path: "theme.ini", data: Buffer.from("name=é\n") }, { path: "files/é/b", data: noise(3000) }, { path: "empty", data: new Uint8Array(0) }].map(f => ({ ...f, data: new Uint8Array(f.data) })), z = await zipOf(files);
  const back = await zipIn(z); eq(back.map(e => e.path), files.map(f => f.path)); for (let i = 0; i < 3; i++) eq(await back[i].bytes(), files[i].data);
  fs.writeFileSync(path.join(tmp, "p.zip"), z); eq(execFileSync("python3", ["-c", "import sys,zipfile; z=zipfile.ZipFile(sys.argv[1]); print(z.testzip(), z.namelist())", path.join(tmp, "p.zip")]).toString().trim(), "None ['theme.ini', 'files/é/b', 'empty']");
  execFileSync("python3", ["-c", "import sys,zipfile; z=zipfile.ZipFile(sys.argv[1],'w',8); z.writestr('d/',b''); z.writestr('d/a',b'abc'*900); z.comment=b'c'*300; z.close()", path.join(tmp, "q.zip")]);
  const q = file("q.zip"), e = await zipIn(q); eq(e.map(x => x.path), ["d/a"]); eq(Buffer.from(await e[0].bytes()).toString(), "abc".repeat(900));
  eq((await zipIn(await zipOf([]))).length, 0); await says(() => zipIn(new Uint8Array(0)), "Not a zip"); await says(() => zipIn(noise(5000)), "Not a zip");
  const all = async b => { for (const x of await zipIn(b)) await x.bytes(); };
  for (const b of [z.slice(0, 400), q]) await hurt(b, all, { step: 3 }); await hurt(z.slice(-300), all);
  const enc = z.slice(); enc[z.length - 22 - 3 * 46 - "theme.ini".length - "files/é/b".length - 1 - 5 + 8] |= 1; await says(() => zipIn(enc), "Encrypted");
});
test("exports carry checksums", async () => {
  const files = [{ path: "theme.ini", data: noise(20) }, { path: "files/a", data: noise(200) }], list = $.checksumList(files), entry = (p, d) => ({ path: p, bytes: async () => d });
  const made = sig => [...files.map(f => entry("x/" + f.path, f.data)), entry("x/checksums.json", $.exportChecksums(list, sig))];
  eq(await $.checkExport(made(), "x/"), "checked"); eq(await $.checkExport(made().slice(0, 2), "x/"), "none"); eq(await $.exportSignature(made(), "x/"), null); eq(await $.checkExport([...made(), entry("elsewhere", noise(3))], "x/"), "checked");
  eq(plain(await $.exportSignature(made({ name: "N", key: "k", sig: "s" }), "x/")), { digest: $.listDigest(list), name: "N", key: "k", sig: "s" });
  await says(() => $.checkExport([...made(), entry("x/new", noise(3))], "x/"), "new was added"); await says(() => $.checkExport(made().slice(1), "x/"), "theme.ini is missing"); for (const p of ["constructor", "toString", "__proto__"]) await says(() => $.checkExport([...made(), entry("x/" + p, noise(3))], "x/"), "wasn't imported");
  const bad = made(); bad[1] = entry("x/files/a", noise(200)); await says(() => $.checkExport(bad, "x/"), "files/a was changed");
  for (const t of ["", "{}", "[]", "null", '{"format":"ps5-theme-export","v":2,"files":{}}', '{"format":"ps5-theme-export","v":1,"files":3}']) await says(() => $.checkExport([entry("checksums.json", Buffer.from(t))]), "damaged");
  eq($.listDigest({ a: list["files/a"], b: list["theme.ini"] }), $.listDigest({ b: list["theme.ini"], a: list["files/a"] }));   /* in whatever order */
});
test("names and ids", () => {
  P("state").status = { themes: [{ id: "night", name: "Night" }, { id: "night-2", name: "Night (2)" }, { id: "theme", name: "x" }] };
  eq(["Night", "  !!", "Ünï", "a".repeat(99)].map($.slug), ["night", "theme", "n", "a".repeat(48)]); eq([$.uniqueId("Night"), $.uniqueId("夜"), $.uniqueId("New")], ["night-3", "theme-2", "new"]); eq([$.uniqueName("Night"), $.uniqueName("Day")], ["Night (3)", "Day"]);
  eq(plain($.parseIni("name = A=B \r\n=x\nplain\nfw=\n__proto__=z\nname2=c")), { name: "A=B", fw: "", name2: "c" });
  eq($.describeFiles([]), ""); eq($.describeFiles(["/a/bg_1.png", "/a/bg_2.png", $.HOME_MUSIC, "/x.rco", "/y"]), "2 backgrounds, the home music, interface pictures (1 file) and 1 other file");
  ok($.signedBy("N", { code: "c", mine: 1 }).includes("own signature")); ok($.signedBy("N", { code: "c", seen: 1 }).includes("same signer")); ok($.signedBy("N", { code: "c", other: "d" }).includes("not the N")); ok($.signedBy("N", { code: "c" }).includes("new to this console"));
});
test("choices from an import", () => {
  const c = v => plain($.cleanChoices(v)); for (const v of [null, 3, "x", [], {}, { fit: "x", sections: 3, pieces: [], songs: [], iconStyle: [], bgOff: {}, gameBg: 5 }]) eq(c(v), {});
  eq(c({ fit: "contain", sections: { background: 1, nothing: 1, constructor: 1 }, bgOff: ["a", 3, "b".repeat(121)] }), { fit: "contain", sections: { background: 1 }, bgOff: ["a"] });
  eq(c({ pieces: { "/a": { place: "pad", pad: 99.6, keepClear: false }, b: { place: "pad" }, "/c": { place: "x", pad: NaN }, "/d": null, ["/" + "e".repeat(600)]: { pad: 1 }, "/f": { pad: -4 } } }), { pieces: { "/a": { place: "pad", pad: 40, keepClear: false }, "/f": { pad: 0 } } });
  eq(c({ iconStyle: { shape: "x", scale: 1e9, behind: "colour", colour: "#ABCDEF", tiles: ["toString", "constructor", "__proto__", 3], titles: ["a b", "OK_1"], hand: ["PPSA01234", "x"], auto: "yes" } }), { iconStyle: { scale: 100, behind: "colour", colour: "#abcdef", tiles: [], titles: ["OK_1"], hand: ["PPSA01234"] } });
  eq(c({ songs: { 0: "z", 1: " One ", 2: "  ", 9: "nine", 3: "x".repeat(99) } }), { songs: { 1: "One", 3: "x".repeat(80) } });
  kept.clear(); kept.set("fit", "stretch"); kept.set("aspects:t", "{bad"); kept.set("bg-off:t", '["a"]'); kept.set("place:t:/p", "fit"); kept.set("pad:t:/p", "7"); kept.set("keep:t:/p", "0"); kept.set("pad:other:/p", "9"); kept.set("track-name:t:2", "Two");
  eq(plain($.legacyChoices("t")), { fit: "stretch", bgOff: ["a"], pieces: { "/p": { place: "fit", pad: 7, keepClear: false } }, songs: { 2: "Two" } }); kept.clear();
});
test("choices are sent one at a time", async () => {
  answers.length = 0; asked.length = 0; let busy = 0, most = 0; const slow = async (u, o) => { busy++; most = Math.max(most, busy); await new Promise(r => setTimeout(r, 5)); busy--; return reply(200, { crc32: $.hex8($.crc32(o.body)), size: o.body.length }); };
  answers.push(slow, new Error("gone"), slow); const r = await Promise.allSettled([$.putChoices("a", { fit: "cover" }), $.putChoices("a", {}), $.putChoices("a", { gameBg: "x" })]);
  eq(r.map(x => x.status), ["fulfilled", "rejected", "fulfilled"]); eq(most, 1); ok(Buffer.from(asked[2][2].body).toString().includes("gameBg"));   /* one that failed doesn't stop the next */
});
test("mix and match", () => {
  const A = (p, kind, size = 1) => ({ path: p, kind, size }); P("state").assets = [A("/system_ex/vsh_asset/bg_hub_default.dds.zst", "texture"), A("/system/vsh_asset/control_center_ps2_top.dds", "texture"), A("/system_ex/rnps/apps/NPXS40008/appdb/default/icon0.png", "image"), A("/user/appmeta/PPSA01234/icon0.png", "image"), A("/a/x.rco", "rco"), A("/a/s.at9", "audio"), A("/a/f.otf", "font"), A("/a/pic.png", "image")];
  eq(P("state.assets").map(a => $.mixPartOf(a.path)), ["background", "appearance", "tiles", "titles", "rco", "sounds", "fonts", "other"]); eq([$.mixPartOf($.HOME_MUSIC), $.mixPartOf("/not/here.png")], ["music", null]);
  P("state").mix = { picks: { icons: "night" }, elems: { icons: { "/k": "" } }, themes: new Map([["t", { id: "t", parts: { tiles: ["/system_ex/rnps/apps/NPXS40008/appdb/default/icon0.png"] }, rco: [], slots: [1], home: false, gameBg: { sizes: [] } }]]), rco: new Map() };
  const part = $.mixPartById("icons"); eq([$.mixSource(part, "/k"), $.mixSource(part, "/other"), $.mixSource($.mixPartById("fonts"), "/z")], ["", "night", ""]);
  const info = P("state.mix").themes.get("t"); eq(["music", "tiles", "fonts", "colours", "gamebg"].map(p => $.mixHas(info, $.mixPartById(p))), [true, true, false, false, false]); eq($.mixElements($.mixPartById("tiles")).map(e => e.key), ["NPXS40008"]); eq($.mixElements($.mixPartById("music")), []);
  P("state").mix = null;
  const f = (el, elem, type, id = "i") => ({ el, attr: "src", elem, type, id }), r = { files: [f(1, "texture", "texture/png"), f(2, "sounddata", "sound/vag"), f(3, "sounddata", "sound/vag", "x_vibration"), f(4, "file", "color"), f(5, "file", "shape"), f(6, "locale", "")] };
  eq([undefined, ...r.files].map($.rcoEntryKind), ["", "picture", "sound", "", "color", "shape", ""]);
  const ch = new Map([["a", new Map([["1\tsrc", 1], ["2\tsrc", 2], ["3\tsrc", 3], ["9\tsrc", 9]])], ["b", new Map([["2\tsrc", 22], ["4\tsrc", 44]])]]); const seen = [];
  eq([...$.rcoMixEntries(r, ch, (k, key) => { seen.push(key); return k === "sound" ? "b" : k === "picture" ? "a" : ""; }, "/p")], [["1\tsrc", 1], ["2\tsrc", 22]]); eq(seen.sort(), ["/p|1", "/p|2\tsrc", "/p|4\tsrc"]);
});

/* ================================================================ the console's files */
test("a database", async () => {
  const b = file("app.db"), want = JSON.parse(fs.readFileSync(path.join(tmp, "rows.json"))), t = $.sqliteTable(b, "tbl_iconinfo"); eq(plain(t.columns), ["titleId", "titleName", "lastAccessIndex", "dispLocation", "visible", "num", "data"]); eq(t.rows.length, want.length);
  const by = new Map(t.rows.map(r => [r[0], r])); for (const w of want) { const r = by.get(w[0]); eq([...r.slice(0, 6), r[6] && r[6].length], w); }
  const h = $.homeRowsOf(t); eq(h.games.slice(0, 3), ["NPXS40063", "PPSA88888", "PPSA00399"]); eq([h.games.length, h.media.length, h.games.at(-1), h.media[1]], [14, 14, "NPXS40071", "PPSA00398"]); ok(!h.names.has("PPSA99999") && !h.names.has("bad id")); eq(plain($.homeRowsOf({ columns: [], rows: [] }).games), ["NPXS40047", "NPXS40071"]);
  await says(() => $.sqliteTable(b, "nothing"), "no nothing table"); await says(() => $.sqliteTable(new Uint8Array(0), "x"), "not an SQLite"); await says(() => $.sqliteTable(noise(4096), "x"), "not an SQLite");
  const read = x => $.sqliteTable(x, "tbl_iconinfo"); await hurt(b, read, { step: 41, most: 6000, words: false }); for (let i = 0; i < 600; i++) { const x = b.slice(); for (let k = 0; k < 4; k++) x[100 + rnd() * (b.length - 100) | 0] = rnd() * 256; try { read(x); } catch (e) { ok(e instanceof Error || e.message); } }
});
test("an interface file", async () => {
  const b = file("ui.rco"), r = $.rcoParse(b); eq($.rcoRebuild(r, new Map()), b);   /* unchanged: byte for byte */
  const pics = $.rcoPictures(r); eq(pics.find(p => p.id === "iconid_home").kind, "svg"); eq(pics.find(p => p.id === "iconid_texture_app_fallback").kind, "png");   /* (an SVG that holds a PNG) */
  const f = r.files.find(x => x.id === "iconid_home"), key = `${f.el}\t${f.attr}`, n = noise(77), out = $.rcoParse($.rcoRebuild(r, new Map([[key, n]])));
  eq(out.files.length, r.files.length); r.files.forEach((x, i) => { const y = out.files[i]; eq(y.off % 16, 0); eq($.rcoData(out, y), i === r.files.indexOf(f) ? n : $.rcoData(r, x)); });
  eq($.rcoData($.rcoParse($.rcoRebuild(r, new Map([[key, new Uint8Array(0)]]))), $.rcoParse($.rcoRebuild(r, new Map([[key, new Uint8Array(0)]]))).files[r.files.indexOf(f)]).length, 0);
  await hurt(b, x => { const q = $.rcoParse(x); $.rcoPictures(q); $.rcoColors(q); $.rcoShapes(q); $.rcoRebuild(q, new Map()); }, { step: 7, most: 3000, words: false });
  const s = $.rcoShapes(r); eq($.shapesText(s.text, s.values), s.text); const [name, was] = s.values[0], t = $.shapesText(s.text, [[name, was + 1.5]]); eq(t.length - s.text.length, $.shapeNumber(was + 1.5).length - (new RegExp(`"${name.replace(/\./g, "\\.")}"\\s*:\\s*([-\\d.eE+]+)`).exec(s.text)[1].length)); eq([3, 2.5, 1 / 3, -1, 0].map($.shapeNumber), ["3.0", "2.5", "0.33", "-1.0", "0.0"]); eq([$.shapeMax("borderRadiusRatio"), $.shapeMax("button.fill")], [10, 100]);
  const c = $.rcoColors(r); eq(c.map(x => x.id), ["color_default", "color_ps2"]); eq($.colorsText(c[0].text, c[0].values), c[0].text); ok($.colorsText(c[0].text, [["focus.ring", -1]]).includes('"focus.ring": 4294967295')); ok($.paletteRank("color_default") < $.paletteRank("color_ps4") && $.paletteRank("other") > 1e9);
  const sets = $.colorEditSets(c, 0); eq(sets.accent.names.sort(), ["accent.dark", "accent.main"]); eq(sets.text.names.sort(), ["text.primary.enabled", "text.secondary.enabled"]);   /* (dark text stays) */
  const v = new Map($.colorEditValues(c, 0, { text: 0x00ff00, widgets: 0x123456, accent: sets.accent.base })); eq([v.get("text.primary.enabled"), v.get("text.secondary.enabled"), v.get("text.dark.enabled"), v.get("menu.fill.enabled"), v.get("accent.main")], [0xff00ff00, 0xb200ff00, 0xff000000, 0x80123456, 0xff0070d1]);
  const a = new Map($.colorEditValues(c, 0, { accent: 0xffffff })); eq([a.get("accent.main") >>> 24, a.get("accent.dark") >>> 24], [255, 255]); eq($.colorEditValues(c, 0, {}), c[0].values);
  eq($.colorTestValues(c)[0].find(x => x[0] === "focus.ring")[1], 0xff00e5ff); eq($.colorPanelValues(c)[0].find(x => x[0] === "menu.fill.enabled")[1], 0x808000ff);
});
const unpng = b => { const c = $.pngChunks(b), h = new DataView(c[0].data.slice().buffer); return { w: h.getUint32(0), h: h.getUint32(4), depth: h.getUint8(8), type: h.getUint8(9), raw: zlib.inflateSync(Buffer.concat(c.filter(x => x.type === "IDAT").map(x => Buffer.from(x.data)))) }; };
const deflate = async d => new Uint8Array(zlib.deflateSync(d));
test("PNGs", async () => {
  for (const n of [0, 1, 65535, 65536, 200000]) { const d = noise(n); eq(new Uint8Array(zlib.inflateSync($.zlibStored(d))), d); }
  const still = file("still.png"), f = $.pngFormat(still); eq([f.w, f.h, f.depth, f.ctype, f.writable], [20, 10, 8, 6, true]); const px = noise(20 * 10 * 4);
  for (const z of [deflate, null]) { const u = unpng(await $.encodePng(px, f, z)); for (let y = 0; y < 10; y++) { eq(u.raw[y * 81], 0); eq(new Uint8Array(u.raw.subarray(y * 81 + 1, y * 81 + 81)), px.slice(y * 80, y * 80 + 80)); } }
  for (const n of ["palette.png", "palette8.png"]) { const s = file(n), g = $.pngFormat(s), pal = g.palette, q = new Uint8Array(g.w * g.h * 4); for (let i = 0; i < g.w * g.h; i++) q.set(pal[i % 3], i * 4); const u = unpng(await $.encodePng(q, g, deflate)), row = 1 + Math.ceil(g.w * g.depth / 8); for (let i = 0; i < g.w * g.h; i++) { const x = i % g.w, y = (i - x) / g.w, bit = x * g.depth, at = (u.raw[y * row + 1 + (bit >> 3)] >> (8 - g.depth - (bit & 7))) & ((1 << g.depth) - 1); eq(pal[at], pal[i % 3]); } }
  const head = (d, t) => { const h = new Uint8Array(13), v = new DataView(h.buffer); v.setUint32(0, 5); v.setUint32(4, 3); h[8] = d; h[9] = t; return $.joinBytes([still.subarray(0, 8), $.pngChunk("IHDR", h), $.pngChunk("IDAT", $.zlibStored(new Uint8Array(200))), $.pngChunk("IEND", new Uint8Array(0))]); };
  for (const [t, ch, ds] of [[0, 1, [1, 2, 4, 8, 16]], [2, 3, [8, 16]], [4, 2, [8, 16]], [6, 4, [8, 16]]]) for (const d of ds) { const g = $.pngFormat(head(d, t)); ok(g.writable, `${t} ${d}`); const white = new Uint8Array(60).fill(255), u = unpng(await $.encodePng(white, g, deflate)), row = Math.ceil(5 * ch * d / 8); eq(u.raw.length, 3 * (1 + row)); eq(u.raw[1], 5 * ch * d >= 8 ? 255 : 255 & (0xff00 >> 5 * ch * d)); }
  for (const [d, t] of [[1, 2], [4, 4], [3, 0], [8, 5], [0, 6]]) ok(!$.pngFormat(head(d, t)).writable); ok(!$.pngFormat(head(8, 3)).writable);   /* a palette picture without its palette */
  eq([$.pngFormat(new Uint8Array(0)), $.pngFormat(noise(50)), $.pngChunks(still.slice(0, 40)), $.pngFrames(still)], [null, null, null, null]);
  for (const n of ["still.png", "palette.png", "moving.png"]) await hurt(file(n), b => { $.pngFormat(b); $.pngFrames(b); $.pngMoves(b); $.sniffImage(b); });
  for (const n of [0, 7, 42, 123]) { const u = await $.numberPicture(n, still, deflate); eq(unpng(u).w, 20); } ok(await $.numberPicture(5, file("palette.png"), null)); eq(await $.numberPicture(1, noise(60), deflate), null); eq($.numberPixels(8, 1, 1).length, 4);
});
test("moving PNGs", async () => {
  const b = file("moving.png"), f = $.pngFormat(b), fr = $.pngFrames(b); eq(fr.length, 3); eq(fr.map(x => x.ms), [100, 100, 100]); eq([$.pngMoves(b), $.pngMoves(file("still.png")), $.pngMoves(new Uint8Array(4))], [true, false, false]);
  fr.forEach((x, i) => { const u = unpng($.framePng(b, x)); eq([u.w, u.h, u.raw[1]], [8, 8, i * 9]); });
  const frames = [noise(256), noise(256), noise(256)], out = await $.encodeMoving(frames, f, deflate), back = $.pngFrames(out); eq(back.length, 3); back.forEach((x, i) => { const u = unpng($.framePng(out, x)); for (let y = 0; y < 8; y++) eq(new Uint8Array(u.raw.subarray(y * 33 + 1, y * 33 + 33)), frames[i].slice(y * 32, y * 32 + 32)); });
  const seq = $.pngChunks(out).filter(c => c.type === "fcTL" || c.type === "fdAT").map(c => new DataView(c.data.slice().buffer).getUint32(0)); eq(seq, seq.map((_, i) => i));
  eq([0, .32, .34, .99, 1, 5].map(p => $.frameAt([100, 100, 100], p)), [0, 0, 1, 2, 2, 2]); eq($.frameAt([0, 0], 0.5), 1);
});
test("SVGs", () => {
  const s = '<?xml?><!--x--><svg width="64px" height="32" viewBox="-1 -2 64 32"><path/></svg>\n', end = $.svgRootEnd(s); eq(s.slice(end), "<path/></svg>\n"); eq(["", "<svg/>", "<svg", "<svgx>", "text"].map($.svgRootEnd), [0, 0, 0, 0, 0]);
  eq(plain($.svgBox(s.slice(15, end))), [-1, -2, 64, 32]); eq([' width="10" height="x"', ' viewBox="0 0 0 5" width="7"', ' viewBox="1 2 3"', ""].map(a => plain($.svgBox(`<svg${a}>`))), [[0, 0, 10, 64], [0, 0, 7, 64], [0, 0, 64, 64], [0, 0, 64, 64]]);
  const n = $.numberSvg(12, s); ok(n.startsWith(s.slice(0, end)) && n.endsWith("</svg>\n") && !n.includes("<path") && !/NaN|undefined/.test(n)); eq([$.numberSvg(1, "x"), $.svgWithImage("x", "d")], [null, null]); ok($.svgWithImage(s, "data:x").startsWith(s.slice(0, end) + '<image xmlns:xlink="http://www.w3.org/1999/xlink" ') && $.svgWithImage(s, "data:x").includes(' xlink:href="data:x"')); ok($.svgWithImage('<svg xmlns:xlink="u">', "d").endsWith('xlink:href="d"/></svg>') && !$.svgWithImage('<svg xmlns:xlink="u">', "d").includes("<image xmlns"));
  for (const [i, k] of [[1, 2], [11, 4], [0, 6], [100, 14]]) eq($.numberRects(i, 40, 40).length, k === 14 ? 6 + 2 + 12 : k);
});
test("where files belong", () => {
  eq(["/system_ex/rnps/apps/NPXS40008/appdb/default/icon0.png", "/mnt/rnps/apps/NPXS40016/appdb/NPXS40056/icon0.png", "/system_ex/rnps/apps/NPXS40008/assets/src/assets/texture/icon0.png", "/user/appmeta/PPSA01234/icon0.png", ""].map($.tileTitle), ["NPXS40008", "NPXS40056", "NPXS40008", "", ""]);
  P("state").concepts = { 123: ["PPSA00001", "PPSA00002"] }; eq(["/user/appmeta/PPSA01234/a.png", "/user/app/CUSA1/sce_sys/i.png", "/user/catalog_downloader/appmeta/X/i", "/user/catalog_downloader/conceptmeta/123/i", "/user/catalog_downloader/conceptmeta/9/i", "/user/app/CUSA1/i.png"].map(p => plain($.titlesOf(p))), [["PPSA01234"], ["CUSA1"], ["X"], ["PPSA00001", "PPSA00002"], [], []]);
  ok($.isTitlePicture("/user/appmeta/A/b") && !$.isTitlePicture("/user/appmeta/A/b/c")); eq([$.pictureStem("/a/Icon0_12.PNG"), $.pictureStem("logo")], ["icon0", "logo"]);
  const sfo = (k, v) => { const b = Buffer.alloc(64); b.write("\0PSF", 0, "latin1"); b.writeUInt32LE(36, 8); b.writeUInt32LE(48, 12); b.writeUInt32LE(1, 16); b.writeUInt32LE(v.length, 24); b.write(k + "\0", 36); b.write(v, 48); return new Uint8Array(b); };
  return hurt(sfo("TITLE", "Game\0"), b => { eq($.sfoTitle(sfo("TITLE", "Game\0\0")), "Game"); $.sfoTitle(b); }, { words: true });
});

/* ================================================================ sounds and music */
test("interface sounds", async () => {
  for (const [n, ch] of [["sound.vag", 2], ["mono.vag", 1]]) {
    const s = file(n), max = $.vagMaxSamples(s), v = $.vagInfo(s); eq([v.channels, v.rate], [ch, 48000]);
    for (const len of [1, 27, 28, 29, max]) { const src = [sine(len, 440), sine(len, 700)].slice(0, ch), e = $.vagEncode(s, src); eq($.vagLayoutProblem(s, e.bytes), ""); if (len > 27) ok(e.snr > 20, `${n} ${len}: ${e.snr}`); eq($.vagDecode(e.bytes).chans.length, ch); }
    await says(() => $.vagEncode(s, [new Float32Array(0)]), "empty"); await says(() => $.vagEncode(s, [new Float32Array(max + 1)]), "longer"); $.vagEncode(s, [Float32Array.from({ length: 280 }, (_, i) => i % 2 ? 9 : -9)]); $.vagEncode(s, [new Float32Array(100)]); $.vagEncode(s, [sine(100, 300), sine(100, 500)]);
    await hurt(s, b => { $.vagSamples(b); $.vagLayoutProblem(s, b); }, { step: 3 });
  }
  const s = file("sound.vag"), bad = (at, v) => { const b = s.slice(); b[at] = v; return $.vagLayoutProblem(s, b); }; eq(bad(0x20, 65), "its header differs from the console's"); eq(bad(0x30, 9), "it doesn't start as the console's does"); eq(bad(s.length - 1, 9), "it doesn't end as the console's does"); eq(bad(0x30 + 33, 3), "its frames are flagged differently from the console's");
  const r = 48000, x = new Float32Array(r); x.set(sine(4800, 440, 0.8), 20000); x.set(sine(2000, 300, 0.02), 18000); eq(Math.abs($.uiSoundHit([x], r) - 20000) < 300, true); const p = $.uiSoundPrepare([x, x], r, [sine(4800, 440, 0.1)], 100000); ok(!p.cut && p.chans[0].length < 6000 && p.lead > 0); ok(Math.abs($.loudRms(p.chans, r) / $.loudRms([sine(4800, 440, 0.1)], r) - 1) < 0.1); ok($.uiSoundPrepare([sine(9000, 440)], r, [sine(99, 9)], 5000).cut);
  await says(() => $.uiSoundPrepare([new Float32Array(500)], r, [x], 100), "silent"); eq([$.loudRms([new Float32Array(9)], r), $.uiSoundHit([new Float32Array(9)], r)], [0, 0]); for (const n of [1, 2, 47]) eq($.uiSoundPrepare([new Float32Array(n).fill(1)], r, [new Float32Array(9)], 1).chans[0].length, 1);
});
test("WAVs", async () => {
  const l = sine(1000, 440), b = new Uint8Array(await $.pcmWav([l, l], 48000).arrayBuffer()), w = $.wavChannels(b.buffer); eq([w.rate, w.chans.length, w.chans[0].length], [48000, 2, 1000]); ok(w.chans[1].every((v, i) => Math.abs(v - l[i]) < 1e-4));
  const cut = $.wavChannels(b.slice(0, 844).buffer); eq(cut.chans[0].length, 200); eq($.wavChannels(await $.pcmWav([Float32Array.of(5, -5)], 8000).arrayBuffer()).chans[0], Float32Array.of(32767 / 32768, -1));
  eq([new ArrayBuffer(0), noise(100).buffer, b.slice(0, 20).buffer].map($.parseWav), [null, null, null]); const flo = b.slice(); flo[20] = 3; await says(() => $.wavChannels(flo.buffer), "not a 16-bit"); const none = b.slice(); none[22] = 0; await says(() => $.wavChannels(none.buffer), "not a 16-bit"); await hurt(b.slice(0, 200), x => $.wavChannels(x.buffer));
});
test("the order music plays in", () => {
  const p = (o, x = {}) => plain($.playPlan({ start: 1, end: 10, loopStart: 4, loopEnd: 8, order: o, playFrom: null, ...x })); eq(p("music"), { segs: [[1, 10]], seg: 0, at: 1 }); eq(p("music", { playFrom: 5 }), { segs: [[5, 10], [1, 10]], seg: 1, at: 1 }); eq(p("music", { playFrom: 1.01 }).segs.length, 1); eq(p("music", { playFrom: 99 }).segs.length, 1);
  eq(p("loop-first").seg, 1); eq(p("alternate").seg, 0); eq(p("music-first").segs, [[1, 10], [4, 8]]); eq(p("music-first", { loopEnd: 10 }), { segs: [[1, 10]], seg: 0, at: 4 });
  for (const o of ["music", "loop-first", "alternate", "music-first"]) ok(!/NaN|undefined/.test($.describePlan({ start: 0, end: 0, loopStart: 2, loopEnd: 4, order: o, playFrom: null }, 60)));
});
test("home music joins", () => {
  const rate = 1000, src = [sine(9000, 5, .5, rate), sine(9000, 5, .5, rate)];
  for (const order of ["music", "loop-first", "alternate", "music-first"]) for (const loop of ["crossfade", "fade", "cut"]) for (const blend of [0, 0.5, 2, 99]) for (const [a, b, c, d] of [[0, 0, 2, 4], [1, 8, 3, 8], [0, 9, 0, 9], [8.999, 9, 8.9, 9], [0, 0.001, 0, 0.001], [2, 7, 6.99, 7]]) {
    const r = $.buildHomeMusic(src, rate, { order, loop, blend, start: a, end: b, loopStart: c, loopEnd: d, playFrom: null }), n = r.chans[0].length; ok(n > 0 && r.intro >= 0 && r.intro < n && r.chans.every(x => x.every(v => Math.abs(v) <= 1)), JSON.stringify([order, loop, blend, a, b, r.intro, n])); ok(r.source(0) >= 0 && r.source(n - 1) < 9000); }
  /* a straight cut is the song itself; no loop part: the whole of it */
  eq($.buildHomeMusic(src, rate, { order: "alternate", loop: "cut", blend: 0, start: 1, end: 3, loopStart: null, playFrom: null }).chans[0], src[0].slice(1000, 3000));
  /* no click at the jump back: the end leads into just before where it goes on */
  const r = $.buildHomeMusic(src, rate, { order: "music", loop: "crossfade", blend: 1, start: 2, end: 8.05, playFrom: null }); ok(Math.abs(r.chans[0].at(-1) - src[0][2000 + r.intro - 1]) < 0.02);
});
test("playlists join", () => {
  const rate = 1000, t = (n, o = {}) => ({ chans: [sine(n, 7, .3, rate), sine(n, 7, .3, rate)], start: 0, end: 0, loopStart: null, loopEnd: null, ...o });
  for (const join of ["crossfade", "fade", "cut"]) for (const endMode of ["loop-all", "loop-last"]) for (const blend of [0, 0.4, 50]) for (const list of [[t(3000)], [t(3000), t(5000)], [t(3000), t(1)], [t(10), t(4000, { start: 1, end: 3, loopStart: 2, loopEnd: 2.5 }), t(2000, { start: 0.5, loopStart: 1, loopEnd: 1.8 })]]) {
    const r = $.buildPlaylist(list, rate, { join, endMode, blend }); ok(r.total > 0 && r.chans[0].length === r.total && r.intro >= 0 && r.intro < r.total && r.chans[1].every(Number.isFinite), JSON.stringify([join, endMode, blend, list.length, r.intro, r.total])); }
  const cut = $.buildPlaylist([t(3000), t(5000)], rate, { join: "cut", endMode: "loop-all", blend: 2 }); eq([cut.total, cut.starts, cut.intro], [8000, [0, 3000], 0]); const level = x => Math.sqrt(x.reduce((a, v) => a + v * v, 0) / x.length); ok(Math.abs(level(cut.chans[0]) - $.PLAYLIST_LEVEL) < 0.005);   /* as loud as each other */
});
test("a theme's songs", () => {
  const T = { id: "t", music: 60, musicSequence: [3, 1], musicStarts: [1000], musicEnds: [5000, 0], musicStart: 2000, musicLoopStart: 1000, musicLoopEnd: 3000, musicEndMode: "loop-last" }; eq(plain($.themeTracks(T)), [{ slot: 3, start: 1, end: 5 }, { slot: 1, start: 2, end: 0 }]); eq(plain($.themeTracks(null)), [{ slot: 1, start: 0, end: 0 }]); eq([$.isPlaylist(T), $.isPlaylist(null), $.isPlaylist({})], [true, false, false]);
  eq(plain($.themePlaylist(T)), { join: "crossfade", blend: 2, endMode: "loop-last", loopStart: 1, loopEnd: 3 }); eq($.themePlaylist({ musicLoopStart: -1, musicLoopEnd: 5 }).loopStart, null); eq($.playlistSeconds(T), 4 + 58 + 2); eq([$.freeSlot(T), $.freeSlot({ musicSequence: [1, 2, 3, 4, 5, 6, 7, 8] })], [2, 0]); ok($.playlistIni(T).includes("music_sequence=3,1\nmusic3_start=1000\nmusic3_end=5000\n"));
  $.keepSong("t", 3, [new Float32Array(1000)], 100, 2, 99); eq($.songDuration({ id: "t" }, 3), 10); eq($.songDuration({ id: "t" }, 4), 0); $.songCacheDrop("t", 4); eq($.songDuration({ id: "t" }, 3), 10); $.songCacheDrop("t"); eq($.songDuration({ id: "t" }, 3), 0); eq($.trackSeconds({ start: 5, end: 3 }, 9, { endMode: "loop-all" }, true), 0); eq($.songTitle({ name: "a.b.mp3" }), "a.b");
});
test("the trim keeps its parts valid", () => {
  for (let i = 0; i < 6000; i++) {
    const d = [0.5, 3, 3.01, 40, 400][i % 5], r = () => rnd() * d * 1.4 - d * 0.2, order = $.ORDERS[(rnd() * $.ORDERS.length) | 0][0], max = [20, 120][i & 1], track = i % 7 ? null : {};
    P("state").trim = { duration: d, max, start: r(), end: r(), loopStart: r(), loopEnd: r(), playFrom: r(), order, loop: "crossfade", blend: 2, track }; for (const m of ["start", "end", "lstart", "lend", "from"].slice(i % 5).concat("end")) $.clampTrim(m);
    const t = P("state.trim"), min = Math.min($.MIN_PART, d), e = 1e-6, say = JSON.stringify(t); ok(t.start >= -e && t.end <= d + e && t.end - t.start >= min - e, say); ok(t.playFrom >= t.start - e && Number.isFinite(t.playFrom), say); if (order !== "music") ok(t.loopStart >= -e && t.loopEnd <= d + e && t.loopEnd - t.loopStart >= min - e, say); ok($.trimLength(t) <= max + Math.max(e, 2 * min), say);
  } P("state").trim = null;
});
test("loudness", () => {
  const x = [sine(48000, 440, .2)], rms = c => Math.sqrt(c.reduce((a, v) => a + v * v, 0) / c.length); ok(Math.abs(rms($.matchLoudness(x, 0.05, 0)[0]) - 0.05) < 1e-3); ok(Math.abs(rms($.matchLoudness(x, 0.05, 6)[0]) / 0.05 - 10 ** 0.3) < 1e-2); ok($.matchLoudness(x, 5, 12)[0].every(v => Math.abs(v) < 1.0001)); const quiet = [new Float32Array(9)]; eq($.matchLoudness(quiet, 1, 0), quiet); eq($.matchLoudness([new Float32Array(0)], 1, 0)[0].length, 0);
  const c = $.trimWithFade(x, 1000, 48000); eq([c[0].length, c[0][999]], [1000, 0]); eq($.trimWithFade(x, 48000, 48000), x); eq($.trimWithFade([sine(5, 1)], 0, 48000)[0].length, 0);
});

/* ================================================================ textures */
test("texture blocks", () => {
  const out = new Uint8Array(24), px = new Uint8Array(64), kinds = [i => 0, i => 255, i => i * 4, i => (i >> 2) % 2 ? 255 : 0, () => rnd() * 256];
  for (let k = 0; k < 400; k++) {
    const src = Uint8Array.from({ length: 64 }, (_, i) => kinds[k % 5](i)), flat = src.slice(); for (let i = 3; i < 64; i += 4) flat[i] = 255;
    const err = (a, b) => a.reduce((s, v, i) => s + Math.abs(v - b[i]), 0) / 64, near = k % 5 < 2;
    $.bc7Block(flat, out, 8); ok($.bc7DecodeMode6(out, 8, px)); for (let i = 3; i < 64; i += 4) eq(px[i], 255); if (near) ok(err(px, flat) <= 1); $.bc7BlockAlpha(src, out, 8); ok($.bc7DecodeMode6(out, 8, px)); if (near) ok(err(px, src) <= 1, `${err(px, src)}`); $.bc1Block(flat, out, 8); $.bc1Decode(out, 8, px); for (let i = 3; i < 64; i += 4) eq(px[i], 255); if (near) ok(err(px, flat) <= 1);
  } eq($.bc7DecodeMode6(new Uint8Array(16), 0, px), false); eq(plain($.bc1Palette(0, 0)[3]), [0, 0, 0, 0]);
});
test("zstd frames", async () => {
  const like = (desc, win = 0x88) => Uint8Array.of(0x28, 0xb5, 0x2f, 0xfd, desc, win, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
  for (const [l, sizes] of [[null, [0, 1, 300, 131072, 131073, 300000]], [like(0xa4), [1, 131073]], [like(0x04), [5, 200000]], [like(0x60), [256, 65000]], [like(0xc4, 0x50), [3, 40000]], [like(0x20), [0, 255]], [like(0x84, 0xf8), [70000]]]) for (const n of sizes) { const d = noise(n), z = $.zstdStored(d, l); eq($.unzstdStored(z), d); if (l && l[5] === 0xf8) continue; /* (a window zstd itself refuses) */ fs.writeFileSync(path.join(tmp, "z.zst"), z); eq(new Uint8Array(execFileSync("zstd", ["-dcq", "--memory=2048MB", path.join(tmp, "z.zst")], { maxBuffer: 1 << 24 })), d); }
  for (const [s, h] of [["", 0xef46db3751d8e999n], ["a", 0xd24ec4f1a98c6e5bn], ["abc", 0x44bc2cf5ad770999n]]) eq($.xxh64(Buffer.from(s)), h); await hurt($.zstdStored(noise(60), null), b => $.unzstdStored(b));
});
test("pictures by their bytes", async () => {
  const b = (...x) => Uint8Array.from(x), webp = c => $.webpFile(c), ch = (type, n) => ({ type, data: noise(n) }); eq([new Uint8Array(0), b(0xff, 0xd8, 0xff), b(0xff, 0xd8), file("still.png"), webp([ch("VP8 ", 5)])].map($.sniffImage), ["", "image/jpeg", "", "image/png", "image/webp"]); eq([$.pictureKind(file("still.png")), $.pictureKind(Buffer.from("<svg a='1'>")), $.pictureKind(noise(9))], ["png", "svg", ""]);
  const all = [ch("VP8X", 10), ch("ICCP", 33), ch("VP8 ", 21)], w = webp(all); eq($.webpChunks(w).map(c => [c.type, c.data.length]), [["VP8X", 10], ["ICCP", 33], ["VP8 ", 21]]); eq($.webpChunks(noise(30)), null); eq($.webpChunks($.webpLike(w, webp([ch("VP8 ", 3)]))).map(c => c.type), ["VP8 "]);
  const like = $.webpChunks($.webpLike(w, webp([ch("VP8X", 10), ch("VP8 ", 3)]))); eq(like.map(c => c.type), ["VP8X", "VP8 "]); eq(like[0].data[0] & 0x20, 0); eq($.webpLike(w, webp(all)), w); eq($.webpLike(noise(9), w).length, 9); await hurt(w, x => $.webpChunks(x));
});
test("where a picture goes in a texture", () => {
  for (const [p, v] of [["/x/control_center_ps2_bottom.dds", "bottom"], ["/x/control_center_ps2_top.dds", "top"], ["/x/homeui_ps1.dds", "top"], ["/x/a.dds", "center"]]) { eq($.textureAnchor(p).v, v); for (const mode of ["fill", "pad", "fit", "stretch", "?"]) for (const pad of [0, 40, -3, 99, "x"]) for (const [w, h, iw, ih] of [[100, 50, 10, 10], [1, 1, 4000, 3], [1920, 1080, 1, 9000]]) for (const keep of [true, false]) { const m = $.placementParams(mode, pad), d = $.textureDraw(p, m.pad, m.fit, w, h, iw, ih, keep); ok([d.x, d.y, d.dw, d.dh].every(Number.isFinite) && d.box.w >= 1 && d.box.h >= 1 && d.dw > 0 && d.dh > 0); if (m.fit === "cover") ok(d.dw >= d.box.w - 1e-6 && d.dh >= d.box.h - 1e-6); if (m.fit === "contain") ok(d.dw <= d.box.w + 1e-6 && d.dh <= d.box.h + 1e-6); } }
  const px = new Uint8Array(5 * 4 * 4); px.set([9, 8, 7, 255], 0); $.bleedClear(px, 5, 4); eq([...px.slice(0, 8), px[3 + 4 * 19]], [9, 8, 7, 255, 9, 8, 7, 0, 0]); const far = new Uint8Array(20 * 4); far.set([1, 2, 3, 255], 0); $.bleedClear(far, 20, 1); eq([...far.slice(32, 40)], [1, 2, 3, 0, 255, 255, 255, 0]); const none = new Uint8Array(16); $.bleedClear(none, 2, 2); eq([...none.slice(0, 4)], [255, 255, 255, 0]); $.bleedClear(new Uint8Array(0), 0, 0);
  const s = 20, base = noise(s * s * 4), mask = new Uint8Array(s * s * 4); for (let y = 6; y < 14; y++) for (let x = 6; x < 14; x++) mask[(y * s + x) * 4 + 3] = 255; const icon = base.slice(); for (let y = 6; y < 14; y++) for (let x = 6; x < 14; x++) icon.set([1, 2, 3, 255], (y * s + x) * 4); eq([$.styleMatch(icon, base, mask, s, s), $.styleMatch(noise(s * s * 4), base, mask, s, s), $.styleMatch(icon, base, new Uint8Array(s * s * 4).fill(255), s, s)], [true, false, false]);
});
test("the home screen's tiles", () => { for (let f = 0; f < 6; f++) for (let i = 0; i < 6; i++) eq($.hsTileAt($.hsTileX(i, f) + 1, $.HS.row.y + 1, f, 6), i); eq([$.hsTileAt(0, 0, 0, 6), $.hsTileAt($.HS.row.x, $.HS.row.y, 0, 0)], [-1, -1]); });
test("names of what is replaced", () => {
  eq(["/system_ex/vsh_asset/bg_hub_default.dds", "/system_ex/vsh_asset/Library_BG_blue.dds", "/system_ex/vsh_asset/bg_NPXS40037.dds", "/system/vsh_asset/homeui_ps2.dds", "/x/apps/NPXS1/assets/my-area/a.png", "/none"].map($.areaOf), ["Home: default background", "Home: Game Library", "Home: NPXS40037 tile", "Appearance themes", "My area", "Other"]);
  const g = $.groupAssets(["/a/i@2x.png", "/a/i.png", "/b/z.png"].map(p => ({ path: p }))); eq(g.reduce((n, x) => n + x.assets.length, 0), 3); eq($.groupAssets([]), []); ok($.sameBytes(noise(0), noise(0))); const n = noise(103); ok($.sameBytes(n, n.slice())); for (const i of [0, 99, 100, 102]) { const m = n.slice(); m[i] ^= 1; ok(!$.sameBytes(n, m)); } ok($.sameBytes(n.subarray(1), n.slice(1))); ok(!$.sameBytes(n, n.slice(1)));
  for (const f of ["SST-Bold.otf", "SSTJpPro-Regular.otf", "nothing.ttf"]) ok($.fontName("/f/" + f)); eq($.appearanceName("/x/y.dds"), "y.dds");
  for (const a of $.ASPECTS) { eq($.aspectById(a.id), a); $.aspectAssets(a); eq(typeof $.aspectOn(a), "boolean"); } eq($.aspectById("nothing"), undefined);
});

(async () => {
  let failed = 0;
  const only = process.argv.slice(2);
  for (const [name, fn] of tests) {
    if (only.length && !only.some(o => name.includes(o))) continue;
    answers.length = 0;
    const t0 = Date.now();
    try { await fn(); console.log(`ok    ${name}  (${Date.now() - t0} ms)`); }
    catch (e) { failed++; console.log(`FAIL  ${name}\n  ${String(e.stack).split("\n").filter(l => !/node:internal/.test(l)).slice(0, 14).join("\n  ")}`); }
  }
  if (process.env.WEB_COV) {
    let all = 0, ran = 0; const did = new Set();
    for (const s of post("Profiler.takePreciseCoverage").result.filter(r => scripts.includes(r.url)).sort((a, b) => a.url < b.url ? -1 : 1)) {
      const f = s.functions.filter(x => x.functionName), no = f.filter(x => !x.ranges[0].count); all += f.length; ran += f.length - no.length; for (const x of f) if (x.ranges[0].count) did.add(x.functionName);
      console.log(`${s.url}: ${f.length - no.length}/${f.length}${no.length ? `  not run: ${no.map(x => x.functionName).join(" ")}` : ""}`);
    }
    console.log(`functions run: ${ran} of ${all}`);
    if (process.env.WEB_COV !== "1") fs.writeFileSync(process.env.WEB_COV, JSON.stringify([...did]));
  }
  console.log(`${tests.length} tests, ${failed} failed`);
  process.exit(failed ? 1 : 0);
})();
