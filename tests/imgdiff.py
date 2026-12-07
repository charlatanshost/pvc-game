#!/usr/bin/env python3
"""Compare two images: imgdiff.py a b [maxPct] [thresh] [diffOut.png]
Prints the share of pixels whose largest channel difference exceeds `thresh`
(default 8/255) and the mean difference; exits 1 if the share exceeds maxPct (default 0.5%)."""
import sys
from PIL import Image, ImageChops

a, b = Image.open(sys.argv[1]).convert('RGB'), Image.open(sys.argv[2]).convert('RGB')
max_pct = float(sys.argv[3]) if len(sys.argv) > 3 else 0.5
thresh = int(sys.argv[4]) if len(sys.argv) > 4 else 8
if a.size != b.size:
    print(f'size differs: {a.size} vs {b.size}'); sys.exit(1)
d = ImageChops.difference(a, b)
r, g, bl = d.split()
m = ImageChops.lighter(ImageChops.lighter(r, g), bl)  # per pixel: largest channel difference
hist = m.histogram()
n = a.size[0] * a.size[1]
over = sum(hist[thresh + 1:])
mean = sum(i * c for i, c in enumerate(hist)) / n
pct = 100.0 * over / n
print(f'{pct:.3f}% of pixels differ by more than {thresh}/255, mean difference {mean:.2f}, max {max(i for i, c in enumerate(hist) if c)}')
if len(sys.argv) > 5:  # amplified difference image, for looking at what changed
    m.point(lambda v: min(255, v * 8)).save(sys.argv[5])
sys.exit(1 if pct > max_pct else 0)
