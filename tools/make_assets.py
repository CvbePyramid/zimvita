#!/usr/bin/env python3
"""Generate the LiveArea artwork (original, simple) -> sce_sys/. Needs Pillow."""
import glob, os
from PIL import Image, ImageDraw, ImageFont

def font(size):
    for pat in ("/usr/share/fonts/**/DejaVuSans-Bold.ttf", "/usr/share/fonts/**/LiberationSans-Bold.ttf"):
        for f in glob.glob(pat, recursive=True):
            return ImageFont.truetype(f, size)
    return ImageFont.load_default()

def gradient(w, h, top, bot):
    im = Image.new("RGB", (w, h)); d = ImageDraw.Draw(im)
    for y in range(h):
        t = y / (h - 1)
        d.line([(0, y), (w, y)], fill=tuple(int(top[i] + (bot[i] - top[i]) * t) for i in range(3)))
    return im

def mark(d, cx, cy, r, fg):
    """a small map pin"""
    d.ellipse([cx - r, cy - r, cx + r, cy + r], fill=fg)
    d.polygon([(cx - r * 0.8, cy + r * 0.45), (cx + r * 0.8, cy + r * 0.45), (cx, cy + r * 2.0)], fill=fg)
    d.ellipse([cx - r * 0.4, cy - r * 0.4, cx + r * 0.4, cy + r * 0.4], fill=(24, 40, 70))

out = "sce_sys"
# icon0: 128x128
ic = gradient(128, 128, (30, 70, 140), (12, 24, 52)); d = ImageDraw.Draw(ic)
d.rounded_rectangle([6, 6, 121, 121], radius=18, outline=(255, 205, 90), width=3)
f = font(44); w = d.textlength("ZIM", font=f); d.text(((128 - w) / 2, 22), "ZIM", font=f, fill=(255, 255, 255))
mark(d, 64, 88, 14, (255, 205, 90))
ic.save(f"{out}/icon0.png")
# bg0: 840x500
bg = gradient(840, 500, (22, 44, 90), (10, 14, 30)); d = ImageDraw.Draw(bg)
for i in range(0, 840, 60): d.line([(i, 0), (i, 500)], fill=(255, 255, 255, 18), width=1)
for j in range(0, 500, 60): d.line([(0, j), (840, j)], fill=(255, 255, 255, 18), width=1)
bg.save(f"{out}/livearea/contents/bg0.png")
# startup: 280x158
st = gradient(280, 158, (30, 70, 140), (12, 24, 52)); d = ImageDraw.Draw(st)
f = font(38); d.text((20, 40), "ZIM Vita", font=f, fill=(255, 255, 255))
f2 = font(16); d.text((22, 98), "offline articles & maps", font=f2, fill=(255, 205, 90))
st.save(f"{out}/livearea/contents/startup.png")
open(f"{out}/livearea/contents/template.xml", "w").write("""<?xml version="1.0" encoding="utf-8" ?>
<livearea style="a1" format-ver="01.00" content-rev="1">
  <livearea-background>
    <image>bg0.png</image>
  </livearea-background>
  <gate>
    <startup-image>startup.png</startup-image>
  </gate>
</livearea>
""")
print("assets written")
