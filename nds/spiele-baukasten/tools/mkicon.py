#!/usr/bin/env python3
"""Generate icon.bmp (32x32, 16 colors): robot 'Bit' on a grass block."""
import sys
from PIL import Image, ImageDraw
img = Image.new("RGB", (32, 32), (70, 130, 240))
d = ImageDraw.Draw(img)
d.rectangle([0, 22, 31, 31], fill=(140, 75, 30))
d.rectangle([0, 22, 31, 24], fill=(50, 180, 40))
d.rectangle([8, 7, 23, 21], fill=(15, 60, 70))
d.rectangle([9, 8, 22, 20], fill=(50, 180, 210))
d.rectangle([11, 11, 14, 14], fill=(255, 255, 255))
d.rectangle([17, 11, 20, 14], fill=(255, 255, 255))
d.rectangle([13, 12, 14, 14], fill=(0, 0, 0))
d.rectangle([19, 12, 20, 14], fill=(0, 0, 0))
d.rectangle([15, 3, 16, 6], fill=(180, 180, 190))
d.rectangle([14, 1, 17, 3], fill=(250, 50, 50))
d.ellipse([25, 4, 30, 9], fill=(250, 220, 40))
img.quantize(colors=16).save(sys.argv[1])
