"""Small but structurally whole pictures and videos for the tests of the file checks (src/png.c, verify.c, video.c)
and the fuzzer's seeds, with knobs that break one thing at a time."""
import struct
import zlib


def apng(frames=3, size=(24, 16), fill=0, said=None, first=0, cut=0, time=1):
    """An animated PNG of 24 x 16, its later frames of `size`; the rest breaks one thing at a time."""
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    w, h = 24, 16
    raw = zlib.compress(b"".join(b"\0" + bytes([fill, 1, 2, 255]) * size[0] for _ in range(size[1] - cut)))
    whole = zlib.compress(b"".join(b"\0" + bytes([fill, 1, 2, 255]) * w for _ in range(h)))
    out = [chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)), chunk(b"acTL", struct.pack(">II", said or frames, 0))]
    seq = first
    for i in range(frames):
        fw, fh = size if i else (w, h)
        out.append(chunk(b"fcTL", struct.pack(">IIIIIHHBB", seq, fw, fh, 0, 0, time, 30, 0, 0)))
        seq += 1
        if i:
            out.append(chunk(b"fdAT", struct.pack(">I", seq) + raw))
            seq += 1
        else:
            out.append(chunk(b"IDAT", whole))
    return b"\x89PNG\r\n\x1a\n" + b"".join(out) + chunk(b"IEND", b"")


def jpeg_part(marker, data):
    return b"\xff" + bytes([marker]) + struct.pack(">H", 2 + len(data)) + data


def blocks(w, h):
    return ((w + 7) // 8) * ((h + 7) // 8)


def zero_bits(n):
    """n 0 bits, then 1s to the end of the byte, as a JPEG's picture data ends."""
    return bytes(n // 8) + (bytes([0xff >> n % 8]) if n % 8 else b"")


def jpeg_progressive(w, h, scans=None):
    """The same picture sent in passes: the blocks' averages, one more bit of them, then the detail (none) twice."""
    n = blocks(w, h)
    passes = [(0, 0, 0x01, n), (0, 0, 0x10, n), (1, 63, 0x01, n), (1, 63, 0x10, n)]
    parts = [jpeg_part(0xdb, b"\0" + b"\1" * 64), jpeg_part(0xc2, struct.pack(">BHHB", 8, h, w, 1) + b"\1\x11\0"),
             jpeg_part(0xc4, b"\x00\1" + bytes(16)), jpeg_part(0xc4, b"\x10\1" + bytes(16))]
    for first, last, bits, size in passes[:scans]:
        parts.append(jpeg_part(0xda, bytes([1, 1, 0, first, last, bits])) + zero_bits(size))
    return b"\xff\xd8" + b"".join(parts) + b"\xff\xd9"


def jpeg_header(w, h, comps=1, sof=0xc0, drop=(), quant=0, code=1, scan=None, end=b"\xff\xd9"):
    """A small JPEG of w x h, all black, whole: two 0 bits for each block (no change, no detail). The rest breaks one
    thing at a time."""
    if scan is None:
        scan = zero_bits(2 * blocks(w, h) * comps)
    frame = struct.pack(">BHHB", 8, h, w, comps) + b"".join(bytes([i + 1, 0x11, quant]) for i in range(comps))
    parts = [("app", jpeg_part(0xe0, b"JFIF\0\1\1" + b"\0" * 7)), ("dqt", jpeg_part(0xdb, b"\0" + b"\1" * 64)),
             ("sof", jpeg_part(sof, frame)),
             ("dc", jpeg_part(0xc4, b"\x00" + bytes([code]) + b"\0" * 15 + b"\0" * code)),
             ("ac", jpeg_part(0xc4, b"\x10" + b"\1" + b"\0" * 15 + b"\0")),
             ("sos", jpeg_part(0xda, bytes([comps]) + b"".join(bytes([i + 1, 0]) for i in range(comps)) + b"\0\x3f\0") + scan)]
    return b"\xff\xd8" + b"".join(d for n, d in parts if n not in drop) + end


def box(kind, *parts):
    data = b"".join(parts)
    return struct.pack(">I", 8 + len(data)) + kind + data


def mp4(codec=b"avc1", samples=4, size=100, count=None, at=None, stts=None, extra=b"", tracks=1, handler=b"vide", settings=None):
    """A small MP4 with one video track whose tables agree with each other; the rest breaks one thing at a time."""
    ftyp, u32 = box(b"ftyp", b"isom", bytes(4), b"isom"), lambda *v: struct.pack(f">{len(v)}I", *v)
    if settings is None:
        settings = (box(b"avcC", b"\1\x64\0\x1f\xff\xe1\0\4\x67\1\2\3\1\0\2\x68\1") if codec[:3] == b"avc"
                    else box(b"hvcC", b"\1" + bytes(21) + b"\1\x20\0\1\0\3\1\2\3"))
    def moov(where):
        entry = box(codec, bytes(78), settings)
        stbl = box(b"stbl", box(b"stsd", u32(0, 1), entry), box(b"stts", u32(0, 1, stts or samples, 1)),
                   box(b"stsc", u32(0, 1, 1, samples, 1)), box(b"stsz", u32(0, 0, count or samples), u32(size) * samples),
                   box(b"stco", u32(0, 1, where)), extra)
        trak = box(b"trak", box(b"mdia", box(b"hdlr", u32(0, 0), handler, bytes(13)), box(b"minf", stbl)))
        return box(b"moov", box(b"mvhd", bytes(100)), trak * tracks)
    where = len(ftyp) + len(moov(0)) + 8
    return ftyp + moov(where if at is None else at) + box(b"mdat", bytes(size * samples))


def webp_header(w, h, fill=0):
    """Smallest byte sequence our parser accepts as a lossy WebP of w x h,
    like the pictures the console downloads from PlayStation Network."""
    vp8 = b"\x10\x02\x00" + b"\x9d\x01\x2a" + struct.pack("<HH", w, h) + bytes([fill]) * 16
    return b"RIFF" + struct.pack("<I", 12 + len(vp8)) + b"WEBPVP8 " + struct.pack("<I", len(vp8)) + vp8
