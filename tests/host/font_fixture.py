"""Small but structurally complete TrueType and OpenType (CFF) fonts for the
tests of the font check (src/font.c): every table a font needs, a character
map for printable ASCII, and knobs that break one thing at a time."""
import struct


def be16(*v):
    return b"".join(struct.pack(">H", x & 0xffff) for x in v)


def be32(*v):
    return b"".join(struct.pack(">I", x & 0xffffffff) for x in v)


def cmap4(missing=None):
    """A format 4 map of U+0020..U+007E to glyphs 1..95; `missing`, a
    character left out of it."""
    segs = [(0x20, 0x7e)]
    if missing is not None:
        c = ord(missing)
        segs = [(a, b) for a, b in [(0x20, c - 1), (c + 1, 0x7e)] if a <= b]
    segs.append((0xffff, 0xffff))
    n = len(segs)
    delta = [(1 - 0x20) & 0xffff if a != 0xffff else 1 for a, b in segs]
    body = be16(4, 16 + 8 * n, 0, 2 * n, 0, 0, 0)
    body += b"".join(be16(b) for a, b in segs) + be16(0)
    body += b"".join(be16(a) for a, b in segs)
    body += b"".join(be16(d) for d in delta)
    body += b"".join(be16(0) for _ in segs)
    return body


def cmap12(missing=None):
    """The same map in format 12 (groups)."""
    groups = [(0x20, 0x7e)]
    if missing is not None:
        c = ord(missing)
        groups = [(a, b) for a, b in [(0x20, c - 1), (c + 1, 0x7e)] if a <= b]
    body = be32(12 << 16, 16 + 12 * len(groups), 0, len(groups))
    for a, b in groups:
        body += be32(a, b, a - 0x20 + 1)
    return body


def index(items):
    """A CFF INDEX of byte strings."""
    if not items:
        return be16(0)
    off, at = b"", 1
    for i in items:
        off += be16(at)
        at += len(i)
    return be16(len(items)) + b"\x02" + off + be16(at) + b"".join(items)


def num(v):
    return b"\x1d" + be32(v)


def cff(glyphs, charstrings=None, edit=None, cid=False):
    """A CFF table: a name, a top DICT, no strings or global subroutines, `glyphs` empty outlines (endchar), and a
    private part with one local subroutine. `cid`: a font of two, as the Japanese and Korean ones are."""
    chars = index([b"\x0e"] * (glyphs if charstrings is None else charstrings))
    private = num(6) + b"\x13"
    subrs = index([b"\x0b"])
    def table(at):
        top = num(at["chars"]) + b"\x11" + num(at["set"]) + b"\x0f"
        if cid:
            top += num(at["fonts"]) + b"\x0c\x24" + num(at["select"]) + b"\x0c\x25"
        else:
            top += num(len(private)) + num(at["private"]) + b"\x12"
        parts = [("head", b"\x01\x00\x04\x02"), ("name", index([b"Test"])), ("top", index([top])), ("strings", index([])),
                 ("global", index([])), ("set", b"\x02" + be16(1, glyphs - 2)), ("chars", chars),
                 ("private", private + subrs)]
        if cid:
            one = num(len(private)) + num(at["private"]) + b"\x12"
            parts += [("fonts", index([one, one])), ("select", b"\x03" + be16(2, 0) + b"\0" + be16(glyphs // 2) + b"\x01" + be16(glyphs))]
        where, out = {}, b""
        for name, data in parts:
            where[name] = len(out)
            out += data
        return where, out
    where, _ = table(dict.fromkeys(("chars", "set", "fonts", "select", "private"), 0))
    out = table(where)[1]
    return edit(bytearray(out), where) if edit else out


def simple_glyph(points=3, flags=None, instructions=0, ends=None):
    """A TrueType glyph of one contour, each point a one-byte step."""
    ends = [points - 1] if ends is None else ends
    return (be16(len(ends), 0, 0, 100, 100) + be16(*ends) + be16(instructions)
            + (bytes([0x37]) * points if flags is None else flags) + bytes([1]) * points * 2)


def composite(*parts):
    """A glyph made of the glyphs numbered in `parts`."""
    return be16(-1, 0, 0, 100, 100) + b"".join(be16(0x22 if i + 1 < len(parts) else 0x02, p) + b"\0\0" for i, p in enumerate(parts))


def font(flavor="cff", glyphs=100, missing=None, cmap_format=4, drop=(), em=1000, duplicate=None,
         head_magic=0x5f0f3cf5, nhm=None, hmtx_cut=0, platform=(3, 1), loca_cut=0, edit=None, outlines=None):
    """A font as bytes. `flavor`: "cff" (OTTO) or "tt" (TrueType). `drop`:
    tables to leave out; `duplicate`: a table listed twice; the rest each
    break one thing the check looks at."""
    nhm = glyphs if nhm is None else nhm
    head = be32(0x00010000, 0x00010000, 0, head_magic) + be16(0, em) + bytes(16) + be16(0, 0, 1000, 1000, 0, 8, 2, 0, 0)
    hhea = be32(0x00010000) + be16(800, -200, 0, 1000, 0, 0, 1000, 1, 0, 0, 0, 0, 0, 0, 0, nhm)
    maxp = be32(0x00005000) + be16(glyphs) if flavor == "cff" else be32(0x00010000) + be16(glyphs) + bytes(26)
    hmtx = (be16(500, 0) * nhm + be16(0) * (glyphs - nhm))
    hmtx = hmtx[:len(hmtx) - hmtx_cut]
    sub = cmap4(missing) if cmap_format == 4 else cmap12(missing)
    cmap = be16(0, 1) + be16(platform[0], platform[1]) + be32(12) + sub
    tables = {
        "cmap": cmap, "head": head, "hhea": hhea, "hmtx": hmtx, "maxp": maxp,
        "name": be16(0, 0, 6), "OS/2": bytes(78), "post": be32(0x00030000) + bytes(28),
    }
    if flavor == "cff":
        tables["CFF "] = cff(glyphs) if outlines is None else outlines
    else:
        # `outlines`: the first glyphs' own data; the rest draw nothing
        given = [g + bytes(len(g) & 1) for g in outlines or [simple_glyph()]]
        offs = [sum(map(len, given[:i])) // 2 for i in range(glyphs + 1)]
        tables["glyf"] = b"".join(given)
        tables["loca"] = be16(*offs)[:2 * (glyphs + 1) - loca_cut]
    for d in drop:
        tables.pop(d, None)
    names = sorted(tables)
    entries = [(n, tables[n]) for n in names]
    if duplicate:
        entries.append((duplicate, tables[duplicate]))
    count = len(entries)
    off = 12 + 16 * count
    directory, blobs = b"", b""
    for tag, data in entries:
        directory += tag.encode("latin1") + be32(0, off + len(blobs), len(data))
        blobs += data + bytes(-len(data) % 4)
    version = b"OTTO" if flavor == "cff" else be32(0x00010000)
    out = version + be16(count, 0, 0, 0) + directory + blobs
    return edit(out) if edit else out


def collection():
    return b"ttcf" + be32(0x00010000, 1, 16) + bytes(64)
