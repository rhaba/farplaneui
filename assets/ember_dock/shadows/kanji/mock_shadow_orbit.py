#!/usr/bin/env python3
"""Mockups + GIFs for the ninjutsu shadow orbit. Mirrors the runtime math in WIRING.md
(elliptical orbit, depth = sin(theta), back-half smaller/dimmer, fake occlusion behind body)."""
import os, math, sys
from PIL import Image, ImageDraw, ImageFilter
HERE = os.path.dirname(os.path.abspath(__file__))
REF = os.path.join(HERE, "..", "_ref", "cast_screenshot.png")
OUT = os.path.join(HERE, "mockups"); os.makedirs(OUT, exist_ok=True)
SETS = {"shinobi": ["kage", "shinobi", "semi", "utsu", "mi"]}
NF = 8
_cache = {}
def spr(kind, v, name):
    key = (kind, v, name)
    if key not in _cache:
        if kind == "glyph":
            _cache[key] = Image.open(os.path.join(HERE, "glyphs", v, name + "@2x.png")).convert("RGBA")
        else:
            st = Image.open(os.path.join(HERE, kind, v, f"{name}_{kind}@2x.png")).convert("RGBA")
            _cache[key] = [st.crop((i * 128, 0, i * 128 + 128, 128)) for i in range(NF)]
    return _cache[key]

# ---- orbit config (same names as OrbitConfig in WIRING.md) ----
class Cfg:
    rx = 122; ry = 26          # ellipse radii in px at reference distance (ry = rx * pitchFactor)
    size_front = 88; size_back = 60
    alpha_front = 1.0; alpha_back = 0.50
    behind_body_half_w = 70; behind_body_alpha = 0.30
    omega = 2 * math.pi / 7.0  # rad/s
    bob_px = 3.0; bob_hz = 0.7
    tilt_deg = 5.0

def place(cx, cy, theta, t, slot, cfg=Cfg):
    depth = math.sin(theta)                      # +1 = nearest camera
    d01 = (depth + 1) / 2
    x = cx + cfg.rx * math.cos(theta)
    y = cy + cfg.ry * depth + cfg.bob_px * math.sin(2 * math.pi * cfg.bob_hz * t + slot * 1.7)
    size = cfg.size_back + (cfg.size_front - cfg.size_back) * d01
    a = cfg.alpha_back + (cfg.alpha_front - cfg.alpha_back) * d01
    if depth < 0:  # fake occlusion: fade while passing behind the body (ImGui can't depth-test)
        k = max(0.0, 1 - abs(x - cx) / cfg.behind_body_half_w)
        a *= 1 - (1 - cfg.behind_body_alpha) * min(1, k * 1.6)
    tilt = cfg.tilt_deg * math.sin(2 * math.pi * 0.35 * t + slot)
    return x, y, size, a, depth, tilt

def blit(canvas, im, x, y, size, alpha, tilt=0.0):
    im = im.resize((max(2, int(size)), max(2, int(size))), Image.LANCZOS)
    if tilt: im = im.rotate(tilt, resample=Image.BICUBIC)
    if alpha < 1:
        r, g, b, a = im.split(); a = a.point(lambda p: int(p * max(0, alpha))); im = Image.merge("RGBA", (r, g, b, a))
    canvas.alpha_composite(im, (int(math.floor(x - im.width / 2)), int(math.floor(y - im.height / 2))))

def draw_sigil(canvas, v, fx, fy, w, alpha):
    s = Image.open(os.path.join(HERE, "sigil", v, "sigil@2x.png")).convert("RGBA").resize((w, int(w * 0.30)), Image.LANCZOS)
    blit_raw = s
    r, g, b, a = s.split(); a = a.point(lambda p: int(p * alpha)); s = Image.merge("RGBA", (r, g, b, a))
    canvas.alpha_composite(s, (int(fx - s.width / 2), int(fy - s.height / 2)))

def render(bg, v, insts, t, cx, cy, global_a=1.0, cfg=Cfg):
    """insts: list of dict(name, off, phase in {'inkin','idle','shatter'}, pt seconds into phase)"""
    canvas = bg.copy()
    items = []
    for i, it in enumerate(insts):
        theta = cfg.omega * t + it["off"]
        x, y, size, a, depth, tilt = place(cx, cy, theta, t, i, cfg)
        if it["phase"] == "inkin":
            f = min(NF - 1, int(it["pt"] / 0.045)); im = spr("inkin", v, it["name"])[f]
        elif it["phase"] == "shatter":
            f = int(it["pt"] / 0.055)
            if f >= NF: continue
            im = spr("dissolve", v, it["name"])[f]; size *= 1.0 + 0.06 * f
        else:
            im = spr("glyph", v, it["name"])
        items.append((depth, im, x, y, size, a * global_a, tilt))
    for depth, im, x, y, size, a, tilt in sorted(items, key=lambda q: q[0]):  # back to front
        blit(canvas, im, x, y, size, a, tilt)
    return canvas

def even(n, start=0.0):
    return [start + 2 * math.pi * i / n for i in range(n)]

# ---------------- stills on the screenshot ----------------
CX, CY = 322, 372          # chest anchor in the reference screenshot
def stills(v):
    bg = Image.open(REF).convert("RGBA")
    names = SETS["shinobi"]
    t0 = 0.9
    s4 = render(bg, v, [dict(name=names[i], off=o, phase="idle", pt=0) for i, o in enumerate(even(4, 0.35))], t0, CX, CY)
    s1 = render(bg, v, [dict(name=names[0], off=1.15, phase="idle", pt=0)], t0, CX, CY)
    offs = even(4, 0.35)
    # frontmost one mid-shatter (frame 3), others idle
    th = [Cfg.omega * t0 + o for o in offs]; front = max(range(4), key=lambda i: math.sin(th[i]))
    ins = [dict(name=names[i], off=o, phase="shatter" if i == front else "idle", pt=4 * 0.055 + 0.01) for i, o in enumerate(offs)]
    s3 = render(bg, v, ins, t0, CX, CY)
    for nm, im in (("4", s4), ("1", s1), ("shatter", s3)):
        im.convert("RGB").save(os.path.join(OUT, f"onscreen_{v}_{nm}.png"))
    # labelled triptych
    W, H = bg.size; lab = 30
    tri = Image.new("RGB", (W * 3 + 16, H + lab), (14, 15, 20))
    d = ImageDraw.Draw(tri)
    for i, (txt, im) in enumerate((("4 shadows", s4), ("1 shadow", s1), ("hit: front glyph shatters", s3))):
        tri.paste(im.convert("RGB"), (i * (W + 8), lab)); d.text((i * (W + 8) + 10, 8), f"{v}  -  {txt}", fill=(220, 220, 230))
    tri.save(os.path.join(OUT, f"mockup_{v}_states.png"))
    # zoomed crop of the 4-shadow state
    s4.crop((182, 290, 462, 450)).resize((560, 320), Image.LANCZOS).convert("RGB").save(os.path.join(OUT, f"zoom_{v}_4.png"))
    if v == "ember":
        sg = bg.copy(); draw_sigil(sg, v, 335, 545, 230, 0.35)
        sg = render(sg, v, [dict(name=names[i], off=o, phase="idle", pt=0) for i, o in enumerate(even(4, 0.35))], t0, CX, CY)
        sg.convert("RGB").save(os.path.join(OUT, "onscreen_ember_4_with_sigil.png"))

# ---------------- timeline GIF ----------------
def timeline(v, bg, cx, cy, path, fps=25):
    names = SETS["shinobi"][:4]
    dt = 1.0 / fps
    insts = []              # live instances
    offs_cur = []
    T_END = 6.6
    events_ink = [0.15 + 0.2 * i for i in range(4)]
    hits = [2.6, 4.0]
    fade_at = 5.3
    frames = []
    t = 0.0; nxt_ink = 0; hi = 0
    while t < T_END:
        while nxt_ink < 4 and t >= events_ink[nxt_ink]:
            insts.append(dict(name=names[nxt_ink], off=0.0, phase="inkin", pt=0.0)); nxt_ink += 1
        if hi < len(hits) and t >= hits[hi]:
            alive = [it for it in insts if it["phase"] != "shatter"]
            front = max(alive, key=lambda it: math.sin(Cfg.omega * t + it["off"]))
            front["phase"] = "shatter"; front["pt"] = 0.0; hi += 1
        # even spacing targets over the alive set (keep their order), eased
        alive = [it for it in insts if it["phase"] != "shatter"]
        n = len(alive)
        for k, it in enumerate(alive):
            tgt = 0.35 + 2 * math.pi * k / max(1, n)
            if it.get("new", True):
                it["off"] = tgt; it["new"] = False
            # shortest-arc ease toward target (~0.25 s time constant)
            d = (tgt - it["off"] + math.pi) % (2 * math.pi) - math.pi
            it["off"] += d * (1 - math.exp(-dt / 0.25))
        ga = 1.0 if t < fade_at else max(0.0, 1 - (t - fade_at) / 0.6)
        frames.append(render(bg, v, insts, t, cx, cy, ga).convert("RGB"))
        for it in insts:
            it["pt"] += dt
            if it["phase"] == "inkin" and it["pt"] > NF * 0.045: it["phase"] = "idle"
        insts = [it for it in insts if not (it["phase"] == "shatter" and it["pt"] > NF * 0.055)]
        t += dt
    pal_src = frames[len(frames) // 3]
    frames[0].save(path, save_all=True, append_images=frames[1:], duration=int(1000 / fps), loop=0, optimize=True)

def dark_bg(w=360, h=300):
    bg = Image.new("RGBA", (w, h), (14, 15, 22, 255))
    d = ImageDraw.Draw(bg)
    # faint player silhouette so the behind-the-body fade reads
    sil = Image.new("RGBA", (w, h), (0, 0, 0, 0)); ds = ImageDraw.Draw(sil)
    ds.ellipse([w / 2 - 22, 52, w / 2 + 22, 98], fill=(40, 44, 58, 255))
    ds.rounded_rectangle([w / 2 - 52, 96, w / 2 + 52, 230], 30, fill=(40, 44, 58, 255))
    ds.rounded_rectangle([w / 2 - 40, 220, w / 2 + 40, 285], 14, fill=(40, 44, 58, 255))
    bg.alpha_composite(sil.filter(ImageFilter.GaussianBlur(3)))
    return bg

if __name__ == "__main__":
    vs = [a for a in sys.argv[1:] if not a.startswith("--")] or ["native", "ember", "indigo"]
    for v in vs:
        stills(v)
        timeline(v, dark_bg(), 180, 150, os.path.join(OUT, f"orbit_{v}_dark.gif"))
        print("done", v, flush=True)
    if "ember" in vs and "--scene" in sys.argv:
        bg = Image.open(REF).convert("RGBA").crop((172, 250, 472, 520))
        timeline("ember", bg, CX - 152, CY - 220, os.path.join(OUT, "orbit_ember_inscene.gif"))
