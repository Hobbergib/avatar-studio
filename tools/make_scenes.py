#!/usr/bin/env python3
"""Paints the backgrounds the editor offers: landscapes, then patterns.

Everything is generated here from noise and geometry, so there is nothing to
license. Writes assets/scenes.pack: a count, then an offset and a length for
each picture, then the WebP files. The last one is a sheet of small copies, six
to a row. With a folder as an argument it also saves each picture there to look
at.

    python3 tools/make_scenes.py [folder] [name ...]
"""
import io
import math
import os
import struct
import sys
from concurrent.futures import ProcessPoolExecutor

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

SIDE = 880
THUMB = 128
BIG = SIDE * 2  # painted at twice the size, then averaged down
Y, X = np.mgrid[0:BIG, 0:BIG].astype(np.float32) / BIG


def rgb(h):
    return np.array([int(h[i:i + 2], 16) for i in (0, 2, 4)], np.float32) / 255


def ramp(t, stops):
    """Colours along t (0..1); stops are (position, 'rrggbb')."""
    at = [s[0] for s in stops]
    c = np.stack([rgb(s[1]) for s in stops])
    return np.stack([np.interp(t, at, c[:, k]) for k in range(3)], -1).astype(np.float32)


def smooth(a, b, v):
    t = np.clip((v - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


def noise(rng, cells, cells_x=None):
    """Smooth noise, 0..1, about `cells` blobs across."""
    n, m = max(1, int(cells)) + 3, max(1, int(cells_x or cells)) + 3
    g = Image.fromarray((rng.random((n, m)) * 65535).astype(np.uint16).astype(np.int32), 'I').convert('F')
    big = g.resize((int(BIG * m / (m - 3)) + 1, int(BIG * n / (n - 3)) + 1), Image.BICUBIC)
    return np.clip(np.asarray(big, np.float32)[:BIG, :BIG] / 65535, 0, 1)


def fbm(rng, cells, octaves=5, gain=0.5, stretch=1.0):
    out, amp, total = 0, 1.0, 0
    for _ in range(octaves):
        out = out + noise(rng, cells, cells * stretch) * amp
        total += amp
        amp *= gain
        cells *= 2
    return out / total


def line(rng, cells, octaves=6, gain=0.5):
    """Smooth noise along x, about -0.5..0.5."""
    x = np.arange(BIG) / BIG
    out, amp, total = np.zeros(BIG), 1.0, 0
    for _ in range(octaves):
        k = rng.random(int(cells) + 4)
        p = x * cells
        i = p.astype(int)
        f = p - i
        f = f * f * (3 - 2 * f)
        out += (k[i] * (1 - f) + k[i + 1] * f) * amp
        total += amp
        amp *= gain
        cells *= 2.03
    return (out / total - 0.5).astype(np.float32)


def peaks(rng, cells, octaves=6, gain=0.5):
    """Like line(), with sharp tops."""
    x = np.arange(BIG) / BIG
    out, amp, total = np.zeros(BIG), 1.0, 0
    for _ in range(octaves):
        k = rng.random(int(cells) + 4)
        p = x * cells
        i = p.astype(int)
        out += (k[i] * (1 - (p - i)) + k[i + 1] * (p - i)) * amp
        total += amp
        amp *= gain
        cells *= 2.03
    return (out / total - 0.5).astype(np.float32)


def under(top):
    """Coverage of everything below a line (one height per column)."""
    return np.clip((Y - top[None, :]) * BIG + 0.5, 0, 1)[..., None]


def put(img, cover, colour):
    return img * (1 - cover) + colour * cover


def glow(img, cx, cy, r, colour, strength=1.0, power=2.0):
    d = np.hypot(X - cx, Y - cy) / r
    return img + (np.exp(-d ** power) * strength)[..., None] * rgb(colour)


def disc(cx, cy, r):
    return np.clip((r - np.hypot(X - cx, Y - cy)) * BIG + 0.5, 0, 1)[..., None]


def stars(rng, n, fade=None, big=0.12):
    s = np.zeros((BIG, BIG), np.float32)
    for _ in range(n):
        x, y = rng.random(2)
        b = rng.random() ** 3 * 0.9 + 0.1
        r = 1.3 + (rng.random() < big) * rng.random() * 3
        i, j, k = int(y * BIG), int(x * BIG), int(r * 3) + 1
        a, c = slice(max(0, i - k), i + k + 1), slice(max(0, j - k), j + k + 1)
        d2 = ((Y[a, c] * BIG - i) ** 2 + (X[a, c] * BIG - j) ** 2)
        s[a, c] = np.maximum(s[a, c], b * np.exp(-d2 / (r * r)))
    return s if fade is None else s * fade


def pine(draw, x, base, h, fill, rng):
    """One fir tree as a stack of ragged skirts."""
    w = h * 0.36
    draw.rectangle([x - h * 0.018, base - h * 0.14, x + h * 0.018, base + 4], fill=fill)
    tiers = 9
    for i in range(tiers):
        t = i / tiers
        y0 = base - h * (0.10 + 0.90 * t)
        half = w * 0.5 * (1 - t) ** 0.9 + h * 0.012
        top = y0 - h * 0.17
        pts = [(x, top)]
        for k in range(1, 6):
            q = k / 5
            pts.append((x + half * q * (0.86 + 0.25 * rng.random()), top + (y0 - top) * q + h * 0.012 * (k % 2)))
        for k in range(5, 0, -1):
            q = k / 5
            pts.append((x - half * q * (0.86 + 0.25 * rng.random()), top + (y0 - top) * q + h * 0.012 * (k % 2)))
        draw.polygon(pts, fill=fill)


def layer_of(paint):
    m = Image.new('L', (BIG, BIG), 0)
    paint(ImageDraw.Draw(m))
    return (np.asarray(m, np.float32) / 255)[..., None]


def finish(img, rng=None, grain=0.012):
    img = np.clip(img, 0, 1)
    img = img.reshape(SIDE, 2, SIDE, 2, 3).mean((1, 3))
    rng = rng or np.random.default_rng(1)
    img = img + (rng.random((SIDE, SIDE, 1)) - 0.5) * grain  # hides banding
    return Image.fromarray((np.clip(img, 0, 1) * 255 + 0.5).astype(np.uint8))


# ---- Landscapes -------------------------------------------------------------

def dawn():
    rng = np.random.default_rng(11)
    img = ramp(Y, [(0, '2b3a6b'), (0.22, '7a5a94'), (0.40, 'e58a8a'), (0.52, 'ffc48a'), (0.62, 'ffe3b0'), (1, 'ffe3b0')])
    img = glow(img, 0.64, 0.50, 0.26, 'ffb066', 0.55)
    img = put(img, disc(0.64, 0.475, 0.052), rgb('fff4d6'))
    tones = ['d99a9b', 'b4788f', '8a5b80', '5c4470', '362f56', '1c1d3a']
    for i, c in enumerate(tones):
        top = 0.47 + i * 0.088 - peaks(rng, 3.2 + i * 0.5, 7, 0.52) * (0.34 - i * 0.02)
        haze = smooth(0, 0.20, Y - top[None, :])[..., None]
        near = rgb(c)
        far = near * 0.72 + rgb('ffcf9f') * 0.28 if i < 5 else near
        img = put(img, under(top), near * (1 - haze) + far * haze)
    return finish(img)


def forest():
    rng = np.random.default_rng(5)
    img = ramp(Y, [(0, 'dfeae6'), (0.45, 'b9d0cb'), (1, '7ea39d')])
    img = glow(img, 0.36, 0.20, 0.30, 'fffbe8', 0.10)
    tones = ['a9c4bf', '86aaa5', '5f8a86', '3b6766', '1f4447', '0e272b']
    for i, c in enumerate(tones):
        base = 0.42 + i * 0.105 + line(rng, 2.5, 3) * 0.10
        h = 0.10 + i * 0.052
        n = int(46 - i * 6)

        def paint(d, base=base, h=h, n=n):
            for x in np.sort(rng.random(n) * 1.1 - 0.05):
                k = min(BIG - 1, max(0, int(x * BIG)))
                pine(d, x * BIG, (base[k] + 0.03) * BIG, h * (0.62 + 0.6 * rng.random()) * BIG, 255, rng)
        img = put(img, np.maximum(layer_of(paint), under(base)), rgb(c))
        mist = smooth(0.0, 0.16, Y - base[None, :]) * (0.62 - i * 0.09) * (0.65 + 0.7 * fbm(rng, 3, 3))
        img = put(img, np.clip(mist, 0, 1)[..., None], rgb('dbe9e5'))
    return finish(img)


def sea():
    rng = np.random.default_rng(21)
    hz = 0.56
    img = ramp(Y / hz, [(0, '31407c'), (0.35, '8a5a9a'), (0.62, 'ee7f74'), (0.85, 'ffb35c'), (1, 'ffd98a')])
    cloud = fbm(rng, 3, 5, 0.55, 0.34)
    band = smooth(0.50, 0.74, cloud) * smooth(0.52, 0.28, Y) * 0.6
    img = put(img, band[..., None], ramp(Y / hz, [(0, '4d4a86'), (0.5, 'c9688a'), (1, 'ff9d6b')]))
    img = glow(img, 0.5, hz - 0.03, 0.30, 'ffb04d', 0.35)
    img = put(img, disc(0.5, hz - 0.055, 0.085), ramp(Y, [(hz - 0.14, 'fff6d0'), (hz, 'ffd070')]))
    depth = np.clip((Y - hz) / (1 - hz), 0, 1)
    water = ramp(depth, [(0, 'e68a63'), (0.10, 'b9617a'), (0.4, '5d4680'), (1, '1e2450')])
    # Short bright dashes, longer and further apart towards the viewer.
    dashes = Image.new('L', (BIG, BIG), 0)
    dim = Image.new('L', (BIG, BIG), 0)
    d, e = ImageDraw.Draw(dashes), ImageDraw.Draw(dim)
    y = hz + 0.004
    while y < 1.0:
        t = (y - hz) / (1 - hz)
        thick = 0.0011 + 0.0062 * t
        for _ in range(int(20 - 9 * t)):
            w = (0.012 + 0.075 * t) * (0.4 + rng.random())
            x = 0.5 + rng.normal() * (0.040 + 0.10 * t)
            yy = y + (rng.random() - 0.5) * thick * 2
            d.ellipse([(x - w) * BIG, (yy - thick * 0.5) * BIG, (x + w) * BIG, (yy + thick * 0.5) * BIG], fill=int(150 + 105 * rng.random()))
        for _ in range(16):
            w = (0.02 + 0.09 * t) * (0.4 + rng.random())
            x = rng.random()
            e.ellipse([(x - w) * BIG, (y - thick * 0.4) * BIG, (x + w) * BIG, (y + thick * 0.4) * BIG], fill=int(120 + 100 * rng.random()))
        y += thick * 1.75
    soft = lambda m: (np.asarray(m.filter(ImageFilter.GaussianBlur(1.6)), np.float32) / 255)[..., None]
    water = put(water, soft(dim) * 0.22, rgb('f39a8f'))
    water = put(water, soft(dashes) * (0.95 - depth[..., None] * 0.35), rgb('ffd68c'))
    return finish(np.where((Y > hz)[..., None], water, img))


def dunes():
    rng = np.random.default_rng(31)
    img = ramp(Y, [(0, '3f7fb5'), (0.28, '9cc4d4'), (0.44, 'f6dcb4'), (1, 'f6dcb4')])
    img = glow(img, 0.24, 0.17, 0.10, 'fff0c8', 0.35)
    img = put(img, disc(0.24, 0.17, 0.045), rgb('fff8e0'))
    x = np.arange(BIG) / BIG
    # Each dune: a long back rising to a crest, then a shaded face.
    for i, (y0, h, crest, wide) in enumerate([(0.47, 0.05, 0.70, 0.55), (0.55, 0.09, 0.28, 0.60), (0.66, 0.13, 0.86, 0.75), (0.80, 0.19, 0.42, 0.85), (1.02, 0.20, 1.02, 0.95)]):
        f = i / 4
        u = (x - crest) / wide
        back = np.exp(-np.abs(np.minimum(u, 0)) ** 1.5 * 3.0)
        face = np.exp(-np.abs(np.maximum(u, 0)) ** 1.25 * 5.5)
        top = (y0 - h * np.where(u < 0, back, face) + line(rng, 3, 2) * 0.012).astype(np.float32)
        d = Y - top[None, :]
        # The crest line wanders down towards the viewer and splits light from shade.
        split = crest + (d * (0.75 + 0.5 * f)) * (1 if i % 2 else -0.8) + np.sin(d * 22 + i) * 0.018
        shade = smooth(-0.006, 0.010 + d * 0.10, X - split)
        lit = ramp(np.clip(d * 1.9, 0, 1), [(0, 'fbdca6'), (0.5, 'efb871'), (1, 'dd9a52')])
        dark = ramp(np.clip(d * 1.7, 0, 1), [(0, 'b56e3b'), (1, '8f4f2a')])
        col = lit * (1 - shade[..., None]) + dark * shade[..., None]
        ripple = np.sin(d * 420 / (0.6 + 1.6 * f) + X * 34 + fbm(rng, 6, 3) * 10) * smooth(0.02, 0.16, d) * (0.006 + 0.016 * f)
        far = 0.50 * (1 - f) ** 1.6
        img = put(img, under(top), (col + ripple[..., None]) * (1 - far) + rgb('f0cfa6') * far)
    return finish(img)


def night():
    rng = np.random.default_rng(41)
    img = ramp(Y, [(0, '070b24'), (0.45, '13224e'), (0.75, '34507f'), (0.9, '7d86a6'), (1, '7d86a6')])
    u = (X - 0.5) * 0.80 + (Y - 0.36) * 0.60  # along the band
    v = -(X - 0.5) * 0.60 + (Y - 0.36) * 0.80
    dust = fbm(rng, 5, 6, 0.6)
    band = np.exp(-((v + (dust - 0.5) * 0.16) / 0.115) ** 2) * (0.7 + 0.3 * np.cos(u * 3))
    img = img + (band * (0.25 + 0.75 * dust))[..., None] * (rgb('8d86c9') * 0.62 + rgb('e8a6b0') * 0.10)
    lane = np.exp(-((v + (fbm(rng, 7, 5, 0.6) - 0.5) * 0.22) / 0.028) ** 2)
    img = img * (1 - 0.46 * lane * band)[..., None]
    sky = smooth(0.92, 0.55, Y)
    img = img + (stars(rng, 2600, sky, 0.05) + stars(rng, 2200, band * 1.2, 0.02))[..., None] * rgb('eef2ff')
    for i, c in enumerate(['26355c', '16223f', '0a1226']):
        img = put(img, under(0.72 + i * 0.085 - line(rng, 2.6 + i, 6, 0.42) * 0.20), rgb(c))

    def trees(d):
        for x in np.linspace(-0.02, 1.02, 44):
            pine(d, (x + rng.random() * 0.02) * BIG, 1.02 * BIG, (0.10 + 0.10 * rng.random() + 0.14 * abs(x - 0.5)) * BIG, 255, rng)
    return finish(put(img, layer_of(trees), rgb('050a18')))


def aurora():
    rng = np.random.default_rng(52)
    img = ramp(Y, [(0, '050a1f'), (0.6, '0b2740'), (1, '10404e')])
    img = img + stars(rng, 1700, smooth(0.75, 0.2, Y))[..., None] * 0.85
    x = np.arange(BIG) / BIG
    rays = line(rng, 46, 4, 0.6)
    for k, (base, tall, c1, c2, s) in enumerate([(0.56, 0.42, '3dffa8', '7a4dff', 0.85), (0.44, 0.34, '29e6c0', 'b04dff', 0.55), (0.64, 0.24, '7dff9a', '37c8ff', 0.5)]):
        foot = base + np.sin(x * (4.2 + k) + k * 1.7) * 0.085 + np.sin(x * (9.5 + 2 * k) + k) * 0.03
        up = (foot[None, :] - Y) / tall
        ray = 0.62 + 1.1 * np.roll(rays, 331 * k)[None, :]
        body = np.where(up > 0, np.exp(-up * 3.1) * smooth(0, 0.045, up), np.exp(up * 34) * 0)
        img = img + (body * ray * s)[..., None] * (rgb(c1) + (rgb(c2) - rgb(c1)) * np.clip(up * 1.7, 0, 1)[..., None])
    img = put(img, under(0.70 - peaks(rng, 4, 7, 0.5) * 0.26), rgb('0d2436') * 1.0)
    top = 0.80 - line(rng, 2.5, 4, 0.4) * 0.14
    snow = ramp(np.clip((Y - top[None, :]) / 0.2, 0, 1), [(0, '4f9a9c'), (0.35, '2b6273'), (1, '16384c')])
    return finish(put(img, under(top), snow))


def alps():
    rng = np.random.default_rng(66)
    img = ramp(Y, [(0, '2f74bd'), (0.45, '8fc3e6'), (0.7, 'dcecf4'), (1, 'dcecf4')])
    c = smooth(0.54, 0.80, fbm(rng, 3, 6, 0.55, 0.6)) * smooth(0.42, 0.08, Y)
    img = put(img, c[..., None] * 0.75, rgb('ffffff'))
    x = np.arange(BIG) / BIG
    for i, (blue, summits) in enumerate([(0.55, [(0.10, 0.36, 0.9), (0.52, 0.33, 0.8), (0.93, 0.30, 0.9)]), (0.0, [(0.30, 0.22, 1.05), (0.66, 0.34, 1.0), (1.02, 0.42, 1.1), (-0.05, 0.46, 1.1)])]):
        jag = peaks(rng, 13, 6, 0.55) * 0.055 + peaks(rng, 5, 3) * 0.05
        top = np.min([sy + np.abs(x - sx) * k * (1 + 0.25 * np.sign(x - sx)) for sx, sy, k in summits], 0) + jag
        top = np.minimum(top, 0.80).astype(np.float32)
        d = Y - top[None, :]
        # Ribs run down from each summit: folded noise, stretched downhill.
        near = np.stack([sy + np.abs(x - sx) * k for sx, sy, k in summits])
        share = np.exp(-(near - near.min(0)) * 26)
        share /= share.sum(0)
        ribs = np.zeros_like(Y)
        bend, jitter = (fbm(rng, 4, 3, 0.45) - 0.5) * 4.2, (fbm(rng, 9, 4, 0.45) - 0.5) * 1.1
        for (sx, sy, _), part in zip(summits, share):
            turn, out = np.arctan2(X - sx, Y - sy + 0.10), np.hypot(X - sx, Y - sy + 0.10)
            for k, amount in ((4, 1.0), (9, 0.60), (19, 0.26)):
                w = turn * k + bend + out * 2
                ribs += (np.abs((w / np.pi) % 2 - 1) - 0.5) * amount * part[None, :].astype(np.float32)
        ribs += jitter
        g = np.gradient(ribs, axis=1) * BIG * 0.052 - np.gradient(ribs, axis=0) * BIG * 0.016
        lit = smooth(-1.0, 1.0, -g)
        snow = ramp(lit, [(0, '5f86b4'), (0.42, 'a9c4e0'), (0.62, 'eaf3fb'), (1, 'ffffff')])
        stone = ramp(lit, [(0, '35425a'), (0.6, '66728a'), (1, '98a2b2')])
        bare = smooth(0.42, 0.66, d * 1.15 + ribs * 0.10 + (fbm(rng, 30, 4, 0.6) - 0.5) * 0.65 + 0.10)
        col = snow * (1 - bare[..., None]) + stone * bare[..., None]
        img = put(img, under(top), col * (1 - blue) + rgb('b3d2ea') * blue)
        img = put(img, (smooth(0.50, 0.86, Y) * 0.55 * (Y > 0.3))[..., None], rgb('d5e6ef'))
    for i, col in enumerate(['5f8f86', '35675b', '1b4237']):
        base = 0.80 + i * 0.07 - line(rng, 2.4, 3) * 0.08

        def paint(d, base=base, i=i):
            for x0 in np.sort(rng.random(96 - i * 24) * 1.06 - 0.03):
                k = min(BIG - 1, max(0, int(x0 * BIG)))
                pine(d, x0 * BIG, (base[k] + 0.02) * BIG, (0.055 + i * 0.03) * (0.6 + 0.7 * rng.random()) * BIG, 255, rng)
        img = put(img, np.maximum(layer_of(paint), under(base)), rgb(col))
    return finish(img)


def city():
    rng = np.random.default_rng(71)
    img = ramp(Y, [(0, '0d1030'), (0.40, '3a2a66'), (0.66, 'a5497f'), (0.82, 'ff8a6b'), (1, 'ffb27a')])
    img = img + stars(rng, 420, smooth(0.45, 0.05, Y))[..., None] * 0.8
    img = put(img, disc(0.74, 0.20, 0.052), rgb('fff0d8'))
    img = glow(img, 0.74, 0.20, 0.16, 'ffcfa8', 0.18)
    for i, (c, lamp, chance) in enumerate([('5b3a78', 'd98a8a', 0.12), ('34265c', 'ffc27a', 0.34), ('12122f', 'ffd98a', 0.42)]):
        solid = Image.new('L', (BIG, BIG), 0)
        lights = Image.new('L', (BIG, BIG), 0)
        d, e = ImageDraw.Draw(solid), ImageDraw.Draw(lights)
        x = -20
        while x < BIG:
            w = int(BIG * (0.045 + 0.055 * rng.random()) * (0.85 + 0.25 * i))
            mid = (x + w / 2) / BIG
            h = (0.24 + 0.30 * rng.random() * math.exp(-((mid - 0.42) / 0.33) ** 2) * 1.5 + 0.10 * rng.random()) * (1 - i * 0.17)
            top = int(BIG * (1 - h - 0.02 * i))
            d.rectangle([x, top, x + w, BIG], fill=255)
            kind = rng.random()
            if kind < 0.28:
                d.rectangle([x + w * 0.25, top - w * 0.22, x + w * 0.75, top], fill=255)
            elif kind < 0.42:
                d.polygon([(x, top), (x + w / 2, top - w * 0.55), (x + w, top)], fill=255)
            if kind < 0.35:
                d.rectangle([x + w / 2 - 3, top - w * 0.95, x + w / 2 + 3, top], fill=255)
            step, size = 26 + 5 * i, 11 + 3 * i
            for wy in range(top + 22, BIG, step + 5):
                for wx in range(x + 14, x + w - size - 6, step):
                    if rng.random() < chance:
                        e.rectangle([wx, wy, wx + size, wy + size + 5], fill=int(120 + 135 * rng.random()))
            x += w + int(rng.random() * 10)
        img = put(img, (np.asarray(solid, np.float32) / 255)[..., None], rgb(c) * (1 - 0.0) + 0)
        m = (np.asarray(lights, np.float32) / 255)[..., None]
        soft = (np.asarray(lights.filter(ImageFilter.GaussianBlur(14)), np.float32) / 255)[..., None]
        img = put(img, m * 0.95, rgb(lamp)) + soft * rgb(lamp) * 0.22
    return finish(img)


def hills():
    rng = np.random.default_rng(83)
    img = ramp(Y, [(0, '3c93d6'), (0.45, 'a8dcf2'), (0.6, 'eaf7ee'), (1, 'eaf7ee')])

    def cloud(cx, cy, s):
        m = Image.new('L', (BIG, BIG), 0)
        d = ImageDraw.Draw(m)
        for _ in range(26):
            r = s * (0.25 + 0.35 * rng.random()) * BIG
            x, y = (cx + s * rng.normal() * 0.72) * BIG, (cy - abs(rng.normal()) * s * 0.26) * BIG
            d.ellipse([x - r, y - r * 0.8, x + r, y + r * 0.8], fill=255)
        d.rectangle([0, int((cy + s * 0.16) * BIG), BIG, BIG], fill=0)
        return (np.asarray(m.filter(ImageFilter.GaussianBlur(9)), np.float32) / 255)[..., None]
    for cx, cy, s in ((0.24, 0.24, 0.115), (0.74, 0.16, 0.085), (0.60, 0.36, 0.055)):
        c = cloud(cx, cy, s)
        img = put(img, c, ramp(np.clip((Y - cy) / (s * 0.5) * 0.5 + 0.7, 0, 1), [(0, 'ffffff'), (0.6, 'ffffff'), (1, 'c5dcec')]))
    for i, (a, b) in enumerate([('b4d89a', '8fc488'), ('93cb70', '6bb060'), ('6db84e', '46993f'), ('4aa03c', '2a7a34')]):
        x = np.arange(BIG) / BIG
        top = (0.54 + i * 0.115 - np.sin(x * (3.2 + i * 0.8) + i * 2.3) * (0.055 + i * 0.012) - line(rng, 2, 2) * 0.04).astype(np.float32)
        d = np.clip((Y - top[None, :]) / 0.28, 0, 1)
        img = put(img, under(top), ramp(d, [(0, a), (1, b)]) + ((fbm(rng, 34, 2) - 0.5) * 0.05)[..., None])
        if i in (1, 2):
            def trees(dr, top=top, i=i):
                for x0 in rng.random(9 + i * 3):
                    k = int(x0 * (BIG - 1))
                    r = (0.010 + 0.007 * i) * BIG * (0.7 + 0.6 * rng.random())
                    y0 = (top[k] + 0.012 + 0.05 * rng.random()) * BIG
                    dr.rectangle([k - r * 0.12, y0 - r, k + r * 0.12, y0 + r * 0.5], fill=255)
                    for dx, dy, q in ((0, -1.5, 1), (-0.6, -1.0, 0.75), (0.6, -1.0, 0.75)):
                        dr.ellipse([k + dx * r - r * q, y0 + dy * r - r * q, k + dx * r + r * q, y0 + dy * r + r * q], fill=255)
            img = put(img, layer_of(trees), rgb(['', '4f9a55', '2f7a3c'][i]))
    return finish(img)


def beach():
    rng = np.random.default_rng(97)
    hz = 0.47
    img = ramp(Y / hz, [(0, '1f86cf'), (0.6, '7cc9ec'), (1, 'd8f3f6')])
    c = smooth(0.56, 0.82, fbm(rng, 3, 6, 0.55, 0.42)) * smooth(0.46, 0.2, Y)
    img = put(img, c[..., None] * 0.85, rgb('ffffff'))
    depth = np.clip((Y - hz) / (1 - hz), 0, 1)
    water = ramp(depth, [(0, '0f6fa8'), (0.25, '159fc0'), (0.55, '4fd0cc'), (1, 'b7f0df')])
    r = np.sin(fbm(rng, 9, 4, 0.55, 0.3) * 24 + 40 / (depth + 0.25))
    water = water + (smooth(0.55, 1, r) * 0.13 * (1 - depth))[..., None]
    img = np.where((Y > hz)[..., None], water, img)
    x = np.arange(BIG) / BIG
    shore = (0.86 - 0.22 * x ** 1.5 + np.sin(x * 7) * 0.012).astype(np.float32)
    d = Y - shore[None, :]
    sand = ramp(np.clip(d / 0.3, 0, 1), [(0, 'e2c391'), (0.12, 'f4dfae'), (1, 'f8e8c2')]) + ((fbm(rng, 60, 2) - 0.5) * 0.06)[..., None]
    img = put(img, under(shore), sand)
    foam = np.exp(-((d + 0.006 + (fbm(rng, 14, 3) - 0.5) * 0.028) / 0.011) ** 2)
    img = put(img, np.clip(foam * 1.1, 0, 1)[..., None], rgb('ffffff'))

    def palm(dr, x0, y0, h, lean):
        pts = [(x0 + lean * h * (t ** 1.7), y0 - h * t) for t in np.linspace(0, 1, 160)]
        for i, (px, py) in enumerate(pts):
            w = h * (0.034 - 0.017 * i / 159) * (1 + 0.05 * math.sin(i * 0.9))
            dr.ellipse([px - w, py - w, px + w, py + w], fill=255)
        cx, cy = pts[-1]
        for a in np.linspace(-0.25, math.pi + 0.25, 9):
            length = h * (0.50 + 0.10 * rng.random())
            rib = []
            for t in np.linspace(0, 1, 18):
                rib.append((cx + math.cos(a) * length * t, cy - math.sin(a) * length * t * 0.62 + length * 0.62 * t * t))
            for k in range(1, 18):
                px, py = rib[k]
                q = math.sin(math.pi * min(1, k / 17 * 0.93 + 0.07)) * length * 0.20
                dr.line([rib[k - 1], rib[k]], fill=255, width=7)
                for s in (-1, 1):
                    dr.line([(px, py), (px + s * q * 0.5 + math.cos(a) * q * 0.4, py + q * (0.75 if s > 0 else 0.55))], fill=255, width=6)
    trees = layer_of(lambda dr: (palm(dr, 0.90 * BIG, 0.86 * BIG, 0.50 * BIG, -0.30), palm(dr, 0.985 * BIG, 0.90 * BIG, 0.38 * BIG, -0.12)))
    return finish(put(img, trees, ramp(Y, [(0.3, '1c5a43'), (0.6, '3f4a32'), (0.9, '5a4630')])))


def space():
    rng = np.random.default_rng(107)
    img = np.zeros((BIG, BIG, 3), np.float32) + rgb('060614')
    # Clouds bent by other clouds look like gas rather than fog.
    wx, wy = fbm(rng, 2.2, 5, 0.52) - 0.5, fbm(rng, 2.2, 5, 0.52) - 0.5
    gas = fbm(rng, 4, 7, 0.60)
    across = (X - 0.5) * 0.72 + (Y - 0.5) * 0.70 + wx * 0.55
    along = -(X - 0.5) * 0.70 + (Y - 0.5) * 0.72 + wy * 0.55
    band = np.exp(-(across / 0.27) ** 2)
    body = band * smooth(0.22, 0.80, gas)
    hue = np.clip(0.5 + along * 0.95 + (gas - 0.5) * 0.7, 0, 1)
    tint = ramp(hue, [(0, '2456d8'), (0.28, '3a8fe8'), (0.50, '8a4fe0'), (0.74, 'd8429a'), (1, 'ff7a5c')])
    img = img + body[..., None] * tint * 0.95
    core = np.exp(-((across / 0.10) ** 2 + (along / 0.26) ** 2)) * smooth(0.30, 0.85, gas)
    img = img + core[..., None] * rgb('ffd9c4') * 0.62
    dark = smooth(0.50, 0.74, fbm(rng, 5, 6, 0.58)) * band
    img = img * (1 - 0.72 * dark)[..., None]
    img = img + (stars(rng, 3000, None, 0.03) * 0.9 + stars(rng, 1800, np.clip(band * 1.3, 0, 1), 0.01) * 0.7)[..., None] * rgb('f2f4ff')
    # A few bright ones with a glow and thin rays.
    for x, y, r, c in ((0.20, 0.24, 1.0, 'cfe2ff'), (0.79, 0.17, 0.62, 'ffffff'), (0.86, 0.70, 0.85, 'ffe3cf'), (0.13, 0.80, 0.55, 'e6dcff'), (0.55, 0.90, 0.5, 'ffffff')):
        dx, dy = np.abs(X - x), np.abs(Y - y)
        d = np.hypot(dx, dy)
        shine = np.exp(-(d / (0.0042 * r)) ** 2) * 1.6 + np.exp(-d / (0.017 * r)) * 0.42
        shine += (np.exp(-dy / 0.0011) * np.exp(-dx / (0.030 * r)) + np.exp(-dx / 0.0011) * np.exp(-dy / (0.030 * r))) * 0.75
        img = img + shine[..., None] * rgb(c)
    return finish(img)


def blossom():
    rng = np.random.default_rng(118)
    img = ramp(Y, [(0, '9fd0ea'), (0.55, 'd9e9f3'), (1, 'ffe1e8')])
    img = glow(img, 0.75, 0.70, 0.40, 'fff4f0', 0.16)
    page = Image.fromarray((np.clip(img, 0, 1) * 255).astype(np.uint8))
    pinks = [(255, 214, 226), (255, 190, 210), (250, 164, 192), (255, 232, 238)]

    def flower(d, cx, cy, r, col):
        turn = rng.random() * 6.3
        for k in range(5):
            q = turn + k * 2 * math.pi / 5
            px, py = cx + math.cos(q) * r * 0.60, cy + math.sin(q) * r * 0.60
            d.ellipse([px - r * 0.52, py - r * 0.52, px + r * 0.52, py + r * 0.52], fill=col + (255,))
        d.ellipse([cx - r * 0.19, cy - r * 0.19, cx + r * 0.19, cy + r * 0.19], fill=(222, 88, 124, 255))

    def bough(d, a, b, c, w, r, wood, thick):
        """A curved bough from a by b to c, with twigs and flowers."""
        pts = [((1 - t) ** 2 * np.array(a) + 2 * t * (1 - t) * np.array(b) + t * t * np.array(c)) * BIG for t in np.linspace(0, 1, 60)]
        spots = []
        for i in range(59):
            k = w * BIG * (1 - 0.75 * i / 59)
            d.line([tuple(pts[i]), tuple(pts[i + 1])], fill=wood, width=max(3, int(k)))
            d.ellipse([pts[i][0] - k / 2, pts[i][1] - k / 2, pts[i][0] + k / 2, pts[i][1] + k / 2], fill=wood)
            if i > 6 and i % 6 == 0:
                along = math.atan2(*(pts[i + 1] - pts[i])[::-1]) + (0.8 if i % 12 else -0.8) + rng.normal() * 0.15
                size, x, y = BIG * (0.05 + 0.06 * rng.random()) * thick, *pts[i]
                for _ in range(6):
                    x2, y2 = x + math.cos(along) * size / 6, y + math.sin(along) * size / 6
                    d.line([(x, y), (x2, y2)], fill=wood, width=max(3, int(k * 0.4)))
                    x, y, along = x2, y2, along + rng.normal() * 0.12
                spots += [(x, y, 6), ((x + pts[i][0]) / 2, (y + pts[i][1]) / 2, 3)]
        spots.append((*pts[-1], 7))
        for x, y, n in spots:
            for _ in range(int(n * thick)):
                flower(d, x + rng.normal() * r * BIG * 1.25, y + rng.normal() * r * BIG * 1.05, r * BIG * (0.75 + 0.5 * rng.random()), pinks[int(rng.random() * 4)])
    for blur, wood, r, thick, boughs in [
            (15, (160, 130, 138, 255), 0.030, 1.0, [((1.05, 0.55), (0.80, 0.62), (0.62, 0.50), 0.018), ((-0.05, 0.05), (0.25, 0.28), (0.50, 0.20), 0.018)]),
            (0.7, (92, 62, 66, 255), 0.026, 1.0, [((1.06, 0.02), (0.80, 0.22), (0.50, 0.26), 0.030), ((-0.06, 0.34), (0.14, 0.50), (0.36, 0.44), 0.026), ((1.06, 0.40), (0.95, 0.42), (0.80, 0.52), 0.022)])]:
        sheet = Image.new('RGBA', (BIG, BIG), (0, 0, 0, 0))
        d = ImageDraw.Draw(sheet)
        for a, b, c, w in boughs:
            bough(d, a, b, c, w, r, wood, thick)
        for _ in range(20):
            x, y, q = rng.random() * BIG, (0.35 + 0.65 * rng.random()) * BIG, 0.008 * BIG * (0.7 + 0.8 * rng.random())
            petal = Image.new('RGBA', (int(q * 4), int(q * 4)), (0, 0, 0, 0))
            ImageDraw.Draw(petal).ellipse([q, q * 1.35, q * 3, q * 2.65], fill=pinks[int(rng.random() * 3)] + (255,))
            petal = petal.rotate(rng.random() * 180)
            sheet.paste(petal, (int(x), int(y)), petal)
        # Blurred with its colour spread out first, so edges don't turn grey.
        if blur > 1:
            m = np.asarray(sheet, np.float32) / 255
            soft = lambda q: np.asarray(Image.fromarray((q * 255 + 0.5).astype(np.uint8)).filter(ImageFilter.GaussianBlur(blur)), np.float32) / 255
            al = soft(m[..., 3])
            col = np.stack([soft(m[..., k] * m[..., 3]) for k in range(3)], -1)
            base = np.asarray(page, np.float32) / 255
            page = Image.fromarray((np.clip(base * (1 - al[..., None]) + col, 0, 1) * 255).astype(np.uint8))
        else:
            page.paste(sheet, (0, 0), sheet)
    return finish(np.asarray(page, np.float32) / 255)


# ---- Patterns ---------------------------------------------------------------

def dots():
    img = ramp((X + Y) / 2, [(0, 'ff7aa8'), (1, 'ff9a5c')])
    p = 0.125
    u, v = X / p, Y / p
    d1 = np.hypot((u % 1) - 0.5, (v % 1) - 0.5)
    d2 = np.hypot(((u + 0.5) % 1) - 0.5, ((v + 0.5) % 1) - 0.5)
    c = np.clip((0.21 - np.minimum(d1, d2)) * p * BIG + 0.5, 0, 1)
    return finish(put(img, c[..., None], rgb('fff3e8')))


def stripes():
    t = ((X + Y) * 7.0) % 1
    cols = ['1b3b6f', '2f6fb0', '64b5d9', 'f4e9cd', 'f2a65a']
    k = t * len(cols)
    img = np.zeros((BIG, BIG, 3), np.float32)
    for i, c in enumerate(cols):
        d = np.minimum((k - i) % len(cols), (i + 1 - k) % len(cols))
        inside = ((k >= i) & (k < i + 1)).astype(np.float32)
        img += inside[..., None] * rgb(c)
    return finish(img)


def waves():
    img = np.zeros((BIG, BIG, 3), np.float32) + rgb('0f4c75')
    r = 0.0835
    for row in range(-1, 27):
        cy = row * r * 0.5
        for col in range(-1, 8):
            cx = (col + (row % 2) * 0.5) * r * 2
            a = (slice(max(0, int((cy - r) * BIG) - 2), max(0, int((cy + r) * BIG) + 3)), slice(max(0, int((cx - r) * BIG) - 2), max(0, int((cx + r) * BIG) + 3)))
            if a[0].stop <= a[0].start or a[1].stop <= a[1].start:
                continue
            d = np.hypot(X[a] - cx, Y[a] - cy) / r
            if not d.size:
                continue
            aa = r * BIG
            cover = np.clip((1 - d) * aa + 0.5, 0, 1)[..., None]
            rings = np.zeros_like(d)
            for edge, on in ((1.0, 1), (0.86, 0), (0.70, 1), (0.56, 0), (0.40, 1), (0.26, 0)):
                c = np.clip((edge - d) * aa + 0.5, 0, 1)
                rings = rings * (1 - c) + on * c
            sub = ramp(rings, [(0, '11608f'), (1, 'e8f4f8')])
            img[a] = img[a] * (1 - cover) + sub * cover
    return finish(img)


def facets():
    rng = np.random.default_rng(12)
    n = 9
    g = np.stack(np.meshgrid(np.arange(-1, n + 2), np.arange(-1, n + 2)), -1).astype(np.float32)
    g += (rng.random(g.shape) - 0.5) * 0.62
    im = Image.new('RGB', (BIG, BIG))
    d = ImageDraw.Draw(im)

    def tone(p):
        t = np.clip((p[0] * 0.65 + p[1]) / (n * 1.6) + rng.normal() * 0.035, 0, 1)
        c = ramp(np.array([t]), [(0, '2b1a6b'), (0.3, '7a2f9e'), (0.55, 'e0457b'), (0.8, 'ff8b4d'), (1, 'ffd166')])[0]
        return tuple(int(v) for v in np.clip(c * (0.9 + 0.22 * rng.random()), 0, 1) * 255)
    for j in range(n + 2):
        for i in range(n + 2):
            a, b, c, e = g[j, i], g[j, i + 1], g[j + 1, i], g[j + 1, i + 1]
            for tri in ((a, b, c), (b, e, c)) if (i + j) % 2 else ((a, b, e), (a, e, c)):
                d.polygon([tuple(p * BIG / n) for p in tri], fill=tone(np.mean(tri, 0)))
    return finish(np.asarray(im, np.float32) / 255)


def confetti():
    rng = np.random.default_rng(17)
    im = Image.new('RGB', (BIG, BIG), (255, 246, 229))
    d = ImageDraw.Draw(im)
    cols = [(255, 94, 91), (0, 168, 150), (255, 200, 46), (84, 71, 170), (54, 162, 235), (28, 37, 65)]
    cell = 8
    for j in range(-1, cell + 1):
        for i in range(-1, cell + 1):
            x, y = (i + 0.5 + (j % 2) * 0.5 + rng.normal() * 0.09) * BIG / cell, (j + 0.5 + rng.normal() * 0.09) * BIG / cell
            s, a, c, k = BIG / cell * 0.21, rng.random() * 6.3, cols[int(rng.random() * 6)], int(rng.random() * 6)
            turn = lambda pts: [(x + px * math.cos(a) - py * math.sin(a), y + px * math.sin(a) + py * math.cos(a)) for px, py in pts]
            if k == 0:
                d.ellipse([x - s, y - s, x + s, y + s], fill=c)
            elif k == 1:
                d.ellipse([x - s, y - s, x + s, y + s], outline=c, width=int(s * 0.42))
            elif k == 2:
                d.polygon(turn([(0, -s * 1.2), (s * 1.1, s * 0.8), (-s * 1.1, s * 0.8)]), fill=c)
            elif k == 3:
                pts = turn([(-s * 1.5 + s * 0.6 * q, (-1) ** q * s * 0.42) for q in range(6)])
                d.line(pts, fill=c, width=int(s * 0.36), joint='curve')
            elif k == 4:
                d.polygon(turn([(-s * 1.3, -s * 0.24), (s * 1.3, -s * 0.24), (s * 1.3, s * 0.24), (-s * 1.3, s * 0.24)]), fill=c)
            else:
                for q in ((-s * 1.1, -s * 0.26, s * 1.1, s * 0.26), (-s * 0.26, -s * 1.1, s * 0.26, s * 1.1)):
                    d.polygon(turn([(q[0], q[1]), (q[2], q[1]), (q[2], q[3]), (q[0], q[3])]), fill=c)
    return finish(np.asarray(im, np.float32) / 255, grain=0)


def rays():
    cx, cy = 0.5, 0.62
    a = np.arctan2(Y - cy, X - cx) / (2 * np.pi) * 18
    t = a % 1
    r = np.hypot(X - cx, Y - cy)
    aa = np.clip(np.minimum(t, 1 - t) * (2 * np.pi * r / 18) * BIG, 0, 1)
    on = (t < 0.5).astype(np.float32)
    e = np.minimum(np.abs(t - 0.5), np.minimum(t, 1 - t)) * (2 * np.pi * np.maximum(r, 1e-3) / 18) * BIG
    on = np.where(e < 0.5, 0.5 + (on - 0.5) * e * 2, on)
    img = put(ramp(r, [(0, 'ffd35c'), (0.8, 'ff9d2e')]), on[..., None], ramp(r, [(0, 'ffeeb0'), (0.8, 'ffc44d')]))
    return finish(glow(img, cx, cy, 0.10, 'ffffff', 0.22))


def contours():
    rng = np.random.default_rng(23)
    h = fbm(rng, 3, 4, 0.42)
    v = h * 26
    g = np.hypot(np.gradient(v, axis=0), np.gradient(v, axis=1)) + 1e-4
    d = np.abs(v - np.round(v)) / g
    major = (np.round(v) % 5 == 0)
    ink = np.clip(np.where(major, 2.6, 1.3) - d + 0.5, 0, 1)
    img = ramp(h, [(0.2, '123b3a'), (0.5, '1f5a50'), (0.8, '2f7d63')])
    return finish(put(img, (ink * np.where(major, 0.95, 0.6))[..., None], rgb('bfe8c5')))


def bokeh():
    rng = np.random.default_rng(29)
    img = ramp(Y, [(0, '1a1038'), (0.6, '43205e'), (1, '7a2f58')])
    cols = ['ffb454', 'ff6f91', '7ad7f0', 'c08bff', 'ffe29a']
    for k in range(64):
        x, y, r = rng.random(), rng.random() ** 0.8, 0.02 + 0.075 * rng.random() ** 1.6
        d = np.hypot(X - x, Y - y)
        body = np.clip((r - d) * BIG / 7 + 0.5, 0, 1)
        rim = np.exp(-((d - r * 0.93) / (r * 0.07)) ** 2)
        img = img + ((body * (0.16 + 0.24 * rng.random()) + rim * body * 0.18))[..., None] * rgb(cols[int(rng.random() * 5)])
    return finish(img)


def marble():
    rng = np.random.default_rng(37)
    a, b = fbm(rng, 2.2, 4, 0.5), fbm(rng, 2.2, 4, 0.5)
    u, v = X + (a - 0.5) * 0.9, Y + (b - 0.5) * 0.9
    s = np.sin((u * 1.7 + v * 1.1) * 7 + np.sin(v * 9 + a * 6) * 1.5)
    t = s * 0.5 + 0.5
    img = ramp(t, [(0, '0b2545'), (0.3, '13678a'), (0.52, '45c4b0'), (0.68, 'dafdba'), (0.80, 'f7b267'), (1, 'ef476f')])
    shade = np.gradient(s, axis=0) * 60 + np.gradient(s, axis=1) * 40
    return finish(img + np.clip(shade, -0.09, 0.09)[..., None])


def halftone():
    p = 0.030
    c, s = math.cos(math.pi / 4), math.sin(math.pi / 4)
    u, v = (X * c + Y * s) / p, (-X * s + Y * c) / p
    d = np.hypot((u % 1) - 0.5, (v % 1) - 0.5)
    t = np.clip(1.25 - np.hypot(X - 0.12, Y - 0.10) / 1.05, 0, 1)
    on = np.clip((t * 0.60 - d) * p * BIG + 0.5, 0, 1)
    return finish(put(ramp(Y, [(0, 'ffe14d'), (1, 'ffb800')]), on[..., None], rgb('e8304f')), grain=0)


def hexes():
    rng = np.random.default_rng(43)
    r = 0.058
    im = Image.new('RGB', (BIG, BIG), (9, 26, 40))
    d = ImageDraw.Draw(im)
    w, h = math.sqrt(3) * r, 1.5 * r
    for j in range(-1, int(1 / h) + 3):
        for i in range(-1, int(1 / w) + 3):
            cx, cy = (i + (j % 2) * 0.5) * w, j * h
            t = np.clip(0.5 + 0.5 * math.sin(cx * 5 + 1) * math.cos(cy * 4) + rng.normal() * 0.13, 0, 1)
            c = ramp(np.array([t]), [(0, '0d3b52'), (0.5, '12818f'), (0.85, '5fd6b4'), (1, 'd6ffe0')])[0]
            q = r * 0.93
            pts = [((cx + q * math.sin(k * math.pi / 3)) * BIG, (cy + q * math.cos(k * math.pi / 3)) * BIG) for k in range(6)]
            d.polygon(pts, fill=tuple(int(v * 255) for v in c))
    return finish(np.asarray(im, np.float32) / 255)


def shapes():
    """The four controller symbols, scattered in rows."""
    img = ramp((X * 0.4 + Y), [(0, '0a2a6b'), (1.4, '0f56b3')])
    n, p = 6, 1 / 6
    cols = ['5fe0c0', 'ff8f9d', '8fb6ff', 'f2a6e0']
    lay = Image.new('RGBA', (BIG, BIG), (0, 0, 0, 0))
    d = ImageDraw.Draw(lay)
    for j in range(-1, n + 1):
        for i in range(-1, n + 1):
            k = (i + j * 2) % 4
            x, y, s = (i + 0.5 + (j % 2) * 0.5) * p * BIG, (j + 0.5) * p * BIG, p * BIG * 0.21
            c, w = tuple(int(v * 255) for v in rgb(cols[k])) + (235,), int(s * 0.27)
            cap = lambda pts: [d.ellipse([a - w / 2, b - w / 2, a + w / 2, b + w / 2], fill=c) for a, b in pts]
            if k == 0:
                t = [(x, y - s * 1.12), (x + s * 1.1, y + s * 0.82), (x - s * 1.1, y + s * 0.82)]
                d.line(t + [t[0]], fill=c, width=w)
                cap(t)
            elif k == 1:
                d.ellipse([x - s * 1.08, y - s * 1.08, x + s * 1.08, y + s * 1.08], outline=c, width=w)
            elif k == 2:
                a = s * 0.86
                for q in ([(x - a, y - a), (x + a, y + a)], [(x + a, y - a), (x - a, y + a)]):
                    d.line(q, fill=c, width=w)
                    cap(q)
            else:
                a = s * 0.92
                q = [(x - a, y - a), (x + a, y - a), (x + a, y + a), (x - a, y + a)]
                d.line(q + [q[0]], fill=c, width=w)
                cap(q)
    m = np.asarray(lay, np.float32) / 255
    return finish(put(img, m[..., 3:], m[..., :3]))


SCENES = [dawn, forest, sea, dunes, night, aurora, alps, city, hills, beach, space, blossom,
          dots, stripes, waves, facets, confetti, rays, contours, bokeh, marble, halftone, hexes, shapes]


def paint(i):
    im = SCENES[i]()
    out = io.BytesIO()
    im.save(out, 'WEBP', quality=84, method=6)
    return i, im, out.getvalue()


def main():
    folder = sys.argv[1] if len(sys.argv) > 1 else None
    only = set(sys.argv[2:])
    todo = [i for i, f in enumerate(SCENES) if not only or f.__name__ in only]
    files, small = {}, {}
    with ProcessPoolExecutor(max_workers=os.cpu_count()) as pool:
        for i, im, data in pool.map(paint, todo):
            files[i] = data
            small[i] = im.resize((THUMB, THUMB), Image.LANCZOS)
            if folder:
                os.makedirs(folder, exist_ok=True)
                im.save(f'{folder}/{i:02d}-{SCENES[i].__name__}.png')
    if only:
        return
    sheet = Image.new('RGB', (6 * THUMB, (len(SCENES) + 5) // 6 * THUMB))
    for i, im in small.items():
        sheet.paste(im, (i % 6 * THUMB, i // 6 * THUMB))
    out = io.BytesIO()
    sheet.save(out, 'WEBP', quality=90, method=6)
    files[len(SCENES)] = out.getvalue()
    at = 4 + 8 * len(files)
    head, body = struct.pack('<I', len(files)), b''
    for i in range(len(files)):
        head += struct.pack('<II', at + len(body), len(files[i]))
        body += files[i]
    here = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'assets', 'scenes.pack')
    with open(here, 'wb') as f:
        f.write(head + body)
    print(f'{len(SCENES)} pictures, {len(head + body) / 1024:.0f} KB')


if __name__ == '__main__':
    main()
