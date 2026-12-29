"use strict";

/* ---- Animated PNGs

   Some of the console's interface pictures move: a PNG whose first frame is its ordinary picture, with a header for
   each frame (fcTL: its place, size and time) and the later frames' image data (fdAT). Runs in the tests too (no DOM). */

/* An animated PNG's frames: [{ w, h, x, y, ms, dispose, blend, header, data }] (data: the pieces of its image data),
   or null for a still or damaged one. */
function pngFrames(d) {
  const chunks = pngChunks(d), out = [];
  if (!chunks || !chunks.some(c => c.type === "acTL")) return null;
  for (const c of chunks) {
    const dv = new DataView(c.data.buffer, c.data.byteOffset, c.data.length);
    if (c.type === "fcTL") {
      if (c.data.length !== 26) return null;
      out.push({ w: dv.getUint32(4), h: dv.getUint32(8), x: dv.getUint32(12), y: dv.getUint32(16),
                 ms: 1000 * dv.getUint16(20) / (dv.getUint16(22) || 100), dispose: c.data[24], blend: c.data[25], header: c.data, data: [] });
    } else if (c.type === "IDAT" && out.length) out[out.length - 1].data.push(c.data);
    else if (c.type === "fdAT") {
      if (!out.length || c.data.length < 4) return null;
      out[out.length - 1].data.push(c.data.subarray(4));
    }
  }
  return out.length && out.every(f => f.data.length && f.w && f.h) ? out : null;
}

/* One frame as a PNG of its own, for the browser to open. */
function framePng(d, frame) {
  const chunks = pngChunks(d), head = chunks[0].data.slice(), dv = new DataView(head.buffer);
  dv.setUint32(0, frame.w);
  dv.setUint32(4, frame.h);
  const keep = chunks.filter(c => ["PLTE", "tRNS", "gAMA", "sRGB"].includes(c.type)).map(c => d.subarray(c.start, c.end));
  return joinBytes([d.subarray(0, 8), pngChunk("IHDR", head), ...keep, pngChunk("IDAT", joinBytes(frame.data)), pngChunk("IEND", new Uint8Array(0))]);
}

/* Frames of RGBA pixels as an animated PNG that matches the console's `f` (pngFormat) in everything but them: as many
   frames, each as long, looping as often. Every frame is the whole picture, replacing the one before it. */
async function encodeMoving(frames, f, deflate) {
  const parts = [f.stock.subarray(0, 8)];
  let seq = 0, k = -1, done = false;   /* the frame being written; whether its data is */
  for (const c of f.chunks) {
    if (c.type === "fcTL") {
      const head = new Uint8Array(26), dv = new DataView(head.buffer);
      dv.setUint32(0, seq++);
      dv.setUint32(4, f.w);
      dv.setUint32(8, f.h);
      head.set(c.data.subarray(20, 24), 20);
      parts.push(pngChunk("fcTL", head));
      k++;
      done = false;
    } else if (c.type === "IDAT" || c.type === "fdAT") {
      if (done) continue;
      done = true;
      const z = await pngImageData(frames[k], f, deflate);
      if (c.type === "IDAT") { parts.push(...idatChunks(z, f)); continue; }
      const data = new Uint8Array(4 + z.length);
      new DataView(data.buffer).setUint32(0, seq++);
      data.set(z, 4);
      parts.push(pngChunk("fdAT", data));
    } else parts.push(f.stock.subarray(c.start, c.end));
  }
  return joinBytes(parts);
}

/* Which frame of an animation (`ms`: each frame's time) shows at `phase` of the way through (0 to 1). */
function frameAt(ms, phase) {
  let t = phase * ms.reduce((a, b) => a + b, 0);
  for (let i = 0; i < ms.length; i++) { if (t < ms[i]) return i; t -= ms[i]; }
  return ms.length - 1;
}
