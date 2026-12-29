"""Files for the unit tests of the format checks: /tmp/media/<kind>/ok-* pass the check, no-* must be refused, and the
rest is what they are compared with.   media.py KIND..."""
import os, random, struct, subprocess, sys, zlib
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "host"))
import font_fixture as ff
import media_fixture as mf
import rco_fixture as rf

r = random.Random(3)
where = ""


def put(name, data):
    with open(os.path.join(where, name), "wb") as f:
        f.write(data)


def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))


SIG = b"\x89PNG\r\n\x1a\n"


def rowbytes(w, bits):
    return (w * bits + 7) // 8


def png(w=9, h=7, type=6, depth=8, lace=0, filt=lambda y: 0, before=(), after=(), split=0, level=6, raw=None, z=None, size=None, ihdr=None, plte=None, end=b"", sel=None):
    ch = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}.get(type, 1)
    passes = [(0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4), (1, 0, 2, 2), (0, 1, 1, 2)] if lace else [(0, 0, 1, 1)]
    if raw is None:
        raw = b""
        for x0, y0, dx, dy in passes:
            pw, ph = len(range(x0, w, dx)), len(range(y0, h, dy))
            if pw and ph:
                for y in range(ph):
                    raw += bytes([filt(y)]) + (bytes(rowbytes(pw, ch * depth)) if type == 3 else r.randbytes(rowbytes(pw, ch * depth)))
    z = zlib.compress(raw, level) if z is None else z
    parts = [z] if not split else [z[i:i + split] for i in range(0, len(z), split)]
    out = SIG + chunk(b"IHDR", ihdr or struct.pack(">IIBBBBB", w, h, depth, type, 0, 0, lace))
    for k, d in before: out += chunk(k, d)
    if type == 3 and plte != b"": out += chunk(b"PLTE", plte or bytes(3 * min(1 << depth, 256)))
    if sel: out += chunk(*sel)
    out += b"".join(chunk(b"IDAT", p) for p in parts)
    for k, d in after: out += chunk(k, d)
    return out + chunk(b"IEND", b"") + end


def pngs():
    for t, depths in ((0, (1, 2, 4, 8, 16)), (2, (8, 16)), (3, (1, 2, 4, 8)), (4, (8, 16)), (6, (8, 16))):
        for d in depths:
            for lace in (0, 1):
                put(f"ok-{t}-{d}-{lace}.png", png(type=t, depth=d, lace=lace))
                put(f"ok-1x1-{t}-{d}-{lace}.png", png(1, 1, type=t, depth=d, lace=lace))
    for f in range(5):
        put(f"ok-filter{f}.png", png(filt=lambda y: f)); put(f"ok-palette-filter{f}.png", png(type=3, filt=lambda y: f))
        put(f"ok-rgb-filter{f}.png", png(type=2, filt=lambda y: f))
    put("ok-split.png", png(split=7)); put("ok-stored.png", png(level=0)); put("ok-after-the-end.png", png(end=b"junk"))
    put("ok-text.png", png(before=[(b"tEXt", b"a\0b")], after=[(b"tIME", bytes(7))]))
    put("ok-trns0.png", png(type=0, sel=(b"tRNS", b"\0\1"))); put("ok-trns2.png", png(type=2, sel=(b"tRNS", bytes(6)))); put("ok-trns3.png", png(type=3, sel=(b"tRNS", bytes(4))))
    put("ok-moving.png", mf.apng()); put("ok-moving-one.png", mf.apng(frames=1))
    bad = lambda **k: png(ihdr=struct.pack(">IIBBBBB", *[k.get(n, v) for n, v in (("w", 9), ("h", 7), ("d", 8), ("t", 6), ("c", 0), ("f", 0), ("l", 0))]))
    for n, k in (("w0", {"w": 0}), ("h0", {"h": 0}), ("huge", {"w": 0xffffffff, "h": 0xffffffff}), ("large", {"w": 20000, "h": 20000}), ("wide", {"w": 1 << 26, "h": 1}), ("d0", {"d": 0}), ("d3", {"d": 3}), ("t1", {"t": 1}), ("t5", {"t": 5}), ("t7", {"t": 7}),
                 ("comp", {"c": 1}), ("filt", {"f": 1}), ("lace2", {"l": 2}), ("w+1", {"w": 10}), ("h+1", {"h": 8}), ("w-1", {"w": 8})):
        put(f"no-{n}.png", bad(**k))
    put("no-filter5.png", png(filt=lambda y: 5)); put("no-lace-filter5.png", png(lace=1, filt=lambda y: 5))
    whole = zlib.compress(bytes((9 * 4 + 1) * 7))
    put("no-adler.png", png(z=whole[:-1] + bytes([whole[-1] ^ 1]))); put("no-z-cut.png", png(z=whole[:-6])); put("no-z-more.png", png(z=whole + b"\0")); put("no-z-head.png", png(z=b"\x78\x9d" + whole[2:]))
    put("no-z-dict.png", png(z=b"\x78\xbb" + whole[2:])); put("no-z-empty.png", png(z=b"")); put("no-z-method.png", png(z=b"\x77\x9e" + whole[2:])); put("no-z-window.png", png(z=b"\x88\x1c" + whole[2:]))
    put("no-two-runs.png", SIG + chunk(b"IHDR", struct.pack(">IIBBBBB", 9, 7, 8, 6, 0, 0, 0)) + chunk(b"IDAT", whole[:9]) + chunk(b"tEXt", b"a\0b") + chunk(b"IDAT", whole[9:]) + chunk(b"IEND", b""))
    put("no-critical.png", png(before=[(b"ABCD", b"")])); put("no-plte-twice.png", png(type=3, before=[(b"PLTE", bytes(3))])); put("no-plte-late.png", png(type=2, after=[(b"PLTE", bytes(3))])); put("no-plte-grey.png", png(type=0, before=[(b"PLTE", bytes(3))]))
    put("no-plte-odd.png", png(type=3, plte=bytes(4))); put("no-plte-none.png", png(type=3, plte=b"")); put("no-plte-long.png", png(type=3, plte=bytes(771)))
    put("no-palette.png", png(type=3, plte=bytes(6), raw=(b"\0" + b"\2" * 9) * 7)); put("no-palette-filter.png", png(type=3, plte=bytes(6), raw=(b"\1" + b"\1" * 9) * 7))
    put("no-trns-alpha.png", png(sel=(b"tRNS", bytes(2)))); put("no-trns-long.png", png(type=3, depth=1, sel=(b"tRNS", bytes(3)))); put("no-trns-late.png", png(type=0, after=[(b"tRNS", bytes(2))]))
    put("no-idat.png", SIG + chunk(b"IHDR", struct.pack(">IIBBBBB", 9, 7, 8, 6, 0, 0, 0)) + chunk(b"IEND", b"")); put("no-ihdr.png", SIG + chunk(b"IDAT", whole) + chunk(b"IEND", b"")); put("no-ihdr-long.png", png(ihdr=bytes(14)))
    for n, k in (("said", {"said": 4}), ("many", {"said": 601}), ("first", {"first": 1}), ("size", {"size": (25, 16)}), ("cut", {"cut": 1})): put(f"no-moving-{n}.png", mf.apng(**k))
    put("no-empty.png", b""); put("no-sig.png", SIG); put("no-text.png", b"hello"); put("no-iend.png", png()[:-12])


def deflate(data, level=6, strategy=0, bits=-15):
    c = zlib.compressobj(level, zlib.DEFLATED, bits, 9, strategy)
    return c.compress(data) + c.flush()


def inflates():
    text = b" ".join(r.choice([b"alpha", b"beta", b"gamma", b"delta", b"x"]) for _ in range(9000))
    for n, d in (("empty", b""), ("one", b"a"), ("zeros", bytes(70000)), ("text", text), ("random", r.randbytes(70000)), ("258", b"ab" * 129), ("far", r.randbytes(300) + bytes(32000) + b"end" + r.randbytes(300))):
        for lvl in (0, 1, 6, 9): put(f"ok-{n}-{lvl}.z", deflate(d, lvl)); put(f"ok-{n}-{lvl}.raw", d)
        put(f"ok-{n}-fixed.z", deflate(d, 9, zlib.Z_FIXED)); put(f"ok-{n}-fixed.raw", d)
        put(f"ok-{n}-huff.z", deflate(d, 9, zlib.Z_HUFFMAN_ONLY)); put(f"ok-{n}-huff.raw", d)
    put("no-type3.z", b"\7"); put("no-empty.z", b""); put("no-stored-len.z", b"\1\3\0\0\0abc"); put("no-stored-cut.z", b"\1\5\0\xfa\xffabc"); put("no-far.z", b"\x4b\x04\x42\0"); put("no-dyn.z", b"\5" + b"\xff" * 40); put("no-dyn0.z", b"\5" + bytes(40)); put("no-dyn-cut.z", deflate(text)[:20])


def jpegs():
    for w, h in ((1, 1), (8, 8), (9, 17), (96, 54), (640, 3)):
        put(f"ok-{w}x{h}.jpg", mf.jpeg_header(w, h)); put(f"ok-{w}x{h}-3.jpg", mf.jpeg_header(w, h, comps=3)); put(f"ok-{w}x{h}-p.jpg", mf.jpeg_progressive(w, h)); put(f"ok-{w}x{h}-p1.jpg", mf.jpeg_progressive(w, h, scans=1))
    put("ok-ext.jpg", mf.jpeg_header(9, 9, sof=0xc1)); put("ok-fill.jpg", mf.jpeg_header(9, 9).replace(b"\xff\xdb", b"\xff\xff\xff\xdb", 1))
    for n, k in [(f"no-{d}", {"drop": (d,)}) for d in ("dqt", "sof", "dc", "ac", "sos")] + [("w0", {"w": 0}), ("h0", {"h": 0}), ("quant", {"quant": 2}), ("sof3", {"sof": 0xc3}), ("sof9", {"sof": 0xc9}), ("scan", {"scan": b""}), ("scan1", {"scan": b"\0"}), ("end", {"end": b""}), ("comps0", {"comps": 0}), ("comps5", {"comps": 5}), ("codes", {"code": 3})]:
        k = {"w": 96, "h": 54, **k}
        put(f"no-{n}.jpg", mf.jpeg_header(k.pop("w"), k.pop("h"), **k))
    whole = mf.jpeg_header(96, 54)
    put("no-marker.jpg", whole.replace(b"\xff\xda", b"\xff\x00", 1)); put("no-len.jpg", whole.replace(b"\xff\xdb\0\x43", b"\xff\xdb\0\1", 1)); put("no-lenmax.jpg", whole.replace(b"\xff\xdb\0\x43", b"\xff\xdb\xff\xff", 1)); put("no-soi.jpg", whole[2:]); put("no-two.jpg", b"\xff\xd8\xff\xd9")
    put("no-twice.jpg", whole[:2] + mf.jpeg_part(0xc0, struct.pack(">BHHB", 8, 54, 96, 1) + b"\1\x11\0") + whole[2:])


def webps():
    lossless = lambda w, h, v=0: struct.pack("<I", (w - 1) | (h - 1) << 14 | v << 29)
    riff = lambda *c: b"RIFF" + struct.pack("<I", 4 + sum(map(len, c))) + b"WEBP" + b"".join(c)
    part = lambda k, d: k + struct.pack("<I", len(d)) + d + bytes(len(d) & 1)
    vp8 = b"\x10\x02\x00\x9d\x01\x2a" + struct.pack("<HH", 64, 32) + bytes(16)
    x = part(b"VP8X", bytes(4) + bytes([63, 0, 0, 31, 0, 0]))
    put("ok-lossy.webp", mf.webp_header(64, 64)); put("ok-lossless.webp", riff(part(b"VP8L", b"\x2f" + lossless(16, 8) + bytes(9)))); put("ok-ext.webp", riff(x, part(b"ICCP", b"abc"), part(b"VP8 ", vp8)))
    put("ok-odd.webp", riff(part(b"VP8 ", vp8)) + b"\0")
    put("no-anim.webp", riff(x, part(b"ANIM", bytes(6)), part(b"VP8 ", vp8))); put("no-two.webp", riff(x, part(b"VP8 ", vp8), part(b"VP8 ", vp8))); put("no-none.webp", riff(x, part(b"ICCP", bytes(20)))); put("no-size.webp", riff(part(b"VP8X", bytes(4) + bytes([9, 0, 0, 9, 0, 0])), part(b"VP8 ", vp8)))
    put("no-more.webp", riff(part(b"VP8 ", vp8)) + b"abc"); put("no-version.webp", riff(part(b"VP8L", b"\x2f" + lossless(16, 8, 1) + bytes(9)))); put("no-inter.webp", riff(part(b"VP8 ", b"\x11" + vp8[1:]))); put("no-part.webp", riff(part(b"VP8 ", b"\xf0\xff\xff" + vp8[3:]))); put("no-tiny.webp", riff(x, part(b"VP8 ", b"")))
    put("no-short-riff.webp", b"RIFF\0\0\0\0WEBP" + part(b"VP8 ", vp8)); put("no-long.webp", b"RIFF\xff\xff\xff\xffWEBP" + part(b"VP8 ", vp8)); put("no-chunk.webp", riff(x, b"ABCD\xff\xff\xff\xff" + bytes(8))); put("no-tail.webp", riff(x, part(b"VP8 ", vp8), b"ABC"))


def videos():
    b, u32 = mf.box, lambda *v: struct.pack(f">{len(v)}I", *v)
    for c in (b"avc1", b"avc3", b"hvc1", b"hev1"): put(f"ok-{c.decode()}.mp4", mf.mp4(codec=c))
    put("ok-one.mp4", mf.mp4(samples=1)); put("ok-stss.mp4", mf.mp4(extra=b(b"stss", u32(0, 2, 1, 3)))); put("ok-ctts.mp4", mf.mp4(extra=b(b"ctts", u32(0, 2, 1, 5, 3, 0))))
    put("ok-same.mp4", mf.mp4().replace(b"stsz" + u32(0, 0, 4), b"stsz" + u32(0, 100, 4)))
    ok = mf.mp4()
    for n, a, c in (("stts", b"stts" + u32(0, 1, 4), b"stts" + u32(0, 1, 5)), ("stts-huge", b"stts" + u32(0, 1), b"stts" + u32(0, 0xffffffff)), ("stsc-first", b"stsc" + u32(0, 1, 1), b"stsc" + u32(0, 1, 2)), ("stsc-0", b"stsc" + u32(0, 1), b"stsc" + u32(0, 0)), ("stsc-per0", b"stsc" + u32(0, 1, 1, 4), b"stsc" + u32(0, 1, 1, 0)),
                    ("stsc-desc", b"stsc" + u32(0, 1, 1, 4, 1), b"stsc" + u32(0, 1, 1, 4, 2)), ("stsz-0", b"stsz" + u32(0, 0, 4), b"stsz" + u32(0, 0, 0)), ("stco-0", b"stco" + u32(0, 1), b"stco" + u32(0, 0)), ("stsd-2", b"stsd" + u32(0, 1), b"stsd" + u32(0, 2)), ("no-moov", b"moov", b"free"), ("no-mdia", b"mdia", b"free"), ("no-hdlr", b"hdlr", b"free"), ("no-minf", b"minf", b"free"),
                    ("no-stbl", b"stbl", b"free"), ("no-stts", b"stts", b"free"), ("no-stsc", b"stsc", b"free"), ("no-stsz", b"stsz", b"free"), ("no-stco", b"stco", b"free"), ("no-stsd", b"stsd", b"free"), ("no-ftyp", b"ftyp", b"free"), ("no-avcC", b"avcC", b"free")):
        assert a in ok, n
        put(f"no-{n}.mp4", ok.replace(a, c))
    for n, k in (("codec", {"codec": b"mp4v"}), ("audio", {"handler": b"soun"}), ("tracks9", {"tracks": 9}), ("two", {"tracks": 2}), ("at", {"at": 1 << 30}), ("count", {"count": 9}), ("stss0", {"extra": b(b"stss", u32(0, 1, 0))}), ("stss-order", {"extra": b(b"stss", u32(0, 2, 2, 2))}), ("stss-past", {"extra": b(b"stss", u32(0, 1, 9))}),
                 ("stss-long", {"extra": b(b"stss", u32(0, 9, 1))}), ("stss-2", {"extra": b(b"stss", u32(0, 1, 1)) * 2}), ("ctts", {"extra": b(b"ctts", u32(0, 1, 5, 0))}), ("ctts-2", {"extra": b(b"ctts", u32(0, 1, 4, 0)) * 2}), ("ctts-long", {"extra": b(b"ctts", u32(0, 9, 5, 0))}), ("box0", {"extra": u32(0) + b"free"}), ("box7", {"extra": u32(7) + b"free"}), ("boxmax", {"extra": u32(0xffffffff) + b"free"}), ("tail", {"extra": b"abc"}),
                 ("set0", {"settings": b(b"avcC", b"\1\x64\0\x1f\xff\xe0")}), ("set-cut", {"settings": b(b"avcC", b"\1\x64\0\x1f\xff\xe1\0\x44\x67")}), ("set-short", {"settings": b(b"avcC", b"\1")}), ("set-version", {"settings": b(b"avcC", b"\2\x64\0\x1f\xff\xe1\0\1\x67\1\0\1\x68")}), ("set-one", {"settings": b(b"avcC", b"\1\x64\0\x1f\xff\xe1\0\1\x67")}),
                 ("hset-cut", {"codec": b"hvc1", "settings": b(b"hvcC", b"\1" + bytes(21) + b"\2\x20\0\1\0\3\1\2\3")}), ("hset-len", {"codec": b"hvc1", "settings": b(b"hvcC", b"\1" + bytes(21) + b"\1\x20\0\1\0\x33\1\2\3")})):
        put(f"no-{n}.mp4", mf.mp4(**k))
    put("no-empty.mp4", b""); put("no-text.mp4", b"hello world"); put("no-many.mp4", ok + b(b"free") * 5000)
    wide = ok.replace(b"stco" + u32(0, 1), b"co64" + u32(0, 1))
    put("no-co64-cut.mp4", wide)


def fonts():
    for f in ("cff", "tt"):
        put(f"ok-{f}.ttf", ff.font(f)); put(f"ok-{f}-12.ttf", ff.font(f, cmap_format=12)); put(f"ok-{f}-many.ttf", ff.font(f, glyphs=300)); put(f"ok-{f}-hm.ttf", ff.font(f, nhm=1))
        for d in ("cmap", "head", "hhea", "hmtx", "maxp"): put(f"no-{f}-{d}.ttf", ff.font(f, drop=(d,)))
        for n, k in (("a", {"missing": "A"}), ("em0", {"em": 0}), ("em", {"em": 20000}), ("dup", {"duplicate": "head"}), ("magic", {"head_magic": 1}), ("nhm0", {"nhm": 0}), ("nhm", {"nhm": 101}), ("hmtx-cut", {"hmtx_cut": 40}), ("mac", {"platform": (1, 0)}), ("few", {"glyphs": 90})): put(f"no-{f}-{n}.ttf", ff.font(f, **k))
    put("no-loca.ttf", ff.font("tt", loca_cut=10)); put("no-glyf.ttf", ff.font("tt", drop=("glyf",))); put("no-locat.ttf", ff.font("tt", drop=("loca",))); put("no-cfft.ttf", ff.font(drop=("CFF ",))); put("no-ttc.ttf", ff.collection()); put("no-woff.ttf", b"wOFF" + bytes(80)); put("no-empty.ttf", b""); put("no-short.ttf", b"\0\1\0\0")
    put("ok-outlines.ttf", ff.font("tt", outlines=[ff.simple_glyph(9), ff.composite(0, 0), ff.composite(1)])); put("ok-instr.ttf", ff.font("tt", outlines=[ff.simple_glyph(4, instructions=5, flags=bytes(5) + b"\x37" * 4)])); put("no-instr-cut.ttf", ff.font("tt", outlines=[ff.simple_glyph(4, instructions=500)])); put("ok-cid.ttf", ff.font(outlines=ff.cff(100, cid=True)))
    put("no-self.ttf", ff.font("tt", outlines=[ff.composite(0)])); put("no-circle.ttf", ff.font("tt", outlines=[ff.composite(1), ff.composite(0)])); put("no-part.ttf", ff.font("tt", outlines=[ff.composite(999)])); put("no-ends.ttf", ff.font("tt", outlines=[ff.simple_glyph(3, ends=[60000])])); put("no-instr.ttf", ff.font("tt", outlines=[ff.simple_glyph(3)[:14]]))
    put("no-cff-cut.ttf", ff.font(outlines=ff.cff(100)[:60])); put("no-cff-few.ttf", ff.font(outlines=ff.cff(50))); put("no-cff-version.ttf", ff.font(outlines=b"\2" + ff.cff(100)[1:]))


def dds(w, h, dxgi, mips=1, array=1, fourcc=b"DX10", cut=0):
    n = 0
    for m in range(mips):
        W, H = max(1, w >> m), max(1, h >> m)
        n += ((W + 3) // 4) * ((H + 3) // 4) * (8 if dxgi in (71, 72, 80) or fourcc == b"DXT1" else 16) if dxgi not in (28, 87) else W * H * 4
    head = struct.pack("<4s7I44s8I5I", b"DDS ", 124, 0x1007, h, w, 0, 0, mips, bytes(44), 32, 4, *struct.unpack("<I", fourcc), 0, 0, 0, 0, 0, 0x1000, 0, 0, 0, 0)
    body = bytes((r.randrange(256) if i % 16 else 1 << r.randrange(8)) for i in range(n * array - cut))
    return head + (struct.pack("<5I", dxgi, 3, 0, array, 0) if fourcc == b"DX10" else b"") + body


def zstd(data, *a):
    return subprocess.run(["zstd", "-q", "-c", *a], input=data, stdout=subprocess.PIPE, check=True).stdout


def textures():
    for n, a in (("bc7", (16, 16, 98, 5)), ("bc7s", (7, 5, 99)), ("bc1", (16, 8, 71, 5)), ("bc1s", (4, 4, 72)), ("rgba", (9, 7, 28)), ("bgra", (9, 7, 87)), ("one", (1, 1, 98)), ("array", (8, 8, 98, 1, 2)), ("bc5", (8, 8, 83)), ("bc4", (8, 8, 80))): put(f"ok-{n}.dds", dds(*a))
    put("ok-dxt1.dds", dds(16, 16, 0, 5, fourcc=b"DXT1")); put("ok-dxt5.dds", dds(16, 16, 0, 1, fourcc=b"DXT5"))
    b = dds(16, 16, 98, 5)
    for at, v, n in ((0, 0, "magic"), (4, 0, "size"), (76, 0, "pf"), (12, 0, "h0"), (16, 0, "w0"), (12, 16385, "h"), (16, 0xffffffff, "w"), (28, 17, "mips"), (28, 4, "mips-1"), (140, 65, "array"), (140, 2, "array2"), (128, 28, "format")):
        put(f"no-{n}.dds", b[:at] + struct.pack("<I", v) + b[at + 4:])
    put("no-cut.dds", b[:-1]); put("no-more.dds", b + b"\0"); put("no-header.dds", b[:127]); put("no-dx10.dds", b[:140]); put("no-empty.dds", b"")
    put("stock.dds", b); put("stock.dds.zst", zstd(b, "-19")); put("same.dds", dds(16, 16, 98, 5)); put("other.dds", dds(16, 16, 99, 5)); put("mode0.dds", b[:164] + b"\0" + b[165:])
    c = dds(16, 16, 98, 5)
    put("same.dds.zst", zstd(c, "-1")); put("check.dds.zst", zstd(c, "-3", "--check")); put("nosize.dds.zst", zstd(c, "-3", "--no-content-size")); put("two.dds.zst", zstd(c) + zstd(b"")); put("junk.dds.zst", zstd(c) + b"x"); put("cut.dds.zst", zstd(c)[:-3]); put("big.dds.zst", zstd(c + bytes(100000)))


def zstds():
    words = [r.randbytes(r.randint(2, 9)) for _ in range(300)]
    text = b" ".join(r.choice(words) for _ in range(30000))
    for n, d in (("empty", b""), ("one", b"a"), ("zeros", bytes(400000)), ("text", text), ("random", r.randbytes(200000)), ("few", bytes(r.choice(b"ab") for _ in range(50000))), ("skew", bytes(min(255, int(r.expovariate(.05))) for _ in range(90000))), ("mixed", b"".join(r.randbytes(r.randint(1, 900)) if r.random() < .3 else bytes([r.randrange(256)]) * r.randint(1, 3000) for _ in range(300)))):
        for a in (("-1",), ("-9", "--check"), ("-19", "--no-content-size"), ("--ultra", "-22", "--long=27")): put(f"ok-{n}{a[-1]}.zst", zstd(d, *a)); put(f"ok-{n}{a[-1]}.raw", d)
        put(f"ok-{n}-two.zst", zstd(d) + b"\x50\x2a\x4d\x18\3\0\0\0abc" + zstd(b"end")); put(f"ok-{n}-two.raw", d + b"end")
    put("no-magic.zst", b"abcdefgh"); put("no-head.zst", b"\x28\xb5\x2f\xfd"); put("no-skip.zst", b"\x50\x2a\x4d\x18\xff\0\0\0abc"); put("no-block3.zst", b"\x28\xb5\x2f\xfd\x20\1\x0f\0\0a"); put("no-dict.zst", b"\x28\xb5\x2f\xfd\x21\1\1\x09\0\0a"); put("no-reserved.zst", b"\x28\xb5\x2f\xfd\x28\1\x09\0\0a")


def rcos():
    svg = lambda: b'<svg width="9" height="9" viewBox="0 0 64 64" xmlns="http://www.w3.org/2000/svg"><path d="M8 8h48v48H8z"/></svg>'
    pic = lambda c: lambda w, h: png(w, h, 2, raw=(b"\0" + bytes([c, 9, 9]) * w) * h)
    colours = b'{"button.fill.enabled": 268435455, "a.b": 1}'
    s = rf.sample(pic(90), svg, rf.hevag(), colours, colours, moving=mf.apng(frames=4, size=(10, 8)))
    R = lambda new: rf.Rco(s).replaced(new)
    put("stock.rco", s); put("ok-same.rco", s)
    svg2 = svg().replace(b"M8 8", b"M9 9")
    put("ok-picture.rco", R({("emoji_game", "src"): pic(7)(24, 24)})); put("ok-svg.rco", R({("iconid_home", "src"): svg2})); put("ok-sound.rco", R({("snd_focus_move", "src"): rf.hevag(30, seed=9)})); put("ok-moving.rco", R({("iconid_animation_download", "src"): mf.apng(frames=4, size=(10, 8), fill=9)}))
    put("ok-colours.rco", R({("color_default", "src"): colours.replace(b"268435455", b"4278190335")}))
    for n, k, d in (("size", ("emoji_game", "src"), pic(7)(25, 24)), ("text", ("emoji_game", "src"), b"hello"), ("none", ("emoji_game", "src"), b""), ("svg-script", ("iconid_home", "src"), svg().replace(b"<path d=\"M8 8h48v48H8z\"/>", b"<script/>")), ("svg-root", ("iconid_home", "src"), svg().replace(b'width="9"', b'width="8"')), ("svg-png", ("iconid_home", "src"), pic(7)(9, 9)), ("sound", ("snd_focus_move", "src"), bytes(2048)), ("sound-rate", ("snd_focus_move", "src"), rf.hevag(30, rate=44100)),
                    ("sound-mono", ("snd_focus_move", "src"), rf.hevag(30, channels=1)), ("sound-cut", ("snd_focus_move", "src"), rf.hevag(30)[:-5]), ("sound-none", ("snd_focus_move", "src"), b""), ("frames", ("iconid_animation_download", "src"), mf.apng(frames=3, size=(10, 8))), ("strings", ("en-US", "src"), b"other" * 50), ("colour-key", ("color_default", "src"), colours.replace(b"a.b", b"a.c")), ("colour-text", ("color_default", "src"), colours.replace(b": 1", b': "x"')),
                    ("colour-big", ("color_default", "src"), colours.replace(b"268435455", b"99999999999999999999")), ("colour-less", ("color_default", "src"), b"{}"), ("colour-none", ("color_default", "src"), b""), ("shape", ("shape_default", "src"), b"{}"), ("shape-text", ("shape_default", "src"), b"\xff")):
        put(f"no-{n}.rco", R({k: d}))
    for at in (0, 4, 8, 12, 16, 24, 40, 72, 76): put(f"no-head{at}.rco", s[:at] + b"\xff\xff\xff\x7f" + s[at + 4:])
    put("no-cut.rco", s[:-1]); put("no-more.rco", s + b"\0"); put("no-empty.rco", b""); put("no-short.rco", s[:40])


def at9s():
    f = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "host", "at9_fixture.js")
    run = lambda *a: subprocess.run(["node", f, *map(str, a)], check=True, stderr=subprocess.DEVNULL)
    p = lambda n: os.path.join(where, n)
    run("stock", p("stock.at9"), 1); run("stock", p("stock2.at9"), 1, 2); run("music", p("stock.at9"), p("ok-music.at9"), 1, 440); run("music", p("stock2.at9"), p("two-music.at9"), 1, 440)
    s = open(p("stock.at9"), "rb").read()
    d = open(p("ok-music.at9"), "rb").read()
    put("ok-same.at9", s); put("no-layout.at9", open(p("two-music.at9"), "rb").read()); put("no-empty.at9", b""); put("no-cut.at9", d[:-1]); put("no-riff.at9", b"x" + d[1:]); put("no-half.at9", d[:len(d) // 2]); put("no-noise.at9", d[:len(d) - 8000] + r.randbytes(8000)); put("no-more.at9", d + b"x"); put("no-head.at9", d[:30])


for kind in sys.argv[1:]:
    where = f"/tmp/media/{kind}"
    os.makedirs(where, exist_ok=True)
    globals()[kind + "s"]()
