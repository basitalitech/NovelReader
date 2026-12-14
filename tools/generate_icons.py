#!/usr/bin/env python3
"""
Generate NovelReader's crisp Flat 2.0 white-alpha icon sprite atlas (assets/ui/icons.png).

Zero external dependencies (Python 3 standard library only).
Each icon is authored on a 24x24 Lucide-style optical grid with uniform 2.0px
rounded strokes and rasterized with 4x4 subpixel supersampling into 48x48 cells
(8 columns x 5 rows = 384x240 RGBA). Every pixel stores pure white RGB (255,255,255)
with smooth 8-bit alpha so vita2d bilinear filtering never produces dark fringes.
"""

import argparse
import math
import os
import struct
import zlib

COLS = 8
ROWS = 5
CELL = 48
SCALE = 2.0  # 24x24 optical grid -> 48x48 cell (safe bounds [2..22] -> [4..44])
STROKE_R = 1.0  # 2.0px stroke diameter in 24x24 units (4.0px in 48x48 cell)


# --- 2D Signed Distance Field Primitives (in 24x24 optical units) ---

def sd_segment(px, py, ax, ay, bx, by, r=STROKE_R):
    pax, pay = px - ax, py - ay
    bax, bay = bx - ax, by - ay
    denom = bax * bax + bay * bay
    if denom < 1e-12:
        return math.hypot(pax, pay) - r
    h = (pax * bax + pay * bay) / denom
    if h < 0.0:
        h = 0.0
    elif h > 1.0:
        h = 1.0
    return math.hypot(pax - bax * h, pay - bay * h) - r


def sd_polyline(px, py, pts, r=STROKE_R, closed=False):
    d = 1e9
    n = len(pts)
    limit = n if closed else n - 1
    for i in range(limit):
        ax, ay = pts[i]
        bx, by = pts[(i + 1) % n]
        v = sd_segment(px, py, ax, ay, bx, by, r)
        if v < d:
            d = v
    return d


def sd_circle_stroke(px, py, cx, cy, rad, r=STROKE_R):
    return abs(math.hypot(px - cx, py - cy) - rad) - r


def sd_disc(px, py, cx, cy, rad):
    return math.hypot(px - cx, py - cy) - rad


def sd_arc(px, py, cx, cy, rad, a0_deg, a1_deg, r=STROKE_R):
    """Circular arc from a0_deg to a1_deg (counter-clockwise in screen coords)."""
    dx, dy = px - cx, py - cy
    a0 = math.radians(a0_deg)
    a1 = math.radians(a1_deg)
    span = a1 - a0
    mid = 0.5 * (a0 + a1)
    half = 0.5 * abs(span)
    ang = math.atan2(dy, dx)
    diff = (ang - mid + math.pi) % (2.0 * math.pi) - math.pi
    if abs(diff) <= half:
        return abs(math.hypot(dx, dy) - rad) - r
    d0 = math.hypot(px - (cx + rad * math.cos(a0)), py - (cy + rad * math.sin(a0))) - r
    d1 = math.hypot(px - (cx + rad * math.cos(a1)), py - (cy + rad * math.sin(a1))) - r
    return d0 if d0 < d1 else d1


def sd_round_box(px, py, x, y, w, h, cr):
    cx, cy = x + w * 0.5, y + h * 0.5
    hx, hy = w * 0.5 - cr, h * 0.5 - cr
    qx = abs(px - cx) - hx
    qy = abs(py - cy) - hy
    return math.hypot(max(qx, 0.0), max(qy, 0.0)) + min(max(qx, qy), 0.0) - cr


def sd_rrect_stroke(px, py, x, y, w, h, cr, r=STROKE_R):
    return abs(sd_round_box(px, py, x, y, w, h, cr)) - r


def sd_polygon_fill(px, py, pts):
    """Exact signed distance to a simple closed polygon (negative inside)."""
    n = len(pts)
    d2 = 1e9
    inside = False
    j = n - 1
    for i in range(n):
        xi, yi = pts[i]
        xj, yj = pts[j]
        ex, ey = xj - xi, yj - yi
        wx, wy = px - xi, py - yi
        denom = ex * ex + ey * ey
        t = 0.0 if denom < 1e-12 else max(0.0, min(1.0, (wx * ex + wy * ey) / denom))
        bx, by = wx - ex * t, wy - ey * t
        dist2 = bx * bx + by * by
        if dist2 < d2:
            d2 = dist2
        if ((yi > py) != (yj > py)) and (px < (xj - xi) * (py - yi) / (yj - yi) + xi):
            inside = not inside
        j = i
    d = math.sqrt(d2)
    return -d if inside else d


def sample_quad_bezier(p0, p1, p2, steps=10):
    pts = []
    for i in range(steps + 1):
        t = i / steps
        u = 1.0 - t
        x = u * u * p0[0] + 2.0 * u * t * p1[0] + t * t * p2[0]
        y = u * u * p0[1] + 2.0 * u * t * p1[1] + t * t * p2[1]
        pts.append((x, y))
    return pts


def sample_cubic_bezier(p0, p1, p2, p3, steps=12):
    pts = []
    for i in range(steps + 1):
        t = i / steps
        u = 1.0 - t
        x = u**3 * p0[0] + 3 * u**2 * t * p1[0] + 3 * u * t**2 * p2[0] + t**3 * p3[0]
        y = u**3 * p0[1] + 3 * u**2 * t * p1[1] + 3 * u * t**2 * p2[1] + t**3 * p3[1]
        pts.append((x, y))
    return pts


# Precomputed smooth curves for curved icons
BOOK_LEFT_TOP = sample_quad_bezier((3.5, 5.5), (9.5, 4.5), (12.0, 7.5), 8)
BOOK_RIGHT_TOP = sample_quad_bezier((20.5, 5.5), (14.5, 4.5), (12.0, 7.5), 8)
BOOK_LEFT_BOT = sample_quad_bezier((3.5, 18.0), (9.5, 17.0), (12.0, 19.5), 8)
BOOK_RIGHT_BOT = sample_quad_bezier((20.5, 18.0), (14.5, 17.0), (12.0, 19.5), 8)

FLAME_OUTER = (
    sample_cubic_bezier((12.0, 3.0), (16.5, 7.5), (19.0, 10.5), (19.0, 14.5), 10)
    + sample_cubic_bezier((19.0, 14.5), (19.0, 18.5), (16.0, 21.0), (12.0, 21.0), 10)[1:]
    + sample_cubic_bezier((12.0, 21.0), (8.0, 21.0), (5.0, 18.5), (5.0, 14.5), 10)[1:]
    + sample_cubic_bezier((5.0, 14.5), (5.0, 10.5), (7.5, 7.5), (12.0, 3.0), 10)[1:]
)
FLAME_INNER = (
    sample_quad_bezier((12.0, 11.5), (15.2, 14.8), (12.0, 18.0), 8)
    + sample_quad_bezier((12.0, 18.0), (8.8, 14.8), (12.0, 11.5), 8)[1:]
)

# --- 39 Icon Definitions matching reader::visual::Icon enum order ---

def icon_book(x, y):
    return min(
        sd_polyline(x, y, BOOK_LEFT_TOP),
        sd_polyline(x, y, BOOK_RIGHT_TOP),
        sd_polyline(x, y, BOOK_LEFT_BOT),
        sd_polyline(x, y, BOOK_RIGHT_BOT),
        sd_segment(x, y, 3.5, 5.5, 3.5, 18.0),
        sd_segment(x, y, 20.5, 5.5, 20.5, 18.0),
        sd_segment(x, y, 12.0, 7.5, 12.0, 19.5),
    )


def icon_home(x, y):
    return min(
        sd_polyline(x, y, [(3.5, 10.5), (12.0, 3.5), (20.5, 10.5)]),
        sd_polyline(x, y, [(5.5, 9.2), (5.5, 19.5), (18.5, 19.5), (18.5, 9.2)]),
        sd_polyline(x, y, [(9.5, 19.5), (9.5, 13.0), (14.5, 13.0), (14.5, 19.5)]),
    )


def icon_library(x, y):
    return min(
        sd_rrect_stroke(x, y, 3.5, 4.0, 4.0, 16.0, 1.0),
        sd_rrect_stroke(x, y, 9.5, 4.0, 4.0, 16.0, 1.0),
        sd_polyline(x, y, [(15.2, 5.0), (18.8, 4.2), (21.0, 19.2), (17.4, 20.0)], closed=True),
    )


def icon_clock(x, y):
    return min(
        sd_circle_stroke(x, y, 12.0, 12.0, 8.5),
        sd_polyline(x, y, [(12.0, 7.2), (12.0, 12.0), (15.5, 14.0)]),
    )


def icon_bookmark(x, y):
    return sd_polyline(x, y, [(6.0, 4.0), (18.0, 4.0), (18.0, 20.0), (12.0, 15.8), (6.0, 20.0)], closed=True)


def icon_settings(x, y):
    # Classic cog wheel silhouette: 8 merged flat-top gear teeth around a circular hub,
    # stroked as one continuous outer contour + crisp circular center hole.
    dx, dy = x - 12.0, y - 12.0
    ang = math.atan2(dy, dx)
    # Fold into 8-fold symmetry (sector width pi/4, half-sector pi/8)
    sector = math.pi / 4.0
    a = ((ang + sector * 0.5) % sector) - sector * 0.5
    r = math.hypot(dx, dy)
    lx = r * math.cos(a)
    ly = r * math.sin(a)
    # Hub disc + single tooth in local folded space, smoothly joined
    hub = r - 6.7
    tooth = sd_round_box(lx, ly, 5.2, -1.55, 4.4, 3.1, 0.75)
    # Smooth union (k = 0.7) melts tooth roots cleanly into the gear body
    k = 0.7
    h = max(k - abs(hub - tooth), 0.0) / k
    gear_body = min(hub, tooth) - h * h * k * 0.25
    outer_contour = abs(gear_body) - 0.95
    inner_hole = sd_circle_stroke(x, y, 12.0, 12.0, 2.75, 0.95)
    return min(outer_contour, inner_hole)


def icon_info(x, y):
    return min(
        sd_circle_stroke(x, y, 12.0, 12.0, 8.5),
        sd_segment(x, y, 12.0, 11.2, 12.0, 16.2),
        sd_disc(x, y, 12.0, 8.0, 1.15),
    )


def icon_search(x, y):
    return min(
        sd_circle_stroke(x, y, 10.5, 10.5, 6.5),
        sd_segment(x, y, 15.3, 15.3, 20.0, 20.0),
    )


def icon_filter(x, y):
    return sd_polyline(
        x, y,
        [(3.5, 4.5), (20.5, 4.5), (14.2, 12.0), (14.2, 18.2), (9.8, 20.2), (9.8, 12.0)],
        closed=True,
    )


def icon_grid(x, y):
    return min(
        sd_rrect_stroke(x, y, 3.8, 3.8, 6.6, 6.6, 1.4),
        sd_rrect_stroke(x, y, 13.6, 3.8, 6.6, 6.6, 1.4),
        sd_rrect_stroke(x, y, 3.8, 13.6, 6.6, 6.6, 1.4),
        sd_rrect_stroke(x, y, 13.6, 13.6, 6.6, 6.6, 1.4),
    )


def icon_trash(x, y):
    return min(
        sd_segment(x, y, 4.0, 6.5, 20.0, 6.5),
        sd_polyline(x, y, [(9.0, 6.5), (9.0, 4.0), (15.0, 4.0), (15.0, 6.5)]),
        sd_polyline(x, y, [(6.0, 6.5), (7.0, 19.5), (17.0, 19.5), (18.0, 6.5)]),
        sd_segment(x, y, 10.2, 10.5, 10.2, 16.0),
        sd_segment(x, y, 13.8, 10.5, 13.8, 16.0),
    )


def icon_play(x, y):
    return sd_polyline(x, y, [(7.5, 5.0), (18.5, 12.0), (7.5, 19.0)], closed=True)


def icon_play_circle(x, y):
    return min(
        sd_circle_stroke(x, y, 12.0, 12.0, 8.8),
        sd_polyline(x, y, [(10.0, 8.5), (15.8, 12.0), (10.0, 15.5)], closed=True, r=0.9),
    )


def icon_chevron(x, y):
    return sd_polyline(x, y, [(9.2, 6.0), (15.2, 12.0), (9.2, 18.0)], r=1.05)


def icon_chevron_left(x, y):
    return sd_polyline(x, y, [(14.8, 6.0), (8.8, 12.0), (14.8, 18.0)], r=1.05)


def icon_check(x, y):
    return sd_polyline(x, y, [(5.0, 12.5), (9.8, 17.5), (19.0, 6.8)], r=1.1)


def icon_refresh(x, y):
    return min(
        sd_arc(x, y, 12.0, 12.0, 7.6, -20.0, 295.0),
        sd_polyline(x, y, [(19.5, 4.2), (19.2, 9.2), (14.2, 8.8)], r=1.0),
    )


def icon_document(x, y):
    return min(
        sd_polyline(x, y, [(6.0, 3.5), (14.5, 3.5), (18.5, 7.5), (18.5, 20.5), (6.0, 20.5)], closed=True),
        sd_polyline(x, y, [(14.5, 3.5), (14.5, 7.5), (18.5, 7.5)]),
        sd_segment(x, y, 9.0, 12.0, 15.2, 12.0, 0.9),
        sd_segment(x, y, 9.0, 16.0, 15.2, 16.0, 0.9),
    )


def icon_download(x, y):
    return min(
        sd_segment(x, y, 12.0, 4.0, 12.0, 15.0),
        sd_polyline(x, y, [(7.5, 11.0), (12.0, 15.5), (16.5, 11.0)]),
        sd_polyline(x, y, [(4.5, 16.0), (4.5, 19.5), (19.5, 19.5), (19.5, 16.0)]),
    )


def icon_downloaded(x, y):
    return min(
        sd_polyline(x, y, [(5.5, 3.5), (14.0, 3.5), (18.5, 8.0), (18.5, 20.5), (5.5, 20.5)], closed=True),
        sd_polyline(x, y, [(14.0, 3.5), (14.0, 8.0), (18.5, 8.0)]),
        sd_polyline(x, y, [(8.8, 13.8), (11.2, 16.2), (15.5, 11.4)], r=0.95),
    )


def icon_lock(x, y):
    return min(
        sd_rrect_stroke(x, y, 5.0, 10.5, 14.0, 9.5, 2.0),
        sd_arc(x, y, 12.0, 10.0, 4.0, -180.0, 0.0),
        sd_segment(x, y, 8.0, 10.0, 8.0, 10.5),
        sd_segment(x, y, 16.0, 10.0, 16.0, 10.5),
        sd_disc(x, y, 12.0, 15.0, 1.25),
    )


def icon_bookmark_filled(x, y):
    pts = [(6.0, 4.0), (18.0, 4.0), (18.0, 20.0), (12.0, 15.6), (6.0, 20.0)]
    return sd_polygon_fill(x, y, pts) - 0.6


def icon_moon(x, y):
    # Clean Lucide-style crescent moon via SDF difference of two circles, stroked
    outer = sd_disc(x, y, 12.0, 12.0, 8.4)
    cut = sd_disc(x, y, 15.8, 9.2, 7.0)
    crescent = max(outer, -cut)
    return abs(crescent) - 0.95


def icon_battery(x, y):
    return min(
        sd_rrect_stroke(x, y, 3.0, 7.0, 16.0, 10.0, 2.0),
        sd_segment(x, y, 21.0, 10.2, 21.0, 13.8),
        sd_segment(x, y, 6.5, 12.0, 12.5, 12.0, 1.2),
    )


def icon_wifi(x, y):
    return min(
        sd_arc(x, y, 12.0, 18.0, 12.2, -135.0, -45.0),
        sd_arc(x, y, 12.0, 18.0, 8.0, -135.0, -45.0),
        sd_arc(x, y, 12.0, 18.0, 4.0, -135.0, -45.0),
        sd_disc(x, y, 12.0, 18.2, 1.3),
    )


def icon_gamepad(x, y):
    return min(
        sd_rrect_stroke(x, y, 3.0, 6.5, 18.0, 11.0, 4.5),
        sd_segment(x, y, 6.5, 12.0, 10.0, 12.0, 0.85),
        sd_segment(x, y, 8.25, 10.25, 8.25, 13.75, 0.85),
        sd_disc(x, y, 15.2, 10.8, 1.05),
        sd_disc(x, y, 17.5, 13.0, 1.05),
    )


def icon_touch(x, y):
    return min(
        sd_rrect_stroke(x, y, 3.5, 5.5, 17.0, 13.0, 2.2),
        sd_disc(x, y, 8.2, 12.0, 1.6),
        sd_disc(x, y, 15.8, 12.0, 1.6),
    )


def icon_sun(x, y):
    d = sd_circle_stroke(x, y, 12.0, 12.0, 4.2)
    for i in range(8):
        a = i * math.pi / 4.0
        d = min(d, sd_segment(x, y, 12.0 + 7.2 * math.cos(a), 12.0 + 7.2 * math.sin(a),
                              12.0 + 9.4 * math.cos(a), 12.0 + 9.4 * math.sin(a), 0.95))
    return d


def icon_warmth(x, y):
    return min(
        sd_polyline(x, y, FLAME_OUTER, r=1.0),
        sd_polyline(x, y, FLAME_INNER, r=0.85),
    )


def icon_align_justify(x, y):
    return min(
        sd_segment(x, y, 4.0, 6.0, 20.0, 6.0),
        sd_segment(x, y, 4.0, 10.0, 20.0, 10.0),
        sd_segment(x, y, 4.0, 14.0, 20.0, 14.0),
        sd_segment(x, y, 4.0, 18.0, 20.0, 18.0),
    )


def icon_indent(x, y):
    return min(
        sd_segment(x, y, 9.0, 6.0, 20.0, 6.0),
        sd_segment(x, y, 4.0, 10.5, 20.0, 10.5),
        sd_segment(x, y, 4.0, 15.0, 20.0, 15.0),
        sd_segment(x, y, 4.0, 19.0, 14.0, 19.0),
        sd_polyline(x, y, [(4.0, 4.2), (6.4, 6.0), (4.0, 7.8)], r=0.8),
    )


def icon_tag(x, y):
    return min(
        sd_polyline(x, y, [(4.0, 4.0), (11.5, 4.0), (20.0, 12.5), (12.5, 20.0), (4.0, 11.5)], closed=True),
        sd_disc(x, y, 8.2, 8.2, 1.3),
    )


def icon_upload(x, y):
    return min(
        sd_segment(x, y, 12.0, 15.0, 12.0, 4.5),
        sd_polyline(x, y, [(7.5, 9.0), (12.0, 4.5), (16.5, 9.0)]),
        sd_polyline(x, y, [(4.5, 15.5), (4.5, 19.5), (19.5, 19.5), (19.5, 15.5)]),
    )


def icon_list(x, y):
    return min(
        sd_disc(x, y, 5.0, 6.5, 1.25),
        sd_segment(x, y, 9.0, 6.5, 20.0, 6.5),
        sd_disc(x, y, 5.0, 12.0, 1.25),
        sd_segment(x, y, 9.0, 12.0, 20.0, 12.0),
        sd_disc(x, y, 5.0, 17.5, 1.25),
        sd_segment(x, y, 9.0, 17.5, 20.0, 17.5),
    )


def icon_palette(x, y):
    return min(
        sd_circle_stroke(x, y, 12.0, 12.0, 8.5),
        sd_disc(x, y, 8.5, 9.5, 1.25),
        sd_disc(x, y, 12.0, 7.5, 1.25),
        sd_disc(x, y, 15.5, 9.5, 1.25),
        sd_disc(x, y, 8.5, 14.2, 1.25),
        sd_disc(x, y, 14.5, 15.0, 1.6),
    )


def icon_folder(x, y):
    return sd_polyline(
        x, y,
        [(3.5, 6.0), (9.5, 6.0), (11.5, 8.5), (20.5, 8.5), (20.5, 18.5), (3.5, 18.5)],
        closed=True,
    )


def icon_plus(x, y):
    return min(
        sd_segment(x, y, 5.0, 12.0, 19.0, 12.0, 1.15),
        sd_segment(x, y, 12.0, 5.0, 12.0, 19.0, 1.15),
    )


def icon_wifi_off(x, y):
    wifi = icon_wifi(x, y)
    slash_gap = sd_segment(x, y, 4.0, 4.0, 20.0, 20.0, 2.2)
    slash = sd_segment(x, y, 4.0, 4.0, 20.0, 20.0, 1.0)
    return min(max(wifi, -slash_gap), slash)


def icon_bolt(x, y):
    pts = [(13.5, 2.8), (5.5, 13.0), (11.2, 13.0), (10.5, 21.2), (18.5, 11.0), (12.8, 11.0)]
    return sd_polygon_fill(x, y, pts) - 0.35


ICONS = [
    ("Book", icon_book),
    ("Home", icon_home),
    ("Library", icon_library),
    ("Clock", icon_clock),
    ("Bookmark", icon_bookmark),
    ("Settings", icon_settings),
    ("Info", icon_info),
    ("Search", icon_search),
    ("Filter", icon_filter),
    ("Grid", icon_grid),
    ("Trash", icon_trash),
    ("Play", icon_play),
    ("PlayCircle", icon_play_circle),
    ("Chevron", icon_chevron),
    ("ChevronLeft", icon_chevron_left),
    ("Check", icon_check),
    ("Refresh", icon_refresh),
    ("Document", icon_document),
    ("Download", icon_download),
    ("Downloaded", icon_downloaded),
    ("Lock", icon_lock),
    ("BookmarkFilled", icon_bookmark_filled),
    ("Moon", icon_moon),
    ("Battery", icon_battery),
    ("Wifi", icon_wifi),
    ("Gamepad", icon_gamepad),
    ("Touch", icon_touch),
    ("Sun", icon_sun),
    ("Warmth", icon_warmth),
    ("AlignJustify", icon_align_justify),
    ("Indent", icon_indent),
    ("Tag", icon_tag),
    ("Upload", icon_upload),
    ("List", icon_list),
    ("Palette", icon_palette),
    ("Folder", icon_folder),
    ("Plus", icon_plus),
    ("WifiOff", icon_wifi_off),
    ("Bolt", icon_bolt),
]


def rasterize_cell(sdf_fn):
    """Rasterize a 24x24 SDF icon into a 48x48 alpha grid with 4x4 SSAA."""
    out = bytearray(CELL * CELL)
    offsets = (-0.375, -0.125, 0.125, 0.375)
    inv_scale = 1.0 / SCALE
    aa_half = 0.25  # smooth edge band in 24x24 units (~0.5px in 48x48 cell)
    for py in range(CELL):
        for px in range(CELL):
            # Keep 2px outer safety border strictly transparent so bilinear filtering never bleeds
            if px < 2 or px >= CELL - 2 or py < 2 or py >= CELL - 2:
                continue
            cov = 0.0
            for oy in offsets:
                uy = (py + 0.5 + oy) * inv_scale
                for ox in offsets:
                    ux = (px + 0.5 + ox) * inv_scale
                    d = sdf_fn(ux, uy)
                    if d <= -aa_half:
                        cov += 1.0
                    elif d < aa_half:
                        cov += 0.5 - d / (2.0 * aa_half)
            alpha = int(round(cov * (255.0 / 16.0)))
            if alpha > 255:
                alpha = 255
            out[py * CELL + px] = alpha
    return out


def write_png(path, width, height, rgba_bytes):
    def chunk(tag, data):
        return (
            struct.pack(">I", len(data))
            + tag
            + data
            + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
        )

    raw = bytearray()
    stride = width * 4
    for y in range(height):
        raw.append(0)  # Filter type 0 (None)
        raw.extend(rgba_bytes[y * stride : (y + 1) * stride])

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    png = (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", ihdr)
        + chunk(b"IDAT", zlib.compress(bytes(raw), 9))
        + chunk(b"IEND", b"")
    )
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with open(path, "wb") as f:
        f.write(png)


def build_preview(cells, preview_path):
    """Render a dark-theme contact sheet at 2x (48px) and 1x (24px) for visual QA."""
    tile_w, tile_h = 84, 72
    w = COLS * tile_w
    h = ROWS * tile_h
    bg = (29, 26, 43)
    border = (53, 46, 77)
    fg = (246, 243, 250)
    accent = (184, 131, 244)
    buf = bytearray(w * h * 4)
    for y in range(h):
        for x in range(w):
            i = (y * w + x) * 4
            is_grid = (x % tile_w == 0) or (y % tile_h == 0)
            c = border if is_grid else bg
            buf[i] = c[0]
            buf[i + 1] = c[1]
            buf[i + 2] = c[2]
            buf[i + 3] = 255

    def blend_px(dx, dy, col, a):
        if dx < 0 or dy < 0 or dx >= w or dy >= h or a <= 0:
            return
        i = (dy * w + dx) * 4
        fa = a / 255.0
        inv = 1.0 - fa
        buf[i] = int(round(buf[i] * inv + col[0] * fa))
        buf[i + 1] = int(round(buf[i + 1] * inv + col[1] * fa))
        buf[i + 2] = int(round(buf[i + 2] * inv + col[2] * fa))

    for idx, cell in enumerate(cells):
        col_i = idx % COLS
        row_i = idx // COLS
        ox = col_i * tile_w + 4
        oy = row_i * tile_h + 12
        # 2x (48x48) in white
        for py in range(CELL):
            for px in range(CELL):
                blend_px(ox + px, oy + py, fg, cell[py * CELL + px])
        # 1x (24x24 box-filtered) in accent purple beside it
        ox1 = ox + 52
        oy1 = oy + 12
        for py in range(24):
            for px in range(24):
                a = (
                    cell[(py * 2) * CELL + (px * 2)]
                    + cell[(py * 2) * CELL + (px * 2 + 1)]
                    + cell[(py * 2 + 1) * CELL + (px * 2)]
                    + cell[(py * 2 + 1) * CELL + (px * 2 + 1)]
                ) // 4
                blend_px(ox1 + px, oy1 + py, accent, a)

    write_png(preview_path, w, h, buf)


def main():
    parser = argparse.ArgumentParser(description="Generate NovelReader crisp icon atlas")
    parser.add_argument(
        "-o",
        "--output",
        default=os.path.join(os.path.dirname(__file__), "..", "assets", "ui", "icons.png"),
        help="Output PNG atlas path",
    )
    parser.add_argument("--preview", default="", help="Optional dark-theme QA preview PNG path")
    args = parser.parse_args()

    width = COLS * CELL
    height = ROWS * CELL
    rgba = bytearray(width * height * 4)
    # Fill RGB with 255 everywhere (alpha=0) so bilinear filtering is 100% fringe-free
    for i in range(0, len(rgba), 4):
        rgba[i] = 255
        rgba[i + 1] = 255
        rgba[i + 2] = 255
        rgba[i + 3] = 0

    cells = []
    for idx, (_name, fn) in enumerate(ICONS):
        cell = rasterize_cell(fn)
        cells.append(cell)
        col = idx % COLS
        row = idx // COLS
        ox = col * CELL
        oy = row * CELL
        for py in range(CELL):
            dst_row = ((oy + py) * width + ox) * 4
            src_row = py * CELL
            for px in range(CELL):
                rgba[dst_row + px * 4 + 3] = cell[src_row + px]

    write_png(args.output, width, height, rgba)
    print(f"Generated {args.output} ({width}x{height}, {len(ICONS)} icons, {os.path.getsize(args.output)} bytes)")
    if args.preview:
        build_preview(cells, args.preview)
        print(f"Generated preview {args.preview}")


if __name__ == "__main__":
    main()
