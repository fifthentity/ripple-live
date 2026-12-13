#!/usr/bin/env python3
"""Generate icon.bmp (32x32, 16 colors) for the DS menu banner."""
import sys
from PIL import Image
img = Image.new("RGB", (32, 32), (10, 4, 24))
px = img.load()
heights = [6, 10, 16, 22, 26, 20, 14, 18, 24, 19, 12, 8, 5]
cols = [(0, 200, 255), (60, 140, 255), (160, 80, 255), (255, 60, 200), (255, 160, 60)]
for i, h in enumerate(heights):
    x0 = 1 + i * 2 + (i // 1) * 0
    x = 2 + i * 2
    for y in range(28 - h, 28):
        t = (28 - y) / 26
        c = cols[min(4, int(t * 5))]
        px[x, y] = c
for x in range(32):
    px[x, 28] = (255, 255, 255)
    px[x, 29] = (90, 40, 140)
img = img.quantize(colors=16)
img.save(sys.argv[1])
