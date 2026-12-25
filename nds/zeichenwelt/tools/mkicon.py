#!/usr/bin/env python3
"""Generate icon.bmp (32x32, 16 colors): a pencil drawing a little figure."""
import sys
from PIL import Image, ImageDraw
img = Image.new("RGB", (32, 32), (250, 246, 230))
d = ImageDraw.Draw(img)
d.ellipse([6, 4, 16, 14], outline=(30, 40, 160), width=2)          # sketched head
d.line([11, 14, 11, 23], fill=(30, 40, 160), width=2)                # body
d.line([5, 17, 17, 17], fill=(30, 40, 160), width=2)                 # arms
d.line([11, 23, 6, 29], fill=(30, 40, 160), width=2)                 # legs
d.line([11, 23, 16, 29], fill=(30, 40, 160), width=2)
d.polygon([(19, 28), (21, 22), (29, 4), (31, 6), (24, 24)], fill=(250, 200, 30), outline=(120, 80, 10))
d.polygon([(19, 28), (21, 22), (24, 24)], fill=(240, 200, 160))
d.point((19, 28), fill=(20, 20, 20))
d.rectangle([27, 2, 31, 6], fill=(240, 110, 140))
img.quantize(colors=16).save(sys.argv[1])
