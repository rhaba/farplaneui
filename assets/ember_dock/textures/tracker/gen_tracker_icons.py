#!/usr/bin/env python3
"""Ember Glass — Tracker (gathering / fishing) baked icons & atlas.

Generates mathematically centered, supersampled (8x SDF) icons for the
FarplaneUI Ember Glass Tracker (/fpui tracker) so ImGui places baked bitmaps
on whole pixels via InvisibleButton + AddImage rather than off-center font
or DrawList glyphs.

Outputs in textures/tracker/:
  16px & 24px (+ @2x = 32px & 48px) for:
    gear, bell, speaker, vibrate, eye,
    rod, bait, pickaxe, sickle, hatchet, gysahl, excavate,
    hook_small, hook_big, hook_item, hook_monster,
    warn_break, catch_fish, catch_ore
  4-state UI controls (+ @2x):
    gear_btn_{normal,hover,pressed,disabled}  (22x22)
    check_on_{normal,hover,pressed,disabled}  (18x18)
    check_off_{normal,hover,pressed,disabled} (18x18)
  Atlases & preview:
    tracker_atlas.png, tracker_atlas@2x.png, tracker_atlas.json
    tracker_icons_preview.png
"""
from __future__ import annotations

import json
import math
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent  # ember_dock/
FONT_DIR = ROOT / "fonts"

SS = 8  # master supersampling relative to @1x (4x the @2x target)


def C(h: str, a: int = 255):
    h = h.lstrip("#")
    return (int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16), int(a))


# Ember Glass palette
TRACK = C("0a0c18", 230)
NAVY_GLASS = C("181d34", 240)
NAVY_DARK = C("0c0f1e", 245)
AMBER = C("e6b479")
GOLD = C("f2c45a")
EMBER = C("cf733e")
EMBER_LOW = C("ac4519")
IVORY = C("f3e9d8")
MUTED = C("b9ad9c")
DIM = C("9a8f80")
CYAN = C("78cbe0")
CYAN_SOFT = C("9de0f0")
GREEN = C("6fd98c")
GREEN_DARK = C("3a8d54")
CORAL = C("e05848")
CORAL_BRIGHT = C("f47c6a")
WOOD = C("a87449")
WOOD_DARK = C("6e4728")
STEEL = C("cbd4e4")
STEEL_DIM = C("7f8ca3")
SHEEN = C("fff0dc", 70)

STATES = ("normal", "hover", "pressed", "disabled")

STATE = {
    "normal": dict(
        fill=TRACK,
        edge=C("e6b479", 150),
        icon=AMBER,
        sheen=C("fff0dc", 36),
        inset=0.0,
    ),
    "hover": dict(
        fill=C("1a2038", 240),
        edge=C("f2c45a", 220),
        icon=C("fff3e0"),
        sheen=C("fff0dc", 80),
        inset=0.0,
    ),
    "pressed": dict(
        fill=C("070810", 245),
        edge=C("cf733e", 200),
        icon=AMBER,
        sheen=C("fff0dc", 0),
        inset=1.0,
    ),
    "disabled": dict(
        fill=C("0a0c18", 130),
        edge=C("e6b479", 50),
        icon=C("9a8f80", 120),
        sheen=C("fff0dc", 0),
        inset=0.0,
    ),
}


# ---------------------------------------------------------------------------
# Supersampled SDF Canvas
# ---------------------------------------------------------------------------
class Canvas:
    def __init__(self, w: float, h: float, scale: int):
        self.w = float(w)
        self.h = float(h)
        self.scale = int(scale)
        self.W = int(round(w * scale))
        self.H = int(round(h * scale))
        self.px = np.zeros((self.H, self.W, 4), dtype=np.float32)
        ys = (np.arange(self.H, dtype=np.float32) + 0.5) / scale
        xs = (np.arange(self.W, dtype=np.float32) + 0.5) / scale
        self.xx, self.yy = np.meshgrid(xs, ys)

    def cover(self, sdf: np.ndarray) -> np.ndarray:
        return np.clip(0.5 - sdf * self.scale, 0.0, 1.0)

    def over(self, color, cov: np.ndarray) -> None:
        sr, sg, sb, sa = (float(c) for c in color)
        src_a = (sa / 255.0) * cov.astype(np.float32)
        dst = self.px
        da = dst[:, :, 3] / 255.0
        out_a = src_a + da * (1.0 - src_a)
        with np.errstate(divide="ignore", invalid="ignore"):
            for i, s in enumerate((sr, sg, sb)):
                num = s * src_a + dst[:, :, i] * da * (1.0 - src_a)
                out = np.divide(num, out_a, out=np.zeros_like(num), where=out_a > 1e-8)
                dst[:, :, i] = out
        dst[:, :, 3] = out_a * 255.0

    def erase(self, cov: np.ndarray) -> None:
        self.px[:, :, 3] *= (1.0 - np.clip(cov, 0.0, 1.0))

    def fill_sdf(self, sdf, color) -> None:
        self.over(color, self.cover(sdf))

    def stroke_sdf(self, shape_sdf, half_w, color) -> None:
        self.fill_sdf(np.abs(shape_sdf) - half_w, color)

    def circle_sdf(self, cx, cy, r):
        return np.sqrt((self.xx - cx) ** 2 + (self.yy - cy) ** 2) - r

    def ellipse_sdf(self, cx, cy, rx, ry, angle_rad=0.0):
        dx = self.xx - cx
        dy = self.yy - cy
        if angle_rad != 0.0:
            ca, sa = math.cos(-angle_rad), math.sin(-angle_rad)
            dx, dy = dx * ca - dy * sa, dx * sa + dy * ca
        # Approximate SDF good enough for clean AA at 8x
        nx = dx / max(rx, 1e-6)
        ny = dy / max(ry, 1e-6)
        d = np.sqrt(nx * nx + ny * ny)
        grad = np.sqrt((nx / max(rx, 1e-6)) ** 2 + (ny / max(ry, 1e-6)) ** 2)
        return np.where(grad > 1e-6, (d - 1.0) * d / grad, -min(rx, ry))

    def capsule_sdf(self, x0, y0, x1, y1, r):
        vx, vy = x1 - x0, y1 - y0
        l2 = vx * vx + vy * vy
        if l2 < 1e-12:
            return np.sqrt((self.xx - x0) ** 2 + (self.yy - y0) ** 2) - r
        t = np.clip(((self.xx - x0) * vx + (self.yy - y0) * vy) / l2, 0.0, 1.0)
        px = x0 + t * vx
        py = y0 + t * vy
        return np.sqrt((self.xx - px) ** 2 + (self.yy - py) ** 2) - r

    def rrect_sdf(self, cx, cy, hw, hh, r):
        qx = np.abs(self.xx - cx) - (hw - r)
        qy = np.abs(self.yy - cy) - (hh - r)
        ax = np.maximum(qx, 0.0)
        ay = np.maximum(qy, 0.0)
        return np.sqrt(ax * ax + ay * ay) + np.minimum(np.maximum(qx, qy), 0.0) - r

    def poly_sdf(self, pts):
        n = len(pts)
        d2 = np.full_like(self.xx, 1e12)
        sign = np.ones_like(self.xx)
        for i in range(n):
            ax, ay = pts[i]
            bx, by = pts[(i + 1) % n]
            ex, ey = bx - ax, by - ay
            wx, wy = self.xx - ax, self.yy - ay
            l2 = ex * ex + ey * ey
            t = np.clip((wx * ex + wy * ey) / max(l2, 1e-12), 0.0, 1.0)
            px, py = wx - ex * t, wy - ey * t
            d2 = np.minimum(d2, px * px + py * py)
            c1 = self.yy >= ay
            c2 = self.yy < by
            c3 = ex * wy > ey * wx
            cross = (c1 & (~c2) & c3) | ((~c1) & c2 & (~c3))
            # standard even-odd crossing
            cond = ((ay > self.yy) != (by > self.yy)) & (
                self.xx < (bx - ax) * (self.yy - ay) / ((by - ay) if abs(by - ay) > 1e-9 else 1e-9) + ax
            )
            sign = np.where(cond, -sign, sign)
        return sign * np.sqrt(d2)

    def fill_circle(self, cx, cy, r, color):
        self.fill_sdf(self.circle_sdf(cx, cy, r), color)

    def stroke_circle(self, cx, cy, r, width, color):
        self.stroke_sdf(self.circle_sdf(cx, cy, r), width * 0.5, color)

    def capsule(self, x0, y0, x1, y1, width, color):
        self.fill_sdf(self.capsule_sdf(x0, y0, x1, y1, width * 0.5), color)

    def rrect(self, cx, cy, hw, hh, r, color):
        self.fill_sdf(self.rrect_sdf(cx, cy, hw, hh, r), color)

    def stroke_rrect(self, cx, cy, hw, hh, r, width, color):
        self.stroke_sdf(self.rrect_sdf(cx, cy, hw, hh, r), width * 0.5, color)

    def ring_arc(self, cx, cy, r, a0, a1, width, color):
        """Stroke arc from a0 to a1 (CW+ in y-down)."""
        ang = np.arctan2(self.yy - cy, self.xx - cx)
        two = 2 * math.pi
        delta = (a1 - a0) % two
        mask = ((ang - a0) % two) <= (delta + 1e-6)
        sdf = np.abs(np.sqrt((self.xx - cx) ** 2 + (self.yy - cy) ** 2) - r) - width * 0.5
        cov = self.cover(sdf) * mask.astype(np.float32)
        e0x, e0y = cx + r * math.cos(a0), cy + r * math.sin(a0)
        e1x, e1y = cx + r * math.cos(a1), cy + r * math.sin(a1)
        cap = np.minimum(
            self.circle_sdf(e0x, e0y, width * 0.5),
            self.circle_sdf(e1x, e1y, width * 0.5),
        )
        cov = np.maximum(cov, self.cover(cap))
        self.over(color, cov)

    def to_image(self) -> Image.Image:
        return Image.fromarray(np.clip(np.rint(self.px), 0, 255).astype(np.uint8), "RGBA")


def crisp_alpha(im: Image.Image, lo=6, hi=249) -> Image.Image:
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


def downsample_pair(cv: Canvas, logical: int):
    master = cv.to_image()
    im2x = crisp_alpha(master.resize((logical * 2, logical * 2), Image.LANCZOS))
    im1x = crisp_alpha(im2x.resize((logical, logical), Image.LANCZOS))
    return im1x, im2x


# ---------------------------------------------------------------------------
# Icon drawing functions (written in normalized 24x24 coordinates)
# ---------------------------------------------------------------------------
def _u(cv: Canvas, v: float) -> float:
    return v * (cv.w / 24.0)


def draw_gear_glyph(cv: Canvas, cx, cy, scale_r, color, hole_erase=True):
    """8-tooth gear centered at (cx, cy)."""
    r_outer = 9.0 * scale_r
    r_inner = 6.3 * scale_r
    r_hole = 2.7 * scale_r
    pts = []
    teeth = 8
    for i in range(teeth):
        a = i * (2 * math.pi / teeth)
        da_in = 0.21
        da_out = 0.14
        pts.append((cx + r_inner * math.cos(a - da_in), cy + r_inner * math.sin(a - da_in)))
        pts.append((cx + r_outer * math.cos(a - da_out), cy + r_outer * math.sin(a - da_out)))
        pts.append((cx + r_outer * math.cos(a + da_out), cy + r_outer * math.sin(a + da_out)))
        pts.append((cx + r_inner * math.cos(a + da_in), cy + r_inner * math.sin(a + da_in)))
    sdf = cv.poly_sdf(pts)
    if hole_erase:
        sdf = np.maximum(sdf, -cv.circle_sdf(cx, cy, r_hole))
    cv.fill_sdf(sdf, color)


def icon_gear(cv: Canvas, wm: float):
    s = cv.w / 24.0
    draw_gear_glyph(cv, 12.0 * s, 12.0 * s, s * 1.0, AMBER)
    cv.stroke_circle(12.0 * s, 12.0 * s, 4.3 * s, 1.0 * s * wm, IVORY[:3] + (90,))


def icon_bell(cv: Canvas, wm: float):
    s = cv.w / 24.0
    # Top finial
    cv.fill_circle(12.0 * s, 4.1 * s, 1.5 * s * wm, AMBER)
    # Bell dome + flared skirt
    pts = [
        (12.0 * s, 5.2 * s),
        (15.6 * s, 6.2 * s),
        (17.5 * s, 10.5 * s),
        (18.2 * s, 15.0 * s),
        (20.0 * s, 17.2 * s),
        (4.0 * s, 17.2 * s),
        (5.8 * s, 15.0 * s),
        (6.5 * s, 10.5 * s),
        (8.4 * s, 6.2 * s),
    ]
    dome = cv.poly_sdf(pts)
    cv.fill_sdf(dome, AMBER)
    # Highlight crescent inside left dome
    cv.capsule(8.8 * s, 8.8 * s, 8.0 * s, 13.8 * s, 1.4 * s * wm, IVORY[:3] + (140,))
    # Rim bar
    cv.capsule(4.5 * s, 17.2 * s, 19.5 * s, 17.2 * s, 1.9 * s * wm, GOLD)
    # Clapper
    cv.fill_circle(12.0 * s, 19.8 * s, 2.0 * s * wm, EMBER)


def icon_speaker(cv: Canvas, wm: float):
    s = cv.w / 24.0
    # Speaker body
    body = cv.poly_sdf([
        (3.8 * s, 9.2 * s),
        (7.8 * s, 9.2 * s),
        (12.8 * s, 5.2 * s),
        (12.8 * s, 18.8 * s),
        (7.8 * s, 14.8 * s),
        (3.8 * s, 14.8 * s),
    ])
    cv.fill_sdf(body, AMBER)
    cv.capsule(4.6 * s, 10.2 * s, 4.6 * s, 13.8 * s, 1.2 * s * wm, IVORY[:3] + (100,))
    # Two sound waves
    cv.ring_arc(12.8 * s, 12.0 * s, 4.2 * s, math.radians(-42), math.radians(42), 1.8 * s * wm, CYAN)
    cv.ring_arc(12.8 * s, 12.0 * s, 7.6 * s, math.radians(-46), math.radians(46), 1.8 * s * wm, CYAN_SOFT)


def icon_vibrate(cv: Canvas, wm: float):
    s = cv.w / 24.0
    # Central handheld / controller body (tilted rectangle or upright device)
    cv.rrect(12.0 * s, 12.0 * s, 4.6 * s, 6.8 * s, 2.0 * s, NAVY_GLASS)
    cv.stroke_rrect(12.0 * s, 12.0 * s, 4.6 * s, 6.8 * s, 2.0 * s, 1.6 * s * wm, AMBER)
    # Inner screen / pad indicator
    cv.rrect(12.0 * s, 10.6 * s, 2.6 * s, 2.8 * s, 0.8 * s, EMBER)
    cv.fill_circle(12.0 * s, 16.0 * s, 0.9 * s * wm, IVORY)
    # Left & right vibration arcs
    for sign in (-1, 1):
        a0 = math.radians(140) if sign < 0 else math.radians(-40)
        a1 = math.radians(220) if sign < 0 else math.radians(40)
        cv.ring_arc(12.0 * s + sign * 4.4 * s, 12.0 * s, 3.6 * s, a0, a1, 1.6 * s * wm, GOLD)
        cv.ring_arc(12.0 * s + sign * 4.4 * s, 12.0 * s, 6.1 * s, a0, a1, 1.5 * s * wm, AMBER[:3] + (190,))


def icon_eye(cv: Canvas, wm: float):
    s = cv.w / 24.0
    # Almond eye shape via intersection of two offset circles
    r = 12.5 * s
    dy = 7.6 * s
    c_top = cv.circle_sdf(12.0 * s, 12.0 * s + dy, r)
    c_bot = cv.circle_sdf(12.0 * s, 12.0 * s - dy, r)
    almond = np.maximum(c_top, c_bot)
    cv.fill_sdf(almond, NAVY_GLASS)
    cv.stroke_sdf(almond, 0.9 * s * wm, AMBER)
    # Iris & pupil
    cv.fill_circle(12.0 * s, 12.0 * s, 3.8 * s * wm, CYAN)
    cv.fill_circle(12.0 * s, 12.0 * s, 1.8 * s * wm, NAVY_DARK)
    cv.fill_circle(10.9 * s, 10.9 * s, 0.9 * s * wm, IVORY)


def icon_rod(cv: Canvas, wm: float):
    s = cv.w / 24.0
    # Curved fishing rod from bottom-left (4.5, 19.5) up-right to (18.5, 5.0)
    # Handle grip
    cv.capsule(4.5 * s, 19.5 * s, 7.8 * s, 16.2 * s, 2.8 * s * wm, WOOD)
    cv.capsule(4.5 * s, 19.5 * s, 6.2 * s, 17.8 * s, 3.1 * s * wm, EMBER_LOW)
    # Reel circle
    cv.fill_circle(8.4 * s, 16.6 * s, 2.3 * s * wm, AMBER)
    cv.fill_circle(8.4 * s, 16.6 * s, 1.0 * s * wm, NAVY_DARK)
    # Rod shaft (slight bow)
    cv.capsule(7.6 * s, 16.4 * s, 13.5 * s, 9.6 * s, 1.8 * s * wm, AMBER)
    cv.capsule(13.5 * s, 9.6 * s, 18.6 * s, 5.2 * s, 1.2 * s * wm, GOLD)
    # Hanging line + bobber/hook
    cv.capsule(18.6 * s, 5.2 * s, 18.6 * s, 15.6 * s, 1.0 * s * wm, CYAN_SOFT)
    cv.fill_circle(18.6 * s, 15.8 * s, 1.8 * s * wm, CORAL_BRIGHT)
    cv.fill_circle(18.6 * s, 16.8 * s, 1.3 * s * wm, IVORY)


def icon_bait(cv: Canvas, wm: float):
    s = cv.w / 24.0
    # Curved minnow lure / bait body tilted diagonally
    body = cv.ellipse_sdf(11.0 * s, 11.2 * s, 6.4 * s, 3.4 * s, angle_rad=math.radians(-30))
    cv.fill_sdf(body, CYAN)
    # Belly highlight
    belly = cv.ellipse_sdf(11.6 * s, 12.0 * s, 4.6 * s, 1.5 * s, angle_rad=math.radians(-30))
    cv.fill_sdf(belly, IVORY[:3] + (170,))
    # Tail fin
    tail = cv.poly_sdf([
        (5.5 * s, 14.3 * s),
        (2.8 * s, 13.2 * s),
        (3.8 * s, 17.5 * s),
        (5.2 * s, 16.2 * s),
    ])
    cv.fill_sdf(tail, AMBER)
    # Eye on lure
    cv.fill_circle(14.5 * s, 9.3 * s, 1.0 * s * wm, NAVY_DARK)
    # Treble / J-hook hanging from bottom-right
    cv.ring_arc(16.6 * s, 16.0 * s, 3.0 * s, math.radians(-10), math.radians(170), 1.45 * s * wm, GOLD)
    cv.capsule(13.6 * s, 13.2 * s, 13.6 * s, 16.0 * s, 1.35 * s * wm, GOLD)


def icon_pickaxe(cv: Canvas, wm: float):
    s = cv.w / 24.0
    # Diagonal handle bottom-left to top-right
    cv.capsule(5.0 * s, 19.0 * s, 17.6 * s, 6.4 * s, 2.5 * s * wm, WOOD)
    cv.capsule(5.0 * s, 19.0 * s, 9.5 * s, 14.5 * s, 2.7 * s * wm, WOOD_DARK)
    # Curved steel/amber pickaxe head arcing across top-right
    head_pts = [
        (7.4 * s, 5.5 * s),
        (12.2 * s, 4.4 * s),
        (17.5 * s, 6.8 * s),
        (19.8 * s, 12.0 * s),
        (18.6 * s, 16.4 * s),
        (16.6 * s, 11.4 * s),
        (14.5 * s, 8.6 * s),
        (11.0 * s, 7.2 * s),
    ]
    cv.fill_sdf(cv.poly_sdf(head_pts), STEEL)
    # Amber collar & edge sheen
    cv.fill_circle(15.6 * s, 8.4 * s, 2.1 * s * wm, AMBER)
    cv.capsule(11.6 * s, 5.4 * s, 17.0 * s, 7.8 * s, 1.1 * s * wm, IVORY[:3] + (160,))


def icon_sickle(cv: Canvas, wm: float):
    s = cv.w / 24.0
    # Wooden handle at bottom-left
    cv.capsule(5.0 * s, 19.2 * s, 9.4 * s, 14.8 * s, 2.7 * s * wm, WOOD)
    cv.capsule(8.6 * s, 15.6 * s, 10.6 * s, 13.6 * s, 2.5 * s * wm, AMBER)
    # Crescent blade: outer circle minus inner offset circle
    c_out = cv.circle_sdf(12.5 * s, 10.0 * s, 7.4 * s)
    c_in = cv.circle_sdf(10.0 * s, 11.4 * s, 5.6 * s)
    # Clip bottom-left half so it's a clean C-crescent
    blade = np.maximum(c_out, -c_in)
    # Keep upper/right part where xx > 7.5*s or yy < 13.5*s
    clip_mask = (cv.xx > 8.0 * s) | (cv.yy < 13.0 * s)
    cov = cv.cover(blade) * clip_mask.astype(np.float32)
    cv.over(STEEL, cov)
    # Sharp outer edge highlight
    edge_cov = cv.cover(np.abs(c_out) - 0.55 * s * wm) * clip_mask.astype(np.float32) * (cv.yy < 15.0 * s)
    cv.over(IVORY[:3] + (180,), edge_cov)


def icon_hatchet(cv: Canvas, wm: float):
    s = cv.w / 24.0
    # Diagonal handle
    cv.capsule(5.2 * s, 19.0 * s, 16.5 * s, 7.7 * s, 2.6 * s * wm, WOOD)
    # Axe head (wedge + curved bit facing down-right/top-left)
    blade = cv.poly_sdf([
        (11.8 * s, 5.0 * s),
        (17.8 * s, 4.2 * s),
        (19.6 * s, 9.2 * s),
        (16.0 * s, 12.2 * s),
        (13.2 * s, 9.8 * s),
    ])
    cv.fill_sdf(blade, STEEL)
    # Sharp bit edge in amber/ivory
    cv.capsule(17.7 * s, 4.5 * s, 19.3 * s, 9.0 * s, 1.4 * s * wm, AMBER)
    cv.fill_circle(14.0 * s, 10.2 * s, 1.6 * s * wm, WOOD_DARK)


def icon_gysahl(cv: Canvas, wm: float):
    s = cv.w / 24.0
    # Chocobo Digging: iconic Gysahl Greens (leafy green top + plump amber-orange root)
    # Three leafy plumes at top-right
    for ang, lx, ly in [(-55, 13.8, 7.2), (-25, 16.2, 8.2), (-85, 11.4, 7.8)]:
        leaf = cv.ellipse_sdf(lx * s, ly * s, 3.6 * s, 1.45 * s, angle_rad=math.radians(ang))
        cv.fill_sdf(leaf, GREEN)
    # Plump tapered carrot/gysahl root tilted bottom-left
    root = cv.poly_sdf([
        (13.6 * s, 8.2 * s),
        (16.0 * s, 10.6 * s),
        (11.4 * s, 16.2 * s),
        (5.0 * s, 19.2 * s),
        (8.0 * s, 12.8 * s),
    ])
    cv.fill_sdf(root, EMBER)
    # Warm gold bands on root
    cv.capsule(9.4 * s, 12.8 * s, 11.2 * s, 14.6 * s, 1.2 * s * wm, GOLD)
    cv.capsule(11.4 * s, 10.6 * s, 13.4 * s, 12.6 * s, 1.2 * s * wm, GOLD)


def icon_excavate(cv: Canvas, wm: float):
    s = cv.w / 24.0
    # Cracked rock / amber crystal cluster at bottom-right + hammer/chisel
    rock = cv.poly_sdf([
        (10.5 * s, 18.8 * s),
        (12.2 * s, 12.8 * s),
        (16.8 * s, 10.6 * s),
        (20.4 * s, 14.2 * s),
        (19.6 * s, 19.2 * s),
    ])
    cv.fill_sdf(rock, STEEL_DIM)
    # Glowing amber vein / crystal inside rock
    gem = cv.poly_sdf([
        (14.5 * s, 17.5 * s),
        (15.2 * s, 13.0 * s),
        (17.8 * s, 12.2 * s),
        (17.6 * s, 16.8 * s),
    ])
    cv.fill_sdf(gem, GOLD)
    # Chisel/hammer striking from top-left
    cv.capsule(4.5 * s, 13.6 * s, 12.4 * s, 6.2 * s, 2.3 * s * wm, WOOD)
    head = cv.poly_sdf([
        (9.2 * s, 4.2 * s),
        (13.8 * s, 5.2 * s),
        (14.6 * s, 9.2 * s),
        (10.4 * s, 8.0 * s),
    ])
    cv.fill_sdf(head, STEEL)


def icon_hook_small(cv: Canvas, wm: float):
    s = cv.w / 24.0
    # Crisp small silver-cyan fish facing right
    body = cv.ellipse_sdf(13.0 * s, 12.0 * s, 5.6 * s, 3.2 * s)
    cv.fill_sdf(body, CYAN)
    belly = cv.ellipse_sdf(13.4 * s, 13.0 * s, 3.8 * s, 1.3 * s)
    cv.fill_sdf(belly, IVORY[:3] + (160,))
    tail = cv.poly_sdf([
        (8.2 * s, 12.0 * s),
        (4.2 * s, 8.6 * s),
        (5.4 * s, 12.0 * s),
        (4.2 * s, 15.4 * s),
    ])
    cv.fill_sdf(tail, CYAN_SOFT)
    cv.fill_circle(16.0 * s, 11.2 * s, 0.9 * s * wm, NAVY_DARK)


def icon_hook_big(cv: Canvas, wm: float):
    s = cv.w / 24.0
    # Bold large amber-gold trophy fish with dorsal fin
    dorsal = cv.poly_sdf([
        (9.8 * s, 8.6 * s),
        (13.0 * s, 4.8 * s),
        (15.6 * s, 8.4 * s),
    ])
    cv.fill_sdf(dorsal, EMBER)
    body = cv.ellipse_sdf(13.4 * s, 12.4 * s, 7.2 * s, 4.7 * s)
    cv.fill_sdf(body, GOLD)
    sheen = cv.ellipse_sdf(13.8 * s, 10.8 * s, 5.0 * s, 1.8 * s)
    cv.fill_sdf(sheen, IVORY[:3] + (140,))
    tail = cv.poly_sdf([
        (7.2 * s, 12.4 * s),
        (2.8 * s, 7.6 * s),
        (4.6 * s, 12.4 * s),
        (2.8 * s, 17.2 * s),
    ])
    cv.fill_sdf(tail, EMBER)
    cv.fill_circle(17.4 * s, 11.4 * s, 1.1 * s * wm, NAVY_DARK)


def icon_hook_item(cv: Canvas, wm: float):
    s = cv.w / 24.0
    # Compact treasure chest / sunken box
    # Base
    cv.rrect(12.0 * s, 14.0 * s, 7.4 * s, 4.5 * s, 1.6 * s, WOOD)
    cv.stroke_rrect(12.0 * s, 14.0 * s, 7.4 * s, 4.5 * s, 1.6 * s, 1.2 * s * wm, AMBER)
    # Domed lid
    lid = cv.poly_sdf([
        (4.6 * s, 10.6 * s),
        (6.4 * s, 6.8 * s),
        (17.6 * s, 6.8 * s),
        (19.4 * s, 10.6 * s),
    ])
    cv.fill_sdf(lid, EMBER)
    cv.stroke_sdf(lid, 0.6 * s * wm, GOLD)
    # Gold clasp & straps
    cv.rrect(12.0 * s, 11.4 * s, 1.6 * s, 2.0 * s, 0.6 * s, GOLD)
    cv.fill_circle(12.0 * s, 11.4 * s, 0.65 * s * wm, NAVY_DARK)


def icon_hook_monster(cv: Canvas, wm: float):
    s = cv.w / 24.0
    # Menacing coral-red crab/sea-monster silhouette
    shell = cv.ellipse_sdf(12.0 * s, 14.2 * s, 6.4 * s, 4.4 * s)
    cv.fill_sdf(shell, CORAL)
    # Claws left & right
    for sign in (-1, 1):
        cx = 12.0 * s + sign * 6.8 * s
        cv.capsule(12.0 * s + sign * 4.5 * s, 12.0 * s, cx, 8.8 * s, 2.0 * s * wm, CORAL)
        claw = cv.circle_sdf(cx, 7.4 * s, 2.8 * s)
        notch = cv.circle_sdf(cx - sign * 0.6 * s, 5.2 * s, 1.6 * s)
        cv.fill_sdf(np.maximum(claw, -notch), CORAL_BRIGHT)
    # Legs
    for sign in (-1, 1):
        for dy in (14.4, 16.8):
            cv.capsule(
                12.0 * s + sign * 5.2 * s, dy * s,
                12.0 * s + sign * 8.6 * s, (dy + 1.4) * s,
                1.4 * s * wm, CORAL,
            )
    # Angry eyes
    cv.fill_circle(10.0 * s, 13.4 * s, 1.0 * s * wm, IVORY)
    cv.fill_circle(14.0 * s, 13.4 * s, 1.0 * s * wm, IVORY)


def icon_warn_break(cv: Canvas, wm: float):
    s = cv.w / 24.0
    # Rounded amber/coral warning triangle with exclamation mark
    tri = cv.poly_sdf([
        (12.0 * s, 3.8 * s),
        (20.6 * s, 19.2 * s),
        (3.4 * s, 19.2 * s),
    ])
    # Round corners slightly via SDF offset
    r_tri = tri - 0.9 * s
    cv.fill_sdf(r_tri, EMBER_LOW)
    cv.stroke_sdf(r_tri, 0.7 * s * wm, GOLD)
    cv.capsule(12.0 * s, 9.2 * s, 12.0 * s, 13.8 * s, 2.0 * s * wm, IVORY)
    cv.fill_circle(12.0 * s, 16.8 * s, 1.15 * s * wm, IVORY)


def icon_catch_fish(cv: Canvas, wm: float):
    s = cv.w / 24.0
    # Warm ivory/amber caught fish icon for catch list
    body = cv.ellipse_sdf(13.0 * s, 12.0 * s, 6.2 * s, 3.8 * s)
    cv.fill_sdf(body, AMBER)
    sheen = cv.ellipse_sdf(13.2 * s, 10.8 * s, 4.2 * s, 1.4 * s)
    cv.fill_sdf(sheen, IVORY[:3] + (140,))
    tail = cv.poly_sdf([
        (7.6 * s, 12.0 * s),
        (3.6 * s, 8.2 * s),
        (4.8 * s, 12.0 * s),
        (3.6 * s, 15.8 * s),
    ])
    cv.fill_sdf(tail, EMBER)
    cv.fill_circle(16.4 * s, 11.2 * s, 0.95 * s * wm, NAVY_DARK)


def icon_catch_ore(cv: Canvas, wm: float):
    s = cv.w / 24.0
    # Faceted ore/crystal chunk for Mining/Excavation haul list
    rock = cv.poly_sdf([
        (5.5 * s, 16.2 * s),
        (6.4 * s, 9.6 * s),
        (11.6 * s, 5.2 * s),
        (18.0 * s, 7.6 * s),
        (18.8 * s, 15.2 * s),
        (13.2 * s, 19.2 * s),
    ])
    cv.fill_sdf(rock, STEEL_DIM)
    facet = cv.poly_sdf([
        (8.4 * s, 14.5 * s),
        (9.2 * s, 9.5 * s),
        (13.0 * s, 7.4 * s),
        (15.8 * s, 11.4 * s),
        (12.8 * s, 16.2 * s),
    ])
    cv.fill_sdf(facet, AMBER)
    cv.capsule(10.0 * s, 9.8 * s, 12.8 * s, 8.2 * s, 1.2 * s * wm, IVORY[:3] + (180,))


ICON_DEFS = [
    ("gear", icon_gear, "Alert settings"),
    ("bell", icon_bell, "Target TTS alert"),
    ("speaker", icon_speaker, "Release / TTS speak"),
    ("vibrate", icon_vibrate, "Controller vibrate"),
    ("eye", icon_eye, "On-hook display"),
    ("rod", icon_rod, "Fishing rod"),
    ("bait", icon_bait, "Fishing bait"),
    ("pickaxe", icon_pickaxe, "Mining pickaxe"),
    ("sickle", icon_sickle, "Harvesting sickle"),
    ("hatchet", icon_hatchet, "Logging hatchet"),
    ("gysahl", icon_gysahl, "Digging Gysahl greens"),
    ("excavate", icon_excavate, "Excavation"),
    ("hook_small", icon_hook_small, "Small fish (!)"),
    ("hook_big", icon_hook_big, "Big fish (!!!)"),
    ("hook_item", icon_hook_item, "Item hooked"),
    ("hook_monster", icon_hook_monster, "Monster hooked"),
    ("warn_break", icon_warn_break, "Break warning"),
    ("catch_fish", icon_catch_fish, "Catch item fallback"),
    ("catch_ore", icon_catch_ore, "Ore haul fallback"),
]


# ---------------------------------------------------------------------------
# Stateful UI controls: gear_btn (22x22) and check_on/check_off (18x18)
# ---------------------------------------------------------------------------
def draw_gear_btn(state: str, scale: int) -> Image.Image:
    size = 22.0
    cv = Canvas(size, size, scale)
    cx = cy = size / 2.0
    st = STATE[state]
    outer_r = size / 2.0 - 0.5
    inset = st["inset"]
    fill_r = outer_r - 0.5 - inset * 0.4
    cv.fill_circle(cx, cy, fill_r, st["fill"])
    cv.stroke_circle(cx, cy, fill_r, 1.0, st["edge"])
    inside = cv.cover(cv.circle_sdf(cx, cy, fill_r - 0.6))
    if state == "pressed":
        shade = np.clip((cy - 3.0 - cv.yy) / 6.0, 0.0, 1.0) * inside
        cv.over((0, 0, 0, 110), shade)
    elif st["sheen"][3] > 0:
        sheen = np.clip((cy - 2.5 - cv.yy) / 5.0, 0.0, 1.0) * inside
        cv.over(st["sheen"], sheen)
    draw_gear_glyph(cv, cx, cy, 0.62, st["icon"], hole_erase=False)
    cv.fill_circle(cx, cy, 1.65, st["fill"])
    return cv.to_image()


def draw_checkbox(checked: bool, state: str, scale: int) -> Image.Image:
    size = 18.0
    cv = Canvas(size, size, scale)
    cx = cy = size / 2.0
    hw = hh = size / 2.0 - 1.0
    r = 4.5
    st = STATE[state]
    if checked:
        if state == "disabled":
            fill = C("cf733e", 85)
            edge = C("e6b479", 70)
            tick = C("f3e9d8", 130)
        elif state == "hover":
            fill = C("e0854e", 240)
            edge = GOLD
            tick = C("fff8ee")
        elif state == "pressed":
            fill = EMBER_LOW
            edge = AMBER
            tick = IVORY
        else:
            fill = C("cf733e", 220)
            edge = AMBER
            tick = IVORY
    else:
        fill = st["fill"]
        edge = C("e6b479", 180) if state == "hover" else (C("e6b479", 55) if state == "disabled" else C("e6b479", 110))
        tick = None
    cv.rrect(cx, cy, hw, hh, r, fill)
    cv.stroke_rrect(cx, cy, hw, hh, r, 1.0, edge)
    if tick is not None:
        cv.capsule(5.2, 9.4, 7.9, 12.2, 2.0, tick)
        cv.capsule(7.9, 12.2, 13.0, 6.2, 2.0, tick)
    return cv.to_image()


# ---------------------------------------------------------------------------
# Atlas packer (matches buttons_atlas.json & quests_atlas.json)
# ---------------------------------------------------------------------------
def pack_atlas(images, pad: int):
    rows = {}
    for key, im, lw, lh in images:
        rows.setdefault(im.size[1], []).append((key, im, lw, lh))
    width, height, layout = 0, pad, []
    for h, items in sorted(rows.items()):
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
            x=x,
            y=y,
            w=w,
            h=h,
            u0=x / width,
            v0=y / height,
            u1=(x + w) / width,
            v1=(y + h) / height,
            logical_w=lw,
            logical_h=lh,
        )
    return crisp_alpha(atlas), frames


# ---------------------------------------------------------------------------
# Preview sheet
# ---------------------------------------------------------------------------
def build_preview(icon_renders, ctrl_renders):
    inter = ImageFont.truetype(str(FONT_DIR / "Inter-Regular.ttf"), 13)
    inter_sm = ImageFont.truetype(str(FONT_DIR / "Inter-Regular.ttf"), 11)
    cinzel = ImageFont.truetype(str(FONT_DIR / "Cinzel-SemiBold.ttf"), 20)
    cinzel_sm = ImageFont.truetype(str(FONT_DIR / "Cinzel-SemiBold.ttf"), 13)

    NAVY = (16, 20, 36, 255)
    PANEL = (22, 26, 48, 240)
    AMBER_T = (230, 180, 121, 255)
    IVORY_T = (243, 233, 216, 255)
    MUTED_T = (185, 173, 156, 255)

    W = 1060
    H = 68 + len(ICON_DEFS) * 44 + 285
    im = Image.new("RGBA", (W, H), NAVY)
    d = ImageDraw.Draw(im, "RGBA")

    y = 24
    d.text((32, y), "EMBER GLASS  ·  TRACKER ICONS", font=cinzel, fill=AMBER_T)
    y += 30
    d.text((32, y), "Supersampled 8x SDF icons at 16px, 24px, and @2x native pixels, plus 4x nearest zoom QA.", font=inter, fill=MUTED_T)
    y += 30

    # Icon table panel
    panel_h = 34 + len(ICON_DEFS) * 42 + 12
    d.rounded_rectangle((24, y, W - 24, y + panel_h), radius=12, fill=PANEL, outline=(230, 180, 121, 80), width=1)
    d.text((40, y + 10), "Name", font=inter_sm, fill=MUTED_T)
    d.text((200, y + 10), "16", font=inter_sm, fill=MUTED_T)
    d.text((255, y + 10), "16@2x", font=inter_sm, fill=MUTED_T)
    d.text((325, y + 10), "24", font=inter_sm, fill=MUTED_T)
    d.text((390, y + 10), "24@2x", font=inter_sm, fill=MUTED_T)
    d.text((470, y + 10), "24px @ 3x Nearest", font=inter_sm, fill=MUTED_T)
    d.text((620, y + 10), "Role", font=inter_sm, fill=MUTED_T)

    ry = y + 36
    for stem, _, role in ICON_DEFS:
        d.text((40, ry + 12), stem, font=inter, fill=IVORY_T, anchor="lm")
        r = icon_renders[stem]
        im.paste(r[16][0], (200, ry + 4), r[16][0])
        im.paste(r[16][1], (255, ry - 4), r[16][1])
        im.paste(r[24][0], (325, ry), r[24][0])
        im.paste(r[24][1], (390, ry - 12 if ry > 0 else ry), r[24][1])
        zoom = r[24][0].resize((36, 36), Image.NEAREST)
        im.paste(zoom, (485, ry - 6), zoom)
        d.text((620, ry + 12), role, font=inter, fill=MUTED_T, anchor="lm")
        d.line((36, ry + 34, W - 36, ry + 34), fill=(230, 180, 121, 22), width=1)
        ry += 42

    y += panel_h + 20
    d.text((32, y), "STATEFUL BUTTONS & CHECKBOXES", font=cinzel_sm, fill=AMBER_T)
    y += 24
    d.rounded_rectangle((24, y, W - 24, y + 142), radius=12, fill=PANEL, outline=(230, 180, 121, 80), width=1)
    bx = 44
    for stem in ("gear_btn", "check_on", "check_off"):
        d.text((bx, y + 14), stem, font=inter, fill=IVORY_T)
        sx = bx
        for st in STATES:
            p1, p2 = ctrl_renders[f"{stem}_{st}"]
            im.paste(p1, (sx, y + 40), p1)
            im.paste(p2, (sx, y + 70), p2)
            d.text((sx + 10, y + 120), st[:4], font=inter_sm, fill=MUTED_T, anchor="mt")
            sx += 62
        bx += 310

    im.save(HERE / "tracker_icons_preview.png")


def main():
    atlas_1x_items = []
    atlas_2x_items = []
    icon_renders = {}
    ctrl_renders = {}

    for stem, fn, _ in ICON_DEFS:
        icon_renders[stem] = {}
        for logical, wm in ((16, 1.25), (24, 1.0)):
            cv = Canvas(logical, logical, SS)
            fn(cv, wm)
            im1, im2 = downsample_pair(cv, logical)
            key = f"{stem}_{logical}"
            im1.save(HERE / f"{key}.png")
            im2.save(HERE / f"{key}@2x.png")
            icon_renders[stem][logical] = (im1, im2)
            atlas_1x_items.append((key, im1, logical, logical))
            atlas_2x_items.append((key, im2, logical, logical))

    for st in STATES:
        # gear_btn 22x22
        m_g = draw_gear_btn(st, SS)
        g2 = crisp_alpha(m_g.resize((44, 44), Image.LANCZOS))
        g1 = crisp_alpha(g2.resize((22, 22), Image.LANCZOS))
        key_g = f"gear_btn_{st}"
        g1.save(HERE / f"{key_g}.png")
        g2.save(HERE / f"{key_g}@2x.png")
        ctrl_renders[key_g] = (g1, g2)
        atlas_1x_items.append((key_g, g1, 22, 22))
        atlas_2x_items.append((key_g, g2, 22, 22))

        for checked, cstem in ((True, "check_on"), (False, "check_off")):
            m_c = draw_checkbox(checked, st, SS)
            c2 = crisp_alpha(m_c.resize((36, 36), Image.LANCZOS))
            c1 = crisp_alpha(c2.resize((18, 18), Image.LANCZOS))
            key_c = f"{cstem}_{st}"
            c1.save(HERE / f"{key_c}.png")
            c2.save(HERE / f"{key_c}@2x.png")
            ctrl_renders[key_c] = (c1, c2)
            atlas_1x_items.append((key_c, c1, 18, 18))
            atlas_2x_items.append((key_c, c2, 18, 18))

    atlas1, frames1 = pack_atlas(atlas_1x_items, pad=2)
    atlas2, frames2 = pack_atlas(atlas_2x_items, pad=4)
    atlas1.save(HERE / "tracker_atlas.png")
    atlas2.save(HERE / "tracker_atlas@2x.png")

    meta = {
        "atlas": "tracker_atlas.png",
        "atlas_2x": "tracker_atlas@2x.png",
        "padding_1x": 2,
        "padding_2x": 4,
        "states": list(STATES),
        "pick_2x_at_scale": 1.5,
        "note": "Rectangles in `frames` are @1x pixel coords into tracker_atlas.png. Use `frames_2x` for tracker_atlas@2x.png when UI scale >= 1.5. Draw at logical_w x logical_h * scale.",
        "icons": [s for s, _, _ in ICON_DEFS],
        "frames": frames1,
        "frames_2x": frames2,
    }
    with open(HERE / "tracker_atlas.json", "w") as f:
        json.dump(meta, f, indent=2)

    build_preview(icon_renders, ctrl_renders)
    print(f"Generated {len(atlas_1x_items)} tracker textures + atlases in {HERE}")


if __name__ == "__main__":
    main()
