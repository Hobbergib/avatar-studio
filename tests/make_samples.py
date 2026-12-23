"""Creates picture files that cover the formats and faults the app must handle."""
import os, struct, sys
import numpy as np
from PIL import Image, ImageDraw

out = sys.argv[1]
os.makedirs(out, exist_ok=True)
P = lambda n: os.path.join(out, n)

def scene(w, h, alpha=False):
    y, x = np.mgrid[0:h, 0:w].astype(np.float32)
    a = np.zeros((h, w, 4), np.uint8)
    a[..., 0] = 255 * x / w
    a[..., 1] = 255 * y / h
    a[..., 2] = 128 + 100 * np.sin(x / w * 9)
    a[..., 3] = 255
    im = Image.fromarray(a, "RGBA")
    d = ImageDraw.Draw(im)
    s = min(w, h)
    d.rectangle([0, 0, s // 5, s // 5], fill=(255, 0, 0, 255))          # top left: red
    d.rectangle([w - s // 5, 0, w, s // 5], fill=(0, 255, 0, 255))      # top right: green
    d.rectangle([0, h - s // 5, s // 5, h], fill=(0, 0, 255, 255))      # bottom left: blue
    d.ellipse([w / 2 - s / 4, h / 2 - s / 4, w / 2 + s / 4, h / 2 + s / 4], fill=(250, 220, 90, 255))
    if alpha:
        m = Image.new("L", (w, h), 0)
        ImageDraw.Draw(m).ellipse([s * .05, s * .05, w - s * .05, h - s * .05], fill=255)
        im.putalpha(m)
    return im

s = scene(1200, 800)
s.convert("RGB").save(P("photo.jpg"), quality=92)
s.convert("RGB").save(P("progressive.jpg"), quality=90, progressive=True)
s.convert("L").save(P("gray.jpg"))
s.convert("RGB").convert("CMYK").save(P("cmyk.jpg"), quality=95)
s.save(P("photo.png"))
scene(1200, 800, True).save(P("alpha.png"))
s.convert("P", palette=Image.ADAPTIVE).save(P("palette.png"))
s.convert("RGB").save(P("photo.bmp"))
s.convert("RGB").save(P("photo.webp"), quality=90)
scene(1200, 800, True).save(P("alpha.webp"), lossless=True)
frames = [scene(300, 300).convert("RGB"), Image.new("RGB", (300, 300), (9, 9, 9))]
frames[0].save(P("anim.webp"), save_all=True, append_images=frames[1:], duration=100, lossless=True)
frames[0].save(P("anim.gif"), save_all=True, append_images=frames[1:], duration=100)
big = scene(6000, 4000).convert("RGB")
big.save(P("phone24mp.jpg"), quality=90)
big.save(P("big-progressive.jpg"), quality=80, progressive=True, subsampling=0)  # these two have to be in memory whole
big.save(P("big-lossless.webp"), lossless=True, quality=0, method=0)
flat = Image.new("RGB", (8000, 6000), (90, 140, 200))
flat.save(P("huge-lossless.webp"), lossless=True, quality=0, method=0)
flat.save(P("huge-lossy.webp"), quality=20, method=0)
shot = scene(1920, 1080).convert("RGB")      # like the PS4's own screenshots, about a megabyte
rng = np.random.default_rng(1)
shot = Image.fromarray(np.clip(np.asarray(shot, np.int16) + rng.integers(-14, 15, (1080, 1920, 1)), 0, 255).astype(np.uint8))
shot.save(P("screenshot.jpg"), quality=88)
for o in range(1, 9):   # store it turned, tagged so that a viewer shows it upright
    t = {1: None, 2: Image.FLIP_LEFT_RIGHT, 3: Image.ROTATE_180, 4: Image.FLIP_TOP_BOTTOM, 5: Image.TRANSPOSE,
         6: Image.ROTATE_90, 7: Image.TRANSVERSE, 8: Image.ROTATE_270}[o]
    im = s if t is None else s.transpose(t)
    e = Image.Exif(); e[0x0112] = o
    im.convert("RGB").save(P(f"exif{o}.jpg"), quality=95, exif=e)
scene(1, 1).convert("RGB").save(P("one.png"))
scene(3000, 12).convert("RGB").save(P("strip.png"))
data = open(P("photo.jpg"), "rb").read()
open(P("cut.jpg"), "wb").write(data[:200])
open(P("half.jpg"), "wb").write(data[:len(data) // 2])
open(P("cut.png"), "wb").write(open(P("photo.png"), "rb").read()[:3000])
open(P("cut.webp"), "wb").write(open(P("photo.webp"), "rb").read()[:3000])
open(P("empty.jpg"), "wb").close()
open(P("text.jpg"), "wb").write(b"this is not a picture at all, sorry")
open(P("mislabelled.jpg"), "wb").write(open(P("photo.png"), "rb").read())
png = bytearray(open(P("photo.png"), "rb").read()); png[16:24] = struct.pack(">II", 60000, 60000)
open(P("bomb.png"), "wb").write(png)
