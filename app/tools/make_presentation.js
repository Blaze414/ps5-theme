#!/usr/bin/env node
/* The app's icon, home-screen picture and music, made from code (nothing is drawn or recorded elsewhere), and its
   interface sounds, picked by the user (Kenney's, CC0, and a move by Universfield) and set to the console's levels.

     node tools/make_presentation.js [preview-dir]

   Writes assets/icon0.png (the app's 512 px icon), assets/pic0.dds (the picture behind the app's tile on the
   home screen and while it starts: 3840 x 2160 BC7, the format the kit checks), assets/snd0.at9 (a 20 s piece that loops while the tile is focused: 48 kHz
   stereo ATRAC9 at 192 kb/s, as loud as the kit's own) and the interface sounds in assets/sfx/glass (48 kHz
   16-bit stereo WAV, one per cue the app plays, named as the kit's sound bank reads them, from the files in
   assets/sfx; needs ffmpeg). With a preview
   directory, also a PNG and a WAV of them.

   The BC7 and ATRAC9 encoders are ps5-theme's own (web/js/lib/bc7.js, web/atrac9.js), read from this
   repository; the ATRAC9 encoder checks every file it writes by decoding it again. */
'use strict';

const fs = require('fs');
const path = require('path');
const vm = require('vm');
const { execFileSync } = require('child_process');
const zlib = require('zlib');

const here = path.join(__dirname, '..');
const plugin = path.resolve(here, '..');
vm.runInThisContext(fs.readFileSync(path.join(plugin, 'web/js/lib/bc7.js'), 'utf8')); // bc7Block, bc7DecodeMode6
const ATRAC9 = require(path.join(plugin, 'web/atrac9.js'));
const { template } = require(path.join(plugin, 'tests/host/at9_fixture.js'));
const previews = process.argv[2];

/* ---- the mark: the console's home row, its focused tile in a new look ----
   Drawn as the console's own apps draw theirs (measured from their icons, none copied): one flat white glyph,
   95% opaque, filled shapes for what matters and 15 px outlines for the rest, about 60% of the tile wide, on a
   graphite pane only 73% opaque, so the home screen shows through it like glass: darkest at its middle, lighter
   at the rim. Here the focused tile wears the focus ring and is filled half way (a new look coming in); two
   outlined tiles sit beside it. Units are the 512 px icon's, the focused tile's top left corner at 0. */

const W = 3840, H = 2160;
const rgb = hex => [hex >> 16 & 255, hex >> 8 & 255, hex & 255];
const PANE_MIDDLE = rgb(0x05060b), PANE_RIM = rgb(0x1a1c20), PANE_ALPHA = 187, WHITE = rgb(0xfefefe), WHITE_ALPHA = 242;
const TILE = 123, RING = 15, SMALL = 62, GAP = 15, STROKE = 14; // the ring: 8 clear, 7 thick
const MARK_W = RING + TILE + RING + 2 * (GAP + SMALL), MARK_H = TILE + 2 * RING; // 307 x 153

function roundedRect(u, v, x, y, w, h, r) { // signed distance: negative inside
  const qx = Math.abs(u - (x + w / 2)) - (w / 2 - r), qy = Math.abs(v - (y + h / 2)) - (h / 2 - r);
  return Math.hypot(Math.max(qx, 0), Math.max(qy, 0)) + Math.min(Math.max(qx, qy), 0) - r;
}
const cover = d => Math.min(1, Math.max(0, 0.5 - d)); // d in output pixels: smooth edges
const outline = (d, width) => cover(d) - cover(d + width); // a band just inside the edge

// The pane and the mark, w x h, the mark centred on (cx, cy) at s output pixels a unit. glass: the icon's
// see-through pane; otherwise the pane is solid (the full-screen picture).
function paint(w, h, cx, cy, s, glass) {
  const px = new Uint8Array(w * h * 4), ox = cx - (MARK_W / 2 - RING) * s, oy = cy - (MARK_H / 2 - RING) * s;
  let seed = 7;
  const noise = () => ((seed = (seed * 1103515245 + 12345) >>> 0) >>> 16) / 65536 - 0.5;
  for (let y = 0; y < h; y++) {
    for (let x = 0; x < w; x++) {
      // The pane: darkest a little up and right of the middle, lighter toward the rim; the noise stops banding.
      const t = Math.min(1, Math.hypot(x - 0.58 * w, y - 0.48 * h) / (0.74 * Math.max(w, h))) ** 1.6;
      const u = (x + 0.5 - ox) / s, v = (y + 0.5 - oy) / s;
      const tile = roundedRect(u, v, 0, 0, TILE, TILE, 22) * s;
      const half = cover((u + v - TILE) / Math.SQRT2 * s); // the upper left half of the focused tile
      const white = Math.max(
        outline(roundedRect(u, v, -RING, -RING, TILE + 2 * RING, TILE + 2 * RING, 22 + RING) * s, 7 * s),
        outline(tile, STROKE * s), cover(tile) * half,
        outline(roundedRect(u, v, TILE + RING + GAP, 0, SMALL, SMALL, 12) * s, STROKE * s),
        outline(roundedRect(u, v, TILE + RING + 2 * GAP + SMALL, 0, SMALL, SMALL, 12) * s, STROKE * s));
      const pane = PANE_MIDDLE.map((m, k) => m + (PANE_RIM[k] - m) * t + noise());
      const o = (y * w + x) * 4, g = WHITE_ALPHA * white; // the glyph's own alpha here, 0-255
      // Glyph over pane (straight alpha); the solid picture has a pane of 255.
      const p = (glass ? PANE_ALPHA : 255) * (1 - g / 255), a = g + p;
      for (let k = 0; k < 3; k++) px[o + k] = Math.round((WHITE[k] * g + pane[k] * p) / a);
      px[o + 3] = Math.round(a);
    }
  }
  return px;
}
// The home screen's picture: the mark 4.5 times the icon's, on the right (the home screen writes on the left).
const picture = () => paint(W, H, 2868, 1180, 4.5, false);

// An 8-bit RGBA PNG, as the console's own app icons are.
function png(px, w, h) {
  const raw = Buffer.alloc((w * 4 + 1) * h);
  for (let y = 0; y < h; y++) Buffer.from(px.buffer, px.byteOffset + y * w * 4, w * 4).copy(raw, y * (w * 4 + 1) + 1);
  const chunk = (type, data) => {
    const b = Buffer.alloc(12 + data.length);
    b.writeUInt32BE(data.length, 0); b.write(type, 4); data.copy(b, 8);
    b.writeUInt32BE(zlib.crc32(b.subarray(4, 8 + data.length)), 8 + data.length);
    return b;
  };
  const head = Buffer.alloc(13);
  head.writeUInt32BE(w, 0); head.writeUInt32BE(h, 4); head[8] = 8; head[9] = 6;
  return Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk('IHDR', head),
    chunk('IDAT', zlib.deflateSync(raw, { level: 9 })), chunk('IEND', Buffer.alloc(0))]);
}

// BC7 in a DX10 DDS: one 2D texture, no mipmaps, blocks in rows (what the kit's validate-assets.sh accepts).
function dds(px) {
  const header = Buffer.alloc(148);
  header.write('DDS ', 0);
  header.writeUInt32LE(124, 4);
  header.writeUInt32LE(0x1 | 0x2 | 0x4 | 0x1000 | 0x20000 | 0x80000, 8); // caps, height, width, pixel format, mips, linear size
  header.writeUInt32LE(H, 12);
  header.writeUInt32LE(W, 16);
  header.writeUInt32LE(W / 4 * (H / 4) * 16, 20);
  header.writeUInt32LE(1, 24); // depth, as texconv writes it
  header.writeUInt32LE(1, 28);
  header.writeUInt32LE(32, 76);
  header.writeUInt32LE(0x4, 80); // four-character code
  header.write('DX10', 84);
  header.writeUInt32LE(0x1000, 108); // a texture
  header.writeUInt32LE(98, 128); // BC7_UNORM
  header.writeUInt32LE(3, 132); // 2D
  header.writeUInt32LE(1, 140);
  header.writeUInt32LE(1, 144); // straight alpha, as texconv writes it
  const data = new Uint8Array(W / 4 * (H / 4) * 16), block = new Uint8Array(64), back = new Uint8Array(64);
  let err = 0;
  for (let by = 0, o = 0; by < H / 4; by++) {
    for (let bx = 0; bx < W / 4; bx++, o += 16) {
      for (let y = 0; y < 4; y++) block.set(px.subarray(((by * 4 + y) * W + bx * 4) * 4, ((by * 4 + y) * W + bx * 4 + 4) * 4), y * 16);
      bc7Block(block, data, o);
      bc7DecodeMode6(data, o, back);
      for (let i = 0; i < 64; i++) if (i % 4 !== 3) err += (block[i] - back[i]) ** 2;
    }
  }
  const psnr = 10 * Math.log10(255 * 255 / (err / (W * H * 3)));
  if (!(psnr > 40)) throw new Error(`the picture lost too much in BC7 (PSNR ${psnr.toFixed(1)} dB)`);
  return { bytes: Buffer.concat([header, data]), psnr };
}

/* ---- the sound: soft tones in a quiet room, on the notes of F major ----
   The interface sounds follow the PS4 look's (measured on the console, never copied): plain tones with
   at most a soft second harmonic, no noise and nothing above 4 kHz; a move swells to its peak in about
   60 ms and is gone in a third of a second, confirm and cancel are small chords that swell for 80 to
   160 ms and hold, and the room, not detuning, widens their tails. Their notes are their own (F major
   pentatonic, where the PS4's are C major pentatonic). */

const RATE = 48000, LOOP = 20; // the tile's piece loops every 20 s
const hz = name => {
  const m = /^([A-G])(#?)(\d)$/.exec(name);
  const semis = { C: -9, D: -7, E: -5, F: -4, G: -2, A: 0, B: 2 }[m[1]] + (m[2] ? 1 : 0) + 12 * (m[3] - 4);
  return 440 * 2 ** (semis / 12);
};

// Up along half a cosine (no click), level for a while, then dying away.
const envelope = (t, rise, hold, decay) =>
  t < rise ? 0.5 - 0.5 * Math.cos(Math.PI * t / rise) : t < rise + hold ? 1 : Math.exp(-(t - rise - hold) / decay);

// A small room (Freeverb's comb and all-pass lengths at 48 kHz), the right side a little apart from the left.
function reverb(input, spread, feedback = 0.86) {
  const combs = [1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617].map(n => ({ b: new Float32Array(Math.round((n + spread) * RATE / 44100)), i: 0, low: 0 }));
  const passes = [556, 441, 341, 225].map(n => ({ b: new Float32Array(Math.round((n + spread) * RATE / 44100)), i: 0 }));
  const out = new Float32Array(input.length);
  for (let t = 0; t < input.length; t++) {
    let s = 0;
    for (const c of combs) {
      const y = c.b[c.i];
      c.low = y * 0.6 + c.low * 0.4;
      c.b[c.i] = input[t] * 0.015 + c.low * feedback;
      c.i = (c.i + 1) % c.b.length;
      s += y;
    }
    for (const p of passes) {
      const y = p.b[p.i];
      p.b[p.i] = s + y * 0.5;
      p.i = (p.i + 1) % p.b.length;
      s = y - s;
    }
    out[t] = s;
  }
  return out;
}

/* ---- the tile's piece: a slow bed, no tune, no beat ---- */

// Two chords that share G and E, ten seconds each, and a few far-off notes from whichever is sounding.
const VOICINGS = [['F2', 'C4 G4 A4 E5'], ['D2', 'A3 E4 G4 C5']]; // F major 9, then D minor 11
const FELT = [['A5', 1.3], ['E5', 4.4], ['C6', 7.9], ['G5', 11.6], ['E5', 14.2], ['A5', 17.7]];
// Every frequency is rounded to whole cycles of the loop, so each tone ends exactly where it began.
const looped = f => Math.round(f * LOOP) / LOOP;

function bed() {
  // Two passes in a row, keeping the second: it starts with the first one's echoes, so its end runs into its
  // start with no seam when it loops.
  const n = Math.round(2 * LOOP * RATE), dry = [new Float32Array(n), new Float32Array(n)], wet = [new Float32Array(n), new Float32Array(n)];
  const chords = VOICINGS.map(([low, notes]) => ({
    low: looped(hz(low)),
    // each note twice, a tenth of a hertz either side (one voice on each side), with two soft overtones
    notes: notes.split(' ').map(hz).map(f => [looped(f - 0.1), looped(f + 0.1)]),
  }));
  const k = Math.tanh(2.5);
  for (let i = 0; i < n; i++) {
    const t = i / RATE, w = 2 * Math.PI * t;
    // The first chord's share: level near 0 s, gone near 10 s, a few seconds' blend between.
    const a = 0.5 + 0.5 * Math.tanh(2.5 * Math.cos(w / LOOP)) / k;
    chords.forEach((c, v) => {
      const g = v ? 1 - a : a;
      const low = 0.05 * g * (Math.sin(w * c.low) + 0.2 * Math.sin(2 * w * c.low));
      dry[0][i] += low; dry[1][i] += low;
      for (const [f0, f1] of c.notes)
        for (const [s, f] of [[0, f0], [1, f1]])
          dry[s][i] += 0.02 * g * (Math.sin(w * f) + 0.22 * Math.sin(2 * w * f) + 0.09 * Math.sin(3 * w * f));
    });
  }
  for (let pass = 0; pass < 2; pass++)
    FELT.forEach(([note, at], j) => {
      const f = hz(note), pan = j % 2 ? 0.35 : -0.35, start = Math.round((pass * LOOP + at) * RATE);
      for (let i = start; i < Math.min(n, start + 6 * RATE); i++) {
        const t = (i - start) / RATE, v = 0.03 * (envelope(t, 0.008, 0, 1.4) * Math.sin(2 * Math.PI * f * t) +
          0.15 * envelope(t, 0.006, 0, 0.3) * Math.sin(4 * Math.PI * f * t));
        wet[0][i] += v * (1 - pan); wet[1][i] += v * (1 + pan);
      }
    });
  const room = [0, 1].map(s => reverb(wet[s].map((v, i) => v + dry[s][i] * 0.3), s ? 23 : 0));
  const from = Math.round(LOOP * RATE), length = n - from;
  return [0, 1].map(s => Float32Array.from({ length }, (_, i) => dry[s][from + i] + 0.4 * wet[s][from + i] + 0.5 * room[s][from + i]));
}

/* ---- the interface sounds ---- */

// Each cue: a file in assets/sfx, picked by the user (Kenney's Interface Sounds, CC0, kenney.nl, with the
// pack's licence in assets/sfx/kenney; the move is Universfield's "UI Interface 03", the user's own file),
// at most so many seconds of it, set to what the console plays under the PS4 look (the RMS of each
// sound, measured above 80 Hz: move -34.3 dB, confirm -32.8, cancel -35.0, and its default page change -44.0,
// switch -38.0, error -44.1, notice -34.9), raised by the 5.8 dB the 1.7 set was (the app plays them at 0.49).
const LIFT = 5.8;
const CUES = {
  focus: ['universfield-ui-interface-03-277552.mp3', -34.3 + LIFT, 0.48], // its two notes, not the echoes after
  tab: ['kenney/maximize_009.ogg', -44.0 + LIFT],
  select: ['kenney/confirmation_001.ogg', -32.8 + LIFT],
  back: ['kenney/question_002.ogg', -35.0 + LIFT],
  toggle: ['kenney/toggle_002.ogg', -38.0 + LIFT],
  error: ['kenney/error_004.ogg', -44.1 + LIFT],
  notify: ['kenney/confirmation_004.ogg', -34.9 + LIFT],
};
// A sound's level: the RMS of its mono mix over the 10 ms windows within 40 dB of its loudest.
function level(chans) {
  const w = RATE / 100, power = [];
  for (let i = 0; i + w <= chans[0].length; i += w) {
    let s = 0;
    for (let j = i; j < i + w; j++) s += ((chans[0][j] + chans[1][j]) / 2) ** 2;
    power.push(s / w);
  }
  const top = Math.max(...power), on = power.filter(p => p > top * 1e-4);
  return 10 * Math.log10(on.reduce((a, p) => a + p, 0) / on.length);
}
// Decoded by ffmpeg to 48 kHz stereo, from its first sound (a file may start silent, which would make the press
// feel late), at most keep seconds with the last 0.1 s fading out, then set to its level.
function cue([file, target, keep]) {
  const raw = execFileSync('ffmpeg', ['-v', 'error', '-i', path.join(here, 'assets/sfx', file),
    '-f', 'f32le', '-ac', '2', '-ar', String(RATE), '-'], { maxBuffer: 64 << 20 });
  const all = [0, 1].map(s => Float32Array.from({ length: raw.length / 8 }, (_, i) => raw.readFloatLE(8 * i + 4 * s)));
  const peak = Math.max(...all.map(c => c.reduce((m, v) => Math.max(m, Math.abs(v)), 0)));
  const from = Math.min(...all.map(c => c.findIndex(v => Math.abs(v) > peak / 1000)));
  const chans = all.map(c => c.slice(from, keep ? from + Math.round(keep * RATE) : c.length));
  const fade = Math.round(0.1 * RATE), n = chans[0].length;
  if (keep) for (const c of chans) for (let i = 0; i < fade; i++) c[n - 1 - i] *= i / fade;
  const g = 10 ** ((target - level(chans)) / 20);
  return chans.map(c => c.map(v => v * g));
}

// As loud as the kit's own jingle (the RMS of its stereo downmix, measured with ATRAC9.downmixRms; the kit's
// param.json gives it as -28 LUFS), with a soft limit just below full scale.
const KIT_RMS = 0.0292;
function loudness(chans, target) {
  let sum = 0, n = 0;
  for (const c of chans) for (const v of c) { sum += v * v; n++; }
  const g = target / Math.sqrt(sum / n), knee = 0.89;
  return chans.map(c => c.map(v => {
    v *= g;
    const a = Math.abs(v);
    return a <= knee ? v : Math.sign(v) * (knee + (1 - knee) * Math.tanh((a - knee) / (1 - knee)));
  }));
}

// The kit's format: 48 kHz stereo, 128-byte frames, four to a superframe (192 kb/s), looping.
function stockLayout() {
  const t = template(2);
  t.writeUInt32LE(24000, 28); // bytes a second
  t.writeUInt16LE(512, 32); // a superframe
  Buffer.from([0xfe, 0x74, 0x0f, 0xf0]).copy(t, 64);
  return t;
}

function wav(chans) {
  const n = chans[0].length, out = Buffer.alloc(44 + n * 4);
  out.write('RIFF', 0); out.writeUInt32LE(36 + n * 4, 4); out.write('WAVEfmt ', 8);
  out.writeUInt32LE(16, 16); out.writeUInt16LE(1, 20); out.writeUInt16LE(2, 22); out.writeUInt32LE(RATE, 24);
  out.writeUInt32LE(RATE * 4, 28); out.writeUInt16LE(4, 32); out.writeUInt16LE(16, 34); out.write('data', 36); out.writeUInt32LE(n * 4, 40);
  for (let i = 0; i < n; i++) for (let s = 0; s < 2; s++) out.writeInt16LE(Math.max(-32768, Math.min(32767, Math.round(chans[s][i] * 32767))), 44 + i * 4 + s * 2);
  return out;
}

(async () => {
  fs.writeFileSync(path.join(here, 'assets/icon0.png'), png(paint(512, 512, 256, 256, 1, true), 512, 512));
  console.log('icon0.png: 512 x 512');
  const px = picture();
  const pic = dds(px);
  fs.writeFileSync(path.join(here, 'assets/pic0.dds'), pic.bytes);
  console.log(`pic0.dds: ${pic.bytes.length} bytes, BC7 PSNR ${pic.psnr.toFixed(1)} dB`);

  const music = loudness(bed(), KIT_RMS);
  const res = await ATRAC9.encode(stockLayout(), music[0], music[1]);
  if (res.bytes.length > 2 * 1024 * 1024) throw new Error('the piece is over the 2 MiB the system allows');
  fs.writeFileSync(path.join(here, 'assets/snd0.at9'), res.bytes);
  console.log(`snd0.at9: ${res.bytes.length} bytes, ${(res.samples / RATE).toFixed(1)} s, loop ${JSON.stringify(res.loop)}, decode check SNR ${res.snr.toFixed(1)} dB`);

  const sfx = path.join(here, 'assets/sfx/glass');
  fs.mkdirSync(sfx, { recursive: true });
  const made = {};
  for (const name of Object.keys(CUES)) {
    const sound = made[name] = cue(CUES[name]);
    const peak = sound.reduce((m, c) => c.reduce((p, v) => Math.max(p, Math.abs(v)), m), 0);
    if (peak > 0.5) throw new Error(`${name} is too loud for an interface sound`);
    fs.writeFileSync(path.join(sfx, `${name}_01.wav`), wav(sound));
    console.log(`sfx/glass/${name}_01.wav: ${(sound[0].length / RATE * 1000).toFixed(0)} ms, peak ${(20 * Math.log10(peak)).toFixed(1)} dBFS`);
  }

  if (previews) {
    // Every sound once, 0.8 s apart, the bump at a row's end (the move a fourth down (0.75 pitch) at 0.6 gain, as screen.cpp plays
    // it), then focus moving as a held direction repeats it (every 110 ms).
    const bump = made.focus.map(c => Float32Array.from({ length: Math.floor((c.length - 1) / 0.75) }, (_, i) => {
      const x = i * 0.75, j = Math.floor(x);
      return 0.6 * (c[j] + (c[j + 1] - c[j]) * (x - j));
    }));
    const names = [...Object.keys(CUES), 'bump'], sheet = [...Object.values(made), bump, ...Array(8).fill(made.focus)];
    const total = Math.round((names.length * 0.8 + 8 * 0.11 + 1.8) * RATE), all = [new Float32Array(total), new Float32Array(total)];
    let at = 0;
    sheet.forEach((c, k) => {
      for (let s = 0; s < 2; s++) for (let i = 0; i < c[s].length && at + i < total; i++) all[s][at + i] += c[s][i];
      at += Math.round((k < names.length ? 0.8 : 0.11) * RATE);
    });
    fs.writeFileSync(path.join(previews, 'sounds.wav'), wav(all));
    fs.writeFileSync(path.join(previews, 'jingle.wav'), wav([0, 1].map(s => Float32Array.from({ length: 3 * music[0].length }, (_, i) => music[s][i % music[0].length]))));
    fs.writeFileSync(path.join(previews, 'picture.rgba'), px);
    console.log(`previews in ${previews}: jingle.wav (three loops), sounds.wav, picture.rgba (${W} x ${H})`);
  }
})().catch(e => { console.error(e.message); process.exit(1); });
