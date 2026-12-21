#!/usr/bin/env python3
"""Bakes the UI font atlas (assets/ui_font.bin) from Noto Sans, regular and bold.

The GPU UI pass (ui.hpp) draws text from this atlas: anti-aliased coverage, one
pre-rendered (hinted) set of glyphs per UI scale 1..6, so nothing is resampled.
Characters 32-126 come from the font; a few icons (codes 1-8) are drawn here.

Layout of the file (little endian):
  "PVCF" u32 version=1, u32 nStyles, u32 nScales, u32 atlasW, u32 atlasH
  per style, per scale: i32 em, i32 baseline (px below the text's y), i32 lineH,
                        then 128 glyphs of i16 ax, ay, w, h, ox, oy, f32 advance
                        (ox, oy: the ink's top-left relative to the pen on the baseline)
  atlas: atlasW * atlasH bytes of coverage (0-255)

Usage: python3 -I tools/make_ui_font.py [regular.ttf bold.ttf] [out]
Noto Sans: SIL Open Font License 1.1 (Google); see assets/OFL-NotoSans.txt.
"""
import struct
import sys

from PIL import Image, ImageDraw, ImageFont

REG = "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf"
BOLD = "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf"
OUT = "assets/ui_font.bin"
SCALES = range(1, 7)
EM_PER_UNIT = 8.2      # em in pixels per UI unit: capitals ~5.9 units tall (the old 5x7 font: 7)
BASE_PER_UNIT = 6.4    # baseline, in units below the text's y
ATLAS_W = 1024

# icons: code -> how to draw it in a unit box (x, y in 0..1, y down), filled
def icon(code, size, bold):
    ss = 4
    n = max(1, size) * ss
    im = Image.new("L", (n, n), 0)
    d = ImageDraw.Draw(im)
    lw = max(1, int(n * (0.16 if bold else 0.12)))
    if code in (1, 8):  # heart (8: outline only)
        r = n * 0.26
        pts = [(n * 0.5, n * 0.92)]
        d.ellipse([n * 0.5 - 2 * r, n * 0.12, n * 0.5, n * 0.12 + 2 * r], fill=255)
        d.ellipse([n * 0.5, n * 0.12, n * 0.5 + 2 * r, n * 0.12 + 2 * r], fill=255)
        d.polygon([(n * 0.5 - 2 * r + n * 0.012, n * 0.12 + r * 1.35), (n * 0.5 + 2 * r - n * 0.012, n * 0.12 + r * 1.35)] + pts, fill=255)
        if code == 8:
            inner = Image.new("L", (n, n), 0)
            di = ImageDraw.Draw(inner)
            k = lw * 1.15
            r2 = r - k * 0.7
            di.ellipse([n * 0.5 - 2 * r + k, n * 0.12 + k, n * 0.5 - k * 0.3, n * 0.12 + 2 * r - k * 0.2], fill=255)
            di.ellipse([n * 0.5 + k * 0.3, n * 0.12 + k, n * 0.5 + 2 * r - k, n * 0.12 + 2 * r - k * 0.2], fill=255)
            di.polygon([(n * 0.5 - 2 * r + k * 1.2, n * 0.12 + r * 1.35), (n * 0.5 + 2 * r - k * 1.2, n * 0.12 + r * 1.35), (n * 0.5, n * 0.92 - k * 1.7)], fill=255)
            _ = r2
            im = Image.composite(Image.new("L", (n, n), 0), im, inner)
    elif code == 2:  # bullet
        d.ellipse([n * 0.32, n * 0.38, n * 0.68, n * 0.74], fill=255)
    elif code == 3:  # arrow right
        d.line([(n * 0.12, n * 0.55), (n * 0.82, n * 0.55)], fill=255, width=lw)
        d.polygon([(n * 0.92, n * 0.55), (n * 0.58, n * 0.28), (n * 0.58, n * 0.82)], fill=255)
    elif code == 4:  # star
        import math
        pts = []
        for k in range(10):
            a = -math.pi / 2 + k * math.pi / 5
            rr = n * (0.46 if k % 2 == 0 else 0.19)
            pts.append((n * 0.5 + rr * math.cos(a), n * 0.55 + rr * math.sin(a)))
        d.polygon(pts, fill=255)
    elif code == 5:  # check mark
        d.line([(n * 0.14, n * 0.56), (n * 0.40, n * 0.80), (n * 0.88, n * 0.24)], fill=255, width=lw + lw // 2, joint="curve")
    elif code == 6:  # up triangle
        d.polygon([(n * 0.5, n * 0.24), (n * 0.88, n * 0.82), (n * 0.12, n * 0.82)], fill=255)
    elif code == 7:  # down triangle
        d.polygon([(n * 0.12, n * 0.3), (n * 0.88, n * 0.3), (n * 0.5, n * 0.88)], fill=255)
    return im.resize((max(1, size), max(1, size)), Image.LANCZOS)


def main():
    a = sys.argv[1:]
    reg, bold = (a[0], a[1]) if len(a) >= 2 else (REG, BOLD)
    out = a[2] if len(a) >= 3 else OUT
    styles = [reg, bold]
    tables = []   # per style per scale: (em, base, lineH, glyphs[128])
    bitmaps = []  # (style, scale, code, image)
    for si, path in enumerate(styles):
        for s in SCALES:
            em = max(6, round(EM_PER_UNIT * s))
            f = ImageFont.truetype(path, em)
            base = round(BASE_PER_UNIT * s)
            line_h = round(em * 1.36)
            glyphs = [None] * 128
            for code in range(128):
                if 32 <= code <= 126:
                    ch = chr(code)
                    adv = f.getlength(ch)
                    l, t, r, b = f.getbbox(ch, anchor="ls")
                    w, h = r - l, b - t
                    if w <= 0 or h <= 0:
                        glyphs[code] = [0, 0, 0, 0, 0, 0, adv]
                        continue
                    im = Image.new("L", (w, h), 0)
                    ImageDraw.Draw(im).text((-l, -t), ch, font=f, fill=255, anchor="ls")
                    glyphs[code] = [0, 0, w, h, l, t, adv]
                    bitmaps.append((si, s, code, im))
                elif 1 <= code <= 8:
                    cap = round(em * 0.714)  # icons sit on the baseline, capital-high
                    sz = max(3, round(cap * 1.08))
                    im = icon(code, sz, si == 1)
                    glyphs[code] = [0, 0, sz, sz, max(0, round(em * 0.06)), -sz + round(sz * 0.06), sz + round(em * 0.14)]
                    bitmaps.append((si, s, code, im))
                else:
                    glyphs[code] = [0, 0, 0, 0, 0, 0, 0.0]
            tables.append((em, base, line_h, glyphs))
    # shelf-pack the bitmaps, tallest first
    order = sorted(range(len(bitmaps)), key=lambda k: -bitmaps[k][3].size[1])
    x = y = shelf = 0
    pos = {}
    for k in order:
        w, h = bitmaps[k][3].size
        if x + w + 1 > ATLAS_W:
            x, y, shelf = 0, y + shelf + 1, 0
        pos[k] = (x, y)
        x += w + 1
        shelf = max(shelf, h)
    atlas_h = y + shelf + 1
    atlas = Image.new("L", (ATLAS_W, atlas_h), 0)
    nsc = len(SCALES)
    for k, (si, s, code, im) in enumerate(bitmaps):
        px, py = pos[k]
        atlas.paste(im, (px, py))
        g = tables[si * nsc + (s - 1)][3][code]
        g[0], g[1] = px, py
    with open(out, "wb") as fo:
        fo.write(b"PVCF")
        fo.write(struct.pack("<5I", 1, len(styles), nsc, ATLAS_W, atlas_h))
        for em, base, line_h, glyphs in tables:
            fo.write(struct.pack("<3i", em, base, line_h))
            for g in glyphs:
                fo.write(struct.pack("<6hf", *[int(v) for v in g[:6]], float(g[6])))
        fo.write(atlas.tobytes())
    print(f"{out}: atlas {ATLAS_W}x{atlas_h}, {len(bitmaps)} glyphs")


if __name__ == "__main__":
    main()
