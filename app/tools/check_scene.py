#!/usr/bin/env python3
"""The live preview's numbers are the web manager's.

src/screen/live_draw.cpp draws a theme's home screen and Control Center as ps5-theme's web/js/lib/homescreen.js and
web/js/preview/control-center.js do. This compares every measured value the two share (positions, sizes, opacities,
colours, the Control Center's row of icons), so a change to one side fails here until the other follows.

    tools/check_scene.py [<ps5-theme checkout>]      (default: this repository)
"""
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
WEB = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "..", ".."))
CPP = os.path.join(HERE, "..", "src", "screen", "live_draw.cpp")

# web path -> C++ constant
PAIRS = {
    "HS.tabs.x": "kTabsX", "HS.tabs.y": "kTabsY", "HS.tabs.size": "kTabsSize", "HS.tabs.gap": "kTabsGap",
    "HS.tabs.dim": "kTabsDim",
    "HS.top.y": "kTopY", "HS.top.search": "kSearchX", "HS.top.settings": "kSettingsX", "HS.top.avatar": "kAvatarX",
    "HS.top.icon": "kTopIcon", "HS.top.face": "kFace",
    "HS.clock.right": "kClockRight", "HS.clock.y": "kClockY", "HS.clock.size": "kClockSize",
    "HS.row.y": "kRowY", "HS.row.x": "kRowX", "HS.row.big": "kBig", "HS.row.bigR": "kBigR", "HS.row.small": "kSmall",
    "HS.row.smallR": "kSmallR", "HS.row.pitch": "kPitch", "HS.row.gap": "kRowGap",
    "HS.label.y": "kLabelY", "HS.label.size": "kLabelSize",
    "HS.hub.x": "kHubX", "HS.hub.y": "kHubY", "HS.hub.size": "kHubSize", "HS.hub.button.y": "kButtonY",
    "HS.hub.button.w": "kButtonW", "HS.hub.button.h": "kButtonH", "HS.hub.button.size": "kButtonSize",
    "HS.hub.button.base": "kButtonBase", "HS.hub.button.fill": "kButtonFill",
    "HS.shade": "kShade", "HS.shadeTop.h": "kShadeTopH", "HS.shadeTop.a": "kShadeTopA",
    "HS.shadeLeft.from": "kShadeLeftFrom", "HS.shadeLeft.full": "kShadeLeftFull", "HS.shadeLeft.stops": "kShadeStops",
    "HS.shadeBottom.from": "kShadeBottomFrom", "HS.shadeBottom.a": "kShadeBottomA",
    "CC.dim": "kCcDim", "CC.backdrop": "kBackdrop", "CC.scale": "kCcScale",
    "CC.card.x": "kCardX", "CC.card.y": "kCardY", "CC.card.w": "kCardW", "CC.card.h": "kCardH", "CC.card.r": "kCardR",
    "CC.card.base.0": "kCardLeft", "CC.card.base.1": "kCardRight", "CC.card.baseA": "kCardBaseA",
    "CC.card.ring.gap": "kRingGap", "CC.card.ring.w": "kRingW", "CC.card.ring.rgb": "kRing",
    "CC.card.icon.x": "kIconBoxX", "CC.card.icon.y": "kIconBoxY", "CC.card.icon.size": "kIconBox",
    "CC.card.icon.r": "kIconBoxR", "CC.card.icon.glyph": "kGlyph", "CC.card.icon.ink": "kInk",
    "CC.card.shot.x": "kShotX", "CC.card.shot.y": "kShotY", "CC.card.shot.w": "kShotW", "CC.card.shot.h": "kShotH",
    "CC.card.text.x": "kTextX", "CC.card.text.lines": "kLines", "CC.card.text.gap": "kTimeGap",
    "CC.row.y": "kIconRowY", "CC.row.pitch": "kIconPitch", "CC.row.size": "kIconSize", "CC.row.alpha": "kIconAlpha",
    "CC.row.face": "kFace", "CC.row.dot.dx": "kDotDx", "CC.row.dot.dy": "kDotDy", "CC.row.dot.r": "kDotR",
    "CC.row.dot.color": "kDot",
    "CC_COLORS.backdrop": "kBackdropArgb", "CC_COLORS.card": "kCardArgb",
    "CC_ROW": "kCcRow",
}
# Drawn differently on purpose: the ring in one colour (the canvas's own fallback without conic gradients), the
# card's screenshot without its 4 px corners (the kit clips to rectangles).
SKIPPED = {"CC.card.ring.stops", "CC.card.shot.r"}


def js_object(text, name):
    """`const <name> = <literal>;` as a Python value (the literal is plain data: numbers, strings, arrays, objects)."""
    m = re.search(r"^const %s = " % name, text, re.M)
    if not m:
        sys.exit(f"{name} not found in the web code")
    start, depth = m.end(), 0
    for i in range(start, len(text)):
        depth += text[i] in "[{"
        depth -= text[i] in "]}"
        if depth == 0:
            body = text[start:i + 1]
            break
    body = re.sub(r"/\*.*?\*/", "", body, flags=re.S)
    body = re.sub(r"\b0x([0-9a-fA-F]+)\b", lambda h: str(int(h.group(1), 16)), body)
    body = re.sub(r"(?<![\w.])\.(\d)", r"0.\1", body)
    body = re.sub(r"\btrue\b", "1", body)
    body = re.sub(r"([{,]\s*)([A-Za-z_]\w*)\s*:", r'\1"\2":', body)
    body = re.sub(r",(\s*[}\]])", r"\1", body)
    return json.loads(body)


def cpp_constants(text):
    """Every `constexpr <type> kName = value[, kOther = value];` and `kName[]... = {...};` of the file."""
    out = {}
    for decl in re.findall(r"constexpr [\w:]+(?: \*)? ([^;]+);", text, re.S):
        for name, dims, value in re.findall(r"(k\w+)((?:\[\d*\])*)\s*=\s*(\{.*\}|[^,{]+)", decl, re.S):
            value = value.strip()
            if value.startswith("{"):
                strings = re.findall(r'"([^"]*)"', value)
                out[name] = strings if strings else [float(v) for v in re.findall(r"-?\d*\.?\d+(?:e-?\d+)?", value.replace("f", ""))]
            else:
                out[name] = int(value, 16) if value.startswith("0x") else float(value.rstrip("f"))
    return out


def flatten(value):
    return [x for v in value for x in flatten(v)] if isinstance(value, list) else [value]


def main():
    web = ""
    for rel in ("web/js/lib/homescreen.js", "web/js/preview/control-center.js"):
        with open(os.path.join(WEB, rel), encoding="utf-8") as f:
            web += f.read() + "\n"
    with open(CPP, encoding="utf-8") as f:
        cpp = cpp_constants(f.read())
    tree = {n: js_object(web, n) for n in ("HS", "CC", "CC_COLORS", "CC_ROW")}
    bad = []
    seen = set()

    def walk(prefix, value):
        if prefix in SKIPPED:
            return
        if prefix in PAIRS:
            seen.add(prefix)
            want, name = value, PAIRS[prefix]
            if name not in cpp:
                bad.append(f"{prefix}: {name} is not in live_draw.cpp")
                return
            have = cpp[name]
            if prefix == "CC_ROW":   # [["iconid_x", true?], ..., null]: "" for the profile picture, "*" for the dot
                want = ["" if x is None else ("*" if len(x) > 1 else "") + x[0] for x in value]
            elif isinstance(value, str) and value.startswith("#"):   # "#1c1d20"
                want = int(value[1:], 16)
            elif isinstance(value, str):   # "6,7,14" -> 0x06070e
                want = int("".join("%02x" % int(c) for c in value.split(",")), 16)
            elif prefix.startswith("CC.card.base."):
                want = int("".join("%02x" % c for c in value), 16)
            same = want == have if prefix == "CC_ROW" else \
                [round(float(x), 4) for x in flatten(want)] == [round(float(x), 4) for x in flatten(have)]
            if not same:
                bad.append(f"{prefix} = {value!r} on the web, {name} = {have!r} in the app")
            return
        if isinstance(value, dict):
            for k, v in value.items():
                walk(f"{prefix}.{k}", v)
        elif isinstance(value, list) and prefix == "CC.card.base":
            for i, v in enumerate(value):
                walk(f"{prefix}.{i}", v)
        else:
            bad.append(f"{prefix} = {value!r}: the web has it, the app doesn't (add it to PAIRS or SKIPPED)")

    for name, value in tree.items():
        walk(name, value)
    bad += [f"{p}: no longer on the web" for p in PAIRS if p not in seen]
    if bad:
        print("The live preview and the web manager differ:\n  " + "\n  ".join(bad))
        return 1
    print(f"live preview: {len(seen)} values the same as the web manager's")
    return 0


if __name__ == "__main__":
    sys.exit(main())
