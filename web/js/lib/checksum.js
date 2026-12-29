"use strict";

/* ================================================================ change check for exported themes
   An export carries checksums.json: the SHA-256 of every other file in it. Import checks each file against it
   and refuses the whole theme if any was changed, removed or added. This catches damage and edits; someone who
   also rewrites checksums.json is caught only if the theme was signed: the author's signature over the list is kept
   in checksums.json itself, where managers before 2.18 pass over it (they would refuse a file of its own). The
   plugin signs and checks it (src/signing.c). The page runs over plain HTTP from the console, where browsers turn
   crypto.subtle off, hence SHA-256 in JavaScript. */

const CHECKSUMS = "checksums.json";

const SHA256_K = new Uint32Array([
  0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
  0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
  0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
  0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
  0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
  0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
  0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
  0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2]);

/* SHA-256 of `bytes` (a Uint8Array), as 64 hex digits. */
function sha256Hex(bytes) {
  const h = new Uint32Array([0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19]);
  const w = new Uint32Array(64);
  const block = (b, o) => {
    for (let i = 0; i < 16; i++) w[i] = b[o + 4 * i] << 24 | b[o + 4 * i + 1] << 16 | b[o + 4 * i + 2] << 8 | b[o + 4 * i + 3];
    for (let i = 16; i < 64; i++) {
      const a = w[i - 15], c = w[i - 2];
      const s0 = (a >>> 7 | a << 25) ^ (a >>> 18 | a << 14) ^ a >>> 3, s1 = (c >>> 17 | c << 15) ^ (c >>> 19 | c << 13) ^ c >>> 10;
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    let a = h[0], b2 = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7];
    for (let i = 0; i < 64; i++) {
      const t1 = k + ((e >>> 6 | e << 26) ^ (e >>> 11 | e << 21) ^ (e >>> 25 | e << 7)) + (e & f ^ ~e & g) + SHA256_K[i] + w[i] | 0;
      const t2 = ((a >>> 2 | a << 30) ^ (a >>> 13 | a << 19) ^ (a >>> 22 | a << 10)) + (a & b2 ^ a & c ^ b2 & c) | 0;
      k = g; g = f; f = e; e = d + t1 | 0; d = c; c = b2; b2 = a; a = t1 + t2 | 0;
    }
    h[0] += a; h[1] += b2; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += k;
  };
  const whole = bytes.length - bytes.length % 64;
  for (let o = 0; o < whole; o += 64) block(bytes, o);
  const tail = new Uint8Array(bytes.length % 64 < 56 ? 64 : 128);
  tail.set(bytes.subarray(whole));
  tail[bytes.length - whole] = 0x80;
  const bits = bytes.length * 8, end = tail.length;
  tail[end - 5] = bits / 2 ** 32 >>> 0 & 0xff; tail[end - 6] = bits / 2 ** 40 >>> 0 & 0xff; tail[end - 7] = bits / 2 ** 48 >>> 0 & 0xff;
  tail[end - 4] = bits >>> 24 & 0xff; tail[end - 3] = bits >>> 16 & 0xff; tail[end - 2] = bits >>> 8 & 0xff; tail[end - 1] = bits & 0xff;
  for (let o = 0; o < end; o += 64) block(tail, o);
  return Array.from(h, x => x.toString(16).padStart(8, "0")).join("");
}

/* The SHA-256 of each of `files` ([{path, data}]), as checksums.json lists them. */
function checksumList(files) {
  const list = {};
  for (const f of files) list[f.path] = { size: f.data.length, sha256: sha256Hex(f.data) };
  return list;
}
/* What a signature is over: the whole list, in one order however it was written. */
const listDigest = list => sha256Hex(new TextEncoder().encode(
  JSON.stringify(Object.keys(list).sort().map(p => [p, list[p].size, list[p].sha256]))));
/* checksums.json's bytes, with the author's signature ({name, key, sig}) if there is one. */
const exportChecksums = (list, signature = null) => new TextEncoder().encode(JSON.stringify(
  { format: "ps5-theme-export", v: 1, ...(signature ? { signature } : {}), files: list }, null, 1));
/* The signature in checksums.json with what it is over, for the plugin to check; null when unsigned. Only after
   checkExport: it doesn't look at the files. */
async function exportSignature(entries, prefix = "") {
  const m = JSON.parse(new TextDecoder().decode(await entries.find(e => e.path === prefix + CHECKSUMS).bytes()));
  if (m.signature === undefined) return null;
  const { name, key, sig } = m.signature || {};
  return { digest: listDigest(m.files), name: String(name), key: String(key), sig: String(sig) };
}

/* Checks `entries` ([{path, bytes()}], as readZip gives them) against their checksums.json, under `prefix` (where
   theme.ini is). "checked" when every file is as exported, "none" when there is no checksums.json (an export from
   before 2.03 or from another tool); throws, naming the first difference, otherwise. */
async function checkExport(entries, prefix = "") {
  const sums = entries.find(e => e.path === prefix + CHECKSUMS);
  if (!sums) return "none";
  let list;
  try {
    const m = JSON.parse(new TextDecoder().decode(await sums.bytes()));
    if (m.format !== "ps5-theme-export" || m.v !== 1 || !m.files || typeof m.files !== "object") throw new Error();
    list = m.files;
  } catch (e) { throw new Error("This theme's list of checksums is damaged, so it wasn't imported."); }
  const seen = new Set();
  for (const e of entries) {
    if (e === sums || !e.path.startsWith(prefix)) continue;
    const path = e.path.slice(prefix.length), want = list[path];
    if (!want) throw new Error(`${path} was added after the theme was exported, so it wasn't imported.`);
    const bytes = await e.bytes();
    if (bytes.length !== want.size || sha256Hex(bytes) !== want.sha256)
      throw new Error(`${path} was changed after the theme was exported, so it wasn't imported.`);
    seen.add(path);
  }
  const missing = Object.keys(list).find(p => !seen.has(p));
  if (missing) throw new Error(`${missing} is missing from this theme, so it wasn't imported.`);
  return "checked";
}
