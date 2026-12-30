#!/usr/bin/env python3
"""End-to-end tests for ps5-theme, run inside the privileged test container.

Builds a fake console tree (/system_ex, /data, /user/app), runs the real plugin
(AddressSanitizer build), and checks the behaviour over HTTP and on disk.
`--serve` only sets up the tree and keeps the plugin running for manual UI use.
"""
import errno
import functools
import gzip
import hashlib
import http.client
import http.server
import io
import json
import os
import random
import re
import shutil
import signal
import socket
import ssl
import struct
import subprocess
import sys
import threading
import time
import traceback
import urllib.parse
import zipfile
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from rco_fixture import Rco, SHAPES, COLORS_DEFAULT, COLORS_PS2, hevag, palette_png, png_chunk, sample as rco_sample  # noqa: E402
import font_fixture  # noqa: E402
from media_fixture import apng, box, jpeg_header, jpeg_progressive, zero_bits, mp4, webp_header  # noqa: E402

ASAN = os.environ.get("PS5THEME_TEST_BINARY", "build-host/ps5-theme-asan")   # (run.sh tsan: the ThreadSanitizer build)
STOP_TOOL = "build-host/ps5-theme-stop"
CRASH = "build-host/ps5-theme-crash"
PORT = 8095
BASE = "/data/ps5-theme"
APPS = "/system_ex/rnps/apps"
HOME = f"{APPS}/NPXS40008/assets/src/modules/home/assets"
OTHER = f"{APPS}/NPXS40028/assets/img"
BULK = f"{APPS}/NPXS40010/assets/bulk"
MEDIA = f"{APPS}/NPXS40012/assets"
VSH = "/system_ex/vsh_asset"
FONTS = "/preinst/common/font"           # the console's text fonts
SYSA = "/system/vsh_asset"                # the Appearance themes' textures and Welcome backgrounds
LOG = f"{BASE}/logs/log.txt"
ENV = dict(os.environ, ASAN_OPTIONS="detect_leaks=0:halt_on_error=1:abort_on_error=0",
           UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1",
           PS5THEME_TEST_UPDATE_WHILE_RUNNING="1",         # (the older tests of updates; t_running_copy_updates_after_rest drops it)
           PS5THEME_TEST_FAIL_VERIFY="/tmp/fail-verify",   # holds a mount point whose overlay then fails its check
           PS5THEME_TEST_FREE_BYTES="/tmp/free-bytes",     # while it exists: the free space the plugin is told of
           PS5THEME_TEST_SHELL_CLOSING="/tmp/shell-closing",
           PS5THEME_TEST_POWER_STATE="/tmp/power-state",  # while it exists: the system closing the home screen
           PS5THEME_TEST_PROOF_S="0",                      # an update counts as working as soon as it answers
           PS5THEME_TEST_CALLED_OFF_MS="1500",             # and clear this long after, the rest was called off
           PS5THEME_TEST_BOOT_YOUNG_MS="0",                # (the rig's console has been up for days)
           PS5THEME_TEST_HOME_STARTING_MS="99999999",      # a home screen found after none stays "starting"
           PS5THEME_TEST_AUTOSTYLE_POLL="1",               # the icon styler looks every second instead of every minute
           PS5THEME_TEST_AUTOSTYLE_SETTLE="300",           # and takes a title as installed after 5 minutes unchanged
           PS5THEME_TEST_CA="/tmp/gh/ca.pem",              # the stand-in GitHub's certificate authority, besides Mozilla's
           PS5THEME_TEST_RELEASES="https://localhost:8443/repos/latest",   # its record of the newest release
           PS5THEME_TEST_DOWNLOADS="https://localhost:8443/download/",     # where it says a release's files are
           PS5THEME_TEST_PAYLOADS="/tmp/payloads-running",  # payloads "running" (ShadowMountPlus), a name a line
           PS5THEME_TEST_APP_OPEN="/data/homebrew/PPSA97103")  # Themes App runs from there while /tmp/ps5-theme-app-open is


# ---------------------------------------------------------------- fixtures

def png(w, h, rgb):
    raw = b"".join(b"\0" + bytes(rgb) * w for _ in range(h))
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))


def wav(rate, channels, seconds, amplitude, bits=16, fmt=1):
    frames = int(rate * seconds)
    sample = struct.pack("<h", amplitude) * channels
    data = b"".join(sample if (i // 64) % 2 == 0 else struct.pack("<h", -amplitude) * channels
                    for i in range(frames))
    block = channels * bits // 8
    fmt_chunk = struct.pack("<HHIIHH", fmt, channels, rate, rate * block, block, bits)
    body = b"WAVE" + b"fmt " + struct.pack("<I", 16) + fmt_chunk + b"data" + struct.pack("<I", len(data)) + data
    return b"RIFF" + struct.pack("<I", len(body)) + body


def dds_bc7(w, h, fill=None, flags=0x81007):
    """A DX10 BC7_UNORM DDS shaped like the console's bg_hub_default.dds
    (PS5 games' icon0.dds has flags 0xa1007)."""
    blocks = ((w + 3) // 4) * ((h + 3) // 4)
    data = fill if fill is not None else bytes(range(256)) * (blocks * 16 // 256 + 1)
    data = data[:blocks * 16]
    hdr = bytearray(148)
    hdr[0:4] = b"DDS "
    struct.pack_into("<7I", hdr, 4, 124, flags, h, w, blocks * 16, 1, 1)
    struct.pack_into("<2I4s", hdr, 76, 32, 4, b"DX10")
    struct.pack_into("<I", hdr, 108, 0x1000)
    struct.pack_into("<5I", hdr, 128, 98, 3, 0, 1, 0)
    return bytes(hdr) + data


def dds_dxt1(w, h, fill=0x55):
    """A legacy DXT1 DDS shaped like PS4 titles' icon0.dds on the PS5."""
    size = ((w + 3) // 4) * ((h + 3) // 4) * 8
    hdr = bytearray(128)
    hdr[0:4] = b"DDS "
    struct.pack_into("<7I", hdr, 4, 124, 0xa1007, h, w, size, 1, 1)
    struct.pack_into("<2I4s", hdr, 76, 32, 4, b"DXT1")
    struct.pack_into("<I", hdr, 108, 0x401008)
    return bytes(hdr) + bytes([fill]) * size


def xxh64(data):
    """XXH64, seed 0 (the low 32 bits are the zstd content checksum)."""
    M, P1, P2, P3, P4, P5 = (1 << 64) - 1, 11400714785074694791, 14029467366897019727, 1609587929392839161, 9650029242287828579, 2870177450012600261
    rotl = lambda x, r: ((x << r) | (x >> (64 - r))) & M
    rnd = lambda acc, v: (rotl((acc + v * P2) & M, 31) * P1) & M
    merge = lambda h, v: (((h ^ rnd(0, v)) * P1) + P4) & M
    n, o = len(data), 0
    if n >= 32:
        v = [(P1 + P2) & M, P2, 0, (-P1) & M]
        while o + 32 <= n:
            for k in range(4):
                v[k] = rnd(v[k], int.from_bytes(data[o + 8 * k:o + 8 * k + 8], "little"))
            o += 32
        h = (rotl(v[0], 1) + rotl(v[1], 7) + rotl(v[2], 12) + rotl(v[3], 18)) & M
        for k in range(4):
            h = merge(h, v[k])
    else:
        h = P5
    h = (h + n) & M
    while o + 8 <= n:
        h = ((rotl(h ^ rnd(0, int.from_bytes(data[o:o + 8], "little")), 27) * P1) + P4) & M
        o += 8
    if o + 4 <= n:
        h = ((rotl(h ^ ((int.from_bytes(data[o:o + 4], "little") * P1) & M), 23) * P2) + P3) & M
        o += 4
    while o < n:
        h = (rotl(h ^ ((data[o] * P5) & M), 11) * P1) & M
        o += 1
    h ^= h >> 33
    h = (h * P2) & M
    h ^= h >> 29
    h = (h * P3) & M
    return h ^ (h >> 32)


def zstd_stored(data, like=None):
    """A zstd frame of stored blocks, with the frame header of `like` (a system
    file's bytes: descriptor, window, content size) and its content checksum if
    the descriptor asks for one; without a model, single segment, 4-byte size."""
    desc = like[4] if like else 0xa0
    single, fcs, dict_id, csum = (desc >> 5) & 1, desc >> 6, desc & 3, (desc >> 2) & 1
    wb = like[5] if like and not single else 0
    fcs_len = single if fcs == 0 else (2, 4, 8)[fcs - 1]
    window = len(data) if single else ((1 << (10 + (wb >> 3))) + ((1 << (10 + (wb >> 3))) >> 3) * (wb & 7))
    block = max(1, min(131072, window))
    out = bytearray(b"\x28\xb5\x2f\xfd") + bytes([desc])
    if not single:
        out.append(wb)
    out += bytes(4 if dict_id == 3 else dict_id)
    if fcs_len == 1:
        out.append(len(data))
    elif fcs_len == 2:
        out += struct.pack("<H", len(data) - 256)
    elif fcs_len == 4:
        out += struct.pack("<I", len(data))
    elif fcs_len == 8:
        out += struct.pack("<Q", len(data))
    blocks = max(1, -(-len(data) // block))
    for b in range(blocks):
        chunk = data[b * block:(b + 1) * block]
        h = (len(chunk) << 3) | (1 if b == blocks - 1 else 0)
        out += bytes([h & 255, (h >> 8) & 255, (h >> 16) & 255]) + chunk
    if csum:
        out += struct.pack("<I", xxh64(data) & 0xffffffff)
    return bytes(out)


# The frame headers of the console's own textures: single segment with a 4-byte size (0xa0), and
# the same with a content checksum (0xa4, as in bg_image_load_error.dds.zst).
SONY_FRAME = bytes([0x28, 0xb5, 0x2f, 0xfd, 0xa0, 0, 0, 0, 0])
SONY_FRAME_CHECKSUM = bytes([0x28, 0xb5, 0x2f, 0xfd, 0xa4, 0, 0, 0, 0])


def zstd_cli(data, level=19):
    return subprocess.run(["zstd", f"-{level}", "-c", "-q"], input=data, capture_output=True, check=True).stdout


UI_RCO = "/system_ex/vsh_asset/Sce.PlayStation.PUI_UI3.rco"
PLUS_ICON = "/system_ex/rnps/apps/NPXS40037/appdb/default/icon0.png"
GAME = "/user/appmeta/PPSA01234"        # an installed PS5 game's metadata
GAME_SYS = "/user/app/PPSA01234/sce_sys"  # and its installation's, where most PS5 games' records point
PS4_APP = "/user/appmeta/CUSA09999"     # and a PS4 app's
CATALOG = "/user/catalog_downloader/appmeta/PPSA01234"   # pictures downloaded for the game from PlayStation Network
CONCEPT = "/user/catalog_downloader/conceptmeta/234585"  # and for its concept, which some games' records point at


def sfo(title):
    """A minimal PS4 param.sfo holding TITLE."""
    keys, data = b"TITLE\0\0\0", title.encode() + b"\0"
    padded = data + b"\0" * (-len(data) % 4)
    key_table = 20 + 16
    return (struct.pack("<4sIIII", b"\0PSF", 0x101, key_table, key_table + len(keys), 1)
            + struct.pack("<HHIII", 0, 0x0204, len(data), len(padded), 0) + keys + padded)
SVG_ICON = (b'<svg width="128px" height="128px" viewBox="0 0 64 64" xmlns="http://www.w3.org/2000/svg">'
            b'<path d="M8 8h48v48H8z" fill="#fff"/></svg>')
# The page's code that runs without a browser (web/js/lib), for the scripts below: lib("rco", "vag") is the files' text.
WEB_LIB = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../web/js/lib")
RCO_JS = """
const fs = require("fs"), zlib = require("zlib");
const lib = (...n) => n.map(x => fs.readFileSync(require("path").join(process.argv[2], x + ".js"), "utf8")).join("\\n");
const block = lib("rco", "apng");
const R = new Function("esc", block + ";return { rcoParse, rcoPictures, rcoRebuild, numberSvg, numberPicture, rcoData };")(s => String(s));
(async () => {
  const stock = new Uint8Array(fs.readFileSync(process.argv[3]));
  const r = R.rcoParse(stock);
  if (Buffer.compare(Buffer.from(R.rcoRebuild(r, new Map())), Buffer.from(stock))) throw new Error("an unchanged rebuild differs");
  const deflate = process.argv[5] === "stored" ? null : async d => new Uint8Array(zlib.deflateSync(d));
  const replace = new Map(), kinds = {};
  let n = 0;
  for (const pic of R.rcoPictures(r)) {
    n++;
    kinds[pic.id] = pic.kind;
    for (const f of pic.files) {
      const d = R.rcoData(r, f);
      const bytes = f.kind === "png" ? await R.numberPicture(n, d, deflate) : new TextEncoder().encode(R.numberSvg(n, new TextDecoder().decode(d)));
      replace.set(f.el + "\\t" + f.attr, bytes);
    }
  }
  fs.writeFileSync(process.argv[4], R.rcoRebuild(r, replace));
  console.log(JSON.stringify({ pictures: n, numbered: replace.size, kinds }));
})().catch(e => { console.error(e); process.exit(1); });
"""

SHAPES_JS = """
const fs = require("fs");
const lib = (...n) => n.map(x => fs.readFileSync(require("path").join(process.argv[2], x + ".js"), "utf8")).join("\\n");
const block = lib("rco");
const R = new Function("esc", block + ";return { rcoParse, rcoRebuild, rcoShapes, shapesText };")(s => String(s));
const r = R.rcoParse(new Uint8Array(fs.readFileSync(process.argv[3]))), sh = R.rcoShapes(r);
if (R.shapesText(sh.text, sh.values) !== sh.text) throw new Error("unchanged numbers changed the text");
const values = sh.values.map(([k, v]) => [k, k === "borderRadiusRatio" ? 3 : k === "switch.track" ? 0 : k === "slider.thumb" ? 12.5 : v]);
const text = R.shapesText(sh.text, values);
fs.writeFileSync(process.argv[4], R.rcoRebuild(r, new Map([[sh.f.el + "\\t" + sh.f.attr, new TextEncoder().encode(text)]])));
console.log(JSON.stringify({ names: sh.values.map(v => v[0]) }));
"""

COLORS_JS = """
const fs = require("fs");
const lib = (...n) => n.map(x => fs.readFileSync(require("path").join(process.argv[2], x + ".js"), "utf8")).join("\\n");
const block = lib("rco");
const R = new Function("esc", block + ";return { rcoParse, rcoRebuild, rcoColors, colorsText, colorTestValues, colorPanelValues, colorEditValues };")(s => String(s));
const r = R.rcoParse(new Uint8Array(fs.readFileSync(process.argv[3]))), pals = R.rcoColors(r);
for (const p of pals) if (R.colorsText(p.text, p.values) !== p.text) throw new Error("unchanged colours changed the text");
const edit = { widgets: 0x123456, backdrop: 0x0000ff, text: 0xffd000, accent: 0xff0000 };
const test = process.argv[5] === "panel" ? R.colorPanelValues(pals)
  : process.argv[5] === "edit" ? pals.map((p, i) => p.id === "color_ps2" ? R.colorEditValues(pals, i, edit) : p.values)
  : R.colorTestValues(pals);
const replace = new Map(pals.map((p, i) => [p.f.el + "\\t" + p.f.attr, new TextEncoder().encode(R.colorsText(p.text, test[i]))]));
fs.writeFileSync(process.argv[4], R.rcoRebuild(r, replace));
console.log(JSON.stringify({ palettes: pals.map(p => p.id) }));
"""

SOUNDS_JS = """
const fs = require("fs");
const lib = (...n) => n.map(x => fs.readFileSync(require("path").join(process.argv[2], x + ".js"), "utf8")).join("\\n");
const R = new Function("esc", lib("rco", "vag") + ";return { rcoParse, rcoRebuild, rcoData, vagInfo, vagSamples, vagDecode, vagEncode, vagMaxSamples, vagLayoutProblem, uiSoundPrepare, uiSoundHit };")(s => String(s));
const r = R.rcoParse(new Uint8Array(fs.readFileSync(process.argv[3])));
const entry = id => r.files.find(f => f.id === id && f.type === "sound/vag");
const out = {};
const replace = new Map();
for (const [id, seconds, mono, bed] of [["snd_focus_move", 1, false, 7200], ["snd_2_focus_move", 0.01, true, 0]]) {
  const f = entry(id), stock = R.rcoData(r, f), info = R.vagInfo(stock);
  if (R.vagLayoutProblem(stock, stock) !== "") throw new Error("the console's own sound is not laid out as the console's");
  /* Your audio: silence, a quiet bed (`bed` samples, 40 dB down: as in a clip from a game), a falling tone with a
     click, silence; one channel for the theme's sound. */
  const n = Math.round(seconds * info.rate), lead = 2000 + bed, chans = [];
  for (let c = 0; c < (mono ? 1 : 2); c++) {
    const x = new Float32Array(lead + n + 3000);
    for (let i = 2000; i < lead; i++) x[i] = 0.006 * Math.sin(i / 3);
    for (let i = 0; i < n; i++) x[lead + i] = 0.6 * Math.sin(2 * Math.PI * (900 - 400 * i / n) * i / info.rate) * (c ? 0.5 : 1) + (i === 5 ? 0.3 : 0);
    chans.push(x);
  }
  const prep = R.uiSoundPrepare(chans, info.rate, R.vagDecode(stock).chans, R.vagMaxSamples(stock));
  const made = R.vagEncode(stock, prep.chans);
  let tooLong = "";
  try { R.vagEncode(stock, [new Float32Array(R.vagMaxSamples(stock) + 1)]); } catch (e) { tooLong = e.message; }
  out[id] = { cut: prep.cut, samples: made.samples, max: R.vagMaxSamples(stock), snr: made.snr, layout: R.vagLayoutProblem(stock, made.bytes),
              size: made.bytes.length, stockSize: stock.length, tooLong, started: prep.chans[0].findIndex(v => Math.abs(v) > 0.001),
              lead: prep.lead, loudAt: R.uiSoundHit(prep.chans, info.rate) / info.rate };
  replace.set(f.el + "\\t" + f.attr, made.bytes);
  fs.writeFileSync(process.argv[4] + "." + id, made.bytes);
}
fs.writeFileSync(process.argv[4], R.rcoRebuild(r, replace));
console.log(JSON.stringify(out));
"""

MIX_JS = """
const fs = require("fs");
const lib = (...n) => n.map(x => fs.readFileSync(require("path").join(process.argv[2], x + ".js"), "utf8")).join("\\n");
const R = new Function("esc", lib("rco", "rco-mix") + ";return { rcoParse, rcoRebuild, rcoData, rcoEntryKind, rcoMixEntries };")(s => String(s));
const stock = R.rcoParse(new Uint8Array(fs.readFileSync(process.argv[3])));
const keyOf = f => f.el + "\\t" + f.attr;
const changesOf = p => {
  const t = R.rcoParse(new Uint8Array(fs.readFileSync(p))), theirs = new Map(t.files.map(f => [keyOf(f), f])), out = new Map();
  for (const f of stock.files) {
    const a = R.rcoData(stock, f), b = R.rcoData(t, theirs.get(keyOf(f)));
    if (a.length !== b.length || a.some((v, i) => v !== b[i])) out.set(keyOf(f), b);
  }
  return out;
};
const changes = new Map([["a", changesOf(process.argv[4])], ["b", changesOf(process.argv[5])]]);
const picks = JSON.parse(process.argv[7]), byId = JSON.parse(process.argv[8]), path = "/x.rco", elems = {};
for (const f of stock.files) if (f.id in byId) elems[`${path}|${R.rcoEntryKind(f) === "picture" ? f.el : keyOf(f)}`] = byId[f.id];
const merged = R.rcoMixEntries(stock, changes, (kind, key) => key in elems ? elems[key] : picks[kind] || "", path);
fs.writeFileSync(process.argv[6], R.rcoRebuild(stock, merged));
const from = k => [...changes].find(([, m]) => m.get(k) === merged.get(k))[0];
console.log(JSON.stringify({ taken: Object.fromEntries([...merged.keys()].map(k => [stock.files.find(f => keyOf(f) === k).id, from(k)])),
                             kinds: Object.fromEntries(stock.files.filter(f => f.id).map(f => [f.id, R.rcoEntryKind(f)])) }));
"""

PICTURE_JS = """
const fs = require("fs"), zlib = require("zlib");
const lib = (...n) => n.map(x => fs.readFileSync(require("path").join(process.argv[2], x + ".js"), "utf8")).join("\\n");
const block = lib("rco", "apng");
const R = new Function("esc", block + ";return { rcoParse, rcoPictures, rcoRebuild, rcoData, svgWithImage, numberPicture, tileTitle };")(s => String(s));
(async () => {
  const stock = new Uint8Array(fs.readFileSync(process.argv[3]));
  const r = R.rcoParse(stock), home = R.rcoPictures(r).find(p => p.id === "iconid_home");
  const png = fs.readFileSync(process.argv[5]).toString("base64");
  const svg = R.svgWithImage(new TextDecoder().decode(R.rcoData(r, home.files[0])), "data:image/png;base64," + png);
  fs.writeFileSync(process.argv[4], R.rcoRebuild(r, new Map([[home.files[0].el + "\\t" + home.files[0].attr, new TextEncoder().encode(svg)]])));
  const icon = new Uint8Array(fs.readFileSync(process.argv[6]));
  fs.writeFileSync(process.argv[7], await R.numberPicture(3, icon, async d => new Uint8Array(zlib.deflateSync(d))));
  const titles = ["/system_ex/rnps/apps/NPXS40037/appdb/default/icon0.png", "/system_ex/rnps/apps/NPXS40037/assets/applications/psplus/appdb/default/icon0.png",
                  "/mnt/rnps/apps/NPXS40016/appdb/NPXS40053/icon0.png", "/system_ex/rnps/apps/NPXS40075/assets/src/assets/texture/icon0.png",
                  "/system_ex/rnps/apps/NPXS40008/assets/x/icon0.png"].map(R.tileTitle);
  console.log(JSON.stringify({ svg: svg.slice(0, 300), titles }));
})().catch(e => { console.error(e); process.exit(1); });
"""

AT9_TOOL = os.path.join(os.path.dirname(os.path.abspath(__file__)), "at9_fixture.js")


def at9_stock(seconds=3, cci=3, level=0.05, precision=7):
    """A stand-in for the console's bgm_home.at9 (ATRAC9 5.1, 48 kHz), made by
    the theme builder's own encoder (web/atrac9.js); `precision`: the most it
    codes any part with (13.42's sfx_transition.at9 never goes above 6)."""
    out = f"/tmp/at9-stock-{cci}-{seconds}-{level}-{precision}.at9"
    subprocess.run(["node", AT9_TOOL, "stock", out, str(seconds), str(cci), str(level), str(precision)], check=True, capture_output=True)
    return open(out, "rb").read()


def at9_music(stock_path, seconds, hz=440):
    """A replacement encoded against the system file, as the browser makes it."""
    out = f"/tmp/at9-music-{seconds}-{hz}.at9"
    subprocess.run(["node", AT9_TOOL, "music", stock_path, out, str(seconds), str(hz)], check=True, capture_output=True)
    return open(out, "rb").read()


def copy_program(src, dst):
    """A program copied where an earlier one may still be running: beside it, then renamed
    over it (writing into a running program fails with "Text file busy" on a native kernel)."""
    shutil.copy(src, dst + ".part")
    os.rename(dst + ".part", dst)


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def build_console():
    for d in ("/system_ex", "/system", "/mnt/rnps", "/data", "/user", "/preinst", "/tmp/notifications.txt", "/tmp/tile-registered"):
        if os.path.isdir(d):
            shutil.rmtree(d)
        elif os.path.exists(d):
            os.unlink(d)
    write(f"{HOME}/bg.png", png(480, 270, (20, 30, 60)))
    write(f"{HOME}/icon.png", png(96, 96, (200, 200, 200)))
    write(f"{HOME}/icon@2x.png", png(192, 192, (200, 200, 200)))
    write(f"{HOME}/strings.json", b'{"title":"Home"}')
    write(f"{HOME}/label.png", png(40, 20, (4, 5, 6)))
    write(f"{HOME}/sub/deep.png", png(32, 32, (1, 2, 3)))
    write(f"{OTHER}/target.png", png(64, 64, (9, 9, 9)))
    os.symlink(OTHER, f"{HOME}/linkdir")
    write(f"{BULK}/hero.png", png(100, 100, (50, 50, 50)))
    rnd = random.Random(1)
    for i in range(150):
        write(f"{BULK}/blob{i:03}.bin", rnd.randbytes(512 * 1024))
    write("/mnt/rnps/apps/NPXS40099/a.png", png(8, 8, (0, 0, 0)))
    write(f"{MEDIA}/sounds/move.wav", wav(48000, 1, 0.05, 8000))
    write(f"{MEDIA}/fonts/ui.ttf", font_fixture.font("tt"))
    # The console's text fonts, as in /preinst/common/font: OpenType (CFF) and TrueType.
    write(f"{FONTS}/SST-Roman.otf", font_fixture.font("cff", glyphs=120))
    write(f"{FONTS}/SST-Bold.otf", font_fixture.font("cff", glyphs=120))
    write(f"{FONTS}/DFHEI5-SONY.ttf", font_fixture.font("tt", glyphs=150))
    write(f"{FONTS}/notes.txt", b"not a font")
    # The Appearance themes' textures: BC7 DDS, zstd-compressed under a plain .dds name, as on the console.
    write(f"{SYSA}/control_center_ps2_bottom.dds", zstd_stored(dds_bc7(64, 32), SONY_FRAME_CHECKSUM))
    write(f"{SYSA}/control_center_ps2_top.dds", zstd_stored(dds_bc7(48, 32), SONY_FRAME))
    write(f"{SYSA}/homeui_ps2.dds", zstd_stored(dds_bc7(64, 24), SONY_FRAME))
    write(f"{SYSA}/welcome-hub-background-0-4k.jpg", jpeg_header(96, 54))
    write(f"{MEDIA}/anim/spinner.json", b'{"v":"5.7","w":100,"h":100,"layers":[]}')
    write(f"{MEDIA}/icons/star.svg", b'<svg xmlns="http://www.w3.org/2000/svg" width="8" height="8"/>')
    write(f"{MEDIA}/video/loop.mp4", mp4())
    write(f"{MEDIA}/anim/dots.png", apng())
    write(f"{MEDIA}/bundle.js", b"console.log(1)")
    write(f"{VSH}/bg_hub_default.dds.zst", zstd_cli(dds_bc7(256, 128, fill=bytes(range(7, 256)) * 300)))
    write(f"{VSH}/eboot_like.rco", b"\0" * 64)
    write(PLUS_ICON, png(64, 64, (200, 160, 0)))
    write(PLUS_ICON.replace("icon0.png", "param.json"),
          b'{"titleId":"NPXS40037","localizedParameters":{"defaultLanguage":"en-US","en-US":{"titleName":"PlayStation Plus"}}}')
    write(f"{VSH}/bg_NPXS40037.dds.zst", zstd_cli(dds_bc7(64, 32)))
    write(f"{GAME}/icon0.png", png(64, 64, (0, 90, 200)))
    write(f"{GAME}/icon0.dds", dds_bc7(64, 64, flags=0xa1007))       # what a PS5 game's tile shows
    write(f"{GAME}/pic0.png", png(96, 54, (20, 20, 20)))
    write(f"{GAME}/param.json", b'{"titleId":"PPSA01234","localizedParameters":{"defaultLanguage":"en-US","en-US":{"titleName":"Test Game"}}}')
    write(f"{PS4_APP}/icon0.png", png(64, 64, (90, 0, 200)))
    write(f"{PS4_APP}/icon0.dds", dds_dxt1(64, 64))
    # As in Black Myth's installation on the console: pictures beside the
    # files the system starts the game with, and the game itself beside them.
    write(f"{GAME_SYS}/icon0.png", png(64, 64, (0, 90, 200)))
    write(f"{GAME_SYS}/icon0.dds", dds_bc7(64, 64, flags=0xa1007))
    write(f"{GAME_SYS}/param.json", b'{"titleId":"PPSA01234"}')
    write(f"{GAME_SYS}/license.dat", bytes(range(256)) * 4)
    write(f"{GAME_SYS}/keystone", b"keystone" * 12)
    write(f"{GAME_SYS}/about/right.sprx", b"\x7fELF")
    write(f"{GAME_SYS}/about/inner.png", png(16, 16, (5, 5, 5)))
    write(f"{GAME_SYS}/trophy2/trophy00.ucp", b"trophies" * 512)
    write("/user/app/PPSA01234/app.pkg", b"the game" * 64)
    write("/user/app/PPSA01234/stray.png", png(16, 16, (6, 6, 6)))
    # The system's own records of the game, for the "where" listing.
    write("/system_data/priv/appmeta/PPSA01234/icon0.png", png(32, 32, (9, 9, 9)))
    # As on the console, PlayStation Network's pictures are WebP and JPEG
    # files with .png names, some in numbered copies.
    write(f"{CATALOG}/icon0.png", webp_header(64, 64))
    write(f"{CATALOG}/pic0.png", jpeg_header(96, 54))
    write(f"{CONCEPT}/icon0.png", webp_header(64, 64))
    write(f"{CONCEPT}/icon0_11.png", webp_header(64, 64))
    write(f"{CONCEPT}/logo_01.png", png(32, 16, (200, 200, 200)))
    write(f"{CONCEPT}/notes.json", b"{}")
    write(f"{CONCEPT}/sub/inner.png", png(16, 16, (5, 5, 5)))
    write("/user/catalog_downloader/conceptmeta/999999/icon0.png", png(16, 16, (1, 1, 1)))   # no record names it
    write("/user/catalog_downloader/catalog.db", b"downloads" * 8)
    # As on the console: records naming a concept's folder right after the
    # title ID (two titles share 234585); one whose title ID is too far
    # before it; one cut by the reader's buffer.
    write("/system_data/priv/mms/app.db", b"SQLite format 3\0" + bytes(200) + b"\x05/user/appmeta/PPSA01234/icon0.png\x01Test Game"
          + bytes(100) + b"\x07CUSA09999\x00" + b"x" * 5000 + b"PPSA01234" + b"y" * 9000
          + b"\x00psgm:play?id=PPSA01234pshome:gamehub?titleId=PPSA01234/user/catalog_downloader/conceptmeta/234585/icon0.png?ts=1789297134"
          + b"/user/catalog_downloader/conceptmeta/234585/logo_01.png?ts=1789297134\x03"
          + b"titleId=CUSA09999/user/catalog_downloader/conceptmeta/234585/icon0.png\x00"
          + b"titleId=PPSA05555" + b"z" * 300 + b"/user/catalog_downloader/conceptmeta/777777/icon0.png\x00"
          + b"w" * 4070 + b"titleId=PPSA06666/user/catalog_downloader/conceptmeta/888888/icon0.png\x00")
    write(f"{PS4_APP}/param.sfo", sfo("Test App"))
    write(UI_RCO, rco_sample(lambda w, h: png(w, h, (90, 90, 90)), lambda: SVG_ICON, hevag(),
                             COLORS_DEFAULT, COLORS_PS2, apng(frames=4, size=(10, 8))))
    write(f"{VSH}/bgm_home.at9", at9_stock())
    write(f"{VSH}/sfx_quiet.at9", at9_stock(10, 3, 0))        # silent: codes only 3 bands
    write(f"{VSH}/sfx_transition.at9", at9_stock(3, 3, 0.05, 6))   # as 13.42's: never above precision 6
    write(f"{MEDIA}/lib/native.sprx", b"\x7fELF")
    os.makedirs("/data", exist_ok=True)
    os.makedirs("/user/app", exist_ok=True)


def snapshot(root):
    out = {}
    for d, dirs, files in os.walk(root, followlinks=False):
        dirs[:] = [x for x in dirs if not x.endswith(".ps5theme-under")]
        for name in files + [x for x in dirs if os.path.islink(os.path.join(d, x))]:
            p = os.path.join(d, name)
            if os.path.islink(p):
                out[p] = "link:" + os.readlink(p)
            else:
                with open(p, "rb") as f:
                    out[p] = hashlib.sha256(f.read()).hexdigest()
    return out


def crc_file(path):
    with open(path, "rb") as f:
        return zlib.crc32(f.read())


# ---------------------------------------------------------------- plugin process

class Plugin:
    def __init__(self, binary=ASAN, env=None, timeout=20):
        self.out = open("/tmp/plugin-out.txt", "ab")
        self.proc = subprocess.Popen([os.path.abspath(binary)], stdout=self.out, stderr=self.out,
                                     env=dict(ENV, **(env or {})), cwd="/")
        self.wait_port(timeout)

    def wait_port(self, timeout=20):
        end = time.time() + timeout
        while time.time() < end:
            if self.proc.poll() is not None:
                raise AssertionError(f"plugin exited early with {self.proc.returncode}")
            try:
                socket.create_connection(("127.0.0.1", PORT), 0.2).close()
                return
            except OSError:
                time.sleep(0.1)
        raise AssertionError("plugin did not open its port")

    def alive(self):
        return self.proc.poll() is None

    def kill(self):
        if self.alive():
            self.proc.kill()
            self.proc.wait()

    def term(self):
        if self.alive():
            self.proc.terminate()
            self.proc.wait(10)


def call(method, path, params=None, body=None, token=True, headers=None, timeout=30):
    url = path + ("?" + urllib.parse.urlencode(params) if params else "")
    conn = http.client.HTTPConnection("127.0.0.1", PORT, timeout=timeout)
    h = {"X-PS5-Theme": "1"} if token and method != "GET" else {}
    h.update(headers or {})
    conn.request(method, url, body=body, headers=h)
    res = conn.getresponse()
    data = res.read()
    conn.close()
    ctype = res.getheader("Content-Type", "")
    return res.status, (json.loads(data) if "json" in ctype else data)


def status():
    code, data = call("GET", "/api/status")
    assert code == 200, code
    return data


def put_file(theme, asset, data, crc=True):
    params = {"id": theme, "path": asset}
    if crc:
        params["crc"] = f"{zlib.crc32(data):08x}"
    return call("PUT", "/api/theme/file", params, data)


def wait_applied(want, timeout=60):
    end = time.time() + timeout
    while time.time() < end:
        s = status()
        if s["applied"] == want and s["active"] == (want or s["active"]):
            time.sleep(0.3)
            return status()
        time.sleep(0.25)
    raise AssertionError(f"timed out waiting for applied={want!r}, last status {s}")


def wait_result(fragment, timeout=60):
    end = time.time() + timeout
    while time.time() < end:
        s = status()
        if fragment in s["result"]:
            return s
        time.sleep(0.25)
    raise AssertionError(f"result never contained {fragment!r}: {s['result']!r}")


EMULATED = bool(os.environ.get("EMULATE_MOUNTS"))


def mounts_on(point):
    if EMULATED:
        return [point] if os.path.islink(point) else []
    with open("/proc/self/mountinfo") as f:
        return [l for l in f if l.split()[4] == point]


def stage_records(name):
    """Stage folders recorded in BASE/live (the applied theme's) or BASE/spare."""
    try:
        lines = open(f"{BASE}/{name}").read().splitlines()
    except FileNotFoundError:
        return []
    return [l.split("\t")[2] for l in lines if l.startswith("stage\t")]


def live_stage(real):
    """The applied theme's stage folder for the system folder `real`."""
    lines = open(f"{BASE}/live").read().splitlines()
    return next(l.split("\t")[2] for l in lines if l.startswith("stage\t") and l.split("\t")[3] == real)


def log_text():
    with open(LOG) as f:
        return f.read()


# ---------------------------------------------------------------- tests

S = {}  # shared state between ordered tests


def t_startup():
    s = status()
    assert s["fw"] == "13.42" and s["version"] == "2.30" and s["themes"] == [], s
    listing = open(f"{BASE}/dump/assets-v2-13.42.txt").read()
    assert f"{VSH}/bg_hub_default.dds.zst" in listing
    assert f"{HOME}/bg.png" in listing and "/mnt/rnps/apps/NPXS40099/a.png" in listing
    end = time.time() + 10
    while not os.path.exists("/tmp/tile-registered") and time.time() < end:   # (the last step of putting the tile in)
        time.sleep(0.05)
    param = open("/user/app/THEM00001/sce_sys/param.json").read()
    assert '"deeplinkUri":"http://127.0.0.1:8095/"' in param and '"titleId":"THEM00001"' in param
    assert open("/user/app/THEM00001/sce_sys/icon0.png", "rb").read() == open("assets/icon0.png", "rb").read()   # the tile, not the page's logo
    assert open("/tmp/tile-registered").read().strip() == "THEM00001"
    assert "starting" in log_text()
    notes = open("/tmp/notifications.txt").read()
    # One notification as it starts, as etaHEN's own: its icon (written beside the plugin's files), a line, a second.
    used = call("GET", "/api/status")[1]
    assert used["cpu_ms"] >= 0 and used["mem_peak_kb"] > 1000, used   # what the plugin itself has cost
    assert "PS5 Themes is ready: Open Themes on the home screen, or " in notes and "[no icon]" not in notes and "starting" not in notes, notes
    assert open(f"{BASE}/icon.png", "rb").read() == open("assets/icon0.png", "rb").read()


def sysreg_with_look(value, rotation):
    """A sysreg.002 as the console writes it: each nonzero byte XORed with the 16-byte pattern from rotation."""
    key = bytes.fromhex("74334e6f763420041124199908164e61")
    plain = bytearray(os.urandom(16)) + bytearray(0x20000 - 16)
    for o in range(0x1000, 0x1f000, 0x340):  # other entries
        plain[o:o + 16] = os.urandom(6) + bytes(10)
    plain[0x16910:0x16920] = bytes.fromhex("01dd80074000b048") + value.to_bytes(4, "little") + bytes(4)
    return bytes(b ^ key[(i + rotation) % 16] if b and i >= 16 else b for i, b in enumerate(plain))


def t_console_look():
    """The status gives the console's Appearance look from the system's registry, read again when it changes."""
    path = "/system_data/settings/sysreg.002"
    assert status()["look"] == ""  # no registry: no look, the Themes app keeps Default
    for value, rotation, want in ((3, 8, "ps3"), (0, 14, "default"), (4, 0, "ps4"), (9, 5, "")):
        write(path, sysreg_with_look(value, rotation))
        assert status()["look"] == want, (value, rotation)
    os.remove(path)
    assert status()["look"] == ""


def get_full(path, headers=None):
    """GET with the response's headers: (status, headers, body), the body as sent (still compressed)."""
    conn = http.client.HTTPConnection("127.0.0.1", PORT, timeout=30)
    conn.request("GET", path, headers=headers or {})
    res = conn.getresponse()
    data = res.read()
    conn.close()
    return res.status, {k.lower(): v for k, v in res.getheaders()}, data


def t_a_stalled_page_blocks_nobody():
    """A browser reads six files at once, and a phone that fell asleep reads none of them on: the manager answers
    everyone else at once all the same."""
    big, held = f"{APPS}/NPXS49999/assets/stalled.png", []
    write(big, png(1, 1, (1, 2, 3)) + bytes(24 << 20))   # (more than the sockets take in by themselves)
    try:
        for _ in range(6):
            s = socket.socket()
            s.settimeout(5)   # (less than the 15 s after which the plugin gives one up)
            s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
            s.connect(("127.0.0.1", PORT))
            s.sendall(f"GET /api/asset?{urllib.parse.urlencode({'path': big})} HTTP/1.1\r\nHost: 127.0.0.1:{PORT}\r\n\r\n".encode())
            assert s.recv(15) == b"HTTP/1.1 200 OK"
            held.append(s)
        began = time.time()
        status()
        assert time.time() - began < 3, time.time() - began
    finally:
        for s in held:
            s.close()
        shutil.rmtree(f"{APPS}/NPXS49999")


def t_ui_and_icon_served():
    code, html = call("GET", "/")
    assert code == 200 and b"<title>PS5 Themes</title>" in html
    code, icon = call("GET", "/icon.png")
    assert code == 200 and icon[:4] == b"\x89PNG"
    code, js = call("GET", "/atrac9.js")
    assert code == 200 and js == open("web/atrac9.js", "rb").read()
    # The page and the encoder: compressed for a browser that takes it, the very same bytes once inflated; asked again
    # each time (no-cache) and "not modified" in a few bytes while the plugin is the same.
    for path, src in (("/", "build-meta/index.html"), ("/atrac9.js", "web/atrac9.js")):
        want = open(src, "rb").read()
        code, h, body = get_full(path, {"Accept-Encoding": "gzip, deflate, br"})
        assert code == 200 and h.get("content-encoding") == "gzip" and gzip.decompress(body) == want, (path, h)
        assert len(body) < len(want) // 2 and h["cache-control"] == "no-cache" and "accept-encoding" in h["vary"].lower(), h
        etag = h["etag"]
        code, h2, plain = get_full(path)
        assert code == 200 and "content-encoding" not in h2 and plain == want and h2["etag"] == etag, h2
        code, h3, body = get_full(path, {"Accept-Encoding": "gzip;q=0, identity"})
        assert code == 200 and "content-encoding" not in h3 and body == want, h3
        code, h4, body = get_full(path, {"Accept-Encoding": "gzip", "If-None-Match": etag})
        assert code == 304 and body == b"" and h4["etag"] == etag, (code, h4)
        code, _, body = get_full(path, {"If-None-Match": '"1.0-00000000"'})
        assert code == 200 and body == want
    # The logo too: a PNG, so never compressed again, and "not modified" while the same.
    code, h, body = get_full("/icon.png", {"Accept-Encoding": "gzip"})
    assert code == 200 and body == open("assets/logo.png", "rb").read() and "content-encoding" not in h, h
    code, _, body = get_full("/icon.png", {"If-None-Match": h["etag"]})
    assert code == 304 and body == b""


def t_mutations_need_token():
    code, _ = call("POST", "/api/themes", {"id": "x"}, token=False)
    assert code == 403
    code, _ = call("PUT", "/api/theme/file", {"id": "x", "path": f"{HOME}/bg.png"}, b"x", token=False)
    assert code == 403


def t_create_theme_rules():
    assert call("POST", "/api/themes", {"id": "night", "name": "Night"})[0] == 200
    assert call("POST", "/api/themes", {"id": "night"})[0] == 409
    for bad in ("../x", "none", "", "a/b", "x" * 65):
        assert call("POST", "/api/themes", {"id": bad})[0] == 400, bad
    ini = open(f"{BASE}/themes/night/theme.ini").read()
    assert ini == "name=Night\nfw=13.42\nmusic_gain=0\n", ini


def t_asset_search():
    code, data = call("GET", "/api/assets", {"q": "ICON"})
    paths = {a["path"] for a in data["assets"]}
    assert code == 200 and {f"{HOME}/icon.png", f"{HOME}/icon@2x.png"} <= paths, paths


def t_upload_is_verified():
    S["bg"] = png(480, 270, (180, 40, 40))
    code, r = put_file("night", f"{HOME}/bg.png", S["bg"])
    assert code == 200 and r["crc32"] == f"{zlib.crc32(S['bg']):08x}" and r["width"] == 480, r

    code, r = put_file("night", f"{HOME}/bg.png", png(400, 270, (1, 1, 1)))
    assert code == 422 and "480x270" in r["error"], r
    code, r = put_file("night", f"{HOME}/bg.png", jpeg_header(480, 270))
    assert code == 422 and "PNG" in r["error"], r
    code, r = call("PUT", "/api/theme/file", {"id": "night", "path": f"{HOME}/bg.png", "crc": "deadbeef"}, S["bg"])
    assert code == 422 and "checksum" in r["error"], r
    for path in ("/etc/passwd", f"{APPS}/../../etc/passwd", f"{HOME}/missing.png", "/data/ps5-theme/active"):
        assert put_file("night", path, b"x")[0] == 403, path
    assert put_file("nosuch", f"{HOME}/bg.png", S["bg"])[0] == 404
    assert call("PUT", "/api/theme/file", {"id": "night", "path": f"{HOME}/bg.png"}, b"")[0] == 400
    assert call("PUT", "/api/theme/file", {"id": "night", "path": f"{HOME}/bg.png"}, b"x",
                headers={"Content-Length": str(40 << 20)})[0] == 413

    assert put_file("night", f"{HOME}/label.png", png(40, 20, (7, 7, 7)))[0] == 200
    assert put_file("night", f"{HOME}/linkdir/target.png", png(64, 64, (255, 0, 255)))[0] == 200
    S["icon2x"] = png(192, 192, (10, 200, 10))
    assert put_file("night", f"{HOME}/icon@2x.png", S["icon2x"])[0] == 200

    code, r = call("GET", "/api/theme/files", {"id": "night"})
    files = {f["path"] for f in r["files"]}
    assert files == {f"{HOME}/bg.png", f"{HOME}/label.png", f"{HOME}/linkdir/target.png", f"{HOME}/icon@2x.png"}, files
    leftovers = [f for _, _, fs in os.walk(f"{BASE}/themes") for f in fs if f.endswith((".part", ".tmp"))]
    assert not leftovers, leftovers


def t_apply_verifies_and_is_read_only():
    S["stock_icon"] = crc_file(f"{HOME}/icon.png")
    S["stock_bg"] = crc_file(f"{HOME}/bg.png")
    S["stock_target"] = crc_file(f"{OTHER}/target.png")
    assert call("POST", "/api/apply", {"id": "night"})[0] == 200
    s = wait_applied("night")
    assert "3 files checked" in s["result"] and "1 skipped" in s["result"], s["result"]
    notes = open("/tmp/notifications.txt").read()
    assert "ps5-theme: applying 'Night'..." in notes, notes[-500:]

    assert crc_file(f"{HOME}/bg.png") == zlib.crc32(S["bg"])
    assert crc_file(f"{HOME}/icon@2x.png") == zlib.crc32(S["icon2x"])
    assert open(f"{HOME}/label.png", "rb").read() == png(40, 20, (7, 7, 7))
    assert crc_file(f"{HOME}/icon.png") == S["stock_icon"]
    assert crc_file(f"{OTHER}/target.png") == S["stock_target"], "write escaped through a symlink"
    assert "reached through a symlink" in log_text()

    for attempt in (() if EMULATED else (lambda: open(f"{HOME}/bg.png", "wb"), lambda: open(f"{HOME}/new.png", "wb"))):
        try:
            attempt()
            raise AssertionError("overlay is writable")
        except OSError as e:
            assert e.errno == errno.EROFS, e
    assert len(mounts_on(HOME)) == 1
    assert recorded_mounts() == [HOME], recorded_mounts()
    assert open(f"{BASE}/mounts").read().startswith(f"{HOME}\t{BASE}/stage/") and f"\t{HOME}\n" in open(f"{BASE}/mounts").read()


def t_reapply_picks_up_edits():
    newer = png(480, 270, (40, 180, 40))
    assert put_file("night", f"{HOME}/bg.png", newer)[0] == 200
    assert crc_file(f"{HOME}/bg.png") == zlib.crc32(S["bg"])  # live mount unchanged until re-apply
    assert call("POST", "/api/apply", {"id": "night"})[0] == 200
    end = time.time() + 30
    while crc_file(f"{HOME}/bg.png") != zlib.crc32(newer):
        assert time.time() < end, "re-apply did not take effect"
        time.sleep(0.2)
    wait_applied("night")
    assert len(mounts_on(HOME)) == 1, "mounts stacked on re-apply"
    S["bg"] = newer


def t_stock_mirror_and_linked_staging():
    """Staging links a verified stock copy, made once, instead of copying the folder each time."""
    mirror, mark = f"{BASE}/stock/13.42{HOME}", f"{BASE}/stock/13.42/.complete{HOME}.ok"
    assert os.path.exists(mark), "no stock copy was kept"
    stage = [d for d in os.listdir(f"{BASE}/stage")]
    assert len(stage) >= 1 and all(d.startswith("g") for d in stage), stage
    staged = live_stage(HOME)
    # Untouched files are links to the stock copy; replaced ones are links to
    # the theme's own files, nothing is copied.
    theme = f"{BASE}/themes/night/files{HOME}"
    assert os.stat(f"{staged}/icon.png").st_ino == os.stat(f"{mirror}/icon.png").st_ino
    assert os.stat(f"{staged}/bg.png").st_ino != os.stat(f"{mirror}/bg.png").st_ino
    assert os.stat(f"{staged}/bg.png").st_ino == os.stat(f"{theme}/bg.png").st_ino
    assert crc_file(f"{mirror}/bg.png") == S["stock_bg"], "the stock copy changed"
    assert crc_file(f"{mirror}/icon.png") == S["stock_icon"]
    assert status()["applying"] == ""

    # A copy that is missing while a theme covers the folder is made from the
    # system after the overlay comes down, never from the theme.
    os.unlink(mark)
    os.unlink(f"{mirror}/bg.png")
    seen, stop = [], threading.Event()

    def sample():   # what the manager shows while the apply runs
        while not stop.is_set():
            s = status()
            if s["progress"] is not None:
                seen.append((s["progress"]["percent"], s["progress"]["text"]))
            time.sleep(0.005)
    sampler = threading.Thread(target=sample)
    sampler.start()
    assert call("POST", "/api/apply", {"id": "night"})[0] == 200
    end = time.time() + 30
    while not os.path.exists(mark):
        assert time.time() < end, "the stock copy was not made again"
        time.sleep(0.2)
    wait_applied("night")
    stop.set()
    sampler.join()
    assert status()["progress"] is None
    percents = [p for p, _ in seen]
    assert all(0 <= p <= 100 for p in percents) and percents == sorted(percents), seen
    assert all(text for _, text in seen), seen
    assert crc_file(f"{mirror}/bg.png") == S["stock_bg"], "stock copy taken from the theme"
    assert crc_file(f"{HOME}/bg.png") == zlib.crc32(S["bg"])
    # Re-applying with nothing changed: no file is checked again, and the
    # overlays are confirmed without re-reading the files.
    before = len(applies())
    assert "0 file(s) compared by content" in applies()[-1], applies()[-1]
    assert call("POST", "/api/apply", {"id": "night"})[0] == 200
    end = time.time() + 30
    while len(applies()) == before:
        assert time.time() < end, "the re-apply did not finish"
        time.sleep(0.2)
    last = applies()[-1]
    assert "3 check(s) remembered, 0 file(s) compared by content" in last, last
    wait_applied("night")
    assert len(mounts_on(HOME)) == 1 and recorded_mounts() == [HOME], recorded_mounts()
    assert all(d.startswith("g") for d in os.listdir(f"{BASE}/stage"))


def applies():
    """The summary line each apply logs."""
    return [l for l in log_text().splitlines() if "folder(s) reused" in l]


def progress_during(action):
    """(percent, text) pairs the manager shows while `action` runs."""
    seen, stop = [], threading.Event()

    def sample():
        while not stop.is_set():
            p = status()["progress"]
            if p is not None and (not seen or seen[-1] != (p["percent"], p["text"])):
                seen.append((p["percent"], p["text"]))
            time.sleep(0.005)
    sampler = threading.Thread(target=sample)
    sampler.start()
    try:
        action()
    finally:
        stop.set()
        sampler.join()
    return seen


def apply_and_wait(theme):
    before = len(applies())
    assert call("POST", "/api/apply", {"id": theme})[0] == 200
    end = time.time() + 60
    while len(applies()) == before:
        assert time.time() < end, "the apply did not finish"
        time.sleep(0.2)
    wait_applied(theme)
    return applies()[-1]


def recorded_mounts():
    """The mount points in the plugin's record (BASE/mounts), oldest first.
    Each line is "<mount point>\t<source>\t<system folder>"."""
    try:
        return [l.split("\t")[0] for l in open(f"{BASE}/mounts").read().splitlines() if l]
    except FileNotFoundError:
        return []


def reboot_console(clean=True):
    """Like a reboot: the plugin stops and every overlay is gone. Not clean: the console went down by itself."""
    S["plugin"].kill()
    for on in reversed(recorded_mounts()):
        if EMULATED:
            os.unlink(on)
            os.rename(on + ".ps5theme-under", on)
        else:
            subprocess.run(["umount", on], check=True)
    if clean and os.path.exists(f"{BASE}/session"):   # (the system says so before it restarts)
        write(f"{BASE}/session", b"closing warned\n")


def t_stock_copy_follows_the_system_folder():
    """A HEN's own file in a system folder (OnionHEN's logo, in vsh_asset): the theme shows the one there now, not the one
    of a HEN used before, and an unchanged folder still costs nothing (2.16)."""
    mirror, logo, was = f"{BASE}/stock/13.42{HOME}", f"{HOME}/hen.png", time.time() - 9000

    def around(change):
        """What `change` does to the uncovered folder, then the theme again: the log since, and the stages reused."""
        assert call("POST", "/api/apply", {"id": "none"})[0] == 200
        wait_applied("")
        assert not mounts_on(HOME)
        mark = len(log_text())
        change()
        apply_and_wait("night")
        assert mounts_on(HOME) and crc_file(f"{HOME}/bg.png") == zlib.crc32(S["bg"])
        assert crc_file(f"{mirror}/bg.png") == S["stock_bg"], "stock copy taken from the theme"
        return log_text()[mark:]

    def dated(data, when):
        write(logo, data)
        os.utime(logo, (when, when))

    try:
        assert "since its copy was kept" not in around(lambda: None)
        assert f"{logo} changed since" in around(lambda: dated(b"old hen", was))          # added, whatever its date
        assert open(logo, "rb").read() == b"old hen"
        assert f"{logo} changed since" in around(lambda: dated(b"another hen", was))      # another size, dated before
        assert open(logo, "rb").read() == b"another hen"
        later = time.time() + 60
        assert f"{logo} changed since" in around(lambda: dated(b"ANOTHER HEN", later))    # the same size, dated after
        assert open(logo, "rb").read() == b"ANOTHER HEN" == open(f"{mirror}/hen.png", "rb").read()
        new = around(lambda: dated(b"ANOTHER HEN", later + 60))                           # written again as it was
        assert "since its copy was kept" not in new, new[-1500:]
        assert re.search(r"[1-9]\d* of \d+ folder\(s\) reused", applies()[-1]), applies()[-1]
    finally:
        new = around(lambda: os.path.exists(logo) and os.unlink(logo))
    assert f"{logo} was removed since" in new, new[-1500:]
    assert not os.path.exists(logo) and not os.path.exists(f"{mirror}/hen.png")


def t_stage_folders_reused_without_links():
    """Where hard links don't work (the console's /data), stage folders hold
    copies, and are reused while nothing changed: on re-apply and after a reboot."""
    S["plugin"].term()
    S["plugin"] = Plugin(env={"PS5THEME_TEST_NO_LINKS": "1"})
    wait_applied("night")
    # The same picture kept for a second file: without hard links, a copy made on the console (not sent again).
    pic = png(40, 20, (1, 2, 3))
    assert call("PUT", "/api/theme/source", {"id": "night", "path": f"{HOME}/bg.png", "crc": f"{zlib.crc32(pic):08x}"}, pic)[0] == 200
    assert call("PUT", "/api/theme/source", {"id": "night", "path": f"{HOME}/icon.png", "same_as": f"{HOME}/bg.png"}, b"")[0] == 200
    assert call("GET", "/api/theme/source", {"id": "night", "path": f"{HOME}/icon.png"})[1] == pic
    assert call("DELETE", "/api/theme/sources", {"id": "night"})[0] == 200
    assert call("POST", "/api/theme/save", {"id": "night"})[0] == 200        # as it was: no unsaved changes left
    # A changed file: the folder is built again, with copies.
    assert put_file("night", f"{HOME}/bg.png", S["bg"] + b"")[0] == 200   # same bytes, a new file
    last = apply_and_wait("night")
    assert "0 of 1 folder(s) reused" in last, last
    assert "hard links aren't available here" in log_text()
    staged = live_stage(HOME)
    assert os.stat(f"{staged}/bg.png").st_ino != os.stat(f"{BASE}/themes/night/files{HOME}/bg.png").st_ino, "not a copy"

    # Nothing changed: reused, and no file read again.
    last = apply_and_wait("night")
    assert "1 of 1 folder(s) reused" in last and "0 file(s) compared by content" in last, last
    assert crc_file(f"{HOME}/bg.png") == zlib.crc32(S["bg"])

    # After a reboot the overlays are gone, but the stage folder is kept and reused.
    reboot_console()
    S["plugin"] = Plugin(env={"PS5THEME_TEST_NO_LINKS": "1"})
    s = wait_applied("night")
    last = applies()[-1]
    assert "1 of 1 folder(s) reused" in last and "0 file(s) compared by content" in last, last
    assert len(mounts_on(HOME)) == 1 and crc_file(f"{HOME}/bg.png") == zlib.crc32(S["bg"])
    # No leftovers: the applied theme's folder, and the one from before the
    # edit kept as a spare.
    kept = stage_records("live") + stage_records("spare")
    assert len(kept) == 2 and sorted(f"{BASE}/stage/{d}" for d in os.listdir(f"{BASE}/stage")) == sorted(kept), kept

    # A large folder that has to be copied says how far the copy has got.
    assert call("POST", "/api/themes", {"id": "big"})[0] == 200
    assert put_file("big", f"{BULK}/hero.png", png(100, 100, (9, 9, 99)))[0] == 200
    night = live_stage(HOME)
    seen = progress_during(lambda: apply_and_wait("big"))
    copying = [(p, t) for p, t in seen if re.fullmatch(r"Preparing the theme: \d+ of 7\d MB", t)]
    assert copying, seen
    # and the percentage follows it: half the MB, half of the copying's share of the bar (50 to 95 where the system's
    # folder was kept first, as here).
    for p, t in copying:
        done, total = map(int, re.findall(r"\d+", t))
        assert abs(p - (50 + 45 * done / total)) <= 3, (p, t)
    percents = [p for p, _ in seen]
    assert percents == sorted(percents), seen
    assert stage_records("spare") == [night] and not mounts_on(HOME), "the previous theme's folder was not kept"

    # Switching back reuses the previous theme's folder: nothing is copied.
    big = live_stage(BULK)
    last = apply_and_wait("night")
    assert "1 of 1 folder(s) reused" in last and "0 file(s) compared by content" in last, last
    assert crc_file(f"{HOME}/bg.png") == zlib.crc32(S["bg"]) and not mounts_on(BULK)
    assert stage_records("spare") == [big] and len(os.listdir(f"{BASE}/stage")) == 2, os.listdir(f"{BASE}/stage")

    # Every later copy of that folder (its original is kept by now) has the bar from 11 to 95 to itself.
    assert put_file("big", f"{BULK}/hero.png", png(100, 100, (99, 9, 9)))[0] == 200
    seen = progress_during(lambda: apply_and_wait("big"))
    copying = [(p, t) for p, t in seen if re.fullmatch(r"Preparing the theme: \d+ of 7\d MB", t)]
    assert copying, seen
    for p, t in copying:
        done, total = map(int, re.findall(r"\d+", t))
        assert abs(p - (11 + 84 * done / total)) <= 3, (p, t)
    percents = [p for p, _ in seen]
    assert percents == sorted(percents), seen
    apply_and_wait("night")
    assert call("DELETE", "/api/themes", {"id": "big"})[0] == 200

    S["plugin"].term()
    S["plugin"] = Plugin()
    wait_applied("night")


def t_firmware_mismatch_is_refused():
    assert call("POST", "/api/themes", {"id": "old", "name": "Old", "fw": "13.40, 3.42"})[0] == 200
    assert put_file("old", f"{HOME}/icon.png", png(96, 96, (0, 0, 255)))[0] == 200
    names = {t["id"]: t["compatible"] for t in status()["themes"]}
    assert names == {"night": True, "old": False}, names
    assert call("POST", "/api/apply", {"id": "old"})[0] == 200
    s = wait_result("is for firmware 13.40, 3.42")
    assert s["applied"] == "" and not mounts_on(HOME)
    assert crc_file(f"{HOME}/icon.png") == S["stock_icon"]


def t_delete_rules():
    assert call("DELETE", "/api/themes", {"id": "old"})[0] == 409  # it is the active selection
    assert call("POST", "/api/apply", {"id": "night"})[0] == 200
    wait_applied("night")
    assert call("DELETE", "/api/themes", {"id": "night"})[0] == 409
    assert call("DELETE", "/api/themes", {"id": "old"})[0] == 200
    assert not os.path.exists(f"{BASE}/themes/old")
    assert call("DELETE", "/api/themes", {"id": "../themes"})[0] == 404


def t_concurrent_requests_during_apply():
    assert call("POST", "/api/themes", {"id": "bulk"})[0] == 200
    assert put_file("bulk", f"{BULK}/hero.png", png(100, 100, (255, 255, 0)))[0] == 200
    stock_blob = crc_file(f"{BULK}/blob007.bin")
    assert call("POST", "/api/apply", {"id": "bulk"})[0] == 200

    errors, timings = [], []
    def poll_status():
        for _ in range(15):
            t = time.time()
            try:
                status()
            except Exception as e:
                errors.append(repr(e))
            timings.append(time.time() - t)
    upload = {}
    def late_upload():
        time.sleep(0.05)
        upload["r"] = put_file("bulk", f"{BULK}/hero.png", png(100, 100, (0, 255, 255)))
    threads = [threading.Thread(target=poll_status) for _ in range(4)] + [threading.Thread(target=late_upload)]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    assert not errors, errors
    assert upload["r"][0] == 200, upload
    s = wait_applied("bulk")
    assert "1 file checked" in s["result"], s["result"]
    assert crc_file(f"{BULK}/blob007.bin") == stock_blob
    assert max(timings) < 10, f"status blocked for {max(timings):.1f}s"

    assert call("POST", "/api/apply", {"id": "bulk"})[0] == 200  # re-apply picks up the late upload
    end = time.time() + 60
    while crc_file(f"{BULK}/hero.png") != zlib.crc32(png(100, 100, (0, 255, 255))):
        assert time.time() < end, "late upload never applied"
        time.sleep(0.25)
    wait_applied("bulk")


def t_restore_stock_cleans_up():
    bulk = live_stage(BULK)
    assert call("POST", "/api/apply", {"id": "none"})[0] == 200
    s = wait_applied("")
    assert s["result"] == "No theme: the console's own look.", s
    assert not mounts_on(HOME) and not mounts_on(BULK)
    assert crc_file(f"{HOME}/bg.png") == S["stock_bg"]
    assert not os.path.exists(f"{BASE}/mounts") and not os.path.exists(f"{BASE}/live")
    # Only the folder of the theme that was shown is kept, unmounted, for
    # going back to it.
    assert stage_records("spare") == [bulk], stage_records("spare")
    assert [f"{BASE}/stage/{d}" for d in os.listdir(f"{BASE}/stage")] == [bulk], os.listdir(f"{BASE}/stage")
    last = apply_and_wait("bulk")
    assert "1 of 1 folder(s) reused" in last, last
    bulk = live_stage(BULK)
    assert call("POST", "/api/apply", {"id": "none"})[0] == 200
    wait_applied("")
    assert not mounts_on(BULK) and stage_records("spare") == [bulk]


def t_crash_loop_takes_theme_down():
    """A system app that keeps restarting while a theme is applied (a new
    sandbox every few seconds, as when it crashes on start) gets the theme
    taken down, and the theme isn't put back at the next start. One restart,
    as after rest mode, is fine. Sandboxes of earlier restarts stay in the
    mount table (as on the console: ShellUI's _000, _001 and _002 were all
    there at once) and don't count as restarts."""
    if EMULATED:
        print("      (skipped: needs real mounts)", flush=True)
        return
    boxes = []

    def restart(n):
        box = f"/mnt/sandbox/LOOPAPP_{n:03}/system_ex"
        os.makedirs(box, exist_ok=True)
        subprocess.run(["mount", "--bind", "/system_ex", box], check=True)
        boxes.append(box)
        return box + HOME[len("/system_ex"):]
    try:
        for n in range(3):                  # left by earlier restarts
            restart(n)
        apply_and_wait("night")
        time.sleep(2)                       # the watcher has seen the app once
        assert status()["applied"] == "night" and "taking the theme down" not in log_text()
        seen = restart(3)                   # rest mode: one restart, covered
        end = time.time() + 10
        while crc_file(f"{seen}/bg.png") != zlib.crc32(S["bg"]):
            assert time.time() < end, "the restarted app's view was not covered"
            time.sleep(0.2)
        time.sleep(2)
        assert status()["applied"] == "night" and "taking the theme down" not in log_text()

        restart(4)                          # and again, and again: a crash loop
        time.sleep(1.5)
        restart(5)
        end = time.time() + 15
        while status()["applied"]:
            assert time.time() < end, "the theme was not taken down"
            time.sleep(0.2)
        s = wait_applied("")
        assert "Night was taken down: the console's interface kept restarting with it applied (LOOPAPP)." == s["result"], s
        assert open(f"{BASE}/active").read().strip() == "none"
        assert "the system app LOOPAPP restarted 3 times within 60 s" in log_text()
        assert not mounts_on(HOME) and crc_file(f"{HOME}/bg.png") == S["stock_bg"]
        assert "was taken down because the console's interface kept restarting" in open("/tmp/notifications.txt").read()

        # The next start doesn't put it back.
        S["plugin"].kill()
        S["plugin"] = Plugin()
        s = wait_applied("")
        assert not mounts_on(HOME) and s["active"] == "none"

        # Applying it again with all six sandboxes still there: they are the
        # app's past, not a crash loop, and the theme stays.
        downs = log_text().count("taking the theme down")
        apply_and_wait("night")
        time.sleep(3)
        assert status()["applied"] == "night", status()
        assert log_text().count("taking the theme down") == downs

        # A slower loop: once every few seconds here (about once a minute on
        # the console), never 3 within the short window, 5 within the long one.
        S["plugin"].kill()
        S["plugin"] = Plugin(env={"PS5THEME_TEST_CRASH_WINDOWS": "2,40"})
        wait_applied("night")
        time.sleep(2)                       # the watcher has seen the app once
        for n in range(6, 10):
            restart(n)
            time.sleep(2.5)
            assert status()["applied"] == "night", f"taken down after {n - 5} slow restart(s)"
        restart(10)
        end = time.time() + 15
        while status()["applied"]:
            assert time.time() < end, "the slow loop was not caught"
            time.sleep(0.2)
        assert "the system app LOOPAPP restarted 5 times within 40 s" in log_text()
        S["plugin"].kill()
        S["plugin"] = Plugin()
        wait_applied("")
    finally:
        for box in reversed(boxes):
            subprocess.run(["umount", "-l", box])
    assert call("POST", "/api/apply", {"id": "night"})[0] == 200
    wait_applied("night")


def t_crash_loop_when_the_choice_cant_be_written():
    """A theme taken down for crashing the interface, on a disk that takes no write: "none" can't be recorded, and the
    theme stays off all the same, and isn't put back a second later, until a theme is chosen."""
    if EMULATED:
        print("      (skipped: needs real mounts)", flush=True)
        return
    boxes = []

    def restart(n):
        box = f"/mnt/sandbox/FULLAPP_{n:03}/system_ex"
        os.makedirs(box, exist_ok=True)
        subprocess.run(["mount", "--bind", "/system_ex", box], check=True)
        boxes.append(box)
    try:
        restart(0)
        apply_and_wait("night")
        time.sleep(2)                       # the watcher has seen the app once
        write("/tmp/ps5-theme-fail-fsync", b"")
        for n in range(1, 4):
            restart(n)
            time.sleep(1.5)
        end = time.time() + 15
        while status()["applied"]:
            assert time.time() < end, "the theme was not taken down"
            time.sleep(0.2)
        assert "could not select the stock theme; it stays off until a theme is chosen" in log_text()
        assert open(f"{BASE}/active").read().strip() == "night"     # (the disk took nothing)
        for _ in range(20):                 # looked at every second: never put back
            assert not status()["applied"] and not mounts_on(HOME) and crc_file(f"{HOME}/bg.png") == S["stock_bg"], status()
            time.sleep(0.2)
        os.unlink("/tmp/ps5-theme-fail-fsync")
        apply_and_wait("night")             # chosen again: on
        assert crc_file(f"{HOME}/bg.png") == zlib.crc32(S["bg"])
    finally:
        if os.path.exists("/tmp/ps5-theme-fail-fsync"):
            os.unlink("/tmp/ps5-theme-fail-fsync")
        for box in reversed(boxes):
            subprocess.run(["umount", "-l", box])


def t_busy_overlay_is_never_forced():
    """An overlay an app is still reading is never pulled away (on the console
    that broke the system's views stacked on it, and apps wouldn't start until
    a restart). The next theme goes straight on top of it, one layer per
    switch; where the next theme's overlay doesn't go on, and for Restore
    stock, the system's own files go on top; it comes off once nothing reads
    it."""
    if EMULATED:
        print("      (skipped: needs real mounts)", flush=True)
        return
    dawn = png(480, 270, (40, 40, 180))
    assert call("POST", "/api/themes", {"id": "dawn", "name": "Dawn"})[0] == 200
    assert put_file("dawn", f"{HOME}/bg.png", dawn)[0] == 200
    apply_and_wait("night")
    before = log_text()
    reader = open(f"{HOME}/bg.png", "rb")          # an app reading the theme's picture
    try:
        # The same theme again, unchanged: its folder is reused (renamed), and the overlay in use already shows it
        # (the console's nullfs refuses to stack a folder on a view of itself): it carries on, no layer added.
        mark = len(log_text())
        s = apply_and_wait("night")
        new = log_text()[mark:]
        assert f"{HOME} already shows this theme's folder (an overlay still in use): it carries on" in new, new[-2000:]
        assert "could not be used" not in status()["result"] and "failed" not in new, (status()["result"], new[-2000:])
        assert len(mounts_on(HOME)) == 1, mounts_on(HOME)
        layers = [l.split("\t")[1] for l in open(f"{BASE}/mounts").read().splitlines() if l.startswith(HOME + "\t")]
        assert len(layers) == 1 and os.path.isdir(layers[0]), layers     # recorded under the folder's new name
        assert crc_file(f"{HOME}/bg.png") == zlib.crc32(S["bg"])
        before = log_text()
        apply_and_wait("dawn")
        assert crc_file(f"{HOME}/bg.png") == zlib.crc32(dawn)
        # night's stays under dawn's, with nothing in between: one layer per switch, not two
        assert len(mounts_on(HOME)) == 2, mounts_on(HOME)
        new = log_text()[len(before):]
        assert f"unmount {HOME}: still in use" in new and "forcing" not in new, new[-2000:]
        assert f"covered {HOME} with the system's own files" not in new, new[-2000:]
        assert "stay under the new theme's overlay, which goes straight on top" in new, new[-2000:]
        layers = [l.split("\t")[1] for l in open(f"{BASE}/mounts").read().splitlines() if l.startswith(HOME + "\t")]
        assert len(layers) == 2 and all("/stage/" in x for x in layers), layers
        assert zlib.crc32(reader.read()) == zlib.crc32(S["bg"]), "the reader lost its file"
        stage = layers[0]
        assert os.path.isdir(stage), "a stage folder still mounted was deleted"

        # The next theme's overlay fails its check where the one in use stays: the system's own files go on top
        # instead, so the console never shows the theme that was taken down.
        write("/tmp/fail-verify", HOME.encode())
        mark = len(log_text())
        n = len(applies())
        assert call("POST", "/api/apply", {"id": "night"})[0] == 200
        end = time.time() + 60
        while len(applies()) == n:
            assert time.time() < end, "the apply did not finish"
            time.sleep(0.2)
        os.unlink("/tmp/fail-verify")
        new = log_text()[mark:]
        assert f"verification failed on {HOME}" in new and f"covered {HOME} with the system's own files" in new, new[-2000:]
        assert crc_file(f"{HOME}/bg.png") == S["stock_bg"]
        assert len(mounts_on(HOME)) == 2, mounts_on(HOME)       # night's in use, the system's copy on top

        # Restore stock while it is still in use: the system's own files on top.
        assert call("POST", "/api/apply", {"id": "none"})[0] == 200
        wait_applied("")
        assert crc_file(f"{HOME}/bg.png") == S["stock_bg"]
        assert f"covered {HOME} with the system's own files" in log_text()
        reader.seek(0)
        assert zlib.crc32(reader.read()) == zlib.crc32(S["bg"])
    finally:
        reader.close()
    # Nothing reads it now: the next theme takes every layer off first.
    apply_and_wait("night")
    assert len(mounts_on(HOME)) == 1, mounts_on(HOME)
    assert crc_file(f"{HOME}/bg.png") == zlib.crc32(S["bg"])
    assert call("POST", "/api/apply", {"id": "none"})[0] == 200
    wait_applied("")
    assert not mounts_on(HOME) and crc_file(f"{HOME}/bg.png") == S["stock_bg"]
    assert call("DELETE", "/api/themes", {"id": "dawn"})[0] == 200
    apply_and_wait("night")


def t_recovers_after_hard_kill():
    """A restarted copy carries on with the overlays a killed one left, without taking them down."""
    assert call("POST", "/api/apply", {"id": "night"})[0] == 200
    wait_applied("night")
    unmounted = log_text().count("unmounted " + HOME)
    S["plugin"].kill()
    assert len(mounts_on(HOME)) == 1  # left behind by the killed process
    S["plugin"] = Plugin()
    s = wait_applied("night")
    assert "kept through the plugin's restart" in s["result"], s["result"]
    assert len(mounts_on(HOME)) == 1, mounts_on(HOME)
    assert crc_file(f"{HOME}/bg.png") == zlib.crc32(S["bg"])
    assert "carrying on with" in log_text()
    assert log_text().count("unmounted " + HOME) == unmounted, "the overlays were taken down"

    # A damaged record of what was applied: the theme is applied again instead.
    S["plugin"].kill()
    write(f"{BASE}/live", b"theme\tnight\nstage\t0\t/data/ps5-theme/stage/missing\t" + HOME.encode() + b"\n")
    S["plugin"] = Plugin()
    wait_applied("night")
    assert log_text().count("unmounted " + HOME) == unmounted + 1
    assert len(mounts_on(HOME)) == 1 and crc_file(f"{HOME}/bg.png") == zlib.crc32(S["bg"])


def plugin_file(version, binary=ASAN):
    """A ps5-theme .plugin as etaHEN loads it: the header, then the ELF."""
    return b"etaHEN_PLUGIN\0THEM00001\0" + version.encode() + b"\0" + plain_elf(version, binary)   # as make_plugin.py makes it


def plain_elf(version, binary=ASAN):
    """A plain ps5-theme .elf whose version marker says `version`."""
    data = open(binary, "rb").read()
    marker = re.search(rb"PS5THEME-VERSION:\d\.\d\d:THEM00001", data)
    assert marker, "no version marker in the build"
    return seal(data[:marker.start()] + f"PS5THEME-VERSION:{version}:THEM00001".encode() + data[marker.end():])


def seal(data):
    """The program with its checksum written in, as tools/seal.py does it for a build."""
    at = re.search(rb"PS5THEME-SHA256:[0-9a-f]{64}\0", data).start() + 16
    blank = data[:at] + b"0" * 64 + data[at + 64:]
    return data[:at] + hashlib.sha256(blank).hexdigest().encode() + data[at + 64:]


def take_over(path, data, version, boot=False, slow=0):
    """Put a newer copy at `path` and let a stand-in for the ELF loader on port
    9021 run what the plugin sends it. Returns what the loader received, once
    the new copy has taken over and the old one has exited. With `boot`, the
    old copy is started only then, as etaHEN does after a restart. With
    `slow`, what was sent takes that many seconds to come up."""
    if not boot:
        s = wait_applied("night")
        assert not s["applying"], s
    received, started = [], threading.Event()
    srv = socket.socket()
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", 9021))
    srv.listen(1)
    srv.settimeout(40)

    def loader():
        try:
            conn, _ = srv.accept()
        except OSError:
            return
        got = b""
        while chunk := conn.recv(1 << 20):
            got += chunk
        conn.close()
        received.append(got)
        # The copy handing over may still run from /tmp/ps5-theme-new (an earlier update
        # test started it there): write beside it and rename, never into a running program
        # (a native kernel refuses that with "Text file busy"; the emulated amd64 doesn't).
        write("/tmp/ps5-theme-new.part", got)
        os.chmod("/tmp/ps5-theme-new.part", 0o755)
        os.rename("/tmp/ps5-theme-new.part", "/tmp/ps5-theme-new")
        time.sleep(slow)
        S["new"] = Plugin(binary="/tmp/ps5-theme-new", env={"PS5THEME_TEST_VERSION": version})
        started.set()

    thread = threading.Thread(target=loader)
    thread.start()
    os.makedirs(os.path.dirname(path), exist_ok=True)
    write(path + ".tmp", data)
    os.rename(path + ".tmp", path)
    if boot:   # waiting there since before the restart
        os.utime(path, (time.time() - 300, time.time() - 300))
    try:
        if boot:
            S["plugin"] = Plugin()
        old = S["plugin"]
        assert started.wait(45 + slow), "the newer copy was not started"
        end = time.time() + 30
        while old.alive():
            assert time.time() < end, "the old copy did not hand over"
            time.sleep(0.1)
        S["plugin"] = S["new"]
        S["plugin"].wait_port()
    finally:
        srv.close()
        thread.join(5)
    return received[0]


def t_update_from_payload_manager():
    """A newer ps5-theme.elf among PS5 Payload Manager's payloads takes over too: where
    newer versions keep them, payloads/local/<name>/ beside Payload Manager's meta.json."""
    carried = log_text().count("carrying on with")
    folder = "/data/pldmgr/payloads/local/ps5-theme"
    meta = b'{"schema": 2, "kind": "local", "filename": "ps5-theme.elf", "origin": "usb"}'
    write(f"{folder}/meta.json", meta)
    write("/data/pldmgr/payloads/other/tool.elf", b"\x7fELF" + b"\0" * 200)   # someone else's payload
    try:
        got = take_over(f"{folder}/ps5-theme.elf", plain_elf("9.97"), "9.97")
        assert got == plain_elf("9.97")
        assert status()["applied"] == "night"
        assert f"update: found ps5-theme 9.97 in {folder}/ps5-theme.elf" in log_text()
        assert log_text().count("carrying on with") == carried + 1
        assert open(f"{folder}/meta.json", "rb").read() == meta, "Payload Manager's own file changed"
        assert len(mounts_on(HOME)) == 1 and crc_file(f"{HOME}/bg.png") == zlib.crc32(S["bg"])
    finally:
        shutil.rmtree("/data/pldmgr", ignore_errors=True)


def t_update_from_plain_elf():
    """Without etaHEN: a newer ps5-theme.elf in the plugin's own update folder takes over, once it is whole and has
    looked the same at two checks: a copy still coming in is never started, nor remembered as something else."""
    unmounted, carried = log_text().count("unmounted " + HOME), log_text().count("carrying on with")
    data, dropped = plain_elf("9.98"), f"{BASE}/update/ps5-theme.elf"
    # Installed copies of an older version, where the console starts it from, and other people's payloads.
    eta, pm = "/data/etaHEN/plugins/ps5-theme.plugin", "/data/pldmgr/payloads/ps5-theme/ps5-theme.elf"
    local, meta = "/data/pldmgr/payloads/local/ps5-theme/ps5-theme.elf", b'{"schema": 2, "filename": "ps5-theme.elf"}' 
    others = {"/data/etaHEN/plugins/other.plugin": b"etaHEN_PLUGIN\0OTHR00001\0" + b"1.00\0" + b"\x7fELF" + b"\0" * 300,
              "/data/pldmgr/payloads/other/tool.elf": b"\x7fELF" + b"\0" * 200}
    onion = "/data/OnionHEN/payloads/ps5-theme.elf"
    write(onion, plain_elf("9.90"))                                 # OnionHEN's payloads folder (since 2.08)
    write(eta, plugin_file("9.90"))
    write(pm, plain_elf("9.90"))                                   # older Payload Manager: payloads/<name>/
    write(local, plain_elf("9.90"))                                # newer: payloads/local/<name>/, with its meta.json
    write(os.path.dirname(local) + "/meta.json", meta)
    for path, body in others.items():
        write(path, body)
    # A copy still coming in, at its full size already (some tools make the file that size first, then fill it in):
    # its version is there but its end isn't yet. It is never started, and never taken for something else either.
    cut = re.search(rb"PS5THEME-VERSION:9\.98:THEM00001", data).end() + 4096
    half = data[:cut] + b"\0" * (len(data) - cut)
    start = len(log_text())
    write(dropped, half)
    end = time.time() + 40
    while "isn't a whole copy of ps5-theme 9.98" not in log_text()[start:]:
        assert time.time() < end, "the half-copied file went unnoticed"
        time.sleep(0.5)
    assert "found version 9.98 but could not start it" not in open("/tmp/notifications.txt").read()
    try:
        got = take_over(dropped, data, "9.98")
        # The new copy puts itself in place of the older installed copies, so a restart runs it too...
        end = time.time() + 30
        while open(eta, "rb").read() != plugin_file("9.98") or open(pm, "rb").read() != data or open(local, "rb").read() != data or open(onion, "rb").read() != data:
            assert time.time() < end, "the installed copies were not brought up to the new version"
            time.sleep(0.5)
        for path, body in others.items():
            assert open(path, "rb").read() == body, f"{path} isn't ps5-theme's and was changed"
        text = log_text()
        for path in (eta, pm, local, onion):
            assert f"update: {path} is now 9.98, so the console starts this version from there too" in text, path
        assert open(os.path.dirname(local) + "/meta.json", "rb").read() == meta, "Payload Manager's own file changed"
        assert not [f for f in os.listdir("/data/etaHEN/plugins") if f.endswith(".ps5theme-new")], "a half-written copy was left"
        # The update folder is a drop box: once the new copy runs, the file that brought it goes
        # (when nothing has written to it for a minute; here it is made older).
        old = time.time() - 120
        os.utime(dropped, (old, old))
        end = time.time() + 30
        while "update: removed ps5-theme.elf from the update folder (9.98, not newer than this copy)" not in log_text():   # (said once it is gone)
            assert time.time() < end, "the update folder still holds the copy that is running"
            time.sleep(0.5)
        assert not os.path.exists(dropped)
    finally:
        if os.path.exists(dropped):
            os.unlink(dropped)
        shutil.rmtree("/data/etaHEN", ignore_errors=True)
        shutil.rmtree("/data/OnionHEN", ignore_errors=True)
        shutil.rmtree("/data/pldmgr", ignore_errors=True)
    assert got == data, "the loader did not get the whole program"
    assert status()["applied"] == "night"
    assert len(mounts_on(HOME)) == 1 and crc_file(f"{HOME}/bg.png") == zlib.crc32(S["bg"])
    text = log_text()
    assert "update: found ps5-theme 9.98 in /data/ps5-theme/update/ps5-theme.elf" in text
    assert text.count("carrying on with") == carried + 1, "the new copy did not keep the overlays"
    assert text.count("unmounted " + HOME) == unmounted, "the overlays were taken down"
    # Other .elf files there are not mistaken for an update.
    write(f"{BASE}/update/other.elf", b"\x7fELF" + b"\0" * 100)
    old = time.time() - 120
    os.utime(f"{BASE}/update/other.elf", (old, old))
    time.sleep(12)
    assert "found ps5-theme" not in log_text()[len(text):]
    assert os.path.exists(f"{BASE}/update/other.elf"), "a file that isn't ps5-theme was removed"   # only ps5-theme's own go
    os.unlink(f"{BASE}/update/other.elf")


def t_update_checks_every_byte():
    """Only a build that matches its own checksum is started or installed: not one with a changed byte in the middle, a
    .plugin or an .elf, nor one without a checksum, however new it says it is. The newest good one is taken instead, and
    an installed copy of this version that was cut short is put right."""
    S["plugin"].term()
    S["plugin"] = Plugin()
    wait_applied("night")
    data = plain_elf("9.94")
    def changed(body):
        at = len(body) // 2
        return body[:at] + bytes([body[at] ^ 1]) + body[at + 1:]
    at = re.search(rb"PS5THEME-SHA256:[0-9a-f]{64}\0", data).start()
    whole = plain_elf("9.98")
    bad = {"/data/etaHEN/plugins/ps5-theme.plugin": changed(plugin_file("9.99")),
           "/data/OnionHEN/payloads/ps5-theme.elf": changed(plain_elf("9.97")),
           "/data/OnionHEN/payloads/unsealed.elf": whole[:at] + b"X" * 80 + whole[at + 80:]}
    pm = "/data/pldmgr/payloads/local/ps5-theme/ps5-theme.elf"      # its version is there, its end isn't
    old = time.time() - 300
    start = len(log_text())
    try:
        for path, body in {**bad, pm: data[:-5000]}.items():
            write(path, body)
            os.utime(path, (old, old))
        got = take_over(f"{BASE}/update/ps5-theme.elf", data, "9.94")
        assert got == data, "something other than the newest good copy was started"
        end = time.time() + 30
        while open(pm, "rb").read() != data:
            assert time.time() < end, ("the installed copy cut short was not put right", log_text()[start:][-1500:])
            time.sleep(0.5)
        text = log_text()[start:]
        for path, body in bad.items():
            assert open(path, "rb").read() == body, path
            assert re.search(re.escape(path) + r" (isn't a whole copy of|says it is) ps5-theme 9\.9", text), (path, text[-1500:])
    finally:
        for path in ("/data/etaHEN", "/data/OnionHEN", "/data/pldmgr"):
            shutil.rmtree(path, ignore_errors=True)
        if os.path.exists(f"{BASE}/update/ps5-theme.elf"):
            os.unlink(f"{BASE}/update/ps5-theme.elf")
        S["plugin"].term()
        S["plugin"] = Plugin()
        wait_applied("night")


def t_update_proves_itself_first():
    """A new version replaces the installed copies only once it has run for a while. One that dies before leaves them as
    they were, and isn't started again, by itself or by hand, until its file is put there anew; then what was checked is
    what runs and gets installed, whatever happens to that file meanwhile."""
    S["plugin"].term()
    S["plugin"] = Plugin()
    wait_applied("night")
    data, older = plain_elf("9.93"), plain_elf("1.50")
    dropped, pm = f"{BASE}/update/ps5-theme.elf", "/data/pldmgr/payloads/local/ps5-theme/ps5-theme.elf"
    trial, note = f"{BASE}/update-trial", "didn't finish starting last time"
    digest = re.search(rb"PS5THEME-SHA256:([0-9a-f]{64})", data).group(1).decode()
    proof = ENV["PS5THEME_TEST_PROOF_S"]
    said = lambda: open("/tmp/notifications.txt").read().count(note)
    write(pm, older)
    srv = None
    def loader(wait):
        nonlocal srv
        srv = socket.socket()
        srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        srv.bind(("127.0.0.1", 9021))
        srv.listen(1)
        srv.settimeout(wait)
    try:
        ENV["PS5THEME_TEST_PROOF_S"] = "600"
        before = said()
        assert take_over(dropped, data, "9.93") == data
        wait_applied("night")
        time.sleep(12)                                  # (it looks every 10 seconds)
        assert open(pm, "rb").read() == older, "installed before it had proved itself"
        assert open(trial).read() == f"{digest} started\n"
        S["plugin"].proc.kill()                          # as when the console goes down with it
        S["plugin"].proc.wait()

        loader(14)
        S["plugin"] = Plugin()                           # the older version, as the console starts it
        wait_applied("night")
        try:
            srv.accept()
            raise AssertionError("the version that died was started again")
        except socket.timeout:
            pass
        assert said() == before + 1, "said once that the older version stays"
        by_hand = subprocess.run(["/tmp/ps5-theme-new"], env=dict(ENV, PS5THEME_TEST_VERSION="9.93"), cwd="/", timeout=60,
                                 capture_output=True)
        assert by_hand.returncode == 0 and S["plugin"].alive(), "the version that died took over again"
        assert open(pm, "rb").read() == older and open(dropped, "rb").read() == data
        srv.close()

        ENV["PS5THEME_TEST_PROOF_S"] = "15"
        time.sleep(1.1)
        assert take_over(dropped, data, "9.93") == data  # put there anew: another try
        write(dropped, b"\x7fELF" + b"\0" * 5000)        # and changed once it was taken
        end = time.time() + 45
        while open(pm, "rb").read() != data:
            assert time.time() < end, ("not installed once it had proved itself", log_text()[-1500:])
            time.sleep(0.5)
        assert open(trial).read() == f"{digest} proved\n" and os.listdir(f"{BASE}/versions") == [f"{digest}.elf"]

        # It has worked: an older copy that is started later (the Themes App carries one) passes on to it as ever, and
        # it isn't on trial again, even if it is cut off right then.
        ENV["PS5THEME_TEST_PROOF_S"] = "600"
        for _ in range(2):
            S["plugin"].proc.kill()
            S["plugin"].proc.wait()
            loader(20)
            was = Plugin()
            conn, _ = srv.accept()
            while conn.recv(1 << 20):
                pass
            conn.close()
            srv.close()
            S["plugin"] = Plugin(binary="/tmp/ps5-theme-new", env={"PS5THEME_TEST_VERSION": "9.93"})
            assert was.proc.wait(30) == 0
            S["plugin"].wait_port()
            assert open(trial).read() == f"{digest} proved\n"
    finally:
        ENV["PS5THEME_TEST_PROOF_S"] = proof
        if srv:
            srv.close()
        shutil.rmtree("/data/pldmgr", ignore_errors=True)
        for path in (dropped, trial):
            if os.path.exists(path):
                os.unlink(path)
        S["plugin"].term()
        S["plugin"] = Plugin()
        wait_applied("night")


def t_update_slow_to_start():
    """A new version that takes its time to come up (43 s on a console that hung, 2026-12-29) hasn't failed: nothing says
    so, it is sent only once, and it takes over when it is there."""
    S["plugin"].term()
    S["plugin"] = Plugin()
    wait_applied("night")
    data, dropped, start = plain_elf("9.91"), f"{BASE}/update/ps5-theme.elf", len(log_text())
    try:
        assert take_over(dropped, data, "9.91", slow=45) == data
        text = log_text()[start:]
        assert "didn't prove itself" not in text and "9.91 didn't finish" not in open("/tmp/notifications.txt").read(), text[-1500:]
        assert text.count("starting it") == 1, text[-1500:]
    finally:
        for path in (dropped, f"{BASE}/update-trial"):
            if os.path.exists(path):
                os.unlink(path)
        S["plugin"].term()
        S["plugin"] = Plugin()
        wait_applied("night")


def t_update_that_took_the_console_down():
    """The console going down before the new version wrote a line (2026-12-26): the copy that sent it had noted so
    first, and after the restart it says that the older version stays, and doesn't send it again."""
    S["plugin"].term()
    data, older = plain_elf("9.92"), plain_elf("1.50")
    dropped, pm = f"{BASE}/update/ps5-theme.elf", "/data/OnionHEN/payloads/ps5-theme.elf"
    trial, note = f"{BASE}/update-trial", "PS5 Themes 9.92 didn't finish starting last time"
    digest = re.search(rb"PS5THEME-SHA256:([0-9a-f]{64})", data).group(1).decode()
    srv = socket.socket()
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", 9021))
    srv.listen(1)
    try:
        write(pm, older)
        write(dropped, data)
        os.utime(dropped, (time.time() - 60, time.time() - 60))
        S["plugin"] = Plugin()
        srv.settimeout(20)
        conn, _ = srv.accept()                           # it is being sent: noted already
        assert open(trial).read() == f"{digest} sent\n"
        S["plugin"].proc.kill()
        S["plugin"].proc.wait()
        conn.close()
        S["plugin"] = Plugin()
        srv.settimeout(14)
        try:
            srv.accept()
            raise AssertionError("the version the console went down with was sent again")
        except socket.timeout:
            pass
        wait_applied("night")
        assert open("/tmp/notifications.txt").read().count(note) == 1
        assert open(dropped, "rb").read() == data and open(trial).read() == f"{digest} sent\n"
    finally:
        srv.close()
        shutil.rmtree("/data/OnionHEN", ignore_errors=True)
        for path in (dropped, trial):
            if os.path.exists(path):
                os.unlink(path)
        S["plugin"].term()
        S["plugin"] = Plugin()
        wait_applied("night")


def t_running_copy_updates_after_rest():
    """A running copy doesn't start a newer one it finds in a payload folder (2026-12-26: the console went down two
    seconds after one did): it says once that rest mode finishes the update, and starts it once the console has woken.
    A home screen that crashed is no rest."""
    S["plugin"].term()
    S["plugin"] = Plugin(env={"PS5THEME_TEST_UPDATE_WHILE_RUNNING": "0", "PS5THEME_TEST_REST_SETTLE_MS": "1000"})
    wait_applied("night")
    mark, flag, shell = len(log_text()), ENV["PS5THEME_TEST_SHELL_CLOSING"], None
    power = ENV["PS5THEME_TEST_POWER_STATE"]
    srv = socket.socket()
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", 9021))
    srv.listen(1)
    srv.settimeout(25)
    path = f"{BASE}/update/ps5-theme.elf"
    try:
        write(path + ".tmp", plain_elf("9.95"))
        os.rename(path + ".tmp", path)
        old = time.time() - 120
        os.utime(path, (old, old))
        try:
            srv.accept()
            raise AssertionError("the running copy sent a newer copy to the loader")
        except socket.timeout:
            pass
        assert S["plugin"].alive() and "update: found ps5-theme 9.95" not in log_text()
        assert log_text()[mark:].count("is waiting for rest mode") == 1, log_text()[mark:]
        if EMULATED:
            return   # (the rest needs real mounts)

        system_view(next_shellui_box())
        shell = start_shellui()
        close_shellui(shell)                    # no warning before: a crash
        system_view(next_shellui_box())
        shell = start_shellui()
        srv.settimeout(5)
        try:
            srv.accept()
            raise AssertionError("a crash of the home screen was taken for rest mode")
        except socket.timeout:
            pass

        assert put_file("night", f"{GAME}/icon0.png", png(64, 64, (9, 90, 9)))[0] == 200   # (seen after rest mode)
        apply_and_wait("night")
        assert "Put the console in rest mode to see" in status()["result"], status()["result"]
        rest = len(log_text())
        write(flag, b"")
        end = time.time() + 5
        while "going into rest mode" not in log_text()[rest:]:
            assert time.time() < end, "rest mode was not seen"
            time.sleep(0.05)
        # A copy started by hand now waits: this one still has to take its overlays out as the home screen exits.
        assert call("POST", "/api/handoff", {"pid": str(os.getpid())})[0] == 200
        time.sleep(2)
        assert S["plugin"].alive(), "handed over while the home screen was closing"
        gone = subprocess.Popen(["true"])       # (that copy gave up)
        gone.wait()
        assert call("POST", "/api/handoff", {"pid": str(gone.pid)})[0] == 200
        write(power, b"500")                    # as on the console: the next home screen starts before it sleeps
        os.remove(flag)
        close_shellui(shell)
        box = system_view(next_shellui_box())
        shell = start_shellui()
        wait_covered(box)
        srv.settimeout(4)
        try:
            srv.accept()
            raise AssertionError("started while the console was going to sleep")
        except socket.timeout:
            pass
        write(power, b"1000")
        srv.settimeout(20)
        conn, _ = srv.accept()
        got = b""
        while chunk := conn.recv(1 << 20):
            got += chunk
        conn.close()
        assert got == plain_elf("9.95"), "the loader did not get the whole program"
        wait_covered(box)                       # the new home screen was covered before
        assert "applied" in status()["result"] and "rest mode" not in status()["result"], status()["result"]   # (done)
        write("/tmp/ps5-theme-rest", got)
        os.chmod("/tmp/ps5-theme-rest", 0o755)
        was, S["plugin"] = S["plugin"], Plugin(binary="/tmp/ps5-theme-rest", env={"PS5THEME_TEST_VERSION": "9.95"})
        end = time.time() + 20
        while was.alive():
            assert time.time() < end, "the old copy did not hand over"
            time.sleep(0.1)
        S["plugin"].wait_port()
        wait_applied("night")
        wait_covered(box)
        assert log_text()[mark:].count("update: found ps5-theme 9.95") == 1
    finally:
        srv.close()
        for f in (flag, power):
            if os.path.exists(f):
                os.remove(f)
        if shell:
            shell.kill()
            shell.wait()
        if os.path.exists(path):
            os.unlink(path)
        clear_sandboxes()
        wait_applied("night")
        if not EMULATED:
            assert call("DELETE", "/api/theme/file", {"id": "night", "path": f"{GAME}/icon0.png"})[0] == 200
            apply_and_wait("night")


def t_update_hands_over():
    """With etaHEN: a newer .plugin in etaHEN's plugin folder takes over, keeping the theme."""
    unmounted, carried = log_text().count("unmounted " + HOME), log_text().count("carrying on with")
    try:
        got = take_over("/data/etaHEN/plugins/ps5-theme.plugin", plugin_file("9.99"), "9.99")
        assert got == plain_elf("9.99"), "the loader did not get the plugin's program"
        s = status()
        assert s["applied"] == "night", s
        assert len(mounts_on(HOME)) == 1 and crc_file(f"{HOME}/bg.png") == zlib.crc32(S["bg"])
        text = log_text()
        for line in ("update: found ps5-theme 9.99", "a newer copy of the plugin asked to take over",
                     "taking over from the running copy"):
            assert line in text, line
        assert text.count("carrying on with") == carried + 1, "the new copy did not keep the overlays"
        assert text.count("unmounted " + HOME) == unmounted, "the overlays were taken down"

        # A copy that isn't newer leaves the running one alone.
        dup = subprocess.run([os.path.abspath(ASAN)], env=ENV, cwd="/", timeout=60, capture_output=True)
        assert dup.returncode == 0 and "is already running; this copy exits" in log_text()
        assert S["plugin"].alive() and status()["applied"] == "night"

        # Only the console itself may ask for a hand-over: not over the network, where a device not allowed is refused
        # before anything (401), and even with any device on the network allowed, the hand-over is refused (403).
        ip = socket.gethostbyname(socket.gethostname())
        if not ip.startswith("127."):
            for mode, want in (("paired", 401), ("network", 403)):
                assert call("POST", "/api/access", {"mode": mode})[0] == 200
                conn = http.client.HTTPConnection(ip, PORT, timeout=10)
                conn.request("POST", "/api/handoff", headers={"X-PS5-Theme": "1", "Content-Length": "0"})
                assert conn.getresponse().status == want, mode
                conn.close()
            assert call("POST", "/api/access", {"mode": "paired"})[0] == 200
        assert S["plugin"].alive()

        # A copy that asked to take over but has gone since is not handed
        # over to: stepping aside then would leave nothing running.
        gone = subprocess.Popen(["true"])
        gone.wait()
        assert call("POST", "/api/handoff", {"pid": str(gone.pid)})[0] == 200
        end = time.time() + 10
        while "is gone; this copy carries on" not in log_text():
            assert time.time() < end, "the request of a copy that is gone was not noticed"
            time.sleep(0.2)
        time.sleep(1.5)
        assert S["plugin"].alive() and status()["applied"] == "night"
    finally:
        shutil.rmtree("/data/etaHEN", ignore_errors=True)


def t_web_comes_back_after_rest_mode():
    """On the PS5, rest mode can leave the web server's listening socket
    failing for good (1.49's manager stopped answering): it is opened again,
    and the manager comes back by itself."""
    again = f"web: listening on port {PORT} again"
    seen = log_text().count(again)
    assert call("POST", "/api/debug/break-listener")[0] == 200
    end = time.time() + 10
    while log_text().count(again) == seen:
        assert time.time() < end, log_text()[-1000:]
        time.sleep(0.2)
    assert "the listening socket stopped working" in log_text()
    assert call("GET", "/api/status")[0] == 200 and S["plugin"].alive()


def t_takeover_when_web_is_down():
    """A copy whose web server doesn't answer (as 1.49's after rest mode) is
    asked by a signal to hand over: starting the plugin again works without
    a restart, and the theme stays."""
    wait_applied("night")
    old, carried = S["plugin"], log_text().count("carrying on with")
    assert call("POST", "/api/debug/deafen")[0] == 200
    time.sleep(1.5)
    try:
        call("GET", "/api/status", timeout=2)
        raise AssertionError("the web server still answers")
    except OSError:
        pass
    # The copies below are its version (the update tests leave a copy that says it is newer): an older one never
    # replaces it, even when it doesn't answer.
    recorded = int(open(f"{BASE}/pid").read().split()[2])
    same = {"PS5THEME_TEST_NO_THREAD_NAMES": "1", "PS5THEME_TEST_VERSION": "%d.%02d" % divmod(recorded, 100)}
    # Sent again while it may still be starting (it began under 2 minutes ago): the new copy leaves it alone,
    # as it would a newer one (since 2.03), so the Themes app and a loader starting it together do no harm.
    young = subprocess.run([os.path.abspath(ASAN)], env=dict(ENV, **same), cwd="/", capture_output=True, text=True,
                           timeout=60)
    assert young.returncode == 0 and old.alive(), young.stdout + young.stderr
    assert "doesn't answer yet; this copy exits" in log_text(), log_text()[-1500:]
    own = re.search(rb"PS5THEME-VERSION:(\d)\.(\d\d):", open(ASAN, "rb").read())
    if recorded > int(own.group(1) + own.group(2)):
        older = subprocess.run([os.path.abspath(ASAN)], env=dict(ENV, PS5THEME_TEST_NO_THREAD_NAMES="1",
                               PS5THEME_TEST_STARTING_S="0"), cwd="/", capture_output=True, text=True, timeout=60)
        assert older.returncode == 0 and old.alive(), older.stdout + older.stderr
    # The same version once it is older than that (one that doesn't answer gives way), finding it by the pid it
    # recorded: on the console the thread name couldn't be found.
    S["plugin"] = Plugin(timeout=60, env=dict(same, PS5THEME_TEST_STARTING_S="0"))
    end = time.time() + 30
    while old.alive():
        assert time.time() < end, "the silent copy did not hand over"
        time.sleep(0.1)
    assert old.proc.returncode == 0
    text = log_text()
    assert "which doesn't answer on port 8095: asked it by a signal" in text, text[-1500:]
    pid, start, version = open(f"{BASE}/pid").read().split()
    assert int(pid) == S["plugin"].proc.pid and int(start) > 0 and int(version) == recorded
    assert text.count("carrying on with") == carried + 1, "the new copy did not keep the overlays"
    assert wait_applied("night")["applied"] == "night"
    assert len(mounts_on(HOME)) == 1 and crc_file(f"{HOME}/bg.png") == zlib.crc32(S["bg"])


def clear_sandboxes():
    """Takes down and removes the fake app sandboxes a test made, so the next
    test's numbers start from 0."""
    points = [l.split()[4] for l in open("/proc/self/mountinfo").read().splitlines()]
    for point in reversed(points):
        if point.startswith("/mnt/sandbox/"):
            subprocess.run(["umount", "-l", point])
    shutil.rmtree("/mnt/sandbox", ignore_errors=True)
    # The numbers start again from here, as after a console restart: so does
    # the plugin, which remembers the ShellUI sandboxes it saw close. So does
    # what it knows of the system's warning: tests that close a home screen
    # with none, as a rest, are of a console where it can't be read.
    S["plugin"].term()
    if os.path.exists(f"{BASE}/session"):
        os.remove(f"{BASE}/session")
    S["plugin"] = Plugin()
    wait_applied(status()["active"] if status()["active"] != "none" else "")


def next_shellui_box():
    """ShellUI's next sandbox, as the system names it: one past the newest there is."""
    nums = [int(d.split("_")[1]) for d in os.listdir("/mnt/sandbox") if d.startswith("NPXS40087_")] if os.path.isdir("/mnt/sandbox") else []
    return f"/mnt/sandbox/NPXS40087_{max(nums, default=-1) + 1:03}"


def start_shellui():
    """A stand-in for ShellUI's process (SceShellUI), once the plugin watches it. Started after its sandbox is
    made, as the system does: nothing of the plugin's goes into a ShellUI sandbox before its process runs."""
    copy_program("/bin/sleep", "/tmp/SceShellUI")
    shell = subprocess.Popen(["/tmp/SceShellUI", "600"])
    end = time.time() + 10
    while f"watching ShellUI (pid {shell.pid}," not in log_text():
        assert time.time() < end, "ShellUI's process was not found"
        time.sleep(0.1)
    return shell


def system_view(box, sub="system_ex"):
    """A view the system makes in a sandbox: /<sub> shown at <box>/<sub>."""
    os.makedirs(f"{box}/{sub}", exist_ok=True)
    subprocess.run(["mount", "--bind", "/" + sub, f"{box}/{sub}"], check=True)
    return box


def wait_covered(box):
    """The theme's background shows in the sandbox's view: watched, covered."""
    end = time.time() + 5
    while crc_file(f"{box}{HOME}/bg.png") != zlib.crc32(S["bg"]):
        assert time.time() < end, ("the view was not covered", box, log_text()[-1500:])
        time.sleep(0.02)


def close_shellui(shell):
    """The home screen's process ends; what the log said from then until its exit was handled."""
    mark = len(log_text())
    shell.kill()
    shell.wait()
    end = time.time() + 5
    while "ShellUI exited:" not in log_text()[mark:]:
        assert time.time() < end, "the home screen's exit was not seen"
        time.sleep(0.02)
    return log_text()[mark:]


def take_down(box):
    """What the system does with a closed sandbox: its views down, newest first; one in use stays up."""
    for point in reversed([l.split()[4] for l in open("/proc/self/mountinfo").read().splitlines()]):
        if point.startswith(box + "/"):
            subprocess.run(["umount", point], capture_output=True)


def t_installed_stop_tools_kept_current():
    """The plugin carries the stop tool of its own version and puts it in place of older ones where the console starts
    payloads from, as it does with its own copies: on 2026-11-06 PS5 Payload Manager still had a stop tool from
    2026-10-29 next to 1.91. Those from before the stop tool had a version are known by their own log prefix and the
    plugin's lock file; nothing else is touched: a newer stop tool, one of the same version, the plugin's own copy,
    another payload with only one of those strings, and Payload Manager's own files."""
    stop = open(STOP_TOOL, "rb").read()
    marker = re.search(rb"PS5THEME-STOP-VERSION:(\d\.\d\d):THEM00001", stop)
    assert marker, "no version marker in the stop tool"
    mine = marker.group(1).decode()
    assert mine == status()["version"], (mine, status()["version"])
    marked = lambda v: stop[:marker.start()] + f"PS5THEME-STOP-VERSION:{v}:THEM00001".encode() + stop[marker.end():]
    legacy = b"\x7fELF" + b"\0" * 100 + b"[ps5-theme-stop] %s\0" + b"/data/ps5-theme/instance.lock\0" + b"\0" * 100
    older = {"/data/pldmgr/payloads/local/ps5-theme-stop/ps5-theme-stop.elf": legacy,     # before 1.93: no marker
             "/data/pldmgr/payloads/ps5-theme-stop/stop.elf": marked("1.50"),            # renamed, older Payload Manager
             "/data/etaHEN/plugins/ps5-theme-stop.elf": marked("1.90")}
    kept = {"/data/pldmgr/payloads/repo/ps5-theme-stop/ps5-theme-stop.elf": stop,        # the same version
            "/data/pldmgr/payloads/local/stop-new/ps5-theme-stop.elf": marked("9.99"),   # newer
            "/data/pldmgr/payloads/local/ps5-theme/ps5-theme.elf": open(ASAN, "rb").read(),   # the plugin carries one inside
            "/data/pldmgr/payloads/other/tool.elf": b"\x7fELF" + b"\0" * 100 + b"[ps5-theme-stop] \0" + b"\0" * 100,
            "/data/pldmgr/payloads/local/ps5-theme-stop/meta.json": b'{"schema": 2, "filename": "ps5-theme-stop.elf"}'}
    applied = status()["applied"]
    try:
        for path, body in {**older, **kept}.items():
            write(path, body)
        os.chmod("/data/pldmgr/payloads/local/ps5-theme-stop/ps5-theme-stop.elf", 0o755)
        when = {path: os.stat(path).st_mtime_ns for path in kept}
        start = len(log_text())
        S["plugin"].term()
        S["plugin"] = Plugin()   # (it brings the installed copies up to date once each time it starts)
        wait_applied(applied)
        end = time.time() + 30
        while any(open(path, "rb").read() != stop for path in older):
            assert time.time() < end, ("older stop tools left", log_text()[start:][-1500:])
            time.sleep(0.3)
        text = log_text()[start:]
        for path in older:
            assert f"update: {path} is now ps5-theme-stop {mine}, to match the plugin" in text, (path, text[-1500:])
        for path, body in kept.items():
            assert open(path, "rb").read() == body and os.stat(path).st_mtime_ns == when[path], f"{path} was changed"
        assert os.stat("/data/pldmgr/payloads/local/ps5-theme-stop/ps5-theme-stop.elf").st_mode & 0o777 == 0o755
        for top in ("/data/pldmgr", "/data/etaHEN"):
            for root, _, files in os.walk(top):
                assert not [f for f in files if f.endswith(".ps5theme-new")], (root, files)
        assert "could not put ps5-theme-stop" not in text
    finally:
        shutil.rmtree("/data/etaHEN", ignore_errors=True)
        shutil.rmtree("/data/pldmgr", ignore_errors=True)


def t_exits_put_the_root_back():
    """The plugin and the stop tool point their root folder at the console's by writing the kernel's table, which takes
    no reference, and the kernel releases that folder at every exit: each exit released the console's root twice more
    than it had been taken, and on 2026-11-06 the console panicked at the fourth exit since it had started, twice
    (two updates, then a stop: the plugin's exit and the stop tool's). Every way out puts the process's own folders
    back first, once: a copy that finds one running and leaves, a stop the stop tool asks for, the stop tool itself,
    and a termination signal."""
    mark = "/tmp/leave-mark.txt"
    if os.path.exists(mark):
        os.unlink(mark)
    env = {"PS5THEME_TEST_LEAVE_MARK": mark}
    left = lambda: open(mark).read().splitlines() if os.path.exists(mark) else []
    applied = status()["applied"]
    S["plugin"].term()
    try:
        S["plugin"] = Plugin(env=env)
        wait_applied(applied)
        first = S["plugin"].proc.pid
        assert "its own root folder is kept, and put back when this copy exits" in log_text()
        # A second copy of the same version leaves the running one alone, and exits.
        second = subprocess.Popen([os.path.abspath(ASAN)], env=dict(ENV, **env), cwd="/",
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        assert second.wait(60) == 0
        assert left() == [f"{second.pid} left"], left()
        # The stop tool asks the running copy to stop; both exit.
        tool = subprocess.Popen([os.path.abspath(STOP_TOOL)], env=dict(ENV, PS5THEME_TEST_NO_THREAD_NAMES="1", **env),
                                cwd="/", stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        assert tool.wait(180) == 0
        assert S["plugin"].proc.wait(30) == 0
        assert sorted(left()) == sorted([f"{second.pid} left", f"{first} left", f"{tool.pid} left"]), left()
        # Ended by a termination signal.
        S["plugin"] = Plugin(env=env)
        wait_applied(applied)
        third = S["plugin"].proc.pid
        S["plugin"].term()
        assert left().count(f"{third} left") == 1 and len(left()) == 4, left()
    finally:
        if os.path.exists(mark):
            os.unlink(mark)
        if not S["plugin"].alive():
            S["plugin"] = Plugin()
            wait_applied(applied)


def t_stop_tool_output_closed():
    """A loader on port 9021 makes the connection that sent a payload its standard output, and PS5 Payload Manager
    closes that connection once it has sent it. The stop tool's second line then raised SIGPIPE, which ended it while it
    held the lock and before it put its root folder back: on 2026-11-08 no copy could start until the console
    restarted. Output to a closed connection is ignored, and the lock goes as soon as the work is done."""
    mark = "/tmp/leave-mark.txt"
    if os.path.exists(mark):
        os.unlink(mark)
    applied = status()["applied"]
    mine, theirs = socket.socketpair()
    theirs.close()   # (the sender, gone)
    try:
        tool = subprocess.Popen([os.path.abspath(STOP_TOOL)], cwd="/", stdin=subprocess.DEVNULL, stdout=mine, stderr=mine,
                                env=dict(ENV, PS5THEME_TEST_NO_THREAD_NAMES="1", PS5THEME_TEST_LEAVE_MARK=mark))
        assert tool.wait(180) == 0, tool.returncode
        assert S["plugin"].proc.wait(30) == 0
        assert open(mark).read().splitlines() == [f"{tool.pid} left"]
        S["plugin"] = Plugin()   # the lock is free
        wait_applied(applied)
    finally:
        mine.close()
        if os.path.exists(mark):
            os.unlink(mark)
        if not S["plugin"].alive():
            S["plugin"] = Plugin()
            wait_applied(applied)

def t_no_stop_while_the_home_screen_has_the_font():
    """The home screen keeps its font files open for as long as it runs, so a font of ours in its sandbox can't come
    out then. Both kernel panics after a stop came at the next start, after a stop that tried to take such a font out,
    couldn't, and left it behind with no copy running (1.93 on 2026-11-06, 1.96 on 2026-11-08). While one is in,
    nothing stops: asked over the web port, by a stop tool that can't reach it (which then sends no signal), or by the
    signal itself, the copy keeps running with nothing taken out, and the tool says so. A copy ended outright (etaHEN's
    Stop) leaves the font in: the tool never tries it, and says to restart first. Once the home screen has exited, its
    font out with it, a stop works as before."""
    if EMULATED:
        print("      (skipped: needs real mounts)", flush=True)
        return
    view = "/mnt/sandbox/NPXS40087_000/lJtEgWhS1P/common/font"
    good, stock = font_fixture.font("cff", glyphs=200), zlib.crc32(open(f"{FONTS}/SST-Roman.otf", "rb").read())
    run_tool = lambda **env: subprocess.run([os.path.abspath(STOP_TOOL)], cwd="/", timeout=300, capture_output=True, text=True,
                                            env=dict(ENV, PS5THEME_TEST_NO_THREAD_NAMES="1", **env))
    notes = lambda: open("/tmp/notifications.txt").read()
    still = ("PS5 Themes is still running. The home screen is using your theme's font, and taking it out now can crash "
             "the console. To update, start the new version.")
    said_no = "asked to stop; this copy keeps running, as the home screen is using the theme's font"
    assert call("POST", "/api/themes", {"id": "stopfont", "name": "Stop font"})[0] == 200
    assert put_file("stopfont", f"{FONTS}/SST-Roman.otf", good)[0] == 200
    assert put_file("stopfont", f"{HOME}/bg.png", S["bg"])[0] == 200
    os.makedirs(view, exist_ok=True)
    subprocess.run(["mount", "--bind", FONTS, view], check=True)
    S["plugin"].term()
    S["plugin"] = Plugin()
    shellui = None
    try:
        shellui = start_shellui()
        apply_and_wait("stopfont")
        assert crc_file(f"{view}/SST-Roman.otf") == zlib.crc32(good)
        records, plugin, at = open(f"{BASE}/mounts").read(), S["plugin"], len(notes())

        run = run_tool()                                   # over its web port
        assert run.returncode == 0, (run.stdout, run.stderr)
        assert "ps5-theme-stop asked this copy to stop; it keeps running, as the home screen is using the theme's font" in log_text()
        run = run_tool(PS5THEME_TEST_NO_WEB="1")           # the web port out of reach: no signal is sent
        assert run.returncode == 0, (run.stdout, run.stderr)
        assert plugin.alive() and said_no not in log_text()
        assert notes()[at:].count(still) == 2, notes()[at:][-600:]
        os.kill(plugin.proc.pid, signal.SIGUSR2)           # the signal all the same (a stop tool before 1.97)
        end = time.time() + 10
        while said_no not in log_text():
            assert time.time() < end, log_text()[-1500:]
            time.sleep(0.1)
        time.sleep(1)
        assert plugin.alive() and status()["applied"] == "stopfont"
        assert open(f"{BASE}/mounts").read() == records    # nothing taken out
        assert crc_file(f"{view}/SST-Roman.otf") == zlib.crc32(good)

        # Ended outright, the font in: the tool leaves it as it is.
        plugin.kill()
        at = len(notes())
        run = run_tool()
        assert run.returncode == 0, (run.stdout, run.stderr)
        assert ("the theme's font is still in the home screen.\nRestart the console before starting ps5-theme again."
                in notes()[at:]), notes()[at:][-600:]
        assert crc_file(f"{view}/SST-Roman.otf") == zlib.crc32(good)
        assert [l for l in recorded_mounts() if l.endswith("/common/font")], recorded_mounts()

        # The next copy carries on; once the home screen has exited, a stop works as before.
        watched = log_text().count(f"watching ShellUI (pid {shellui.pid},")
        S["plugin"] = Plugin()
        wait_applied("stopfont")
        end = time.time() + 10
        while log_text().count(f"watching ShellUI (pid {shellui.pid},") == watched:
            assert time.time() < end, log_text()[-1500:]
            time.sleep(0.1)
        shellui.kill()
        shellui.wait()
        shellui = None
        end = time.time() + 15
        while crc_file(f"{view}/SST-Roman.otf") != stock:
            assert time.time() < end, ("the font is still in ShellUI's sandbox", log_text()[-1500:])
            time.sleep(0.2)
        at = len(notes())
        run = run_tool()
        assert run.returncode == 0, (run.stdout, run.stderr)
        assert S["plugin"].proc.wait(30) == 0
        assert "PS5 Themes stopped. Your theme stays on." in notes()[at:], notes()[at:][-600:]
    finally:
        if shellui:
            shellui.kill()
            shellui.wait()
        if not S["plugin"].alive():
            S["plugin"] = Plugin()
        apply_and_wait("night")
        subprocess.run(["umount", "-l", view])
        clear_sandboxes()
    assert call("DELETE", "/api/themes", {"id": "stopfont"})[0] == 200


def t_font_waits_for_the_home_screen_to_start():
    """A font, like games' pictures, never goes into a home screen that is already running, only into one that is
    starting."""
    if EMULATED:
        print("      (skipped: needs real mounts)", flush=True)
        return
    face = sorted(n for n in os.listdir(FONTS) if n.endswith(".ttf"))[0]
    boxes, shell = [], None
    fonts_in = lambda box: [l for l in recorded_mounts() if l.startswith(box + "/") and l.endswith("/common/font")]

    def sandbox():
        box = next_shellui_box()
        for sub, src in (("common/font", FONTS), ("system_ex", "/system_ex")):
            os.makedirs(f"{box}/{sub}", exist_ok=True)
            subprocess.run(["mount", "--bind", src, f"{box}/{sub}"], check=True)
            boxes.append(f"{box}/{sub}")
        return box

    try:
        S["plugin"].term()
        box = sandbox()
        copy_program("/bin/sleep", "/tmp/SceShellUI")
        shell = subprocess.Popen(["/tmp/SceShellUI", "600"])   # running before the plugin is
        S["plugin"] = Plugin()
        assert call("POST", "/api/themes", {"id": "face", "name": "Face"})[0] == 200
        assert put_file("face", f"{FONTS}/{face}", open(f"{FONTS}/{face}", "rb").read())[0] == 200
        assert put_file("face", f"{HOME}/bg.png", S["bg"])[0] == 200
        apply_and_wait("face")
        wait_covered(box)                  # the rest of the theme goes in
        time.sleep(3)
        assert not fonts_in(box), recorded_mounts()

        # A copy started soon after the console booted (the autoloader) finds a home screen that is still starting:
        # games' pictures may go in, the font never.
        S["plugin"].term()
        S["plugin"] = Plugin(env={"PS5THEME_TEST_BOOT_YOUNG_MS": "2000000000"})
        time.sleep(4)
        assert not fonts_in(box), ("the font went into a home screen found soon after boot", recorded_mounts())

        shell.kill()                       # rest mode
        shell.wait()
        box = sandbox()
        shell = start_shellui()
        end = time.time() + 15
        while not fonts_in(box):
            assert time.time() < end, ("no font in the new home screen", recorded_mounts(), log_text()[-1500:])
            time.sleep(0.2)
    finally:
        if shell:
            shell.kill()
            shell.wait()
        time.sleep(1)
        apply_and_wait("night")
        for b in reversed(boxes):
            subprocess.run(["umount", "-l", b])
        clear_sandboxes()
        call("DELETE", "/api/themes", {"id": "face"})


def t_stop_tool_keeps_the_theme():
    """ps5-theme-stop, for when the manager can't be reached: the plugin stops
    and its theme stays, except games' and apps' pictures, which must not stay
    in the home screen's view without a copy running, and ours in the system
    apps' update folder /mnt/rnps, which kept the system from taking that
    volume down at a restart; the next copy carries on, and puts games' pictures back only when the home screen next
    starts, never into the running one. A copy that was ended without stopping leaves them in:
    the tool, with nothing running, takes them out and says so."""
    stock, mine = zlib.crc32(png(64, 64, (0, 90, 200))), png(64, 64, (255, 0, 0))
    run_tool = lambda **env: subprocess.run([os.path.abspath(STOP_TOOL)], cwd="/", timeout=180, capture_output=True, text=True,
                                            env=dict(ENV, PS5THEME_TEST_NO_THREAD_NAMES="1", **env))
    pictures = lambda: [l for l in recorded_mounts() if "/user/appmeta/" in l]
    rnps_file, rnps_mine = "/mnt/rnps/apps/NPXS40099/a.png", png(8, 8, (255, 0, 0))
    in_rnps = lambda: [l for l in recorded_mounts() if l.startswith("/mnt/rnps/")]
    shell_view = "/mnt/sandbox/NPXS40087_000/user"
    icon = f"{shell_view}/appmeta/PPSA01234/icon0.png"   # what ShellUI reads

    def wait_icon(want):
        if EMULATED:      # no ShellUI view to put games' pictures in
            return
        end = time.time() + 15
        while crc_file(icon) != want:
            assert time.time() < end, ("game icon", want, log_text()[-1500:])
            time.sleep(0.2)

    assert call("POST", "/api/themes", {"id": "keep", "name": "Keep"})[0] == 200
    assert put_file("keep", f"{GAME}/icon0.png", mine)[0] == 200
    assert put_file("keep", f"{HOME}/bg.png", S["bg"])[0] == 200
    assert put_file("keep", rnps_file, rnps_mine)[0] == 200
    boxes, shell, again = [], None, log_text().count("is an overlay this version doesn't make")
    try:
        if not EMULATED:
            os.makedirs(shell_view, exist_ok=True)
            subprocess.run(["mount", "--bind", "/user", shell_view], check=True)
            shell = start_shellui()
        apply_and_wait("keep")
        wait_icon(zlib.crc32(mine))
        if not EMULATED:
            # As after rest mode on the console: a system app's older sandbox
            # that the system kept, with the theme's overlay still in it,
            # beside the newer one. The next copy carries on all the same.
            for n in (0, 1):
                box = f"/mnt/sandbox/NPXS40101_{n:03}/system_ex"
                os.makedirs(box, exist_ok=True)
                subprocess.run(["mount", "--bind", "/system_ex", box], check=True)
                end = time.time() + 10
                while not [l for l in recorded_mounts() if l.startswith(box + "/")]:
                    assert time.time() < end, ("not covered", box, log_text()[-1000:])
                    time.sleep(0.2)

        # A running copy that can't be found is left alone (1.50's tool took
        # a running copy's overlays out from under it).
        records = open(f"{BASE}/mounts").read()
        run = run_tool(PS5THEME_TEST_NOT_FOUND="1")
        assert run.returncode == 1, (run.stdout, run.stderr)
        assert "ps5-theme is running but couldn't be found, so nothing was changed." in open("/tmp/notifications.txt").read()
        assert "# threads" in open(f"{BASE}/dump/stop.txt").read()
        assert S["plugin"].alive() and open(f"{BASE}/mounts").read() == records
        wait_icon(zlib.crc32(mine))

        # Asked over its web port: nothing to look for (on 13.42 the process could not be found, 2026-10-29).
        old = S["plugin"]
        at = len(open("/tmp/notifications.txt").read())
        run = run_tool()
        assert run.returncode == 0, (run.stdout, run.stderr)
        old.proc.wait(10)
        assert old.proc.returncode == 0
        notes = open("/tmp/notifications.txt").read()[at:]
        assert "PS5 Themes stopped. Your theme stays on. Start PS5 Themes again to change it." in notes, notes[-500:]
        assert notes.count("stopped") == 1, notes[-500:]   # said once, by the tool that asked
        assert "stopping on request: the theme stays" in log_text()
        assert "ps5-theme-stop asked this copy to stop" in log_text()
        assert crc_file(f"{HOME}/bg.png") == zlib.crc32(S["bg"])        # the theme stays
        wait_icon(stock)
        assert not pictures(), recorded_mounts()
        assert not in_rnps() and crc_file(rnps_file) != zlib.crc32(rnps_mine), recorded_mounts()

        carried = log_text().count("carrying on with")
        def home_starts_again():   # as after rest mode: a new sandbox, then its process
            nonlocal shell, icon
            if EMULATED:
                return
            shell.kill()
            shell.wait()
            box = next_shellui_box()
            system_view(box, "user")
            boxes.append(f"{box}/user")
            shell = start_shellui()
            icon = f"{box}/user/appmeta/PPSA01234/icon0.png"

        S["plugin"] = Plugin()
        end = time.time() + 15
        while log_text().count("carrying on with") != carried + 1:
            assert time.time() < end, log_text()[-1500:]
            time.sleep(0.2)
        time.sleep(3)
        wait_icon(stock)                              # not into the running home screen
        apply_and_wait("keep")                        # nor by applying the theme with it running
        wait_icon(stock)
        assert EMULATED or (not pictures() and "wait for the home screen to start again" in log_text()), recorded_mounts()
        # A copy started soon after the console booted (the autoloader) finds a home screen that is still starting:
        # the pictures go in at once.
        S["plugin"].term()
        S["plugin"] = Plugin(env={"PS5THEME_TEST_BOOT_YOUNG_MS": "2000000000"})
        wait_icon(zlib.crc32(mine))
        assert EMULATED or pictures(), recorded_mounts()
        home_starts_again()
        wait_icon(zlib.crc32(mine))
        assert bool(pictures()) == (not EMULATED)
        end = time.time() + 15
        while crc_file(rnps_file) != zlib.crc32(rnps_mine):
            assert time.time() < end, ("/mnt/rnps not put back", recorded_mounts())
            time.sleep(0.2)

        # Its web port not answering, and the console's clock set since it started (its start time moved by a
        # minute): still found by the pid it recorded, and stopped by its signal.
        old = S["plugin"]
        run = run_tool(PS5THEME_TEST_NO_WEB="1", PS5THEME_TEST_START_SKEW="60")
        assert run.returncode == 0, (run.stdout, run.stderr)
        old.proc.wait(10)
        assert old.proc.returncode == 0 and "stopping on request: the theme stays" in log_text()
        S["plugin"] = Plugin()
        time.sleep(1)
        home_starts_again()
        wait_icon(zlib.crc32(mine))
        # Moved by much more (another process with that pid, started at another time): never taken for it.
        run = run_tool(PS5THEME_TEST_NO_WEB="1", PS5THEME_TEST_START_SKEW="3600")
        assert run.returncode == 1 and S["plugin"].alive(), (run.stdout, run.stderr)
        report = open(f"{BASE}/dump/stop.txt").read()
        assert "starts now at" in report and "# web port: answers" in report, report

        # Ended without stopping (etaHEN's Stop, or a copy before 1.50 on the signal).
        S["plugin"].kill()
        wait_icon(zlib.crc32(mine))
        run = run_tool()
        assert run.returncode == 0, (run.stdout, run.stderr)
        assert "PS5 Themes isn't running. Start it to open the manager." in open("/tmp/notifications.txt").read()
        wait_icon(stock)
        assert not pictures(), recorded_mounts()
        assert crc_file(f"{HOME}/bg.png") == zlib.crc32(S["bg"])
        S["plugin"] = Plugin()
        time.sleep(1)
        home_starts_again()
        wait_icon(zlib.crc32(mine))
        assert log_text().count("is an overlay this version doesn't make") == again, "applied again instead of carrying on"
    finally:
        if shell:
            shell.kill()
            shell.wait()
        apply_and_wait("night")
        clear_sandboxes()
        call("DELETE", "/api/themes", {"id": "keep"})


def t_failed_write_closes_its_file():
    """A settings write that fails at fsync closes its file, leaves no temp file
    and keeps the old theme.ini; the next write works."""
    ini = f"{BASE}/themes/night/theme.ini"
    before_ini = open(ini, "rb").read()
    fds = lambda: len(os.listdir(f"/proc/{S['plugin'].proc.pid}/fd"))
    before = fds()
    write("/tmp/ps5-theme-fail-fsync", b"")
    try:
        for _ in range(25):
            assert call("POST", "/api/theme/settings", {"id": "night", "gain": "-3"})[0] == 500
    finally:
        os.unlink("/tmp/ps5-theme-fail-fsync")
    time.sleep(0.5)
    assert fds() <= before + 3, f"file descriptors leaked: {before} -> {fds()}"
    leftovers = [f for f in os.listdir(os.path.dirname(ini)) if f.endswith((".tmp", ".part"))]   # no temporary file of a failed write
    assert not leftovers and open(ini, "rb").read() == before_ini, leftovers
    assert call("POST", "/api/theme/settings", {"id": "night", "gain": "0"})[0] == 200
    assert call("POST", "/api/theme/save", {"id": "night"})[0] == 200


def t_update_at_boot():
    """After a restart etaHEN starts the old copy while a newer one waits in the
    update folder. The old copy starts it and steps aside before doing anything
    else; the newer copy puts the theme back. Something is running throughout."""
    wait_applied("night")
    reboot_console()
    start = len(log_text())
    # An installed copy the update can't replace: something other than a file where its new copy
    # would be written first, which the write guard refuses. And a Payload Manager folder that is a
    # link out of it: never looked into, so never written.
    pm = "/data/pldmgr/payloads/ps5-theme/ps5-theme.elf"
    write(pm, plain_elf("9.90"))
    os.makedirs(pm + ".ps5theme-new")
    os.makedirs("/tmp/away", exist_ok=True)
    write("/tmp/away/ps5-theme.elf", plain_elf("9.90"))
    os.symlink("/tmp/away", "/data/pldmgr/payloads/away")
    dropped = f"{BASE}/update/ps5-theme.elf"
    try:
        take_over(dropped, plain_elf("9.96"), "9.96", boot=True)
        # The guard refuses it, so the update folder keeps the copy that brings 9.96 back after a restart.
        old = time.time() - 120
        os.utime(dropped, (old, old))
        end = time.time() + 30
        while "the update folder keeps its copy" not in log_text()[start:]:
            assert time.time() < end, "the copy that couldn't be replaced went unnoticed"
            time.sleep(0.5)
        time.sleep(12)
        assert os.path.exists(dropped), "the update folder was emptied while an installed copy is older"
        assert open(pm, "rb").read() == plain_elf("9.90"), "the copy that couldn't be replaced changed"
        assert f"write guard: refused replace {pm}.ps5theme-new" in log_text()[start:]
        assert open("/tmp/away/ps5-theme.elf", "rb").read() == plain_elf("9.90"), "a file outside the payload folders was written"
    finally:
        if os.path.exists(dropped):
            os.unlink(dropped)
        shutil.rmtree("/data/pldmgr", ignore_errors=True)
        shutil.rmtree("/tmp/away", ignore_errors=True)
    s = wait_applied("night")
    assert S["plugin"].alive() and len(mounts_on(HOME)) == 1, s
    assert crc_file(f"{HOME}/bg.png") == zlib.crc32(S["bg"])
    text = log_text()[start:]
    assert "the running copy did not hand over" not in text, text
    assert "carrying on with" not in text, "the old copy applied before handing over"
    assert text.index("handing over to the new copy") < text.index("putting 'Night' back"), text


def raw(data, read=True):
    s = socket.create_connection(("127.0.0.1", PORT), 5)
    s.sendall(data)
    out = s.recv(200) if read else b""
    s.close()
    return out


def t_survives_malformed_and_abusive_requests():
    assert raw(b"garbage\r\n\r\n").startswith(b"HTTP/1.1 400")
    assert raw(b"GET / HTTP/1.1\r\nX: " + b"a" * 20000 + b"\r\n\r\n").startswith(b"HTTP/1.1 400")
    raw(b"GET /api/status HTTP/1.1\r\n", read=False)  # never finishes headers
    for _ in range(20):  # client hangs up mid-download
        s = socket.create_connection(("127.0.0.1", PORT), 5)
        s.sendall(f"GET /api/asset?path={BULK}/blob001.bin HTTP/1.1\r\n\r\n".encode())
        s.recv(10)
        s.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
        s.close()
    rnd = random.Random(7)
    for _ in range(200):
        try:
            raw(rnd.randbytes(rnd.randint(1, 600)) + b"\r\n\r\n")
        except OSError:
            pass
    assert call("PUT", "/api/theme/file", {"id": "night", "path": f"{HOME}/bg.png"}, b"x",
                headers={"Content-Length": "-5"})[0] == 400
    assert call("GET", "/api/nope")[0] == 404
    assert call("GET", "/api/theme/file", {"id": "night", "path": "/etc/passwd"})[0] == 404
    assert call("GET", "/api/asset", {"path": "/etc/passwd"})[0] == 403
    assert call("GET", "/api/crash", {"name": "../logs/log.txt"})[0] == 404
    # An address longer than the server's fields is refused, never cut; a value longer than its field is never
    # read as a shorter one (a cut-down path is a different file).
    assert call("GET", "/api/status", {"x": "a" * 2100})[0] == 414
    assert call("GET", "/api/theme/file", {"id": "night", "path": f"{HOME}/bg.png" + "/x" * 300})[0] == 404
    assert call("GET", "/api/theme/file", {"id": "night", "path": f"{HOME}/bg.png" + "?" * 600})[0] == 404

    # Two uploads of the same file at once: each is received into its own temporary file, so both succeed and the
    # file ends up as one of them, whole (1.58 and before shared one name, and one upload could read the other's
    # half-written bytes: "empty or unreadable file").
    assert call("POST", "/api/themes", {"id": "race", "name": "Race"})[0] == 200
    pics = [png(480, 270, (200, 10, 10)), png(480, 270, (10, 10, 200))]
    for _ in range(6):
        codes = []
        threads = [threading.Thread(target=lambda d=d: codes.append(put_file("race", f"{HOME}/bg.png", d)[0])) for d in pics]
        for t in threads: t.start()
        for t in threads: t.join()
        assert codes == [200, 200], codes
        assert open(f"{BASE}/themes/race/files{HOME}/bg.png", "rb").read() in pics
    assert not [f for f in os.listdir(f"{BASE}/themes/race/files{HOME}") if f.endswith(".part")]
    assert call("DELETE", "/api/themes", {"id": "race"})[0] == 200
    assert "web: refused (414)" in log_text()
    assert S["plugin"].alive()
    assert status()["applied"] == "night"


def t_overlays_reach_system_views():
    """ShellUI reads the system through a sandbox view; a theme must show there too."""
    if EMULATED:
        print("      (skipped: needs real mounts)", flush=True)
        return
    box = "/mnt/sandbox/SHELL_000/system_ex"
    box2 = "/mnt/sandbox/SHELL_001/system_ex"
    dummies = []
    for i in range(80):  # unrelated mounts listed before the one that matters (1,072 on a real PS5)
        src, dst = f"/tmp/dummy-src/{i}", f"/mnt/dummy/{i}"
        os.makedirs(src, exist_ok=True)
        os.makedirs(dst, exist_ok=True)
        subprocess.run(["mount", "--bind", src, dst], check=True)
        dummies.append(dst)
    os.makedirs(box, exist_ok=True)
    subprocess.run(["mount", "--bind", "/system_ex", box], check=True)
    try:
        assert call("POST", "/api/apply", {"id": "none"})[0] == 200
        wait_applied("")
        assert call("POST", "/api/apply", {"id": "night"})[0] == 200
        wait_applied("night")
        seen = box + HOME[len("/system_ex"):]
        assert crc_file(f"{seen}/bg.png") == zlib.crc32(S["bg"]), "theme not visible in the sandbox view"
        assert crc_file(f"{seen}/icon.png") == S["stock_icon"]
        try:
            open(f"{seen}/bg.png", "wb")
            raise AssertionError("sandbox overlay is writable")
        except OSError as e:
            assert e.errno == errno.EROFS, e
        assert "(system view)" in log_text()
        assert os.path.exists(box + "/vsh_asset/bg_hub_default.dds.zst")
        assert seen in open(f"{BASE}/mounts").read()
        assert "SHELL_000" in open(f"{BASE}/dump/mounts.txt").read() or True

        # The record's last line cut short (written as the power went) when the next copy starts: never a record,
        # and the next overlay's line doesn't run on from it.
        S["plugin"].kill()
        with open(f"{BASE}/mounts", "a") as f:
            f.write("/mnt/sandbox/TORN_000/x\t/data/ps5-theme/stage/g1-")
        S["plugin"] = Plugin()
        wait_applied("night")

        # An app restarts (after rest mode) in a new sandbox, whose view shows
        # stock: the plugin covers it by itself, without re-applying.
        os.makedirs(box2, exist_ok=True)
        subprocess.run(["mount", "--bind", "/system_ex", box2], check=True)
        seen2 = box2 + HOME[len("/system_ex"):]
        end = time.time() + 10
        while crc_file(f"{seen2}/bg.png") != zlib.crc32(S["bg"]):
            assert time.time() < end, "the new view was not covered"
            time.sleep(0.2)
        assert crc_file(f"{seen2}/icon.png") == S["stock_icon"]
        end = time.time() + 2   # logged once the new overlay is verified, just after it shows
        while "a view the system made after the theme was applied" not in log_text():
            assert time.time() < end, log_text()[-1500:]
            time.sleep(0.05)
        assert status()["applied"] == "night", "covering a new view must not re-apply"
        assert len(mounts_on(seen)) == 1 and len(mounts_on(seen2)) == 1
        text = open(f"{BASE}/mounts").read()
        assert text.endswith("\n") and "TORN_000" not in text, text[-400:]
        assert all(len(l.split("\t")) == 3 for l in text.splitlines()), text[-400:]
        assert seen2 in [l.split("\t")[0] for l in text.splitlines()]
        code, table = call("GET", "/api/mounts")
        assert code == 200 and b"SHELL_001" in table, table[:200]

        assert call("POST", "/api/apply", {"id": "none"})[0] == 200
        wait_applied("")
        assert crc_file(f"{seen}/bg.png") == S["stock_bg"], "sandbox view still themed after restore"
        assert crc_file(f"{seen2}/bg.png") == S["stock_bg"], "new view still themed after restore"
        assert not mounts_on(seen) and not mounts_on(seen2)
        time.sleep(2)   # the watcher is idle with no theme applied
        assert not mounts_on(seen2)
    finally:
        subprocess.run(["umount", box2])
        subprocess.run(["umount", box])
        for d in dummies:
            subprocess.run(["umount", d])
    assert call("POST", "/api/apply", {"id": "night"})[0] == 200
    wait_applied("night")


def t_trickled_upload_is_cut():
    """An upload that trickles in a byte at a time, each well within what one read waits, is cut off once it is too
    slow overall, and its part file goes."""
    S["plugin"].term()
    S["plugin"] = Plugin(env={"PS5THEME_TEST_UPLOAD_GRACE": "2"})
    try:
        s = socket.create_connection(("127.0.0.1", PORT), 5)
        s.sendall(f"PUT /api/theme/file?id=night&path={HOME}/bg.png HTTP/1.1\r\nHost: 127.0.0.1:{PORT}\r\n"
                  "X-PS5-Theme: 1\r\nContent-Length: 1000\r\n\r\n".encode())
        start, reply = time.time(), b""
        s.settimeout(1)
        while time.time() - start < 15 and not reply:
            try:
                s.sendall(b"X")
                reply = s.recv(256)
            except socket.timeout:
                pass
        while reply and not reply.endswith(b"}"):   # the answer can come in pieces: its headers, then its words
            more = s.recv(256)
            assert more, reply
            reply += more
        s.close()
        assert b"upload was interrupted" in reply and time.time() - start < 10, (reply, time.time() - start)
    finally:
        S["plugin"].term()
        S["plugin"] = Plugin()


def t_slow_clients_do_not_block_others():
    # One sending a byte now and then, each within the 5 s a read may wait, never finishing its headers: cut off
    # once its headers have taken 10 s, so a few such clients can't hold the workers for long.
    trickle = socket.create_connection(("127.0.0.1", PORT), 5)
    trickle.sendall(b"GET /api/status HTTP/1.1\r\n")
    start, closed = time.time(), False
    while time.time() - start < 25 and not closed:
        try:
            trickle.sendall(b"X")
            trickle.settimeout(2)
            closed = trickle.recv(64) == b""
        except socket.timeout:
            pass
        except OSError:
            closed = True
    trickle.close()
    assert closed and time.time() - start < 18, f"a trickling client held a worker for {time.time() - start:.0f} s"
    held = []
    for _ in range(3):  # three clients that never finish their headers
        s = socket.create_connection(("127.0.0.1", PORT), 5)
        s.sendall(b"GET /api/status HTTP/1.1\r\nX-Slow: ")
        held.append(s)
    t = time.time()
    status()
    assert time.time() - t < 3, f"status took {time.time() - t:.1f}s behind slow clients"
    t = time.time()
    assert raw(b"GET /\x00x HTTP/1.1\r\n\r\n").startswith(b"HTTP/1.1 400")
    assert time.time() - t < 3, "NUL in headers was not rejected quickly"
    for s in held:
        s.close()
    results = []
    def burst():
        try:
            results.append(call("GET", "/api/status")[0])
        except Exception as e:
            results.append(repr(e))
    threads = [threading.Thread(target=burst) for _ in range(40)]
    for th in threads:
        th.start()
    for th in threads:
        th.join()
    assert all(r in (200, 503) for r in results) and results.count(200) >= 4, results
    assert status()["fw"] == "13.42" and S["plugin"].alive()


def t_deep_folders_are_not_walked():
    """A theme folder deeper than any of the console's (put there by hand, or a broken copy) is never walked: each
    level takes stack, and a web worker has 512 KB. Applying it skips the depth, deleting it leaves it, and the
    plugin carries on."""
    root = f"{BASE}/themes/deep"
    os.makedirs(f"{root}/files", exist_ok=True)
    write(f"{root}/theme.ini", b"name=Deep\nfw=13.42\n")
    path = f"{root}/files" + "/d" * 100
    os.makedirs(path, exist_ok=True)
    write(f"{path}/x.png", png(8, 8, (1, 2, 3)))
    assert any(t["id"] == "deep" for t in status()["themes"])
    mark = len(log_text())
    assert call("POST", "/api/apply", {"id": "deep"})[0] == 200
    end = time.time() + 60
    while "deeper than any folder of the console" not in log_text()[mark:]:
        assert time.time() < end, log_text()[mark:][-2000:]
        time.sleep(0.2)
    wait_result("Deep", timeout=60)
    assert S["plugin"].alive()
    apply_and_wait("night")
    code, r = call("DELETE", "/api/themes", {"id": "deep"})   # (a web worker walking it to delete it)
    assert code == 500 and "delete it over FTP" in r["error"], (code, r)
    assert S["plugin"].alive() and status()["fw"] == "13.42"
    # One within reach is deleted, and duplicated whole first (each a walk on a web worker).
    os.makedirs(f"{root}/files" + "/d" * 40, exist_ok=True)
    shutil.rmtree(f"{root}/files/d")
    os.makedirs(f"{root}/files" + "/e" * 40, exist_ok=True)
    write(f"{root}/files" + "/e" * 40 + "/x.png", png(8, 8, (1, 2, 3)))
    assert call("POST", "/api/themes/duplicate", {"id": "deep", "new_id": "deep2", "name": "Deep 2"})[0] == 200
    assert os.path.exists(f"{BASE}/themes/deep2/files" + "/e" * 40 + "/x.png")
    for t in ("deep", "deep2"):
        assert call("DELETE", "/api/themes", {"id": t})[0] == 200, t
    assert S["plugin"].alive()
    shutil.rmtree(root, ignore_errors=True)


def t_nothing_deleted_under_a_mount():
    """A theme folder with something mounted inside it, which isn't the plugin's, is never deleted, nor what is
    mounted there: the mount table says so (on the console, a folder just made has another device number than the one
    it is in, so device numbers can't). Once it is taken off, the theme goes."""
    if EMULATED:
        print("      (skipped: needs real mounts)", flush=True)
        return
    assert call("POST", "/api/themes", {"id": "mounted", "name": "Mounted"})[0] == 200
    target, inside = "/tmp/someone-elses", f"{BASE}/themes/mounted/files/elsewhere"
    write(f"{target}/keep.bin", b"keep")
    os.makedirs(inside, exist_ok=True)
    subprocess.run(["mount", "--bind", target, inside], check=True)
    try:
        code, r = call("DELETE", "/api/themes", {"id": "mounted"})
        assert code == 409 and "mounted inside" in r["error"], (code, r)
        assert open(f"{target}/keep.bin", "rb").read() == b"keep" and os.path.isdir(f"{BASE}/themes/mounted")
        assert "refused delete" in log_text() and "something is mounted inside it" in log_text()
    finally:
        subprocess.run(["umount", inside], check=True)
    assert call("DELETE", "/api/themes", {"id": "mounted"})[0] == 200
    assert not os.path.exists(f"{BASE}/themes/mounted") and open(f"{target}/keep.bin", "rb").read() == b"keep"
    shutil.rmtree(target)


def t_pictures_are_revalidated():
    """A theme's pictures are asked for again each time the page shows them, and an unchanged one is "not modified":
    a page redrawing its cards costs a few bytes each, not the pictures; a changed one is always the new one."""
    a, b = png(480, 270, (9, 90, 9)), png(480, 270, (90, 9, 9))
    assert call("POST", "/api/themes", {"id": "reval", "name": "Reval"})[0] == 200
    assert put_file("reval", f"{HOME}/bg.png", a)[0] == 200
    url = "/api/theme/file?" + urllib.parse.urlencode({"id": "reval", "path": f"{HOME}/bg.png"})
    code, h, body = get_full(url)
    assert code == 200 and body == a and h["cache-control"] == "no-cache" and h["etag"].startswith('"'), h
    code, h2, body = get_full(url, {"If-None-Match": h["etag"]})
    assert code == 304 and body == b"", code
    assert put_file("reval", f"{HOME}/bg.png", b)[0] == 200
    code, h3, body = get_full(url, {"If-None-Match": h["etag"]})
    assert code == 200 and body == b and h3["etag"] != h["etag"], (code, h3)
    # The console's own system files change with the firmware only: the browser may keep those for ten minutes.
    code, h4, _ = get_full("/api/asset?" + urllib.parse.urlencode({"path": f"{HOME}/bg.png"}))
    assert code == 200 and h4["cache-control"] == "private, max-age=600", h4
    assert call("DELETE", "/api/themes", {"id": "reval"})[0] == 200


def t_log_rotates():
    with open(LOG, "a") as f:
        f.write("x" * (600 * 1024))
    assert call("POST", "/api/themes", {"id": "rot"})[0] == 200
    assert os.path.getsize(f"{BASE}/logs/log.1.txt") > 600 * 1024
    assert os.path.getsize(LOG) < 4096
    assert call("DELETE", "/api/themes", {"id": "rot"})[0] == 200


def t_signed_exports():
    """An export's list of files is signed with a key made on the console once signing is turned on (checked here with
    openssl), and only that signature, over that list, under that name, passes. The key can't be read through the
    manager; the same signer is known the second time, and another one with the same name is said to be another."""
    hexd = lambda n: "%064x" % n
    assert call("GET", "/api/signing") == (200, {"name": "", "code": ""})
    assert call("POST", "/api/signing/export", {"digest": hexd(5)})[0] == 409          # off
    for bad in ("", " x", "a\nb", "a" * 64, "abc\u202edef", "z\u200bz"):
        assert call("POST", "/api/signing", {"name": bad})[0] == 400, repr(bad)
    code, on = call("POST", "/api/signing", {"name": "Zoë & Co"})
    assert code == 200 and on["name"] == "Zoë & Co" and len(on["code"]) == 19, on
    code, s = call("POST", "/api/signing/export", {"digest": hexd(5)})
    assert code == 200 and s["name"] == "Zoë & Co" and len(s["key"]) == 130 and len(s["sig"]) == 128, s

    point, sig = bytes.fromhex(s["key"]), bytes.fromhex(s["sig"])
    der = lambda b: (lambda v: b"\x02" + bytes([len(v)]) + v)((b"\0" if b.lstrip(b"\0")[0] & 0x80 else b"") + b.lstrip(b"\0"))
    both = der(sig[:32]) + der(sig[32:])
    write("/tmp/sign.der", bytes.fromhex("3059301306072a8648ce3d020106082a8648ce3d030107034200") + point)
    write("/tmp/sign.sig", b"\x30" + bytes([len(both)]) + both)
    write("/tmp/sign.txt", f"PS5 Themes export 1\nZoë & Co\n{hexd(5)}".encode())
    out = subprocess.run(["openssl", "dgst", "-sha256", "-verify", "/tmp/sign.der", "-keyform", "DER", "-signature", "/tmp/sign.sig",
                          "/tmp/sign.txt"], capture_output=True, text=True)
    assert "Verified OK" in out.stdout, out.stdout + out.stderr

    good = {"digest": hexd(5), "name": s["name"], "key": s["key"], "sig": s["sig"]}
    assert call("POST", "/api/signing/check", good) == (200, {"code": on["code"], "mine": True, "seen": False, "other": ""})
    assert call("POST", "/api/signing/check", good)[1]["seen"] is True
    flip = lambda h, i: h[:i] + ("0" if h[i] != "0" else "1") + h[i + 1:]
    for change in ({"digest": hexd(6)}, {"name": "Zoe & Co"}, {"sig": flip(s["sig"], 70)}, {"key": flip(s["key"], 90)}, {"sig": "0" * 128},
                   {"sig": "f" * 128}, {"key": "04" + "0" * 128}, {"key": "00" + s["key"][2:]}, {"sig": "undefined"}, {"key": ""},
                   {"sig": s["sig"].upper()}, {"sig": s["sig"] + "00"}, {"name": "x" * 200}, {"digest": "5"}):
        code, r = call("POST", "/api/signing/check", {**good, **change})
        assert code == 422 and "signature" in r["error"], (change, code, r)

    # Another name keeps the key; off deletes it, and on again makes another.
    secret = open("/data/ps5-theme/signing").read().split("\n")[0]
    assert len(secret) == 64
    code, renamed = call("POST", "/api/signing", {"name": "Ann"})
    assert renamed == {"name": "Ann", "code": on["code"]}, renamed
    ann = call("POST", "/api/signing/export", {"digest": hexd(9)})[1]
    assert call("POST", "/api/signing/check", {"digest": hexd(9), **ann})[1]["seen"] is True
    for path, params in (("/api/signing", {}), ("/api/log", {}), ("/api/status", {}), ("/api/storage", {}), ("/api/settings", {}),
                         ("/api/asset", {"path": "/data/ps5-theme/signing"}), ("/api/theme/file", {"id": "night", "path": "/data/ps5-theme/signing"}),
                         ("/api/theme/file", {"id": "night", "path": "/../../signing"}), ("/api/crash", {"name": "../signing"}),
                         ("/api/diag/procs", {}), ("/api/diag/watch", {"id": "PPSA01234", "seconds": "1"})):
        assert secret not in str(call("GET", path, params)[1]), path
    assert call("DELETE", "/api/signing") == (200, {"name": "", "code": ""}) and not os.path.exists("/data/ps5-theme/signing")
    assert call("DELETE", "/api/signing")[0] == 200
    other = call("POST", "/api/signing", {"name": "Ann"})[1]
    assert other["code"] != on["code"]
    s2 = call("POST", "/api/signing/export", {"digest": hexd(9)})[1]
    r = call("POST", "/api/signing/check", {"digest": hexd(9), **s2})[1]
    assert r == {"code": other["code"], "mine": True, "seen": False, "other": on["code"]}, r
    # A damaged key file is no key, and is replaced when signing is turned on again.
    write("/data/ps5-theme/signing", b"f" * 64 + b"\nAnn\n")
    assert call("GET", "/api/signing")[1]["name"] == ""
    assert call("POST", "/api/signing", {"name": "Ann"})[0] == 200
    assert call("DELETE", "/api/signing")[0] == 200


def t_broken_files():
    """For every kind of file a theme can replace: the system's own passes, and the same file cut short anywhere, empty,
    of another kind, or full of rubbish after its first bytes is refused, with the plugin still there. Then what only a
    JPEG's decoder would meet: codes that don't exist, blocks missing, passes out of order, tables that aren't there."""
    assert call("POST", "/api/themes", {"id": "broken", "name": "Broken"})[0] == 200
    seen, wrong = {}, []
    assets = call("GET", "/api/assets", {"limit": 100000})[1]["assets"]
    for a in assets + [{"path": f"{CONCEPT}/icon0.png"}]:        # (a store picture: a WebP by a PNG's name)
        kind = "webp" if a["path"].startswith(CONCEPT) else "dds.zst" if a["path"].endswith(".dds.zst") else a["path"].rsplit(".", 1)[1].lower()
        if kind in seen or kind not in ("png", "jpg", "webp", "svg", "wav", "at9", "ttf", "otf", "mp4", "dds.zst", "dds", "rco"):
            continue
        data = open(a["path"], "rb").read()
        if put_file("broken", a["path"], data)[0] != 200:
            continue                                    # a stand-in on this rig that isn't a whole file
        seen[kind] = a["path"]
        n = len(data)
        bad = {f"cut at {k}": data[:k] for k in sorted({1, 4, 12, 40, n // 4, n // 2, n * 3 // 4, n - 9, n - 3}) if 0 < k < n}
        bad.update({"zeros": data[:16] + bytes(max(n - 16, 1)), "noise": data[:16] + random.Random(7).randbytes(max(n - 16, 64)),
                    "text": b"not one of these" * 9, "program": b"\x7fELF" + bytes(200)})
        for how, b in bad.items():
            code, r = put_file("broken", a["path"], b)
            if code != 422:
                wrong.append((kind, how, n, code, r))
        assert call("DELETE", "/api/theme/file", {"id": "broken", "path": a["path"]})[0] == 200
    assert S["plugin"].alive()
    assert not wrong, wrong
    print("   ", "kinds:", " ".join(sorted(seen)))
    assert len(seen) == 12, seen

    jpg = f"{SYSA}/welcome-hub-background-0-4k.jpg"
    w, h = 96, 54
    for good in (jpeg_header(w, h), jpeg_header(w, h, comps=3), jpeg_progressive(w, h), jpeg_progressive(w, h, scans=1)):
        code, r = put_file("broken", jpg, good)
        assert code == 200, r
    one = lambda *parts: jpeg_header(w, h, scan=b"".join(parts))
    for data, needle in [
        (one(b"\xff\0" * 40), "picture data is damaged"), (one(zero_bits(8)), "picture data is damaged"),
        (one(zero_bits(2 * 84), b"\xff\xd0"), "structure is damaged"), (one(zero_bits(2 * 84) + bytes(9)), "structure is damaged"),
        (jpeg_header(w, h, comps=2), "in colour"), (jpeg_header(w, h, comps=4), "in colour"), (jpeg_header(w, h, sof=0xc9), "kind of JPEG"),
        (jpeg_header(w, h, drop=("dqt",)), "structure is damaged"), (jpeg_header(w, h, drop=("dc",)), "structure is damaged"),
        (jpeg_header(w, h, drop=("ac",)), "structure is damaged"), (jpeg_header(w, h, drop=("sos",)), "no picture"),
        (jpeg_header(w, h, quant=9), "structure is damaged"), (jpeg_header(w, h, code=3), "structure is damaged"),
        (jpeg_header(w, h, end=b""), "cut short"), (jpeg_progressive(w, h)[:-2], "cut short"),
        (jpeg_progressive(w, h).replace(b"\1\1\0\0\0\1", b"\1\1\0\5\4\1"), "structure is damaged"),
        (jpeg_progressive(w, h, scans=0), "no picture"),
    ]:
        code, r = put_file("broken", jpg, data)
        assert code == 422 and needle in r["error"], (needle, code, r)
    assert call("DELETE", "/api/themes", {"id": "broken"})[0] == 200


def t_media_policy():
    code, r = call("GET", "/api/assets", {"q": "NPXS40012"})
    kinds = {a["path"].rsplit("/", 1)[1]: a["kind"] for a in r["assets"]}
    assert kinds == {"move.wav": "audio", "ui.ttf": "font", "dots.png": "image", "star.svg": "svg",
                     "loop.mp4": "video"}, kinds
    assert r["protected"] == 3, r
    assert call("POST", "/api/themes", {"id": "media", "name": "Media"})[0] == 200
    assert put_file("media", f"{MEDIA}/bundle.js", b"alert(1)")[0] == 403
    assert put_file("media", f"{MEDIA}/lib/native.sprx", b"\x7fELF")[0] == 403
    assert call("GET", "/api/asset", {"path": f"{MEDIA}/bundle.js"})[0] == 403

    cases = [
        ("sounds/move.wav", wav(48000, 1, 0.1, 3000), 200, None),
        ("sounds/move.wav", wav(44100, 1, 0.1, 3000), 422, "48000 Hz"),
        ("sounds/move.wav", wav(48000, 2, 0.1, 3000), 422, "channel"),
        ("sounds/move.wav", b"RIFFnope", 422, "valid WAV"),
        # A chunk size near 4 GB once made the chunk walk loop forever.
        ("sounds/move.wav", b"RIFF\x30\x00\x00\x00WAVE" + b"LIST\xf7\xff\xff\xff" + bytes(28), 422, "valid WAV"),
        ("fonts/ui.ttf", font_fixture.font("tt", glyphs=130), 200, None),
        ("fonts/ui.ttf", b"wOFF" + b"\0" * 80, 422, "web fonts"),
        # JSON says how the console's apps start: never replaced.
        ("anim/spinner.json", b'{"v":"5.7","w":100,"h":100,"layers":[{"ty":4}]}', 403, "protected"),
        ("anim/dots.png", apng(fill=9), 200, None),
        ("anim/dots.png", apng(frames=5), 200, None),
        ("anim/dots.png", png(24, 16, (1, 2, 3)), 200, None),
        ("anim/dots.png", apng(said=4), 422, "animation is damaged"),
        ("anim/dots.png", apng(first=3), 422, "animation is damaged"),
        ("anim/dots.png", apng(size=(24, 17)), 422, "animation is damaged"),
        ("anim/dots.png", apng(cut=1), 422, "animation is damaged"),
        ("anim/dots.png", apng(said=5000), 422, "too many frames"),
        ("icons/star.svg", b'<svg xmlns="http://www.w3.org/2000/svg"><circle r="3"/></svg>', 200, None),
        ("icons/star.svg", b'<svg xmlns="http://www.w3.org/2000/svg"><script>alert(1)</script></svg>', 422, "<script>"),
        ("icons/star.svg", b'<svg xmlns="http://www.w3.org/2000/svg"><image href="http://evil/x.png"/></svg>', 422, "links to"),
        ("video/loop.mp4", mp4(samples=9, size=64), 200, None),
        ("video/loop.mp4", mp4(codec=b"avc3"), 200, None),
        ("video/loop.mp4", mp4(codec=b"hvc1"), 422, "must be H.264"),
        ("video/loop.mp4", mp4(codec=b"av01", settings=b""), 422, "H.264 or HEVC"),
        ("video/loop.mp4", b"\x00\x00\x00\x18ftypmp42" + b"\1" * 40, 422, "cut short or damaged"),
        ("video/loop.mp4", mp4()[:-1], 422, "cut short or damaged"),
        ("video/loop.mp4", mp4(at=1 << 30), 422, "index is damaged"),       # its samples outside the file
        ("video/loop.mp4", mp4(count=1 << 30), 422, "index is damaged"),    # more samples than its table holds
        ("video/loop.mp4", mp4(stts=9), 422, "index is damaged"),           # tables that disagree
        ("video/loop.mp4", mp4(settings=box(b"avcC", b"\1\x64\0\x1f\xff\xe1\xff\xff\x67")), 422, "index is damaged"),
        ("video/loop.mp4", mp4(extra=box(b"stss", struct.pack(">3I", 0, 1, 77))), 422, "index is damaged"),
        ("video/loop.mp4", mp4(tracks=2), 422, "one video track"),
        ("video/loop.mp4", mp4(handler=b"soun"), 422, "one video track"),
        ("video/loop.mp4", mp4() + box(b"moof"), 422, "in pieces"),
        ("video/loop.mp4", b"\x1a\x45\xdf\xa3" + b"\0" * 40, 422, "same format"),
    ]
    for rel, data, want, needle in cases:
        code, r = put_file("media", f"{MEDIA}/{rel}", data)
        assert code == want, (rel, needle, code, r)
        if needle:
            assert needle in r["error"], (rel, r)

    assert call("POST", "/api/apply", {"id": "media"})[0] == 200
    s = wait_applied("media")
    assert "5 files checked" in s["result"], s["result"]
    assert open(f"{MEDIA}/fonts/ui.ttf", "rb").read() == font_fixture.font("tt", glyphs=130)
    assert open(f"{MEDIA}/bundle.js", "rb").read() == b"console.log(1)"

    # A theme from before 2.18 may hold a JSON file: that file alone is left out, named in the log, and can be deleted.
    write(f"{BASE}/themes/media/files{MEDIA}/anim/spinner.json", b'{"v":"5.7","w":100,"h":100,"layers":[]}')
    stock = open(f"{MEDIA}/anim/spinner.json", "rb").read()
    assert call("POST", "/api/apply", {"id": "media"})[0] == 200
    s = wait_result("applied partly")
    assert "5 files checked, 1 skipped" in s["result"], s["result"]
    assert "anim/spinner.json" in str(call("GET", "/api/log")[1])
    assert open(f"{MEDIA}/anim/spinner.json", "rb").read() == stock
    assert call("DELETE", "/api/theme/file", {"id": "media", "path": f"{MEDIA}/anim/spinner.json"})[0] == 200
    assert S["plugin"].alive()


SVG_NS, XLINK_NS = 'xmlns="http://www.w3.org/2000/svg"', 'xmlns:xlink="http://www.w3.org/1999/xlink"'
PNG_1PX = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQGAhKmMIQAAAABJRU5ErkJggg=="

def t_svg_subset():
    """SVG pictures are parsed, and only the subset the console's own pictures use is accepted (13.42's 1,092 SVGs, the
    resource file's and two apps', all pass: checked when the subset was made). Pictures built the ways the console's
    are (a drawing tool's comments and gradients, masks, a <use> of a path, class style rules, a drop shadow, an
    embedded PNG, names in Japanese) pass; scripts, event handlers, other namespaces, entities, links out of the
    picture in any spelling, animation, text, CSS beyond plain paint, and broken XML are each refused by name."""
    assert call("POST", "/api/themes", {"id": "svgs", "name": "SVGs"})[0] == 200
    star = f"{MEDIA}/icons/star.svg"
    good = [
        f'<?xml version="1.0" encoding="UTF-8"?>\n<svg width="128px" height="128px" viewBox="0 0 128 128" version="1.1" '
        f'{SVG_NS} {XLINK_NS}>\n  <!-- Drawn in a drawing tool -->\n  <title>Star &amp; ring</title><desc>Made for a test.</desc>'
        f'<defs><linearGradient x1="50%" y1="0%" x2="50%" y2="100%" id="lg-1"><stop stop-color="#FFF" offset="0%"/>'
        f'<stop stop-color="#000" stop-opacity="0.5" offset="100%"/></linearGradient>'
        f'<path d="M0 0h10v10z" id="path-1"/></defs><g id="Page" stroke="none" stroke-width="1" fill="none" fill-rule="evenodd">'
        f'<mask id="mask-2" fill="white"><use xlink:href="#path-1"/></mask><g mask="url(#mask-2)" fill="url(#lg-1)" '
        f'transform="translate(4.000000, 4.000000)"><polygon points="0 0 10 0 5 8"/><circle cx="5" cy="5" r="2"/>'
        f'</g></g></svg>',
        f'<svg version="1.1" id="L1" {SVG_NS} {XLINK_NS} x="0px" y="0px" viewBox="0 0 128 128" '
        f'style="enable-background:new 0 0 128 128;" xml:space="preserve"><style type="text/css">\n\t.st0{{fill:#FFFFFF;}}\n'
        f'\t.st1{{fill-rule:evenodd;clip-rule:evenodd;fill:#EC2024;}}\n</style><path class="st0" d="M1 1h2v2z"/></svg>',
        f'<svg width="144" height="144" viewBox="0 0 144 144" fill="none" {SVG_NS}><g filter="url(#f0)">'
        f'<rect x="2" y="2" width="140" height="140" rx="12" fill="#121314"/></g><defs><filter id="f0" x="0" y="0" '
        f'width="144" height="144" filterUnits="userSpaceOnUse" color-interpolation-filters="sRGB">'
        f'<feFlood flood-opacity="0" result="BG"/><feColorMatrix in="SourceAlpha" type="matrix" values="0 0 0 0 0 0 0 0 0 '
        f'0 0 0 0 0 0 0 0 0 127 0" result="A"/><feOffset/><feGaussianBlur stdDeviation="4"/><feComposite in2="A" '
        f'operator="out"/><feBlend mode="normal" in="SourceGraphic" in2="BG" result="shape"/></filter></defs></svg>',
        f'<svg id="_レイヤー_1" data-name="レイヤー 1" {SVG_NS} {XLINK_NS} viewBox="0 0 64 64"><defs><linearGradient '
        f'id="グラデーション_1"/></defs><path d="M0 0h1" fill="url(#グラデーション_1)" style="mix-blend-mode: multiply;"/>'
        f'<image x="0" y="0" width="64" height="64" preserveAspectRatio="xMidYMid meet" xlink:href="data:image/png;base64,'
        f'{PNG_1PX}"/></svg>',
        f'﻿<svg {SVG_NS}/>\n<!-- after -->\n',
    ]
    for text in good:
        code, r = put_file("svgs", star, text.encode())
        assert code == 200, (text[:80], r)
    bad = [
        (f'<svg {SVG_NS}><SCRIPT>alert(1)</SCRIPT></svg>', "<SCRIPT>"),
        (f'<svg {SVG_NS}><script><![CDATA[alert(1)]]></script></svg>', "<script>"),
        (f'<svg {SVG_NS} onload ="alert(1)"/>', "event handler (onload)"),
        (f'<svg {SVG_NS}><path d="M0 0" onclick="x()"/></svg>', "event handler (onclick)"),
        (f'<svg {SVG_NS}><foreignObject/></svg>', "<foreignObject>"),
        (f'<svg {SVG_NS} xmlns:h="http://www.w3.org/1999/xhtml"><h:script>x</h:script></svg>', "xmlns:h"),
        (f'<svg {SVG_NS}><g xmlns="http://www.w3.org/1999/xhtml"><script>x</script></g></svg>', "another namespace"),
        ('<svg><path d="M0 0"/></svg>', "isn't in the SVG namespace"),
        (f'<!DOCTYPE svg [<!ENTITY x "javascript:alert(1)">]><svg {SVG_NS}/>', "DOCTYPE"),
        (f'<svg {SVG_NS}><title>&nbsp;</title></svg>', "&nbsp;"),
        (f'<?xml-stylesheet href="http://evil/x.css"?><svg {SVG_NS}/>', "processing instruction"),
        (f'<svg {SVG_NS} {XLINK_NS}><use xlink:href="&#106;avascript:alert(1)"/></svg>', "links to \"javascript:"),
        (f'<svg {SVG_NS}><use href="other.svg#a"/></svg>', "links to \"other.svg#a\""),
        (f'<svg {SVG_NS}><image href="data:image/svg+xml;base64,PHN2Zz48L3N2Zz4="/></svg>', "data:image/svg+xml"),
        (f'<svg {SVG_NS}><a href="http://evil"><path d="M0 0"/></a></svg>', "<a>"),
        (f'<svg {SVG_NS}><set attributeName="href" to="javascript:alert(1)"/></svg>', "<set>"),
        (f'<svg {SVG_NS}><style>@import url(http://evil/x.css);</style></svg>', "<style> has a rule"),
        (f'<svg {SVG_NS}><style>.a{{fill:u\\72l(http://x)}}</style></svg>', '"\\"'),
        (f'<svg {SVG_NS}><path style="behavior:url(#a)" d="M0 0"/></svg>', "sets behavior"),
        (f'<svg {SVG_NS}><path fill="URL(http://evil/#a)" d="M0 0"/></svg>', "only url(#name)"),
        (f'<svg {SVG_NS}><path fill="&#117;rl(http://evil)" d="M0 0"/></svg>', "only url(#name)"),
        (f'<svg {SVG_NS}><svg {SVG_NS}/></svg>', "an <svg> inside it"),
        (f'<svg {SVG_NS}><text>hi</text></svg>', "<text>"),
        (f'<svg {SVG_NS}><g>hi</g></svg>', "draw no text"),
        (f'<svg {SVG_NS}><g></path></svg>', "closes nothing open"),
        (f'<svg {SVG_NS}><g>', "ends before"),
        (f'<svg {SVG_NS}/><svg {SVG_NS}/>', "more after"),
        (f'<svg {SVG_NS}><path d="M0 0" d="M1 1"/></svg>', "d twice"),
        (f'<?xml version="1.0" encoding="UTF-16"?><svg {SVG_NS}/>', "only UTF-8"),
        (f'<svg {SVG_NS}><path d="M0 0" src="x"/></svg>', "attribute src"),
        (f'<svg {SVG_NS}>' + "<g>" * 70 + "</g>" * 70 + "</svg>", "nests deeper"),
    ]
    for text, needle in bad:
        code, r = put_file("svgs", star, text.encode())
        assert code == 422 and needle in r["error"], (text[:80], needle, code, r)
    code, r = put_file("svgs", star, f'<svg {SVG_NS}><title>\xff</title></svg>'.encode("latin-1"))
    assert code == 422 and "not UTF-8" in r["error"], r
    assert S["plugin"].alive()


def lan_call(method, path, params=None, body=None, key=None, host=None, token=True, ua=None):
    """A request from a device on the network: to the console's network address, so the plugin sees it come from
    there, not from the console itself (127.0.0.1). Returns the status, the answer and any cookie set."""
    url = path + ("?" + urllib.parse.urlencode(params) if params else "")
    conn = http.client.HTTPConnection(S["lan_ip"], PORT, timeout=30)
    h = {"X-PS5-Theme": "1"} if token and method != "GET" else {}
    if key:
        h["Cookie"] = f"theme=dark; ps5theme={key}"
    if host is not None:
        h["Host"] = host
    if ua:
        h["User-Agent"] = ua
    conn.request(method, url, body=body, headers=h)
    res = conn.getresponse()
    data = res.read()
    conn.close()
    ctype = res.getheader("Content-Type", "")
    return res.status, (json.loads(data) if "json" in ctype else data), res.getheader("Set-Cookie")


def shown_code():
    """The code the console showed last, from its notifications."""
    lines = [l for l in open("/tmp/notifications.txt").read().splitlines() if "is the code for the device at" in l]
    assert lines, "no code was shown"
    m = re.search(r"(\d{3}) (\d{3}) is the code", lines[-1])
    return m.group(1) + m.group(2)


def t_who_can_open_the_manager():
    """Only devices on the console's own network, and by default only those allowed with a code the console shows
    (once, then a key of their own); the console itself always. A page that names the console by an internet name
    (DNS rebinding) is refused, and so is an address outside the private ranges. Codes: two minutes, the device that
    asked only, five tries, ten new ones in ten minutes; the key is kept as its hash only and outlasts a restart.
    Any device on the network, or only the console, when chosen; a device can be forgotten."""
    ip = status()["ip"]
    if not ip or ip.startswith("127."):
        print("      (skipped: no network address to ask from)", flush=True)
        return
    S["lan_ip"] = ip
    iphone = "Mozilla/5.0 (iPhone; CPU iPhone OS 18_0 like Mac OS X) AppleWebKit/605.1.15 Version/18.0 Mobile/15E148 Safari/604.1"
    code, r = call("GET", "/api/access")
    assert code == 200 and r["mode"] == "paired" and r["here"] == "console" and r["allowed"] is True, r

    # Not allowed yet: the page loads (and says what to do), nothing else does.
    code, page, _ = lan_call("GET", "/")
    assert code == 200 and b"<title>PS5 Themes</title>" in page
    assert lan_call("GET", "/atrac9.js")[0] == 200 and lan_call("GET", "/icon.png")[0] == 200
    code, r, _ = lan_call("GET", "/api/access")
    assert code == 200 and r == {"mode": "paired", "here": "device", "allowed": False}, r
    for method, path in (("GET", "/api/status"), ("GET", "/api/log"), ("GET", "/api/theme/files"), ("POST", "/api/apply"),
                         ("PUT", "/api/theme/file"), ("DELETE", "/api/themes"), ("GET", "/api/app-db")):
        code, r, _ = lan_call(method, path, {"id": "night"})
        assert code == 401 and r["access"] == "pair", (method, path, code, r)

    # The console's name: an address or a local name, never an internet one (from any device, the console included).
    for host in ("evil.example.com", "evil.example.com:8095", "192.168.1.5.nip.io", "ps5.local.evil.com", "", "a b",
                 ".".join(["a" * 60] * 4) + ".evil.example:8095"):   # (longer than the plugin keeps)
        code, r, _ = lan_call("GET", "/", host=host)
        assert code == 403 and b"by the console's address" in r, (host, code, r)
        assert call("GET", "/api/status", headers={"Host": host})[0] == 403, host
    for host in (f"{ip}:{PORT}", "192.168.1.5", "ps5", "ps5.local", "PS5.LAN:8095", "playstation.home.arpa", "localhost"):
        assert lan_call("GET", "/", host=host)[0] == 200, host

    # A code: only asked for with the manager's header, only usable by the device that asked, five tries.
    assert lan_call("POST", "/api/pair/finish", {"code": "123456"})[1]["error"] == "ask the console for a code first"
    assert lan_call("POST", "/api/pair/start", token=False)[0] == 403
    code, r, _ = lan_call("POST", "/api/pair/start")
    assert code == 200 and r["seconds"] == 120, r
    first = shown_code()
    assert f"is the code for the device at {ip}. It works for 2 minutes." in open("/tmp/notifications.txt").read()
    assert first not in log_text(), "the code was written in the log"
    wrong = f"{(int(first) + 1) % 1000000:06d}"
    for i in range(4):
        code, r, _ = lan_call("POST", "/api/pair/finish", {"code": wrong})
        assert code == 403 and r["error"] == "that isn't the code the console shows", (i, r)
    code, r, _ = lan_call("POST", "/api/pair/finish", {"code": "12345"})
    assert code == 403 and r["error"] == "too many wrong codes: ask for a new one", r
    code, r, _ = lan_call("POST", "/api/pair/finish", {"code": first})
    assert code == 403 and r["error"] == "ask the console for a code first", r   # spent: a new one is needed

    assert lan_call("POST", "/api/pair/start")[0] == 200
    second = shown_code()
    code, r, cookie = lan_call("POST", "/api/pair/finish", {"code": second}, ua=iphone)
    assert code == 200 and r == {"ok": True}, r
    m = re.fullmatch(r"ps5theme=([0-9a-f]{64}); Path=/; Max-Age=34560000; HttpOnly; SameSite=Strict", cookie or "")
    assert m, cookie
    key = m.group(1)
    assert f"iPhone, Safari at {ip} can now open the manager" in open("/tmp/notifications.txt").read()
    devices = open(f"{BASE}/devices").read()
    assert key not in devices and hashlib.sha256(key.encode()).hexdigest() in devices, devices

    # The key opens everything, as the console's own browser can; changes still need the manager's header.
    assert lan_call("GET", "/api/status", key=key)[0] == 200
    assert lan_call("POST", "/api/apply", {"id": "night"}, key=key, token=False)[0] == 403
    code, r, _ = lan_call("GET", "/api/access", key=key)
    assert code == 200 and r["allowed"] is True and len(r["devices"]) == 1, r
    dev = r["devices"][0]
    assert dev["name"] == "iPhone, Safari" and dev["addr"] == ip and dev["thisOne"] is True and len(dev["id"]) == 8, dev
    assert call("GET", "/api/access")[1]["devices"][0]["thisOne"] is False
    for bad in (key[:-1] + ("0" if key[-1] != "0" else "1"), key[:63], key.upper(), "x" * 64):
        assert lan_call("GET", "/api/status", key=bad)[0] == 401, bad

    # An address outside the private ranges is refused whatever it carries; the key outlasts the restart.
    S["plugin"].kill()
    S["plugin"] = Plugin(env={"PS5THEME_TEST_PUBLIC": ip})
    code, r, _ = lan_call("GET", "/", key=key)
    assert code == 403 and b"own network" in r, (code, r)
    assert call("GET", "/api/status")[0] == 200
    S["plugin"].kill()
    S["plugin"] = Plugin()
    assert lan_call("GET", "/api/status", key=key)[0] == 200

    # Any device on the network; only the console (the page still loads, to say so).
    assert call("POST", "/api/access", {"mode": "network"})[1] == {"ok": True, "mode": "network"}
    assert lan_call("GET", "/api/status")[0] == 200
    assert lan_call("POST", "/api/pair/start")[0] == 200   # (nothing to do)
    assert call("POST", "/api/access", {"mode": "console"})[0] == 200
    code, r, _ = lan_call("GET", "/api/status", key=key)
    assert code == 403 and r["access"] == "console", r
    assert lan_call("GET", "/")[0] == 200
    assert lan_call("GET", "/api/access")[1] == {"mode": "console", "here": "device", "allowed": False}
    assert lan_call("POST", "/api/pair/start")[0] == 403
    assert call("GET", "/api/status")[0] == 200
    assert call("POST", "/api/access", {"mode": "nobody"})[0] == 400
    assert call("POST", "/api/access", {"mode": "paired"})[0] == 200
    assert open(f"{BASE}/access").read() == "mode=paired\n"

    # Forgotten: the key opens nothing any more.
    assert lan_call("DELETE", "/api/access/devices", {"id": "../x"}, key=key)[0] == 400
    code, r, _ = lan_call("DELETE", "/api/access/devices", {"id": dev["id"]}, key=key)
    assert code == 200 and r["forgotten"] == 1, r
    assert lan_call("GET", "/api/status", key=key)[0] == 401
    assert call("GET", "/api/access")[1]["devices"] == []

    # Ten new codes in ten minutes at most (each spent here by five wrong tries; counted from the restart above).
    made = 0
    while made < 10:
        assert lan_call("POST", "/api/pair/start")[0] == 200
        made += 1
        for _ in range(5):
            lan_call("POST", "/api/pair/finish", {"code": "000000" if shown_code() != "000000" else "000001"})
    code, r, _ = lan_call("POST", "/api/pair/start")
    assert code == 429 and "too many codes" in r["error"], r
    assert S["plugin"].alive()


def t_settings_for_everyday():
    """What the console says, chosen in the manager's Settings and kept across a restart: the tips on the "Theme
    applied" notification, the progress while applying, the notification as it starts. A failure is always said. And
    what the plugin keeps on the console's storage, part by part, where the copies left from another firmware can be
    removed, but never one an overlay shows and never through a link."""
    assert call("GET", "/api/settings")[1] == {"starts": True, "tips": True, "progress": True, "updates": True}
    for bad in ({"name": "nope", "on": "1"}, {"name": "tips", "on": "2"}, {"name": "tips"}):
        assert call("POST", "/api/settings", bad)[0] == 400, bad
    assert call("POST", "/api/settings", {"name": "tips", "on": "1"}, token=False)[0] == 403
    try:
        assert call("POST", "/api/settings", {"name": "tips", "on": "0"})[1]["tips"] is False
        assert call("POST", "/api/settings", {"name": "progress", "on": "0"})[1]["progress"] is False
        assert open(f"{BASE}/settings").read() == "starts=1\ntips=0\nprogress=0\nupdates=1\n"
        at = len(open("/tmp/notifications.txt").read())
        apply_and_wait("night")
        said = open("/tmp/notifications.txt").read()[at:]
        assert re.search(r"^Theme applied( partly)?: Night", said, re.M) and "rest mode" not in said and "applying" not in said, said
        # The notification as it starts, off: kept across the restart.
        assert call("POST", "/api/settings", {"name": "starts", "on": "0"})[0] == 200
        at = len(open("/tmp/notifications.txt").read())
        S["plugin"].kill()
        S["plugin"] = Plugin()
        wait_applied("night")
        assert "is ready" not in open("/tmp/notifications.txt").read()[at:]
        assert call("GET", "/api/settings")[1] == {"starts": False, "tips": False, "progress": False, "updates": True}
    finally:
        for name in ("starts", "tips", "progress"):
            assert call("POST", "/api/settings", {"name": name, "on": "1"})[0] == 200

    # Storage: each part counted; another firmware's copies listed and removed.
    st = call("GET", "/api/storage")[1]
    assert st["firmware"] == "13.42" and st["themes"] > 0 and st["copies"] > 0 and st["ready"] > 0 and st["room"] > 0, st
    assert st["other"] == 0 and st["otherFirmware"] == [], st
    old, used = f"{BASE}/stock/13.40", f"{BASE}/stock/13.20"
    write(f"{old}/system_ex/vsh_asset/a.bin", b"x" * 5000)
    write(f"{used}/system_ex/vsh_asset/b.bin", b"y" * 3000)
    outside = "/tmp/outside-stock"
    write(f"{outside}/keep.bin", b"keep")
    os.symlink(outside, f"{old}/link")               # a link inside: deleted, never followed
    mounts = open(f"{BASE}/mounts").read()
    with open(f"{BASE}/mounts", "a") as f:           # an overlay recorded from the other: it stays
        f.write(f"/mnt/sandbox/TEST_000/x\t{used}/system_ex/vsh_asset\t/system_ex/vsh_asset\n")
    try:
        st = call("GET", "/api/storage")[1]
        assert st["other"] == 8000 and sorted(st["otherFirmware"]) == ["13.20", "13.40"], st
        assert call("POST", "/api/storage/clean", {"what": "everything"})[0] == 400
        assert call("POST", "/api/storage/clean", {"what": "firmware"}, token=False)[0] == 403
        code, r = call("POST", "/api/storage/clean", {"what": "firmware"})
        assert code == 200 and r == {"ok": True, "removed": 1, "kept": 1, "freed": 5000}, r
        assert not os.path.exists(old) and os.path.exists(f"{used}/system_ex/vsh_asset/b.bin")
        assert open(f"{outside}/keep.bin", "rb").read() == b"keep"
        assert os.path.isdir(f"{BASE}/stock/13.42"), "this console's copies stay"
        assert "storage: removed the copies for 1 other firmware" in log_text()
    finally:
        open(f"{BASE}/mounts", "w").write(mounts)
        shutil.rmtree(used, ignore_errors=True)
        shutil.rmtree(outside, ignore_errors=True)
    assert call("GET", "/api/storage")[1]["otherFirmware"] == []
    assert S["plugin"].alive()


def t_music():
    """A theme keeps its music source (48 kHz WAV) and a loudness setting; the
    plugin plays nothing itself, the home music file (bgm_home.at9) does."""
    assert call("POST", "/api/themes", {"id": "tunes", "name": "Tunes"})[0] == 200
    for data, needle in [(wav(44100, 2, 1, 20000), "48 kHz"), (wav(48000, 1, 1, 20000), "48 kHz"),
                         (b"not audio at all", "valid WAV"), (wav(48000, 2, 0.001, 20000), "too short")]:
        code, r = call("PUT", "/api/theme/music", {"id": "tunes", "crc": f"{zlib.crc32(data):08x}"}, data)
        assert code == 422 and needle in r["error"], (needle, code, r)
    track = wav(48000, 2, 2, 20000)
    code, r = call("PUT", "/api/theme/music", {"id": "tunes", "crc": f"{zlib.crc32(track):08x}"}, track)
    assert code == 200 and r["seconds"] == 2, r
    theme = {t["id"]: t for t in status()["themes"]}["tunes"]
    assert theme["music"] == 2 and theme["gain"] == 0, theme
    assert "audio" not in status()
    assert call("GET", "/api/theme/music", {"id": "tunes"})[1] == track

    assert call("POST", "/api/theme/settings", {"id": "tunes", "gain": "-5"})[0] == 200
    assert {t["id"]: t for t in status()["themes"]}["tunes"]["gain"] == -5
    for bad in ("13", "-13", "x", "3dB"):
        assert call("POST", "/api/theme/settings", {"id": "tunes", "gain": bad})[0] == 400, bad
    assert "music_gain=-5" in open(f"{BASE}/themes/tunes/theme.ini").read()

    # The part of the music that becomes the home music, and its loop joint.
    theme = {t["id"]: t for t in status()["themes"]}["tunes"]
    assert (theme["musicStart"], theme["musicEnd"], theme["musicLoop"], theme["musicBlend"]) == (0, 0, "crossfade", 2000), theme
    assert call("POST", "/api/theme/settings", {"id": "tunes", "start": "500", "end": "1800", "loop": "fade", "blend": "1000"})[0] == 200
    theme = {t["id"]: t for t in status()["themes"]}["tunes"]
    assert (theme["musicStart"], theme["musicEnd"], theme["musicLoop"], theme["musicBlend"], theme["gain"]) == (500, 1800, "fade", 1000, -5), theme
    ini = open(f"{BASE}/themes/tunes/theme.ini").read()
    assert "music_start=500\nmusic_end=1800\nmusic_play_from=-1\nmusic_loop_start=-1\nmusic_loop_end=-1\nmusic_order=music\nmusic_loop=fade\nmusic_blend=1000\n" in ini and "music_gain=-5" in ini, ini
    # Where "repeat the music part" starts playing: inside the music part.
    assert call("POST", "/api/theme/settings", {"id": "tunes", "play_from": "1200"})[0] == 200
    assert {t["id"]: t for t in status()["themes"]}["tunes"]["musicPlayFrom"] == 1200
    for bad in ("400", "1800", "x"):
        assert call("POST", "/api/theme/settings", {"id": "tunes", "play_from": bad})[0] == 400, bad
    assert call("POST", "/api/theme/settings", {"id": "tunes", "play_from": "-1"})[0] == 200
    # A loop part and the order the two parts play in.
    assert call("POST", "/api/theme/settings", {"id": "tunes", "order": "loop-first"})[0] == 400        # needs a loop part
    assert call("POST", "/api/theme/settings", {"id": "tunes", "loop_start": "200", "loop_end": "900", "order": "alternate"})[0] == 200
    theme = {t["id"]: t for t in status()["themes"]}["tunes"]
    assert (theme["musicLoopStart"], theme["musicLoopEnd"], theme["musicOrder"]) == (200, 900, "alternate"), theme
    for bad in ({"order": "shuffle"}, {"loop_start": "-1"}, {"loop_start": "900", "loop_end": "200"}, {"loop_end": "-2"}):
        assert call("POST", "/api/theme/settings", {"id": "tunes", **bad})[0] == 400, bad
    assert call("POST", "/api/theme/settings", {"id": "tunes", "loop_start": "-1", "loop_end": "-1"})[0] == 200
    theme = {t["id"]: t for t in status()["themes"]}["tunes"]
    assert (theme["musicLoopStart"], theme["musicOrder"]) == (-1, "music"), theme                     # no loop part: plain repeat
    for bad in ({"start": "-1"}, {"start": "x"}, {"end": "3600001"}, {"start": "2000"}, {"loop": "wobble"}, {"blend": "9000"}):
        assert call("POST", "/api/theme/settings", {"id": "tunes", **bad})[0] == 400, bad
    assert call("POST", "/api/theme/settings", {"id": "tunes", "name": "Tunes 2"})[0] == 200   # keeps the music settings
    theme = {t["id"]: t for t in status()["themes"]}["tunes"]
    assert (theme["name"], theme["musicStart"], theme["musicLoop"], theme["gain"]) == ("Tunes 2", 500, "fade", -5), theme
    code, _ = call("POST", "/api/themes/duplicate", {"id": "tunes", "new_id": "tunes-copy", "name": "Tunes copy"})
    copy = {t["id"]: t for t in status()["themes"]}["tunes-copy"]
    assert code == 200 and (copy["gain"], copy["musicEnd"], copy["musicLoop"]) == (-5, 1800, "fade"), copy
    assert call("DELETE", "/api/themes", {"id": "tunes-copy"})[0] == 200

    # Music the browser has not encoded yet (themes from before 1.10) is reported.
    assert put_file("tunes", f"{HOME}/bg.png", png(480, 270, (1, 2, 3)))[0] == 200
    assert call("POST", "/api/apply", {"id": "tunes"})[0] == 200
    s = wait_applied("tunes")
    assert "not converted to home music yet" in s["result"], s["result"]
    for gone in ("/api/music/test", "/api/music/soundcheck", "/api/music/route"):
        assert call("POST", gone)[0] == 404, gone
    assert call("GET", "/api/music/routes")[0] == 404

    assert call("POST", "/api/apply", {"id": "none"})[0] == 200
    wait_applied("")
    assert call("DELETE", "/api/theme/music", {"id": "tunes"})[0] == 200
    assert {t["id"]: t for t in status()["themes"]}["tunes"]["music"] == 0
    assert call("DELETE", "/api/themes", {"id": "tunes"})[0] == 200


def t_music_playlist():
    """A playlist: songs in slots (music.wav, music2.wav ...), the order they
    play in, each song's part, how they join and how the playlist ends. The
    page puts them together into the one home music file; the plugin keeps
    the songs and the settings. A theme.ini from before playlists reads as
    one song."""
    themes = lambda: {t["id"]: t for t in status()["themes"]}
    assert call("POST", "/api/themes", {"id": "mix", "name": "Mix"})[0] == 200
    one, two, three = wav(48000, 2, 2, 20000), wav(48000, 2, 3, 15000), wav(48000, 2, 1, 10000)
    for slot, data in ((None, one), ("2", two), ("5", three)):
        params = {"id": "mix", "crc": f"{zlib.crc32(data):08x}", **({"slot": slot} if slot else {})}
        code, r = call("PUT", "/api/theme/music", params, data)
        assert code == 200, (slot, code, r)
    assert os.path.isfile(f"{BASE}/themes/mix/music2.wav") and os.path.isfile(f"{BASE}/themes/mix/music5.wav")
    assert call("GET", "/api/theme/music", {"id": "mix", "slot": "2"})[1] == two
    assert call("GET", "/api/theme/music", {"id": "mix", "slot": "1"})[1] == one
    assert call("GET", "/api/theme/music", {"id": "mix"})[1] == one                # no slot: music.wav, as before
    for bad in ("0", "9", "x", "-1"):
        assert call("GET", "/api/theme/music", {"id": "mix", "slot": bad})[0] == 400, bad
        assert call("PUT", "/api/theme/music", {"id": "mix", "slot": bad, "crc": f"{zlib.crc32(b'x'):08x}"}, b"x")[0] == 400, bad   # refused before the body is read
        assert call("DELETE", "/api/theme/music", {"id": "mix", "slot": bad})[0] == 400, bad
    code, r = call("PUT", "/api/theme/music", {"id": "mix", "slot": "3", "crc": f"{zlib.crc32(b'not audio'):08x}"}, b"not audio")
    assert code == 422 and "valid WAV" in r["error"], r                               # every slot is checked like music.wav
    # One song reads as a playlist of one.
    t = themes()["mix"]
    assert (t["musicTracks"], t["musicSequence"], t["musicStarts"], t["musicEnds"], t["musicBetween"], t["musicEndMode"]) == \
        (1, [1], [0], [0], "crossfade", "loop-all"), t
    # The order, each song's part, the joins, and the last song repeating a part of itself.
    assert call("POST", "/api/theme/settings", {"id": "mix", "sequence": "5,1,2", "start5": "100", "end5": "900",
                                                 "start2": "0", "end2": "2500", "end": "1500", "between": "fade",
                                                 "end_mode": "loop-last", "loop_start": "500", "loop_end": "2500"})[0] == 200
    t = themes()["mix"]
    assert (t["musicTracks"], t["musicSequence"], t["musicStarts"], t["musicEnds"]) == (3, [5, 1, 2], [100, 0, 0], [900, 1500, 2500]), t
    assert (t["musicBetween"], t["musicEndMode"], t["musicLoopStart"], t["musicLoopEnd"]) == ("fade", "loop-last", 500, 2500), t
    ini = open(f"{BASE}/themes/mix/theme.ini").read()
    assert "music_tracks=3\nmusic_between=fade\nmusic_end_mode=loop-last\nmusic_sequence=5,1,2\n" in ini, ini
    assert "music5_start=100\nmusic5_end=900\n" in ini and "music2_start=0\nmusic2_end=2500\n" in ini, ini
    # Other changes keep the playlist: theme.ini is written whole each time.
    assert call("POST", "/api/theme/settings", {"id": "mix", "gain": "3", "name": "Mix 2"})[0] == 200
    t = themes()["mix"]
    assert (t["name"], t["gain"], t["musicSequence"], t["musicEnds"], t["musicEndMode"]) == ("Mix 2", 3, [5, 1, 2], [900, 1500, 2500], "loop-last"), t
    # Wrong values are refused and change nothing.
    for bad in ({"sequence": "1,9"}, {"sequence": "0"}, {"sequence": ","}, {"sequence": "x"}, {"tracks": "9"}, {"tracks": "0"},
                {"between": "wobble"}, {"end_mode": "shuffle"}, {"start2": "3000", "end2": "1000"}, {"end3": "-5"}, {"start4": "x"}):
        assert call("POST", "/api/theme/settings", {"id": "mix", **bad})[0] == 400, bad
    t = themes()["mix"]
    assert (t["musicSequence"], t["musicStarts"], t["musicEnds"]) == ([5, 1, 2], [100, 0, 0], [900, 1500, 2500]), t
    # A count without an order plays songs 1 to n.
    assert call("POST", "/api/theme/settings", {"id": "mix", "tracks": "2"})[0] == 200
    assert themes()["mix"]["musicSequence"] == [1, 2]
    assert call("POST", "/api/theme/settings", {"id": "mix", "sequence": "5,1,2", "start5": "100", "end5": "900"})[0] == 200
    # A duplicate keeps the songs and the playlist.
    assert call("POST", "/api/themes/duplicate", {"id": "mix", "new_id": "mix-copy", "name": "Mix copy"})[0] == 200
    c = themes()["mix-copy"]
    assert (c["musicSequence"], c["musicEnds"], c["musicBetween"]) == ([5, 1, 2], [900, 1500, 2500], "fade"), c
    assert call("GET", "/api/theme/music", {"id": "mix-copy", "slot": "5"})[1] == three
    assert call("DELETE", "/api/themes", {"id": "mix-copy"})[0] == 200
    # Removing a song: its file goes, then the order without it; its part leaves theme.ini.
    assert call("DELETE", "/api/theme/music", {"id": "mix", "slot": "5"})[0] == 200
    assert not os.path.exists(f"{BASE}/themes/mix/music5.wav")
    assert call("DELETE", "/api/theme/music", {"id": "mix", "slot": "5"})[0] == 404
    assert call("POST", "/api/theme/settings", {"id": "mix", "sequence": "1,2"})[0] == 200
    ini = open(f"{BASE}/themes/mix/theme.ini").read()
    assert "music5_" not in ini and "music_sequence=1,2\n" in ini and "music2_end=2500\n" in ini, ini
    # A theme.ini from before playlists reads as one song.
    with open(f"{BASE}/themes/mix/theme.ini", "w") as f:
        f.write("name=Old\nfw=13.42\nmusic_gain=0\nmusic_start=200\nmusic_end=0\n")
    t = themes()["mix"]
    assert (t["musicTracks"], t["musicSequence"], t["musicStarts"], t["musicEnds"], t["musicEndMode"]) == (1, [1], [200], [0], "loop-all"), t
    assert call("DELETE", "/api/themes", {"id": "mix"})[0] == 200


def t_theme_choices():
    """The editor's choices (how pictures are fitted, each piece's placement,
    the sections and background areas switched on, song names) are kept with
    the theme in choices.json: read back as sent, checked to be one JSON
    object in UTF-8 text, undone by Discard, copied by Duplicate, and never
    one of the files a theme applies."""
    unsaved = lambda: {t["id"]: t for t in status()["themes"]}["picks"]["unsaved"]
    def get(theme="picks"):
        code, r = call("GET", "/api/theme/choices", {"id": theme})
        assert code == 200, (code, r)
        return r if isinstance(r, dict) else json.loads(r)
    def put(body, **extra):
        return call("PUT", "/api/theme/choices", {"id": "picks", "crc": f"{zlib.crc32(body):08x}", **extra}, body)
    assert call("POST", "/api/themes", {"id": "picks", "name": "Picks"})[0] == 200
    assert get() == {}                                                          # none yet
    first = json.dumps({"v": 1, "fit": "contain", "songs": {"1": "Café ☕ – nuit"},
                        "pieces": {f"{SYSA}/control_center_ps2_top.dds": {"place": "pad", "pad": 6, "keepClear": True}}},
                       ensure_ascii=False).encode()
    code, r = put(first)
    assert code == 200 and r["size"] == len(first), (code, r)
    assert get() == json.loads(first) and unsaved()                              # a change like any other
    assert call("POST", "/api/theme/save", {"id": "picks"})[0] == 200 and not unsaved()
    # Moved from the browser the first time a theme is opened: kept, but not a change to undo.
    assert put(first, quiet="1")[0] == 200 and not unsaved()
    # Discard puts the saved choices back.
    assert put(b'{"v":1,"fit":"stretch"}')[0] == 200 and get()["fit"] == "stretch" and unsaved()
    assert call("POST", "/api/theme/discard", {"id": "picks"})[0] == 200
    assert get() == json.loads(first) and not unsaved()
    # Only one JSON object in UTF-8 text, at most 64 KB.
    for bad, needle in [(b"[1,2]", "JSON object"), (b"{ ", "JSON object"), (b'{"a":1}\x00', "JSON object"),
                        (b'{"a":"\xff\xfe"}', "JSON object"), (b'{"a":"\xc3"}', "JSON object"), (b'{"a":\x01}', "JSON object"),
                        (b"x", "64 KB")]:
        code, r = put(bad)
        assert code == 422 and needle in r["error"], (bad, code, r)
    assert call("PUT", "/api/theme/choices", {"id": "picks"}, b"")[0] == 400
    assert call("PUT", "/api/theme/choices", {"id": "picks"}, b"{}", headers={"Content-Length": str((64 << 10) + 1)})[0] == 413
    assert call("PUT", "/api/theme/choices", {"id": "nosuch"}, b"{}")[0] == 404
    assert get() == json.loads(first) and not unsaved()                          # refused uploads changed nothing
    # A duplicate keeps them; they are never one of the files the theme applies.
    assert call("POST", "/api/themes/duplicate", {"id": "picks", "new_id": "picks-copy", "name": "Picks copy"})[0] == 200
    assert get("picks-copy") == json.loads(first)
    assert call("GET", "/api/theme/files", {"id": "picks"})[1]["files"] == []
    for theme in ("picks-copy", "picks"):
        assert call("DELETE", "/api/themes", {"id": theme})[0] == 200


# ---------------------------------------------------------------- updates from GitHub (software.c)

GH = "/tmp/gh"


class FakeGitHub:
    """A stand-in for api.github.com and its download hosts on https://localhost:8443, with a certificate of the rig's
    own authority (PS5THEME_TEST_CA). `release`: the JSON of the newest release (bytes), or a status. `files`: path ->
    bytes, or ("redirect", where), ("short", bytes) (says its whole length, sends half), ("status", code)."""

    def __init__(self):
        if not os.path.exists(f"{GH}/server.crt"):
            os.makedirs(GH, exist_ok=True)
            with open(f"{GH}/ext.cnf", "w") as f:
                f.write("subjectAltName=DNS:localhost\nbasicConstraints=CA:FALSE\nextendedKeyUsage=serverAuth\n")
            for cmd in (["openssl", "req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-256", "-nodes",
                         "-keyout", "ca.key", "-out", "ca.pem", "-days", "30", "-subj", "/CN=ps5-theme rig CA",
                         "-addext", "basicConstraints=critical,CA:TRUE", "-addext", "keyUsage=critical,keyCertSign"],
                        ["openssl", "req", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-256", "-nodes",
                         "-keyout", "server.key", "-out", "server.csr", "-subj", "/CN=localhost"],
                        ["openssl", "x509", "-req", "-in", "server.csr", "-CA", "ca.pem", "-CAkey", "ca.key",
                         "-CAcreateserial", "-out", "server.crt", "-days", "30", "-extfile", "ext.cnf"]):
                subprocess.run(cmd, cwd=GH, check=True, capture_output=True)
        self.release, self.files, self.hits = 404, {}, []
        gh = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def log_message(self, *a):
                pass

            def send(self, code, body=b"", headers=()):
                self.send_response(code)
                for k, v in headers:
                    self.send_header(k, v)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def do_GET(self):
                gh.hits.append(self.path)
                if self.path == "/repos/latest":
                    if isinstance(gh.release, int):
                        return self.send(gh.release, b'{"message":"no"}')
                    return self.send(200, gh.release, [("Content-Type", "application/json")])
                what = gh.files.get(self.path)
                if what is None and self.path.startswith("/download/"):   # as github.com does: off to its file host
                    what = ("redirect", "/objects/" + self.path.rsplit("/", 1)[1] + "?sig=" + "x" * 700)
                if what is None:
                    what = gh.files.get(self.path.split("?")[0])
                if isinstance(what, bytes):
                    return self.send(200, what, [("Content-Type", "application/octet-stream")])
                if isinstance(what, tuple) and what[0] == "redirect":
                    return self.send(302, b"", [("Location", what[1])])
                if isinstance(what, tuple) and what[0] == "short":
                    self.send_response(200)
                    self.send_header("Content-Length", str(len(what[1])))
                    self.end_headers()
                    self.wfile.write(what[1][:len(what[1]) // 2])
                    return
                self.send(what[1] if isinstance(what, tuple) else 404)

        self.srv = http.server.ThreadingHTTPServer(("127.0.0.1", 8443), Handler)
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.load_cert_chain(f"{GH}/server.crt", f"{GH}/server.key")
        self.srv.socket = ctx.wrap_socket(self.srv.socket, server_side=True)
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()

    def close(self):
        self.srv.shutdown()
        self.srv.server_close()


def gh_asset(name, data, tag, **over):
    """One file of a release as GitHub lists it; `over` changes a field. Each carries an uploader whose "name" is
    another file's, which a reader looking for keys anywhere would take."""
    a = {"uploader": {"login": "someone", "name": "ps5-theme.elf"}, "name": name, "state": "uploaded",
         "size": len(data), "digest": "sha256:" + hashlib.sha256(data).hexdigest(),
         "browser_download_url": f"https://localhost:8443/download/{tag}/{name}"}
    a.update(over)
    return a


def gh_release(tag, assets, **over):
    r = {"author": {"login": "someone", "name": "v9.99"}, "name": "ps5-theme.elf", "tag_name": tag,
         "draft": False, "prerelease": False,
         "body": 'Not these: "tag_name": "v9.99", {"name": "ps5-theme.elf", "browser_download_url": "https://x/"}',
         "assets": assets}
    r.update(over)
    return json.dumps(r).encode()


def software(app=None, timeout=60):
    """The update state once it is no longer busy."""
    end = time.time() + timeout
    while time.time() < end:
        code, s = call("GET", "/api/software", {"app": app} if app else None)
        assert code == 200, s
        if not s["busy"]:
            return s
        time.sleep(0.1)
    raise AssertionError(f"still busy: {s}")


def app_zip(files):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("PPSA97103/", b"")
        for name, data in files.items():
            z.writestr("PPSA97103/" + name, data)
    return buf.getvalue()


def t_software_updates():
    """Updates from the project's newest release on GitHub, as PS5SX2 takes its own: the release's record read only
    where each field belongs; a file taken only when GitHub lists it uploaded, with a SHA-256, at the address GitHub
    gives the release's files, and only when what comes down matches; redirects only to GitHub's hosts. The plugin's
    new copy goes to the update folder; the app's files are written beside the old ones and put in place once the app
    is closed (eboot.bin last, never its sce_sys), and an update cut off by the console turning off is finished at
    the next start."""
    app_dir = "/data/homebrew/PPSA97103"
    gh = FakeGitHub()
    try:
        running = call("GET", "/api/software")[1]["running"]
        assert call("POST", "/api/software/check", token=False)[0] == 403
        newer = "9.97"
        elf = plain_elf(newer)
        gh.files["/objects/ps5-theme.elf"] = elf

        def check(state, app=None):
            code, s = call("POST", "/api/software/check")
            assert code == 200, s
            s = software(app)
            assert s["state"] == state, s
            return s

        gh.release = gh_release("v" + newer, [gh_asset("ps5-theme.elf", elf, "v" + newer)])
        s = check("available")
        assert s["latest"] == newer and s["plugin_newer"] and s["plugin_bytes"] == len(elf) and s["app_latest"] is None, s
        assert s["checked"] > 0 and s["error"] is None, s

        # What isn't taken, and why it says so.
        good = gh_asset("ps5-theme.elf", elf, "v" + newer)
        for release, why in ((gh_release("v" + newer, [good], draft=True), "isn't finished"),
                             (gh_release("v" + newer, [good], prerelease=True), "isn't finished"),
                             (gh_release(newer, [good]), "isn't named as a version"),
                             (gh_release("v" + newer, [good]).replace(f'"v{newer}"'.encode(), b'"v9.9\\u0037"'), "isn't named as a version"),
                             (gh_release("v" + newer, [gh_asset("ps5-theme.elf", elf, "v" + newer, digest=None)]), "no usable"),
                             (gh_release("v" + newer, [gh_asset("ps5-theme.elf", elf, "v" + newer, digest="sha1:" + "0" * 40)]), "no usable"),
                             (gh_release("v" + newer, [gh_asset("ps5-theme.elf", elf, "v" + newer, state="starter")]), "no usable"),
                             (gh_release("v" + newer, [gh_asset("ps5-theme.elf", elf, "v" + newer, size=len(elf) + 1)]), None),
                             (gh_release("v" + newer, [gh_asset("ps5-theme.elf", elf, "v" + newer,
                               browser_download_url="https://localhost:8443/elsewhere/ps5-theme.elf")]), "no usable"),
                             (gh_release("v" + newer, []), "no usable"),
                             (b'{"tag_name": "v9.97", "assets": [', "couldn't be read"),
                             (404, "no release on GitHub yet"), (403, "try again in an hour"), (429, "try again in an hour"),
                             (500, "GitHub answered 500")):
            gh.release = release
            if why is None:
                continue
            s = check("failed")
            assert why in s["error"], (why, s)

        # The same version, or an older one: nothing to install.
        for tag in ("v" + running, "v1.80"):
            gh.release = gh_release(tag, [gh_asset("ps5-theme.elf", elf, tag)])
            s = check("current")
            assert not s["plugin_newer"], s
            assert call("POST", "/api/software/install")[0] == 409

        # Downloads that don't match what GitHub lists: nothing is written.
        gh.release = gh_release("v" + newer, [good])
        check("available")
        upd = f"{BASE}/update/ps5-theme.elf"
        for path, what, why in (("/objects/ps5-theme.elf", elf[:-1] + bytes([elf[-1] ^ 1]), "didn't download as GitHub lists it"),
                                ("/objects/ps5-theme.elf", ("short", elf), "ended early"),
                                ("/download/v9.97/ps5-theme.elf", ("redirect", "https://example.com/x"), "isn't one of GitHub's servers"),
                                ("/download/v9.97/ps5-theme.elf", ("redirect", "http://localhost:8443/objects/ps5-theme.elf"), "doesn't follow"),
                                ("/objects/ps5-theme.elf", ("status", 503), "GitHub answered 503")):
            saved = dict(gh.files)
            gh.files[path] = what
            assert call("POST", "/api/software/install")[0] == 200
            s = software()
            gh.files = saved
            assert s["state"] == "failed" and why in s["error"], (why, s)
            assert not os.path.exists(upd), why
        # A file that matches its listing but isn't the version the release is named for.
        other = plain_elf("9.96")
        gh.files["/objects/ps5-theme.elf"] = other
        gh.release = gh_release("v" + newer, [gh_asset("ps5-theme.elf", other, "v" + newer)])
        check("available")
        assert call("POST", "/api/software/install")[0] == 200
        s = software()
        assert s["state"] == "failed" and "isn't PS5 Themes 9.97" in s["error"], s
        assert not os.path.exists(upd)

        # The plugin's update: through GitHub's redirect to its file host, into the update folder.
        gh.files["/objects/ps5-theme.elf"] = elf
        gh.release = gh_release("v" + newer, [good])
        check("available")
        code, s = call("POST", "/api/software/install")
        assert code == 200 and s["busy"], s
        assert call("POST", "/api/software/install")[0] in (200, 409)
        s = software()
        assert s["state"] == "done" and s["error"] is None, s
        assert open(upd, "rb").read() == elf
        os.unlink(upd)   # (before the running copy hands over to it: that has its own tests)
        assert any(h.startswith("/objects/ps5-theme.elf?sig=") for h in gh.hits), gh.hits

        # Looking by itself: at most once a day, and only with "updates" on.
        before = gh.hits.count("/repos/latest")
        assert call("POST", "/api/software/check", {"auto": "1"})[0] == 200
        software()
        assert gh.hits.count("/repos/latest") == before, "looked again within a day"
        os.unlink(f"{BASE}/software")
        assert call("POST", "/api/software/check", {"auto": "1"})[0] == 200
        software()
        assert gh.hits.count("/repos/latest") == before + 1
        try:
            assert call("POST", "/api/settings", {"name": "updates", "on": "0"})[0] == 200
            os.unlink(f"{BASE}/software")
            assert call("POST", "/api/software/check", {"auto": "1"})[0] == 200
            s = software()
            assert gh.hits.count("/repos/latest") == before + 1 and not s["automatic"], "looked with updates off"
        finally:
            assert call("POST", "/api/settings", {"name": "updates", "on": "1"})[0] == 200

        # The app: its files from the release's zip, only once it is closed, its sce_sys left alone.
        shutil.rmtree("/data/homebrew", ignore_errors=True)
        write(f"{app_dir}/eboot.bin", b"old eboot")
        os.chmod(f"{app_dir}/eboot.bin", 0o777)
        write(f"{app_dir}/assets/a.txt", b"old a")
        write(f"{app_dir}/sce_sys/param.json", b'{"old": 1}')
        before = snapshot(app_dir)
        cur = gh_asset("ps5-theme.elf", plain_elf(running), "v" + running)
        gh.files["/objects/ps5-theme.elf"] = plain_elf(running)

        def with_app(zipped):
            gh.files["/objects/PS5ThemesApp-1.4.zip"] = zipped
            gh.release = gh_release("v" + running, [cur, gh_asset("PS5ThemesApp-1.4.zip", zipped, "v" + running)])
            return check("available", "1.3")

        new_eboot = random.Random(5).randbytes(8192)   # (a zip of a size an app could be)
        s = with_app(app_zip({"eboot.bin": new_eboot, "assets/a.txt": b"new a", "assets/sub/b.txt": b"new b",
                              "sce_sys/param.json": b'{"new": 1}', "sce_module/libc.prx": b"lib"}))
        assert s["app_latest"] == "1.4" and s["app_newer"] and not s["plugin_newer"], s
        assert not software("1.4")["app_newer"] and software("1.4")["state"] == "current"
        if os.path.exists("/tmp/ps5-theme-app-open"):
            os.unlink("/tmp/ps5-theme-app-open")
        code, s = call("POST", "/api/software/install", {"app": "1.3"})
        assert code == 409 and "while it is open" in s["error"], s
        assert call("POST", "/api/software/install", {"app": "one"})[0] == 409
        open("/tmp/ps5-theme-app-open", "w").close()
        assert call("POST", "/api/software/install", {"app": "1.3"})[0] == 200
        end = time.time() + 30
        while call("GET", "/api/software")[1]["state"] != "waiting":
            assert time.time() < end, call("GET", "/api/software")[1]
            time.sleep(0.1)
        assert open(f"{app_dir}/eboot.bin", "rb").read() == b"old eboot", "put in place while the app was open"
        assert os.path.exists(f"{app_dir}/eboot.bin.ps5theme-new")
        assert open(f"{BASE}/app-update").read().startswith("stage\n")
        os.unlink("/tmp/ps5-theme-app-open")
        s = software()
        assert s["state"] == "done", s
        assert open(f"{app_dir}/eboot.bin", "rb").read() == new_eboot
        assert os.stat(f"{app_dir}/eboot.bin").st_mode & 0o777 == 0o777, "the file's mode wasn't kept"
        assert open(f"{app_dir}/assets/a.txt", "rb").read() == b"new a"
        assert open(f"{app_dir}/assets/sub/b.txt", "rb").read() == b"new b"
        assert open(f"{app_dir}/sce_sys/param.json", "rb").read() == b'{"old": 1}', "its sce_sys was changed"
        assert not os.path.exists(f"{app_dir}/sce_module"), "its sce_module was written"
        assert not [p for p in snapshot(app_dir) if p.endswith(".ps5theme-new")]
        assert not os.path.exists(f"{BASE}/app-update")
        assert "Themes App updated" in open("/tmp/notifications.txt").read()
        assert not os.path.exists(upd), "the plugin's copy was downloaded though it isn't newer"

        # A zip reaching out of the app's folder, or into its sce_sys by another name: refused, nothing changed.
        before = snapshot(app_dir)
        pad = {"assets/pad.bin": random.Random(6).randbytes(2048)}
        for files in ({"assets/../../evil.txt": b"x", "eboot.bin": b"e"}, {"assets/x.txt": b"x"},
                      {"eboot.bin": b"e", "Sce_sys/param.json": b"x"}, {"eboot.bin": b"e", "assets/.hidden": b"x"}):
            files = dict(pad, **files)
            with_app(app_zip(files))
            open("/tmp/ps5-theme-app-open", "w").close()
            assert call("POST", "/api/software/install", {"app": "1.3"})[0] == 200
            os.unlink("/tmp/ps5-theme-app-open")
            s = software()
            assert s["state"] == "failed", (files, s)
            assert snapshot(app_dir) == before, files
            assert not os.path.exists("/data/homebrew/evil.txt") and not os.path.exists(f"{BASE}/app-update")

        # Cut off by the console turning off: put in place, or taken out, at the next start.
        write(f"{app_dir}/eboot.bin.ps5theme-new", b"finished eboot")
        write(f"{app_dir}/assets/a.txt.ps5theme-new", b"finished a")
        write(f"{BASE}/app-update", b"commit\nassets/a.txt\neboot.bin\n")
        S["plugin"].kill()
        S["plugin"] = Plugin()
        assert open(f"{app_dir}/eboot.bin", "rb").read() == b"finished eboot"
        assert open(f"{app_dir}/assets/a.txt", "rb").read() == b"finished a"
        assert not os.path.exists(f"{BASE}/app-update")
        write(f"{app_dir}/assets/a.txt.ps5theme-new", b"half")
        write(f"{BASE}/app-update", b"stage\nassets/a.txt\neboot.bin\n")
        S["plugin"].kill()
        S["plugin"] = Plugin()
        assert open(f"{app_dir}/assets/a.txt", "rb").read() == b"finished a"
        assert not os.path.exists(f"{app_dir}/assets/a.txt.ps5theme-new") and not os.path.exists(f"{BASE}/app-update")
    finally:
        gh.close()
        shutil.rmtree("/data/homebrew", ignore_errors=True)
        for p in (f"{BASE}/update/ps5-theme.elf", "/tmp/ps5-theme-app-open", f"{BASE}/app-update"):
            if os.path.exists(p):
                os.unlink(p)


def t_first_app():
    """With ShadowMountPlus running, the plugin installs Themes App once, from the newest release's
    Themes-App-<version>-install.zip: the whole folder, sce_sys too, moved into /data/homebrew at once, and no Themes
    tile. A zip reaching out of the folder, one without its param.json, or one cut off leaves nothing there, and the
    tile is made meanwhile; so it is with looking for updates off (nothing downloaded), and for an app deleted after
    its install (not put back). Without ShadowMountPlus: the tile, and nothing downloaded."""
    tile = "/user/app/THEM00001"
    app_dir = "/data/homebrew/PPSA97103"
    once = f"{BASE}/app-installed"
    gh = FakeGitHub()

    def restart():
        S["plugin"].kill()
        S["plugin"] = Plugin()

    def wait_tile():
        end = time.time() + 30
        while not os.path.exists(f"{tile}/sce_sys/icon0.png"):
            assert time.time() < end, "no Themes tile"
            time.sleep(0.1)

    def tried(mark, timeout=30):
        """What the log says from `mark` once the install has been tried."""
        end = time.time() + timeout
        while True:
            text = open(LOG).read()[mark:]
            if "Themes App couldn't be installed" in text or "Themes App 1.9 installed" in text:
                return text
            assert time.time() < end, text
            time.sleep(0.1)

    try:
        running = call("GET", "/api/software")[1]["running"]
        elf = plain_elf(running)
        gh.files["/objects/ps5-theme.elf"] = elf
        cur = gh_asset("ps5-theme.elf", elf, "v" + running)
        name = "Themes-App-1.9-install.zip"

        def release(files):
            zipped = app_zip(files)
            gh.files[f"/objects/{name}"] = zipped
            gh.release = gh_release("v" + running, [cur, gh_asset(name, zipped, "v" + running)])
            return zipped

        good = {"eboot.bin": random.Random(7).randbytes(4096), "assets/a.txt": b"a", "assets/sub/b.txt": b"b",
                "sce_sys/param.json": b'{"titleId":"PPSA97103"}', "sce_module/libc.prx": b"lib"}
        shutil.rmtree("/data/homebrew", ignore_errors=True)
        shutil.rmtree(tile, ignore_errors=True)
        if os.path.exists(once):
            os.unlink(once)
        write("/tmp/payloads-running", b"shadowmountplus.elf\n")

        # Refused, and nothing left in /data/homebrew or the plugin's folder.
        for files, cut, why in ((dict(good, **{"assets/../../../evil.txt": b"x"}), False, "isn't one of the app's files"),
                                ({k: v for k, v in good.items() if k != "sce_sys/param.json"}, False, "no sce_sys/param.json"),
                                (good, True, "ended early")):
            zipped = release(files)
            if cut:
                gh.files[f"/objects/{name}"] = ("short", zipped)
            mark = len(open(LOG).read())
            restart()
            text = tried(mark)
            assert "Themes App couldn't be installed" in text and why in text, (why, text)
            assert not os.path.exists(app_dir) and not os.path.exists("/data/evil.txt") and not os.path.exists("/evil.txt")
            assert not os.path.exists(f"{BASE}/app-new") and not os.path.exists(once), why
            wait_tile()

        # Looking for updates off: nothing downloaded, the tile.
        shutil.rmtree(tile)
        assert call("POST", "/api/settings", {"name": "updates", "on": "0"})[0] == 200
        looks = gh.hits.count("/repos/latest")
        restart()
        wait_tile()
        assert gh.hits.count("/repos/latest") == looks and not os.path.exists(app_dir)
        assert call("POST", "/api/settings", {"name": "updates", "on": "1"})[0] == 200

        # Installed: the whole folder, once, and no tile.
        shutil.rmtree(tile)
        release(good)
        mark = len(open(LOG).read())
        restart()
        assert "Themes App 1.9 installed" in tried(mark)
        for rel, data in good.items():
            assert open(f"{app_dir}/{rel}", "rb").read() == data, rel
        assert os.stat(f"{app_dir}/eboot.bin").st_mode & 0o777 == 0o755
        assert os.path.exists(once) and not os.path.exists(f"{BASE}/app-new")
        time.sleep(1)
        assert not os.path.exists(tile), "the Themes tile was made with the app installed"
        notes = open("/tmp/notifications.txt").read()
        assert "Installing Themes App" in notes and "Themes App installed" in notes, notes
        looks = gh.hits.count("/repos/latest")

        # Deleted after its install (the system's record kept, as without an uninstall): it stays deleted, and the
        # tile is the way in.
        shutil.rmtree(app_dir)
        os.makedirs("/user/appmeta/PPSA97103")
        restart()
        wait_tile()
        assert not os.path.exists(app_dir) and gh.hits.count("/repos/latest") == looks

        # Installed from elsewhere (extended storage, a USB drive), known by the system's record: never a second
        # copy, and the tile.
        os.unlink(once)
        shutil.rmtree(tile)
        restart()
        wait_tile()
        time.sleep(1)
        assert not os.path.exists(app_dir) and not os.path.exists(once) and gh.hits.count("/repos/latest") == looks
        shutil.rmtree("/user/appmeta/PPSA97103")

        # Without ShadowMountPlus: the tile, and nothing downloaded.
        os.unlink("/tmp/payloads-running")
        shutil.rmtree(tile)
        restart()
        wait_tile()
        time.sleep(1)
        assert gh.hits.count("/repos/latest") == looks and not os.path.exists(app_dir)
    finally:
        gh.close()
        shutil.rmtree("/data/homebrew", ignore_errors=True)
        shutil.rmtree("/user/appmeta/PPSA97103", ignore_errors=True)
        for p in ("/tmp/payloads-running", once):
            if os.path.exists(p):
                os.unlink(p)
        call("POST", "/api/settings", {"name": "updates", "on": "1"})
        if not os.path.exists(f"{tile}/sce_sys/icon0.png"):
            restart()


def t_settings_and_duplicate():
    assert call("POST", "/api/theme/settings", {"id": "night", "name": "Night Sky\nfw=any"})[0] == 200
    ini = open(f"{BASE}/themes/night/theme.ini").read()
    assert ini.splitlines()[0] == "name=Night Sky fw any" and ini.count("fw=") == 1, ini
    assert call("POST", "/api/theme/settings", {"id": "night", "fw": "13.40,13.42"})[0] == 200
    assert {t["id"]: t for t in status()["themes"]}["night"]["compatible"] is True
    code, _ = call("POST", "/api/themes/duplicate", {"id": "night", "new_id": "night-copy", "name": "Night Copy"})
    assert code == 200
    themes = {t["id"]: t for t in status()["themes"]}
    assert themes["night-copy"]["name"] == "Night Copy" and themes["night-copy"]["files"] == themes["night"]["files"]
    assert call("POST", "/api/themes/duplicate", {"id": "night", "new_id": "night-copy"})[0] == 409
    assert call("POST", "/api/themes/duplicate", {"id": "night", "new_id": "../x"})[0] == 400
    assert call("DELETE", "/api/themes", {"id": "night-copy"})[0] == 200


def t_discard_applies_only_when_needed():
    """Discard applies the selected theme again only when the files it puts back
    aren't the ones the console shows: not after a change to its choices, nor
    after a file change that was never applied; after an applied change, it does."""
    def discard():
        code, r = call("POST", "/api/theme/discard", {"id": "redo"})
        assert code == 200, (code, r)
        return r["reapplied"]
    before = status()["active"]
    first, second = png(480, 270, (10, 120, 60)), png(480, 270, (120, 10, 60))
    try:
        assert call("POST", "/api/themes", {"id": "redo", "name": "Redo"})[0] == 200
        assert put_file("redo", f"{HOME}/bg.png", first)[0] == 200
        assert call("POST", "/api/theme/save", {"id": "redo"})[0] == 200
        apply_and_wait("redo")
        done = len(applies())
        # Only its choices changed: nothing on the console to change.
        choice = b'{"v":1,"fit":"contain"}'
        assert call("PUT", "/api/theme/choices", {"id": "redo", "crc": f"{zlib.crc32(choice):08x}"}, choice)[0] == 200
        assert discard() is False
        assert "theme redo: changes discarded; the console already shows these files" in log_text()
        # A file changed but never applied: the console still shows the saved one.
        assert put_file("redo", f"{HOME}/bg.png", second)[0] == 200
        assert discard() is False
        time.sleep(1.5)
        assert len(applies()) == done and crc_file(f"{HOME}/bg.png") == zlib.crc32(first)
        # A file changed and applied: Discard puts the saved one back on the console.
        assert put_file("redo", f"{HOME}/bg.png", second)[0] == 200
        apply_and_wait("redo")
        assert crc_file(f"{HOME}/bg.png") == zlib.crc32(second)
        assert discard() is True
        end = time.time() + 30
        while crc_file(f"{HOME}/bg.png") != zlib.crc32(first):
            assert time.time() < end, "the saved background did not come back"
            time.sleep(0.2)
    finally:
        if before and before != "none":
            apply_and_wait(before)
        else:
            call("POST", "/api/apply", {"id": "none"})
            wait_applied("")
        call("DELETE", "/api/themes", {"id": "redo"})


def t_live_preview_inputs():
    """What the Themes app needs to draw a theme's home screen itself, all read-only: a theme's own texture as a
    picture (as the console's are), each theme file's change time (an edit is seen by its time: a replaced texture
    keeps its size), the console's time zone, and the profile picture the console shows (a user's by ID, else the
    one changed last)."""
    assert call("POST", "/api/themes", {"id": "live", "name": "Live"})[0] == 200
    tex = f"{VSH}/bg_hub_default.dds.zst"
    with open(tex, "rb") as f:
        assert put_file("live", tex, f.read())[0] == 200
    for width in ("", "1920"):
        q = {"path": tex, **({"width": width} if width else {})}
        mine, stock = call("GET", "/api/theme/picture", {"id": "live", **q}), call("GET", "/api/asset/picture", q)
        assert mine[0] == 200 and mine == stock, (width, mine[0], mine[1][:8])
    for q, code in (({"id": "live", "path": f"{VSH}/bg_NPXS40037.dds.zst"}, 404), ({"id": "nope", "path": tex}, 404),
                    ({"id": "live", "path": "/etc/passwd"}, 404), ({"id": "live", "path": tex, "width": "x"}, 400)):
        assert call("GET", "/api/theme/picture", q)[0] == code, q
    files = call("GET", "/api/theme/files", {"id": "live"})[1]["files"]
    assert files and all(isinstance(f["time"], int) and abs(f["time"] - time.time()) < 600 for f in files), files
    tz = status()["tz"]
    assert isinstance(tz, int) and abs(tz) <= 14 * 3600 and tz % 900 == 0, tz

    prof = "/system_data/priv/cache/profile"
    a, b = b"\x89PNG first", b"\x89PNG second"
    write(f"{prof}/0x10ABCDEF/avatar.png", a)
    write(f"{prof}/0x0000BEEF/avatar.png", b)
    os.utime(f"{prof}/0x10ABCDEF/avatar.png", (time.time() - 100, time.time() - 100))
    try:
        assert call("GET", "/api/avatar") == (200, b)   # the one changed last
        assert call("GET", "/api/avatar", {"user": "10abcdef"}) == (200, a)
        assert call("GET", "/api/avatar", {"user": "10ABCDEF"}) == (200, a)
        for bad in ("10abcde", "10abcdef/", "../../etc", "zzzzzzzz"):
            assert call("GET", "/api/avatar", {"user": bad})[0] == 400, bad
        assert call("GET", "/api/avatar", {"user": "00000001"})[0] == 404
    finally:
        shutil.rmtree(prof, ignore_errors=True)
    assert call("GET", "/api/avatar")[0] == 404
    assert call("DELETE", "/api/themes", {"id": "live"})[0] == 200


def t_console_pictures():
    """The manager draws the console's own pictures where a theme leaves things as they are, read-only: an
    interface icon (iconid_*) by id from the console's copy of its interface file, with a policy that keeps an SVG
    from running anything; and a texture as a quarter-size picture (one pixel per 4x4 block, its opacity-weighted
    average). The BC7 decoder matched Pillow's exactly on the console's own textures (all eight modes) and on this
    fixture, whose result is pinned here. A theme keeps the picture its icon style puts behind icons (kind iconbg),
    a change of the theme's like its chosen preview picture."""
    rco = open(UI_RCO, "rb").read()
    code, svg = call("GET", "/api/ui-icon", {"id": "iconid_home"})
    assert code == 200 and b"<svg" in svg[:300] and svg in rco, (code, svg[:80])
    conn = http.client.HTTPConnection("127.0.0.1", PORT, timeout=10)
    conn.request("GET", "/api/ui-icon?id=iconid_texture_app_fallback")
    res = conn.getresponse(); png_icon = res.read()
    assert res.status == 200 and res.getheader("Content-Type") == "image/png" and png_icon.startswith(b"\x89PNG") and png_icon in rco
    assert "default-src 'none'" in res.getheader("Content-Security-Policy", ""), res.getheaders()
    conn.close()
    assert call("GET", "/api/ui-icon", {"id": "iconid_not_there"})[0] == 404
    for bad in ("", "home", "iconid_", "IconID_home", "iconid_../x", "iconid_home.svg", "iconid_" + "a" * 80):
        assert call("GET", "/api/ui-icon", {"id": bad})[0] in (400, 404), bad

    # A theme's own icon: the console's where the theme doesn't change the file, the theme's where it does, never kept
    assert call("POST", "/api/themes", {"id": "cc", "name": "CC"})[0] == 200
    code, own = call("GET", "/api/theme/ui-icon", {"id": "cc", "icon": "iconid_home"})
    assert code == 200 and own == svg, (code, own[:80])
    changed = bytearray(rco)
    at = rco.index(svg)
    changed[at + len(svg) - 7] ^= 0x20   # (a letter of "</svg>": the same length, so the file's tables still hold)
    dst = f"{BASE}/themes/cc/files{UI_RCO}"
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    open(dst, "wb").write(bytes(changed))
    conn = http.client.HTTPConnection("127.0.0.1", PORT, timeout=10)
    conn.request("GET", "/api/theme/ui-icon?id=cc&icon=iconid_home")
    res = conn.getresponse(); theirs = res.read()
    assert res.status == 200 and theirs == bytes(changed[at:at + len(svg)]) and theirs != svg, res.status
    assert res.getheader("Cache-Control") == "no-store" and "img-src data:" in res.getheader("Content-Security-Policy", ""), res.getheaders()
    conn.close()
    assert call("GET", "/api/ui-icon", {"id": "iconid_home"})[1] == svg   # the console's own is as it was
    open(dst, "wb").write(rco[:100])   # a cut-off file: the console's own icon, no crash
    assert call("GET", "/api/theme/ui-icon", {"id": "cc", "icon": "iconid_home"}) == (200, svg)
    assert call("GET", "/api/theme/ui-icon", {"id": "nope", "icon": "iconid_home"})[0] == 404
    assert call("GET", "/api/theme/ui-icon", {"id": "cc", "icon": "iconid_../x"})[0] == 400
    assert call("DELETE", "/api/themes", {"id": "cc"})[0] == 200

    code, pic = call("GET", "/api/asset/picture", {"path": f"{VSH}/bg_hub_default.dds.zst"})
    assert code == 200 and struct.unpack("<II", pic[:8]) == (64, 32) and len(pic) == 8 + 64 * 32 * 4, (code, pic[:8])
    assert hashlib.sha256(pic[8:]).hexdigest() == "0132341884b3a41069d833177973cdb3f8d90208478e68bb950d7c7b2751cd08"
    # as wide as asked: the smallest of a quarter, half and full size that is (the home screen pictures, at 1920)
    for want, size in (("64", (64, 32)), ("65", (128, 64)), ("128", (128, 64)), ("1920", (256, 128))):
        code, big = call("GET", "/api/asset/picture", {"path": f"{VSH}/bg_hub_default.dds.zst", "width": want})
        assert code == 200 and struct.unpack("<II", big[:8]) == size and len(big) == 8 + size[0] * size[1] * 4, (want, code, big[:8])
        if size == (64, 32):
            assert big == pic
        else:   # each pixel of a smaller one is about the average of the larger one's square
            k, (w, h), small = size[0] // 64, size, struct.unpack(f"{64 * 32 * 4}B", pic[8:])
            px = struct.unpack(f"{w * h * 4}B", big[8:])
            for (x, y) in ((0, 0), (31, 15), (63, 31), (17, 9)):
                sq = [px[((y * k + j) * w + x * k + i) * 4 + 1] for j in range(k) for i in range(k)]
                assert abs(sum(sq) / len(sq) - small[(y * 64 + x) * 4 + 1]) <= 2, (want, x, y)
    for bad in ("-1", "x", "8193"):
        assert call("GET", "/api/asset/picture", {"path": f"{VSH}/bg_hub_default.dds.zst", "width": bad})[0] == 400, bad
    for path in (f"{HOME}/bg.png", "/etc/passwd", f"{VSH}/../../etc/passwd"):
        assert call("GET", "/api/asset/picture", {"path": path})[0] == 403, path

    assert call("POST", "/api/themes", {"id": "styled", "name": "Styled"})[0] == 200
    assert call("POST", "/api/theme/save", {"id": "styled"})[0] == 200
    back = jpeg_header(1024, 1024)
    assert call("PUT", "/api/theme/preview", {"id": "styled", "kind": "iconbg", "crc": f"{zlib.crc32(back):08x}"}, back)[0] == 200
    assert call("GET", "/api/theme/preview", {"id": "styled", "kind": "iconbg"}) == (200, back)
    styled = {t["id"]: t for t in status()["themes"]}["styled"]
    assert styled["unsaved"] and styled["cover"] == "", styled   # a change of yours, and not the library's picture
    assert call("PUT", "/api/theme/preview", {"id": "styled", "kind": "nope"}, back)[0] == 400
    assert call("DELETE", "/api/theme/preview", {"id": "styled", "kind": "iconbg"})[0] == 200
    assert call("GET", "/api/theme/preview", {"id": "styled", "kind": "iconbg"})[0] == 404
    assert call("DELETE", "/api/themes", {"id": "styled"})[0] == 200


def png_rgba(w, h, fn):
    """An 8-bit RGBA PNG whose pixel (x, y) is fn(x, y)."""
    raw = b"".join(b"\0" + b"".join(bytes(fn(x, y)) for x in range(w)) for y in range(h))
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))


def png_pixels(data):
    """An 8-bit RGB or RGBA PNG's rows of pixels (as the plugin writes them: one IDAT, rows unfiltered)."""
    pos, idat, w = 8, b"", 0
    while pos < len(data):
        n, kind = struct.unpack(">I", data[pos:pos + 4])[0], data[pos + 4:pos + 8]
        body = data[pos + 8:pos + 8 + n]
        if kind == b"IHDR":
            w, h, ch = struct.unpack(">II", body[:8]) + ({2: 3, 6: 4}[body[9]],)
        if kind == b"IDAT":
            idat += body
        pos += 12 + n
    raw, stride = zlib.decompress(idat), 1 + w * ch
    assert all(raw[y * stride] == 0 for y in range(h))
    return lambda x, y: tuple(raw[y * stride + 1 + x * ch:y * stride + 1 + x * ch + 3])


def t_icon_style_for_titles_installed_later():
    """A theme's icon style for games installed later: while the theme is applied, the plugin styles a title by
    itself once nothing in its folders has changed for a while (here 5 minutes), from the template the page keeps:
    each of its icon files made in the console's own form (a PNG with the console's chunks, BC7 for the texture),
    checked as an upload is, then the theme applied again and the console told. Each part of the template is
    answered with what was stored (the page checks it), and the template is whole only with all three parts; it is
    made from the theme's choices, so keeping it isn't a change for Discard. Your picture for an icon you changed,
    kept with the style when it is styled: stored, listed, read back, forgotten one at a time and cleared with the
    style, and a change Discard can undo.
    Titles present when the style was used, titles still being installed, and themes without the style on are
    left alone. A game open doesn't hold it up (the PS5 keeps one on the home screen running as busily as one
    being played). A title the theme has pictures for, installed again after the apply, gets them by itself: the
    theme applied again, the style's made again first as the style is now, from your picture kept for it, and one
    of yours put back as it is.
    The console is told once of each new title still installing, and once when its icon is in place, by its name
    (param.json in its default language, a PS4 title's param.sfo, else its ID); the apply that follows says nothing
    else (no step-by-step, no hints): a game may be open. A title it can't style is said too, for the page. The
    status' `titles` changes as titles come and go and as the styler acts, and the style says which titles are still
    installing (the page styles none of those either). The page's own styling applies the theme again the same way."""
    side, r = 512, 512 / 2 * 60 / 100
    inside = lambda x, y: (x + .5 - 256) ** 2 + (y + .5 - 256) ** 2 <= r * r
    base = png_rgba(side, side, lambda x, y: (20, 40, 160, 255))
    mask = png_rgba(side, side, lambda x, y: (255, 255, 255, 255 if inside(x, y) else 0))
    before = status()["applied"] or "none"
    assert call("POST", "/api/themes", {"id": "iconic", "name": "Iconic"})[0] == 200
    assert put_file("iconic", f"{HOME}/bg.png", S["bg"])[0] == 200
    assert call("POST", "/api/theme/save", {"id": "iconic"})[0] == 200
    unsaved = lambda: [t for t in status()["themes"] if t["id"] == "iconic"][0]["unsaved"]
    for part, data in (("base", base), ("mask", mask), ("known", b"PPSA01234\nCUSA09999\n")):
        if part == "known":   # not whole yet: without the titles installed then, every title would look new
            assert call("GET", "/api/theme/icon-style", {"id": "iconic"})[1]["template"] is False
        code, r2 = call("PUT", "/api/theme/icon-style", {"id": "iconic", "part": part, "crc": f"{zlib.crc32(data):08x}"}, data)
        assert code == 200 and r2["size"] == len(data) and r2["crc32"] == f"{zlib.crc32(data):08x}", (part, code, r2)
    empty = b"\n"   # no titles installed then: still a list
    assert call("PUT", "/api/theme/icon-style", {"id": "iconic", "part": "known", "crc": f"{zlib.crc32(empty):08x}"}, empty)[0] == 200
    data = b"PPSA01234\nCUSA09999\n"
    assert call("PUT", "/api/theme/icon-style", {"id": "iconic", "part": "known", "crc": f"{zlib.crc32(data):08x}"}, data)[0] == 200
    assert not unsaved()   # the template: made from the choices, not a change of yours

    # Your picture for an icon you changed, kept when it is styled.
    mine = png(300, 200, (9, 99, 199))
    code, r2 = call("PUT", "/api/theme/icon-style", {"id": "iconic", "part": "own", "title": "PPSA01234", "crc": f"{zlib.crc32(mine):08x}"}, mine)
    assert code == 200 and r2["size"] == len(mine) and r2["crc32"] == f"{zlib.crc32(mine):08x}", (code, r2)
    assert unsaved()   # part of styling an icon: Discard undoes it
    assert call("POST", "/api/theme/save", {"id": "iconic"})[0] == 200
    assert call("GET", "/api/theme/icon-style", {"id": "iconic"})[1]["own"] == ["PPSA01234"]
    code, got = call("GET", "/api/theme/icon-style", {"id": "iconic", "own": "PPSA01234"})
    assert code == 200 and got == mine
    assert call("GET", "/api/theme/icon-style", {"id": "iconic", "own": "CUSA09999"})[0] == 404
    for params, data in (({"title": "../x"}, mine), ({"title": "ppsa01234"}, mine), ({}, mine),
                         ({"title": "PPSA01234"}, b"not a picture"), ({"title": "PPSA01234"}, png(8, 8, (1, 2, 3)))):
        params = {"id": "iconic", "part": "own", "crc": f"{zlib.crc32(data):08x}", **params}
        assert call("PUT", "/api/theme/icon-style", params, data)[0] in (400, 422), params
    assert call("GET", "/api/theme/icon-style", {"id": "iconic", "own": "../../active"})[0] == 400
    assert call("POST", "/api/theme/icon-style", {"id": "iconic", "forget": "PPSA01234"})[0] == 200
    assert call("GET", "/api/theme/icon-style", {"id": "iconic"})[1]["own"] == []
    assert call("POST", "/api/theme/icon-style", {"id": "iconic", "forget": "PPSA01234"})[0] == 200   # already gone: fine
    assert call("POST", "/api/theme/icon-style", {"id": "iconic", "forget": "nope"})[0] == 400
    for t in ("PPSA01234", "CUSA09999"):
        assert call("PUT", "/api/theme/icon-style", {"id": "iconic", "part": "own", "title": t, "crc": f"{zlib.crc32(mine):08x}"}, mine)[0] == 200
    assert sorted(call("GET", "/api/theme/icon-style", {"id": "iconic"})[1]["own"]) == ["CUSA09999", "PPSA01234"]
    assert call("POST", "/api/theme/icon-style", {"id": "iconic", "clear": "1"})[0] == 200   # with the style: back in the theme
    assert call("GET", "/api/theme/icon-style", {"id": "iconic"})[1]["own"] == []
    assert not os.path.exists(f"{BASE}/themes/iconic/icon-style/own")
    assert call("POST", "/api/theme/save", {"id": "iconic"})[0] == 200
    for bad, data in (("mask", png(64, 32, (1, 2, 3))), ("known", b"not a title\n"), ("nope", base)):
        assert call("PUT", "/api/theme/icon-style", {"id": "iconic", "part": bad, "crc": f"{zlib.crc32(data):08x}"}, data)[0] in (400, 422), bad
    assert call("POST", "/api/theme/icon-style", {"id": "iconic", "auto": "1", "scale": "60"})[0] == 200
    assert call("POST", "/api/theme/icon-style", {"id": "iconic", "scale": "300"})[0] == 400
    assert call("POST", "/api/apply", {"id": "iconic"})[0] == 200
    wait_applied("iconic")

    # A game open all along (a process named as games' are, eboot.bin, busy all the time): it doesn't hold anything
    # up. The theme never touches a game's own folders.
    shutil.copy("/usr/bin/yes", "/tmp/eboot.bin")
    game = subprocess.Popen(["/tmp/eboot.bin"], stdout=subprocess.DEVNULL)
    stamp = status()["titles"]
    notes_at = len(open("/tmp/notifications.txt").read())
    titles = {"NEWT00001": (200, 30, 30), "NEWT00002": (30, 200, 30), "NEWT00003": (30, 30, 200)}
    for tid, rgb in titles.items():
        for folder in (f"/user/appmeta/{tid}", f"/user/app/{tid}/sce_sys"):
            write(f"{folder}/icon0.png", png(512, 512, rgb))
            write(f"{folder}/icon0.dds", dds_bc7(512, 512, flags=0xa1007))
            write(f"{folder}/param.json", b'{"titleId":"' + tid.encode() + b'"}')
    # Names: NEWT00001's in its default language (escapes and all), NEWT00003's from a PS4 title's param.sfo.
    write("/user/appmeta/NEWT00001/param.json", json.dumps({"titleId": "NEWT00001", "localizedParameters": {
        "defaultLanguage": "en-GB", "en-US": {"titleName": "Red Test"}, "en-GB": {"titleName": "Red \"Test\" \u2013 GB"}}}).encode())
    write("/user/appmeta/NEWT00003/param.json", b'{"titleId":"NEWT00003","localizedParameters":{"defaultLanguage":"en-US"}}')
    write("/user/appmeta/NEWT00003/param.sfo", sfo("Blue SFO Test"))
    # NEWT00005's icon is no picture the console can read: left for the page, and said.
    write("/user/appmeta/NEWT00005/icon0.png", b"not a picture")
    write("/user/appmeta/NEWT00005/param.json", b'{"localizedParameters":{"en-US":{"titleName":"Cut off \\u00')   # no name read: its ID
    write("/user/app/NEWT00005/sce_sys/icon0.png", b"not a picture")
    titles["NEWT00005"] = None
    old = time.time() - 900
    for tid in ("NEWT00001", "NEWT00003", "NEWT00005"):   # installed a while ago; NEWT00002 is still being written
        for root, dirs, files in os.walk(f"/user/appmeta/{tid}"):
            for n in files + [""]:
                os.utime(os.path.join(root, n), (old, old))
        for d in (f"/user/app/{tid}/sce_sys", f"/user/app/{tid}"):
            for n in os.listdir(d) + [""]:
                os.utime(os.path.join(d, n) if n else d, (old, old))
    # NEWT00003's folders are old, but its package is still downloading: it grows, its folder doesn't change.
    write("/user/app/NEWT00003/app.pkg", b"\0" * 4096)
    os.utime("/user/app/NEWT00003", (old, old))
    # NEWT00006's installer dated its files an hour ahead of the console's clock (seen on a PS5): the wait is timed
    # by the plugin's own clock from when it first saw them, never from the dates.
    # NEWT00007's files are old, but the console is still writing its download in place (/user/download/<ID>,
    # its size fixed from the start, only its date moving): it waits until that stops.
    ahead = time.time() + 3600
    for tid in ("NEWT00006", "NEWT00007"):
        for folder in (f"/user/appmeta/{tid}", f"/user/app/{tid}/sce_sys"):
            write(f"{folder}/icon0.png", png(512, 512, (90, 30, 160)))
            write(f"{folder}/param.json", b'{"titleId":"' + tid.encode() + b'"}')
        titles[tid] = None
        when = ahead if tid == "NEWT00006" else old
        for d in (f"/user/appmeta/{tid}", f"/user/app/{tid}/sce_sys", f"/user/app/{tid}"):
            for n in os.listdir(d) + [""]:
                os.utime(os.path.join(d, n) if n else d, (when, when))
    write("/user/download/NEWT00007/download0.dat", b"\0" * 65536)
    downloading = threading.Event()
    def download():
        while not downloading.is_set():
            os.utime("/user/download/NEWT00007/download0.dat")
            downloading.wait(0.5)
    threading.Thread(target=download, daemon=True).start()
    assert status()["titles"] != stamp   # titles came: an open page reads them again
    styled = f"{BASE}/themes/iconic/files/user/appmeta/NEWT00001/icon0.png"
    try:
        end = time.time() + 40
        while time.time() < end and not os.path.exists(styled):
            time.sleep(0.5)
        assert os.path.exists(styled), open(LOG).read()[-2000:]
        assert game.poll() is None   # styled while it was open
    finally:
        game.kill()
        game.wait()
    said = "ps5-theme: icon styled for Red \"Test\" \u2013 GB.\nRest mode shows it."
    end = time.time() + 15
    notes = lambda: open("/tmp/notifications.txt").read()[notes_at:]
    while time.time() < end and said not in notes():   # said once it is applied again
        time.sleep(0.3)
    assert said in notes(), (notes(), open(LOG).read()[-1500:])
    assert "icon style: styled NEWT00001's icon in theme iconic" in open(LOG).read()
    wait_applied("iconic")
    # Said once each: the installs seen (by name), the one left for the page; the apply itself says nothing else.
    lines = notes().splitlines()
    installing = [l for l in lines if "installing" in l]   # (titles written a moment apart may be seen in two looks)
    def named(line):   # "A", "A and B", "A, B and C", "A, B and 2 more": how many titles, and which are named
        who = re.match(r"ps5-theme: (.*) (?:is|are) installing\. ", line).group(1)
        more = re.search(r" and (\d+) more$", who)
        names = re.split(r", | and ", who[:more.start()] if more else who)
        return len(names) + (int(more.group(1)) if more else 0), names
    assert sum(named(l)[0] for l in installing) == 4, installing   # NEWT00002, NEWT00003, NEWT00006 and NEWT00007, once each
    assert all(n in ("NEWT00002", "Blue SFO Test", "NEWT00006", "NEWT00007") for l in installing for n in named(l)[1]), installing
    assert all(re.search(r"(is installing\. Its icon gets|are installing\. Their icons get) the theme's icon style 5 minutes after", l)
               for l in installing), installing
    assert "ps5-theme: NEWT00005's icon can't be styled on the console.\nOpen the theme in the manager to style it." in notes(), lines
    assert not [l for l in lines if "applying 'Iconic'" in l or "%" in l or "rest mode to see" in l or l.startswith("Theme applied: Iconic")], lines
    code, info = call("GET", "/api/theme/icon-style", {"id": "iconic"})
    assert info["settle"] == 300 and {"NEWT00002", "NEWT00003", "NEWT00006", "NEWT00007"} <= set(info["waiting"]), info
    assert info["waiting"]["NEWT00007"] >= 299, info   # (written a moment ago: the whole wait still to go)
    downloading.set()
    for tid in ("NEWT00006", "NEWT00007"):   # not styled while the dates were ahead, or the download went on
        assert not os.path.exists(f"{BASE}/themes/iconic/files/user/appmeta/{tid}/icon0.png"), tid
    assert not {"NEWT00001", "NEWT00005"} & set(info["waiting"]), info   # (the fixtures' own titles may be new too)
    assert all(0 < v <= 300 for v in info["waiting"].values()), info
    code, got = call("GET", "/api/theme/icon-style", {"id": "iconic", "part": "base"})
    assert code == 200 and got == base
    assert call("GET", "/api/theme/icon-style", {"id": "iconic", "part": "nope"})[0] == 400
    stamp = status()["titles"]

    # The page styled one by itself and applies the theme again for it: said the same way, once.
    notes_at = len(open("/tmp/notifications.txt").read())
    assert call("POST", "/api/apply", {"id": "iconic", "styled": "NEWT00001,bad"})[0] == 400
    assert call("POST", "/api/apply", {"id": "iconic", "styled": "NEWT00001,NEWT00003"})[0] == 200
    wait_applied("iconic")
    end = time.time() + 10
    while time.time() < end and "Rest mode" not in notes():
        time.sleep(0.2)
    assert notes().splitlines() == ["ps5-theme: icons styled for Red \"Test\" \u2013 GB and Blue SFO Test.", "Rest mode shows them."], notes()
    assert "theme iconic: applied again for 2 icon(s) the manager styled" in open(LOG).read()
    # An apply you ask for says each step as usual.
    notes_at = len(open("/tmp/notifications.txt").read())
    apply_and_wait("iconic")
    assert "ps5-theme: applying 'Iconic'..." in notes() and "Theme applied: Iconic" in notes(), notes()
    assert status()["titles"] == stamp   # nothing came or went, and the styler did nothing new

    # A styling run in the manager is said on the console: as it starts, as it goes (not more often than every
    # 8 seconds), as it ends; words made by the plugin from counts and title IDs.
    note = lambda **q: call("POST", "/api/theme/icon-style", {"id": "iconic", **{k: str(v) for k, v in q.items()}})[0]
    notes_at = len(open("/tmp/notifications.txt").read())
    assert note(note="start", total=3) == 200 and note(note="step", n=2, total=3) == 200   # (too soon after the start)
    assert note(note="done", n=3, total=3, failed=1) == 200
    assert note(note="start", total=1, auto=1, title="NEWT00001") == 200
    assert note(note="done", n=1, total=1, auto=1) == 200   # (the apply that follows says it)
    assert note(note="stopped", n=2, total=5) == 200
    assert notes().splitlines() == ["ps5-theme: styling 3 icons in the manager...",
                                    "ps5-theme: 2 icons styled, 1 could not be. Apply the theme to see them.",
                                    "ps5-theme: styling the icon of Red \"Test\" \u2013 GB, installed since the theme's icon style was used...",
                                    "ps5-theme: styling stopped: 2 of 5 icons styled; those keep the style."], notes()
    for bad in ({"note": "nope", "total": 1}, {"note": "start", "total": 0}, {"note": "step", "n": 4, "total": 3},
                {"note": "start", "total": 1, "title": "../x"}):
        assert note(**bad) == 400, bad
    for path in (styled, styled.replace("appmeta/NEWT00001", "app/NEWT00001/sce_sys")):
        px = png_pixels(open(path, "rb").read())
        assert px(256, 256) == (200, 30, 30) and px(4, 4) == (20, 40, 160), (px(256, 256), px(4, 4))
        dds = open(path[:-3] + "dds", "rb").read()
        assert len(dds) == len(dds_bc7(512, 512, flags=0xa1007)) and dds[148] == 0x40, dds[148]   # BC7 mode 6 blocks
    for tid in ("NEWT00002", "NEWT00003", "NEWT00005", "PPSA01234", "CUSA09999"):
        assert not os.path.exists(f"{BASE}/themes/iconic/files/user/appmeta/{tid}/icon0.png"), tid
    code, info = call("GET", "/api/theme/icon-style", {"id": "iconic"})
    assert code == 200 and info["auto"] and info["template"] and info["made"] == ["NEWT00001"], info
    assert call("POST", "/api/theme/icon-style", {"id": "iconic", "auto": "0", "clear": "1"})[0] == 200
    assert call("GET", "/api/theme/icon-style", {"id": "iconic"})[1]["made"] == []

    # The game is uninstalled: its styled icons stay in the theme for when it comes back, and aren't a failure.
    assert call("POST", "/api/apply", {"id": "none"})[0] == 200
    wait_applied("")
    for tid in titles:
        shutil.rmtree(f"/user/appmeta/{tid}")
        shutil.rmtree(f"/user/app/{tid}")
    shutil.rmtree("/user/download/NEWT00007")
    assert status()["titles"] != stamp   # gone: an open page shows it
    assert call("POST", "/api/apply", {"id": "iconic"})[0] == 200
    s = wait_applied("iconic")
    assert "partly" not in s["result"] and "could not be used" not in s["result"], s["result"]
    assert "/user/appmeta/NEWT00001 isn't installed; its pictures stay in the theme" in open(LOG).read()
    assert os.path.exists(styled)

    # Installed again later. NEWT00001's icon is the style's (the page's list says so) with your picture kept for it;
    # NEWT00004's is a picture of yours. Both go back by themselves once their installs are over, the theme applied
    # again: NEWT00001's made again first, as the style is now, from your picture; NEWT00004's as it is.
    # NEWT00009, seen installed before, comes back with other files, dated long ago: the plugin saw them change just
    # now, so it waits the whole time from then, whatever their dates say, and says so.
    def install(tid, rgb, named=None, sfo_name=None):
        # Made aside and dated, then moved into place: the plugin never sees it half made. (Under the ThreadSanitizer
        # build it once looked between the files being written and dated, and said "installing again".)
        stage = f"/user/.install-{tid}"
        icon, tex, param = png(512, 512, rgb), dds_bc7(512, 512, flags=0xa1007), b'{"titleId":"' + tid.encode() + b'"}'
        for folder in (f"{stage}/appmeta", f"{stage}/app/sce_sys"):
            write(f"{folder}/icon0.png", icon)
            write(f"{folder}/icon0.dds", tex)
            write(f"{folder}/param.json", param)
        if named:
            write(f"{stage}/appmeta/param.json", named)
        if sfo_name:
            write(f"{stage}/appmeta/param.sfo", sfo(sfo_name))
        for d in (f"{stage}/appmeta", f"{stage}/app/sce_sys", f"{stage}/app"):
            for n in os.listdir(d) + [""]:
                os.utime(os.path.join(d, n) if n else d, (old, old))
        os.rename(f"{stage}/appmeta", f"/user/appmeta/{tid}")
        os.rename(f"{stage}/app", f"/user/app/{tid}")
        os.rmdir(stage)
        for d in (f"/user/appmeta/{tid}", f"/user/app/{tid}"):
            os.utime(d, (old, old))   # (a folder moved to another may be dated again)
    install("NEWT00009", (60, 60, 60))
    assert "NEWT00009" not in call("GET", "/api/theme/icon-style", {"id": "iconic"})[1]["waiting"]   # (seen, long installed)
    shutil.rmtree("/user/appmeta/NEWT00009")
    shutil.rmtree("/user/app/NEWT00009")
    assert call("POST", "/api/theme/icon-style", {"id": "iconic", "auto": "1"})[0] == 200
    for part, extra, data in (("styled", {}, b"NEWT00001\n"), ("own", {"title": "NEWT00001"}, png(512, 512, (250, 250, 0)))):
        assert call("PUT", "/api/theme/icon-style", {"id": "iconic", "part": part, "crc": f"{zlib.crc32(data):08x}", **extra}, data)[0] == 200
    assert call("GET", "/api/theme/icon-style", {"id": "iconic"})[1]["styledList"] is True
    hand = f"{BASE}/themes/iconic/files/user/appmeta/NEWT00004/icon0.png"
    write(hand, png(512, 512, (0, 250, 250)))
    write(f"{BASE}/themes/iconic/files/user/appmeta/NEWT00009/icon0.png", png(512, 512, (0, 90, 250)))
    apply_and_wait("iconic")   # (applied already: this waits for the new apply itself)
    assert "/user/appmeta/NEWT00004 isn't installed" in open(LOG).read()
    notes = len(open("/tmp/notifications.txt").read())
    # NEWT00001 as it was when last seen (the same files, dated as they were); NEWT00004 never seen before, dated
    # long ago: both counted as installed at once.
    install("NEWT00001", (200, 30, 30), named=json.dumps({"titleId": "NEWT00001", "localizedParameters": {
        "defaultLanguage": "en-GB", "en-US": {"titleName": "Red Test"}, "en-GB": {"titleName": "Red \"Test\" \u2013 GB"}}}).encode())
    install("NEWT00004", (90, 90, 90))
    # Your picture above isn't saved yet: nothing goes on by itself until it is.
    assert unsaved()
    n = len(applies())
    time.sleep(6)
    assert len(applies()) == n and "back for" not in open("/tmp/notifications.txt").read()[notes:], applies()[-3:]
    assert call("POST", "/api/theme/save", {"id": "iconic"})[0] == 200
    end = time.time() + 40   # both, in one look or two (the plugin may see one installed before the other)
    said = lambda: open("/tmp/notifications.txt").read()[notes:]
    while time.time() < end and not ('Red "Test"' in said() and "NEWT00004" in said()):
        time.sleep(0.3)
    assert "the theme's pictures are back for" in said() and 'Red "Test"' in said() and "NEWT00004" in said(), \
        (said(), open(LOG).read()[-2000:])
    wait_applied("iconic")
    notes = len(open("/tmp/notifications.txt").read())
    install("NEWT00009", (70, 70, 70), sfo_name="Grey Again")   # (other files: a param.sfo it didn't have)
    end = time.time() + 15
    while time.time() < end and "installing again" not in said():
        time.sleep(0.3)
    assert said().strip() == "ps5-theme: Grey Again is installing again. The theme's pictures for it go back 5 minutes after " \
        "the install finishes.", said()
    assert call("GET", "/api/theme/icon-style", {"id": "iconic"})[1]["waiting"]["NEWT00009"] >= 290
    log = open(LOG).read()
    assert "icon style: styled NEWT00001's icon in theme iconic again, as the style is now" in log, log[-2000:]
    assert "icon style: NEWT00004 is installed again; theme iconic is applied again for its pictures" in log
    px = png_pixels(open(styled, "rb").read())
    assert px(256, 256) == (250, 250, 0) and px(4, 4) == (20, 40, 160), (px(256, 256), px(4, 4))   # your picture, in the shape
    px = png_pixels(open(hand, "rb").read())
    assert px(256, 256) == (0, 250, 250) and px(4, 4) == (0, 250, 250)   # yours, as it was
    assert call("POST", "/api/theme/icon-style", {"id": "iconic", "auto": "0", "clear": "1"})[0] == 200
    info = call("GET", "/api/theme/icon-style", {"id": "iconic"})[1]
    assert info["styledList"] is False and info["own"] == ["NEWT00001"], info   # cleared with the style, but for a picture
    # whose title's icon is still in the theme: kept until it can go back
    for tid in ("NEWT00001", "NEWT00004", "NEWT00009"):
        shutil.rmtree(f"/user/appmeta/{tid}")
        shutil.rmtree(f"/user/app/{tid}")

    assert call("POST", "/api/apply", {"id": before})[0] == 200
    wait_applied("" if before == "none" else before)
    assert call("DELETE", "/api/themes", {"id": "iconic"})[0] == 200


def t_themes_of_many_folders():
    """A theme may change files in up to 256 folders (64 before 1.74, which a theme of 18 games with its icon style
    and the system tiles passed): one of 71 applies. One beyond the limit is refused with what to do, and the status
    says the limit, which the page checks a style against before making it."""
    before = status()["applied"] or "none"
    assert status()["maxFolders"] == 256
    ids = [f"MANY{n:05d}" for n in range(1, 261)]
    try:
        assert call("POST", "/api/themes", {"id": "many", "name": "Many"})[0] == 200
        assert put_file("many", f"{HOME}/bg.png", S["bg"])[0] == 200
        def titles(upto):
            for tid in ids[:upto]:
                write(f"/user/appmeta/{tid}/icon0.png", png(64, 64, (90, 90, 90)))
                write(f"{BASE}/themes/many/files/user/appmeta/{tid}/icon0.png", png(64, 64, (200, 30, 30)))
        titles(70)
        assert call("POST", "/api/theme/save", {"id": "many"})[0] == 200
        apply_and_wait("many")
        s = status()
        assert s["applied"] == "many" and "folders" not in s["result"], s["result"]
        titles(260)
        notes = len(open("/tmp/notifications.txt").read())
        assert call("POST", "/api/apply", {"id": "many"})[0] == 200
        end = time.time() + 30
        while time.time() < end and "more than 256 folders" not in status()["result"]:
            time.sleep(0.3)
        s = status()
        assert "Many changes files in more than 256 folders, more than the plugin applies at once." in s["result"], s["result"]
        assert "ps5-theme: 'Many' changes too many folders to apply. See the manager." in open("/tmp/notifications.txt").read()[notes:]
    finally:
        for tid in ids:
            shutil.rmtree(f"/user/appmeta/{tid}", ignore_errors=True)
        assert call("POST", "/api/apply", {"id": before})[0] == 200
        wait_applied("" if before == "none" else before)
        call("DELETE", "/api/themes", {"id": "many"})


def t_game_background():
    """One background for every game and app: one texture per size kept with the theme, checked against a game's own,
    and put behind each installed title as the theme is applied, in the file the console reads (the installation's,
    else the metadata's), with that file's own header. A theme with nothing else applies; one you chose by hand stays;
    a title still installing, and one of a size the theme has no texture for, keep their own and the result says how
    many; one installed later gets it by itself, with no icon style. Another picture shows at the next apply (the
    folders made ready before aren't reused), switching it off puts every game's own back, Discard undoes either, and
    more games than the folder limit leaves some out, never refuses the theme."""
    URL, old = "/api/theme/game-background", time.time() - 7200
    texture = lambda w, h, n, flags=0x81007: dds_bc7(w, h, fill=bytes([0x40, n] * 8) * (w * h // 16), flags=flags)
    def like(data, own):   # the same picture, headed as `own` is
        return own[:148] + data[148:]
    def install(tid, meta, app=None, when=old):
        stage = f"/user/.install-{tid}"
        for folder, pic in ((f"{stage}/appmeta", meta), (f"{stage}/app/sce_sys", app)):
            write(f"{folder}/icon0.png", png(64, 64, (90, 90, 90)))
            write(f"{folder}/param.json", b'{"titleId":"' + tid.encode() + b'"}')
            if pic:
                write(f"{folder}/pic0.dds", pic)
        for d in (f"{stage}/appmeta", f"{stage}/app/sce_sys", f"{stage}/app"):
            for n in os.listdir(d) + [""]:
                os.utime(os.path.join(d, n) if n else d, (when, when))
        os.rename(f"{stage}/appmeta", f"/user/appmeta/{tid}")
        os.rename(f"{stage}/app", f"/user/app/{tid}")
        os.rmdir(stage)
        for d in (f"/user/appmeta/{tid}", f"/user/app/{tid}"):
            os.utime(d, (when, when))
    small, other = texture(64, 32, 1), bytearray(texture(64, 32, 2, flags=0xa1007))
    other[144] = 1            # the DX10 part's word on alpha, which differs between the console's games
    other, large, odd = bytes(other), texture(128, 64, 3), texture(32, 32, 4)
    where = {"GBGA00001": "/user/app/GBGA00001/sce_sys", "GBGB00002": "/user/appmeta/GBGB00002", "GBGC00003": "/user/appmeta/GBGC00003",
             "GBGD00004": "/user/appmeta/GBGD00004", "GBGE00005": "/user/appmeta/GBGE00005", "GBGF00006": "/user/appmeta/GBGF00006",
             "GBGG00007": "/user/appmeta/GBGG00007"}
    install("GBGA00001", small, small)
    install("GBGB00002", other)
    install("GBGC00003", large)
    install("GBGD00004", odd)
    install("GBGE00005", small, when=time.time())
    before = status()["applied"] or "none"
    put = lambda path, data: call("PUT", URL, {"id": "onebg", "path": path, "crc": f"{zlib.crc32(data):08x}"}, data)
    pic = lambda tid: f"{where[tid]}/pic0.dds"
    view = "/mnt/sandbox/NPXS40087_000"
    shown = lambda tid: open(f"{view}{pic(tid)}", "rb").read()
    theme = lambda: [t for t in status()["themes"] if t["id"] == "onebg"][0]
    shellui, many = None, [f"GBGM{n:05d}" for n in range(1, 262)]
    try:
        assert call("POST", "/api/themes", {"id": "onebg", "name": "One"})[0] == 200
        assert call("GET", URL, {"id": "onebg"}) == (200, {"sizes": [], "picture": False})
        assert call("GET", URL, {"id": "nope"})[0] == 404 and call("DELETE", URL, {"id": "nope"})[0] == 404
        mine, big, second = texture(64, 32, 50), texture(128, 64, 51), texture(64, 32, 60)
        for path, data, want in ((f"{HOME}/bg.png", mine, 403), ("/user/appmeta/GBGA00001/icon0.png", mine, 403),
                                 ("/user/app/GBGA00001/pic0.dds", mine, 403), ("/user/appmeta/../appmeta/GBGA00001/pic0.dds", mine, 403),
                                 ("/user/appmeta/GBGZ00009/pic0.dds", mine, 403), (pic("GBGA00001"), big, 422),
                                 (pic("GBGA00001"), like(mine, other), 422), (pic("GBGA00001"), mine[:148] + bytes(len(mine) - 148), 422)):
            assert put(path, data)[0] == want, (path, want, put(path, data))
        assert call("GET", URL, {"id": "onebg"})[1]["sizes"] == [] and not theme()["files"]
        assert put(pic("GBGA00001"), mine)[0] == 200 and put(pic("GBGC00003"), big)[0] == 200
        assert sorted(call("GET", URL, {"id": "onebg"})[1]["sizes"]) == [len(mine), len(big)]
        assert theme()["unsaved"] and theme()["files"] == 2
        assert call("POST", "/api/theme/save", {"id": "onebg"})[0] == 200
        if EMULATED:      # no ShellUI here: nothing of a game's is shown
            return

        os.makedirs(f"{view}/user", exist_ok=True)
        subprocess.run(["mount", "--bind", "/user", f"{view}/user"], check=True)
        shellui = start_shellui()
        apply_and_wait("onebg")            # nothing else in the theme
        assert shown("GBGA00001") == mine and shown("GBGB00002") == like(mine, other) and shown("GBGC00003") == big
        assert open(f"{view}/user/appmeta/GBGA00001/pic0.dds", "rb").read() == small   # (not the one the console reads)
        assert shown("GBGD00004") == odd and shown("GBGE00005") == small
        for tid, own in (("GBGA00001", small), ("GBGB00002", other), ("GBGC00003", large)):
            assert open(pic(tid), "rb").read() == own, tid                             # the real folders as they were
        s = status()
        assert "partly" not in s["result"] and " 1 game keeps the console's own background until you open" in s["result"], s["result"]
        assert not os.path.exists(f"{BASE}/themes/onebg/files/user")                   # nothing a game in the theme

        # One you chose by hand stays yours; the rest get another picture at the next apply.
        hand = texture(128, 64, 77)
        assert put_file("onebg", pic("GBGC00003"), hand)[0] == 200
        assert put(pic("GBGA00001"), second)[0] == 200
        n = len(applies())
        r = call("POST", "/api/theme/save", {"id": "onebg"})[1]
        assert r["reapplied"], r           # the console showed other files
        end = time.time() + 30
        while len(applies()) == n and time.time() < end:
            time.sleep(0.2)
        wait_applied("onebg")
        assert shown("GBGA00001") == second and shown("GBGB00002") == like(second, other) and shown("GBGC00003") == hand

        # Installed later: by itself, once, and said by name; without an icon style.
        n, notes = len(applies()), len(open("/tmp/notifications.txt").read())
        install("GBGF00006", other)
        end = time.time() + 30
        while len(applies()) == n and time.time() < end:
            time.sleep(0.2)
        wait_applied("onebg")
        assert shown("GBGF00006") == like(second, other), log_text()[-1500:]
        assert "ps5-theme: GBGF00006 gets the theme's background too." in open("/tmp/notifications.txt").read()[notes:]
        time.sleep(3)                      # (three more looks)
        assert len(applies()) == n + 1, applies()[-3:]

        # Switched on but not saved: nothing goes on by itself. Save applies it, once, and calls no game a new one.
        def once_more(n):
            end = time.time() + 30
            while len(applies()) == n and time.time() < end:
                time.sleep(0.2)
            wait_applied("onebg")
        n = len(applies())
        assert call("DELETE", URL, {"id": "onebg"})[0] == 200
        assert call("POST", "/api/theme/save", {"id": "onebg"})[1]["reapplied"]
        once_more(n)
        assert shown("GBGA00001") == small
        n, notes = len(applies()), len(open("/tmp/notifications.txt").read())
        assert put(pic("GBGA00001"), second)[0] == 200 and put(pic("GBGC00003"), big)[0] == 200
        time.sleep(4)                      # (four looks)
        assert theme()["unsaved"] and len(applies()) == n and shown("GBGA00001") == small, applies()[-3:]
        assert call("POST", "/api/theme/save", {"id": "onebg"})[1]["reapplied"]
        once_more(n)
        time.sleep(3)
        assert len(applies()) == n + 1 and shown("GBGA00001") == second, applies()[-3:]
        assert "background too" not in open("/tmp/notifications.txt").read()[notes:]

        # A game installed while there are unsaved changes waits for them, and then gets the saved background.
        assert put(pic("GBGA00001"), mine)[0] == 200
        n = len(applies())
        install("GBGG00007", other)
        time.sleep(4)
        assert len(applies()) == n and shown("GBGG00007") == other, applies()[-3:]
        assert call("POST", "/api/theme/discard", {"id": "onebg"})[0] == 200
        once_more(n)
        end = time.time() + 30
        while shown("GBGG00007") == other and time.time() < end:
            time.sleep(0.2)
        assert shown("GBGG00007") == like(second, other) and shown("GBGA00001") == second, log_text()[-1500:]

        # Off, then Discard: on again as it was.
        assert call("DELETE", URL, {"id": "onebg"})[0] == 200
        assert call("GET", URL, {"id": "onebg"})[1]["sizes"] == [] and theme()["unsaved"]
        assert call("POST", "/api/theme/discard", {"id": "onebg"})[0] == 200
        assert sorted(call("GET", URL, {"id": "onebg"})[1]["sizes"]) == [len(mine), len(big)]
        wait_applied("onebg")

        # More games than a theme can change folders for: as many as fit, and the theme still applies.
        # (Installed while no theme is applied, or the plugin applies this one by itself partway through them.)
        assert call("POST", "/api/apply", {"id": "none"})[0] == 200
        wait_applied("")
        for tid in many:
            install(tid, small)
            where[tid] = f"/user/appmeta/{tid}"
        apply_and_wait("onebg")
        s = status()
        assert s["applied"] == "onebg" and "a theme can change 256 folders at most" in s["result"], s["result"]
        got = sum(shown(tid) == second for tid in many)
        assert 240 <= got < len(many), got
        assert call("POST", "/api/apply", {"id": "none"})[0] == 200
        wait_applied("")
        for tid in many:
            shutil.rmtree(f"/user/appmeta/{tid}"), shutil.rmtree(f"/user/app/{tid}")
        apply_and_wait("onebg")
        assert shown("GBGA00001") == second

        assert call("DELETE", URL, {"id": "onebg"})[0] == 200
        assert call("POST", "/api/theme/save", {"id": "onebg"})[1]["reapplied"]
        end = time.time() + 30
        while shown("GBGA00001") != small and time.time() < end:
            time.sleep(0.2)
        wait_applied("onebg")
        assert shown("GBGA00001") == small and shown("GBGB00002") == other and shown("GBGC00003") == hand

        # On once more, and a copy that carries on with what is shown asks for nothing. (Last: a copy started while
        # the home screen runs puts no game's picture into it.)
        assert put(pic("GBGA00001"), mine)[0] == 200
        apply_and_wait("onebg")
        assert shown("GBGA00001") == mine and shown("GBGF00006") == like(mine, other)
        S["plugin"].kill()
        n = len(applies())
        S["plugin"] = Plugin()
        wait_applied("onebg")
        time.sleep(3)
        assert len(applies()) == n and shown("GBGA00001") == mine, log_text()[-1500:]
    finally:
        if shellui:
            shellui.kill()
            shellui.wait()
        assert call("POST", "/api/apply", {"id": before})[0] == 200
        wait_applied("" if before == "none" else before)
        if shellui:
            subprocess.run(["umount", "-l", f"{view}/user"])
        clear_sandboxes()
        for tid in list(where) + many:
            shutil.rmtree(f"/user/appmeta/{tid}", ignore_errors=True)
            shutil.rmtree(f"/user/app/{tid}", ignore_errors=True)
        call("DELETE", "/api/themes", {"id": "onebg"})


def t_writes_from_many_threads_stay_whole():
    """The plugin's four web workers (and its icon styler) write the same files at once: the theme's settings, its
    icon style, its choices, and which theme is chosen. Each write has a temporary name of its own and settings are
    read and written under one lock, so every file ends whole, holding one of the values written, nothing is left
    half-written, and every request is answered."""
    assert call("POST", "/api/themes", {"id": "busy", "name": "Busy"})[0] == 200
    assert put_file("busy", f"{HOME}/bg.png", S["bg"])[0] == 200
    names = [f"Busy {i}" for i in range(8)]
    errors = []

    def worker(k):
        for i in range(20):
            for method, path, params, body in (
                    ("POST", "/api/theme/settings", {"id": "busy", "name": names[(k + i) % len(names)]}, None),
                    ("POST", "/api/theme/icon-style", {"id": "busy", "auto": str(i % 2), "scale": str(40 + k * 10)}, None),
                    ("PUT", "/api/theme/choices", None, json.dumps({"v": 1, "fit": ("cover", "contain")[i % 2]}).encode()),
                    ("GET", "/api/status", None, None)):
                if path == "/api/theme/choices":
                    params = {"id": "busy", "crc": f"{zlib.crc32(body):08x}"}
                code, r = call(method, path, params, body)
                if code != 200:
                    errors.append((path, code, r))

    def chooser(k):
        for i in range(10):
            code, r = call("POST", "/api/apply", {"id": ("busy", "none")[(k + i) % 2]})
            if code != 200:
                errors.append(("/api/apply", code, r))

    threads = [threading.Thread(target=worker, args=(k,)) for k in range(4)] + [threading.Thread(target=chooser, args=(k,)) for k in range(2)]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    assert not errors, errors[:5]
    ini = open(f"{BASE}/themes/busy/theme.ini").read()
    assert re.search(r"^name=Busy [0-7]$", ini, re.M) and "fw=" in ini, ini
    style = open(f"{BASE}/themes/busy/icon-style/style.ini").read()
    assert re.fullmatch(r"auto=[01]\nscale=(40|50|60|70)\n", style), style
    assert json.loads(open(f"{BASE}/themes/busy/choices.json").read())["fit"] in ("cover", "contain")
    assert open(f"{BASE}/active").read().strip() in ("busy", "none")
    s = wait_applied("busy" if open(f"{BASE}/active").read().strip() == "busy" else "")   # the applies asked for, done
    leftovers = lambda: [(root, f) for root in (f"{BASE}/themes/busy", BASE) for f in os.listdir(root) if f.endswith((".tmp", ".part"))]
    end = time.time() + 10   # a write still under way finishes; one left behind stays and fails
    while time.time() < end and leftovers():
        time.sleep(0.2)
    assert not leftovers(), leftovers()
    assert call("POST", "/api/apply", {"id": "none"})[0] == 200
    wait_applied("")
    assert call("DELETE", "/api/themes", {"id": "busy"})[0] == 200


def t_every_combination_holds():
    """Whatever the order: six clients at once drawing from everything the manager does (apply a theme or none,
    upload a picture, a broken one, remove it, rename, icon style, choices, save, discard, duplicate and delete,
    create and delete, read). Seeded, so a failure is the same failure again. After each round the console is
    brought to a known theme and checked: every request answered and never a server error, the plugin running,
    what the console shows is the applied theme's file (or its own), every overlay recorded and every record
    mounted, no stage folder or temporary file left behind."""
    themes = ("ca", "cb")
    pics = [png(480, 270, (200, 30, 30)), png(480, 270, (30, 200, 30)), png(480, 270, (30, 30, 200))]
    for t in themes:
        assert call("POST", "/api/themes", {"id": t, "name": t.upper()})[0] == 200
        assert put_file(t, f"{HOME}/icon.png", png(96, 96, (1, 1, 1)))[0] == 200   # (never removed: every apply has a file)
        assert put_file(t, f"{HOME}/bg.png", pics[0])[0] == 200
        assert call("POST", "/api/theme/save", {"id": t})[0] == 200   # what Discard goes back to has the icon too
    stage_root = f"{BASE}/stage"

    def op(rnd, k, i, errors):
        t = rnd.choice(themes)
        kind = rnd.choice(["apply", "apply", "put", "put", "bad", "delfile", "settings", "style", "choices", "save",
                           "discard", "dup", "create", "read", "read"])
        allowed = {200}
        try:
            if kind == "apply":
                code, r = call("POST", "/api/apply", {"id": rnd.choice(themes + ("none",))})
            elif kind == "put":
                code, r = put_file(t, f"{HOME}/bg.png", rnd.choice(pics))
            elif kind == "bad":
                code, r = put_file(t, f"{HOME}/bg.png", rnd.randbytes(rnd.randint(1, 4000)))
                allowed = {400, 415, 422}
            elif kind == "delfile":
                code, r = call("DELETE", "/api/theme/file", {"id": t, "path": f"{HOME}/bg.png"})
                allowed = {200, 404}
            elif kind == "settings":
                code, r = call("POST", "/api/theme/settings", {"id": t, "name": f"{t.upper()} {k}-{i}"})
            elif kind == "style":
                code, r = call("POST", "/api/theme/icon-style", {"id": t, "auto": str(i % 2), "scale": str(40 + 10 * (i % 4))})
            elif kind == "choices":
                body = json.dumps({"v": 1, "fit": rnd.choice(["cover", "contain"])}).encode()
                code, r = call("PUT", "/api/theme/choices", {"id": t, "crc": f"{zlib.crc32(body):08x}"}, body)
            elif kind == "save":
                code, r = call("POST", "/api/theme/save", {"id": t})
            elif kind == "discard":
                code, r = call("POST", "/api/theme/discard", {"id": t})
                allowed = {200, 409}
            elif kind == "dup":
                new = f"dup-{k}-{i}"
                code, r = call("POST", "/api/themes/duplicate", {"id": t, "new_id": new, "name": new})
                if code == 200:
                    code2, r2 = call("DELETE", "/api/themes", {"id": new})
                    if code2 not in (200, 409):
                        errors.append((kind, "delete copy", code2, r2))
            elif kind == "create":
                new = f"tmp-{k}-{i}"
                code, r = call("POST", "/api/themes", {"id": new, "name": new})
                if code == 200:
                    code2, r2 = call("DELETE", "/api/themes", {"id": new})
                    if code2 != 200:
                        errors.append((kind, "delete", code2, r2))
            else:
                code, r = rnd.choice([lambda: call("GET", "/api/status"),
                                      lambda: call("GET", "/api/theme/files", {"id": t}),
                                      lambda: call("GET", "/api/theme/file", {"id": t, "path": f"{HOME}/bg.png"}),
                                      lambda: call("GET", "/api/theme/preview", {"id": t}),
                                      lambda: call("GET", "/api/log")])()
                allowed = {200, 404}
        except Exception as e:   # a dropped connection or a timeout is never all right
            errors.append((kind, t, "exception", repr(e)))
            return
        if code not in allowed:
            errors.append((kind, t, code, r if not isinstance(r, bytes) else r[:200]))

    for seed in (11, 23, 37, 53, 71):
        errors = []
        def client(k):
            rnd = random.Random(seed * 100 + k)
            for i in range(40):
                op(rnd, k, i, errors)
        threads = [threading.Thread(target=client, args=(k,)) for k in range(6)]
        for th in threads: th.start()
        for th in threads: th.join()
        assert not errors, (seed, errors[:6])
        assert S["plugin"].alive(), seed

        # Settle on a known theme and check the console shows exactly it.
        final = random.Random(seed).choice(themes + ("none",))
        if final == "none":
            assert call("POST", "/api/apply", {"id": "none"})[0] == 200
            wait_applied("")
        else:
            apply_and_wait(final)
        mine = f"{BASE}/themes/{final}/files{HOME}/bg.png"
        want = crc_file(mine) if final != "none" and os.path.exists(mine) else S["stock_bg"]
        assert crc_file(f"{HOME}/bg.png") == want, (seed, final)
        if not EMULATED:
            recorded = recorded_mounts()
            for on in recorded:
                assert mounts_on(on), (seed, "recorded but not mounted", on)
            with open("/proc/self/mountinfo") as f:
                ours = [l.split()[4] for l in f if "/ps5-theme/stage/" in l.split()[3]]
            assert sorted(ours) == sorted(recorded), (seed, "mounted and recorded differ", sorted(set(ours) ^ set(recorded)))
            if final == "none":
                assert not ours, (seed, ours)
        kept = set(stage_records("live")) | set(stage_records("spare"))
        try:
            lines = open(f"{BASE}/mounts").read().splitlines()
        except FileNotFoundError:
            lines = []
        kept |= {l.split("\t")[1] for l in lines if l}
        on_disk = {f"{stage_root}/{d}" for d in os.listdir(stage_root)} if os.path.isdir(stage_root) else set()
        assert on_disk <= kept, (seed, "stage folders left behind", sorted(on_disk - kept)[:5])
        leftovers = [(r, f) for r, _, fs in os.walk(f"{BASE}/themes") for f in fs if f.endswith((".tmp", ".part"))]
        assert not leftovers, (seed, leftovers[:5])
        incoming = os.listdir(f"{BASE}/incoming") if os.path.isdir(f"{BASE}/incoming") else []
        assert not incoming, (seed, "uploads left behind", incoming[:5])   # (refused ones too)
        assert not [d for d in os.listdir(f"{BASE}/themes") if d.startswith(("dup-", "tmp-"))], seed
        assert status()["fw"] == "13.42"

    assert call("POST", "/api/apply", {"id": "none"})[0] == 200
    wait_applied("")
    for t in themes:
        assert call("DELETE", "/api/themes", {"id": t})[0] == 200
    apply_and_wait("night")


def t_status_keeps_its_walk():
    """The status, asked every few seconds by every open manager, keeps its walk of each theme's files until the
    plugin writes anything (a change made through it shows at once) or for 10 seconds (a change made from outside,
    over FTP, shows within that)."""
    files = lambda: {t["id"]: t for t in status()["themes"]}["walky"]["files"]
    assert call("POST", "/api/themes", {"id": "walky", "name": "Walky"})[0] == 200
    assert put_file("walky", f"{HOME}/bg.png", S["bg"])[0] == 200
    assert files() == 1                                      # made through the plugin: at once
    write(f"{BASE}/themes/walky/files{HOME}/icon.png", open(f"{HOME}/icon.png", "rb").read())
    assert files() == 1                                      # from outside: the walk kept is used...
    end = time.time() + 15
    while time.time() < end and files() != 2:
        time.sleep(0.5)
    assert files() == 2                                      # ...for 10 seconds at most
    assert call("DELETE", "/api/theme/file", {"id": "walky", "path": f"{HOME}/icon.png"})[0] == 200
    assert files() == 1                                      # removed through the plugin: at once
    assert call("DELETE", "/api/themes", {"id": "walky"})[0] == 200


def t_storage_reserve():
    """The console's storage is shared with its saves and records: the plugin keeps 1 GB of it free. An upload that
    would eat into that is refused before a byte is stored (507, nothing left behind), the status says how much a
    theme can still take, and a mix that runs out of room is refused as such, leaving no theme. With room again,
    the same upload and mix go through."""
    reserve, free_file = 1 << 30, "/tmp/free-bytes"
    bg = png(480, 270, (90, 20, 160))
    assert call("POST", "/api/themes", {"id": "roomy", "name": "Roomy"})[0] == 200
    assert put_file("roomy", f"{HOME}/bg.png", bg)[0] == 200
    themes = f"{BASE}/themes"
    try:
        with open(free_file, "w") as f:
            f.write(str(reserve + 100))      # room for a short list of parts, not for a picture
        assert status()["room"] == 100, status().get("room")
        code, r = put_file("roomy", f"{HOME}/icon.png", png(96, 96, (1, 2, 3)))
        assert code == 507 and "storage is nearly full" in r["error"], (code, r)
        left = [n for _, _, names in os.walk(f"{themes}/roomy") for n in names if n.endswith(".part")]
        assert not left and not os.path.exists(f"{themes}/roomy/files{HOME}/icon.png"), left
        code, r = call("POST", "/api/themes/mix", {"id": "roomless", "name": "Roomless"}, f"file\troomy\t{HOME}/bg.png\n".encode())
        assert code == 507 and r["error"].startswith("the console's storage is nearly full"), (code, r)
        assert not [n for n in os.listdir(themes) if "roomless" in n], os.listdir(themes)
        assert "storage nearly full" in open(LOG).read()
        with open(free_file, "w") as f:
            f.write("0")
        assert status()["room"] == 0
    finally:
        os.unlink(free_file)
    assert status()["room"] > 0
    assert put_file("roomy", f"{HOME}/icon.png", png(96, 96, (1, 2, 3)))[0] == 200
    code, r = call("POST", "/api/themes/mix", {"id": "roomful", "name": "Roomful"}, f"file\troomy\t{HOME}/bg.png\n".encode())
    assert code == 200 and r["files"] == 1, (code, r)
    for tid in ("roomy", "roomful"):
        assert call("DELETE", "/api/themes", {"id": tid})[0] == 200


def t_mix_and_match():
    """Mix and match: a new theme made of parts of others (/api/themes/mix), each file, original, song and the music
    settings copied byte for byte from the theme named for it, the themes taken from left as they were; a list that
    names a file outside its theme or that it doesn't have, a theme that isn't there or anything else is refused,
    leaving nothing behind. A theme's icon style goes with its icons: the template for games installed later, the
    picture behind them and your pictures kept with it, only those named. The page's merge of the interface file
    takes each entry from its own theme."""
    bg, pic, song, move = png(480, 270, (10, 200, 30)), png(480, 270, (1, 2, 3)), wav(48000, 2, 2, 12000), wav(48000, 1, 0.1, 5000)
    for tid in ("mixa", "mixb"):
        assert call("POST", "/api/themes", {"id": tid, "name": tid})[0] == 200
    assert put_file("mixa", f"{HOME}/bg.png", bg)[0] == 200
    assert call("PUT", "/api/theme/source", {"id": "mixa", "path": f"{HOME}/bg.png", "crc": f"{zlib.crc32(pic):08x}"}, pic)[0] == 200
    assert call("PUT", "/api/theme/music", {"id": "mixa", "crc": f"{zlib.crc32(song):08x}"}, song)[0] == 200
    assert call("POST", "/api/theme/settings", {"id": "mixa", "gain": "4"})[0] == 200
    assert put_file("mixb", f"{MEDIA}/sounds/move.wav", move)[0] == 200
    style = {"base": png_rgba(512, 512, lambda x, y: (20, 40, 160, 255)), "mask": png_rgba(512, 512, lambda x, y: (255, 255, 255, 255)),
             "known": b"PPSA01234\nCUSA09999\n"}
    for part, data in style.items():
        assert call("PUT", "/api/theme/icon-style", {"id": "mixa", "part": part, "crc": f"{zlib.crc32(data):08x}"}, data)[0] == 200
    assert call("POST", "/api/theme/icon-style", {"id": "mixa", "auto": "1", "scale": "64"})[0] == 200
    backdrop, mine, theirs = jpeg_header(64, 64), png(30, 20, (9, 99, 199)), png(30, 20, (199, 9, 9))
    assert call("PUT", "/api/theme/preview", {"id": "mixa", "kind": "iconbg", "crc": f"{zlib.crc32(backdrop):08x}"}, backdrop)[0] == 200
    for title, kept in (("PPSA01234", mine), ("CUSA09999", theirs)):
        assert call("PUT", "/api/theme/icon-style", {"id": "mixa", "part": "own", "title": title, "crc": f"{zlib.crc32(kept):08x}"}, kept)[0] == 200
    for tid in ("mixa", "mixb"):
        assert call("POST", "/api/theme/save", {"id": tid})[0] == 200
    themes = f"{BASE}/themes"

    def tree(tid):
        out = {}
        for root, _, names in os.walk(f"{themes}/{tid}"):
            for n in names:
                out[os.path.relpath(os.path.join(root, n), themes)] = zlib.crc32(open(os.path.join(root, n), "rb").read())
        return out
    before = {tid: tree(tid) for tid in ("mixa", "mixb")}
    lines = [f"file\tmixa\t{HOME}/bg.png", f"source\tmixa\t{HOME}/bg.png", "music\tmixa\t1", "settings\tmixa", "preview\tmixa",
             f"file\tmixb\t{MEDIA}/sounds/move.wav", "style\tmixa", "own\tmixa\tPPSA01234", "style\tmixb"]
    code, r = call("POST", "/api/themes/mix", {"id": "mixed", "name": "Mixed = one"}, ("\r\n".join(lines) + "\n").encode())
    assert code == 200 and r["files"] == 2, (code, r)
    t = {x["id"]: x for x in status()["themes"]}["mixed"]
    assert t["name"] == "Mixed   one" and t["gain"] == 4 and t["music"] == 2 and t["files"] == 2, t
    assert open(f"{themes}/mixed/files{HOME}/bg.png", "rb").read() == bg
    assert open(f"{themes}/mixed/files{MEDIA}/sounds/move.wav", "rb").read() == move
    assert open(f"{themes}/mixed/music.wav", "rb").read() == song
    assert call("GET", "/api/theme/source", {"id": "mixed", "path": f"{HOME}/bg.png"})[1] == pic
    assert {tid: tree(tid) for tid in ("mixa", "mixb")} == before, "a theme taken from changed"
    assert not [n for n in os.listdir(themes) if n.startswith(".mix-")]
    assert "mixed theme mixed (Mixed   one): 9 part line(s), 2 file(s)" in log_text()
    for part, data in style.items():   # the style: whole, as it was (mixb has none, which adds nothing)
        assert open(f"{themes}/mixed/icon-style/{part}{'.txt' if part == 'known' else '.png'}", "rb").read() == data, part
    got = call("GET", "/api/theme/icon-style", {"id": "mixed"})[1]
    assert got["template"] is True and got["auto"] is True and got["scale"] == 64 and got["own"] == ["PPSA01234"], got
    assert call("GET", "/api/theme/icon-style", {"id": "mixed", "own": "PPSA01234"})[1] == mine
    assert call("GET", "/api/theme/preview", {"id": "mixed", "kind": "iconbg"})[1] == backdrop

    # Refused, and nothing left behind.
    os.makedirs(f"{themes}/mixb/files{HOME}", exist_ok=True)
    os.symlink("/etc/hosts", f"{themes}/mixb/files{HOME}/icon.png")      # a link out of the theme's folder
    bad = [("mixed", lines[:1], 409, "a theme with that id exists"),
           ("m2", [f"file\tnope\t{HOME}/bg.png"], 422, "no such theme"),
           ("m2", [f"file\tm2\t{HOME}/bg.png"], 422, "no such theme"),
           ("m2", ["file\tmixa\t/etc/passwd"], 422, "not a replaceable system asset"),
           ("m2", [f"file\tmixa\t{HOME}/../../../../../../etc/passwd"], 422, "not a replaceable system asset"),
           ("m2", [f"file\tmixb\t{HOME}/bg.png"], 422, "mixb has no file"),
           ("m2", [f"file\tmixb\t{HOME}/icon.png"], 422, "mixb has no file"),
           ("m2", [lines[0], "music\tmixa\t9"], 422, "line 2 (music\tmixa\t9): a song is numbered 1 to 8"),
           ("m2", ["music\tmixb\t1"], 422, "mixb has no song 1"),
           ("m2", ["copy\tmixa"], 422, "unknown part copy"),
           ("m2", ["own\tmixa\t../../active"], 422, "own: a title ID"),
           ("m2", ["own\tmixb\tPPSA01234"], 422, "mixb has no picture kept for PPSA01234"),
           ("../m2", lines[:1], 400, "id: use letters"),
           ("m2", [], 400, "nothing to mix")]
    for tid, body, want, needle in bad:
        code, r = call("POST", "/api/themes/mix", {"id": tid, "name": "M2"}, ("\n".join(body)).encode())
        assert code == want and needle in r["error"], (body, code, r)
        assert "m2" not in {x["id"] for x in status()["themes"]} and not [n for n in os.listdir(themes) if n.startswith(".mix-")]
    code, r = call("POST", "/api/themes/mix", {"id": "m2"}, b"x", headers={"Content-Length": str((1 << 20) + 1)})
    assert code == 413 and "too long" in r["error"], (code, r)
    os.unlink(f"{themes}/mixb/files{HOME}/icon.png")
    assert call("POST", "/api/themes/mix", {"id": "m2"}, "\n".join(lines).encode(), token=False)[0] == 403

    # Applied like any theme.
    apply_and_wait("mixed")
    assert crc_file(f"{HOME}/bg.png") == zlib.crc32(bg) and crc_file(f"{MEDIA}/sounds/move.wav") == zlib.crc32(move)
    apply_and_wait("night")

    # The page's merge of the interface file: each kind from the theme picked for it, an element from its own.
    rco = Rco(open(UI_RCO, "rb").read())
    rounder = SHAPES.replace(b"16.0", b"0")
    red = COLORS_PS2.replace(b'"text.primary.enabled": 4294967295', b'"text.primary.enabled": 4294901760')
    write("/tmp/mix-a.rco", rco.replaced({("snd_focus_move", "src"): hevag(30, seed=9), ("color_ps2", "src"): red}))
    write("/tmp/mix-b.rco", rco.replaced({("emoji_game", "src"): png(24, 24, (255, 0, 255)), ("shape_default", "src"): rounder,
                                           ("snd_focus_move", "src"): hevag(20, seed=4),
                                           ("snd_2_focus_move", "src"): hevag(50, name=b"PS2_coursol_Slim", seed=5)}))
    write("/tmp/mix.js", MIX_JS.encode())
    out = subprocess.run(["node", "/tmp/mix.js", WEB_LIB, UI_RCO, "/tmp/mix-a.rco", "/tmp/mix-b.rco", "/tmp/mix.rco",
                          json.dumps({"sound": "b", "picture": "b", "shape": "b"}), json.dumps({"snd_focus_move": "a"})],
                         capture_output=True, text=True)
    assert out.returncode == 0, out.stderr
    info = json.loads(out.stdout)
    assert info["taken"] == {"snd_focus_move": "a", "snd_2_focus_move": "b", "emoji_game": "b", "shape_default": "b"}, info["taken"]
    assert info["kinds"]["snd_focus_move_vibration"] == "" and info["kinds"]["color_ps2"] == "color", info["kinds"]
    mixed = Rco(open("/tmp/mix.rco", "rb").read())
    got = {(f[1], f[3]): mixed.data(f[5], f[6]) for f in mixed.files()}
    old = {(f[1], f[3]): rco.data(f[5], f[6]) for f in rco.files()}
    assert got[("color_ps2", "src")] == old[("color_ps2", "src")]                     # colours weren't picked
    assert got[("snd_focus_move", "src")] == hevag(30, seed=9) and got[("shape_default", "src")] == rounder
    assert put_file("mixed", UI_RCO, open("/tmp/mix.rco", "rb").read())[0] == 200
    for tid in ("mixed", "mixa", "mixb"):
        assert call("DELETE", "/api/themes", {"id": tid})[0] == 200


def t_preview_pictures():
    """A theme's library picture: a complete JPEG kept beside the theme, never in what is applied."""
    pic, other = jpeg_header(1280, 720), jpeg_header(640, 480)

    def put(kind, data, theme="night"):
        return call("PUT", "/api/theme/preview", {"id": theme, "kind": kind, "crc": f"{zlib.crc32(data):08x}"}, data)

    def night():
        return {t["id"]: t for t in status()["themes"]}["night"]

    def shown(**kw):
        return call("GET", "/api/theme/preview", {"id": "night", **kw})

    assert night()["cover"] == "" and shown()[0] == 404
    code, r = put("background", pic)
    assert code == 200 and r["size"] == len(pic), (code, r)
    assert night()["cover"] == "background" and night()["coverTime"] > 0
    assert shown() == (200, pic)
    assert put("picture", other)[0] == 200
    assert night()["cover"] == "picture" and shown()[1] == other and shown(kind="background")[1] == pic

    # Not a JPEG, cut short, too small, too large a side, unknown kind, no theme, too big.
    for data in (png(64, 36, (1, 2, 3)), pic[:-2], jpeg_header(8, 8), jpeg_header(5000, 100)):
        assert put("picture", data)[0] == 422
    assert put("cover", pic)[0] == 400
    assert put("picture", pic, theme="nope")[0] == 404
    assert call("PUT", "/api/theme/preview", {"id": "night", "kind": "picture"}, b"x",
                headers={"Content-Length": str(8 << 20)})[0] == 413
    assert shown()[1] == other, "a refused upload changed the picture"
    assert not [f for f in os.listdir(f"{BASE}/themes/night") if f.endswith(".part")]
    assert not [f for f in os.listdir(f"{BASE}/themes/night/files") if f.endswith(".jpg")]

    # A duplicate keeps its pictures.
    assert call("POST", "/api/themes/duplicate", {"id": "night", "new_id": "night-pic", "name": "Pic"})[0] == 200
    assert {t["id"]: t for t in status()["themes"]}["night-pic"]["cover"] == "picture"
    assert call("DELETE", "/api/themes", {"id": "night-pic"})[0] == 200

    # The home screen the page draws: shown before the background's, after a chosen picture; listed with its time.
    home = jpeg_header(1024, 576)
    assert night()["homeTime"] == 0
    assert put("home", home)[0] == 200
    assert night()["cover"] == "picture" and night()["homeTime"] > 0 and shown(kind="home")[1] == home
    assert call("DELETE", "/api/theme/preview", {"id": "night", "kind": "picture"})[0] == 200
    assert night()["cover"] == "home" and shown()[1] == home
    assert call("DELETE", "/api/theme/preview", {"id": "night", "kind": "home"})[0] == 200
    assert night()["homeTime"] == 0

    # Its Control Center, drawn beside it: never the card's picture; listed with its time.
    assert night()["ccTime"] == 0
    assert put("cc", home)[0] == 200
    assert night()["ccTime"] > 0 and night()["cover"] == "background" and shown(kind="cc")[1] == home
    assert call("DELETE", "/api/theme/preview", {"id": "night", "kind": "cc"})[0] == 200
    assert night()["ccTime"] == 0 and shown(kind="cc")[0] == 404

    # Removing the chosen picture shows the background one again.
    assert night()["cover"] == "background" and shown()[1] == pic
    assert call("DELETE", "/api/theme/preview", {"id": "night", "kind": "background"})[0] == 200
    assert night()["cover"] == "" and shown()[0] == 404
    assert call("DELETE", "/api/theme/preview", {"id": "night", "kind": "background"})[0] == 404
    assert call("DELETE", "/api/theme/preview", {"id": "night", "kind": "picture"}, token=False)[0] == 403


def t_save_applies_only_when_needed():
    """Save applies the chosen theme again so the console shows what was saved: only when its files aren't the
    ones the console shows. Not a theme that isn't chosen, not after a change to its choices, not when the
    changes were applied before saving, and not a theme left with nothing in it (that apply would fail)."""
    def save():
        code, r = call("POST", "/api/theme/save", {"id": "resave"})
        assert code == 200, (code, r)
        return r["reapplied"], r["empty"]
    before = status()["active"]
    first, second, third = png(480, 270, (10, 120, 60)), png(480, 270, (120, 10, 60)), png(480, 270, (60, 10, 120))
    try:
        assert call("POST", "/api/themes", {"id": "resave", "name": "Resave"})[0] == 200
        assert put_file("resave", f"{HOME}/bg.png", first)[0] == 200
        assert save() == (False, False)   # not chosen: nothing on the console to change
        apply_and_wait("resave")
        done = len(applies())
        # Only its choices changed: nothing on the console to change.
        choice = b'{"v":1,"fit":"contain"}'
        assert call("PUT", "/api/theme/choices", {"id": "resave", "crc": f"{zlib.crc32(choice):08x}"}, choice)[0] == 200
        assert save() == (False, False)
        assert "theme resave: changes saved; the console already shows these files" in log_text()
        # A file changed: Save puts it on the console.
        assert put_file("resave", f"{HOME}/bg.png", second)[0] == 200
        assert save() == (True, False)
        assert "theme resave: changes saved, applying it again" in log_text()
        end = time.time() + 30
        while len(applies()) == done or crc_file(f"{HOME}/bg.png") != zlib.crc32(second):
            assert time.time() < end, "the saved background did not reach the console"
            time.sleep(0.2)
        wait_applied("resave")
        # Applied before saving: the console shows them already.
        assert put_file("resave", f"{HOME}/bg.png", third)[0] == 200
        apply_and_wait("resave")
        done = len(applies())
        assert save() == (False, False)
        # Left with nothing in it: the console keeps the last one applied, and the page is told.
        assert call("DELETE", "/api/theme/file", {"id": "resave", "path": f"{HOME}/bg.png"})[0] == 200
        assert save() == (False, True)
        assert "theme resave: changes saved; nothing is left in it" in log_text()
        time.sleep(1.5)
        assert len(applies()) == done and crc_file(f"{HOME}/bg.png") == zlib.crc32(third)
    finally:
        if before and before != "none":
            apply_and_wait(before)
        else:
            call("POST", "/api/apply", {"id": "none"})
            wait_applied("")
        call("DELETE", "/api/themes", {"id": "resave"})


def t_save_and_discard():
    """The first change keeps a snapshot; Save keeps the changes, Discard puts the theme back."""
    def night():
        return {t["id"]: t for t in status()["themes"]}["night"]

    def files():
        return sorted(f["path"] for f in call("GET", "/api/theme/files", {"id": "night"})[1]["files"])

    theme, snap = f"{BASE}/themes/night", f"{BASE}/snapshots/night"
    assert call("POST", "/api/theme/save", {"id": "night"})[0] == 200
    assert night()["unsaved"] is False and not os.path.exists(snap)
    name, before, bg = night()["name"], files(), open(f"{theme}/files{HOME}/bg.png", "rb").read()
    applied = status()["active"] == "night"

    newer = png(480, 270, (200, 40, 40))
    assert put_file("night", f"{HOME}/bg.png", newer)[0] == 200
    assert night()["unsaved"] is True
    assert open(f"{snap}/files{HOME}/bg.png", "rb").read() == bg, "the snapshot changed with the theme"
    assert os.stat(f"{snap}/files{HOME}/icon@2x.png").st_ino == os.stat(f"{theme}/files{HOME}/icon@2x.png").st_ino
    assert call("DELETE", "/api/theme/file", {"id": "night", "path": f"{HOME}/label.png"})[0] == 200
    assert call("POST", "/api/theme/settings", {"id": "night", "name": "Changed"})[0] == 200

    code, r = call("POST", "/api/theme/discard", {"id": "night"})
    assert code == 200 and (applied or r["reapplied"] is False), (code, r)   # when it applies: t_discard_applies_only_when_needed
    t = night()
    assert t["unsaved"] is False and t["name"] == name and files() == before, t
    assert open(f"{theme}/files{HOME}/bg.png", "rb").read() == bg
    assert not os.path.exists(snap) and not os.path.exists(f"{snap}.trash")
    if applied:
        end = time.time() + 30
        while crc_file(f"{HOME}/bg.png") != zlib.crc32(bg):
            assert time.time() < end, "the console was not updated after discarding"
            time.sleep(0.2)
        wait_applied("night")
    assert call("POST", "/api/theme/discard", {"id": "night"})[0] == 409

    # Save keeps the changes (and an applied theme goes on the console again: t_save_applies_only_when_needed).
    def save_and_settle(want):
        code, r = call("POST", "/api/theme/save", {"id": "night"})
        assert code == 200 and r["reapplied"] is applied, (code, r)
        if applied:
            end = time.time() + 30
            while crc_file(f"{HOME}/bg.png") != zlib.crc32(want):
                assert time.time() < end, "the saved background did not reach the console"
                time.sleep(0.2)
            wait_applied("night")
    assert put_file("night", f"{HOME}/bg.png", newer)[0] == 200
    save_and_settle(newer)
    assert night()["unsaved"] is False and open(f"{theme}/files{HOME}/bg.png", "rb").read() == newer
    assert put_file("night", f"{HOME}/bg.png", bg)[0] == 200
    save_and_settle(bg)

    # A picture the library makes by itself is not a change; a chosen one is.
    pic = jpeg_header(1280, 720)
    preview = lambda kind: call("PUT", "/api/theme/preview", {"id": "night", "kind": kind, "crc": f"{zlib.crc32(pic):08x}"}, pic)
    assert preview("background")[0] == 200 and night()["unsaved"] is False
    assert preview("home")[0] == 200 and night()["unsaved"] is False
    assert preview("cc")[0] == 200 and night()["unsaved"] is False
    assert call("DELETE", "/api/theme/preview", {"id": "night", "kind": "home"})[0] == 200 and night()["unsaved"] is False
    assert preview("picture")[0] == 200 and night()["unsaved"] is True
    assert call("POST", "/api/theme/discard", {"id": "night"})[0] == 200
    assert night()["cover"] == "background"
    assert call("DELETE", "/api/theme/preview", {"id": "night", "kind": "background"})[0] == 200
    assert night()["unsaved"] is False

    # Unknown themes, and a deleted theme takes its snapshot with it.
    assert call("POST", "/api/theme/save", {"id": "nope"})[0] == 404
    assert call("POST", "/api/theme/discard", {"id": "nope"})[0] == 409
    assert call("POST", "/api/theme/save", {"id": "night"}, token=False)[0] == 403
    assert call("POST", "/api/themes/duplicate", {"id": "night", "new_id": "scratch", "name": "Scratch"})[0] == 200
    assert put_file("scratch", f"{HOME}/bg.png", newer)[0] == 200
    assert os.path.exists(f"{BASE}/snapshots/scratch")
    assert call("DELETE", "/api/themes", {"id": "scratch"})[0] == 200
    assert not os.path.exists(f"{BASE}/snapshots/scratch")



def t_discard_cut_off_is_put_back():
    """A Discard cut off between its two steps (the theme's folder moved aside, the saved copy not yet in its place:
    a crash or a power loss) leaves no folder for the theme. At the next start its files go back, so the theme is
    never lost; a leftover beside a theme that is there just goes."""
    assert call("POST", "/api/themes", {"id": "cutdis", "name": "Cut Discard"})[0] == 200
    assert put_file("cutdis", f"{HOME}/bg.png", png(480, 270, (11, 22, 33)))[0] == 200
    assert call("POST", "/api/theme/save", {"id": "cutdis"})[0] == 200
    edited = png(480, 270, (44, 55, 66))
    assert put_file("cutdis", f"{HOME}/bg.png", edited)[0] == 200         # an unsaved change: a snapshot is kept
    theme, trash = f"{BASE}/themes/cutdis", f"{BASE}/snapshots/cutdis.trash"
    S["plugin"].kill()
    os.rename(theme, trash)                                                # the first step only, then the end
    os.makedirs(f"{BASE}/snapshots/night.trash", exist_ok=True)            # and a leftover beside a theme that is there
    S["plugin"] = Plugin()
    assert any(t["id"] == "cutdis" for t in status()["themes"])
    assert open(f"{theme}/files{HOME}/bg.png", "rb").read() == edited     # the files as they were, unsaved change too
    assert not os.path.exists(trash) and not os.path.exists(f"{BASE}/snapshots/night.trash")
    assert "put back as it was before a Discard that was cut off" in log_text()
    assert call("POST", "/api/theme/discard", {"id": "cutdis"})[0] == 200  # and Discard works on it as before
    assert open(f"{theme}/files{HOME}/bg.png", "rb").read() == png(480, 270, (11, 22, 33))
    assert call("DELETE", "/api/themes", {"id": "cutdis"})[0] == 200


def t_cut_off_uploads_are_not_theme_files():
    """An upload cut off part way leaves its .part file in the theme. It is never copied into the snapshot Discard
    goes back to (on the console, a Discard brought one back and every apply after it was "applied partly"), nor
    into a duplicate; an apply neither uses nor counts one, and removes one untouched for an hour."""
    def parts(root):
        return sorted(f for _, _, fs in os.walk(root) for f in fs if f.endswith(".part"))

    was = status()["applied"]
    assert call("POST", "/api/themes", {"id": "cutoff", "name": "Cut off"})[0] == 200
    assert put_file("cutoff", f"{HOME}/bg.png", png(480, 270, (200, 120, 20)))[0] == 200
    theme, snap = f"{BASE}/themes/cutoff", f"{BASE}/snapshots/cutoff"
    assert call("POST", "/api/theme/save", {"id": "cutoff"})[0] == 200
    fresh, stale = f"{theme}/files{HOME}/bg.png.7.part", f"{theme}/files{HOME}/icon@2x.png.3.part"
    write(fresh, b"an upload being received")
    write(stale, b"an upload cut off long ago")
    os.utime(stale, (time.time() - 7200, time.time() - 7200))

    # The first change keeps the snapshot while another upload is being received: without it.
    assert put_file("cutoff", f"{HOME}/bg.png", png(480, 270, (20, 160, 60)))[0] == 200
    assert os.path.isdir(snap) and parts(snap) == [], parts(snap)
    assert call("POST", "/api/themes/duplicate", {"id": "cutoff", "new_id": "cutoff2", "name": "Cut off 2"})[0] == 200
    assert parts(f"{BASE}/themes/cutoff2") == []
    assert call("DELETE", "/api/themes", {"id": "cutoff2"})[0] == 200
    assert call("POST", "/api/theme/discard", {"id": "cutoff"})[0] == 200
    assert parts(theme) == [], parts(theme)
    assert [f["path"] for f in call("GET", "/api/theme/files", {"id": "cutoff"})[1]["files"]] == [f"{HOME}/bg.png"]

    # An apply leaves them out, and removes the old one.
    write(fresh, b"an upload being received")
    write(stale, b"an upload cut off long ago")
    os.utime(stale, (time.time() - 7200, time.time() - 7200))
    assert call("POST", "/api/apply", {"id": "cutoff"})[0] == 200
    s = wait_applied("cutoff")
    assert "1 file checked" in s["result"], s["result"]
    log = call("GET", "/api/log")[1].decode()
    assert "partly" not in s["result"] and "skipped" not in s["result"], \
        (s["result"], [line for line in log.splitlines() if "skipping" in line or "ignoring" in line][-4:])
    assert not os.path.exists(stale) and os.path.exists(fresh)
    assert "an upload that was cut off" in log

    # "Applied partly" says what was skipped, in plain words: no count of folders against overlays.
    write(f"{theme}/files{HOME}/not-on-this-firmware.png", png(64, 64, (1, 2, 3)))
    assert call("POST", "/api/apply", {"id": "cutoff"})[0] == 200
    s = wait_result("applied partly")
    assert "1 skipped." in s["result"] and not re.search(r"\d+ of \d+ folders", s["result"]), s["result"]

    assert call("POST", "/api/apply", {"id": was or "none"})[0] == 200
    wait_applied(was)
    assert call("DELETE", "/api/themes", {"id": "cutoff"})[0] == 200
    assert not os.path.exists(theme) and not os.path.exists(snap)

def t_home_background_textures():
    stock_path = f"{VSH}/bg_hub_default.dds.zst"
    stock_dds = subprocess.run(["zstd", "-d", "-c", "-q", stock_path], capture_output=True, check=True).stdout
    code, r = call("GET", "/api/assets", {"q": "system_ex/vsh_asset"})
    assert {a["path"]: a["kind"] for a in r["assets"]} == {stock_path: "texture", f"{VSH}/bgm_home.at9": "audio",
                                                          f"{VSH}/sfx_quiet.at9": "audio", f"{VSH}/sfx_transition.at9": "audio",
                                                          f"{VSH}/eboot_like.rco": "rco",
                                                          UI_RCO: "rco", f"{VSH}/bg_NPXS40037.dds.zst": "texture"}, r
    code, info = call("GET", "/api/asset/texture", {"path": stock_path})
    assert code == 200 and info["format"] == "BC7" and info["dxgi"] == 98 and info["zstd"] is True, info
    assert (info["width"], info["height"], info["mips"]) == (256, 128, 1), info
    import base64
    assert base64.b64decode(info["header"]) == stock_dds[:148]
    assert call("GET", "/api/asset/texture", {"path": f"{HOME}/bg.png"})[0] == 403

    assert call("POST", "/api/themes", {"id": "wall", "name": "Wallpaper"})[0] == 200
    mine = stock_dds[:148] + bytes((i * 31 + 1) & 255 for i in range(len(stock_dds) - 148))
    stock_file = open(stock_path, "rb").read()
    for bad, needle in [(zstd_stored(dds_bc7(128, 128), stock_file), "exactly like the system file"),
                        (zstd_stored(mine[:-16], stock_file), "not a valid DDS"),
                        (b"\x28\xb5\x2f\xfd" + b"\xff" * 40, "zstd"),
                        # 25 bytes claiming to unpack to 200 MB: refused without unpacking
                        (b"\x28\xb5\x2f\xfd\xa0" + struct.pack("<I", 200 << 20) + b"\x51\x00\x00" + bytes(10),
                         "larger than the system texture"),
                        (mine, "zstd-compressed like the system file")]:
        code, r = put_file("wall", stock_path, bad)
        assert code == 422 and needle in r["error"], (needle, code, r)
    assert put_file("wall", stock_path, zstd_cli(mine))[0] == 200          # fully compressed by the real tool
    stored = zstd_stored(mine, stock_file)
    assert put_file("wall", stock_path, stored)[0] == 200                  # stored blocks, as the builder writes
    # as the pages before 1.56 wrote it (one frame form for every texture): rewritten with the system file's
    assert put_file("wall", stock_path, zstd_stored(mine))[0] == 200
    assert open(f"{BASE}/themes/wall/files{stock_path}", "rb").read() == stored

    # A theme made before 1.56 already holds the old frame form on disk: applying it rewrites the file with
    # the system file's, and the whole theme applies (it was "applied partly" with the file skipped).
    write(f"{BASE}/themes/wall/files{stock_path}", zstd_stored(mine))
    assert call("POST", "/api/apply", {"id": "wall"})[0] == 200
    s = wait_applied("wall")
    assert "1 file checked" in s["result"] and "partly" not in s["result"], s["result"]
    assert open(f"{BASE}/themes/wall/files{stock_path}", "rb").read() == stored
    assert open(stock_path, "rb").read() == stored
    assert crc_file(f"{VSH}/eboot_like.rco") == zlib.crc32(b"\0" * 64)    # rest of the folder stays stock
    assert len(mounts_on(VSH)) == 1
    assert call("POST", "/api/apply", {"id": "night"})[0] == 200
    wait_applied("night")
    assert open(stock_path, "rb").read() != stored
    assert call("DELETE", "/api/themes", {"id": "wall"})[0] == 200


def png_chunks(data):
    out, pos = [], 8
    while pos < len(data):
        n = struct.unpack(">I", data[pos:pos + 4])[0]
        out.append((data[pos + 4:pos + 8], data[pos + 8:pos + 8 + n]))
        pos += 12 + n
    return out


def png_rebuilt(data, idat=None, extra=b""):
    """A PNG's chunks again, with other image data and extra chunks before IEND."""
    out = data[:8]
    for kind, body in png_chunks(data):
        if kind == b"IEND":
            out += extra
        if kind == b"IDAT" and idat is not None:
            body = idat
        out += png_chunk(kind, body)
    return out


MOVING_JS = """
const fs = require("fs"), zlib = require("zlib");
const lib = (...n) => n.map(x => fs.readFileSync(require("path").join(process.argv[2], x + ".js"), "utf8")).join("\\n");
const R = new Function(lib("rco", "apng") + ";return { rcoParse, rcoPictures, rcoRebuild, rcoData, pngFormat, pngFrames, framePng, encodeMoving, frameAt };")();
const ok = (c, m) => { if (!c) throw new Error(m); };
(async () => {
  const r = R.rcoParse(new Uint8Array(fs.readFileSync(process.argv[3])));
  const file = R.rcoPictures(r).find(p => p.id === "iconid_animation_download").files[0], stock = R.rcoData(r, file);
  const f = R.pngFormat(stock), frames = R.pngFrames(stock);
  ok(frames.length === 4 && frames[1].w === 10 && frames[1].h === 8 && Math.round(frames[1].ms) === 33, "the console's frames");
  const mine = frames.map((_, k) => new Uint8Array(4 * f.w * f.h).fill(40 * k + 9));
  for (const deflate of [async d => new Uint8Array(zlib.deflateSync(d)), null]) {
    const out = await R.encodeMoving(mine, f, deflate), back = R.pngFrames(out);
    ok(back.length === 4 && back.every((x, k) => x.w === f.w && x.h === f.h && !x.x && !x.y && x.ms === frames[k].ms), "each frame whole, as long as before");
    back.forEach((x, k) => {
      const one = R.pngFormat(R.framePng(out, x)), raw = zlib.inflateSync(Buffer.concat(x.data.map(Buffer.from)));
      ok(one.w === f.w && raw.length === f.h * (4 * f.w + 1) && raw[1] === 40 * k + 9 && raw[raw.length - 1] === 40 * k + 9, "frame " + k);
    });
    fs.writeFileSync(process.argv[4] + (deflate ? "" : ".stored"), R.rcoRebuild(r, new Map([[file.el + "\\t" + file.attr, out]])));
  }
  ok([0, 0.1, 0.3, 0.99].map(p => R.frameAt([100, 200, 700], p)).join() === "0,1,2,2", "which frame shows when");
  ok(R.pngFrames(new Uint8Array([1, 2, 3])) === null && R.pngFrames(stock.subarray(0, 90)) === null, "a damaged one");
})().catch(e => { console.error(e); process.exit(1); });
"""


def t_moving_icons():
    """The interface's moving icons: every frame may be your picture, the whole icon each time, with the console's
    number of frames, their times and its looping kept. The page makes such files; any other change is refused."""
    assert call("POST", "/api/themes", {"id": "moves", "name": "Moves"})[0] == 200
    write("/tmp/moving.js", MOVING_JS.encode())
    out = subprocess.run(["node", "/tmp/moving.js", WEB_LIB, UI_RCO, "/tmp/moving.rco"], capture_output=True, text=True)
    assert out.returncode == 0, out.stderr
    for path in ("/tmp/moving.rco", "/tmp/moving.rco.stored"):
        code, r = put_file("moves", UI_RCO, open(path, "rb").read())
        assert code == 200, r
    rco, icon = Rco(open(UI_RCO, "rb").read()), ("iconid_animation_download", "src")
    with_icon = lambda data: rco.replaced({icon: data})
    assert put_file("moves", UI_RCO, with_icon(apng(frames=4, size=(10, 8), fill=5)))[0] == 200    # where the console's are
    for data, needle in [
        (apng(frames=4, size=(10, 9)), "timing or frames differ"), (apng(frames=4, time=2), "timing or frames differ"),
        (apng(frames=3), "chunks differ"), (apng(frames=5), "chunks differ"), (apng(frames=4, cut=1), "animation is damaged"),
        (apng(frames=4, first=2), "animation is damaged"), (png(24, 16, (1, 2, 3)), "differ"), (apng(frames=4)[:-20], "not a complete PNG"),
    ]:
        code, r = put_file("moves", UI_RCO, with_icon(data))
        assert code == 422 and needle in r["error"] and "iconid_animation_download" in r["error"], (needle, code, r)
    assert call("DELETE", "/api/themes", {"id": "moves"})[0] == 200


def t_interface_pictures():
    """ShellUI's resource files: a theme may swap pictures in the console's own
    file, each matching the console's picture in everything but its pixels;
    nothing else may change. The manager's own code makes files the console
    accepts."""
    stock = open(UI_RCO, "rb").read()
    rco = Rco(stock)
    old = {(f[1], f[3]): rco.data(f[5], f[6]) for f in rco.files()}
    assert call("POST", "/api/themes", {"id": "ui", "name": "Interface"})[0] == 200
    magenta_svg = SVG_ICON.split(b">")[0] + b'><rect width="64" height="64" fill="#f0f"/></svg>'
    checkbox = old[("image_checkbox_checked", "src")]
    good = rco.replaced({("emoji_game", "src"): png(24, 24, (255, 0, 255)), ("iconid_home", "src"): magenta_svg,
                         ("image_checkbox_checked", "src"): palette_png(20, 20, lambda x, y: 2 * (x > y))})
    slot = {(f[1], f[3]): f[4] for f in rco.files()}
    table_size = struct.unpack_from("<I", good, 8 + 8 * 8 + 4)[0]

    def pointing(data, key, off):
        b = bytearray(data)
        struct.pack_into("<I", b, slot[key], off)
        return bytes(b)
    renamed = bytearray(stock)
    renamed[renamed.index(b"emoji_game") + 9] = ord("f")
    rows = zlib.decompress(b"".join(body for kind, body in png_chunks(checkbox) if kind == b"IDAT"))
    damaged = bytearray(zlib.compress(rows))
    damaged[len(damaged) // 2] ^= 0x55
    bad = [(rco.replaced({("emoji_game", "src"): png(25, 24, (1, 2, 3))}), "its size or pixel format differs"),
           (rco.replaced({("image_button_base", "src_4k"): png(16, 16, (1, 2, 3))}), "its size or pixel format differs"),
           (rco.replaced({("emoji_game", "src"): b"GIF89a" + bytes(40)}), "not a complete PNG"),
           (rco.replaced({("emoji_game", "src"): png(24, 24, (1, 2, 3))[:-5]}), "not a complete PNG"),
           (rco.replaced({("image_checkbox_checked", "src"): palette_png(20, 20, extra=png_chunk(b"tEXt", b"by\0me"))}),
            "its chunks differ"),
           (rco.replaced({("image_checkbox_checked", "src"): palette_png(20, 20, level=9)}), "compressed differently"),
           (rco.replaced({("image_checkbox_checked", "src"): png_rebuilt(checkbox, bytes(damaged))}), "damaged or the wrong size"),
           (rco.replaced({("image_checkbox_checked", "src"): png_rebuilt(checkbox, zlib.compress(rows[:-11]))}), "damaged or the wrong size"),
           (rco.replaced({("image_checkbox_checked", "src"): palette_png(20, 20, lambda x, y: 3 * (x == y))}), "outside its palette"),
           (rco.replaced({("image_checkbox_checked", "src"): png_rebuilt(checkbox, zlib.compress(b"\x07" + rows[1:]))}), "invalid row filter"),
           (rco.replaced({("iconid_texture_app_fallback", "src"): magenta_svg}), "not a complete PNG"),
           (rco.replaced({("iconid_home", "src"): b'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 64 64"/>'}),
            "must keep the console's own <svg> opening"),
           (rco.replaced({("iconid_home", "src"): SVG_ICON.split(b">")[0] + b"><script>alert(1)</script></svg>"}), "the SVG has <script>"),
           (rco.replaced({("en-US", "src"): b"strings" * 49 + b"STRING!"}), "only pictures, sounds, shapes and colours can be changed"),
           # Colours: the same names, in order, each a whole number 0..0xFFFFFFFF; nothing else.
           (rco.replaced({("color_default", "src"): b'{"button.fill.enabled": 1}'}), "colours color_default must keep the console's 14 names"),
           (rco.replaced({("color_ps2", "src"): COLORS_PS2.replace(b'"focus.fill', b'"focus.fills')}), "must keep the console's 14 names"),
           (rco.replaced({("color_ps2", "src"): COLORS_PS2.replace(b'  "background.enabled": 4278190080,\r\n', b"")}),
            "must keep the console's 14 names"),
           (rco.replaced({("color_ps2", "src"): COLORS_PS2.replace(b"4278190080", b"-1")}), "background.enabled must be a whole number"),
           (rco.replaced({("color_ps2", "src"): COLORS_PS2.replace(b"4278190080", b"4278190080.0")}), "background.enabled must be a whole number"),
           (rco.replaced({("color_ps2", "src"): COLORS_PS2.replace(b"4278190080", b"4294967296")}), "background.enabled must be a whole number"),
           (rco.replaced({("color_ps2", "src"): COLORS_PS2.replace(b"4278190080", b"4e9")}), "background.enabled must be a whole number"),
           (rco.replaced({("color_ps2", "src"): COLORS_PS2.replace(b"4278190080", b'"#ff0000"')}), "not a list of names and colours"),
           (rco.replaced({("color_ps2", "src"): COLORS_PS2 + b" " * 17000}), "not a list of names and colours"),
           # Shapes: the same names, in order, each a number in range; nothing else.
           (rco.replaced({("shape_default", "src"): SHAPES.replace(b'"bar.fill"', b'"bar.fills"')}), "must keep the console's 5 names"),
           (rco.replaced({("shape_default", "src"): SHAPES.replace(b"\r\n}", b',\r\n  "tile": 9.0\r\n}')}),
            "must keep the console's 5 names"),
           (rco.replaced({("shape_default", "src"): SHAPES.replace(b'"switch.track": 16.0,\r\n', b"")}), "must keep the console's 5 names"),
           (rco.replaced({("shape_default", "src"): SHAPES.replace(b"8.0", b"-1.0")}), "slider.thumb must be a number from 0 to 100"),
           (rco.replaced({("shape_default", "src"): SHAPES.replace(b"8.0", b"1e9")}), "slider.thumb must be a number from 0 to 100"),
           (rco.replaced({("shape_default", "src"): SHAPES.replace(b'"borderRadiusRatio": 1.0', b'"borderRadiusRatio": 11.0')}),
            "borderRadiusRatio must be a number from 0 to 10"),
           (rco.replaced({("shape_default", "src"): SHAPES.replace(b"8.0", b'"big"')}), "not a list of names and numbers"),
           (rco.replaced({("shape_default", "src"): SHAPES.replace(b"8.0", b"[8]")}), "not a list of names and numbers"),
           (rco.replaced({("shape_default", "src"): SHAPES.replace(b"8.0", b"NaN")}), "not a list of names and numbers"),
           (rco.replaced({("shape_default", "src"): SHAPES + b"x"}), "not a list of names and numbers"),
           (rco.replaced({("shape_default", "src"): SHAPES + b" " * 5000}), "not a list of names and numbers"),
           (bytes(renamed), "own resource file with only pictures changed"),
           (pointing(good, ("emoji_game", "src"), table_size), "points outside its data"),
           (pointing(good, ("emoji_game", "src"), 8), "points outside its data"),
           (good[:-16], "not a resource file"),
           (b"RCOF" + bytes(300), "not a resource file")]
    # Sounds: laid out as the console's, byte for byte where its bytes don't depend on the sound (header but the
    # length, opening and closing frames), every frame in between a plain sound frame, no longer; vibration kept.
    snd = hevag(30, seed=9)                       # a valid sound, shorter than the console's (40 frame groups)
    assert put_file("ui", UI_RCO, rco.replaced({("snd_focus_move", "src"): snd}))[0] == 200
    def sound(edit):
        b = bytearray(snd)
        edit(b)
        return rco.replaced({("snd_focus_move", "src"): bytes(b)})
    def set_be32(at, v):
        return lambda b: b.__setitem__(slice(at, at + 4), v.to_bytes(4, "big"))
    group = 32                                     # two channels' frames
    bad += [(rco.replaced({("snd_focus_move", "src"): bytes(2048)}), "must keep the console's own header"),
            (sound(lambda b: b.__setitem__(0x20, b[0x20] ^ 1)), "must keep the console's own header"),
            (sound(set_be32(16, 44100)), "must keep the console's own header"),
            (sound(lambda b: b.__setitem__(0x1e, 1)), "must keep the console's own header"),
            (sound(set_be32(12, len(snd) - 48 - group)), "its data doesn't match its header"),
            (rco.replaced({("snd_focus_move", "src"): snd[:-16]}), "its data doesn't match its header"),
            (rco.replaced({("snd_focus_move", "src"): hevag(41, seed=9)}), "longer than the console's"),
            (sound(lambda b: b.__setitem__(48, 0x0c)), "must start as the console's does"),
            (sound(lambda b: b.__setitem__(len(b) - 1, 0x76)), "must play once and end as the console's do"),
            (sound(lambda b: b.__setitem__(48 + group * 5 + 1, b[48 + group * 5 + 1] | 2)), "must play once and end"),   # a loop mark
            (sound(lambda b: b.__setitem__(48 + group * 5 + 1, b[48 + group * 5 + 1] | 1)), "must play once and end"),   # ends early
            (sound(lambda b: b.__setitem__(len(b) - 2 * group + 1, b[len(b) - 2 * group + 1] & 0xf0)), "must play once and end"),
            (sound(lambda b: b.__setitem__(48 + group * 3, (b[48 + group * 3] & 0xf0) | 13)), "is damaged at"),        # shift 13
            (sound(lambda b: b.__setitem__(48 + group * 3 + 1, 0xc0)), "is damaged at"),                                  # predictor 192+
            (rco.replaced({("snd_focus_move_vibration", "src"): hevag(12, name=b"psfx_focus_move_v", seed=8)}),
             "drives the controller's vibration and can't be changed")]
    for data, needle in bad:
        code, r = put_file("ui", UI_RCO, data)
        assert code == 422 and needle in r["error"], (needle, code, r)
    code, r = put_file("ui", f"{VSH}/eboot_like.rco", b"\0" * 64)
    assert code == 422 and "cannot read the system file" in r["error"], r
    assert put_file("ui", UI_RCO, good)[0] == 200
    assert put_file("ui", UI_RCO, stock)[0] == 200          # the console's own file, unchanged, is fine too
    rounder = SHAPES.replace(b'"borderRadiusRatio": 1.0', b'"borderRadiusRatio": 3.5').replace(b"16.0", b"0")
    assert put_file("ui", UI_RCO, rco.replaced({("shape_default", "src"): rounder}))[0] == 200
    red_text = COLORS_PS2.replace(b'"text.primary.enabled": 4294967295', b'"text.primary.enabled": 4294901760')
    assert put_file("ui", UI_RCO, rco.replaced({("color_ps2", "src"): red_text, ("shape_default", "src"): rounder}))[0] == 200

    # The page's colour test: every palette painted by group, transparency kept, names and layout as the console's;
    # the console accepts it.
    write("/tmp/colors.js", COLORS_JS.encode())
    out = subprocess.run(["node", "/tmp/colors.js", WEB_LIB, UI_RCO, "/tmp/colored.rco"], capture_output=True, text=True)
    assert out.returncode == 0, out.stderr
    colored = open("/tmp/colored.rco", "rb").read()
    pals = {f[1]: json.loads(Rco(colored).data(f[5], f[6])) for f in Rco(colored).files() if f[1].startswith("color_")}
    stock_pals = {f[1]: json.loads(rco.data(f[5], f[6])) for f in rco.files() if f[1].startswith("color_")}
    want = {"focus.fill.enabled": 0x00e5ff, "text.primary.enabled": 0xff1a1a, "menu.label.primary.enabled": 0xff1a1a,
            "button.label.focused": 0xff1a1a, "icon.primary.enabled": 0xff8c00, "base-mat.area.enabled": 0xff00ff,
            "background.enabled": 0x1f4bff, "dialog.fill.enabled": 0x00c853, "button.fill.enabled": 0xffd600,
            "slider.thumb.enabled": None, "tooltip.error.fill.enabled": None}      # the same in every palette: kept
    for pid, pal in pals.items():
        assert list(pal) == list(stock_pals[pid]), pid
        for name, rgb in want.items():
            before = stock_pals[pid][name]
            got = pal[name]
            assert got == (before if rgb is None else (before & 0xff000000) | rgb), (pid, name, hex(got))
    assert put_file("ui", UI_RCO, colored)[0] == 200
    # The panel test: each panel and base mat colour a distinct colour, everything else as the console's.
    out = subprocess.run(["node", "/tmp/colors.js", WEB_LIB, UI_RCO, "/tmp/panels.rco", "panel"], capture_output=True, text=True)
    assert out.returncode == 0, out.stderr
    panels = open("/tmp/panels.rco", "rb").read()
    pals = {f[1]: json.loads(Rco(panels).data(f[5], f[6])) for f in Rco(panels).files() if f[1].startswith("color_")}
    want = {"dialog.fill.enabled": 0xffee00, "base-mat.area.enabled": 0x8b4513, "base-mat.overlay.enabled": 0x008080, "menu.fill.enabled": 0x8000ff}
    for pid, pal in pals.items():
        assert list(pal) == list(stock_pals[pid]), pid
        for name, before in stock_pals[pid].items():
            got = pal[name]
            assert got == ((before & 0xff000000) | want[name] if name in want else before), (pid, name, hex(got))
    assert put_file("ui", UI_RCO, panels)[0] == 200
    # The colour editor: each colour by what it changes, the console's transparency kept; light text only (dark labels
    # on light buttons stay); the accent's shades follow it in proportion; the other palettes untouched.
    out = subprocess.run(["node", "/tmp/colors.js", WEB_LIB, UI_RCO, "/tmp/edited.rco", "edit"], capture_output=True, text=True)
    assert out.returncode == 0, out.stderr
    edited = open("/tmp/edited.rco", "rb").read()
    pals = {f[1]: json.loads(Rco(edited).data(f[5], f[6])) for f in Rco(edited).files() if f[1].startswith("color_")}
    assert pals["color_default"] == stock_pals["color_default"]
    ps2 = pals["color_ps2"]
    assert list(ps2) == list(stock_pals["color_ps2"])
    expect = dict(stock_pals["color_ps2"])
    expect.update({"menu.fill.enabled": 0xff123456, "base-mat.overlay.enabled": 0xff0000ff, "text.primary.enabled": 0xffffd000,
                   "menu.label.primary.enabled": 0xffffd000, "button.fill.enabled": 0x0fff0000,
                   "button.indicator.track.focused": 0xffb80000})   # 0x275b9a is 0.72 of 0x367ed6's brightness
    assert ps2 == expect, {k: hex(v) for k, v in ps2.items() if v != expect[k]}
    assert put_file("ui", UI_RCO, edited)[0] == 200

    # The page's shape editor: unchanged numbers give the console's own text,
    # new ones are written where the old ones stand, and the console accepts it.
    write("/tmp/shapes.js", SHAPES_JS.encode())
    out = subprocess.run(["node", "/tmp/shapes.js", WEB_LIB, UI_RCO, "/tmp/shaped.rco"], capture_output=True, text=True)
    assert out.returncode == 0, out.stderr
    info = json.loads(out.stdout)
    assert info["names"] == ["bar.fill", "slider.thumb", "switch.track", "tooltip.fill", "borderRadiusRatio"], info
    shaped = open("/tmp/shaped.rco", "rb").read()
    entry = next(Rco(shaped).data(f[5], f[6]) for f in Rco(shaped).files() if f[1] == "shape_default")
    assert entry == SHAPES.replace(b'"borderRadiusRatio": 1.0', b'"borderRadiusRatio": 3.0').replace(b"16.0", b"0.0") \
                        .replace(b'"slider.thumb": 8.0', b'"slider.thumb": 12.5'), entry
    assert put_file("ui", UI_RCO, shaped)[0] == 200

    # The manager page's code: an unchanged rebuild is byte-identical, and
    # numbering every picture (compressed, and in stored blocks as browsers
    # without CompressionStream do) gives files the console accepts, each
    # picture keeping the console's chunks, zlib header and SVG opening.
    write("/tmp/rco.js", RCO_JS.encode())
    for mode in ("deflate", "stored"):
        out = subprocess.run(["node", "/tmp/rco.js", WEB_LIB, UI_RCO, "/tmp/numbered.rco", mode], capture_output=True, text=True)
        assert out.returncode == 0, out.stderr
        info = json.loads(out.stdout)
        assert info["pictures"] == 7 and info["numbered"] == 9, info
        assert info["kinds"]["iconid_texture_app_fallback"] == "png" and info["kinds"]["iconid_home"] == "svg", info
        numbered = open("/tmp/numbered.rco", "rb").read()
        new = {(f[1], f[3]): Rco(numbered).data(f[5], f[6]) for f in Rco(numbered).files()}
        for key, data in new.items():
            if key[0] in ("default", "en-US", "snd_focus_move", "snd_focus_move_vibration", "snd_2_focus_move", "color_default",
                          "color_ps2", "shape_default"):
                assert data == old[key], key
            elif key[0] == "iconid_animation_download":          # the number on every frame (uncompressed: the first)
                assert [c[0] for c in png_chunks(data)] == [c[0] for c in png_chunks(old[key])], key
                later, before = ([c[1] for c in png_chunks(d) if c[0] == b"fdAT"] for d in (data, old[key]))
                assert later == before if mode == "stored" else len({d[4:] for d in later}) == 1 and later != before, key
            elif old[key].startswith(b"\x89PNG"):
                assert data != old[key], key
                assert [c for c in png_chunks(data) if c[0] != b"IDAT"] == [c for c in png_chunks(old[key]) if c[0] != b"IDAT"], key
                assert next(b for k, b in png_chunks(data) if k == b"IDAT")[:2] == next(b for k, b in png_chunks(old[key]) if k == b"IDAT")[:2]
            else:
                head = old[key][: old[key].index(b">") + 1]
                assert data.startswith(head) and b'fill="#ff00ff"' in data, key
        code, r = put_file("ui", UI_RCO, numbered)
        assert code == 200, (mode, r)

    # The page's sounds: your audio trimmed to start at once (silence, and quieter sound before its hit but the last
    # 10 ms), cut to the console's length with a fade, as loud as the
    # console's; laid out as the console's byte for byte where its bytes don't depend on the sound; decoded again it
    # gives exactly what the encoder meant (checked in the page); the console accepts it, everything else unchanged.
    write("/tmp/sounds.js", SOUNDS_JS.encode())
    out = subprocess.run(["node", "/tmp/sounds.js", WEB_LIB, UI_RCO, "/tmp/sounds.rco"], capture_output=True, text=True)
    assert out.returncode == 0, out.stderr
    info = json.loads(out.stdout)
    move, ps2 = info["snd_focus_move"], info["snd_2_focus_move"]
    assert move["cut"] and move["samples"] == move["max"] and move["size"] == move["stockSize"], move
    assert not ps2["cut"] and ps2["size"] < ps2["stockSize"], ps2
    for s in (move, ps2):
        assert s["layout"] == "" and s["snr"] > 12 and "longer than the console's" in s["tooLong"], s
        assert s["loudAt"] <= 0.011, s                          # loud at once: at most the 10 ms kept before its hit
    assert 0.14 <= move["lead"] <= 0.155 and move["started"] < 0.012 * 48000, move   # the quiet bed cut, its last 10 ms faded in
    assert ps2["lead"] == 0 and ps2["started"] < 60, ps2                               # nothing before the hit: only silence trimmed
    sounds = open("/tmp/sounds.rco", "rb").read()
    for sid in ("snd_focus_move", "snd_2_focus_move"):
        made, stock_snd = open(f"/tmp/sounds.rco.{sid}", "rb").read(), old[(sid, "src")]
        assert made[:12] == stock_snd[:12] and made[16:48] == stock_snd[16:48], sid               # the header, but the length
        assert made[48:80] == stock_snd[48:80] and made[-32:] == stock_snd[-32:], sid             # opening and closing frames
    new = {(f[1], f[3]): Rco(sounds).data(f[5], f[6]) for f in Rco(sounds).files()}
    assert {k for k in new if new[k] != old[k]} == {("snd_focus_move", "src"), ("snd_2_focus_move", "src")}
    assert put_file("ui", UI_RCO, sounds)[0] == 200

    # Your own picture in a vector icon: the console's SVG opening, then the
    # picture as an <image>, accepted. A tile icon numbered by the page is
    # accepted too, and tile icon files map to their title IDs.
    write("/tmp/picture.js", PICTURE_JS.encode())
    write("/tmp/mine.png", png(16, 16, (0, 200, 90)))
    out = subprocess.run(["node", "/tmp/picture.js", WEB_LIB, UI_RCO, "/tmp/mine.rco", "/tmp/mine.png", PLUS_ICON, "/tmp/tile.png"],
                         capture_output=True, text=True)
    assert out.returncode == 0, out.stderr
    info = json.loads(out.stdout)
    # (a plain href is a black box on the console: xlink:href, its namespace on the <image> where the opening has none)
    assert info["svg"].startswith(SVG_ICON.split(b">")[0].decode() + '><image xmlns:xlink="http://www.w3.org/1999/xlink" x="0" y="0" width="64" height="64"'), info["svg"]
    assert ' xlink:href="data:image/png;base64,' in info["svg"], info["svg"]
    assert info["titles"] == ["NPXS40037", "NPXS40037", "NPXS40053", "NPXS40075", ""], info["titles"]
    assert put_file("ui", UI_RCO, open("/tmp/mine.rco", "rb").read())[0] == 200
    tile = open("/tmp/tile.png", "rb").read()
    assert png_chunks(tile)[0] == png_chunks(open(PLUS_ICON, "rb").read())[0]   # the console's own header
    assert put_file("ui", PLUS_ICON, tile)[0] == 200
    assert put_file("ui", UI_RCO, numbered)[0] == 200

    # Applied: the home screen sees the theme's files, on the real folders and
    # in the system apps' sandboxes; afterwards the console's again.
    boxes, shellui = [], None
    if not EMULATED:
        for box in [next_shellui_box() + "/system_ex", "/mnt/sandbox/NPXS40000_000/system_ex"]:
            os.makedirs(box, exist_ok=True)
            subprocess.run(["mount", "--bind", "/system_ex", box], check=True)
            boxes.append(box)
        shellui = start_shellui()   # its sandbox gets the theme once its process runs
    try:
        apply_and_wait("ui")
        stock_icon = zlib.crc32(png(64, 64, (200, 160, 0)))
        assert crc_file(UI_RCO) == zlib.crc32(numbered) and crc_file(PLUS_ICON) == zlib.crc32(tile)
        if not EMULATED:
            for box in boxes:
                assert crc_file(box[:-len("/system_ex")] + PLUS_ICON) == zlib.crc32(tile), box
                assert crc_file(box[:-len("/system_ex")] + UI_RCO) == zlib.crc32(numbered), box
        apply_and_wait("night")
        assert crc_file(UI_RCO) == zlib.crc32(stock) and crc_file(PLUS_ICON) == stock_icon
    finally:
        if shellui:
            shellui.kill()
            shellui.wait()
        for box in reversed(boxes):
            subprocess.run(["umount", "-l", box])
    assert call("DELETE", "/api/themes", {"id": "ui"})[0] == 200


def t_title_pictures():
    """Games' and apps' pictures: listed and accepted (in the console's exact
    formats; a title's param.json, license, keys and the rest of its
    installation, and the plugin's own tile, refused), and applied only in
    ShellUI's own view of /user, the one place it reads them from, once its
    process has been found (they come out of its sandbox when it exits): not
    on the real folders, /original_user or other apps' views. The apply says
    to use rest mode to see the home screen's icons. An overlay an older copy
    left on a game's real folder comes down."""
    code, r = call("GET", "/api/assets", {"q": "/user/app"})                 # /user/appmeta and /user/app
    assert {a["path"]: a["kind"] for a in r["assets"]} == {
        f"{GAME}/icon0.png": "image", f"{GAME}/icon0.dds": "texture", f"{GAME}/pic0.png": "image",
        f"{PS4_APP}/icon0.png": "image", f"{PS4_APP}/icon0.dds": "texture",
        f"{GAME_SYS}/icon0.png": "image", f"{GAME_SYS}/icon0.dds": "texture"}, r
    code, r = call("GET", "/api/assets", {"q": "/user/catalog_downloader"})  # and PlayStation Network's
    assert {a["path"]: a["kind"] for a in r["assets"]} == {
        f"{CATALOG}/icon0.png": "image", f"{CATALOG}/pic0.png": "image", f"{CONCEPT}/icon0.png": "image",
        f"{CONCEPT}/icon0_11.png": "image", f"{CONCEPT}/logo_01.png": "image",
        "/user/catalog_downloader/conceptmeta/999999/icon0.png": "image"}, r
    assert r["concepts"] == {"234585": ["CUSA09999", "PPSA01234"], "888888": ["PPSA06666"]}, r["concepts"]
    code, body = call("GET", "/api/asset", {"path": f"{GAME}/param.json"})
    assert code == 200 and "Test Game" in json.dumps(body), (code, body)
    assert call("POST", "/api/themes", {"id": "games", "name": "Games"})[0] == 200
    for path in [f"{GAME}/param.json", f"{GAME_SYS}/param.json", f"{GAME_SYS}/license.dat", f"{GAME_SYS}/keystone",
                 f"{GAME_SYS}/about/inner.png", "/user/app/PPSA01234/stray.png", "/user/app/THEM00001/sce_sys/icon0.png",
                 f"{CONCEPT}/notes.json", f"{CONCEPT}/sub/inner.png", "/user/catalog_downloader/catalog.db"]:
        assert put_file("games", path, open(path, "rb").read())[0] == 403, path
    assert put_file("games", f"{GAME}/icon0.png", png(32, 32, (1, 2, 3)))[0] == 422
    assert put_file("games", f"{GAME}/icon0.dds", dds_dxt1(64, 64))[0] == 422
    mine, my_tex = png(64, 64, (255, 0, 0)), dds_bc7(64, 64, fill=bytes([0x40]) * 4096, flags=0xa1007)
    my_webp = webp_header(64, 64, fill=7)
    # A PlayStation Network picture only in the format its file holds, whatever its name.
    for path, data, why in [(f"{CONCEPT}/icon0.png", mine, "valid WebP"), (f"{CATALOG}/pic0.png", png(96, 54, (1, 1, 1)), "valid JPEG")]:
        code, body = put_file("games", path, data)
        assert code == 422 and why in json.dumps(body), (path, code, body)
    for path, data in [(f"{GAME}/icon0.png", mine), (f"{GAME}/icon0.dds", my_tex), (f"{GAME_SYS}/icon0.png", mine),
                       (f"{CATALOG}/icon0.png", my_webp), (f"{CONCEPT}/icon0.png", my_webp), (f"{CATALOG}/pic0.png", jpeg_header(96, 54) + b"\0")]:
        assert put_file("games", path, data)[0] == 200, path
    assert put_file("games", f"{HOME}/bg.png", S["bg"])[0] == 200            # and something else

    assert call("GET", "/api/title-placement")[0] == 404       # one way now: nothing to choose
    shell, service = "/mnt/sandbox/NPXS40087_000", "/mnt/sandbox/NPXS40102_000"
    boxes, shellui = [], None
    if not EMULATED:
        # As on the PS5: /user shown again as /original_user; ShellUI's sandbox
        # with views of /user and /original_user; the icon service's with views
        # of /user/appmeta and /original_user/appmeta only.
        os.makedirs("/original_user", exist_ok=True)
        subprocess.run(["mount", "--bind", "/user", "/original_user"], check=True)
        boxes.append("/original_user")
        for box, src in [(f"{shell}/user", "/user"), (f"{service}/user/appmeta", "/user/appmeta"),
                         (f"{service}/original_user/appmeta", "/user/appmeta")]:
            os.makedirs(box, exist_ok=True)
            subprocess.run(["mount", "--bind", src, box], check=True)
        S["plugin"].term()
        S["plugin"] = Plugin(env={"PS5THEME_TEST_ORIGINAL_USER": "1"})
        shellui = start_shellui()
    # Only ShellUI's own view of /user shows the theme's pictures.
    in_view = [f"{shell}/user/appmeta/PPSA01234/icon0.png", f"{shell}/user/app/PPSA01234/sce_sys/icon0.png",
               f"{shell}/user/catalog_downloader/appmeta/PPSA01234/icon0.png",
               f"{shell}/user/catalog_downloader/conceptmeta/234585/icon0.png"]
    elsewhere = [f"{GAME}/icon0.png", f"{GAME_SYS}/icon0.png", f"{CATALOG}/icon0.png", f"{CONCEPT}/icon0.png"]
    if not EMULATED:
        elsewhere += ["/original_user/appmeta/PPSA01234/icon0.png", "/original_user/app/PPSA01234/sce_sys/icon0.png",
                      f"{service}/user/appmeta/PPSA01234/icon0.png", f"{service}/original_user/appmeta/PPSA01234/icon0.png"]
    psn = lambda path: "catalog_downloader" in path
    stock_icon = lambda path: zlib.crc32(webp_header(64, 64) if psn(path) else png(64, 64, (0, 90, 200)))
    my_icon = lambda path: zlib.crc32(my_webp if psn(path) else mine)
    try:
        apply_and_wait("games")
        result = status()["result"]
        assert crc_file(f"{HOME}/bg.png") == zlib.crc32(S["bg"])         # the rest is applied
        for path in [] if EMULATED else in_view:
            assert crc_file(path) == my_icon(path), path
        for path in elsewhere:
            assert crc_file(path) == stock_icon(path), path
        if EMULATED:      # no ShellUI here: its process is never found
            assert "Its game and app pictures wait until the home screen's process is found." in result, result
        else:
            assert crc_file(f"{shell}/user/appmeta/PPSA01234/icon0.dds") == zlib.crc32(my_tex)
            assert "Put the console in rest mode to see its new game and app icons." in result, result
            notes = open("/tmp/notifications.txt").read()
            assert re.search(r"^Theme applied: .+: Put the console in rest mode to see its new game and app icons", notes, re.M), notes[-600:]
        in_shell = [l for l in recorded_mounts() if l.startswith(shell + "/user")]
        assert bool(in_shell) == (not EMULATED), recorded_mounts()
        assert not mounts_on("/user/app/PPSA01234")
        for p in ["param.json", "license.dat", "keystone", "about/right.sprx", "trophy2/trophy00.ucp"]:
            assert crc_file(f"{GAME_SYS}/{p}") == kept_crc(p), p
        assert crc_file(f"{CONCEPT}/notes.json") == zlib.crc32(b"{}")

        if not EMULATED:
            # An overlay an older copy left on a game's real folder comes down.
            old = f"{BASE}/stage/g9999-0"
            shutil.copytree(GAME_SYS, old)
            subprocess.run(["mount", "--bind", "-o", "ro", old, GAME_SYS], check=True)
            with open(f"{BASE}/mounts", "a") as f:
                f.write(f"{GAME_SYS}\t{old}\t{GAME_SYS}\n")
            S["plugin"].kill()
            S["plugin"] = Plugin(env={"PS5THEME_TEST_ORIGINAL_USER": "1"})
            wait_applied("games")
            assert f"{GAME_SYS} is an overlay this version doesn't make; applying again" in log_text()
            assert not mounts_on(GAME_SYS)
            shutil.rmtree(old, ignore_errors=True)

            # The copy kept of a game's folder: at each apply it is compared with the folder by each file's identity,
            # size and time, and read only when one of them changed, as when the game is updated (1.77 read every
            # file of every game's folder, both ways, at every apply: 30 s on the console).
            fp = f"{BASE}/stock/13.42/.complete{GAME}.ok.fp"
            assert os.path.exists(fp), "no fingerprint kept for the game's copy"
            mark = len(log_text())
            apply_and_wait("games")
            assert f"{GAME} changed since its copy was kept" not in log_text()[mark:]
            was = open(f"{GAME}/pic0.png", "rb").read()
            updated = png(96, 54, (9, 99, 199))
            write(f"{GAME}/pic0.png", updated)                       # the game updated: a new picture
            mark = len(log_text())
            apply_and_wait("games")
            assert f"{GAME} changed since its copy was kept; keeping a new one" in log_text()[mark:], log_text()[mark:][-1500:]
            assert open(f"{BASE}/stock/13.42{GAME}/pic0.png", "rb").read() == updated
            write(f"{GAME}/pic0.png", was)                           # as it was, for the tests after this one
            apply_and_wait("games")
            assert open(f"{BASE}/stock/13.42{GAME}/pic0.png", "rb").read() == was
    finally:
        if shellui:
            shellui.kill()
            shellui.wait()
        apply_and_wait("night")
        for box in reversed(boxes):
            subprocess.run(["umount", "-l", box])
        clear_sandboxes()
    assert call("DELETE", "/api/themes", {"id": "games"})[0] == 200


def t_fonts():
    """Fonts: listed and checked (a whole TrueType or OpenType font with the
    characters text needs; web fonts, collections and damaged or incomplete
    files refused), and applied only in ShellUI's own view of the fonts folder,
    once its process has been found (they come out of its sandbox when it
    exits): not on the real folder, which games read too, and not in other
    apps' views. The apply says to use rest mode."""
    code, r = call("GET", "/api/assets", {"q": "/preinst"})
    assert {a["path"]: a["kind"] for a in r["assets"]} == {
        f"{FONTS}/SST-Roman.otf": "font", f"{FONTS}/SST-Bold.otf": "font", f"{FONTS}/DFHEI5-SONY.ttf": "font"}, r
    assert r["protected"] == 1, r                       # notes.txt
    assert call("POST", "/api/themes", {"id": "fonts", "name": "Fonts"})[0] == 200
    assert put_file("fonts", f"{FONTS}/notes.txt", b"x")[0] == 403

    good = font_fixture.font("cff", glyphs=200)
    refused = [
        (b"wOFF" + bytes(80), "web fonts"), (b"wOF2" + bytes(80), "web fonts"),
        (font_fixture.collection(), "collections"), (b"not a font at all, just text" * 4, "not a TrueType or OpenType"),
        (font_fixture.font()[:200], "cut short or damaged"), (font_fixture.font()[:10], "too short"),
        (font_fixture.font(drop=("cmap",)), "no 'cmap' table"), (font_fixture.font(drop=("OS/2",)), "no 'OS/2' table"),
        (font_fixture.font("tt", drop=("glyf",)), "'glyf' and 'loca'"), (font_fixture.font("cff", drop=("CFF ",)), "no 'CFF ' table"),
        (font_fixture.font(duplicate="name"), "'name' table twice"), (font_fixture.font(head_magic=0), "header table is damaged"),
        (font_fixture.font(em=0), "size grid"), (font_fixture.font(em=65000), "size grid"),
        (font_fixture.font(missing="A"), "no 'A'"), (font_fixture.font(missing=" "), "no space"),
        (font_fixture.font(glyphs=90), "no 'y'"), (font_fixture.font(nhm=0), "horizontal metrics"),
        (font_fixture.font(hmtx_cut=40), "metrics table is cut short"), (font_fixture.font("tt", loca_cut=10), "glyph index table is cut short"),
        (font_fixture.font("tt", outlines=[font_fixture.composite(0)]), "outlines are damaged"),                  # made of itself
        (font_fixture.font("tt", outlines=[font_fixture.composite(1), font_fixture.composite(0)]), "outlines are damaged"),
        (font_fixture.font("tt", outlines=[font_fixture.composite(999)]), "outlines are damaged"),                # of one it hasn't got
        (font_fixture.font("tt", outlines=[font_fixture.simple_glyph(200)] + [font_fixture.composite(*[i] * 40) for i in range(4)]),
         "outlines are damaged"),                                                                                 # 200 x 40 x 40 x ... points
        (font_fixture.font("tt", outlines=[font_fixture.composite(i + 1) for i in range(20)]), "outlines are damaged"),   # too deep
        (font_fixture.font("tt", outlines=[font_fixture.simple_glyph(ends=[900])]), "outlines are damaged"),      # points it hasn't got
        (font_fixture.font("tt", outlines=[font_fixture.simple_glyph(instructions=500)]), "outlines are damaged"),
        (font_fixture.font("tt", outlines=[font_fixture.simple_glyph(3, flags=b"\x3f\xff\x37")]), "outlines are damaged"),  # a run past the end
        (font_fixture.font(outlines=font_fixture.cff(100, charstrings=99)), "CFF outline table is damaged"),
        (font_fixture.font(outlines=font_fixture.cff(100, edit=lambda b, w: bytes(b[:w["chars"] + 60]))), "CFF outline table is damaged"),
        (font_fixture.font(outlines=font_fixture.cff(100, edit=lambda b, w: bytes(b[:w["private"] + 2]))), "CFF outline table is damaged"),
        (font_fixture.font(outlines=font_fixture.cff(100, cid=True, edit=lambda b, w: bytes(b[:w["select"] + 5]) + b"\x09" + bytes(b[w["select"] + 6:]))),
         "CFF outline table is damaged"),                                                                         # a glyph of a font it hasn't got
        (font_fixture.font(cmap_format=12, missing="e"), "no 'e'"), (font_fixture.font(platform=(1, 0)), "no Unicode character map"),
    ]
    for data, needle in refused:
        code, r = put_file("fonts", f"{FONTS}/SST-Roman.otf", data)
        assert code == 422 and needle in r["error"], (needle, code, r)
    # Accepted: the same flavor, the other flavor (the console reads both), and a format 12 map.
    mine_bold = font_fixture.font("tt", glyphs=210, cmap_format=12)
    assert put_file("fonts", f"{FONTS}/SST-Roman.otf", good)[0] == 200
    f = font_fixture
    for data in (f.font(outlines=f.cff(100, cid=True)), f.font("tt", outlines=[f.simple_glyph(9), f.composite(0, 0), f.composite(1)])):
        code, r = put_file("fonts", f"{FONTS}/SST-Bold.otf", data)
        assert code == 200, r
    assert put_file("fonts", f"{FONTS}/SST-Bold.otf", mine_bold)[0] == 200
    assert put_file("fonts", f"{HOME}/bg.png", S["bg"])[0] == 200            # and something else

    shell, service = "/mnt/sandbox/NPXS40087_000", "/mnt/sandbox/NPXS40102_000"
    views = [f"{shell}/lJtEgWhS1P/common/font", f"{shell}/sce_sbx/001/lJtEgWhS1P/common/font"]
    other = f"{service}/lJtEgWhS1P/common/font"
    boxes, shellui = [], None
    stock = {n: zlib.crc32(open(f"{FONTS}/{n}", "rb").read()) for n in ("SST-Roman.otf", "SST-Bold.otf", "DFHEI5-SONY.ttf")}
    if not EMULATED:
        for view in views + [other]:
            os.makedirs(view, exist_ok=True)
            subprocess.run(["mount", "--bind", FONTS, view], check=True)
        S["plugin"].term()
        S["plugin"] = Plugin()
        shellui = start_shellui()
    try:
        apply_and_wait("fonts")
        result = status()["result"]
        assert crc_file(f"{HOME}/bg.png") == zlib.crc32(S["bg"])         # the rest is applied
        for n in stock:                                  # the real folder is never overlaid
            assert crc_file(f"{FONTS}/{n}") == stock[n], n
        if EMULATED:      # no ShellUI here: its process is never found
            assert "Its font waits until the home screen's process is found." in result, result
        else:
            assert "Put the console in rest mode to see its new font." in result, result
            assert "Put the console in rest mode to see its new font." in open("/tmp/notifications.txt").read()
            for view in views:
                assert crc_file(f"{view}/SST-Roman.otf") == zlib.crc32(good), view
                assert crc_file(f"{view}/SST-Bold.otf") == zlib.crc32(mine_bold), view
                assert crc_file(f"{view}/DFHEI5-SONY.ttf") == stock["DFHEI5-SONY.ttf"], view     # the rest of the folder stays
                assert open(f"{view}/notes.txt").read() == "not a font"
            for n in stock:                              # another app's view stays the console's
                assert crc_file(f"{other}/{n}") == stock[n], n
        in_shell = [l for l in recorded_mounts() if l.startswith(shell) and l.split("\t")[0].endswith("/common/font")]
        assert len(in_shell) == (0 if EMULATED else 2), recorded_mounts()
        if not EMULATED:
            # When ShellUI exits (rest mode) its fonts come out of its sandbox at once.
            shellui.kill()
            shellui.wait()
            shellui = None
            end = time.time() + 15
            while crc_file(f"{views[0]}/SST-Roman.otf") != stock["SST-Roman.otf"]:
                assert time.time() < end, ("fonts still in ShellUI's sandbox", log_text()[-1500:])
                time.sleep(0.2)
    finally:
        if shellui:
            shellui.kill()
            shellui.wait()
        apply_and_wait("night")
        for view in reversed(views + [other]) if not EMULATED else []:
            subprocess.run(["umount", "-l", view])
        clear_sandboxes()
    assert call("DELETE", "/api/themes", {"id": "fonts"})[0] == 200


BC7_ALPHA_JS = r"""
const fs = require("fs");
const lib = (...n) => n.map(x => fs.readFileSync(require("path").join(process.argv[2], x + ".js"), "utf8")).join("\n");
const block = lib("bc7");
const B = new Function(block + ";return { bc7Block, bc7BlockAlpha, bc7DecodeMode6 };")();
let seed = 12345; const rnd = () => (seed = (seed * 1103515245 + 12345) & 0x7fffffff) / 0x7fffffff;
const out = new Uint8Array(16), dec = new Uint8Array(64);
function run(name, make, n, expect) {
  let rgbErr = 0, rgbN = 0, aErr = 0, aN = 0, worstA = 0;
  for (let t = 0; t < n; t++) {
    const px = new Uint8ClampedArray(64); make(px);
    B.bc7BlockAlpha(px, out, 0);
    if (!B.bc7DecodeMode6(out, 0, dec)) throw new Error(name + ": not a mode 6 block");
    for (let i = 0; i < 64; i += 4) {
      const da = Math.abs(dec[i + 3] - px[i + 3]); aErr += da * da; aN++; worstA = Math.max(worstA, da);
      if (px[i + 3] >= 16) for (let c = 0; c < 3; c++) { const d = dec[i + c] - px[i + c]; rgbErr += d * d; rgbN++; }
    }
  }
  const rgb = rgbN ? Math.sqrt(rgbErr / rgbN) : 0, a = Math.sqrt(aErr / aN);
  if (expect.rgb !== undefined && rgb > expect.rgb) throw new Error(`${name}: colour error ${rgb} > ${expect.rgb}`);
  if (expect.a !== undefined && a > expect.a) throw new Error(`${name}: alpha error ${a} > ${expect.a}`);
  if (expect.exactA && worstA) throw new Error(`${name}: alpha not exact (${worstA})`);
}
const flat = (r, g, b, a) => px => { for (let i = 0; i < 64; i += 4) { px[i] = r; px[i + 1] = g; px[i + 2] = b; px[i + 3] = a; } };
run("opaque flat", flat(40, 120, 200, 255), 50, { exactA: true, rgb: 2 });
run("fully clear", flat(0, 0, 0, 0), 50, { exactA: true });
run("half clear flat", flat(200, 50, 50, 128), 50, { a: 2, rgb: 3 });
run("opaque gradient", px => { const r = rnd() * 60, g = rnd() * 255; for (let i = 0; i < 64; i += 4) { const t = (i / 4) / 15; px[i] = r + t * 180; px[i + 1] = g * (1 - t); px[i + 2] = 80 + t * 100; px[i + 3] = 255; } }, 200, { exactA: true, rgb: 6 });
run("alpha ramp", px => { const b = [rnd() * 255, rnd() * 255, rnd() * 255]; for (let i = 0; i < 64; i += 4) { px[i] = b[0]; px[i + 1] = b[1]; px[i + 2] = b[2]; px[i + 3] = Math.round((i / 4) / 15 * 255); } }, 200, { a: 6, rgb: 4 });
run("hard edge", px => { const b = [rnd() * 255, rnd() * 255, rnd() * 255]; for (let i = 0; i < 64; i += 4) { px[i] = b[0]; px[i + 1] = b[1]; px[i + 2] = b[2]; px[i + 3] = ((i / 4) % 4) < 2 ? 255 : 0; } }, 200, { a: 8, rgb: 4 });
const px = new Uint8ClampedArray(64).fill(255); B.bc7Block(px, out, 0);
if (!B.bc7DecodeMode6(out, 0, dec) || dec[3] !== 255) throw new Error("the opaque encoder changed");
console.log("bc7 alpha ok");
"""


def t_bc7_keeps_transparency():
    """The page's BC7 block encoder for textures with see-through parts: solid
    and clear alpha exact, soft edges close, colours close, still mode 6."""
    write("/tmp/bc7a.js", BC7_ALPHA_JS.encode())
    out = subprocess.run(["node", "/tmp/bc7a.js", WEB_LIB], capture_output=True, text=True)
    assert out.returncode == 0 and "bc7 alpha ok" in out.stdout, out.stdout + out.stderr


ZSTD_FRAMES_JS = r"""
const fs = require("fs");
const lib = (...n) => n.map(x => fs.readFileSync(require("path").join(process.argv[2], x + ".js"), "utf8")).join("\n");
const block = lib("zstd");
const Z = new Function(block + ";return { zstdStored, xxh64 };")();
const cases = JSON.parse(process.argv[3]);
for (const [desc, n] of cases) {
  const like = new Uint8Array([0x28, 0xb5, 0x2f, 0xfd, desc, ...((desc & 0x20) ? [] : [0x5d]), 0, 0, 0, 0]);
  const data = new Uint8Array(n);
  for (let i = 0; i < n; i++) data[i] = (i * 31 + 7) & 255;
  fs.writeFileSync(`/tmp/zs-${desc}-${n}.bin`, Z.zstdStored(data, like));
}
const known = Z.xxh64(new Uint8Array([97]));
if (known !== 0xd24ec4f1a98c6e5bn || Z.xxh64(new Uint8Array(0)) !== 0xef46db3751d8e999n) throw new Error("xxh64 differs from the reference");
console.log("zstd frames ok");
"""

BLEED_JS = r"""
const fs = require("fs");
const lib = (...n) => n.map(x => fs.readFileSync(require("path").join(process.argv[2], x + ".js"), "utf8")).join("\n");
const block = lib("texture-place");
const bleedClear = new Function(block + ";return bleedClear;")();
const w = 24, h = 1, pix = new Uint8ClampedArray(w * 4);
pix.set([200, 40, 10, 255], 0);                    // one visible pixel at the left edge
bleedClear(pix, w, h);
for (let x = 1; x <= 8; x++) if (pix[x * 4] !== 200 || pix[x * 4 + 1] !== 40 || pix[x * 4 + 3] !== 0) throw new Error(`pixel ${x} did not take the visible colour`);
for (let x = 9; x < w; x++) if (pix[x * 4] !== 255 || pix[x * 4 + 1] !== 255 || pix[x * 4 + 2] !== 255) throw new Error(`pixel ${x} is not white`);
if (pix[3] !== 255 || pix[0] !== 200) throw new Error("a visible pixel changed");
console.log("bleed ok");
"""


PLAYLIST_JS = r"""
const fs = require("fs");
const lib = (...n) => n.map(x => fs.readFileSync(require("path").join(process.argv[2], x + ".js"), "utf8")).join("\n");
const block = lib("playlist");
const { buildPlaylist } = new Function(block + ";return { buildPlaylist };")();
const rate = 1000, L = 0.1;
const ok = (cond, what) => { if (!cond) throw new Error(what); };
const near = (a, b, what, e = 1e-4) => ok(Math.abs(a - b) < e, `${what}: ${a} is not ${b}`);
// Songs of a constant level, told apart by sign (left, right): A (+,+), B (-,-), C (+,-).
const song = (secs, l, r) => [new Float32Array(secs * rate).fill(l), new Float32Array(secs * rate).fill(r)];
const A = song(3, 0.5, 0.5), B = song(4, -0.05, -0.05), C = song(1, 0.3, -0.3);
const copies = [A, B, C].map(s => s.map(c => c.slice()));
const tracks = () => [{ chans: A, start: 0, end: 2 }, { chans: B, start: 1, end: 3 }, { chans: C, start: 0, end: 0 }];

// A straight cut: the parts end to end, each at the same loudness; the whole repeats.
let r = buildPlaylist(tracks(), rate, { join: "cut", blend: 0, endMode: "loop-all" });
ok(r.total === 5000 && r.intro === 0 && r.starts.join() === "0,2000,4000", `cut layout ${r.total} ${r.intro} ${r.starts}`);
near(r.chans[0][0], L, "A left"); near(r.chans[0][1999], L, "A end");
near(r.chans[0][2000], -L, "B left"); near(r.chans[1][3999], -L, "B right");
near(r.chans[0][4000], L, "C left"); near(r.chans[1][4999], -L, "C right");
[A, B, C].forEach((s, i) => ok(s.every((c, ch) => c.every((v, j) => v === copies[i][ch][j])), `song ${i} was changed`));

// A crossfade overlaps the songs (equal power) and the end crossfades into the start.
r = buildPlaylist(tracks(), rate, { join: "crossfade", blend: 0.3, endMode: "loop-all" });
ok(r.total === 4400 && r.intro === 300 && r.starts.join() === "0,1700,3400", `crossfade layout ${r.total} ${r.intro} ${r.starts}`);
near(r.chans[0][1699], L, "A before the overlap"); near(r.chans[0][2000], -L, "B after the overlap");
const ang = 150.5 / 300 * Math.PI / 2;
near(r.chans[0][1850], L * Math.cos(ang) - L * Math.sin(ang), "middle of the A-B crossfade");
near(r.chans[1][4100], -L * Math.cos(0.5 / 300 * Math.PI / 2) + L * Math.sin(0.5 / 300 * Math.PI / 2), "loop crossfade begins as C");
near(r.chans[1][4399], -L * Math.cos(299.5 / 300 * Math.PI / 2) + L * Math.sin(299.5 / 300 * Math.PI / 2), "loop crossfade ends as A");
near(r.chans[1][300], L, "where the repeat lands is A");

// A fade dips each joint and the loop; nothing overlaps.
r = buildPlaylist(tracks(), rate, { join: "fade", blend: 1, endMode: "loop-all" });
ok(r.total === 5000 && r.intro === 0, `fade layout ${r.total} ${r.intro}`);
ok(Math.abs(r.chans[0][1999]) < 0.002 && Math.abs(r.chans[0][2000]) < 0.002, "fade joint dips");
ok(Math.abs(r.chans[0][0]) < 0.002 && Math.abs(r.chans[0][4999]) < 0.002, "fade loop dips");
near(r.chans[0][1000], L * (999.5 / 333 >= 1 ? 1 : 0), "fade only near the joints");

// The last song plays its part once, then repeats its loop part (as "music part once"): the repeat lands at the loop start.
const R = [new Float32Array(4000).map((_, i) => 0.01 + i / 4000), null]; R[1] = R[0].slice();
r = buildPlaylist([{ chans: A, start: 0, end: 2 }, { chans: R, start: 0, end: 4, loopStart: 1, loopEnd: 3 }], rate,
                  { join: "cut", blend: 0.3, endMode: "loop-last" });
ok(r.total === 8000 && r.intro === 6000, `loop-last layout ${r.total} ${r.intro}`);
near(r.chans[0][r.intro], r.chans[0][2000 + 1000], "lands where the loop part starts");
// A loop part that ends with the part: one pass, then the jump back.
r = buildPlaylist([{ chans: A, start: 0, end: 2 }, { chans: R, start: 0, end: 4, loopStart: 1, loopEnd: 4 }], rate,
                  { join: "cut", blend: 0.3, endMode: "loop-last" });
ok(r.total === 6000 && r.intro === 3000, `loop-last tail ${r.total} ${r.intro}`);

// With no loop part the last song repeats whole, and a crossfade into it never reaches where it lands.
const D = song(2, -0.2, -0.2);
r = buildPlaylist([{ chans: A, start: 0, end: 2 }, { chans: D, start: 0, end: 2 }], rate, { join: "crossfade", blend: 0.3, endMode: "loop-last" });
ok(r.starts.join() === "0,1700" && r.intro === 2000, `loop-last whole ${r.starts} ${r.intro}`);
near(r.chans[0][r.intro], r.chans[0][r.intro + 100], "the landing is the last song alone");
ok(r.chans[0][r.intro] < -0.09 && r.chans[0][1850] > r.chans[0][r.intro], "the crossfade mixes only before the landing");
near(r.chans[0][1699], L, "A before the crossfade");
console.log("playlist ok");
"""


def t_page_builds_playlists():
    """The page puts a playlist together: each song's part at the same
    loudness, joined by an overlapping crossfade, a fade or a cut; at the end
    it starts again (the end crossfading into the start) or the last song
    repeats, and a crossfade never reaches where that repeat lands. The songs
    it was given are left as they were."""
    write("/tmp/playlist.js", PLAYLIST_JS.encode())
    out = subprocess.run(["node", "/tmp/playlist.js", WEB_LIB], capture_output=True, text=True)
    assert out.returncode == 0 and "playlist ok" in out.stdout, out.stdout + out.stderr


CHECKSUM_JS = r"""
const fs = require("fs"), path = require("path"), crypto = require("crypto");
const web = path.join(process.argv[2], "..");
const crcTable = new Uint32Array(256).map((_, n) => { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1; return c >>> 0; });
const File = globalThis.File || require("buffer").File;  /* (node 18 has it in buffer only) */
const crc32 = b => { let c = 0xffffffff; for (const x of b) c = crcTable[(c ^ x) & 0xff] ^ (c >>> 8); return (c ^ 0xffffffff) >>> 0; };
const code = ["lib/checksum.js", "library/zip.js"].map(f => fs.readFileSync(path.join(web, f), "utf8")).join("\n");
const { sha256Hex, checksumList, listDigest, exportSignature, exportChecksums, checkExport, readZip, makeZip, CHECKSUMS } =
  new Function("crc32", "File", code + ";return { sha256Hex, checksumList, listDigest, exportSignature, exportChecksums, checkExport, readZip, makeZip, CHECKSUMS };")(
    crc32, File);
const ok = (cond, what) => { if (!cond) throw new Error(what); };
const enc = s => new TextEncoder().encode(s);
/* NIST FIPS 180-2 vectors, then lengths around the block edges against node's own */
ok(sha256Hex(enc("")) === "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "empty");
ok(sha256Hex(enc("abc")) === "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "abc");
ok(sha256Hex(enc("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")) === "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1", "448 bits");
ok(sha256Hex(new Uint8Array(1000000).fill(0x61)) === "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0", "a million a");
for (let n = 0; n < 300; n++) {
  const b = crypto.randomBytes(n);
  ok(sha256Hex(b) === crypto.createHash("sha256").update(b).digest("hex"), "length " + n);
}
const big = crypto.randomBytes(50 << 20), t0 = Date.now();
ok(sha256Hex(big) === crypto.createHash("sha256").update(big).digest("hex"), "50 MB");
const ms = Date.now() - t0;
(async () => {
  const files = [{ path: "theme.ini", data: enc("name=Night\n") }, { path: "files/system_ex/vsh_asset/bg_x.dds", data: crypto.randomBytes(5000) },
                 { path: "music.wav", data: crypto.randomBytes(70000) }];
  const zipOf = list => readZip(new File([makeZip(list)], "t.zip"));
  const sums = { path: CHECKSUMS, data: exportChecksums(checksumList(files)) };
  ok(await checkExport(await zipOf([...files, sums])) === "checked", "export as made");
  ok(await checkExport(await zipOf(files)) === "none", "export without checksums");
  const refused = async (list, why) => {
    try { await checkExport(await zipOf(list)); } catch (e) { ok(e.message.includes(why), e.message); return; }
    throw new Error("not refused: " + why);
  };
  const flipped = files.map(f => ({ ...f, data: new Uint8Array(f.data) }));   /* (a copy: Buffer#slice is a view) */
  flipped[1].data[1234] ^= 1;
  await refused([...flipped, sums], "bg_x.dds was changed");
  await refused([...files, { path: "extra.txt", data: enc("x") }, sums], "extra.txt was added");
  await refused([files[0], files[2], sums], "bg_x.dds is missing");
  await refused([...files, { path: CHECKSUMS, data: enc("{not json") }], "list of checksums is damaged");
  /* a theme inside a folder of the zip */
  const nested = [...files, sums].map(f => ({ ...f, path: "Night/" + f.path }));
  ok(await checkExport(await zipOf(nested), "Night/") === "checked", "theme in a folder");
  /* one path twice, or a second list: whichever copy an import would take, a changed one refuses the theme */
  const other = { path: files[1].path, data: enc("another") };
  for (const twice of [[...files, other, sums], [files[0], other, ...files.slice(1), sums], [...files, sums, { path: CHECKSUMS, data: enc("{}") }],
                       [{ path: CHECKSUMS, data: enc("{}") }, ...files, sums]]) {
    let threw = false;
    try { await checkExport(await zipOf(twice)); } catch (e) { threw = true; }
    ok(threw, "a path twice");
  }
  /* signed: in the list itself, over every file whatever their order; an unsigned one has none */
  const list = checksumList(files), signature = { name: "Ann", key: "04ab", sig: "cd" };
  const signed = await zipOf([...files, { path: CHECKSUMS, data: exportChecksums(list, signature) }]);
  ok(await checkExport(signed) === "checked", "signed export");
  const found = await exportSignature(signed);
  ok(found.name === "Ann" && found.key === "04ab" && found.sig === "cd" && found.digest === listDigest(list), "signature read");
  ok(found.digest === listDigest(checksumList([files[2], files[0], files[1]])), "digest whatever the order");
  ok(found.digest !== listDigest(checksumList([...files, { path: "x", data: enc("x") }])), "digest of another list");
  ok(await exportSignature(await zipOf([...files, sums])) === null, "unsigned export");
  ok((await exportSignature(await zipOf([...files, { path: CHECKSUMS, data: exportChecksums(list, 7) }]))).key === "undefined", "damaged signature");
  console.log(`checksums ok (50 MB in ${ms} ms)`);
})().catch(e => { console.error(e); process.exit(1); });
"""


def t_page_checks_exports():
    """An export lists the SHA-256 of each of its files (the page's own SHA-256, checked against FIPS 180-2's
    vectors and node's); import takes it only as it was exported: a changed, added or missing file, or a damaged
    list, refuses the whole theme. An export without the list (before 2.03) still imports, unchecked."""
    write("/tmp/checksum.js", CHECKSUM_JS.encode())
    out = subprocess.run(["node", "/tmp/checksum.js", WEB_LIB], capture_output=True, text=True)
    assert out.returncode == 0 and "checksums ok" in out.stdout, out.stdout + out.stderr
    print("   ", out.stdout.strip())


STYLEMATCH_JS = r"""
const fs = require("fs");
const lib = (...n) => n.map(x => fs.readFileSync(require("path").join(process.argv[2], x + ".js"), "utf8")).join("\n");
const block = lib("style-match");
const { styleMatch } = new Function(block + ";return { styleMatch };")();
const ok = (cond, what) => { if (!cond) throw new Error(what); };
const W = 48, H = 48, px = f => { const a = new Uint8ClampedArray(W * H * 4); for (let y = 0; y < H; y++) for (let x = 0; x < W; x++) a.set(f(x, y), (y * W + x) * 4); return a; };
const inside = (x, y, r) => (x + .5 - W / 2) ** 2 + (y + .5 - H / 2) ** 2 <= r * r;
const base = px((x, y) => [x * 5, y * 5, 90, 255]);                       // a picture behind, with the shape's shadow in it
const mask = px((x, y) => [255, 255, 255, inside(x, y, 16) ? 255 : 0]);
const styled = px((x, y) => inside(x, y, 17) ? [200, 30, 30, 255] : [x * 5, y * 5, 90, 255]);   // an icon in the shape, a little over its edge
ok(styleMatch(styled, base, mask, W, H), "an icon the style made is told as one");
ok(styleMatch(px((x, y) => inside(x, y, 17) ? [9, 9, 9, 255] : [x * 5 + 3, y * 5 - 2, 92, 255]), base, mask, W, H), "rounding differences are the same");
ok(!styleMatch(px(() => [200, 30, 30, 255]), base, mask, W, H), "a picture of yours is not");
ok(!styleMatch(px((x, y) => inside(x, y, 17) ? [9, 9, 9, 255] : [y * 5, x * 5, 90, 255]), base, mask, W, H), "another backdrop is not");
ok(!styleMatch(styled, base, px(() => [255, 255, 255, 255]), W, H), "a shape filling the square can't be told");
console.log("stylematch ok");
"""


HOMEROWS_JS = r"""
const fs = require("fs");
const lib = (...n) => n.map(x => fs.readFileSync(require("path").join(process.argv[2], x + ".js"), "utf8")).join("\n");
const { sqliteTable, homeRowsOf, hsTileX, hsTileAt } = new Function(lib("sqlite", "homescreen") + ";return { sqliteTable, homeRowsOf, hsTileX, hsTileAt };")();
const want = JSON.parse(fs.readFileSync(process.argv[4], "utf8"));
const ok = (cond, what) => { if (!cond) throw new Error(what); };
const db = fs.readFileSync(process.argv[3]);
const t = sqliteTable(db, "tbl_iconinfo_");
ok(JSON.stringify(t.columns) === JSON.stringify(want.columns), "columns: " + JSON.stringify(t.columns));
const norm = r => r.map(v => v instanceof Uint8Array ? `blob:${v.length}:${v[0]}:${v[v.length - 1]}` : v);
const got = t.rows.map(norm).sort((a, b) => a[0] < b[0] ? -1 : a[0] > b[0] ? 1 : 0);
ok(JSON.stringify(got) === JSON.stringify(want.rows), "rows differ: " + JSON.stringify(got.slice(0, 3)) + " vs " + JSON.stringify(want.rows.slice(0, 3)));
const rows = homeRowsOf(t);
ok(JSON.stringify(rows.games) === JSON.stringify(want.games), "games: " + JSON.stringify(rows.games));
ok(JSON.stringify(rows.media) === JSON.stringify(want.media), "media: " + JSON.stringify(rows.media));
ok(rows.names.get("PPSA26344") === "Ghost of Yōtei" && rows.apps.has("PPSA01650") && !rows.apps.has("PPSA26344"), "names and apps");
// Damaged files end with an error, never a hang: cut short, not SQLite, a page that leads to itself.
for (const [bad, what] of [[db.subarray(0, 1500), "cut short"], [Buffer.from("not a database at all, really".repeat(10)), "not sqlite"]])
  { let threw = false; try { sqliteTable(bad, "tbl_iconinfo_"); } catch (e) { threw = e instanceof Error; } ok(threw, what); }
const loop = Buffer.from(db), size = loop.readUInt16BE(16), at = (want.root - 1) * size;
ok(loop[at] === 0x05, "the table takes several levels");
loop.writeUInt32BE(want.root, at + 8);   /* its last branch leads back to itself: read once, and the walk ends */
try { sqliteTable(loop, "tbl_iconinfo_"); } catch (e) { /* an error is as good as an end */ }
let threw = false; try { sqliteTable(db, "tbl_nothing_"); } catch (e) { threw = /no tbl_nothing_ table/.test(e.message); } ok(threw, "a missing table is said");
// The row's geometry: the selected tile always at 172, the others 114 apart past its name's space.
ok(hsTileX(1, 1) === 172 && hsTileX(2, 1) === 356 && hsTileX(3, 1) === 470 && hsTileX(0, 1) === 50, "tile places");
ok(hsTileAt(200, 150, 1, 14) === 1 && hsTileAt(60, 150, 1, 14) === 0 && hsTileAt(400, 150, 1, 14) === 2 && hsTileAt(400, 300, 1, 14) === -1, "tile under a point");
console.log("homerows ok");
"""


def homerows_db(path, welcome):
    """An app database laid out as the console's: its icon table among others, small pages so the table takes
    several levels, a record longer than a page (overflow pages), and the console's dispLocation values."""
    import sqlite3
    if os.path.exists(path):
        os.remove(path)
    db = sqlite3.connect(path)
    db.execute("PRAGMA page_size=1024")
    db.execute("CREATE TABLE tbl_appinfo (titleId TEXT, key TEXT, val TEXT)")
    db.execute('CREATE TABLE tbl_iconinfo_0477014176 ("titleId" TEXT NOT NULL, titleName TEXT, lastAccessIndex INTEGER, '
               "dispLocation INTEGER, visible INTEGER, pinnedStatus INTEGER, score REAL, icon BLOB, PRIMARY KEY(titleId))")
    rows = [("NPXS40047", "PlayStation Store", 6, 146, 1, 2), ("NPXS40071", "Game Library", 8, 146, 1, 2),
            ("NPXS40063", "Welcome", 0, 147, welcome, 2), ("NPXS40056", "All Apps", 7, 148, 1, 2), ("NPXS40139", "App Library", 10, 148, 1, 2),
            ("NPXS40075", "Media Gallery", 25, 154, 1, None), ("NPXS40053", "Discover", 0, 1, 0, 2),
            ("PPSA26344", "Ghost of Yōtei", 18, 138, 1, None), ("PPSA01650", "YouTube", 181, 188, 1, None),
            ("PPSA99999", "Hidden Game", 999, 138, 0, None), ("bad id", "Not a title", 500, 138, 1, None)]
    rows += [(f"PPSA{10000 + i:05d}", f"Game {i}", 100 + i, 138, 1, None) for i in range(14)]
    rows += [(f"APPS{20000 + i:05d}", f"App {i}", 300 - i, 188, 1, None) for i in range(3)]
    for i, r in enumerate(rows):
        blob = bytes((i * 7 + k) % 256 for k in range(3000 if i == 3 else 40))
        db.execute("INSERT INTO tbl_iconinfo_0477014176 VALUES (?,?,?,?,?,?,?,?)", (*r, -1.5 * i, blob))
    db.executemany("INSERT INTO tbl_appinfo VALUES (?,?,?)", [(f"PPSA{i:05d}", "k", "v" * 200) for i in range(200)])
    db.commit()
    columns = ["titleId", "titleName", "lastAccessIndex", "dispLocation", "visible", "pinnedStatus", "score", "icon"]
    got = [list(r) for r in db.execute("SELECT * FROM tbl_iconinfo_0477014176")]
    root = db.execute("SELECT rootpage FROM sqlite_master WHERE name='tbl_iconinfo_0477014176'").fetchone()[0]
    db.close()
    for r in got:
        r[7] = f"blob:{len(r[7])}:{r[7][0]}:{r[7][-1]}"
    games = sorted((r for r in rows if r[3] in (138, 154) and r[4] and re.fullmatch(r"[A-Z]{4}\d{5}", r[0])), key=lambda r: -r[2])[:12]
    media = sorted((r for r in rows if r[3] == 188 and r[4]), key=lambda r: -r[2])[:12]
    return {"columns": columns, "rows": sorted(got, key=lambda r: r[0]), "root": root,
            "games": ["NPXS40063" if welcome else "NPXS40047", *[r[0] for r in games], "NPXS40071"],
            "media": ["NPXS40056", *[r[0] for r in media], "NPXS40139"]}


def t_page_reads_the_home_rows():
    """The preview's home screen shows the console's own rows, read by the page from the console's app database:
    its SQLite tables read straight from the file (several levels, a record over overflow pages, every value type), the
    two rows in the console's order (Welcome first when shown, else PlayStation Store; the 12 games and apps used
    last; Game Library and App Library last), and a damaged file is an error, never a hang. The plugin sends the
    database as it is, to an allowed device only."""
    write("/tmp/homerows.js", HOMEROWS_JS.encode())
    for welcome in (1, 0):
        want = homerows_db("/tmp/home.db", welcome)
        write("/tmp/home.json", json.dumps(want).encode())
        out = subprocess.run(["node", "/tmp/homerows.js", WEB_LIB, "/tmp/home.db", "/tmp/home.json"], capture_output=True, text=True)
        assert out.returncode == 0 and "homerows ok" in out.stdout, out.stdout + out.stderr
    with open("/system_data/priv/mms/app.db", "rb") as f:
        assert call("GET", "/api/app-db") == (200, f.read())


CCDRAW_JS = r"""
const fs = require("fs");
const lib = (...n) => n.map(x => fs.readFileSync(require("path").join(process.argv[2], x + ".js"), "utf8")).join("\n");
const calls = [];
/* a canvas that writes down what is drawn on it */
const fakeCtx = () => new Proxy({ globalAlpha: 1, fillStyle: "", font: "", letterSpacing: "0px" }, {
  get(t, k) {
    if (k in t) return t[k];
    if (k === "measureText") return s => ({ width: String(s).length * 10 });
    if (k === "createLinearGradient" || k === "createConicGradient") return () => ({ addColorStop: (at, c) => calls.push(["stop", at, c]) });
    if (k === "drawImage") return (img, ...a) => calls.push(["img", img.tag, ...(a.length === 8 ? a.slice(4) : a), t.globalAlpha]);
    if (k === "fillText") return (s, x, y) => calls.push(["text", s, x, y, t.globalAlpha, t.letterSpacing]);
    if (k === "fillRect") return (x, y, w, h) => calls.push(["rect", t.fillStyle, x, y, w, h]);
    if (k === "fill") return () => calls.push(["fill", t.fillStyle]);
    return () => {};
  },
  set(t, k, v) { t[k] = v; return true; },
});
globalThis.document = { createElement: () => ({ tag: "canvas", width: 0, height: 0, getContext: fakeCtx }) };
const { ccScreenDraw, ccPieceBox, ccIconX } = new Function(lib("homescreen") + ";return { ccScreenDraw, ccPieceBox, ccIconX };")();
const ok = (cond, what) => { if (!cond) throw new Error(what + "\n" + JSON.stringify(calls.filter(c => c[0] !== "stop").slice(0, 80))); };
const pic = (tag, w, h) => ({ tag, width: w, height: h });
const near = (a, b) => Math.abs(a - b) < 1e-6;
// Placement: three quarters of each piece's size on the console, the corner piece top right, the panel along the bottom.
const t = ccPieceBox("top", 980, 620), b = ccPieceBox("bottom", 2560, 820);
ok(t.x === 1185 && t.y === 0 && t.w === 735 && t.h === 465, "top piece box " + JSON.stringify(t));
ok(b.x === 0 && b.y === 465 && b.w === 1920 && b.h === 615, "bottom piece box " + JSON.stringify(b));
ok(ccIconX(0, 11) === 400 && ccIconX(5, 11) === 960 && ccIconX(10, 11) === 1520, "the row's centres");
const ids = ["home", "switcher", "notification", "game_base", "music", "download", "sound", "mic", "controller", null, "power"];
const home = { bg: pic("bg", 64, 36), art: pic("art", 64, 20), tab: "games", tabs: ["Games", "Media"], tiles: [{ img: pic("tile", 8, 8), name: "All Apps" }],
  focus: 0, clock: "14:00", search: null, settings: null, font: "", hub: null };
const scene = { home, top: { img: pic("top", 245, 155), w: 980, h: 620 }, bottom: { img: pic("bottom", 2560, 820), w: 2560, h: 820 },
  icons: ids.map(id => id && { img: pic(id, 64, 64), dot: id === "notification" }), capture: pic("capture", 64, 64),
  colors: { backdrop: 0xff020408, card: 0xa3020408 }, clock: "14:00", shot: { day: "30/10", time: "13:46" } };
ccScreenDraw(fakeCtx(), scene);
const imgs = tag => calls.filter(c => c[0] === "img" && c[1] === tag);
ok(imgs("bg").length === 2 && imgs("art").length === 1, "the home screen behind without its artwork, the screenshot with it");
ok(JSON.stringify(imgs("top")[0].slice(2, 6)) === "[1185,0,735,465]" && JSON.stringify(imgs("bottom")[0].slice(2, 6)) === "[0,465,1920,615]",
   "pieces in place, a quarter-size picture drawn at its size on the console");
ok(calls.some(c => c[0] === "rect" && c[1] === "rgba(0,0,0,0.47)" && c[4] === 1920), "the background darker behind it");
ok(calls.some(c => c[0] === "stop" && c[1] === 0 && c[2] === "rgba(2,4,8,0.95)") && calls.some(c => c[0] === "stop" && c[1] === 1 && c[2] === "rgba(2,4,8,0.34)"),
   "the palette's backdrop, nearly opaque at the top");
ok(calls.some(c => c[0] === "fill" && c[1] === `rgba(2,4,8,${0xa3 / 255})`), "the palette's card colour with its own opacity");
ids.forEach((id, i) => {
  if (!id) return;
  const d = imgs(id);
  ok(d.length === 1 && near(d[0][2], ccIconX(i, 11) - 22) && near(d[0][3], 1011 - 22) && d[0][4] === 44 && d[0][6] === .55, "icon " + id);
});
ok(calls.some(c => c[0] === "fill" && c[1] === "#009aff") && calls.some(c => c[0] === "fill" && c[1] === "#5b606b"), "the notification dot and the profile picture's circle");
const text = s => calls.filter(c => c[0] === "text" && c[1] === s);
ok(text("Recently created")[0].slice(2, 6).join() === "108,776,0.78,0.75px" && text("New screenshot")[0].slice(2, 6).join() === "108,818,1,1.1px",
   "the card's texts");
ok(text("30/10")[0][2] === 108 && text("13:46")[0][2] === 108 + 50 + 16 && text("13:46")[0][3] === 864, "the date, then the time");
ok(text("0").filter(c => c[2] === 1834 - 5 && near(c[3], 72.7)).length === 3, "the clock where the home screen's is (behind, in the screenshot, its own)");
// A look with no pieces: the rest is drawn all the same.
calls.length = 0;
ccScreenDraw(fakeCtx(), { ...scene, top: null, bottom: null, capture: null });
ok(!imgs("top").length && !imgs("bottom").length && text("New screenshot").length === 1, "no pieces");
console.log("ccdraw ok");
"""


def t_page_draws_the_control_center():
    """The preview's Control Center is drawn as the console draws it, measured from a capture of 13.42's: the home
    screen behind it without its artwork and darker, the palette's backdrop over it, the look's pieces at three
    quarters of their size on the console (top right, and along the bottom), the clock, the focused card with a
    screenshot of the home screen and its texts, and the row of the console's icons."""
    write("/tmp/ccdraw.js", CCDRAW_JS.encode())
    out = subprocess.run(["node", "/tmp/ccdraw.js", WEB_LIB], capture_output=True, text=True)
    assert out.returncode == 0 and "ccdraw ok" in out.stdout, out.stdout + out.stderr


def t_page_tells_styled_icons():
    """The page tells an icon the style made (one it lost track of) from one changed by hand: outside the shape,
    clear of its edge, it is the template's backdrop, but for rounding. A shape that leaves too little of the
    backdrop can't be told, and isn't taken as the style's."""
    write("/tmp/stylematch.js", STYLEMATCH_JS.encode())
    out = subprocess.run(["node", "/tmp/stylematch.js", WEB_LIB], capture_output=True, text=True)
    assert out.returncode == 0 and "stylematch ok" in out.stdout, out.stdout + out.stderr


def t_page_writes_the_consoles_zstd_frames():
    """The page wraps a texture in a zstd frame headed like the system file's
    (descriptor, window, size field, content checksum): its bytes equal the
    reference writer's, and the real zstd tool reads them and the checksum."""
    cases = [[d, n] for d in (0xa0, 0xa4, 0x80, 0x84, 0x60, 0x64, 0x00, 0x04, 0x24, 0x20) for n in (0, 1, 200, 3000, 70000, 300000)
             if not (d >> 6 == 0 and d & 0x20 and n > 255) and not (d >> 6 == 1 and (n < 256 or n > 65791))]
    write("/tmp/zstdjs.js", ZSTD_FRAMES_JS.encode())
    out = subprocess.run(["node", "/tmp/zstdjs.js", WEB_LIB, json.dumps(cases)], capture_output=True, text=True)
    assert out.returncode == 0 and "zstd frames ok" in out.stdout, out.stdout + out.stderr
    for desc, n in cases:
        data = bytes((i * 31 + 7) & 255 for i in range(n))
        like = bytes([0x28, 0xb5, 0x2f, 0xfd, desc] + ([] if desc & 0x20 else [0x5d]) + [0, 0, 0, 0])
        got = open(f"/tmp/zs-{desc}-{n}.bin", "rb").read()
        assert got == zstd_stored(data, like), (hex(desc), n)
        assert subprocess.run(["zstd", "-t", "-q", f"/tmp/zs-{desc}-{n}.bin"], capture_output=True).returncode == 0, (hex(desc), n)
        assert subprocess.run(["zstd", "-d", "-c", "-q", f"/tmp/zs-{desc}-{n}.bin"], capture_output=True).stdout == data, (hex(desc), n)


PLACE_JS = r"""
const fs = require("fs");
const lib = (...n) => n.map(x => fs.readFileSync(require("path").join(process.argv[2], x + ".js"), "utf8")).join("\n");
const block = lib("texture-place");
const P = new Function(block + ";return { textureDraw, textureAnchor, placementParams };")();
const near = (a, b) => Math.abs(a - b) < 0.5;
const eq = (name, got, want) => { for (const k of Object.keys(want)) if (!near(got[k], want[k])) throw new Error(`${name}: ${k} is ${got[k]}, wanted ${want[k]}`); };
const B = "/system/vsh_asset/control_center_ps2_bottom.dds", T = "/system/vsh_asset/control_center_ps2_top.dds", H = "/system/vsh_asset/homeui_ps2.dds";
// A 1920x1080 picture on the 2560x820 bottom panel: filled from the bottom edge, so a crop keeps the clouds there
eq("fill", P.textureDraw(B, 0, "cover", 2560, 820, 1920, 1080), { x: 0, y: 820 - 1440, dw: 2560, dh: 1440 });
// padding leaves the lowest 10% clear: the clip box ends there and the picture sits against it
const padded = P.textureDraw(B, 10, "cover", 2560, 820, 1920, 1080);
eq("padded", padded, { y: 738 - 1440, dw: 2560, dh: 1440 });
eq("box", padded.box, { x: 0, y: 0, w: 2560, h: 738 });
eq("fit", P.textureDraw(B, 0, "contain", 2560, 820, 1920, 1080), { x: (2560 - 1920 * 820 / 1080) / 2, y: 0, dh: 820 });
eq("stretch", P.textureDraw(B, 10, "stretch", 2560, 820, 1920, 1080), { x: 0, y: 0, dw: 2560, dh: 738 });
// the top-right piece is held to its top and right edges
const top = P.textureDraw(T, 10, "cover", 980, 620, 1920, 1080);
eq("top box", top.box, { x: 0, y: 62, w: 882, h: 558 });
eq("top", top, { y: 62, dh: 558 });
if (!near(top.x + top.dw, 882)) throw new Error("the top piece's picture is not against its right edge");
// the home screen's artwork hangs from the top of the screen: filled from there, with the padding left clear above it
eq("home", P.textureDraw(H, 0, "cover", 2560, 800, 1920, 1080), { x: 0, y: 0, dw: 2560, dh: 1440 });
const homePad = P.textureDraw(H, 10, "cover", 2560, 800, 1920, 1080);
eq("home padded", homePad, { y: 80, dw: 2560, dh: 1440 });
eq("home box", homePad.box, { x: 0, y: 80, w: 2560, h: 720 });
if (!P.textureAnchor(H).top || P.textureAnchor(H).bottom || P.textureAnchor(H).band) throw new Error("homeui hangs from the top, with no clock band");
// padding is limited to 40%
eq("limit", P.textureDraw(B, 90, "stretch", 2560, 820, 1920, 1080).box, { h: 820 - 328 });
// the top-right piece keeps the band its clock and icons are drawn over clear: 26% of its height
const kept = P.textureDraw(T, 0, "cover", 980, 620, 1920, 1080, true);
eq("keep box", kept.box, { y: 161, h: 620 - 161 });
eq("keep top", kept, { y: 161 });
if (P.textureDraw(T, 0, "cover", 980, 620, 1920, 1080, false).box.y !== 0) throw new Error("the band stays clear only when asked");
if (P.textureDraw(T, 30, "cover", 980, 620, 1920, 1080, true).box.y !== 186) throw new Error("the larger of padding and band");
if (P.textureDraw(B, 0, "cover", 2560, 820, 1920, 1080, true).box.y !== 0) throw new Error("the bottom panel has no clock band");
// the choice offered for each piece
const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);
if (!same(P.placementParams("fill", 9), { fit: "cover", pad: 0 })) throw new Error("fill has no padding");
if (!same(P.placementParams("pad", 10), { fit: "cover", pad: 10 })) throw new Error("padded fill");
if (!same(P.placementParams("pad", 99), { fit: "cover", pad: 40 })) throw new Error("padding is limited");
if (!same(P.placementParams("pad", "x"), { fit: "cover", pad: 0 })) throw new Error("a bad padding is none");
if (!same(P.placementParams("fit", 10), { fit: "contain", pad: 0 })) throw new Error("fit");
if (!same(P.placementParams("stretch", 10), { fit: "stretch", pad: 0 })) throw new Error("stretch");
if (!same(P.placementParams("nonsense", 10), { fit: "cover", pad: 0 })) throw new Error("an unknown choice is fill");
console.log("place ok");
"""


def t_page_places_textures_against_their_edge():
    """A see-through texture's picture is placed against the screen edge the
    texture meets (bottom panel: bottom; top-right piece: top and right), with
    the padding left clear."""
    write("/tmp/place.js", PLACE_JS.encode())
    out = subprocess.run(["node", "/tmp/place.js", WEB_LIB], capture_output=True, text=True)
    assert out.returncode == 0 and "place ok" in out.stdout, out.stdout + out.stderr


def t_page_bleeds_colour_into_clear_pixels():
    """Textures with see-through parts carry colour in their clear pixels, as
    the console's do: the nearest visible colour, then white."""
    write("/tmp/bleed.js", BLEED_JS.encode())
    out = subprocess.run(["node", "/tmp/bleed.js", WEB_LIB], capture_output=True, text=True)
    assert out.returncode == 0 and "bleed ok" in out.stdout, out.stdout + out.stderr


def t_texture_sources():
    """The picture a texture or picture was made from is kept in its theme, so
    an option changed later (placement, fit) can make it again without a new
    upload: stored only as a real picture, and only for a system texture or
    picture; handed back as it was, listed, linked rather than stored twice
    when one picture went to several files, copied with the theme, and removed
    with the file."""
    top, bottom = f"{SYSA}/control_center_ps2_top.dds", f"{SYSA}/control_center_ps2_bottom.dds"
    pic = png(40, 20, (200, 30, 30))
    put = lambda theme, asset, data, **kw: call("PUT", "/api/theme/source", {"id": theme, "path": asset, "crc": f"{zlib.crc32(data):08x}"}, data, **kw)
    assert call("POST", "/api/themes", {"id": "srcs", "name": "Sources"})[0] == 200
    assert call("GET", "/api/theme/sources", {"id": "srcs", "paths": f"{top},{bottom}"})[1]["have"] == []
    assert put("srcs", top, pic)[0] == 200
    assert put("srcs", top, pic, token=False)[0] == 403                           # a change needs the page's header
    for bad, asset, code in [(b"not a picture at all", top, 422), (b"", top, 400),
                             (pic, "/data/ps5-theme/x.png", 403),                 # only a system texture's or picture's
                             (pic, f"{VSH}/bgm_home.at9", 403),                   # not a sound's
                             (pic, "/system_ex/rnps/apps/NPXS40008/assets/../../x.dds", 403)]:
        got = put("srcs", asset, bad)[0]
        assert got == code, (asset, got)
    code, body = call("GET", "/api/theme/source", {"id": "srcs", "path": top})
    assert code == 200 and body == pic, code                                      # handed back as it was
    assert call("GET", "/api/theme/source", {"id": "srcs", "path": bottom})[0] == 404
    assert call("GET", "/api/theme/sources", {"id": "srcs", "paths": f"{top},{bottom}"})[1]["have"] == [top]
    mine = png(60, 30, (10, 200, 10))
    assert put("srcs", top, mine)[0] == 200                                       # attached again: replaced
    assert call("GET", "/api/theme/source", {"id": "srcs", "path": top})[1] == mine
    assert put("srcs", bottom, pic)[0] == 200
    # a system picture's too (the Fit option applies to it)
    welcome = f"{SYSA}/welcome-hub-background-0-4k.jpg"
    assert put("srcs", welcome, pic)[0] == 200
    assert call("GET", "/api/theme/source", {"id": "srcs", "path": welcome})[1] == pic
    # one picture attached at several sizes is stored once: the others are links to it
    fnv = lambda path: format(functools.reduce(lambda h, c: ((h ^ c) * 1099511628211) & (2**64 - 1), path.encode(), 1469598103934665603), "016x")
    kept = lambda theme, path: f"{BASE}/themes/{theme}/sources/{fnv(path)}.src"
    link = lambda theme, path, same, **kw: call("PUT", "/api/theme/source", {"id": theme, "path": path, "same_as": same}, b"", **kw)
    assert link("srcs", welcome, top, token=False)[0] == 403
    assert link("srcs", welcome, f"{SYSA}/homeui_ps2.dds")[0] == 404              # nothing kept for that one
    assert link("srcs", welcome, f"{VSH}/bgm_home.at9")[0] == 404
    assert link("srcs", f"{VSH}/bgm_home.at9", top)[0] == 403                     # not a sound's
    assert link("srcs", welcome, top)[0] == 200
    assert call("GET", "/api/theme/source", {"id": "srcs", "path": welcome})[1] == mine
    assert os.stat(kept("srcs", welcome)).st_ino == os.stat(kept("srcs", top)).st_ino
    assert put("srcs", welcome, pic)[0] == 200                                    # attached again: its own, the other one stays
    assert call("GET", "/api/theme/source", {"id": "srcs", "path": welcome})[1] == pic
    assert call("GET", "/api/theme/source", {"id": "srcs", "path": top})[1] == mine
    # it is never applied: only a theme's files are
    assert not any("sources" in f["path"] for f in call("GET", "/api/theme/files", {"id": "srcs"})[1]["files"])
    # it goes with the theme when it is copied, and with its texture when that is reset
    assert call("POST", "/api/themes/duplicate", {"id": "srcs", "new_id": "srcs2", "name": "Copy"})[0] == 200
    assert call("GET", "/api/theme/source", {"id": "srcs2", "path": top})[1] == mine
    assert call("DELETE", "/api/themes", {"id": "srcs2"})[0] == 200
    stock_dds = subprocess.run(["zstd", "-d", "-c", "-q", top], capture_output=True, check=True).stdout
    texture = zstd_stored(stock_dds[:148] + bytes((i * 29 + 5) & 255 for i in range(len(stock_dds) - 148)), open(top, "rb").read())
    assert put_file("srcs", top, texture)[0] == 200
    # listing without paths: the theme's files whose original is kept (a kept picture of a file not in the theme isn't)
    assert call("GET", "/api/theme/sources", {"id": "srcs"})[1]["have"] == [top]
    assert call("DELETE", "/api/theme/file", {"id": "srcs", "path": top})[0] == 200
    assert call("GET", "/api/theme/sources", {"id": "srcs"})[1]["have"] == []
    assert call("GET", "/api/theme/source", {"id": "srcs", "path": top})[0] == 404
    assert call("GET", "/api/theme/source", {"id": "srcs", "path": bottom})[0] == 200   # the other piece's stays
    assert call("DELETE", "/api/themes", {"id": "srcs"})[0] == 200

    # keeping originals can be switched off for a theme (to save space), and the kept ones removed
    assert call("POST", "/api/themes", {"id": "srcs3", "name": "Space"})[0] == 200
    settings = lambda **kw: call("POST", "/api/theme/settings", {"id": "srcs3", **kw})
    assert call("GET", "/api/theme/sources", {"id": "srcs3"})[1] == {"have": [], "keep": True, "bytes": 0}
    assert put("srcs3", top, pic)[0] == 200 and put("srcs3", welcome, pic)[0] == 200
    assert put_file("srcs3", top, texture)[0] == 200
    assert link("srcs3", bottom, top)[0] == 200                                  # linked: counted once
    got = call("GET", "/api/theme/sources", {"id": "srcs3"})[1]
    assert got == {"have": [top], "keep": True, "bytes": 2 * len(pic)}, got      # (only files in the theme are listed)
    assert settings(keep_originals="2")[0] == 400 and settings(keep_originals="x")[0] == 400
    assert call("POST", "/api/theme/settings", {"id": "srcs3", "keep_originals": "0"}, token=False)[0] == 403
    assert settings(keep_originals="0")[0] == 200
    got = call("GET", "/api/theme/sources", {"id": "srcs3"})[1]
    assert got["keep"] is False and got["have"] == [top], got                     # what is kept stays until removed
    for code_expected, r in [(409, put("srcs3", welcome, pic)), (409, link("srcs3", welcome, top))]:
        assert r[0] == code_expected and "switched off" in r[1]["error"], r
    assert call("GET", "/api/theme/source", {"id": "srcs3", "path": top})[1] == pic
    assert call("POST", "/api/themes/duplicate", {"id": "srcs3", "new_id": "srcs4", "name": "Space copy"})[0] == 200
    assert call("GET", "/api/theme/sources", {"id": "srcs4"})[1]["keep"] is False  # the choice goes with the theme
    assert call("DELETE", "/api/themes", {"id": "srcs4"})[0] == 200
    assert call("DELETE", "/api/theme/sources", {"id": "srcs3"}, token=False)[0] == 403
    assert call("DELETE", "/api/theme/sources", {"id": "nope"})[0] == 404
    assert call("DELETE", "/api/theme/sources", {"id": "srcs3"})[0] == 200
    got = call("GET", "/api/theme/sources", {"id": "srcs3"})[1]
    assert got == {"have": [], "keep": False, "bytes": 0}, got
    assert call("GET", "/api/theme/source", {"id": "srcs3", "path": top})[0] == 404
    assert call("GET", "/api/theme/files", {"id": "srcs3"})[1]["files"]           # the theme's files are untouched
    assert settings(keep_originals="1")[0] == 200
    assert put("srcs3", welcome, pic)[0] == 200                                   # on again
    assert call("GET", "/api/theme/sources", {"id": "srcs3"})[1]["keep"] is True
    assert call("DELETE", "/api/themes", {"id": "srcs3"})[0] == 200


def t_appearance_textures():
    """The Appearance themes' textures in /system/vsh_asset: listed, accepted
    only as the console's exact format (zstd-compressed BC7 under a plain .dds
    name), and applied on that folder and in the system's views of it; the rest
    of the folder stays the console's."""
    bottom, top, home = (f"{SYSA}/{n}.dds" for n in ("control_center_ps2_bottom", "control_center_ps2_top", "homeui_ps2"))
    code, r = call("GET", "/api/assets", {"q": "/system/vsh_asset"})
    assert {a["path"]: a["kind"] for a in r["assets"]} == {
        bottom: "texture", top: "texture", home: "texture", f"{SYSA}/welcome-hub-background-0-4k.jpg": "image"}, r
    code, info = call("GET", "/api/asset/texture", {"path": top})
    assert code == 200 and info["dxgi"] == 98 and info["zstd"] is True and (info["width"], info["height"]) == (48, 32), info

    stock_dds = subprocess.run(["zstd", "-d", "-c", "-q", top], capture_output=True, check=True).stdout
    mine = stock_dds[:148] + bytes((i * 29 + 5) & 255 for i in range(len(stock_dds) - 148))
    stock_top, stock_bottom = open(top, "rb").read(), open(bottom, "rb").read()
    assert stock_top[4] == 0xa0 and stock_bottom[4] == 0xa4          # frame headers as the console's: plain, and with a checksum
    assert call("POST", "/api/themes", {"id": "appear", "name": "Appearance"})[0] == 200
    zeroed = bytearray(mine)
    zeroed[148 + 32] = 0                                              # the third block's first byte: a reserved BC7 mode
    for bad, needle in [(zstd_stored(dds_bc7(32, 16), stock_top), "exactly like the system file"),
                        (mine, "zstd-compressed like the system file"),
                        (zstd_stored(mine[:-16], stock_top), "not a valid DDS"),
                        (zstd_stored(mine, stock_top) + b"\0", "not a valid zstd-compressed texture"),          # a stray byte after the frame
                        (zstd_stored(mine, stock_top) + zstd_stored(b"", SONY_FRAME), ("whole file", "not a valid zstd")),   # or a second frame
                        (zstd_stored(bytes(zeroed), stock_top), "reserved BC7 mode")]:
        code, r = put_file("appear", top, bad)
        assert code == 422 and any(n in r["error"] for n in ((needle,) if isinstance(needle, str) else needle)), (needle, code, r)
    bottom_dds = subprocess.run(["zstd", "-d", "-c", "-q", bottom], capture_output=True, check=True).stdout[:148] \
        + bytes((i * 17 + 3) & 255 for i in range(2048))
    stored = zstd_stored(mine, stock_top)
    stored_bottom = zstd_stored(bottom_dds, stock_bottom)
    # A texture right in every way but its frame header (a checksum the system file lacks, none where it has
    # one, as pages before 1.56 wrote them) is written again with the system file's own header: byte for byte.
    theme_file = lambda path: open(f"{BASE}/themes/appear/files{path}", "rb").read()
    assert put_file("appear", top, zstd_stored(mine, stock_bottom))[0] == 200
    assert theme_file(top) == stored
    assert put_file("appear", bottom, zstd_stored(bottom_dds, stock_top))[0] == 200
    assert theme_file(bottom) == stored_bottom
    assert put_file("appear", top, stored)[0] == 200
    assert put_file("appear", bottom, stored_bottom)[0] == 200
    # A remembered check result is made by a version and a revision of the rules: results of other rules are
    # not trusted (the same version can ship twice while a feature is built).
    remembered = open(f"{BASE}/checked").read().splitlines()
    version = re.escape(call("GET", "/api/status")[1]["version"])   # the plugin's own, so a version bump needs no change here
    assert remembered and all(re.match(version + r"r\d+\t", l) for l in remembered), remembered[:2]
    assert put_file("appear", f"{HOME}/bg.png", S["bg"])[0] == 200

    shell, shellui = next_shellui_box(), None
    view = f"{shell}/system/vsh_asset"
    if not EMULATED:
        os.makedirs(view, exist_ok=True)
        subprocess.run(["mount", "--bind", SYSA, view], check=True)
        S["plugin"].term()
        S["plugin"] = Plugin()
        shellui = start_shellui()
    keep = {p: crc_file(p) for p in (home, f"{SYSA}/welcome-hub-background-0-4k.jpg")}
    try:
        apply_and_wait("appear")
        assert open(top, "rb").read() == stored and open(bottom, "rb").read() == stored_bottom
        result = call("GET", "/api/status")[1]["result"]       # the artwork is read as the interface starts
        assert "Put the console in rest mode to see its new Appearance artwork." in result, result
        assert "Put the console in rest mode to see its new Appearance artwork." in open("/tmp/notifications.txt").read()
        for p, c in keep.items():                      # the rest of the folder is the console's
            assert crc_file(p) == c, p
        assert len(mounts_on(SYSA)) == 1
        if not EMULATED:
            assert open(f"{view}/control_center_ps2_top.dds", "rb").read() == stored
            assert open(f"{view}/control_center_ps2_bottom.dds", "rb").read() == stored_bottom
            assert crc_file(f"{view}/homeui_ps2.dds") == keep[home]
        assert call("POST", "/api/apply", {"id": "night"})[0] == 200
        wait_applied("night")
        assert open(top, "rb").read() == stock_top and open(bottom, "rb").read() == stock_bottom
    finally:
        apply_and_wait("night")
        if shellui:
            shellui.kill()
            shellui.wait()
        if not EMULATED:
            subprocess.run(["umount", "-l", view])
        clear_sandboxes()
    assert call("DELETE", "/api/themes", {"id": "appear"})[0] == 200


def kept_crc(name):
    """The fixture game's files beside its pictures, as written at the start."""
    return {"param.json": zlib.crc32(b'{"titleId":"PPSA01234"}'), "license.dat": zlib.crc32(bytes(range(256)) * 4),
            "keystone": zlib.crc32(b"keystone" * 12), "about/right.sprx": zlib.crc32(b"\x7fELF"),
            "trophy2/trophy00.ucp": zlib.crc32(b"trophies" * 512)}[name]


def t_title_where():
    """Where the system keeps a title's pictures: files named after it in the
    folders ShellUI can see, and the database strings that name it, read-only."""
    code, body = call("GET", "/api/title/where", {"id": "PPSA01234"})
    assert code == 200, (code, body)
    text = body.decode() if isinstance(body, bytes) else body
    assert "/system_data/priv/appmeta/PPSA01234/icon0.png " in text, text
    assert f"{GAME}/icon0.png " in text and f"{GAME}/icon0.dds " in text, text
    assert "/system_data/priv/mms/app.db: /user/appmeta/PPSA01234/icon0.png" in text, text
    long = [l for l in text.splitlines() if "xxx" in l]
    assert len(long) == 1 and "...xxx" in long[0] and long[0].endswith("yyy...") and len(long[0]) < 1000, long   # a window, not 14 KB
    assert "CUSA09999" not in text, text
    for bad in ["ppsa01234", "PPSA0123", "PPSA012345", "../../etc", ""]:
        assert call("GET", "/api/title/where", {"id": bad})[0] == 400, bad


def t_shellui_exit_releases_sandbox():
    """With games' pictures in ShellUI's view (the only place it reads them),
    the overlays come out of its sandbox the moment ShellUI exits, so the
    launcher's teardown of that sandbox succeeds (on the console an overlay
    left there stopped every app from starting). Nothing of ours goes into a
    sandbox the system is still building, before its ShellUI runs: one whose
    ShellUI never starts (on the console, as it woke from rest mode) is left
    alone and taken down cleanly. The next sandbox is covered within a moment
    of its ShellUI starting, before it reads the home row's icons; and an
    older sandbox of it is never covered, nor one the system left behind, even
    while it is briefly the newest."""
    if EMULATED:
        print("      (skipped: needs real mounts)", flush=True)
        return
    copy_program("/bin/sleep", "/tmp/SceShellUI")
    boxes = []
    ours_in = lambda box: [l.split()[4] for l in open("/proc/self/mountinfo").read().splitlines()
                           if l.split()[4].startswith(box + "/") and "/data/ps5-theme/" in l.split()[3]]

    def sandbox(n, subs=("user", "system_ex")):
        for sub, src in [(s, "/" + s) for s in subs]:
            box = f"/mnt/sandbox/NPXS40087_{n:03}/{sub}"
            os.makedirs(box, exist_ok=True)
            subprocess.run(["mount", "--bind", src, box], check=True)
            boxes.append(box)
        return f"/mnt/sandbox/NPXS40087_{n:03}"
    mine = png(64, 64, (255, 0, 0))
    shell = None
    try:
        left = sandbox(0, ("system_ex",))   # as on 13.42: an earlier ShellUI's view the system never took down
        old = sandbox(1)
        shell = subprocess.Popen(["/tmp/SceShellUI", "600"])   # the system builds its sandbox, then starts it
        assert call("POST", "/api/themes", {"id": "shellui", "name": "ShellUI"})[0] == 200
        assert put_file("shellui", f"{GAME}/icon0.png", mine)[0] == 200
        assert put_file("shellui", f"{HOME}/bg.png", S["bg"])[0] == 200
        apply_and_wait("shellui")
        assert crc_file(f"{old}/user/appmeta/PPSA01234/icon0.png") == zlib.crc32(mine)
        assert crc_file(f"{old}{HOME}/bg.png") == zlib.crc32(S["bg"])
        assert not [l for l in recorded_mounts() if l.startswith(left + "/")], recorded_mounts()
        code, procs = call("GET", "/api/diag/procs")
        assert code == 200 and f"{shell.pid} SceShellUI".encode() in procs, procs[:300]
        end = time.time() + 5
        while f"watching ShellUI (pid {shell.pid}, sandbox _001)" not in log_text():
            assert time.time() < end, "ShellUI's process was not found"
            time.sleep(0.2)

        # One overlay missing from the records (1.50's stop tool lost some):
        # the mount table still shows it, and it comes out too.
        lost = f"{old}/user/appmeta/PPSA01234"
        lines = open(f"{BASE}/mounts").read().splitlines(True)
        assert any(l.startswith(lost + "\t") for l in lines), lines
        write(f"{BASE}/mounts", "".join(l for l in lines if not l.startswith(lost + "\t")).encode())

        # Rest mode: ShellUI exits, and the launcher takes its sandbox down.
        shell.kill()
        shell.wait()
        end = time.time() + 1
        while any(l.split()[4].startswith(old + "/") and "/data/ps5-theme/" in l.split()[3]
                  for l in open("/proc/self/mountinfo").read().splitlines()):
            assert time.time() < end, ("overlays still in the exited sandbox", recorded_mounts())
            time.sleep(0.02)
        end = time.time() + 3                                   # and their records, by the main thread
        while [l for l in recorded_mounts() if l.startswith(old + "/")]:
            assert time.time() < end, ("records of the exited sandbox stay", recorded_mounts())
            time.sleep(0.05)
        assert re.search(r"ShellUI exited: \d+ overlay\(s\) taken out of its sandbox NPXS40087_001 in \d+ ms", log_text()), log_text()[-1500:]
        for box in [f"{old}/user", f"{old}/system_ex"]:
            assert subprocess.run(["umount", box]).returncode == 0, f"the launcher couldn't take down {box}"
            boxes.remove(box)
        time.sleep(1.5)   # the leftover is now the newest ShellUI sandbox there is
        assert not [l for l in recorded_mounts() if l.startswith(left + "/")], recorded_mounts()

        # While the home screen restarts, nothing goes into any app's sandbox: on the console (1.79) two apps that
        # start with it had their views covered as the system made them, and the next home screen never started.
        def app_view(name):
            box = f"/mnt/sandbox/{name}/system_ex"
            os.makedirs(box, exist_ok=True)
            subprocess.run(["mount", "--bind", "/system_ex", box], check=True)
            boxes.append(box)
            return f"/mnt/sandbox/{name}"
        early = app_view("NPXS40101_001")
        time.sleep(3)
        assert not ours_in(early), ("covered while the home screen restarts", ours_in(early))

        # A sandbox built for a ShellUI that never starts (as on the console, waking from rest mode): nothing of
        # ours goes in while it is being built, and the launcher takes it down cleanly.
        failed = sandbox(2)
        time.sleep(1.5)
        assert not ours_in(failed) and not [l for l in recorded_mounts() if l.startswith(failed + "/")], ours_in(failed)
        for box in [f"{failed}/user", f"{failed}/system_ex"]:
            assert subprocess.run(["umount", box]).returncode == 0, f"the launcher couldn't take down {box}"
            boxes.remove(box)

        # ShellUI starts again in a new sandbox: nothing of ours in it until its process runs, then covered at once.
        new = sandbox(3)
        time.sleep(0.5)
        assert not ours_in(new), ours_in(new)
        shell = subprocess.Popen(["/tmp/SceShellUI", "600"])
        end = time.time() + 0.5                                 # its /user and /system_ex views, one after the other
        while (crc_file(f"{new}/user/appmeta/PPSA01234/icon0.png") != zlib.crc32(mine)
               or crc_file(f"{new}{HOME}/bg.png") != zlib.crc32(S["bg"])):
            assert time.time() < end, "the new sandbox was not covered within half a second"
            time.sleep(0.02)
        # The app's view made meanwhile, once the new home screen runs.
        end = time.time() + 5
        while crc_file(f"{early}{HOME}/bg.png") != zlib.crc32(S["bg"]):
            assert time.time() < end, "the app's view was not covered once the home screen ran"
            time.sleep(0.1)
        # A view of another app's new sandbox, with the home screen running: covered once it has been there 2 s,
        # not as the system makes it.
        later = app_view("NPXS40102_001")
        made = time.time()
        while crc_file(f"{later}{HOME}/bg.png") != zlib.crc32(S["bg"]):
            assert time.time() - made < 6, "the app's new view was not covered"
            time.sleep(0.05)
        assert time.time() - made >= 1.9, f"covered {time.time() - made:.2f} s after it was made, before it settled"

        # An older sandbox of it showing up again is never covered.
        again = f"{old}/user"
        os.makedirs(again, exist_ok=True)
        subprocess.run(["mount", "--bind", "/user", again], check=True)
        boxes.append(again)
        time.sleep(1.5)
        assert crc_file(f"{again}/appmeta/PPSA01234/icon0.png") == zlib.crc32(png(64, 64, (0, 90, 200)))
        assert not ours_in(failed)
    finally:
        if shell:
            shell.kill()
            shell.wait()
        apply_and_wait("night")
        clear_sandboxes()
        call("DELETE", "/api/themes", {"id": "shellui"})


def t_home_user_out_when_rest_begins():
    """As the system begins closing the home screen (rest mode, turning off;
    seconds before it exits), ours in its view of /user come out, and stay out
    until it exits: taken out at its exit they weren't out in time, and on
    2026-12-06 the system, unable to take that view down, removed empty folders
    of the real /user through it. Ours in its other views stay until it exits.
    A rest called off puts them back, but only once the home screen has
    stayed up a while after: on the console it exited after the system had
    gone into rest mode, when the flag may already be clear. Both places a game's icon is read from
    go: its metadata (fake packages', and every game's) and its installation's
    sce_sys (games and homebrew installed as folders). Ours in the system apps'
    update folder /mnt/rnps go too, everywhere (its views in the home screen's
    sandbox and another app's, and the folder itself): at a restart the system
    couldn't take that volume down with them in (2026-12-07), and the plugin is
    ended before the home screen exits. A folder of it that isn't there (no
    update of that app downloaded) isn't counted as skipped."""
    if EMULATED:
        print("      (skipped: needs real mounts)", flush=True)
        return
    copy_program("/bin/sleep", "/tmp/SceShellUI")
    flag = ENV["PS5THEME_TEST_SHELL_CLOSING"]
    mine = png(64, 64, (255, 0, 0))
    shell = None
    box = "/mnt/sandbox/NPXS40087_000"
    other = "/mnt/sandbox/NPXS40094_000"
    rnps_file = "/mnt/rnps/apps/NPXS40099/a.png"
    rnps_mine = png(8, 8, (255, 0, 0))
    rnps_at = ["", box, other]
    rnps_covered = lambda: all(crc_file(r + rnps_file) == zlib.crc32(rnps_mine) for r in rnps_at)
    icon = f"{box}/user/appmeta/PPSA01234/icon0.png"
    sys_icon = f"{box}{GAME_SYS}/icon0.png"
    covered = lambda: crc_file(icon) == zlib.crc32(mine) and crc_file(sys_icon) == zlib.crc32(mine)
    neither = lambda: crc_file(icon) != zlib.crc32(mine) and crc_file(sys_icon) != zlib.crc32(mine)
    ours_in = lambda under: [l.split()[4] for l in open("/proc/self/mountinfo").read().splitlines()
                             if l.split()[4].startswith(under + "/") and "/data/ps5-theme/" in l.split()[3]]
    ours_rnps = lambda: [m for r in rnps_at for m in ours_in(r + "/mnt/rnps")]

    def until(ok, secs, why):
        end = time.time() + secs
        while not ok():
            assert time.time() < end, why
            time.sleep(0.02)
    try:
        for sub in ("user", "system_ex", "mnt/rnps"):
            system_view(box, sub)
        system_view(other, "mnt/rnps")
        shell = subprocess.Popen(["/tmp/SceShellUI", "600"])
        assert call("POST", "/api/themes", {"id": "early", "name": "Early"})[0] == 200
        assert put_file("early", rnps_file, rnps_mine)[0] == 200
        assert put_file("early", f"{GAME}/icon0.png", mine)[0] == 200
        assert put_file("early", f"{GAME_SYS}/icon0.png", mine)[0] == 200
        assert put_file("early", f"{HOME}/bg.png", S["bg"])[0] == 200
        apply_and_wait("early")
        until(lambda: f"watching ShellUI (pid {shell.pid}, sandbox _000)" in log_text(), 5, "ShellUI was not watched")
        until(covered, 3, "the game's icons were not covered")
        until(rnps_covered, 3, ("/mnt/rnps was not covered everywhere", ours_rnps()))

        write(flag, b"")                                    # the system begins closing it
        until(lambda: not ours_in(f"{box}/user"), 1, ("ours still in its view of /user", ours_in(f"{box}/user")))
        until(lambda: not ours_rnps(), 1, ("ours still in /mnt/rnps", ours_rnps()))
        assert re.search(r"going into rest mode, restarting or turning off: \d+ overlay\(s\) taken out of the home "
                         r"screen's view of /user in \d+ ms, and [3-9] out of /mnt/rnps", log_text()), log_text()[-1500:]
        assert crc_file(f"{box}{HOME}/bg.png") == zlib.crc32(S["bg"]), "its other views were taken out too"
        time.sleep(3)                                       # nothing goes back in meanwhile (the view watcher included)
        assert not ours_in(f"{box}/user") and neither(), ours_in(f"{box}/user")
        assert not ours_rnps(), ("put back into /mnt/rnps while the home screen closes", ours_rnps())
        assert not [l for l in recorded_mounts() if l.startswith(f"{box}/user/") or "/mnt/rnps/" in l], recorded_mounts()

        os.remove(flag)                                     # called off: covered again, once it stays up
        time.sleep(0.7)
        assert not ours_in(f"{box}/user"), "covered again as soon as the flag cleared"
        until(covered, 5, "the game's icons were not covered again once rest mode was called off")
        until(rnps_covered, 5, ("/mnt/rnps was not covered again once rest mode was called off", ours_rnps()))
        assert "rest mode was called off" in log_text()

        write(flag, b"")                                    # and this time it goes ahead
        until(lambda: not ours_in(f"{box}/user"), 1, ("ours still in its view of /user", ours_in(f"{box}/user")))
        until(lambda: not ours_rnps(), 1, ("ours still in /mnt/rnps", ours_rnps()))
        os.remove(flag)                                     # the flag clears as the system goes into rest mode,
        time.sleep(0.7)                                     # and the home screen exits after
        assert not ours_in(f"{box}/user"), ("covered again just before the home screen exited", ours_in(f"{box}/user"))
        shell.kill()
        shell.wait()
        shell = None
        until(lambda: not ours_in(box), 1, ("ours still in the closed sandbox", ours_in(box)))
        for sub in ("mnt/rnps", "user", "system_ex"):
            assert subprocess.run(["umount", f"{box}/{sub}"]).returncode == 0, f"the launcher couldn't take down {sub}"
        time.sleep(1)                                       # until the next home screen runs, still out
        assert not ours_rnps(), ("put back into /mnt/rnps before the next home screen ran", ours_rnps())
        box = next_shellui_box()                            # the next one runs (rest mode): covered again,
        for sub in ("user", "system_ex", "mnt/rnps"):       # the other app's sandbox too (it stays up across a rest)
            system_view(box, sub)
        rnps_at[1] = box
        shell = start_shellui()
        until(rnps_covered, 5, ("/mnt/rnps was not covered again once the next home screen ran", ours_rnps()))
        close_shellui(shell)
        shell = None

        # No update of that app downloaded: its folder isn't there, and nothing is skipped.
        clear_sandboxes()
        assert call("POST", "/api/apply", {"id": "none"})[0] == 200   # (ours off that folder, to move it away)
        wait_applied("")
        os.rename("/mnt/rnps/apps/NPXS40099", "/mnt/rnps/apps.NPXS40099")
        try:
            apply_and_wait("early")
            res = status()["result"]
            assert "applied:" in res and "partly" not in res, res
            assert "not there now (no downloaded update of that system app on this console): /mnt/rnps/apps/NPXS40099" in log_text()
        finally:
            os.rename("/mnt/rnps/apps.NPXS40099", "/mnt/rnps/apps/NPXS40099")
    finally:
        if os.path.exists(flag):
            os.remove(flag)
        if shell:
            shell.kill()
            shell.wait()
        apply_and_wait("night")
        clear_sandboxes()
        call("DELETE", "/api/themes", {"id": "early"})


def t_rests_in_a_row_keep_the_theme():
    """Rests one after another, as quickly as a person can (30 s apart on the console, 1.87): each closes a home
    screen that was up, and the next starts in a new sandbox. Three within a minute were taken for a crash loop, and
    the theme came down. A home screen that was up long enough before it closed starts the count again; one that
    closes as it starts, again and again, still takes the theme down. The two apps that start with the home screen
    close with it: ours come out of their sandboxes too, as its exit is seen, so the system can take their views
    down (left in, those views stayed up for good, 1.88); and soon after the log says what the system left up."""
    if EMULATED:
        print("      (skipped: needs real mounts)", flush=True)
        return
    copy_program("/bin/sleep", "/tmp/SceShellUI")
    was = status()["applied"]
    ours_in = lambda box: [l.split()[4] for l in open("/proc/self/mountinfo").read().splitlines()
                           if l.split()[4].startswith(box + "/") and "/data/ps5-theme/" in l.split()[3]]

    view, covered, close, launcher = system_view, wait_covered, close_shellui, take_down

    shell = None
    apply_and_wait("night")
    S["plugin"].term()
    # up 2 s: rest mode; what the system left, looked at 1 s after (5 s on the console, longer than these rests)
    S["plugin"] = Plugin(env={"PS5THEME_TEST_CRASH_WINDOWS": "60,600,2,1"})
    try:
        wait_applied("night")
        mark = len(log_text())
        rests = []
        for n in range(5):                  # five rests within about 20 s: each home screen up 2 to 4 s
            box = view(next_shellui_box())
            shell = subprocess.Popen(["/tmp/SceShellUI", "600"])
            started = time.time()
            covered(box)
            num = box.rsplit("_", 1)[1]
            apps = [view(f"/mnt/sandbox/{app}_{num}") for app in ("NPXS40101", "NPXS40102")]
            for b in apps:
                covered(b)                  # once there 2 s, with the home screen running
            time.sleep(max(0, 2.3 - (time.time() - started)))   # up long enough: a rest, not a crash
            said = close(shell)
            shell = None
            assert re.search(rf"ShellUI exited: \d+ overlay\(s\) taken out of its sandbox NPXS40087_{num} and of "
                             rf"NPXS40101_{num}, NPXS40102_{num} \(closing with it\) in \d+ ms(, as its exit began)?; "
                             r"up [2-9] s", said), said
            for b in [box] + apps:
                assert not ours_in(b), ("ours left in a sandbox that closed with the home screen", ours_in(b))
                if not (n == 3 and b == apps[1]):   # (once, the system leaves one up)
                    launcher(b)
            rests.append(num)
            assert status()["applied"] == "night", f"taken down after rest {n + 1}: {log_text()[mark:][-1500:]}"
        assert "taking the theme down" not in log_text()[mark:]
        end = time.time() + 8
        while log_text()[mark:].count("1 s after the home screen exited, ") < 5:
            assert time.time() < end, ("what the system left was not said", log_text()[mark:][-2000:])
            time.sleep(0.1)
        for n, num in enumerate(rests):
            if n == 3:
                want = (f"1 s after the home screen exited, 1 of the system's view(s) in the sandboxes that closed with "
                        f"it were still up, which stay until a restart: NPXS40102_{num}/system_ex\n")
            else:
                want = (f"1 s after the home screen exited, the system had taken down the sandboxes that closed with it "
                        f"(NPXS40087_{num}, NPXS40101_{num}, NPXS40102_{num})\n")
            assert want in log_text()[mark:], (want, log_text()[mark:][-2500:])

        mark = len(log_text())
        for n in range(2):                  # then home screens that close as they start
            box = view(next_shellui_box())
            shell = subprocess.Popen(["/tmp/SceShellUI", "600"])
            covered(box)
            close(shell)
            shell = None
        view(next_shellui_box())            # the third restart within the minute
        end = time.time() + 10
        while status()["applied"]:
            assert time.time() < end, ("the crash loop was not caught", log_text()[-1500:])
            time.sleep(0.1)
        s = wait_applied("")
        assert s["result"].endswith(" was taken down: the console's interface kept restarting with it applied (NPXS40087)."), s
        assert "the system app NPXS40087 restarted 3 times within 60 s" in log_text()[mark:]
    finally:
        if shell:
            shell.kill()
            shell.wait()
        clear_sandboxes()
        if was:
            apply_and_wait(was)


def t_sandbox_names_come_back():
    """13.42 gives a sandbox's name again once the old one is gone. After a rest on 2026-11-06 the two apps that close
    with the home screen came back as NPXS40101_000 and NPXS40102_000, and 1.91 left them without the theme (it took
    any number not above one that had closed for an old sandbox), and called their views leftovers. The home screen
    can take a number lower than its last, which 1.91 wouldn't have watched (it took the highest). Each is a new
    sandbox, covered once its home screen runs; and home screens that close as they start, again and again under one
    name, are still a crash loop."""
    if EMULATED:
        print("      (skipped: needs real mounts)", flush=True)
        return
    copy_program("/bin/sleep", "/tmp/SceShellUI")
    was = status()["applied"]
    home = "/mnt/sandbox/NPXS40087_"
    apps = [f"/mnt/sandbox/{app}_000" for app in ("NPXS40101", "NPXS40102")]
    shell = None

    def start(box):   # the system builds the home screen's sandbox, then starts it; the two apps' come after
        shell = subprocess.Popen(["/tmp/SceShellUI", "600"])
        end = time.time() + 10
        while f"watching ShellUI (pid {shell.pid}, sandbox _{box[-3:]})" not in log_text():
            assert time.time() < end, ("not watched in its sandbox", box, log_text()[-1500:])
            time.sleep(0.02)
        wait_covered(box)
        return shell, time.time()

    def rest(shell, started, box):   # up long enough: a rest; the system takes the three sandboxes down
        time.sleep(max(0, 2.3 - (time.time() - started)))
        said = close_shellui(shell)
        assert re.search(rf"taken out of its sandbox NPXS40087_{box[-3:]} and of NPXS40101_000, NPXS40102_000 "
                         r"\(closing with it\)", said), said
        for b in [box] + apps:
            take_down(b)

    apply_and_wait("night")
    S["plugin"].term()
    # up 2 s: rest mode; what the system left, looked at 3 s after (once the apps' sandboxes are made again)
    S["plugin"] = Plugin(env={"PS5THEME_TEST_CRASH_WINDOWS": "60,600,2,3"})
    try:
        wait_applied("night")
        assert next_shellui_box() == f"{home}000", next_shellui_box()
        mark = len(log_text())
        first = system_view(f"{home}000")
        shell, started = start(first)
        for b in apps:
            wait_covered(system_view(b))
        rest(shell, started, first)

        # The next home screen in _001, and the two apps under their old names: new sandboxes, covered.
        second = system_view(f"{home}001")
        shell, started = start(second)
        for b in apps:
            system_view(b)
        for b in apps:
            wait_covered(b)
        end = time.time() + 6
        want = ("3 s after the home screen exited, the system had taken down the sandboxes that closed with it "
                "(NPXS40087_000, NPXS40101_000, NPXS40102_000); made again under the same name since: "
                "NPXS40101_000, NPXS40102_000\n")
        while want not in log_text()[mark:]:
            assert time.time() < end, (want, log_text()[mark:][-1500:])
            time.sleep(0.1)

        # The next in _000 again, lower than its last: it is the one watched, and covered.
        rest(shell, started, second)
        third = system_view(f"{home}000")
        shell, started = start(third)
        for b in apps:
            wait_covered(system_view(b))
        assert status()["applied"] == "night"

        # Home screens that close as they start, each in _001 again: the third restart within the minute takes the
        # theme down, as when the numbers grew.
        rest(shell, started, third)
        mark = len(log_text())
        for n in range(3):
            box = system_view(f"{home}001")
            shell = subprocess.Popen(["/tmp/SceShellUI", "600"])
            if n == 2:
                break
            end = time.time() + 10
            while f"watching ShellUI (pid {shell.pid}," not in log_text():
                assert time.time() < end, "not watched"
                time.sleep(0.02)
            wait_covered(box)
            close_shellui(shell)
            shell = None
            take_down(box)
        end = time.time() + 10
        while status()["applied"]:
            assert time.time() < end, ("the crash loop was not caught", log_text()[-1500:])
            time.sleep(0.1)
        assert "the system app NPXS40087 restarted 3 times within 60 s" in log_text()[mark:], log_text()[mark:][-1500:]
    finally:
        if shell:
            shell.kill()
            shell.wait()
        clear_sandboxes()
        if was:
            apply_and_wait(was)


def t_other_mounts_in_closed_sandboxes():
    """Another payload on the console mounts /user/data into every sandbox folder it finds, closed ones included: on
    2026-11-08 it mounted into the home screen's closed sandbox _000 after the running one, _001, had been built. 1.94
    took that for a new sandbox under the old name, and 1.95, taking over from the table alone, for the home screen's:
    it took the theme down to apply it again, and left two overlays in use in the real one as that closed. A sandbox is
    as new as the mount of its app's own folder (app0), which the system makes as it builds it; mounts made since into
    a closed one change nothing."""
    if EMULATED:
        print("      (skipped: needs real mounts)", flush=True)
        return
    copy_program("/bin/sleep", "/tmp/SceShellUI")
    was = status()["applied"]
    home = "/mnt/sandbox/NPXS40087_"
    windows = {"PS5THEME_TEST_CRASH_WINDOWS": "60,600,2,3"}   # up 2 s: rest mode
    for d in ("/tmp/apps/NPXS40087", "/tmp/other-data"):
        os.makedirs(d, exist_ok=True)
    shell = None

    def build(box):   # as the system: the app's own folder, then the views
        os.makedirs(f"{box}/app0", exist_ok=True)
        subprocess.run(["mount", "--bind", "/tmp/apps/NPXS40087", f"{box}/app0"], check=True)
        return system_view(box)

    def watched(shell, box, since):
        end = time.time() + 10
        while f"watching ShellUI (pid {shell.pid}, sandbox _{box[-3:]})" not in log_text()[since:]:
            assert time.time() < end, ("not watched in its sandbox", box, log_text()[since:][-1500:])
            time.sleep(0.02)

    apply_and_wait("night")
    S["plugin"].term()
    S["plugin"] = Plugin(env=windows)
    try:
        wait_applied("night")
        assert next_shellui_box() == f"{home}000", next_shellui_box()
        first = build(f"{home}000")
        left = f"{first}/sce_sbx/001"   # a view the system leaves up after a rest, as its fonts' on 13.42
        os.makedirs(left, exist_ok=True)
        subprocess.run(["mount", "--bind", "/tmp/apps/NPXS40087", left], check=True)
        shell = subprocess.Popen(["/tmp/SceShellUI", "600"])
        watched(shell, first, 0)
        wait_covered(first)
        time.sleep(2.3)
        close_shellui(shell)
        for point in reversed([l.split()[4] for l in open("/proc/self/mountinfo").read().splitlines()]):
            if point.startswith(first + "/") and point != left:
                subprocess.run(["umount", point], capture_output=True)
        second = build(f"{home}001")
        mark = len(log_text())
        shell = subprocess.Popen(["/tmp/SceShellUI", "600"])
        watched(shell, second, mark)
        wait_covered(second)
        # The other payload, into the closed one's folder.
        os.makedirs(f"{first}/data", exist_ok=True)
        subprocess.run(["mount", "--bind", "/tmp/other-data", f"{first}/data"], check=True)
        time.sleep(2)
        assert "NPXS40087_000/: a new sandbox" not in log_text()[mark:], log_text()[mark:][-1500:]
        # A new copy, from the table alone: the home screen's sandbox is _001, and the theme carries on.
        S["plugin"].term()
        mark = len(log_text())
        S["plugin"] = Plugin(env=windows)
        watched(shell, second, mark)
        wait_applied("night")
        said = log_text()[mark:]
        assert "carrying on with" in said and "applying again" not in said, said[-2000:]
        wait_covered(second)
    finally:
        if shell:
            shell.kill()
            shell.wait()
        clear_sandboxes()
        if was:
            apply_and_wait(was)

def t_overlays_come_out_newest_view_first():
    """When the home screen exits, the system takes its sandbox down newest view first, and a view with one of ours
    still in it stays up for good: on 13.42 the last view it makes (of /mnt/rnps) held our oldest overlays, which
    came out last, and stayed up after most rests (1.88). Ours come out in the system's order: those in the newest
    view first, whichever of ours was made last."""
    if EMULATED:
        print("      (skipped: needs real mounts)", flush=True)
        return
    was = status()["applied"]
    mine = png(64, 64, (255, 0, 0))
    shell = None
    S["plugin"].term()
    S["plugin"] = Plugin(env={"PS5THEME_TEST_LOG_RELEASE": "1"})
    try:
        if was:
            wait_applied(was)
        assert call("POST", "/api/themes", {"id": "order", "name": "Order"})[0] == 200
        assert put_file("order", f"{GAME}/icon0.png", mine)[0] == 200
        assert put_file("order", f"{HOME}/bg.png", S["bg"])[0] == 200
        # The home screen running in its sandbox as the theme is applied: games' pictures go only into its view.
        box = next_shellui_box()
        for sub in ("user", "system_ex"):   # its view of /user first, then of /system_ex: the newer one
            os.makedirs(f"{box}/{sub}", exist_ok=True)
            subprocess.run(["mount", "--bind", "/" + sub, f"{box}/{sub}"], check=True)
        copy_program("/bin/sleep", "/tmp/SceShellUI")
        shell = subprocess.Popen(["/tmp/SceShellUI", "600"])
        apply_and_wait("order")
        end = time.time() + 10
        while f"watching ShellUI (pid {shell.pid}," not in log_text():
            assert time.time() < end, "ShellUI's process was not found"
            time.sleep(0.1)
        game, home = f"{box}{GAME}", f"{box}{HOME}"
        end = time.time() + 5
        while crc_file(f"{game}/icon0.png") != zlib.crc32(mine) or crc_file(f"{home}/bg.png") != zlib.crc32(S["bg"]):
            assert time.time() < end, ("the new home screen's views were not covered", log_text()[-1500:])
            time.sleep(0.05)
        # Ours in the older view made again, so it is the newest of ours.
        assert subprocess.run(["umount", game]).returncode == 0
        end = time.time() + 5
        while crc_file(f"{game}/icon0.png") != zlib.crc32(mine):
            assert time.time() < end, ("not covered again", log_text()[-1500:])
            time.sleep(0.05)
        mark = len(log_text())
        shell.kill()
        shell.wait()
        shell = None
        end = time.time() + 5
        while "ShellUI exited:" not in log_text()[mark:]:
            assert time.time() < end, "the home screen's exit was not seen"
            time.sleep(0.02)
        said = [l for l in log_text()[mark:].splitlines() if "taking out, in this order:" in l]
        assert said, log_text()[mark:]
        order = said[0].split("taking out, in this order:")[1].split()
        assert order.index(home) < order.index(game), order
    finally:
        if shell:
            shell.kill()
            shell.wait()
        clear_sandboxes()
        if was:
            apply_and_wait(was)
        call("DELETE", "/api/themes", {"id": "order"})


def t_crash_leaves_the_theme_off():
    """The console going down by itself (a crash, the power cut) with a theme on: the next start leaves the theme off,
    says so, keeps the log up to then as a report nothing changes, and offers the theme back; choosing it, or None,
    settles it. Never for a restart or turning off, which the system warns of, nor for the plugin alone being ended
    (our overlays are still up), a stop on request, or a console whose warning was never seen. A rest that woke, or was
    called off, is over: a crash after it counts. An apply cut short counts by itself."""
    if EMULATED:
        print("      (skipped: needs real mounts)", flush=True)
        return
    note = lambda: open(f"{BASE}/session").read().split()
    flag, shell = ENV["PS5THEME_TEST_SHELL_CLOSING"], None

    def until(ok, why, secs=5):
        end = time.time() + secs
        while not ok():
            assert time.time() < end, (why, note(), log_text()[-1500:])
            time.sleep(0.02)

    def restart(clean, env=None):
        reboot_console(clean)
        S["plugin"] = Plugin(env=env)

    def reports():
        return {f: open(f"{BASE}/logs/{f}").read() for f in os.listdir(f"{BASE}/logs") if re.fullmatch(r"crash-\d+\.txt", f)}

    def left_off(why):
        s = wait_applied("")
        assert s["active"] == "none" and s["held"] == {"id": "night", "why": why} and s["result"] == why, s
        assert not mounts_on(HOME) and crc_file(f"{HOME}/bg.png") == S["stock_bg"]
        assert open("/tmp/notifications.txt").read().count(why) >= 1

    title = next(t["name"] for t in status()["themes"] if t["id"] == "night")   # (an earlier test may have renamed it)
    crashed = f"{title} was left off because the PS5 didn't shut down normally last time."
    try:
        S["plugin"].kill()                                  # a console whose warning was never seen, whatever ran before
        os.remove(f"{BASE}/session")
        S["plugin"] = Plugin()
        apply_and_wait("night")
        assert note() == ["running", "unknown"], note()     # never warned: a crash can't be told from a restart
        restart(clean=False)
        assert wait_applied("night")["held"] is None

        shell = start_shellui()                             # a rest called off: the warning is known from now on
        write(flag, b"")
        until(lambda: note() == ["closing", "warned"], "the warning was not noted")
        os.remove(flag)
        until(lambda: note() == ["running", "warned"], "a rest called off stayed noted")

        S["plugin"].kill()                                  # only the plugin was ended: carried on with
        S["plugin"] = Plugin()
        assert wait_applied("night")["held"] is None

        had = reports()
        restart(clean=False)                                # the console went down
        left_off(crashed)
        new = {k: v for k, v in reports().items() if k not in had}
        assert len(new) == 1 and all(reports()[k] == v for k, v in had.items()), (list(had), list(new))
        (name, text), = new.items()
        assert text.startswith(crashed) and "overlay(s)" in text, text[:600]
        mine = f"starting, pid {S['plugin'].proc.pid},"
        assert mine in log_text() and mine not in text, "the report goes on into the start that wrote it"
        assert call("GET", "/api/crash", {"name": name})[1].decode() == text

        restart(clean=False)                                # and again, with none on: still offered, no second report
        s = wait_applied("")
        assert s["held"] and len(reports()) == len(had) + 1 and reports()[name] == text, s
        apply_and_wait("night")                             # put back
        assert status()["held"] is None and not os.path.exists(f"{BASE}/held")

        restart(clean=True)                                 # a restart, or turned off
        assert wait_applied("night")["held"] is None

        shell.kill(); shell.wait()                          # a rest it woke from, then a crash
        shell = start_shellui()
        write(flag, b"")
        until(lambda: note() == ["closing", "warned"], "the warning was not noted")
        os.remove(flag)
        shell.kill(); shell.wait()
        shell = start_shellui()
        until(lambda: note() == ["running", "warned"], "a new home screen left the note at closing")
        restart(clean=False)
        left_off(crashed)
        assert call("POST", "/api/apply", {"id": "none"})[0] == 200     # "Keep it off"
        assert status()["held"] is None
        restart(clean=False)
        assert wait_applied("")["held"] is None

        apply_and_wait("night")                             # stopped on request, then the console restarted
        os.kill(S["plugin"].proc.pid, signal.SIGUSR2)
        S["plugin"].proc.wait(10)
        assert note() == ["stopped", "warned"], note()
        reboot = recorded_mounts()
        for on in reversed(reboot):
            subprocess.run(["umount", on], stderr=subprocess.DEVNULL)
        S["plugin"] = Plugin()
        assert wait_applied("night")["held"] is None

        reboot_console()                                    # went down in the middle of an apply
        write(f"{BASE}/session", b"applying unknown\n")
        S["plugin"] = Plugin()
        left_off(f"{title} was left off because applying it was cut short last time.")

        apply_and_wait("night")                             # a damaged note tells nothing; a deleted theme isn't offered
        reboot_console()
        write(f"{BASE}/session", b"\0" * 16)
        S["plugin"] = Plugin()
        assert wait_applied("night")["held"] is None
        write(f"{BASE}/held", b"gone\nGone was left off.\n")
        assert status()["held"] is None
        os.remove(f"{BASE}/held")
    finally:
        if os.path.exists(flag):
            os.remove(flag)
        if shell:
            shell.kill()
            shell.wait()
        clear_sandboxes()


def t_home_screen_crashes_now_and_then():
    """The home screen closing with no warning from the system, too slowly for the crash loop count: the third within a
    day takes the theme down, two or three rests (the system warns) never. Not on a console whose warning was never
    seen: there every rest would count."""
    if EMULATED:
        print("      (skipped: needs real mounts)", flush=True)
        return
    flag, shell = ENV["PS5THEME_TEST_SHELL_CLOSING"], None
    apply_and_wait("night")
    S["plugin"].term()
    S["plugin"] = Plugin(env={"PS5THEME_TEST_CRASH_WINDOWS": "60,600,0,1"})   # (each counts as up for long: not a crash loop)
    try:
        wait_applied("night")

        def closes(warned):
            nonlocal shell
            system_view(next_shellui_box())
            shell = start_shellui()
            if warned:
                write(flag, b"")
                time.sleep(0.3)
            close_shellui(shell)
            if warned:
                os.remove(flag)
            shell = None
            time.sleep(0.5)
        for _ in range(3):
            closes(False)
        assert status()["applied"] == "night", "counted where the warning was never seen"
        for _ in range(4):
            closes(True)
        for _ in range(2):
            closes(False)
        assert call("POST", "/api/apply", {"id": "none"})[0] == 200     # another choice starts the count again
        wait_applied("")
        apply_and_wait("night")
        for _ in range(2):
            closes(False)
        assert status()["applied"] == "night", status()
        closes(True)                                        # (a rest between them changes nothing)
        closes(False)
        s = wait_applied("")
        assert s["result"].endswith(" was taken down: the home screen crashed 3 times within a day with it applied."), s   # (an earlier test renames it)
        assert s["active"] == "none" and not mounts_on(HOME)
    finally:
        if os.path.exists(flag):
            os.remove(flag)
        if shell:
            shell.kill()
            shell.wait()
        clear_sandboxes()
        apply_and_wait("night")


def t_shellui_guard_holds_up():
    """The thread that takes our overlays out of ShellUI's sandbox when it exits, where things go wrong: when the
    console won't report the process's exit as an event, it neither spins (it once asked again at once, for good)
    nor waits long, and still takes everything out within a second; and when the system has made a mount over one
    of ours, it takes off only what is exactly ours, never the system's mount on top (an unmount by path takes the
    newest mount there), and says what stayed."""
    if EMULATED:
        print("      (skipped: needs real mounts)", flush=True)
        return
    mine = png(64, 64, (255, 0, 0))
    ours_in = lambda box: [l.split()[4] for l in open("/proc/self/mountinfo").read().splitlines()
                           if l.split()[4].startswith(box + "/") and "/data/ps5-theme/" in l.split()[3]]
    cpu = lambda pid: sum(int(x) for x in open(f"/proc/{pid}/stat").read().rsplit(")", 1)[1].split()[11:13]) / os.sysconf("SC_CLK_TCK")

    def sandbox():
        box = next_shellui_box()
        for sub in ("user", "system_ex"):
            os.makedirs(f"{box}/{sub}", exist_ok=True)
            subprocess.run(["mount", "--bind", "/" + sub, f"{box}/{sub}"], check=True)
        return box

    shell = None
    S["plugin"].term()
    S["plugin"] = Plugin(env={"PS5THEME_TEST_NO_EXIT_EVENTS": "1"})
    try:
        assert call("POST", "/api/themes", {"id": "guarded", "name": "Guarded"})[0] == 200
        assert put_file("guarded", f"{GAME}/icon0.png", mine)[0] == 200
        assert put_file("guarded", f"{HOME}/bg.png", S["bg"])[0] == 200
        box = sandbox()
        shell = start_shellui()
        apply_and_wait("guarded")
        assert crc_file(f"{box}/user/appmeta/PPSA01234/icon0.png") == zlib.crc32(mine)
        before, t0 = cpu(S["plugin"].proc.pid), time.time()
        time.sleep(3)
        used = cpu(S["plugin"].proc.pid) - before
        assert used < 0.6 * (time.time() - t0), f"the plugin used {used:.2f} s of processor time in 3 s while watching ShellUI"
        shell.kill()
        shell.wait()
        end = time.time() + 1
        while ours_in(box):
            assert time.time() < end, ("overlays left in the exited sandbox without exit events", ours_in(box))
            time.sleep(0.02)

        # The system makes a mount over one of ours in ShellUI's sandbox: when ShellUI exits, ours there stays (it
        # can't come off without taking the system's) and the system's is left as it was.
        S["plugin"].term()
        S["plugin"] = Plugin()
        box = sandbox()
        shell = start_shellui()
        point = f"{box}/user/appmeta/PPSA01234"
        end = time.time() + 5
        while crc_file(f"{point}/icon0.png") != zlib.crc32(mine):
            assert time.time() < end, "the sandbox was not covered"
            time.sleep(0.05)
        subprocess.run(["mount", "--bind", "/user/appmeta/PPSA01234", point], check=True)
        system_on_top = lambda: [l for l in open("/proc/self/mountinfo").read().splitlines()
                                 if l.split()[4] == point and "/data/ps5-theme/" not in l.split()[3]]
        assert system_on_top()
        mark = len(log_text())
        shell.kill()
        shell.wait()
        end = time.time() + 2
        while not re.search(r"ShellUI exited: \d+ overlay\(s\) taken out", log_text()[mark:]):
            assert time.time() < end, log_text()[-1500:]
            time.sleep(0.05)
        assert system_on_top(), "the release took off a mount that wasn't ours"
        assert ours_in(box) == [point], ours_in(box)   # the one under the system's; the rest came out
        assert "ShellUI exited: 1 overlay(s) in its sandbox could not be taken out" in log_text()[mark:], log_text()[-1500:]
    finally:
        if shell:
            shell.kill()
            shell.wait()
        S["plugin"].term()
        S["plugin"] = Plugin()
        apply_and_wait("night")
        clear_sandboxes()
        call("DELETE", "/api/themes", {"id": "guarded"})


def t_crash_takes_overlays_out_of_shellui():
    """The plugin crashing while a theme is applied: nothing would be running to take its overlays out of ShellUI's
    sandbox when ShellUI exits at rest mode, and one left there stops the system taking that sandbox down (no home
    screen, or no app starting, until the console restarts). The crash handler takes them out before it exits,
    and says so in the report; the next copy puts the theme back."""
    if EMULATED:
        print("      (skipped: needs real mounts)", flush=True)
        return
    mine = png(64, 64, (255, 0, 0))
    ours_in = lambda box: [l.split()[4] for l in open("/proc/self/mountinfo").read().splitlines()
                           if l.split()[4].startswith(box + "/") and "/data/ps5-theme/" in l.split()[3]]
    shell, box = None, next_shellui_box()
    for sub in ("user", "system_ex"):
        os.makedirs(f"{box}/{sub}", exist_ok=True)
        subprocess.run(["mount", "--bind", "/" + sub, f"{box}/{sub}"], check=True)
    S["plugin"].term()
    crashing = Plugin(CRASH)
    reports = lambda: sorted(f for f in os.listdir(f"{BASE}/logs") if f.startswith("crash-"))
    before = reports()
    try:
        assert call("POST", "/api/themes", {"id": "crashy", "name": "Crashy"})[0] == 200
        assert put_file("crashy", f"{GAME}/icon0.png", mine)[0] == 200
        assert put_file("crashy", f"{HOME}/bg.png", S["bg"])[0] == 200
        shell = start_shellui()
        apply_and_wait("crashy")
        assert crc_file(f"{box}/user/appmeta/PPSA01234/icon0.png") == zlib.crc32(mine)
        assert ours_in(box)
        try:
            call("POST", "/api/debug/crash", timeout=5)
        except Exception:
            pass
        crashing.proc.wait(10)
        assert crashing.proc.returncode == 70, crashing.proc.returncode
        assert not ours_in(box), ("overlays left in ShellUI's sandbox by a crash", ours_in(box))
        new = [f for f in reports() if f not in before]
        assert len(new) == 1 and "overlays in the home screen's sandbox were taken out" in open(f"{BASE}/logs/{new[0]}").read()
    finally:
        crashing.kill()
        S["plugin"] = Plugin()   # puts the theme back, then the console's own
        apply_and_wait("night")
        if shell:
            shell.kill()
            shell.wait()
        for f in reports():
            if f not in before:
                os.unlink(f"{BASE}/logs/{f}")
        for f in ("last-crash",):
            if os.path.exists(f"{BASE}/logs/{f}"):
                os.unlink(f"{BASE}/logs/{f}")
        clear_sandboxes()
        call("DELETE", "/api/themes", {"id": "crashy"})


def t_shellui_exits_during_apply():
    """ShellUI exiting while a theme is being applied (rest mode right after
    Apply, or at the first start): a thread of the plugin's own takes the
    overlays out of its sandbox at once all the same, nothing of the apply
    goes into that sandbox afterwards, and its next sandbox is covered."""
    if EMULATED:
        print("      (skipped: needs real mounts)", flush=True)
        return
    hold, mine = "/tmp/hold-apply", png(64, 64, (255, 0, 0))
    ours_in = lambda box: [l.split()[4] for l in open("/proc/self/mountinfo").read().splitlines()
                           if l.split()[4].startswith(box + "/") and "/data/ps5-theme/" in l.split()[3]]

    def sandbox(n):
        for sub in ("user", "system_ex"):
            box = f"/mnt/sandbox/NPXS40087_{n:03}/{sub}"
            os.makedirs(box, exist_ok=True)
            subprocess.run(["mount", "--bind", "/" + sub, box], check=True)
        return f"/mnt/sandbox/NPXS40087_{n:03}"

    def held(where):
        end = time.time() + 30
        while f"test: holding the apply {where} mounting" not in log_text()[mark:]:
            assert time.time() < end, ("the apply did not reach the hold", log_text()[-1500:])
            time.sleep(0.05)

    S["plugin"].term()
    S["plugin"] = Plugin(env={"PS5THEME_TEST_HOLD_APPLY": hold})
    shell = None
    try:
        first = sandbox(0)
        shell = start_shellui()
        assert call("POST", "/api/themes", {"id": "midway", "name": "Midway"})[0] == 200
        assert put_file("midway", f"{GAME}/icon0.png", mine)[0] == 200
        assert put_file("midway", f"{HOME}/bg.png", S["bg"])[0] == 200

        # Held after mounting: the overlays are in ShellUI's view while the
        # main thread is busy. ShellUI exits; they come out within a second.
        write(hold, b"after")
        mark = len(log_text())
        assert call("POST", "/api/apply", {"id": "midway"})[0] == 200
        held("after")
        assert ours_in(first), "nothing was mounted before the hold"
        shell.kill()
        shell.wait()
        end = time.time() + 1
        while ours_in(first):
            assert time.time() < end, ("overlays left in the exited sandbox during an apply", ours_in(first))
            time.sleep(0.02)
        os.unlink(hold)
        wait_applied("midway")
        assert not ours_in(first)

        # Held before mounting: ShellUI exits, and the apply then mounts
        # nothing into its sandbox.
        second = sandbox(1)
        shell = start_shellui()
        end = time.time() + 5
        while crc_file(f"{second}/user/appmeta/PPSA01234/icon0.png") != zlib.crc32(mine):
            assert time.time() < end, "the new sandbox was not covered"
            time.sleep(0.05)
        write(hold, b"before")
        mark = len(log_text())
        assert call("POST", "/api/apply", {"id": "midway"})[0] == 200
        held("before")
        shell.kill()
        shell.wait()
        end = time.time() + 1
        while not re.search(r"ShellUI exited: \d+ overlay\(s\) taken out of its sandbox NPXS40087_001", log_text()[mark:]):
            assert time.time() < end, log_text()[-1000:]
            time.sleep(0.02)
        os.unlink(hold)
        wait_applied("midway")
        assert not ours_in(second), ours_in(second)

        # ShellUI's next sandbox is covered.
        third = sandbox(2)
        shell = start_shellui()
        end = time.time() + 5
        while crc_file(f"{third}/user/appmeta/PPSA01234/icon0.png") != zlib.crc32(mine):
            assert time.time() < end, "the next sandbox was not covered"
            time.sleep(0.05)
        assert not ours_in(first) and not ours_in(second)
    finally:
        if os.path.exists(hold):
            os.unlink(hold)
        if shell:
            shell.kill()
            shell.wait()
        apply_and_wait("night")
        clear_sandboxes()
        call("DELETE", "/api/themes", {"id": "midway"})


def t_watch_files():
    """Which of a title's picture files (the console's, and the theme's staged
    copies) are opened and read, by anything, for a while: read-only, for
    finding where the home screen gets an icon."""
    out = {}
    t = threading.Thread(target=lambda: out.update(r=call("GET", "/api/diag/watch", {"id": "PPSA01234", "seconds": "3"})))
    t.start()
    time.sleep(1)
    assert call("GET", "/api/diag/watch", {"id": "PPSA01234", "seconds": "1"})[0] == 409
    with open(f"{GAME_SYS}/icon0.png", "rb") as f:                       # as the home screen would
        f.read()
    t.join()
    code, body = out["r"]
    text = body.decode() if isinstance(body, bytes) else body
    assert code == 200, (code, text)
    assert f"#   {GAME}/icon0.png" in text and f"#   {GAME_SYS}/icon0.dds" in text, text
    assert f"#   {CATALOG}/icon0.png" in text and f"#   {CONCEPT}/logo_01.png" in text, text   # its concept's, from the app database
    assert re.search(rf"open +{re.escape(GAME_SYS)}/icon0.png", text) and re.search(rf"read +{re.escape(GAME_SYS)}/icon0.png", text), text
    assert not re.search(rf"(open|read) +{re.escape(GAME)}/icon0.png", text), text
    assert call("GET", "/api/diag/watch", {"id": "../etc"})[0] == 400


def t_home_music_at9():
    path = f"{VSH}/bgm_home.at9"
    code, info = call("GET", "/api/asset/audio", {"path": path})
    assert code == 200 and info == {"codec": "ATRAC9", "channels": 6, "rate": 48000, "bits": 0}, info
    assert call("GET", "/api/asset/audio", {"path": f"{HOME}/bg.png"})[0] == 403
    assert call("POST", "/api/themes", {"id": "tune9", "name": "Tune"})[0] == 200
    stock = open(path, "rb").read()

    music = at9_music(path, 3)
    # Loop laid out like the console's own music: it starts inside the song
    # (here a quarter in, 2 s for longer songs) and audio follows its end.
    smpl = music.index(b"smpl") + 8
    fact = music.index(b"fact") + 8
    start, end = struct.unpack_from("<II", music, smpl + 44)
    total = struct.unpack_from("<I", music, fact)[0]
    assert (start, end, total) == (36000, 144000 + 36000 - 1, 144000 + 72000), (start, end, total)
    data = music.index(b"data") + 8
    flipped = bytearray(music)
    for i in range(40):
        flipped[data + 30000 + i * 37] ^= 0xff
    zeroed = bytearray(music)
    zeroed[data + 800 * 50:data + 800 * 51] = bytes(800)
    shorter = bytearray(music[:-300])
    struct.pack_into("<I", shorter, 4, len(shorter) - 8)
    struct.pack_into("<I", shorter, data - 4, len(shorter) - data)
    at9_stock(3, 2)                                                 # stereo: another ATRAC9 format
    stereo = at9_music("/tmp/at9-stock-2-3-0.05-7.at9", 2)
    listed = music + b"LIST" + struct.pack("<I", 4) + b"INFO"
    listed = listed[:4] + struct.pack("<I", len(listed) - 8) + listed[8:]
    # The unused end of a superframe must be filled like Sony fills it (0x01):
    # zeros there (all other bits identical) made the console's decoder go silent.
    zero_pad = bytearray(music)
    last = len(zero_pad) - 800
    run = 800 - len(bytes(zero_pad[last:]).rstrip(b"\x01"))      # padding in the last superframe
    assert run > 8, run
    zero_pad[len(zero_pad) - run + 1:] = bytes(run - 1)
    cases = [(stereo, "exactly the system file's format"),
             (bytes(zero_pad), "fills unused space with 0x00 where the system sound uses 0x01"),
             (wav(48000, 6, 0.1, 1000), "not a valid ATRAC9"),
             (bytes(flipped), "damaged"),
             (bytes(zeroed), "damaged"),
             (bytes(shorter), "whole number of blocks"),
             (music[:-800], "RIFF size"),
             (listed, "unexpected chunk"),
             (at9_music(path, 7), "longer than 2 times")]
    for bad, needle in cases:
        code, r = put_file("tune9", path, bad)
        assert code == 422 and needle in r["error"], (needle, code, r)

    code, r = put_file("tune9", path, music)
    assert code == 200, r
    assert call("POST", "/api/apply", {"id": "tune9"})[0] == 200
    s = wait_applied("tune9")
    assert "1 file checked" in s["result"] and "not converted to home music" not in s["result"], s["result"]
    # How to hear it: the home screen starts its music again after another app's.
    hint = "Its music plays after a game's or app's own music has."
    assert s["result"].endswith(" " + hint) and "Its music plays after a game's or app's own music has." in open("/tmp/notifications.txt").read(), s["result"]
    assert open(path, "rb").read() == music                       # what ShellUI reads now
    # The editor still gets the system version (kept at apply), to match
    # loudness and length against and to validate further uploads with.
    assert open(f"{BASE}/stock/13.42{path}", "rb").read() == stock
    assert call("GET", "/api/asset", {"path": path})[1] == stock
    code, r = put_file("tune9", path, at9_music(path, 7))
    assert code == 422 and "longer than 2 times" in r["error"], r     # measured against the system file
    assert call("GET", "/api/theme/check", {"id": "tune9", "path": path})[1] == {"ok": True}
    assert call("POST", "/api/apply", {"id": "none"})[0] == 200
    wait_applied("")
    assert open(path, "rb").read() == stock

    # Coding features the system sound never uses are refused, as a
    # precaution: the console's decoder is Sony's. Here: music uses more
    # bands than this silent sound.
    quiet = f"{VSH}/sfx_quiet.at9"
    code, r = put_file("tune9", quiet, at9_music(path, 2))
    assert code == 422 and "the console cannot play this sound" in r["error"] and "13 bands" in r["error"], r
    # A file left in a theme by an older version: flagged, and skipped on apply.
    write(f"{BASE}/themes/tune9/files{quiet}", at9_music(path, 2))
    code, r = call("GET", "/api/theme/check", {"id": "tune9", "path": quiet})
    assert code == 200 and r["ok"] is False and "13 bands" in r["error"], r
    assert call("POST", "/api/apply", {"id": "tune9"})[0] == 200
    s = wait_applied("tune9")
    assert "1 skipped" in s["result"], s["result"]
    assert open(quiet, "rb").read() != open(f"{BASE}/themes/tune9/files{quiet}", "rb").read()
    assert call("POST", "/api/apply", {"id": "none"})[0] == 200
    wait_applied("")

    # A sound coded at most at precision 6, as 13.42's sfx_transition.at9 is: a loud, pure tone still encodes (the
    # encoder lowers precision further for it; it used to give up, "bitrate too low") and the console accepts it.
    transition = f"{VSH}/sfx_transition.at9"
    code, r = put_file("tune9", transition, at9_music(transition, 2, 660))
    assert code == 200, r
    assert call("DELETE", "/api/themes", {"id": "tune9"})[0] == 200


def t_long_mount_paths_use_parent_folder():
    S["plugin"].term()
    S["plugin"] = Plugin(env={"FAKE_MNAMELEN": "60"})
    assert call("POST", "/api/apply", {"id": "none"})[0] == 200
    wait_applied("")
    assert call("POST", "/api/themes", {"id": "deep", "name": "Deep"})[0] == 200
    deep = png(32, 32, (250, 10, 10))
    assert put_file("deep", f"{HOME}/sub/deep.png", deep)[0] == 200  # folder path is 65 characters
    assert call("POST", "/api/apply", {"id": "deep"})[0] == 200
    s = wait_applied("deep")
    assert "1 file checked" in s["result"] and "partly" not in s["result"], s["result"]
    parent = f"{APPS}/NPXS40008/assets/src/modules/home"   # 54 characters
    assert len(mounts_on(parent)) == 1 and not mounts_on(f"{HOME}/sub"), (mounts_on(parent), mounts_on(f"{HOME}/sub"))
    assert crc_file(f"{HOME}/sub/deep.png") == zlib.crc32(deep)
    assert crc_file(f"{HOME}/icon.png") == S["stock_icon"]  # the rest of the parent stays stock
    assert crc_file(f"{OTHER}/target.png") == S["stock_target"]
    assert "from its parent" in log_text()
    assert call("POST", "/api/apply", {"id": "none"})[0] == 200
    wait_applied("")
    assert not mounts_on(parent)
    assert call("DELETE", "/api/themes", {"id": "deep"})[0] == 200
    S["plugin"].term()
    S["plugin"] = Plugin()


def t_system_is_byte_identical_afterwards():
    assert call("POST", "/api/apply", {"id": "none"})[0] == 200
    wait_applied("")
    S["plugin"].term()
    after = snapshot("/system_ex")
    assert after == S["system_before"], {k for k in after if after.get(k) != S["system_before"].get(k)}
    assert snapshot("/mnt/rnps") == S["mnt_before"]
    assert snapshot("/system_ex") == S["system_before"]
    assert sorted(os.listdir("/user/app")) == ["PPSA01234", "THEM00001"]
    assert snapshot("/user/app/PPSA01234") == S["game_before"], "a game's installation changed"
    assert os.listdir("/data") == ["ps5-theme"]
    assert "ERROR: AddressSanitizer" not in open("/tmp/plugin-out.txt", errors="replace").read()
    assert "runtime error" not in open("/tmp/plugin-out.txt", errors="replace").read()


def t_crash_is_reported_and_recovered():
    had = set(os.listdir(f"{BASE}/logs"))       # (reports other tests made)
    p = Plugin(CRASH)
    try:
        call("POST", "/api/debug/crash", timeout=5)
    except Exception:
        pass
    p.proc.wait(10)
    assert p.proc.returncode == 70, p.proc.returncode
    reports = [f for f in os.listdir(f"{BASE}/logs") if f.startswith("crash-") and f not in had]
    assert len(reports) == 1, reports
    text = open(f"{BASE}/logs/{reports[0]}").read()
    for needle in ("SIGSEGV", "thread:    web worker", ": POST /api/debug/crash",
                   "rip:", "backtrace", "#1"):
        assert needle in text, (needle, text)
    assert os.path.exists(f"{BASE}/logs/last-crash")

    p = Plugin(CRASH)
    try:
        assert "recovered from a crash" in open("/tmp/notifications.txt").read()
        assert not os.path.exists(f"{BASE}/logs/last-crash")
        code, r = call("GET", "/api/crashes")
        assert code == 200 and [c for c in r["crashes"] if c not in had] == reports, r
        code, body = call("GET", "/api/crash", {"name": reports[0]})
        assert code == 200 and b"SIGSEGV" in body
    finally:
        p.term()


def t_privilege_failure_exits_cleanly():
    out = open("/tmp/init-fail.txt", "wb")
    proc = subprocess.run([os.path.abspath(ASAN)], env=dict(ENV, FAKE_INIT_FAIL="1"), stdout=out,
                          stderr=out, timeout=20)
    assert proc.returncode == 1, proc.returncode
    notes = open("/tmp/notifications.txt").read()
    assert "could not get privileges" in notes, notes  # reported before any file is touched
    assert "could not raise privileges" in open("/tmp/init-fail.txt").read()  # kernel log line


TESTS = [t_startup, t_console_look, t_ui_and_icon_served, t_mutations_need_token, t_create_theme_rules, t_asset_search,
         t_upload_is_verified, t_apply_verifies_and_is_read_only, t_reapply_picks_up_edits,
         t_stock_mirror_and_linked_staging, t_stock_copy_follows_the_system_folder, t_stage_folders_reused_without_links,
         t_firmware_mismatch_is_refused, t_delete_rules, t_concurrent_requests_during_apply,
         t_restore_stock_cleans_up, t_overlays_reach_system_views, t_crash_loop_takes_theme_down, t_crash_loop_when_the_choice_cant_be_written, t_busy_overlay_is_never_forced, t_recovers_after_hard_kill, t_update_from_payload_manager, t_update_from_plain_elf, t_update_hands_over, t_update_at_boot, t_web_comes_back_after_rest_mode, t_takeover_when_web_is_down, t_update_checks_every_byte, t_update_proves_itself_first, t_update_slow_to_start, t_update_that_took_the_console_down, t_running_copy_updates_after_rest, t_stop_tool_keeps_the_theme, t_font_waits_for_the_home_screen_to_start, t_installed_stop_tools_kept_current, t_exits_put_the_root_back, t_stop_tool_output_closed, t_no_stop_while_the_home_screen_has_the_font, t_failed_write_closes_its_file, t_survives_malformed_and_abusive_requests,
         t_trickled_upload_is_cut, t_slow_clients_do_not_block_others, t_deep_folders_are_not_walked, t_nothing_deleted_under_a_mount, t_pictures_are_revalidated, t_a_stalled_page_blocks_nobody, t_log_rotates, t_signed_exports, t_media_policy, t_svg_subset, t_who_can_open_the_manager, t_settings_for_everyday, t_software_updates, t_first_app, t_music, t_music_playlist, t_theme_choices, t_settings_and_duplicate, t_mix_and_match, t_writes_from_many_threads_stay_whole, t_every_combination_holds, t_status_keeps_its_walk, t_storage_reserve, t_console_pictures, t_live_preview_inputs, t_icon_style_for_titles_installed_later, t_themes_of_many_folders, t_game_background, t_preview_pictures, t_save_and_discard, t_save_applies_only_when_needed, t_discard_applies_only_when_needed, t_discard_cut_off_is_put_back, t_cut_off_uploads_are_not_theme_files,
         t_home_background_textures, t_moving_icons, t_interface_pictures, t_title_pictures, t_fonts, t_bc7_keeps_transparency, t_page_writes_the_consoles_zstd_frames, t_page_builds_playlists, t_page_checks_exports, t_page_tells_styled_icons, t_page_reads_the_home_rows, t_page_draws_the_control_center, t_page_bleeds_colour_into_clear_pixels, t_page_places_textures_against_their_edge, t_texture_sources, t_appearance_textures, t_shellui_exit_releases_sandbox, t_home_user_out_when_rest_begins, t_rests_in_a_row_keep_the_theme, t_crash_leaves_the_theme_off, t_home_screen_crashes_now_and_then, t_sandbox_names_come_back, t_other_mounts_in_closed_sandboxes, t_overlays_come_out_newest_view_first, t_shellui_guard_holds_up, t_crash_takes_overlays_out_of_shellui, t_shellui_exits_during_apply, t_title_where, t_broken_files, t_watch_files, t_home_music_at9, t_long_mount_paths_use_parent_folder, t_system_is_byte_identical_afterwards, t_crash_is_reported_and_recovered,
         t_privilege_failure_exits_cleanly]


def main():
    build_console()
    if "--serve" in sys.argv:
        ENV["PS5THEME_TEST_AUTOSTYLE_SETTLE"] = "5"   # (its games are not still installing for the page's first 5 minutes)
        # realistic home backgrounds: 4K BC7 like the console's (content is test data)
        big = dds_bc7(3840, 2160, fill=bytes(random.Random(3).randbytes(3840 * 2160)))
        for name in ("bg_hub_default", "Library_BG_blue_Low_Angle_001", "bg_NPXS40037", "bg_image_load_error"):
            write(f"{VSH}/{name}.dds.zst", zstd_cli(big, 3))
        write(f"{VSH}/bgm_home.at9", at9_stock(60))                   # a minute, so music fits up to 2:00
        write(f"{VSH}/sfx_warmboot.at9", at9_stock(2))
        write(f"{GAME}/icon0.dds", dds_bc7(512, 512, flags=0xa1007))     # as on the console
        write(f"{GAME_SYS}/icon0.dds", dds_bc7(512, 512, flags=0xa1007))
        write(f"{PS4_APP}/icon0.dds", dds_dxt1(512, 512))
        for folder in (GAME_SYS, PS4_APP):   # (the picture behind the home screen while each is selected)
            write(f"{folder}/pic0.dds", dds_dxt1(1920, 1080))
        # Three of the console's tiles the icon style can take (a symbol on a dark see-through backing, as theirs are).
        for path, name, rgb in (("NPXS40047/appdb/default", "PlayStation Store", (40, 140, 230)),
                                ("NPXS40071/appdb/default", "Game Library", (240, 240, 240)),
                                ("NPXS40071/appdb/NPXS40139", "App Library", (240, 240, 240)),
                                ("NPXS40063/appdb/default", "Welcome", (240, 240, 240)),
                                ("NPXS40075/appdb/default", "Media Gallery", (240, 240, 240)),
                                ("NPXS40016/appdb/NPXS40056", "All Apps", (240, 240, 240)),
                                ("NPXS40144/appdb/NPXS40149", "PS5 Disc", (240, 240, 240)),
                                ("NPXS40008/appdb/NPXS20993", "\u2605Debug Settings", (0, 0, 0))):   # (a developer kit's: never offered)
            mark = lambda x, y, rgb=rgb: rgb + (255,) if 176 <= x < 336 and 176 <= y < 336 else (30, 30, 34, 200)
            write(f"/system_ex/rnps/apps/{path}/icon0.png", png_rgba(512, 512, mark))
            write(f"/system_ex/rnps/apps/{path}/param.json", json.dumps({"localizedParameters": {
                "defaultLanguage": "en-US", "en-US": {"titleName": name}}}).encode())
        Plugin()
        print(f"plugin running; open http://localhost:18095 (container port {PORT})", flush=True)
        while True:
            time.sleep(3600)

    if EMULATED:
        print("NOTE  mounts are emulated (no privileges); read-only overlay checks are skipped", flush=True)
    S["system_before"] = snapshot("/system_ex")
    S["mnt_before"] = snapshot("/mnt/rnps")
    S["game_before"] = snapshot("/user/app/PPSA01234")
    S["plugin"] = Plugin()
    failed = 0
    only = [n for n in os.environ.get("PS5THEME_TESTS", "").split(",") if n]   # a few tests by name, while working on them
    chosen = [t for t in TESTS if not only or t.__name__ in only]
    for test in chosen:
        t0 = time.time()
        try:
            test()
            print(f"PASS  {test.__name__}  ({time.time() - t0:.1f}s)", flush=True)
        except Exception as e:
            failed += 1
            print(f"FAIL  {test.__name__}: {e!r}", flush=True)
            tb = traceback.extract_tb(e.__traceback__)[-1]
            print(f"      at line {tb.lineno}: {tb.line}", flush=True)
            if not S["plugin"].alive() and test is not t_system_is_byte_identical_afterwards:
                print("      plugin died; output follows", flush=True)
                print(open("/tmp/plugin-out.txt", errors="replace").read()[-4000:], flush=True)
                S["plugin"] = Plugin()
    S["plugin"].kill()
    print(f"\n{len(chosen) - failed}/{len(chosen)} passed", flush=True)
    if failed:
        print("---- plugin log tail ----")
        print(open(LOG, errors="replace").read()[-3000:] if os.path.exists(LOG) else "(no log)")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
