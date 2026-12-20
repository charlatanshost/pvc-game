#!/usr/bin/env python3
"""Clean MakeHuman's clothing textures for tinting: paint out the MakeHuman logo print (orange figure,
gray-blue ring and lettering) and the orange trims, filling from the surrounding cloth.

The game tints clothes from a grayscale of their texture; printed logos would show through as blotches.
Reads third_party/makehuman_assets/system/clothes/*/<diffuse>, writes the same paths under
third_party/makehuman_assets/clean/ (the game prefers a cleaned file when it exists). PIL only.
"""
import os, sys
from PIL import Image, ImageFilter
from collections import Counter
def logo(p):
    r, g, b = p
    if r > 150 and r - b > 90 and r > g + 40: return True                  # orange print and trims
    if 115 < r < 175 and 8 <= g - r <= 22 and 12 <= b - r <= 30: return True  # the gray-blue ring and lettering
    return False
def clean(src, dst):
    im = Image.open(src).convert('RGB'); W, H = im.size
    a = im.load()
    bg = Counter(im.resize((256, 256), Image.NEAREST).getdata()).most_common(1)[0]
    bgc, bgshare = bg[0], bg[1] / 65536
    mask = Image.new('L', (W, H), 0); m = mask.load()
    for y in range(H):
        for x in range(W):
            if logo(a[x, y]): m[x, y] = 255
    mask = mask.filter(ImageFilter.MaxFilter(5)); m = mask.load()
    # sources: not the logo, and not the background (unless the cloth shares its colour)
    src_w = Image.new('L', (W, H), 0); s = src_w.load()
    for y in range(H):
        for x in range(W):
            if m[x, y]: continue
            p = a[x, y]
            if bgshare < 0.45 and max(abs(p[i] - bgc[i]) for i in range(3)) < 6: continue
            s[x, y] = 255
    # pyramid fill: mask-weighted averages, coarse to fine
    levels = []
    img, wt = im, src_w
    while img.size[0] >= 8:
        levels.append((img, wt))
        nw = (img.size[0] // 2, img.size[1] // 2)
        pre = Image.composite(img, Image.new('RGB', img.size, 0), wt)
        pi = pre.resize(nw, Image.BOX); wi = wt.resize(nw, Image.BOX)
        P = pi.load(); Wl = wi.load(); out = Image.new('RGB', nw); O = out.load()
        for y in range(nw[1]):
            for x in range(nw[0]):
                k = Wl[x, y]
                O[x, y] = tuple(min(255, v * 255 // k) for v in P[x, y]) if k else (0, 0, 0)
        img, wt = out, wi.point(lambda v: 255 if v else 0)
    fill = img
    for img, wt in reversed(levels):
        up = fill.resize(img.size, Image.BILINEAR)
        fill = Image.composite(img, up, wt)
    out = Image.composite(fill, im, mask)
    out.save(dst); print("cleaned", os.path.relpath(dst, ROOT))

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "third_party", "makehuman_assets")

def main():
    cdir = os.path.join(ROOT, "system", "clothes")
    for d in sorted(os.listdir(cdir)):
        if d.startswith("shoes") or d.startswith("fedora"): continue
        for f in sorted(os.listdir(os.path.join(cdir, d))):
            if not f.endswith("_diffuse.png"): continue
            out = os.path.join(ROOT, "clean", "clothes", d, f)
            if os.path.exists(out) and "--force" not in sys.argv: continue
            os.makedirs(os.path.dirname(out), exist_ok=True)
            clean(os.path.join(cdir, d, f), out)

if __name__ == "__main__":
    main()
