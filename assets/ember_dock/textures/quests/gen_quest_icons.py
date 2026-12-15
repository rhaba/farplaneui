#!/usr/bin/env python3
"""Sculpted Gold quest icons for FarplaneUI (v3: height-field rolled-tube metal rims).

Original procedural artwork (no tracing or pixel sampling from reference assets).
Uses 8x supersampled 2D signed-distance fields (SDF) + surface-normal bevel
lighting to produce polished gold/silver chrome, glossy gem glyphs, crisp dark
outlines, and soft drop shadows.
"""
from __future__ import annotations

import json
import math
from collections import OrderedDict
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = Path("/workspace/farplaneui/ember_dock/textures/quests")
ROOT = HERE.parent.parent
FONT_DIR = ROOT / "fonts"
REF_DIR = HERE / "_reference"
V1_DIR = HERE / "_ember_glass_v1"
V2_DIR = HERE / "_glossy_gold_v2"
ZOOM = HERE / "quests_zoom_available.png"
SVG_DIR = HERE / "svg"
PREVIEW = HERE / "quests_preview.png"
COMPARE = HERE / "quests_compare_v1_v2.png"

SS = 8
NATIVE = 128

ICONS = [
    dict(name="available",         family="quest",   chrome="gold",   glyph="exclaim",   label="Available",           role="NPC / row: a quest you can start, or the compass target"),
    dict(name="progress",          family="quest",   chrome="gold",   glyph="hourglass", label="In progress",         role="NPC / row: a quest in progress"),
    dict(name="completed",         family="quest",   chrome="gold",   glyph="check",     label="Completed",           role="Row: a finished quest"),
    dict(name="locked",            family="quest",   chrome="silver", glyph="lock",      label="Locked",              role="NPC / row: a quest waiting on another quest (or unmet reqs)"),
    dict(name="repeatable",        family="quest",   chrome="gold",   glyph="cycle",     label="Repeatable",          role="NPC / row: a repeatable quest that can be started again"),
    dict(name="mission_available", family="mission", chrome="gold",   glyph="book",      label="Mission available",   role="Row / gate guard: a mission you can start"),
    dict(name="mission_progress",  family="mission", chrome="gold",   glyph="hourglass", label="Mission in progress", role="Row, tracker pin, gate guard: a mission in progress"),
    dict(name="mission_completed", family="mission", chrome="gold",   glyph="check",     label="Mission completed",   role="Row: a finished mission"),
    dict(name="mission_locked",    family="mission", chrome="silver", glyph="lock",      label="Mission locked",      role="Row: a mission waiting on rank / previous mission"),
    dict(name="fame",              family="fame",    chrome="gold",   glyph="star",      label="Fame checker",        role="Fame-checker NPC, fame window, compass list, menu"),
]


def C(h, a=255):
    h = h.lstrip("#")
    return (int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16), int(a))


def rgba_f(c):
    if len(c) == 3:
        return np.array([c[0], c[1], c[2], 255], dtype=np.float32) / 255.0
    return np.array(c, dtype=np.float32) / 255.0


def new_layer(h, w):
    return np.zeros((h, w, 4), dtype=np.float32)


def over_pre(dst, src):
    sa = src[..., 3:4]
    da = dst[..., 3:4]
    out_a = sa + da * (1.0 - sa)
    num = src[..., :3] * sa + dst[..., :3] * da * (1.0 - sa)
    out_rgb = np.zeros_like(dst[..., :3])
    nz = out_a[..., 0] > 1e-6
    out_rgb[nz] = num[nz] / out_a[nz]
    dst[..., :3] = out_rgb
    dst[..., 3:4] = out_a
    return dst


def apply_color(mask, color):
    c = rgba_f(color)
    out = np.zeros(mask.shape + (4,), dtype=np.float32)
    out[..., 0:3] = c[0:3]
    out[..., 3] = c[3] * np.clip(mask, 0.0, 1.0)
    return out


def sdf_cov(sdf, feather=0.65):
    return np.clip(0.5 - sdf / max(feather * 2.0, 1e-5), 0.0, 1.0).astype(np.float32)


def smin(a, b, k):
    h = np.clip(0.5 + 0.5 * (b - a) / max(k, 1e-6), 0.0, 1.0)
    return b * (1.0 - h) + a * h - k * h * (1.0 - h)


def sd_circle(X, Y, cx, cy, r):
    return np.sqrt((X - cx) ** 2 + (Y - cy) ** 2) - r


def sd_capsule(X, Y, x0, y0, x1, y1, r):
    px, py = X - x0, Y - y0
    dx, dy = x1 - x0, y1 - y0
    l2 = dx * dx + dy * dy
    if l2 < 1e-8:
        return np.sqrt(px * px + py * py) - r
    t = np.clip((px * dx + py * dy) / l2, 0.0, 1.0)
    return np.sqrt((px - t * dx) ** 2 + (py - t * dy) ** 2) - r


def sd_tapered_capsule(X, Y, x0, y0, r0, x1, y1, r1):
    dx, dy = x1 - x0, y1 - y0
    h = math.hypot(dx, dy)
    if h < 1e-6:
        return np.sqrt((X - x0) ** 2 + (Y - y0) ** 2) - max(r0, r1)
    ux, uy = dx / h, dy / h
    px, py = X - x0, Y - y0
    lx = px * ux + py * uy
    ly = np.abs(-px * uy + py * ux)
    b = (r0 - r1) / h
    a = math.sqrt(max(1.0 - b * b, 1e-6))
    d_top = np.sqrt(lx * lx + ly * ly) - r0
    d_bot = np.sqrt((lx - h) ** 2 + ly * ly) - r1
    k_iq = -ly * b + lx * a
    out = ly * a + lx * b - r0
    out = np.where(k_iq < 0.0, d_top, out)
    out = np.where(k_iq > a * h, d_bot, out)
    return out


def sd_rrect(X, Y, cx, cy, hw, hh, r):
    qx = np.abs(X - cx) - (hw - r)
    qy = np.abs(Y - cy) - (hh - r)
    return (np.sqrt(np.maximum(qx, 0.0) ** 2 + np.maximum(qy, 0.0) ** 2)
            + np.minimum(np.maximum(qx, qy), 0.0) - r)


def sd_triangle(X, Y, p0, p1, p2):
    pts = [p0, p1, p2]
    d2 = np.full_like(X, 1e12, dtype=np.float32)
    area2 = (p1[0] - p0[0]) * (p2[1] - p0[1]) - (p1[1] - p0[1]) * (p2[0] - p0[0])
    wind = 1.0 if area2 >= 0 else -1.0
    sign_min = np.full_like(X, 1e12, dtype=np.float32)
    for i in range(3):
        ax, ay = pts[i]
        bx, by = pts[(i + 1) % 3]
        ex, ey = bx - ax, by - ay
        wx, wy = X - ax, Y - ay
        el2 = ex * ex + ey * ey
        t = np.clip((wx * ex + wy * ey) / max(el2, 1e-8), 0.0, 1.0)
        pqx, pqy = wx - ex * t, wy - ey * t
        d2 = np.minimum(d2, pqx * pqx + pqy * pqy)
        sign_min = np.minimum(sign_min, -wind * (wx * ey - wy * ex))
    dist = np.sqrt(d2)
    return np.where(sign_min > 0.0, -dist, dist)


def sd_polygon(X, Y, pts):
    n = len(pts)
    d2 = np.full_like(X, 1e12, dtype=np.float32)
    for i in range(n):
        ax, ay = pts[i]
        bx, by = pts[(i + 1) % n]
        ex, ey = bx - ax, by - ay
        wx, wy = X - ax, Y - ay
        el2 = ex * ex + ey * ey
        t = np.clip((wx * ex + wy * ey) / max(el2, 1e-8), 0.0, 1.0)
        pqx, pqy = wx - ex * t, wy - ey * t
        d2 = np.minimum(d2, pqx * pqx + pqy * pqy)
    h, w = X.shape
    im = Image.new("L", (w, h), 0)
    ImageDraw.Draw(im).polygon([(float(x), float(y)) for x, y in pts], fill=255)
    inside = np.asarray(im, dtype=np.uint8) > 127
    dist = np.sqrt(d2)
    return np.where(inside, -dist, dist)


PALETTES = {
    "gold": dict(
        hi=np.array([1.00, 0.99, 0.93], dtype=np.float32),
        lit=np.array([1.00, 0.90, 0.48], dtype=np.float32),
        mid=np.array([0.90, 0.64, 0.18], dtype=np.float32),
        dark=np.array([0.42, 0.22, 0.04], dtype=np.float32),
        bounce=np.array([0.88, 0.60, 0.17], dtype=np.float32),
        outline=C("2e1e12"),
        spec_strength=1.00,
        spec_power=18.0,
        band_strength=0.88,
    ),
    "silver": dict(
        hi=np.array([1.00, 0.99, 0.98], dtype=np.float32),
        lit=np.array([0.89, 0.90, 0.91], dtype=np.float32),
        mid=np.array([0.62, 0.63, 0.65], dtype=np.float32),
        dark=np.array([0.25, 0.26, 0.28], dtype=np.float32),
        bounce=np.array([0.58, 0.59, 0.61], dtype=np.float32),
        outline=C("222326"),
        spec_strength=0.96,
        spec_power=20.0,
        band_strength=0.82,
    ),
    "amber_glyph": dict(
        hi=np.array([1.00, 1.00, 0.94], dtype=np.float32),
        lit=np.array([1.00, 0.92, 0.55], dtype=np.float32),
        mid=np.array([0.96, 0.72, 0.22], dtype=np.float32),
        dark=np.array([0.58, 0.33, 0.06], dtype=np.float32),
        bounce=np.array([0.90, 0.65, 0.20], dtype=np.float32),
        outline=C("21150c"),
        spec_strength=0.96,
        spec_power=16.0,
        band_strength=0.72,
    ),
    "green": dict(
        hi=np.array([0.88, 1.00, 0.92], dtype=np.float32),
        lit=np.array([0.36, 0.96, 0.54], dtype=np.float32),
        mid=np.array([0.08, 0.75, 0.32], dtype=np.float32),
        dark=np.array([0.03, 0.34, 0.13], dtype=np.float32),
        bounce=np.array([0.16, 0.65, 0.30], dtype=np.float32),
        outline=C("0a2212"),
        spec_strength=0.82,
        spec_power=22.0,
        band_strength=0.45,
    ),
    "blue": dict(
        hi=np.array([0.88, 0.96, 1.00], dtype=np.float32),
        lit=np.array([0.36, 0.76, 1.00], dtype=np.float32),
        mid=np.array([0.10, 0.48, 0.90], dtype=np.float32),
        dark=np.array([0.04, 0.20, 0.48], dtype=np.float32),
        bounce=np.array([0.18, 0.46, 0.82], dtype=np.float32),
        outline=C("091a34"),
        spec_strength=0.84,
        spec_power=22.0,
        band_strength=0.45,
    ),
    "ivory": dict(
        hi=np.array([1.00, 0.99, 0.96], dtype=np.float32),
        lit=np.array([0.98, 0.93, 0.84], dtype=np.float32),
        mid=np.array([0.84, 0.74, 0.58], dtype=np.float32),
        dark=np.array([0.48, 0.35, 0.20], dtype=np.float32),
        bounce=np.array([0.74, 0.62, 0.44], dtype=np.float32),
        outline=C("281a0e"),
        spec_strength=0.35,
        spec_power=16.0,
        band_strength=0.18,
    ),
}


# ---------------------------------------------------------------------------
# v3 sculpted-metal shading core: height fields -> Sobel normals -> key light
# (az 135 deg / el 45 deg), Blinn-Phong spec, chrome-horizon env ramp, cavity
# AO, warm bottom-right rim light.  All procedural.
# ---------------------------------------------------------------------------
RENDER_CTX = {"logical": 128}


def _hex3(h):
    h = h.lstrip("#")
    return np.array([int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16)], dtype=np.float32) / 255.0


RAMPS = {
    #            deep      bronze    gold      bright    highlight   spec core  rim light
    "gold":   (["3A2408", "7A4E12", "C8901E", "F2C94C", "FFF3B0"], "FFF6C8", "FFB24A"),
    "amber_glyph": (["6A4210", "B47C1E", "F2BA3C", "FFE07A", "FFFBE2"], "FFFBEA", "FFC870"),
    "silver": (["1B1F26", "48505B", "8D97A4", "CED6E0", "F6F9FD"], "FFFFFF", "C6DCFF"),
    "green":  (["03200D", "0A5424", "17A246", "62EC8E", "DDFFE8"], "F4FFF6", "7CFFB0"),
    "blue":   (["051634", "0B3B80", "1C74D4", "6EC2FF", "E4F5FF"], "FFFFFF", "8FD4FF"),
    "ivory":  (["4A3520", "8A7050", "D6C29E", "F2E5CA", "FFFBF0"], "FFFFFF", "FFE2B0"),
    "crimson": (["240105", "560610", "961020", "D22C3C", "FF8C92"], "FFD8D0", "FF7A5A"),
}
GLASS = {"green", "blue"}
EMISSIVE = {"amber_glyph": 0.62, "green": 0.18, "blue": 0.15}

LIGHT = np.array([-0.5, -0.5, 0.70710678], dtype=np.float32)
HALF = LIGHT + np.array([0.0, 0.0, 1.0], dtype=np.float32)
HALF = HALF / np.linalg.norm(HALF)


def box_blur(a, r):
    r = int(max(1, round(r)))
    out = a.astype(np.float32)
    for axis in (0, 1):
        pad = [(0, 0), (0, 0)]
        pad[axis] = (r + 1, r)
        p = np.pad(out, pad, mode="edge")
        c = np.cumsum(p, axis=axis, dtype=np.float64)
        if axis == 0:
            out = ((c[2 * r + 1:, :] - c[:-2 * r - 1, :]) / (2 * r + 1)).astype(np.float32)
        else:
            out = ((c[:, 2 * r + 1:] - c[:, :-2 * r - 1]) / (2 * r + 1)).astype(np.float32)
    return out


def gblur(a, sigma):
    if sigma < 0.6:
        return a.astype(np.float32)
    r = max(1, int(round(sigma * 1.0)))
    out = a
    for _ in range(3):
        out = box_blur(out, r)
    return out


def sobel_normals(H, slope=1.0):
    p = np.pad(H, 1, mode="edge")
    gx = ((p[:-2, 2:] + 2.0 * p[1:-1, 2:] + p[2:, 2:]) - (p[:-2, :-2] + 2.0 * p[1:-1, :-2] + p[2:, :-2])) / 8.0
    gy = ((p[2:, :-2] + 2.0 * p[2:, 1:-1] + p[2:, 2:]) - (p[:-2, :-2] + 2.0 * p[:-2, 1:-1] + p[:-2, 2:])) / 8.0
    nx, ny, nz = -gx * slope, -gy * slope, np.ones_like(H)
    inv = 1.0 / np.sqrt(nx * nx + ny * ny + nz * nz)
    return nx * inv, ny * inv, nz * inv


def env_ramp(e, stops):
    d, b, g, br, hi = [_hex3(s) for s in stops]
    pts = [(-1.00, hi), (-0.70, 0.55 * hi + 0.45 * br), (-0.40, br), (-0.05, 0.55 * br + 0.45 * g),
           (0.16, g), (0.27, b), (0.34, d), (0.46, b), (0.70, g), (1.00, 0.55 * g + 0.45 * br)]
    xs = np.array([p[0] for p in pts], dtype=np.float32)
    out = np.empty(e.shape + (3,), dtype=np.float32)
    for c in range(3):
        out[..., c] = np.interp(e, xs, np.array([p[1][c] for p in pts], dtype=np.float32))
    return out


def light_height(H, pal_name, rim_mask=None, spec_scale=1.0, env_w=1.0, detail=None, glass_t=None, Y_norm=None):
    stops, spec_hex, rim_hex = RAMPS[pal_name]
    if detail is None:
        detail = RENDER_CTX["logical"] > 24
    nx, ny, nz = sobel_normals(H)
    ndl = np.clip(nx * LIGHT[0] + ny * LIGHT[1] + nz * LIGHT[2], 0.0, 1.0)
    ndh = np.clip(nx * HALF[0] + ny * HALF[1] + nz * HALF[2], 0.0, 1.0)

    e = np.clip(ny * 0.92 + nx * 0.40 - 0.32, -1.0, 1.0)
    env = env_ramp(e, stops)
    if not detail:
        # simplified: smooth highlight->shadow gradient (no hard horizon band)
        simple = env_ramp(np.clip(e * 0.55 - 0.18, -1, 1), stops)
        env = 0.35 * env + 0.65 * simple
    flat = _hex3(stops[2]) * 0.55 + _hex3(stops[3]) * 0.45
    env = flat + (env - flat) * env_w

    rgb = env * (0.60 + 0.52 * ndl)[..., None]

    if glass_t is not None:
        br = _hex3(stops[3])
        yb = 0.55 + 0.45 * (Y_norm if Y_norm is not None else 0.5)
        glow = np.clip(glass_t, 0.0, 1.0) ** 1.5 * yb
        rgb = rgb + (br - rgb) * (0.42 * glow)[..., None]

    sp_pow = 55.0 if detail else 22.0
    spec = (ndh ** sp_pow) * 1.25 * spec_scale + (ndh ** 8.0) * 0.22 * spec_scale
    spec = np.clip(spec, 0.0, 1.0)[..., None]
    rgb = rgb + (_hex3(spec_hex) - rgb) * spec

    if rim_mask is not None:
        rimf = np.clip(nx * 0.7071 + ny * 0.7071, 0.0, 1.0) ** 1.6 * np.clip(1.0 - nz, 0.0, 1.0) ** 0.8
        rgb = rgb + _hex3(rim_hex) * (0.55 * rimf * rim_mask)[..., None]
    return np.clip(rgb, 0.0, 1.0)


def cavity_ao(H, cov, sigma, strength):
    hb = gblur(H * cov, sigma)
    cav = np.clip(hb - H, 0.0, None) / max(sigma, 1e-3)
    return np.clip(1.0 - strength * cav, 0.25, 1.0)


def round_profile(d_in, R):
    t = np.clip(d_in / max(R, 1e-3), 0.0, 1.0)
    return R * np.sqrt(np.maximum(1.0 - (1.0 - t) ** 2, 0.0))


def shade_sdf(sdf, bevel_px, pal_name, Y_norm, feather=0.65, crown=0.15, profile="round", rim=True):
    """Generic sculpted shading of an SDF shape (glyphs, trim, rod, star)."""
    d_in = np.maximum(-sdf, 0.0)
    R = max(bevel_px, 1.5)
    if profile == "cone":
        H = np.minimum(d_in, R * 3.0) * 0.85
    else:
        H = round_profile(d_in, R) + crown * R * np.tanh(d_in / (R * 2.5)) * 2.0
    H = gblur(H, 0.8)
    glass_t = None
    if pal_name in GLASS:
        glass_t = np.clip((d_in - R * 0.5) / (R * 1.6), 0.0, 1.0)
    rim_mask = np.exp(-d_in / (R * 0.6)) if rim else None
    rgb = light_height(H, pal_name, rim_mask=rim_mask, glass_t=glass_t, Y_norm=Y_norm)
    emis = EMISSIVE.get(pal_name, 0.0)
    if RENDER_CTX["logical"] <= 16 and pal_name in ("amber_glyph", "silver", "ivory"):
        emis = max(emis, 0.85)   # small sizes: keep glyph bright against the well
    if emis > 0:
        br = _hex3(RAMPS[pal_name][0][3])
        rgb = rgb + (br - rgb) * (emis * np.clip(d_in / (R * 1.2), 0, 1))[..., None] * (1.0 - rgb.mean(-1, keepdims=True) * 0.5)
    out = np.zeros(sdf.shape + (4,), dtype=np.float32)
    out[..., 0:3] = rgb
    out[..., 3] = sdf_cov(sdf, feather=feather)
    return out


def shade_height_layer(H, cov, pal_name, rim_mask=None, ao=None, spec_scale=1.0, env_w=1.0):
    rgb = light_height(H, pal_name, rim_mask=rim_mask, spec_scale=spec_scale, env_w=env_w)
    if ao is not None:
        rgb = rgb * ao[..., None]
    out = np.zeros(H.shape + (4,), dtype=np.float32)
    out[..., 0:3] = rgb
    out[..., 3] = cov
    return out


def rim_height(d_o, d_i, detail, offset=0.0):
    """Rolled-tube rim between outer edge (d_o) and well edge (d_i)."""
    W = np.maximum(d_o + d_i, 1e-3)
    s = np.clip(d_o / W, 0.0, 1.0)

    def prof(u):
        u = np.clip(u, 0.0, 1.0)
        return np.sqrt(np.maximum(1.0 - (2.0 * u - 1.0) ** 2, 0.0))

    if not detail:
        return offset + 0.5 * W * prof(s) * 0.9
    a0, a1 = 0.10, 0.80      # main tube
    g1 = 0.865               # groove end / inner lip start
    h_main = 0.5 * (a1 - a0) * W * prof((s - a0) / (a1 - a0))
    h_ol = 0.5 * 0.15 * W * prof(s / 0.15) * 1.15
    h_il = 0.5 * (1.0 - g1) * W * prof((s - g1) / (1.0 - g1)) * 1.1
    return offset + np.maximum(np.maximum(h_main, h_ol), h_il)


class Space:
    def __init__(self, logical, ss=SS):
        self.logical = logical
        self.ss = ss
        self.k = (logical * ss) / NATIVE
        self.S = logical * ss
        ys, xs = np.mgrid[0:self.S, 0:self.S]
        self.X = (xs + 0.5).astype(np.float32)
        self.Y = (ys + 0.5).astype(np.float32)
        self.Yn = (self.Y / float(self.S)).astype(np.float32)

    def final(self, px):
        return px * self.ss

    def width(self, units_128, min_final):
        return max(units_128 * self.k, min_final * self.ss)

    def gscale(self):
        if self.logical <= 16:
            return 1.46
        if self.logical <= 24:
            return 1.22
        return 1.16


def quest_pin_sdfs(sp: Space, chunky: bool):
    k = sp.k
    X, Y = sp.X, sp.Y
    if sp.logical <= 16:
        cx, cy = 64.0 * k, 52.0 * k
        r_head, tip_y, r_tip = 39.5 * k, 107.0 * k, 4.0 * k
        rim_t = sp.final(1.75)
    elif chunky:
        cx, cy = 64.0 * k, 51.0 * k
        r_head, tip_y, r_tip = 41.5 * k, 111.0 * k, 4.0 * k
        rim_t = max(15.5 * k, sp.final(2.85))
    else:
        cx, cy = 64.0 * k, 50.5 * k
        r_head, tip_y, r_tip = 42.5 * k, 112.5 * k, 3.8 * k
        rim_t = 17.0 * k

    sd_outer = sd_tapered_capsule(X, Y, cx, cy, r_head, cx, tip_y, r_tip)
    r_well = max(r_head - rim_t, 8.0 * k)
    well_tip_y = tip_y - rim_t * 1.45
    r_well_tip = max(r_tip * 1.1, r_well * 0.22)
    sd_well = sd_tapered_capsule(X, Y, cx, cy - 0.5 * k, r_well, cx, well_tip_y, r_well_tip)
    sd_bezel = np.maximum(sd_outer, -sd_well)
    return sd_outer, sd_well, sd_bezel, (cx, cy - 0.5 * k), r_well


def mission_seal_sdfs(sp: Space, chunky: bool):
    """Gold seal ringed by curved, swept stylized flame-burst plumes (symmetric)."""
    k = sp.k
    X, Y = sp.X, sp.Y
    if sp.logical <= 16:
        cx, cy = 64.0 * k, 66.0 * k
        r_ring, r_well = 35.5 * k, 23.0 * k
        n_tier = 1
        flame_boost = 0.72
    elif chunky:
        cx, cy = 64.0 * k, 66.0 * k
        r_ring, r_well = 38.0 * k, 26.5 * k
        n_tier = 2
        flame_boost = 0.88
    else:
        cx, cy = 64.0 * k, 66.0 * k
        r_ring, r_well = 38.5 * k, 27.5 * k
        n_tier = 3
        flame_boost = 1.0

    sd_ring = sd_circle(X, Y, cx, cy, r_ring)
    sd_well = sd_circle(X, Y, cx, cy, r_well)
    sd_flames = np.full_like(X, 1e6, dtype=np.float32)

    # Tall sculpted twin-licked crown plume at top center
    crown_h = (55.5 if sp.logical > 16 else 49.5) * k
    sd_crown_base = sd_tapered_capsule(X, Y, cx, cy - r_ring * 0.76, 8.8 * k,
                                       cx, cy - crown_h * 0.88, 3.8 * k)
    sd_crown_tip = sd_tapered_capsule(X, Y, cx, cy - crown_h * 0.86, 3.8 * k,
                                      cx, cy - crown_h, 1.3 * k)
    crown_sd = smin(sd_crown_base, sd_crown_tip, 1.8 * k)
    sp.mission_plumes = [crown_sd]
    sp.mission_ring_sd = sd_ring
    sd_flames = smin(sd_flames, crown_sd, 2.5 * k)

    # Curved 2-segment flame tongues swept upward toward the crown
    if n_tier == 3:
        specs = [
            # (base_deg, mid_deg, tip_deg, mid_r, tip_r, base_w, mid_w, tip_w)
            (26,  20,  11, 47.0, 55.5, 7.6, 4.5, 1.2),
            (54,  45,  33, 46.5, 54.0, 7.2, 4.2, 1.2),
            (84,  74,  61, 45.5, 52.0, 6.8, 3.9, 1.3),
            (114, 105, 93, 44.5, 50.0, 6.4, 3.7, 1.3),
            (144, 138, 129, 43.5, 48.0, 5.8, 3.4, 1.4),
            (170, 168, 164, 42.5, 46.2, 5.2, 3.1, 1.5),
        ]
    elif n_tier == 2:
        specs = [
            (30,  22,  12, 46.5, 54.5, 8.0, 4.8, 1.5),
            (65,  55,  42, 45.5, 52.0, 7.4, 4.5, 1.5),
            (102, 92,  80, 44.5, 50.0, 7.0, 4.2, 1.6),
            (138, 132, 122, 43.5, 48.0, 6.4, 3.8, 1.7),
            (168, 166, 162, 42.5, 46.5, 5.8, 3.4, 1.8),
        ]
    else:
        specs = [
            (38,  30,  20, 43.5, 49.0, 7.8, 4.8, 1.8),
            (82,  73,  62, 42.5, 47.5, 7.4, 4.6, 1.9),
            (126, 120, 112, 41.5, 46.5, 7.0, 4.3, 2.0),
            (166, 164, 160, 40.8, 45.5, 6.4, 4.0, 2.0),
        ]

    for b_deg, m_deg, t_deg, m_r, t_r, bw, mw, tw in specs:
        m_adj = r_ring / k + (m_r - r_ring / k) * flame_boost
        t_adj = r_ring / k + (t_r - r_ring / k) * flame_boost
        for side in (-1.0, 1.0):
            ab = -math.pi / 2.0 + side * math.radians(b_deg)
            am = -math.pi / 2.0 + side * math.radians(m_deg)
            at = -math.pi / 2.0 + side * math.radians(t_deg)
            xb, yb = cx + (r_ring * 0.78) * math.cos(ab), cy + (r_ring * 0.78) * math.sin(ab)
            xm, ym = cx + (m_adj * k) * math.cos(am), cy + (m_adj * k) * math.sin(am)
            xt, yt = cx + (t_adj * k) * math.cos(at), cy + (t_adj * k) * math.sin(at)
            seg1 = sd_tapered_capsule(X, Y, xb, yb, bw * k, xm, ym, mw * k)
            seg2 = sd_tapered_capsule(X, Y, xm, ym, mw * k, xt, yt, tw * k)
            flame = smin(seg1, seg2, 1.6 * k)
            sp.mission_plumes.append(flame)
            sd_flames = smin(sd_flames, flame, 2.4 * k)

    sd_outer = smin(sd_ring, sd_flames, 3.0 * k)
    sd_bezel = np.maximum(sd_outer, -sd_well)
    return sd_outer, sd_well, sd_bezel, (cx, cy), r_well


def paint_badge(dst, sd_outer, sd_well, sd_bezel, sp: Space, chrome: str, chunky: bool):
    k = sp.k
    outline_w = sp.width(2.7 if chunky else 2.5, 0.90 if sp.logical <= 16 else (1.2 if chunky else 2.4))
    bevel_w = sp.width(7.8 if chunky else 8.2, 1.15 if sp.logical <= 16 else (1.65 if chunky else 7.5))

    sh_cov = sdf_cov(sd_outer - outline_w, feather=1.0 * k)
    sh_im = Image.fromarray(np.clip(sh_cov * 255.0, 0, 255).astype(np.uint8), "L")
    sh_im = sh_im.transform(sh_im.size, Image.AFFINE, (1, 0, 0.0, 0, 1, -3.0 * k), resample=Image.BILINEAR)
    sh_im = sh_im.filter(ImageFilter.GaussianBlur(radius=max(2.6 * k, sp.final(0.75))))
    sh_arr = (np.asarray(sh_im, dtype=np.float32) / 255.0) * (0.44 if not chunky else 0.36)
    over_pre(dst, apply_color(sh_arr, C("04050a", 255)))

    pal_name = "silver" if chrome == "silver" else "gold"
    pal = PALETTES[pal_name]
    out_cov = sdf_cov(sd_outer - outline_w, feather=0.7 * max(k, 0.25))
    over_pre(dst, apply_color(out_cov, pal["outline"]))

    well_cov = sdf_cov(sd_well - 1.2 * k, feather=0.6 * max(k, 0.25))
    if chrome == "silver":
        well_col_top, well_col_bot = C("262b34"), C("3a404c")
    else:
        well_col_top, well_col_bot = C("2b1f16"), C("463222")
    t_w = np.clip((sp.Yn - 0.25) / 0.45, 0.0, 1.0)[..., None]
    w_top, w_bot = rgba_f(well_col_top), rgba_f(well_col_bot)
    well_layer = np.zeros(sp.Yn.shape + (4,), dtype=np.float32)
    well_layer[..., 0:3] = w_top[0:3] + (w_bot[0:3] - w_top[0:3]) * t_w
    well_layer[..., 3] = well_cov * 0.96
    over_pre(dst, well_layer)

    inner_rim_shadow = np.clip(1.0 - np.maximum(-sd_well, 0.0) / max(5.5 * k, sp.final(1.1)), 0.0, 1.0) * well_cov
    over_pre(dst, apply_color(inner_rim_shadow * 0.55, C("090604", 255)))

    inner_edge = sdf_cov(np.abs(sd_well) - max(0.8 * k, sp.final(0.35)), feather=0.5 * max(k, 0.25))
    over_pre(dst, apply_color(inner_edge * 0.65, pal["outline"]))

    bezel_layer = shade_sdf(sd_bezel, bevel_w, pal_name, sp.Yn, feather=0.7 * max(k, 0.25), crown=0.14)
    over_pre(dst, bezel_layer)


def drop_shadow(dst, sd_shape, sp, outline_w, chunky):
    k = sp.k
    sh_cov = sdf_cov(sd_shape - outline_w, feather=1.0 * k)
    sh_im = Image.fromarray(np.clip(sh_cov * 255.0, 0, 255).astype(np.uint8), "L")
    sh_im = sh_im.transform(sh_im.size, Image.AFFINE, (1, 0, -1.2 * k, 0, 1, -3.4 * k), resample=Image.BILINEAR)
    sh_im = sh_im.filter(ImageFilter.GaussianBlur(radius=max(2.8 * k, sp.final(0.75))))
    sh_arr = (np.asarray(sh_im, dtype=np.float32) / 255.0) * (0.50 if not chunky else 0.36)
    over_pre(dst, apply_color(sh_arr, C("04050a", 255)))


def paint_well(dst, sd_well, sp, chrome, bc, r_well, rim_cov):
    k = sp.k
    X, Y = sp.X, sp.Y
    cx, cy = bc
    detail = sp.logical > 24
    well_cov = sdf_cov(sd_well, feather=0.6 * max(k, 0.25))
    if chrome == "silver":
        c_edge, c_mid, c_glow = _hex3("15181e"), _hex3("2a2f38"), _hex3("444b57")
    else:
        c_edge, c_mid, c_glow = _hex3("1c120a"), _hex3("33241a"), _hex3("57402a")
    rr = np.sqrt((X - cx) ** 2 + (Y - (cy + 0.18 * r_well)) ** 2) / max(r_well, 1.0)
    t = np.clip(rr, 0.0, 1.0)[..., None]
    rgb = c_glow + (c_mid - c_glow) * np.clip(t * 1.3, 0, 1)
    rgb = rgb + (c_edge - rgb) * np.clip((t - 0.62) / 0.38, 0, 1)
    layer = np.zeros(X.shape + (4,), dtype=np.float32)
    layer[..., 0:3] = rgb
    layer[..., 3] = well_cov
    over_pre(dst, layer)

    # inner shadow cast by the raised rim from the top-left key light
    rim_im = Image.fromarray(np.clip(rim_cov * 255, 0, 255).astype(np.uint8), "L")
    off = max(3.2 * k, sp.final(0.6))
    rim_im = rim_im.transform(rim_im.size, Image.AFFINE, (1, 0, -off, 0, 1, -off * 1.2), resample=Image.BILINEAR)
    rim_im = rim_im.filter(ImageFilter.GaussianBlur(radius=max(3.0 * k, sp.final(0.5))))
    sh = np.asarray(rim_im, dtype=np.float32) / 255.0
    edge_ao = np.exp(-np.maximum(-sd_well, 0.0) / max(2.6 * k, sp.final(0.45)))
    dark = np.clip(sh * 0.70 + edge_ao * 0.45, 0.0, 0.85) * well_cov
    over_pre(dst, apply_color(dark, C("050302", 255)))

    if detail or sp.logical >= 24:
        # glass sheen arc across the top of the well
        sd_cres = np.maximum(sd_well + 2.2 * k,
                             -sd_circle(X, Y, cx, cy + r_well * 0.22, r_well * 0.98))
        cres = sdf_cov(sd_cres, feather=1.6 * k)
        fade = np.clip(1.0 - (Y - (cy - r_well)) / max(r_well * 0.55, 1.0), 0.0, 1.0)
        over_pre(dst, apply_color(cres * fade * (0.22 if detail else 0.14), C("fff4d8", 255)))


def paint_badge_v3(dst, sd_outer, sd_well, sd_bezel, sp, chrome, chunky, bc, r_well, family):
    k = sp.k
    detail = sp.logical > 24
    pal_name = "silver" if chrome == "silver" else "gold"
    outline_c = C("222428") if chrome == "silver" else C("2a1a0c")
    outline_w = sp.width(2.6 if chunky else 2.6, 0.90 if sp.logical <= 16 else (1.2 if chunky else 2.4))
    drop_shadow(dst, sd_outer, sp, outline_w, chunky)
    over_pre(dst, apply_color(sdf_cov(sd_outer - outline_w, feather=0.7 * max(k, 0.25)), outline_c))

    if family == "mission":
        # cast-metal flame plumes: per-plume rolled bevel, max-combined (creases between plumes)
        sd_ring = sp.mission_ring_sd
        Rp = max(5.2 * k, sp.final(0.9))
        Hp = np.zeros_like(sd_outer)
        for psd in sp.mission_plumes:
            Hp = np.maximum(Hp, round_profile(np.maximum(-psd, 0.0), Rp) * 0.95)
        Hp = gblur(Hp, 0.8)
        pl_cov = sdf_cov(sd_outer, feather=0.7 * max(k, 0.25))
        ao_p = cavity_ao(Hp, pl_cov, max(3.0 * k, 2.0), 1.6) if detail else None
        rim_m = np.exp(-np.maximum(-sd_outer, 0.0) / max(2.5 * k, sp.final(0.4)))
        over_pre(dst, shade_height_layer(Hp, pl_cov, pal_name, rim_mask=rim_m, ao=ao_p))
        # crisp dark seam where the seal ring sits on the plumes
        seam_w = sp.width(1.6, 0.35 if sp.logical <= 16 else 0.6)
        over_pre(dst, apply_color(sdf_cov(sd_ring - seam_w, feather=0.6 * max(k, 0.25)) * 0.9, outline_c))
        sd_rim_outer = sd_ring
    else:
        sd_rim_outer = sd_outer

    d_o = np.maximum(-sd_rim_outer, 0.0)
    d_i = np.maximum(sd_well, 0.0)
    H = rim_height(d_o, d_i, detail)
    H = gblur(H, 0.9 if detail else 0.6)
    rim_cov = sdf_cov(np.maximum(sd_rim_outer, -sd_well), feather=0.7 * max(k, 0.25))
    W = np.maximum(d_o + d_i, 1.0)
    ao = cavity_ao(H, rim_cov, max(2.6 * k, 1.5), 1.9) if detail else np.ones_like(H)
    # AO toward the well edge (rim meets recessed well)
    ao = ao * (1.0 - 0.45 * np.exp(-d_i / np.maximum(0.05 * W, 1.0)))
    rim_m = np.exp(-d_o / np.maximum(0.16 * W, 1.0))
    over_pre(dst, shade_height_layer(H, rim_cov, pal_name, rim_mask=rim_m, ao=ao))

    paint_well(dst, sd_well, sp, chrome, bc, r_well, rim_cov)
    # thin dark line where the inner lip drops into the well
    il = sdf_cov(np.abs(sd_well) - max(0.55 * k, sp.final(0.22)), feather=0.5 * max(k, 0.25))
    over_pre(dst, apply_color(il * 0.75, outline_c))


def draw_glyph(sp: Space, name: str, bc: tuple[float, float], r_well: float, chunky: bool):
    k = sp.k
    X, Y = sp.X, sp.Y
    cx, cy = bc
    gs = sp.gscale()
    u = (r_well / (28.5 * k)) * gs * k
    layer = new_layer(sp.S, sp.S)

    if name == "exclaim":
        bar_top_y = cy - 11.5 * u
        bar_bot_y = cy + 3.2 * u
        r_top = max(5.6 * u, sp.final(1.15) if chunky else 0.0)
        r_bot = max(3.4 * u, sp.final(0.85) if chunky else 0.0)
        dot_y = cy + 13.8 * u
        dot_r = max(4.6 * u, sp.final(1.05) if chunky else 0.0)
        sd_bar = sd_tapered_capsule(X, Y, cx, bar_top_y, r_top, cx, bar_bot_y, r_bot)
        sd_dot = sd_circle(X, Y, cx, dot_y, dot_r)
        sd = np.minimum(sd_bar, sd_dot)
        aura = sdf_cov(sd - 5.0 * u, feather=4.6 * u) * (0.60 if not chunky else 0.30)
        over_pre(layer, apply_color(aura, C("ffcf56", 255)))
        ow = sp.width(1.6, 0.12 if sp.logical <= 16 else (0.55 if chunky else 1.3))
        over_pre(layer, apply_color(sdf_cov(sd - ow, feather=0.55), PALETTES["amber_glyph"]["outline"]))
        g_yn = np.clip((Y - (cy - 18.0 * u)) / max(36.0 * u, 1.0), 0.0, 1.0)
        over_pre(layer, shade_sdf(sd, max(4.2 * u, sp.final(0.95)), "amber_glyph", g_yn, feather=0.6, crown=0.24))

    elif name == "check":
        p0 = (cx - 12.5 * u, cy + 1.5 * u)
        p1 = (cx - 2.8 * u, cy + 11.2 * u)
        p2 = (cx + 13.5 * u, cy - 10.5 * u)
        r = max(4.2 * u, sp.final(0.95) if chunky else 0.0)
        sd = np.minimum(sd_capsule(X, Y, p0[0], p0[1], p1[0], p1[1], r),
                        sd_capsule(X, Y, p1[0], p1[1], p2[0], p2[1], r))
        aura = sdf_cov(sd - 3.5 * u, feather=3.2 * u) * (0.35 if not chunky else 0.22)
        over_pre(layer, apply_color(aura, C("42f584", 255)))
        ow = sp.width(1.8, 0.55 if chunky else 1.4)
        over_pre(layer, apply_color(sdf_cov(sd - ow, feather=0.55), PALETTES["green"]["outline"]))
        g_yn = np.clip((Y - (cy - 15.0 * u)) / max(30.0 * u, 1.0), 0.0, 1.0)
        over_pre(layer, shade_sdf(sd, max(3.8 * u, sp.final(0.9)), "green", g_yn, feather=0.6, crown=0.20))

    elif name == "hourglass":
        hw, hh = 12.2 * u, 14.5 * u
        cap_r = max(2.4 * u, sp.final(0.65) if chunky else 0.0)
        gap = 1.1 * u
        sd_top = sd_triangle(X, Y, (cx - hw * 0.9, cy - hh), (cx + hw * 0.9, cy - hh), (cx, cy - gap))
        sd_bot = sd_triangle(X, Y, (cx - hw * 0.9, cy + hh), (cx + hw * 0.9, cy + hh), (cx, cy + gap))
        sd_cap1 = sd_capsule(X, Y, cx - hw, cy - hh, cx + hw, cy - hh, cap_r)
        sd_cap2 = sd_capsule(X, Y, cx - hw, cy + hh, cx + hw, cy + hh, cap_r)
        sd_waist = sd_circle(X, Y, cx, cy, max(2.2 * u, sp.final(0.6) if chunky else 0.0))
        sd = np.minimum(np.minimum(sd_top, sd_bot), np.minimum(np.minimum(sd_cap1, sd_cap2), sd_waist))
        aura = sdf_cov(sd - 3.2 * u, feather=3.0 * u) * (0.38 if not chunky else 0.22)
        over_pre(layer, apply_color(aura, C("42f584", 255)))
        ow = sp.width(1.7, 0.50 if chunky else 1.35)
        over_pre(layer, apply_color(sdf_cov(sd - ow, feather=0.55), PALETTES["green"]["outline"]))
        g_yn = np.clip((Y - (cy - hh)) / max(2.0 * hh, 1.0), 0.0, 1.0)
        over_pre(layer, shade_sdf(sd, max(3.6 * u, sp.final(0.85)), "green", g_yn, feather=0.6, crown=0.18))
        if not chunky or sp.logical >= 24:
            sand_sd = sd_triangle(X, Y, (cx - hw * 0.52, cy + hh - cap_r * 0.9),
                                  (cx + hw * 0.52, cy + hh - cap_r * 0.9), (cx, cy + gap + 4.0 * u))
            over_pre(layer, apply_color(sdf_cov(sand_sd) * 0.45, C("d2ffe4", 255)))

    elif name == "cycle":
        rad = 13.5 * u
        thick = max(4.2 * u, sp.final(1.05) if chunky else 0.0)
        dist = np.sqrt((X - cx) ** 2 + (Y - cy) ** 2)
        ang = np.arctan2(Y - cy, X - cx)

        def arc_sdf(a0_deg, a1_deg):
            a0, a1 = math.radians(a0_deg), math.radians(a1_deg)
            amid = 0.5 * (a0 + a1)
            half = 0.5 * (a1 - a0)
            da = np.abs(np.arctan2(np.sin(ang - amid), np.cos(ang - amid)))
            p0x, p0y = cx + rad * math.cos(a0), cy + rad * math.sin(a0)
            p1x, p1y = cx + rad * math.cos(a1), cy + rad * math.sin(a1)
            d_end = np.minimum(np.sqrt((X - p0x) ** 2 + (Y - p0y) ** 2),
                               np.sqrt((X - p1x) ** 2 + (Y - p1y) ** 2))
            d_arc = np.where(da <= half, np.abs(dist - rad), d_end)
            return d_arc - thick * 0.5

        def head_sdf(tip_deg):
            th = math.radians(tip_deg)
            tx, ty = cx + rad * math.cos(th), cy + rad * math.sin(th)
            txd, tyd = -math.sin(th), math.cos(th)
            nx, ny = math.cos(th), math.sin(th)
            L = max(8.2 * u, sp.final(1.9) if chunky else 0.0)
            W = max(7.2 * u, sp.final(1.7) if chunky else 0.0)
            p_tip = (tx + txd * L * 0.65, ty + tyd * L * 0.65)
            p_l = (tx - txd * L * 0.32 + nx * W * 0.55, ty - tyd * L * 0.32 + ny * W * 0.55)
            p_r = (tx - txd * L * 0.32 - nx * W * 0.55, ty - tyd * L * 0.32 - ny * W * 0.55)
            return sd_triangle(X, Y, p_tip, p_l, p_r)

        if sp.logical <= 16:
            sd1 = np.minimum(arc_sdf(-145, -36), head_sdf(-28))
            sd2 = np.minimum(arc_sdf(35, 144), head_sdf(152))
        elif chunky:
            sd1 = np.minimum(arc_sdf(-152, -26), head_sdf(-20))
            sd2 = np.minimum(arc_sdf(28, 154), head_sdf(160))
        else:
            sd1 = np.minimum(arc_sdf(-160, -18), head_sdf(-14))
            sd2 = np.minimum(arc_sdf(20, 162), head_sdf(166))
        sd = np.minimum(sd1, sd2)
        aura = sdf_cov(sd - 3.0 * u, feather=2.8 * u) * (0.35 if not chunky else 0.16)
        over_pre(layer, apply_color(aura, C("4db6ff", 255)))
        ow = sp.width(1.5, 0.35 if sp.logical <= 16 else (0.50 if chunky else 1.3))
        over_pre(layer, apply_color(sdf_cov(sd - ow, feather=0.55), PALETTES["blue"]["outline"]))
        g_yn = np.clip((Y - (cy - 18.0 * u)) / max(36.0 * u, 1.0), 0.0, 1.0)
        over_pre(layer, shade_sdf(sd, max(3.2 * u, sp.final(0.8)), "blue", g_yn, feather=0.6, crown=0.18))

    elif name == "lock":
        body_hw = 11.8 * u
        body_hh = (8.8 if sp.logical <= 16 else 9.8) * u
        body_cy = cy + (5.2 if sp.logical > 16 else 4.6) * u
        sd_body = sd_rrect(X, Y, cx, body_cy, body_hw, body_hh, max(2.4 * u, sp.final(0.45)))
        sh_r = (7.2 if sp.logical <= 16 else 7.8) * u
        sh_t = max(3.0 * u, sp.final(0.72) if sp.logical <= 16 else (sp.final(0.95) if chunky else 0.0))
        sh_cy = body_cy - body_hh - (0.8 * u if sp.logical <= 16 else -0.8 * u)
        dist = np.sqrt((X - cx) ** 2 + (Y - sh_cy) ** 2)
        d_u = np.where(Y <= sh_cy, np.abs(dist - sh_r),
                       np.minimum(np.abs(X - (cx - sh_r)), np.abs(X - (cx + sh_r))))
        sd_shackle = np.maximum(d_u - sh_t * 0.5, Y - (body_cy - body_hh * 0.35))
        sd = np.minimum(sd_body, sd_shackle)
        ow = sp.width(1.6, 0.10 if sp.logical <= 16 else (0.55 if chunky else 1.4))
        over_pre(layer, apply_color(sdf_cov(sd - ow, feather=0.55), C("161920", 255)))
        g_yn = np.clip((Y - (sh_cy - sh_r)) / max(32.0 * u, 1.0), 0.0, 1.0)
        lk_layer = shade_sdf(sd, max(3.4 * u, sp.final(0.75)), "silver", g_yn, feather=0.6, crown=0.26)
        if sp.logical <= 16:
            # Boost silver brightness inside small 16px well
            lk_layer[..., 0:3] = np.clip(lk_layer[..., 0:3] * 1.18 + 0.08, 0.0, 1.0)
        over_pre(layer, lk_layer)
        kh_cy = body_cy - 0.8 * u
        kh_r = max(2.6 * u, sp.final(0.70) if chunky else 0.0)
        kh_sd = np.minimum(sd_circle(X, Y, cx, kh_cy, kh_r),
                           sd_capsule(X, Y, cx, kh_cy, cx, kh_cy + 4.4 * u, max(1.5 * u, sp.final(0.42) if chunky else 0.0)))
        over_pre(layer, apply_color(sdf_cov(kh_sd) * sdf_cov(sd_body), C("101318", 250)))

    elif name == "book":
        pw, ph = 13.5 * u, 14.2 * u
        gap = (2.1 if sp.logical <= 16 else 1.4) * u
        flare, drop = 1.8 * u, 1.6 * u
        lp = [(cx - gap, cy - ph + 1.0 * u), (cx - gap - pw, cy - ph - flare * 0.2),
              (cx - gap - pw, cy + ph + drop), (cx - gap, cy + ph - 0.8 * u)]
        rp = [(cx + gap, cy - ph + 1.0 * u), (cx + gap + pw, cy - ph - flare * 0.2),
              (cx + gap + pw, cy + ph + drop), (cx + gap, cy + ph - 0.8 * u)]
        sd_pages = np.minimum(sd_polygon(X, Y, lp), sd_polygon(X, Y, rp))
        cover_pts = [
            (cx - gap - pw - 1.5 * u, cy + ph + drop - 1.5 * u),
            (cx, cy + ph + 1.2 * u),
            (cx + gap + pw + 1.5 * u, cy + ph + drop - 1.5 * u),
            (cx + gap + pw + 1.5 * u, cy + ph + drop + 2.4 * u),
            (cx, cy + ph + 4.0 * u),
            (cx - gap - pw - 1.5 * u, cy + ph + drop + 2.4 * u),
        ]
        sd_cover = sd_polygon(X, Y, cover_pts)
        ow = sp.width(1.6, 0.50 if chunky else 1.3)
        over_pre(layer, apply_color(sdf_cov(np.minimum(sd_pages, sd_cover) - ow, feather=0.55), PALETTES["ivory"]["outline"]))
        g_yn = np.clip((Y - (cy - ph)) / max(2.2 * ph, 1.0), 0.0, 1.0)
        over_pre(layer, shade_sdf(sd_cover, max(2.4 * u, sp.final(0.6)), "gold", g_yn, feather=0.55, crown=0.10))
        over_pre(layer, shade_sdf(sd_pages, max(3.0 * u, sp.final(0.7)), "ivory", g_yn, feather=0.55, crown=0.14))
        spine = sd_capsule(X, Y, cx, cy - ph + 0.8 * u, cx, cy + ph - 0.2 * u,
                           sp.final(0.50) if sp.logical <= 16 else max(1.1 * u, sp.final(0.42)))
        over_pre(layer, apply_color(sdf_cov(spine) * 0.90, C("3a1f0a", 255)))
        if not chunky or sp.logical >= 24:
            for dy in (-6.5, -1.0, 4.5):
                ln = sd_capsule(X, Y, cx - gap - 3.2 * u, cy + dy * u,
                                cx - gap - 10.2 * u, cy + (dy + 0.3) * u, max(0.75 * u, sp.final(0.28)))
                over_pre(layer, apply_color(sdf_cov(ln) * 0.55, C("9c7344", 255)))
        sx, sy = cx + gap + 6.8 * u, cy - 2.0 * u
        sr = max(4.2 * u, sp.final(1.0) if chunky else 0.0)
        sd_spark = sd_polygon(X, Y, [(sx, sy - sr * 1.25), (sx + sr, sy), (sx, sy + sr * 1.25), (sx - sr, sy)])
        over_pre(layer, apply_color(sdf_cov(sd_spark - 0.8 * u), C("4d2806", 200)))
        over_pre(layer, shade_sdf(sd_spark, max(2.0 * u, sp.final(0.55)), "amber_glyph", g_yn, feather=0.5, crown=0.2))

    return layer


def star8_points(cx, cy, r_major, r_minor, r_in):
    pts = []
    for i in range(16):
        a = -math.pi / 2.0 + i * math.pi / 8.0
        r = r_major if i % 4 == 0 else (r_minor if i % 4 == 2 else r_in)
        pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    return pts


def paint_fame_v2(dst, sp: Space, chunky: bool):
    k = sp.k
    RENDER_CTX['logical'] = sp.logical
    X, Y = sp.X, sp.Y
    cx = 64.0 * k
    if sp.logical <= 16:
        rod_y, rod_hw = 22.0 * k, 38.0 * k
        rod_r, knob_r = sp.final(0.9), sp.final(1.25)
        top_y, bot_y, notch = 22.0 * k, 108.0 * k, 14.0 * k
        ban_hw, trim_w = 27.5 * k, sp.final(1.15)
    elif chunky:
        rod_y, rod_hw = 20.0 * k, 42.0 * k
        rod_r, knob_r = max(3.6 * k, sp.final(1.05)), max(5.6 * k, sp.final(1.5))
        top_y, bot_y, notch = 20.0 * k, 113.0 * k, 16.5 * k
        ban_hw, trim_w = 30.5 * k, max(4.8 * k, sp.final(1.45))
    else:
        rod_y, rod_hw = 19.5 * k, 42.5 * k
        rod_r, knob_r = 3.6 * k, 5.6 * k
        top_y, bot_y, notch = 19.5 * k, 113.5 * k, 17.5 * k
        ban_hw, trim_w = 30.5 * k, 4.6 * k

    banner_pts = [(cx - ban_hw, top_y), (cx + ban_hw, top_y),
                  (cx + ban_hw, bot_y), (cx, bot_y - notch), (cx - ban_hw, bot_y)]
    sd_banner = sd_polygon(X, Y, banner_pts)
    sd_rod = sd_capsule(X, Y, cx - rod_hw, rod_y, cx + rod_hw, rod_y, rod_r)
    sd_knobs = np.minimum(sd_circle(X, Y, cx - rod_hw, rod_y, knob_r),
                          sd_circle(X, Y, cx + rod_hw, rod_y, knob_r))
    loop_off = ban_hw * 0.56
    loop_hw = max(3.6 * k, sp.final(0.95) if chunky else 0.0)
    loop_hh = max(6.2 * k, sp.final(1.45) if chunky else 0.0)
    sd_loops = np.minimum(
        sd_rrect(X, Y, cx - loop_off, rod_y + 1.0 * k, loop_hw, loop_hh, max(1.6 * k, sp.final(0.45))),
        sd_rrect(X, Y, cx + loop_off, rod_y + 1.0 * k, loop_hw, loop_hh, max(1.6 * k, sp.final(0.45))),
    )
    sd_hardware = np.minimum(np.minimum(sd_rod, sd_knobs), sd_loops)
    sd_all = np.minimum(sd_banner, sd_hardware)
    outline_w = sp.width(2.6 if chunky else 2.4, 1.0 if chunky else 2.2)

    sh_cov = sdf_cov(sd_all - outline_w, feather=1.0 * k)
    sh_im = Image.fromarray(np.clip(sh_cov * 255.0, 0, 255).astype(np.uint8), "L")
    sh_im = sh_im.transform(sh_im.size, Image.AFFINE, (1, 0, 0, 0, 1, -3.0 * k), resample=Image.BILINEAR)
    sh_im = sh_im.filter(ImageFilter.GaussianBlur(radius=max(2.6 * k, sp.final(0.75))))
    sh_arr = (np.asarray(sh_im, dtype=np.float32) / 255.0) * (0.44 if not chunky else 0.36)
    over_pre(dst, apply_color(sh_arr, C("04050a", 255)))

    over_pre(dst, apply_color(sdf_cov(sd_all - outline_w, feather=0.65), C("2a140c")))

    cloth_cov = sdf_cov(sd_banner, feather=0.65)
    t_v = np.clip((Y - top_y) / max(bot_y - top_y, 1.0), 0.0, 1.0)
    xn = (X - cx) / max(ban_hw, 1.0)
    n_folds = 2.0 if sp.logical <= 16 else 3.0
    fold_amp = (5.5 * k) * (0.35 + 0.65 * t_v)
    Hc = fold_amp * (0.5 + 0.5 * np.cos(xn * math.pi * n_folds + 0.35 * np.sin(t_v * 3.0)))
    Hc += 3.0 * k * np.sqrt(np.clip(1.0 - xn ** 2, 0.0, 1.0))          # slight belly
    Hc *= np.clip(np.maximum(-sd_banner, 0.0) / max(3.0 * k, 1.0), 0.0, 1.0) ** 0.5
    Hc = gblur(Hc, max(1.2 * k, 1.0))
    cloth_rgb = light_height(Hc, "crimson", spec_scale=0.35, env_w=0.55)
    cloth_rgb *= (0.92 - 0.25 * t_v)[..., None]
    rod_sh = np.clip(1.0 - np.maximum(Y - (rod_y + rod_r), 0.0) / max(10.0 * k, sp.final(2.0)), 0.0, 1.0)
    cloth_rgb *= (1.0 - 0.55 * rod_sh[..., None])
    cloth_layer = np.zeros(X.shape + (4,), dtype=np.float32)
    cloth_layer[..., 0:3] = np.clip(cloth_rgb, 0.0, 1.0)
    cloth_layer[..., 3] = cloth_cov
    over_pre(dst, cloth_layer)

    sd_trim = np.maximum(sd_banner, -(sd_banner + trim_w))
    sd_trim = np.maximum(sd_trim, (top_y + rod_r * 0.6) - Y)
    seam_cov = sdf_cov(np.abs(sd_banner + trim_w) - max(0.7 * k, sp.final(0.3))) * cloth_cov
    over_pre(dst, apply_color(seam_cov * 0.55, C("220a08", 255)))
    over_pre(dst, shade_sdf(sd_trim, max(trim_w * 0.65, sp.final(0.7)), "gold", sp.Yn, feather=0.6, crown=0.10))

    over_pre(dst, apply_color(sdf_cov(sd_hardware - max(0.8 * k, sp.final(0.3))), C("2d1e12", 210)))
    over_pre(dst, shade_sdf(sd_hardware, max(rod_r * 0.95, sp.final(0.85)), "gold", sp.Yn, feather=0.6, crown=0.18))

    star_cy = top_y + (bot_y - notch - top_y) * 0.50 + 2.0 * k
    if sp.logical <= 16:
        # 4-point diamond star reads crisper than 8 points at 16px
        pts, boss_r = star8_points(cx, star_cy, 17.0 * k, 9.0 * k, 6.2 * k), 6.5 * k
    elif chunky:
        pts, boss_r = star8_points(cx, star_cy, 19.0 * k, 13.5 * k, 7.8 * k), 7.8 * k
    else:
        pts, boss_r = star8_points(cx, star_cy, 20.5 * k, 14.5 * k, 8.2 * k), 8.2 * k

    sd_rays = sd_polygon(X, Y, pts)
    sd_boss = sd_circle(X, Y, cx, star_cy, boss_r)
    sd_sun = np.minimum(sd_rays, sd_boss)
    ow_sun = sp.width(1.4, 0.45 if chunky else 1.15)
    over_pre(dst, apply_color(sdf_cov(sd_sun - ow_sun, feather=0.55), C("2a140c", 235)))
    s_yn = np.clip((Y - (star_cy - 19.0 * k)) / max(38.0 * k, 1.0), 0.0, 1.0)
    over_pre(dst, shade_sdf(sd_rays, max(3.2 * k, sp.final(0.7)), "gold", s_yn, feather=0.55, profile="cone"))
    over_pre(dst, apply_color(sdf_cov(np.abs(sd_boss) - max(0.7 * k, sp.final(0.28))), C("4a2608", 160)))
    over_pre(dst, shade_sdf(sd_boss, max(boss_r * 0.85, sp.final(0.9)), "gold", s_yn, feather=0.55, crown=0.25))


def arr_to_img(arr):
    a = np.clip(np.rint(arr * 255.0), 0, 255).astype(np.uint8)
    mask = a[:, :, 3] == 0
    a[mask, 0] = 0
    a[mask, 1] = 0
    a[mask, 2] = 0
    return Image.fromarray(a, "RGBA")


def symmetrize_h(arr):
    return (arr + arr[:, ::-1, :]) * 0.5


def crisp_alpha(im, lo=5, hi=250):
    a = np.array(im)
    al = a[:, :, 3].astype(np.int16)
    al = np.where(al <= lo, 0, al)
    al = np.where(al >= hi, 255, al)
    a[:, :, 3] = al.astype(np.uint8)
    mask = a[:, :, 3] == 0
    a[mask, 0] = 0
    a[mask, 1] = 0
    a[mask, 2] = 0
    return Image.fromarray(a, "RGBA")


def downsample(master, w, h, sym_h=False):
    img2x = crisp_alpha(master.resize((w * 2, h * 2), Image.Resampling.LANCZOS))
    img1x = crisp_alpha(master.resize((w, h), Image.Resampling.LANCZOS))
    if sym_h:
        a2 = np.asarray(img2x, dtype=np.float32)
        a2 = (a2 + a2[:, ::-1, :]) * 0.5
        img2x = crisp_alpha(Image.fromarray(np.clip(np.rint(a2), 0, 255).astype(np.uint8), "RGBA"))
        a1 = np.asarray(img1x, dtype=np.float32)
        a1 = (a1 + a1[:, ::-1, :]) * 0.5
        img1x = crisp_alpha(Image.fromarray(np.clip(np.rint(a1), 0, 255).astype(np.uint8), "RGBA"))
    return img1x, img2x


def render_master(icon, logical, chunky):
    sp = Space(logical, SS)
    RENDER_CTX["logical"] = logical
    dst = new_layer(sp.S, sp.S)
    family, chrome = icon["family"], icon["chrome"]

    if family == "fame":
        paint_fame_v2(dst, sp, chunky)
        dst = symmetrize_h(dst)
        return arr_to_img(dst), True

    if family == "quest":
        sd_outer, sd_well, sd_bezel, bc, r_well = quest_pin_sdfs(sp, chunky)
    else:
        sd_outer, sd_well, sd_bezel, bc, r_well = mission_seal_sdfs(sp, chunky)

    paint_badge_v3(dst, sd_outer, sd_well, sd_bezel, sp, chrome, chunky, bc, r_well, family)
    dst = symmetrize_h(dst)
    g = draw_glyph(sp, icon["glyph"], bc, r_well, chunky)
    over_pre(dst, g)
    sym_glyph = icon["glyph"] in ("exclaim", "hourglass", "lock")
    return arr_to_img(dst), sym_glyph


def com_report(name, im):
    a = np.array(im, dtype=np.float32)
    alpha = a[:, :, 3]
    s = float(alpha.sum())
    h, w = alpha.shape
    bb = Image.fromarray(alpha.astype(np.uint8), "L").getbbox()
    if s < 1:
        return f"{name}: empty"
    ys, xs = np.mgrid[0:h, 0:w]
    cx = float(((xs + 0.5) * alpha).sum() / s)
    cy = float(((ys + 0.5) * alpha).sum() / s)
    bcx = (bb[0] + bb[2]) / 2.0
    bcy = (bb[1] + bb[3]) / 2.0
    return (f"{name}: {w}x{h}  CoM=({cx:.2f},{cy:.2f}) off=({cx-w/2:.2f},{cy-h/2:.2f})  "
            f"bbox={bb} b-off=({bcx-w/2:.2f},{bcy-h/2:.2f})")


def write_svg(icon, path: Path):
    family, chrome, glyph = icon["family"], icon["chrome"], icon["glyph"]
    is_silver = (chrome == "silver")
    rim_grad = "silverGrad" if is_silver else "goldGrad"
    well_fill = "#2d323c" if is_silver else "#35261b"
    out_col = "#242830" if is_silver else "#2d1e12"

    parts = [
        '<?xml version="1.0" encoding="UTF-8"?>',
        '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 128 128" width="128" height="128">',
        f'  <title>Sculpted Gold — {icon["label"]}</title>',
        "  <defs>",
        '    <linearGradient id="goldGrad" x1="0" y1="0" x2="0" y2="1">',
        '      <stop offset="0%" stop-color="#fffbe0"/>',
        '      <stop offset="28%" stop-color="#ffde6b"/>',
        '      <stop offset="65%" stop-color="#e39e29"/>',
        '      <stop offset="100%" stop-color="#75400d"/>',
        "    </linearGradient>",
        '    <linearGradient id="silverGrad" x1="0" y1="0" x2="0" y2="1">',
        '      <stop offset="0%" stop-color="#ffffff"/>',
        '      <stop offset="30%" stop-color="#dfe5ee"/>',
        '      <stop offset="68%" stop-color="#9aa2af"/>',
        '      <stop offset="100%" stop-color="#454b55"/>',
        "    </linearGradient>",
        '    <linearGradient id="greenGrad" x1="0" y1="0" x2="0" y2="1">',
        '      <stop offset="0%" stop-color="#e0ffec"/>',
        '      <stop offset="45%" stop-color="#38e878"/>',
        '      <stop offset="100%" stop-color="#0b662b"/>',
        "    </linearGradient>",
        '    <linearGradient id="blueGrad" x1="0" y1="0" x2="0" y2="1">',
        '      <stop offset="0%" stop-color="#e0f4ff"/>',
        '      <stop offset="45%" stop-color="#38a6ff"/>',
        '      <stop offset="100%" stop-color="#0a4088"/>',
        "    </linearGradient>",
        '    <linearGradient id="crimsonGrad" x1="0" y1="0" x2="0" y2="1">',
        '      <stop offset="0%" stop-color="#c82030"/>',
        '      <stop offset="50%" stop-color="#8c0d19"/>',
        '      <stop offset="100%" stop-color="#48050b"/>',
        "    </linearGradient>",
        "  </defs>",
    ]

    if family == "fame":
        parts += [
            '  <path d="M33.5 19.5 H94.5 V113.5 L64 96 L33.5 113.5 Z" fill="url(#crimsonGrad)" stroke="#2a140c" stroke-width="5" stroke-linejoin="round"/>',
            '  <path d="M33.5 23 V113.5 L64 96 L94.5 113.5 V23" fill="none" stroke="url(#goldGrad)" stroke-width="4.6" stroke-linejoin="round"/>',
            '  <rect x="21.5" y="15.9" width="85" height="7.2" rx="3.6" fill="url(#goldGrad)" stroke="#2a140c" stroke-width="2.2"/>',
            '  <circle cx="21.5" cy="19.5" r="5.6" fill="url(#goldGrad)" stroke="#2a140c" stroke-width="2.2"/>',
            '  <circle cx="106.5" cy="19.5" r="5.6" fill="url(#goldGrad)" stroke="#2a140c" stroke-width="2.2"/>',
        ]
        spts = " ".join(f"{x:.1f},{y:.1f}" for x, y in star8_points(64, 59.8, 19.0, 13.8, 8.2))
        parts.append(f'  <polygon points="{spts}" fill="url(#goldGrad)" stroke="#2a140c" stroke-width="1.6" stroke-linejoin="round"/>')
        parts.append('  <circle cx="64" cy="59.8" r="8.0" fill="url(#goldGrad)" stroke="#4a2608" stroke-width="1.2"/>')
    else:
        if family == "quest":
            outer_d = "M 64 7.5 A 43.5 43.5 0 1 1 20.5 51 C 20.5 76 54 106 61 116.5 A 4 4 0 0 0 67 116.5 C 74 106 107.5 76 107.5 51 A 43.5 43.5 0 0 1 64 7.5 Z"
            well_d = "M 64 21.5 A 29 29 0 1 1 35 50.5 C 35 67 56 86 64 94.5 C 72 86 93 67 93 50.5 A 29 29 0 0 1 64 21.5 Z"
            gc = (64.0, 50.5)
        else:
            f_pts = []
            for i in range(24):
                a = -math.pi / 2 + i * math.pi / 12
                if i % 2 == 0:
                    d_top = min(i, 24 - i)
                    r = 55.5 - d_top * 0.75
                else:
                    r = 40.0
                f_pts.append(f"{64 + r * math.cos(a):.1f},{66 + r * math.sin(a):.1f}")
            outer_d = "M " + " L ".join(f_pts) + " Z"
            well_d = "M 64 37.5 A 28.5 28.5 0 1 0 64 94.5 A 28.5 28.5 0 1 0 64 37.5 Z"
            gc = (64.0, 66.0)

        parts += [
            f'  <path d="{outer_d}" fill="url(#{rim_grad})" stroke="{out_col}" stroke-width="5.2" stroke-linejoin="round"/>',
            f'  <path d="{well_d}" fill="{well_fill}" stroke="{out_col}" stroke-width="1.6"/>',
        ]
        tr = f'transform="translate({gc[0]-64:.1f} {gc[1]-64:.1f})"'
        if glyph == "exclaim":
            parts += [
                f'  <g fill="url(#goldGrad)" stroke="#21150c" stroke-width="1.8" {tr}>',
                '    <path d="M58.4 52.5 A5.6 5.6 0 0 1 69.6 52.5 L67.4 67.2 A3.4 3.4 0 0 1 60.6 67.2 Z"/>',
                '    <circle cx="64" cy="77.8" r="4.6"/>',
                "  </g>",
            ]
        elif glyph == "check":
            parts += [
                f'  <g fill="none" stroke-linecap="round" stroke-linejoin="round" {tr}>',
                '    <path d="M51.5 65.5 L61.2 75.2 L77.5 53.5" stroke="#0a2212" stroke-width="11.5"/>',
                '    <path d="M51.5 65.5 L61.2 75.2 L77.5 53.5" stroke="url(#greenGrad)" stroke-width="8.4"/>',
                "  </g>",
            ]
        elif glyph == "hourglass":
            parts += [
                f'  <g fill="url(#greenGrad)" stroke="#0a2212" stroke-width="1.8" stroke-linejoin="round" {tr}>',
                '    <rect x="51.8" y="47.2" width="24.4" height="4.8" rx="2.4"/>',
                '    <rect x="51.8" y="76.0" width="24.4" height="4.8" rx="2.4"/>',
                '    <polygon points="53.0,49.5 75.0,49.5 64.0,63.0"/>',
                '    <polygon points="53.0,78.5 75.0,78.5 64.0,65.0"/>',
                "  </g>",
            ]
        elif glyph == "cycle":
            parts += [
                f'  <g fill="none" stroke-linecap="round" {tr}>',
                '    <path d="M51.3 59.4 A13.5 13.5 0 0 1 77.1 60.7" stroke="#091a34" stroke-width="6.8"/>',
                '    <path d="M76.7 68.6 A13.5 13.5 0 0 1 50.9 67.3" stroke="#091a34" stroke-width="6.8"/>',
                '    <path d="M51.3 59.4 A13.5 13.5 0 0 1 77.1 60.7" stroke="url(#blueGrad)" stroke-width="4.2"/>',
                '    <path d="M76.7 68.6 A13.5 13.5 0 0 1 50.9 67.3" stroke="url(#blueGrad)" stroke-width="4.2"/>',
                '    <polygon points="79.5,66.2 82.0,58.5 73.8,60.5" fill="url(#blueGrad)" stroke="#091a34" stroke-width="1.4"/>',
                '    <polygon points="48.5,61.8 46.0,69.5 54.2,67.5" fill="url(#blueGrad)" stroke="#091a34" stroke-width="1.4"/>',
                "  </g>",
            ]
        elif glyph == "lock":
            parts += [
                f'  <g {tr}>',
                '    <path d="M56.2 59 V54.2 A7.8 7.8 0 0 1 71.8 54.2 V59" fill="none" stroke="#242830" stroke-width="6.2"/>',
                '    <path d="M56.2 59 V54.2 A7.8 7.8 0 0 1 71.8 54.2 V59" fill="none" stroke="url(#silverGrad)" stroke-width="3.2"/>',
                '    <rect x="52.5" y="59.2" width="23" height="19.6" rx="2.6" fill="url(#silverGrad)" stroke="#242830" stroke-width="1.8"/>',
                '    <circle cx="64" cy="67.8" r="2.8" fill="#12151c"/>',
                '    <rect x="62.4" y="67.8" width="3.2" height="5.8" rx="1.2" fill="#12151c"/>',
                "  </g>",
            ]
        elif glyph == "book":
            parts += [
                f'  <g stroke="#281a0e" stroke-width="1.6" stroke-linejoin="round" {tr}>',
                '    <polygon points="62.6,50.8 49.1,49.4 49.1,79.8 62.6,77.4" fill="#faeed8"/>',
                '    <polygon points="65.4,50.8 78.9,49.4 78.9,79.8 65.4,77.4" fill="#faeed8"/>',
                '    <polygon points="72.2,57.0 76.4,62.0 72.2,67.0 68.0,62.0" fill="url(#goldGrad)"/>',
                "  </g>",
            ]
    parts.append("</svg>")
    path.write_text("\n".join(parts) + "\n", encoding="utf-8")


def pack_atlas(images, pad):
    rows = OrderedDict()
    for key, im, lw, lh in images:
        rows.setdefault(im.size[1], []).append((key, im, lw, lh))
    width, height, layout = 0, pad, []
    for h, items in rows.items():
        x, y = pad, height
        for key, im, lw, lh in items:
            layout.append((key, x, y, im.size[0], im.size[1], lw, lh, im))
            x += im.size[0] + pad
        width = max(width, x)
        height += h + pad
    width += width % 2
    height += height % 2
    atlas = Image.new("RGBA", (width, height), (0, 0, 0, 0))
    frames = {}
    for key, x, y, w, h, lw, lh, im in layout:
        atlas.paste(im, (x, y), im)
        frames[key] = dict(
            x=x, y=y, w=w, h=h,
            u0=x / width, v0=y / height,
            u1=(x + w) / width, v1=(y + h) / height,
            logical_w=lw, logical_h=lh,
        )
    return crisp_alpha(atlas), frames


def font(path, px):
    return ImageFont.truetype(str(path), px)


def rounded_rect(draw, box, r, fill, outline=None, width=1):
    draw.rounded_rectangle(box, radius=r, fill=fill, outline=outline, width=width)


def paste_on(bg, im, xy):
    bg.paste(im, xy, im)


def build_compare_sheet(renders, ref_images, v1_images, v2_images):
    inter = font(FONT_DIR / "Inter-Regular.ttf", 14)
    inter_sm = font(FONT_DIR / "Inter-Regular.ttf", 12)
    inter_m = font(FONT_DIR / "Inter-SemiBold.ttf", 13)
    cinzel = font(FONT_DIR / "Cinzel-SemiBold.ttf", 24)
    cinzel_sm = font(FONT_DIR / "Cinzel-SemiBold.ttf", 15)

    NAVY = (16, 20, 36, 255)
    NAVY_PANEL = (22, 26, 48, 245)
    LIGHT = (236, 231, 220, 255)
    AMBER_T = (230, 180, 121, 255)
    IVORY_T = (243, 233, 216, 255)
    MUTED = (185, 173, 156, 255)
    DIM = (135, 128, 116, 255)

    label_w = 200
    cell = 148
    pad_x = 36
    W = pad_x * 2 + label_w + len(ICONS) * cell + 20
    panel_w = W - pad_x * 2
    row_h = 152
    panel_h = 38 + 4 * row_h + 22
    H = 112 + panel_h * 2 + 58

    canvas = Image.new("RGBA", (W, H), NAVY)
    d = ImageDraw.Draw(canvas, "RGBA")
    y = 26
    d.text((pad_x, y), "QUEST ICONS  ·  4-WAY COMPARISON (128 PX)", font=cinzel, fill=AMBER_T)
    y += 32
    d.text((pad_x, y), "Original (reference)  vs  Ours v1 (navy glass)  vs  Ours v2 (glossy gold)  vs  Ours v3 (sculpted gold).  v1-v3 are original procedural artwork.", font=inter, fill=MUTED)
    y += 38

    def draw_block(y0, bg, edge, title, fg_title, fg_sub, fg_v2):
        rounded_rect(d, (pad_x, y0, pad_x + panel_w, y0 + panel_h), 12, bg, edge, 1)
        d.text((pad_x + 16, y0 + 10), title, font=cinzel_sm, fill=fg_title)
        rows = [
            ("Original (reference)", ref_images, fg_sub),
            ("Ours v1 (navy glass)", v1_images, fg_sub),
            ("Ours v2 (glossy gold)", v2_images, fg_sub),
            ("Ours v3 (sculpted gold)", {k: renders[k][128] for k in renders}, fg_v2),
        ]
        for r_idx, (rlabel, rmap, rcol) in enumerate(rows):
            ry = y0 + 40 + r_idx * row_h
            d.text((pad_x + 16, ry + 64), rlabel, font=inter_m, fill=rcol, anchor="lm")
            for c_idx, icon in enumerate(ICONS):
                x = pad_x + label_w + c_idx * cell
                im = rmap.get(icon["name"])
                if im is not None:
                    paste_on(canvas, im, (x + (cell - 128) // 2, ry))
                if r_idx == 3:
                    d.text((x + cell // 2, ry + 133), icon["name"], font=inter_sm, fill=rcol, anchor="mt")
        return y0 + panel_h + 22

    y = draw_block(y, NAVY_PANEL, (230, 180, 121, 90), "ON DARK NAVY GLASS", AMBER_T, MUTED, IVORY_T)
    y = draw_block(y, LIGHT, (120, 100, 70, 90), "ON LIGHT BACKGROUND", (70, 52, 34, 255), (105, 94, 82, 255), (30, 24, 18, 255))
    d.text((pad_x, y), "Note: Original (reference) is Kxteel/ffxi-journal (visual reference only, excluded from ember_dock_wiring.zip).  v1 backed up in _ember_glass_v1/, v2 in _glossy_gold_v2/.", font=inter_sm, fill=DIM)
    return canvas.convert("RGB")


def build_preview(renders, ref_images, v1_images, v1_all, v2_images, v2_all):
    inter = font(FONT_DIR / "Inter-Regular.ttf", 13)
    inter_sm = font(FONT_DIR / "Inter-Regular.ttf", 11)
    inter_m = font(FONT_DIR / "Inter-Medium.ttf", 12)
    inter_s = font(FONT_DIR / "Inter-SemiBold.ttf", 12)
    cinzel = font(FONT_DIR / "Cinzel-SemiBold.ttf", 22)
    cinzel_sm = font(FONT_DIR / "Cinzel-SemiBold.ttf", 14)

    NAVY = (16, 20, 36, 255)
    NAVY_PANEL = (22, 26, 48, 240)
    LIGHT = (236, 231, 220, 255)
    AMBER_T = (230, 180, 121, 255)
    IVORY_T = (243, 233, 216, 255)
    MUTED = (185, 173, 156, 255)
    DIM = (130, 122, 110, 255)

    W, H = 1720, 3400
    canvas = Image.new("RGBA", (W, H), NAVY)
    d = ImageDraw.Draw(canvas, "RGBA")

    y = 28
    d.text((40, y), "FARPLANE UI  ·  QUEST ICONS v3 (SCULPTED GOLD)", font=cinzel, fill=AMBER_T)
    y += 30
    d.text((40, y), "Original procedural SDF artwork in the glossy FF14-style quest-marker family. 4-way comparison at matching sizes on dark and light backgrounds.", font=inter, fill=MUTED)
    y += 34

    label_w = 190
    cell = 146
    panel_w = W - 60

    def three_row_panel(y0, sz, row_h, bg, edge, title, fg_title, fg_sub, fg_v2):
        ph = 36 + 4 * row_h + 22
        panel = Image.new("RGBA", (panel_w, ph), (0, 0, 0, 0))
        pd = ImageDraw.Draw(panel, "RGBA")
        rounded_rect(pd, (0, 0, panel_w - 1, ph - 1), 12, bg, edge, 1)
        pd.text((16, 10), title, font=inter_s, fill=fg_title)
        canvas.paste(panel, (30, y0), panel)

        ref_map, v1_map, v2_map, v3_map = {}, {}, {}, {}
        for icon in ICONS:
            n = icon["name"]
            if sz == 128:
                ref_map[n] = ref_images.get(n)
                v1_map[n] = v1_images.get(n)
                v2_map[n] = v2_images.get(n)
                v3_map[n] = renders[n][128]
            else:
                rp = REF_DIR / f"{n}_{sz}.png"
                if rp.exists():
                    ref_map[n] = Image.open(rp).convert("RGBA")
                elif n in ref_images:
                    ref_map[n] = ref_images[n].resize((sz, sz), Image.Resampling.LANCZOS)
                v1_map[n] = v1_all.get((n, sz))
                v2_map[n] = v2_all.get((n, sz))
                v3_map[n] = renders[n][sz]

        rows = [
            ("Original (reference)", ref_map, fg_sub),
            ("Ours v1 (navy glass)", v1_map, fg_sub),
            ("Ours v2 (glossy gold)", v2_map, fg_sub),
            ("Ours v3 (sculpted gold)", v3_map, fg_v2),
        ]
        for r_idx, (rlabel, rmap, rcol) in enumerate(rows):
            ry = y0 + 36 + r_idx * row_h
            d.text((46, ry + row_h // 2), rlabel, font=inter_s, fill=rcol, anchor="lm")
            for c_idx, icon in enumerate(ICONS):
                x = 30 + label_w + c_idx * cell
                im = rmap.get(icon["name"])
                if im is not None:
                    paste_on(canvas, im, (x + (cell - im.size[0]) // 2, ry + (row_h - im.size[1]) // 2))
                if r_idx == 3:
                    d.text((x + cell // 2, ry + row_h + 2), icon["name"], font=inter_sm, fill=rcol, anchor="mt")
        return y0 + ph + 16

    for sec_title, sec_sub, sz, row_h in [
        ("4-WAY COMPARISON  ·  128 PX (NATIVE MARKERS)", "Native 128 px world / header markers across all 10 stems.", 128, 138),
        ("4-WAY COMPARISON  ·  24 PX (LIST / TRACKER SIZE)", "Matching 24 px list/tracker size. v3 uses a simplified lighting pass (rim gradient + one specular dot).", 24, 38),
        ("4-WAY COMPARISON  ·  16 PX (COMPACT ROW SIZE)", "Matching 16 px compact row size. v3 uses hand-tuned weights and simplified lighting for legibility.", 16, 30),
    ]:
        d.text((40, y), sec_title, font=cinzel_sm, fill=AMBER_T)
        y += 20
        d.text((40, y), sec_sub, font=inter_sm, fill=DIM)
        y += 20
        y = three_row_panel(y, sz, row_h, NAVY_PANEL, (230, 180, 121, 85), f"On dark navy glass ({sz} px)", AMBER_T, MUTED, IVORY_T)
        y = three_row_panel(y, sz, row_h, LIGHT, (120, 100, 70, 85), f"On light background ({sz} px)", (70, 52, 34, 255), (105, 94, 82, 255), (30, 24, 18, 255))
        y += 8

    d.text((40, y), "RETINA (@2X) & PIXEL QA (v3)", font=cinzel_sm, fill=AMBER_T)
    y += 20
    d.text((40, y), "24@2x (48 px) and 16@2x (32 px) alongside 16 px (x6) and 24 px (x4) zoomed pixel-grid QA (red crosshairs = canvas center).", font=inter_sm, fill=DIM)
    y += 20

    qa_cell_w, qa_cell_h = 330, 175
    for i, icon in enumerate(ICONS):
        col, row = i % 5, i // 5
        x = 40 + col * qa_cell_w
        yy = y + row * qa_cell_h
        paste_on(canvas, renders[icon["name"]][48], (x + 12, yy + 6))
        paste_on(canvas, renders[icon["name"]][32], (x + 20, yy + 68))
        d.text((x + 36, yy + 55), "24@2x", font=inter_sm, fill=DIM, anchor="mt")
        d.text((x + 36, yy + 104), "16@2x", font=inter_sm, fill=DIM, anchor="mt")

        z16 = renders[icon["name"]][16].resize((16 * 6, 16 * 6), Image.Resampling.NEAREST)
        z24 = renders[icon["name"]][24].resize((24 * 4, 24 * 4), Image.Resampling.NEAREST)
        zx16, zy = x + 92, yy + 8
        d.rectangle((zx16, zy, zx16 + 96, zy + 96), fill=(12, 16, 28, 255), outline=(230, 180, 121, 60))
        paste_on(canvas, z16, (zx16, zy))
        d.line((zx16, zy + 48, zx16 + 96, zy + 48), fill=(255, 80, 80, 90), width=1)
        d.line((zx16 + 48, zy, zx16 + 48, zy + 96), fill=(255, 80, 80, 90), width=1)
        d.text((zx16 + 48, zy + 100), "16 x6", font=inter_sm, fill=DIM, anchor="mt")

        zx24 = x + 198
        d.rectangle((zx24, zy, zx24 + 96, zy + 96), fill=(12, 16, 28, 255), outline=(230, 180, 121, 60))
        paste_on(canvas, z24, (zx24, zy))
        d.line((zx24, zy + 48, zx24 + 96, zy + 48), fill=(255, 80, 80, 90), width=1)
        d.line((zx24 + 48, zy, zx24 + 48, zy + 96), fill=(255, 80, 80, 90), width=1)
        d.text((zx24 + 48, zy + 100), "24 x4", font=inter_sm, fill=DIM, anchor="mt")
        d.text((x + 150, yy + 132), icon["name"], font=inter_m, fill=IVORY_T, anchor="mt")

    y += 2 * qa_cell_h + 16
    return canvas.crop((0, 0, W, min(H, y + 12))).convert("RGB")


def build_zoom_sheet(renders):
    """4x zoom of 'available': reference vs v2 vs v3, to show rim shading."""
    inter = font(FONT_DIR / "Inter-Regular.ttf", 15)
    inter_m = font(FONT_DIR / "Inter-SemiBold.ttf", 17)
    cinzel = font(FONT_DIR / "Cinzel-SemiBold.ttf", 24)
    NAVY, LIGHT = (16, 20, 36, 255), (236, 231, 220, 255)
    AMBER_T, MUTED = (230, 180, 121, 255), (185, 173, 156, 255)
    Z = 512
    pad = 36
    cols = [
        ("Original (reference)", REF_DIR / "available.png"),
        ("Ours v2 (glossy gold)", V2_DIR / "available@2x.png"),
        ("Ours v3 (sculpted gold)", None),
    ]
    W = pad * 2 + 3 * Z + 2 * 24
    H = 96 + 2 * (Z + 40) + 40
    canvas = Image.new("RGBA", (W, H), NAVY)
    d = ImageDraw.Draw(canvas, "RGBA")
    d.text((pad, 24), "AVAILABLE  ·  4x ZOOM  ·  RIM SHADING", font=cinzel, fill=AMBER_T)
    d.text((pad, 58), "128 px marker shown at 4x (512 px) from its 256 px @2x master, LANCZOS. Top: dark background. Bottom: light background.", font=inter, fill=MUTED)
    for c_idx, (label, src) in enumerate(cols):
        if src is None:
            im = renders["available"][256]
        elif src.exists():
            im = Image.open(src).convert("RGBA")
        else:
            continue
        im = im.resize((Z, Z), Image.Resampling.LANCZOS)
        x = pad + c_idx * (Z + 24)
        for r_idx, bg in enumerate((NAVY, LIGHT)):
            y = 96 + r_idx * (Z + 40)
            tile = Image.new("RGBA", (Z, Z), (22, 26, 48, 255) if r_idx == 0 else bg)
            tile.paste(im, (0, 0), im)
            canvas.paste(tile, (x, y))
            d.rectangle((x, y, x + Z - 1, y + Z - 1), outline=(230, 180, 121, 70))
            d.text((x + Z // 2, y + Z + 8), label, font=inter_m, fill=(243, 233, 216, 255), anchor="mt")
    return canvas.convert("RGB")


def main():
    SVG_DIR.mkdir(parents=True, exist_ok=True)
    stems = [i["name"] for i in ICONS]
    for pth in HERE.iterdir():
        if pth.is_file() and pth.suffix.lower() == ".png":
            if pth.name.startswith(tuple(stems)) or pth.name.startswith("quests_atlas") or pth.name in ("quests_preview.png", "quests_compare_v1_v2.png", "quests_zoom_available.png"):
                pth.unlink()

    renders, reports = {}, []
    for icon in ICONS:
        name = icon["name"]
        print(f"render {name} ...")
        write_svg(icon, SVG_DIR / f"{name}.svg")

        m128, sym = render_master(icon, 128, chunky=False)
        im128, im256 = downsample(m128, 128, 128, sym_h=sym)
        im128.save(HERE / f"{name}.png")
        im256.save(HERE / f"{name}@2x.png")
        reports += [com_report(f"{name}.png", im128), com_report(f"{name}@2x.png", im256)]

        m24, sym24 = render_master(icon, 24, chunky=True)
        im24, im48 = downsample(m24, 24, 24, sym_h=sym24)
        im24.save(HERE / f"{name}_24.png")
        im48.save(HERE / f"{name}_24@2x.png")
        reports += [com_report(f"{name}_24.png", im24), com_report(f"{name}_24@2x.png", im48)]

        m16, sym16 = render_master(icon, 16, chunky=True)
        im16, im32 = downsample(m16, 16, 16, sym_h=sym16)
        im16.save(HERE / f"{name}_16.png")
        im32.save(HERE / f"{name}_16@2x.png")
        reports += [com_report(f"{name}_16.png", im16), com_report(f"{name}_16@2x.png", im32)]

        renders[name] = {16: im16, 32: im32, 24: im24, 48: im48, 128: im128, 256: im256}

    def collect(scale_key, size_logical):
        items = []
        for icon in ICONS:
            name = icon["name"]
            if size_logical == 128:
                key, im = name, renders[name][128 if scale_key == 1 else 256]
            else:
                key = f"{name}_{size_logical}"
                im = renders[name][size_logical if scale_key == 1 else size_logical * 2]
            items.append((key, im, size_logical, size_logical))
        return items

    items_1x = collect(1, 16) + collect(1, 24) + collect(1, 128)
    items_2x = collect(2, 16) + collect(2, 24) + collect(2, 128)
    atlas1, frames1 = pack_atlas(items_1x, pad=2)
    atlas2, frames2 = pack_atlas(items_2x, pad=4)
    atlas1.save(HERE / "quests_atlas.png")
    atlas2.save(HERE / "quests_atlas@2x.png")

    meta = {
        "atlas": "quests_atlas.png",
        "atlas_2x": "quests_atlas@2x.png",
        "padding_1x": 2,
        "padding_2x": 4,
        "pick_2x_at_scale": 1.5,
        "note": (
            "Rectangles in `frames` are @1x pixel coords into quests_atlas.png. "
            "For the @2x atlas use frames_2x (pixel coords are not necessarily a strict "
            "double of the 1x packing — read the JSON). UVs are normalised to that atlas. "
            "Keys: `{name}` is the native 128x128 world-marker; `{name}_16` and `{name}_24` "
            "are the list sizes. Draw at the logical 1x size; when UI scale >= 1.5 bind the "
            "@2x texture (or atlas_2x) and keep the destination size in logical pixels. "
            "Load through TextureCache::File. Path VERIFY."
        ),
        "icons": [
            dict(name=i["name"], family=i["family"], label=i["label"],
                 role=i["role"], glyph=i["glyph"], chrome=i["chrome"])
            for i in ICONS
        ],
        "frames": frames1,
        "frames_2x": frames2,
    }
    (HERE / "quests_atlas.json").write_text(json.dumps(meta, indent=2) + "\n", encoding="utf-8")

    ref_images, v1_images, v1_all = {}, {}, {}
    for icon in ICONS:
        n = icon["name"]
        rp = REF_DIR / f"{n}.png"
        if rp.exists():
            im = Image.open(rp).convert("RGBA")
            if im.size != (128, 128):
                im = im.resize((128, 128), Image.Resampling.LANCZOS)
            ref_images[n] = im
        vp = V1_DIR / f"{n}.png"
        if vp.exists():
            v1_images[n] = Image.open(vp).convert("RGBA")
        for sz, suf in ((16, "_16"), (32, "_16@2x"), (24, "_24"), (48, "_24@2x"), (128, "")):
            vp2 = V1_DIR / f"{n}{suf}.png"
            if vp2.exists():
                v1_all[(n, sz)] = Image.open(vp2).convert("RGBA")

    v2_images, v2_all = {}, {}
    for icon in ICONS:
        n = icon["name"]
        if (V2_DIR / f"{n}.png").exists():
            v2_images[n] = Image.open(V2_DIR / f"{n}.png").convert("RGBA")
        for sz, suf in ((16, "_16"), (32, "_16@2x"), (24, "_24"), (48, "_24@2x"), (128, "")):
            q = V2_DIR / f"{n}{suf}.png"
            if q.exists():
                v2_all[(n, sz)] = Image.open(q).convert("RGBA")
    comp = build_compare_sheet(renders, ref_images, v1_images, v2_images)
    comp.save(COMPARE)
    preview = build_preview(renders, ref_images, v1_images, v1_all, v2_images, v2_all)
    zoom = build_zoom_sheet(renders)
    zoom.save(ZOOM)
    print(f"wrote {ZOOM} ({zoom.size[0]}x{zoom.size[1]})")
    preview.save(PREVIEW, quality=95)
    print(f"wrote {COMPARE} ({comp.size[0]}x{comp.size[1]})")
    print(f"wrote {PREVIEW} ({preview.size[0]}x{preview.size[1]})")
    print(f"atlas 1x {atlas1.size}  2x {atlas2.size}")
    print("\n".join(reports))


if __name__ == "__main__":
    main()
