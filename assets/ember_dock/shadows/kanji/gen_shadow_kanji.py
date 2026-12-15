#!/usr/bin/env python3
"""FarplaneUI - Ninjutsu shadow orbit sprites (original, procedural).
Brush-ink kanji built from Yuji Syuku (SIL OFL, see _font/OFL.txt) + numpy noise.
Outputs (straight-alpha RGBA PNG):
  glyphs/<variant>/<name>.png (64) + <name>@2x.png (128)
  dissolve/<variant>/<name>_dissolve.png   8-frame horizontal strip (64/frame) + @2x (128/frame)
  inkin/<variant>/<name>_inkin.png         8-frame horizontal strip + @2x
  mote/<variant>/mote.png (32, 4-frame strip of shapes) + @2x
  sigil/<variant>/sigil.png (256) + @2x (512)   optional faint ground ring
  kanji.json manifest
"""
import os, json, math
import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
FONT = os.path.join(HERE, "_font", "YujiSyuku-Regular.ttf")
W = 512                      # working resolution
RNG = np.random.default_rng(7)

GLYPHS = {  # name: (char, meaning)
    "kage": ("影", "shadow"), "shinobi": ("忍", "shinobi"), "semi": ("蝉", "cicada (utsusemi)"),
    "utsu": ("空", "empty/sky (utsu-semi)"), "mi": ("身", "body (bunshin)"), "bun": ("分", "split (bunshin)"),
    "ichi": ("壱", "1"), "ni": ("弐", "2"), "san": ("参", "3"), "yon": ("四", "4"), "go": ("伍", "5"),
}
SETS = {  # slot 1..5 ; slot 1 is the LAST to break
    "shinobi": ["kage", "shinobi", "semi", "utsu", "mi"],   # default
    "kage":    ["kage"] * 5,
    "count":   ["ichi", "ni", "san", "yon", "go"],
    "bunshin": ["kage", "bun", "mi", "utsu", "semi"],
}
VARIANTS = {
    # core rgb, core alpha, edge rgb, edge a, glow rgb, glow a, glow radius (at 512)
    "native": dict(core=(214, 224, 238), ca=0.78, edge=(245, 250, 255), ea=0.35, glow=(130, 170, 235), ga=0.65, gr=14, dry=0.30),
    "ember":  dict(core=(30, 24, 22),    ca=0.94, edge=(255, 168, 72),  ea=1.0, glow=(255, 100, 32),  ga=0.78, gr=12, dry=0.18),
    "indigo": dict(core=(58, 40, 122),   ca=0.90, edge=(178, 150, 255), ea=0.75, glow=(122, 78, 255), ga=0.58, gr=13, dry=0.22),
    # unified: alloy-brass edge, ember bloom (kBloom), dark core — see styleboard/gen_unified_assets.py KANJI_UNIFIED
    "unified": dict(core=(28, 22, 22), ca=0.94, edge=(240, 180, 100), ea=0.95, glow=(217, 119, 58), ga=0.62, gr=11, dry=0.18),
}

# ---------- noise / helpers ----------
def value_noise(h, w, cells, seed):
    r = np.random.default_rng(seed).random((cells + 2, cells + 2)).astype(np.float32)
    im = Image.fromarray((r * 255).astype(np.uint8)).resize((w + w // cells * 2, h + h // cells * 2), Image.BICUBIC)
    a = np.asarray(im, np.float32)[: h, : w] / 255.0
    return a

def fbm(h, w, seed, octaves=(4, 8, 16, 32), gains=(0.5, 0.25, 0.15, 0.1)):
    n = sum(g * value_noise(h, w, c, seed + i) for i, (c, g) in enumerate(zip(octaves, gains)))
    n -= n.min(); n /= max(n.max(), 1e-6); return n

def blur(a, r):
    im = Image.fromarray(np.clip(a * 255, 0, 255).astype(np.uint8))
    return np.asarray(im.filter(ImageFilter.GaussianBlur(r)), np.float32) / 255.0

def erode(a, k):
    im = Image.fromarray(np.clip(a * 255, 0, 255).astype(np.uint8))
    return np.asarray(im.filter(ImageFilter.MinFilter(k)), np.float32) / 255.0

def warp(a, dx, dy):
    h, w = a.shape
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    x = np.clip(xx + dx, 0, w - 1.001); y = np.clip(yy + dy, 0, h - 1.001)
    x0 = x.astype(int); y0 = y.astype(int); fx = x - x0; fy = y - y0
    return (a[y0, x0] * (1 - fx) * (1 - fy) + a[y0, x0 + 1] * fx * (1 - fy)
            + a[y0 + 1, x0] * (1 - fx) * fy + a[y0 + 1, x0 + 1] * fx * fy)

def smoothstep(e0, e1, x):
    t = np.clip((x - e0) / (e1 - e0), 0, 1); return t * t * (3 - 2 * t)

# ---------- glyph ink mask ----------
def ink_mask(ch, seed):
    font = ImageFont.truetype(FONT, int(W * 0.66))
    im = Image.new("L", (W, W), 0); d = ImageDraw.Draw(im)
    bb = d.textbbox((0, 0), ch, font=font)
    d.text(((W - (bb[2] - bb[0])) / 2 - bb[0], (W - (bb[3] - bb[1])) / 2 - bb[1]), ch, font=font, fill=255)
    m = np.asarray(im, np.float32) / 255.0
    # brush wobble
    m = warp(m, (fbm(W, W, seed) - .5) * 7, (fbm(W, W, seed + 50) - .5) * 7)
    # ragged wet edge: blur then noisy threshold
    n = fbm(W, W, seed + 99, octaves=(16, 32, 64, 96), gains=(.4, .3, .2, .1))
    mb = blur(m, 2.2)
    m = smoothstep(0.42 + (n - .5) * 0.28, 0.58 + (n - .5) * 0.28, mb)
    # ink bleed halo (feathered wet ink)
    bleed = blur(m, 5) * 0.22 * (0.6 + 0.8 * n)
    return np.clip(np.maximum(m, bleed), 0, 1), m

def dry_brush(h, w, seed):
    # anisotropic streaks (stretched noise, slight diagonal)
    r = np.random.default_rng(seed).random((96, 8)).astype(np.float32)
    s = np.asarray(Image.fromarray((r * 255).astype(np.uint8)).resize((w, h), Image.BICUBIC), np.float32) / 255
    s = np.asarray(Image.fromarray((s * 255).astype(np.uint8)).rotate(-28, resample=Image.BICUBIC, expand=False), np.float32) / 255
    return s

# ---------- styling ----------
def style(mask, core_mask, v, seed, extra_glow=0.0, edge_boost=0.0):
    """returns premultiplied float RGBA (H,W,4)"""
    P = VARIANTS[v]
    h, w = mask.shape
    streak = dry_brush(h, w, seed)
    dry = 1.0 - P["dry"] * smoothstep(0.55, 0.85, streak)
    core_a = mask * P["ca"] * dry
    edge = np.clip(core_mask - erode(core_mask, 7), 0, 1)
    edge = blur(edge, 1.6) * (P["ea"] + edge_boost)
    glow = blur(core_mask, P["gr"]) * (P["ga"] + extra_glow)
    glow2 = blur(core_mask, P["gr"] * 2.6) * (P["ga"] + extra_glow) * 0.35
    out = np.zeros((h, w, 4), np.float32)
    def over(rgb, a):
        a = np.clip(a, 0, 1)[..., None]
        out[..., :3] = np.array(rgb, np.float32)[None, None] / 255 * a + out[..., :3] * (1 - a)
        out[..., 3:] = a + out[..., 3:] * (1 - a)
    over(P["glow"], glow2); over(P["glow"], glow)
    over(P["core"], core_a)
    if v == "native":  # soft grey smudge in the strokes like the in-game cast kanji
        over((150, 160, 178), core_a * 0.35 * smoothstep(0.4, 0.9, fbm(h, w, seed + 7)))
    over(P["edge"], np.minimum(edge, core_mask))
    if v in ("ember", "unified"):  # embers / emberHot glowing through the dry-brush gaps
        gap = core_mask * smoothstep(0.7, 0.95, streak) * 0.55
        over((255, 176, 103) if v == "unified" else (255, 170, 80), gap)
    return out

def to_image(pm, size):
    im = Image.fromarray(np.clip(pm * 255 + .5, 0, 255).astype(np.uint8), "RGBA")  # premultiplied
    im = im.resize((size, size), Image.LANCZOS)
    a = np.asarray(im, np.float32)
    al = a[..., 3:] / 255.0
    rgb = np.where(al > 1e-3, a[..., :3] / np.maximum(al, 1e-3), 0)
    return Image.fromarray(np.clip(np.concatenate([rgb, a[..., 3:]], -1), 0, 255).astype(np.uint8), "RGBA")

def save2(pm, path, base):
    to_image(pm, base).save(path + ".png"); to_image(pm, base * 2).save(path + "@2x.png")

def strip(frames, path, base):
    for suf, s in (("", base), ("@2x", base * 2)):
        ims = [to_image(f, s) for f in frames]
        st = Image.new("RGBA", (s * len(ims), s), (0, 0, 0, 0))
        for i, im in enumerate(ims): st.paste(im, (i * s, 0))
        st.save(path + suf + ".png")

# ---------- animations ----------
NF = 8
def dissolve_frames(mask, core, v, seed):
    """shatter: brief flare, then noise-eroded pieces drift up/out and smoke away"""
    n = fbm(W, W, seed + 300, octaves=(3, 6, 12, 48), gains=(.5, .3, .12, .08))
    h = W; yy, xx = np.mgrid[0:h, 0:h].astype(np.float32)
    cx = cy = h / 2
    frames = []
    for k in range(NF):
        t = (k + 1) / NF                     # 0.125 .. 1
        thr = (k / (NF - 1)) * 1.12 - 0.10    # erosion threshold (frame 0 = intact flare)
        keep = smoothstep(thr - 0.04, thr + 0.04, n)
        front = np.clip(smoothstep(thr - 0.10, thr, n) - smoothstep(thr, thr + 0.10, n), 0, 1)
        # pieces drift: outward + upward, grows with t
        disp = t * t * 70
        dx = -(xx - cx) / h * disp * 1.2
        dy = -(yy - cy) / h * disp * 0.8 + t * t * 46
        m = warp(mask * keep, dx, dy); c = warp(core * keep, dx, dy)
        fr = warp(core * front, dx, dy)
        flare = 0.55 * max(0, 1 - k / 3.0)
        pm = style(m, c, v, seed, extra_glow=flare, edge_boost=flare)
        pm *= (1 - smoothstep(0.55, 1.0, t))      # overall fade on last frames
        # burning/ink-smoke edge at the erosion front
        P = VARIANTS[v]
        fc = {"native": (225, 235, 255), "ember": (255, 160, 60), "indigo": (190, 160, 255), "unified": (255, 176, 103)}[v]
        fa = np.clip(blur(fr, 2.5) * 1.4 * (1 - t * 0.7), 0, 1)[..., None]
        pm[..., :3] = np.array(fc, np.float32) / 255 * fa + pm[..., :3] * (1 - fa)
        pm[..., 3:] = fa + pm[..., 3:] * (1 - fa)
        # smoke motes rising from the broken edge
        rng = np.random.default_rng(seed + k)
        ys, xs = np.nonzero(core * front > 0.3)
        smoke = np.zeros((h, h), np.float32)
        if len(xs):
            idx = rng.choice(len(xs), size=min(40, len(xs)), replace=False)
            im = Image.new("L", (h, h), 0); d = ImageDraw.Draw(im)
            for i in idx:
                x = xs[i] + dx[ys[i], xs[i]] * -1; y = ys[i] - t * 60 - rng.random() * 30
                r = 6 + rng.random() * 12 * (0.5 + t)
                d.ellipse([x - r, y - r, x + r, y + r], fill=int(200 * (1 - t * 0.5)))
            smoke = np.asarray(im.filter(ImageFilter.GaussianBlur(6)), np.float32) / 255
        sc = {"native": (190, 205, 230), "ember": (70, 58, 54), "indigo": (110, 90, 170), "unified": (58, 44, 36)}[v]
        sa = (smoke * 0.9)[..., None]
        pm[..., :3] = np.array(sc, np.float32) / 255 * sa + pm[..., :3] * (1 - sa)
        pm[..., 3:] = sa + pm[..., 3:] * (1 - sa)
        frames.append(pm)
    return frames

def inkin_frames(mask, core, v, seed):
    """ink blooms from a seed point near the first stroke, bleeding outward with noise"""
    n = fbm(W, W, seed + 500, octaves=(4, 8, 16, 32))
    ys, xs = np.nonzero(core > 0.5)
    sx, sy = (xs.mean(), ys.min() + 30) if len(xs) else (W / 2, W / 2)
    yy, xx = np.mgrid[0:W, 0:W].astype(np.float32)
    dist = np.sqrt((xx - sx) ** 2 + (yy - sy) ** 2) / W + (n - .5) * 0.35
    frames = []
    for k in range(NF):
        t = (k + 1) / NF
        r = t * 1.15
        grow = smoothstep(0.0, 0.12, r + 0.12 - dist)
        m = mask * grow; c = core * grow
        flare = 0.3 * (1 - t)
        pm = style(m, c, v, seed, extra_glow=flare, edge_boost=flare * 0.6)
        pm *= 0.35 + 0.65 * t
        frames.append(pm)
    return frames

# ---------- mote + sigil ----------
def mote_frames(v):
    col = {"native": (200, 215, 240), "ember": (255, 130, 50), "indigo": (150, 120, 255), "unified": (217, 119, 58)}[v]
    smoke = {"native": (170, 185, 215), "ember": (64, 52, 48), "indigo": (90, 70, 150), "unified": (48, 36, 32)}[v]
    frames = []
    for k in range(4):
        h = W // 2
        n = fbm(h, h, 900 + k, octaves=(3, 6, 12, 24))
        yy, xx = np.mgrid[0:h, 0:h].astype(np.float32)
        d = np.sqrt(((xx - h / 2) / (h * 0.36)) ** 2 + ((yy - h / 2) / (h * 0.30)) ** 2)
        body = smoothstep(1.0, 0.2, d + (n - .5) * 0.7)
        hot = smoothstep(0.55, 0.0, d + (n - .5) * 0.3)
        pm = np.zeros((h, h, 4), np.float32)
        a = (body * 0.55)[..., None]
        pm[..., :3] = np.array(smoke, np.float32) / 255 * a; pm[..., 3:] = a
        a2 = (hot * (0.9 if v != "native" else 0.6))[..., None]
        pm[..., :3] = np.array(col, np.float32) / 255 * a2 + pm[..., :3] * (1 - a2)
        pm[..., 3:] = a2 + pm[..., 3:] * (1 - a2)
        frames.append(pm)
    return frames

def sigil(v):
    h = W
    col = {"native": (170, 195, 240), "ember": (255, 120, 45), "indigo": (150, 120, 255), "unified": (217, 119, 58)}[v]
    im = Image.new("L", (h, h), 0); d = ImageDraw.Draw(im)
    c = h / 2
    for r, wdt in ((h * 0.46, 3), (h * 0.40, 2)):
        d.ellipse([c - r, c - r, c + r, c + r], outline=255, width=wdt)
    # 8 tiny tick marks between the rings, like a seal
    for i in range(8):
        a = i * math.pi / 4
        r0, r1 = h * 0.405, h * 0.455
        d.line([c + r0 * math.cos(a), c + r0 * math.sin(a), c + r1 * math.cos(a), c + r1 * math.sin(a)], fill=255, width=3)
    m = np.asarray(im, np.float32) / 255
    n = fbm(h, h, 1234, octaves=(8, 16, 32, 64))
    m = m * (0.55 + 0.45 * n)                  # brushy, broken ring
    glow = blur(m, 6) * 0.6
    a = np.clip(np.maximum(m * 0.7, glow), 0, 1)[..., None]
    pm = np.zeros((h, h, 4), np.float32)
    pm[..., :3] = np.array(col, np.float32) / 255 * a; pm[..., 3:] = a
    return pm

def main():
    man = {"glyphs": {k: {"char": c, "meaning": m} for k, (c, m) in GLYPHS.items()},
           "sets": SETS, "default_set": "shinobi", "variants": list(VARIANTS), "default_variant": "ember",
           "sizes": {"glyph": [64, 128], "flipbook_frames": NF, "mote": [32, 64], "sigil": [256, 512]},
           "font": "Yuji Syuku (SIL OFL 1.1) - glyph shapes only, baked"}
    for v in VARIANTS:
        for sub in ("glyphs", "dissolve", "inkin", "mote", "sigil"):
            os.makedirs(os.path.join(HERE, sub, v), exist_ok=True)
        for gi, (name, (ch, _)) in enumerate(GLYPHS.items()):
            seed = 1000 + gi * 17
            mask, core = ink_mask(ch, seed)
            save2(style(mask, core, v, seed), os.path.join(HERE, "glyphs", v, name), 64)
            strip(dissolve_frames(mask, core, v, seed), os.path.join(HERE, "dissolve", v, name + "_dissolve"), 64)
            strip(inkin_frames(mask, core, v, seed), os.path.join(HERE, "inkin", v, name + "_inkin"), 64)
            print(v, name, flush=True)
        strip(mote_frames(v), os.path.join(HERE, "mote", v, "mote"), 32)
        save2(sigil(v), os.path.join(HERE, "sigil", v, "sigil"), 256)
    json.dump(man, open(os.path.join(HERE, "kanji.json"), "w"), ensure_ascii=False, indent=2)

if __name__ == "__main__":
    import sys
    if len(sys.argv) > 1 and sys.argv[1] == "quick":
        GLYPHS = {k: GLYPHS[k] for k in ("kage", "shinobi", "semi")}
    main()
