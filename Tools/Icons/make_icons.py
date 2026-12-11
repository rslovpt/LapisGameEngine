#!/usr/bin/env python3
"""Generates the Lapis editor icon atlas (Engine/Source/Lapis/UI/IconData.h).

Every icon is drawn with Pillow at 4x size and downsampled (anti-aliased), then
packed into one RGBA atlas, run-length encoded, base64'd and written as a C++
header. Run:  python3 Tools/Icons/make_icons.py   (also writes icons_preview.png)
"""
import base64, math, os, sys
from PIL import Image, ImageDraw

CELL = 32                 # final icon size (pixels)
SS = 4                    # supersampling
S = CELL * SS             # drawing canvas size
COLS = 8

# ---- palette ------------------------------------------------------------------
BLUE = (64, 150, 255); BLUE_D = (32, 96, 200); BLUE_L = (140, 196, 255)
GREEN = (76, 200, 96); GREEN_D = (40, 140, 60)
RED = (240, 76, 76); RED_D = (170, 40, 40)
YEL = (255, 206, 60); YEL_D = (200, 150, 20)
ORA = (255, 150, 50); ORA_D = (190, 96, 20)
PUR = (170, 120, 255); PUR_D = (110, 70, 200)
GRAY = (190, 196, 206); GRAY_D = (110, 116, 128); GRAY_L = (230, 234, 240)
WOOD = (196, 140, 84); WOOD_D = (130, 86, 44)
TEAL = (60, 200, 200); TEAL_D = (30, 130, 140)
WHITE = (245, 247, 250); DARK = (40, 44, 52)

def P(v): return v * SS / 32.0 * 32 / 32 * 4  # 32-unit design grid -> canvas pixels
def p(*xy): return [c * S / 32.0 for c in xy]
def W(w): return max(1, int(round(w * S / 32.0)))

def poly(d, pts, fill, outline=None, width=1.5):
    pts = [(x * S / 32.0, y * S / 32.0) for x, y in pts]
    d.polygon(pts, fill=fill)
    if outline: d.line(pts + [pts[0]], fill=outline, width=W(width), joint="curve")

def rect(d, x0, y0, x1, y1, fill, outline=None, r=0, width=1.5):
    box = p(x0, y0, x1, y1)
    if r: d.rounded_rectangle(box, radius=r * S / 32.0, fill=fill, outline=outline, width=W(width) if outline else 0)
    else: d.rectangle(box, fill=fill, outline=outline, width=W(width) if outline else 0)

def circle(d, cx, cy, r, fill, outline=None, width=1.5):
    d.ellipse(p(cx - r, cy - r, cx + r, cy + r), fill=fill, outline=outline, width=W(width) if outline else 0)

def line(d, pts, color, width=2.5):
    d.line([(x * S / 32.0, y * S / 32.0) for x, y in pts], fill=color, width=W(width), joint="curve")
    for x, y in (pts[0], pts[-1]):  # round caps
        r = width / 2
        d.ellipse(p(x - r, y - r, x + r, y + r), fill=color)

def arc(d, cx, cy, r, a0, a1, color, width=2.5):
    d.arc(p(cx - r, cy - r, cx + r, cy + r), a0, a1, fill=color, width=W(width))

def arrow(d, x0, y0, x1, y1, color, width=2.5, head=5):
    line(d, [(x0, y0), (x1, y1)], color, width)
    a = math.atan2(y1 - y0, x1 - x0)
    l, sp = head, 0.55
    poly(d, [(x1 + math.cos(a) * 1.5, y1 + math.sin(a) * 1.5),
             (x1 - math.cos(a - sp) * l, y1 - math.sin(a - sp) * l),
             (x1 - math.cos(a + sp) * l, y1 - math.sin(a + sp) * l)], color)

def cube(d, cx, cy, s, top, left, right, outline=None):
    h = s * 0.5
    t = [(cx, cy - s), (cx + s * 0.87, cy - h), (cx, cy), (cx - s * 0.87, cy - h)]
    l = [(cx - s * 0.87, cy - h), (cx, cy), (cx, cy + s), (cx - s * 0.87, cy + h)]
    r = [(cx, cy), (cx + s * 0.87, cy - h), (cx + s * 0.87, cy + h), (cx, cy + s)]
    poly(d, l, left); poly(d, r, right); poly(d, t, top)
    if outline:
        line(d, [(cx, cy - s), (cx + s * 0.87, cy - h), (cx + s * 0.87, cy + h), (cx, cy + s), (cx - s * 0.87, cy + h), (cx - s * 0.87, cy - h), (cx, cy - s)], outline, 1.2)
        line(d, [(cx - s * 0.87, cy - h), (cx, cy), (cx + s * 0.87, cy - h)], outline, 1.0)
        line(d, [(cx, cy), (cx, cy + s)], outline, 1.0)

def doc(d, color, fold=(220, 226, 236)):
    poly(d, [(7, 3), (20, 3), (26, 9), (26, 29), (7, 29)], WHITE, GRAY_D, 1.2)
    poly(d, [(20, 3), (26, 9), (20, 9)], fold)

ICONS = []
def icon(name):
    def deco(fn): ICONS.append((name, fn)); return fn
    return deco

# ---- icons --------------------------------------------------------------------
@icon("Logo")
def _(d):  # lapis gem
    poly(d, [(16, 2), (28, 10), (24, 26), (16, 30), (8, 26), (4, 10)], BLUE_D)
    poly(d, [(16, 2), (28, 10), (16, 14), (4, 10)], BLUE_L)
    poly(d, [(4, 10), (16, 14), (8, 26)], BLUE)
    poly(d, [(28, 10), (24, 26), (16, 14)], (40, 110, 220))
    poly(d, [(16, 14), (24, 26), (16, 30), (8, 26)], (28, 80, 180))
    circle(d, 12, 9, 1.4, (255, 230, 120)); circle(d, 20, 20, 1.0, (255, 230, 120))

@icon("Select")
def _(d):
    poly(d, [(8, 3), (8, 25), (13, 20), (17, 29), (21, 27), (17, 19), (24, 19)], WHITE, DARK, 1.6)

@icon("Move")
def _(d):
    for (x, y) in [(16, 3), (16, 29), (3, 16), (29, 16)]: arrow(d, 16, 16, x, y, BLUE, 2.6, 6)
    circle(d, 16, 16, 3, WHITE)

@icon("Scale")
def _(d):
    rect(d, 4, 12, 20, 28, None, GRAY, 0, 2)
    rect(d, 4, 20, 12, 28, BLUE_L)
    arrow(d, 11, 21, 27, 5, ORA, 2.6, 6)

@icon("Rotate")
def _(d):
    arc(d, 16, 16, 11, 200, 520 - 40, GREEN, 3)
    a = math.radians(120)
    poly(d, [(16 + math.cos(a) * 11 - 5, 16 + math.sin(a) * 11 - 1), (16 + math.cos(a) * 11 + 4, 16 + math.sin(a) * 11 - 5), (16 + math.cos(a) * 11 + 2, 16 + math.sin(a) * 11 + 5)], GREEN)
    circle(d, 16, 16, 3, WHITE)

@icon("Part")
def _(d): cube(d, 16, 15, 12, (170, 180, 196), (120, 128, 142), (146, 156, 170), DARK)

@icon("Sphere")
def _(d):
    circle(d, 16, 16, 12, (120, 128, 142))
    circle(d, 14, 14, 10, (150, 160, 176)); circle(d, 12, 11, 5, (196, 204, 216)); circle(d, 11, 10, 2, (240, 244, 250))

@icon("Light")
def _(d):
    circle(d, 16, 13, 9, YEL, YEL_D, 1.2)
    rect(d, 12, 20, 20, 23, YEL)
    rect(d, 12, 22, 20, 28, GRAY, GRAY_D, 1, 1.0)
    line(d, [(12, 25), (20, 25)], GRAY_D, 1.0)
    circle(d, 13, 10, 2.5, (255, 246, 190))

@icon("Sun")
def _(d):
    for i in range(8):
        a = i * math.pi / 4
        line(d, [(16 + math.cos(a) * 10, 16 + math.sin(a) * 10), (16 + math.cos(a) * 14, 16 + math.sin(a) * 14)], ORA, 2.4)
    circle(d, 16, 16, 7.5, YEL, ORA, 1.2)

@icon("Camera")
def _(d):
    rect(d, 3, 10, 23, 25, (90, 98, 112), DARK, 2, 1.2)
    poly(d, [(23, 14), (30, 10), (30, 25), (23, 21)], (70, 76, 88), DARK, 1.2)
    circle(d, 9, 7, 3.5, (110, 118, 132), DARK, 1.0); circle(d, 17, 7, 3.5, (110, 118, 132), DARK, 1.0)
    circle(d, 13, 17.5, 3.5, BLUE_L)

@icon("Script")
def _(d):
    doc(d, BLUE)
    for i, w in enumerate([12, 9, 13, 7]):
        line(d, [(10, 13 + i * 4), (10 + w, 13 + i * 4)], BLUE if i % 2 == 0 else BLUE_D, 1.8)

@icon("PythonScript")
def _(d):
    doc(d, YEL)
    rect(d, 10, 12, 18, 20, (60, 120, 200), None, 2)
    rect(d, 14, 17, 22, 25, (250, 200, 50), None, 2)
    circle(d, 12, 14, 0.9, WHITE); circle(d, 20, 23, 0.9, DARK)

@icon("Folder")
def _(d):
    poly(d, [(3, 7), (12, 7), (15, 10), (29, 10), (29, 27), (3, 27)], (230, 170, 60))
    poly(d, [(3, 13), (29, 13), (29, 27), (3, 27)], (250, 200, 90))

@icon("Play")
def _(d): poly(d, [(8, 4), (27, 16), (8, 28)], GREEN, GREEN_D, 1.3)

@icon("Stop")
def _(d): rect(d, 6, 6, 26, 26, RED, RED_D, 3, 1.3)

@icon("Pause")
def _(d):
    rect(d, 7, 5, 13, 27, ORA, ORA_D, 1.5, 1.0); rect(d, 19, 5, 25, 27, ORA, ORA_D, 1.5, 1.0)

@icon("Undo")
def _(d):
    arc(d, 17, 18, 9, 200, 400, BLUE_L, 3)
    poly(d, [(3, 12), (12, 8), (11, 18)], BLUE_L)

@icon("Redo")
def _(d):
    arc(d, 15, 18, 9, 140, 340, BLUE_L, 3)
    poly(d, [(29, 12), (20, 8), (21, 18)], BLUE_L)

@icon("Save")
def _(d):
    rect(d, 4, 4, 28, 28, BLUE, BLUE_D, 2.5, 1.2)
    rect(d, 9, 4, 23, 12, WHITE); rect(d, 18, 6, 21, 10, BLUE_D)
    rect(d, 8, 17, 24, 28, (220, 230, 245))

@icon("Open")
def _(d):
    poly(d, [(3, 7), (12, 7), (15, 10), (26, 10), (26, 14), (3, 14)], (230, 170, 60))
    poly(d, [(7, 14), (30, 14), (25, 27), (3, 27)], (250, 200, 90))
    poly(d, [(3, 14), (7, 14), (3, 27)], (230, 170, 60))

@icon("Import")
def _(d):
    rect(d, 4, 20, 28, 28, None, GRAY, 2, 2.2)
    arrow(d, 16, 3, 16, 21, GREEN, 3, 7)

@icon("Export")
def _(d):
    cube(d, 13, 16, 9, (220, 170, 110), WOOD_D, WOOD)
    arrow(d, 18, 22, 28, 6, BLUE, 3, 7)

@icon("Settings")
def _(d):
    for i in range(8):
        a = i * math.pi / 4
        poly(d, [(16 + math.cos(a - 0.22) * 9, 16 + math.sin(a - 0.22) * 9), (16 + math.cos(a - 0.14) * 14, 16 + math.sin(a - 0.14) * 14),
                 (16 + math.cos(a + 0.14) * 14, 16 + math.sin(a + 0.14) * 14), (16 + math.cos(a + 0.22) * 9, 16 + math.sin(a + 0.22) * 9)], GRAY)
    circle(d, 16, 16, 10, GRAY); circle(d, 16, 16, 4.5, (40, 44, 52))

@icon("Graphics")
def _(d):
    rect(d, 2, 5, 30, 23, DARK, GRAY, 2, 1.6)
    poly(d, [(4, 21), (12, 12), (17, 17), (22, 11), (28, 21)], GREEN)
    circle(d, 9, 10, 2.5, YEL)
    rect(d, 12, 24, 20, 27, GRAY); rect(d, 8, 27, 24, 29, GRAY)

@icon("Code")
def _(d):
    line(d, [(11, 8), (3, 16), (11, 24)], BLUE_L, 2.8)
    line(d, [(21, 8), (29, 16), (21, 24)], BLUE_L, 2.8)
    line(d, [(18, 5), (14, 27)], ORA, 2.6)

@icon("Duplicate")
def _(d):
    rect(d, 4, 4, 20, 20, (150, 160, 176), GRAY_D, 2, 1.2)
    rect(d, 12, 12, 28, 28, (196, 204, 216), GRAY_D, 2, 1.2)
    line(d, [(20, 16), (20, 24)], GREEN_D, 2.4); line(d, [(16, 20), (24, 20)], GREEN_D, 2.4)

@icon("Delete")
def _(d):
    rect(d, 7, 9, 25, 29, RED, RED_D, 2, 1.2)
    rect(d, 4, 6, 28, 9, RED_D, None, 1); rect(d, 12, 3, 20, 6, RED_D, None, 1)
    for x in (12, 16, 20): line(d, [(x, 13), (x, 25)], (255, 190, 190), 1.6)

@icon("Crate")
def _(d):
    cube(d, 16, 15, 12, (220, 170, 110), WOOD_D, WOOD, DARK)
    line(d, [(5.6, 9), (16, 26)], WOOD_D, 1.4); line(d, [(26.4, 9), (16, 26)], (170, 116, 64), 1.4)

@icon("Ball")
def _(d):
    circle(d, 16, 16, 12, ORA, ORA_D, 1.2)
    arc(d, 16, 16, 12, 0, 360, ORA_D, 1)
    line(d, [(4, 16), (28, 16)], ORA_D, 1.3); arc(d, 16, 2, 15, 60, 120, ORA_D, 1.3); arc(d, 16, 30, 15, 240, 300, ORA_D, 1.3)
    circle(d, 11, 10, 2.5, (255, 210, 150))

@icon("Collider")
def _(d):
    s, cx, cy = 12, 16, 15
    h = s * 0.5
    pts = [(cx, cy - s), (cx + s * 0.87, cy - h), (cx + s * 0.87, cy + h), (cx, cy + s), (cx - s * 0.87, cy + h), (cx - s * 0.87, cy - h), (cx, cy - s)]
    line(d, pts, GREEN, 1.8); line(d, [(cx - s * 0.87, cy - h), (cx, cy), (cx + s * 0.87, cy - h)], GREEN, 1.6); line(d, [(cx, cy), (cx, cy + s)], GREEN, 1.6)

@icon("Stats")
def _(d):
    for i, (h, c) in enumerate([(10, BLUE), (18, GREEN), (13, ORA), (23, PUR)]):
        rect(d, 4 + i * 6.5, 28 - h, 9 + i * 6.5, 28, c, None, 1)

@icon("Explorer")
def _(d):
    rect(d, 3, 3, 13, 10, BLUE, None, 1.5)
    line(d, [(8, 10), (8, 25), (16, 25)], GRAY, 1.8); line(d, [(8, 17), (16, 17)], GRAY, 1.8)
    rect(d, 16, 13, 29, 21, GREEN, None, 1.5); rect(d, 16, 21, 29, 29, ORA, None, 1.5)

@icon("Properties")
def _(d):
    rect(d, 3, 3, 29, 29, (60, 66, 78), GRAY, 2, 1.2)
    for i in range(4):
        y = 8 + i * 6
        rect(d, 6, y, 13, y + 3, GRAY, None, 1); rect(d, 15, y, 26, y + 3, BLUE_L if i % 2 == 0 else WHITE, None, 1)

@icon("Toolbox")
def _(d):
    rect(d, 3, 11, 29, 28, RED, RED_D, 2, 1.2)
    rect(d, 11, 5, 21, 11, None, RED_D, 1.5, 2.2)
    rect(d, 3, 15, 29, 18, RED_D); rect(d, 13, 14, 19, 20, GRAY, GRAY_D, 1, 1)

@icon("Output")
def _(d):
    rect(d, 2, 4, 30, 28, DARK, GRAY, 2, 1.4)
    line(d, [(6, 11), (11, 15), (6, 19)], GREEN, 2.2)
    line(d, [(14, 20), (22, 20)], WHITE, 2.0)

@icon("Template")
def _(d):
    rect(d, 3, 3, 29, 29, (60, 66, 78), GRAY, 2, 1.2)
    rect(d, 6, 6, 26, 12, BLUE, None, 1); rect(d, 6, 15, 14, 26, PUR, None, 1); rect(d, 17, 15, 26, 26, TEAL, None, 1)

@icon("Docs")
def _(d):
    poly(d, [(16, 7), (29, 4), (29, 26), (16, 29)], (220, 230, 245), GRAY_D, 1.0)
    poly(d, [(16, 7), (3, 4), (3, 26), (16, 29)], WHITE, GRAY_D, 1.0)
    for i in range(3):
        line(d, [(6, 10 + i * 5), (13, 11.5 + i * 5)], BLUE, 1.3); line(d, [(19, 11.5 + i * 5), (26, 10 + i * 5)], BLUE, 1.3)

@icon("Snap")
def _(d):
    arc(d, 16, 14, 10, 180, 360, RED, 6)
    rect(d, 3, 13, 9, 22, RED); rect(d, 23, 13, 29, 22, RED)
    rect(d, 3, 22, 9, 28, GRAY_L); rect(d, 23, 22, 29, 28, GRAY_L)

@icon("Entity")
def _(d):
    for i in range(12):
        a0 = i * 30
        arc(d, 16, 16, 10, a0, a0 + 18, GRAY, 2.2)
    circle(d, 16, 16, 3, GRAY)

@icon("Model")
def _(d):
    poly(d, [(16, 3), (29, 26), (3, 26)], (120, 200, 255), BLUE_D, 1.4)
    line(d, [(16, 3), (16, 26)], BLUE_D, 1.1); line(d, [(16, 18), (3, 26)], BLUE_D, 1.1); line(d, [(16, 18), (29, 26)], BLUE_D, 1.1)
    for x, y in [(16, 3), (29, 26), (3, 26), (16, 18)]: circle(d, x, y, 1.8, WHITE)

@icon("Workspace")
def _(d):
    circle(d, 16, 16, 13, BLUE, BLUE_D, 1.2)
    poly(d, [(8, 9), (14, 7), (15, 13), (10, 16), (6, 14)], GREEN)
    poly(d, [(17, 17), (24, 15), (26, 21), (20, 27), (16, 22)], GREEN)

@icon("ArrowRight")
def _(d): poly(d, [(11, 7), (23, 16), (11, 25)], GRAY)

@icon("ArrowDown")
def _(d): poly(d, [(7, 11), (25, 11), (16, 23)], GRAY)

@icon("Search")
def _(d):
    circle(d, 13, 13, 8.5, None, GRAY, 3)
    line(d, [(19.5, 19.5), (28, 28)], GRAY, 3.5)

@icon("Plus")
def _(d):
    line(d, [(16, 5), (16, 27)], GREEN, 4); line(d, [(5, 16), (27, 16)], GREEN, 4)

@icon("Close")
def _(d):
    line(d, [(8, 8), (24, 24)], GRAY, 3); line(d, [(24, 8), (8, 24)], GRAY, 3)

@icon("Grid")
def _(d):
    for i in range(4):
        v = 4 + i * 8
        line(d, [(v, 4), (v, 28)], GRAY, 1.4); line(d, [(4, v), (28, v)], GRAY, 1.4)

@icon("Focus")
def _(d):
    for (x, y, dx, dy) in [(4, 4, 1, 1), (28, 4, -1, 1), (4, 28, 1, -1), (28, 28, -1, -1)]:
        line(d, [(x, y + dy * 7), (x, y), (x + dx * 7, y)], WHITE, 2.4)
    circle(d, 16, 16, 4, ORA)

@icon("Group")
def _(d):
    rect(d, 3, 3, 29, 29, None, PUR, 3, 2)
    cube(d, 12, 13, 6, GRAY_L, GRAY_D, GRAY); circle(d, 21, 21, 5, ORA)

@icon("Terrain")
def _(d):
    poly(d, [(2, 26), (11, 10), (16, 17), (22, 7), (30, 26)], GREEN, GREEN_D, 1.2)
    poly(d, [(22, 7), (25, 13), (19, 13)], WHITE)
    rect(d, 2, 26, 30, 29, WOOD)

@icon("Material")
def _(d):
    circle(d, 16, 16, 13, PUR)
    poly(d, [(16, 3), (29, 16), (16, 29)], TEAL)
    circle(d, 16, 16, 13, None, DARK, 1.2)
    circle(d, 11, 10, 3, (230, 220, 255))

@icon("Spawn")
def _(d):
    rect(d, 3, 20, 29, 28, GRAY_D, DARK, 2, 1.2)
    rect(d, 5, 18, 27, 22, GRAY_L, None, 2)
    poly(d, [(16, 3), (22, 13), (10, 13)], GREEN)

@icon("Sound")
def _(d):
    poly(d, [(4, 12), (10, 12), (17, 5), (17, 27), (10, 20), (4, 20)], GRAY_L, GRAY_D, 1.0)
    arc(d, 17, 16, 6, -45, 45, BLUE_L, 2.4); arc(d, 17, 16, 11, -45, 45, BLUE_L, 2.4)

@icon("Warning")
def _(d):
    poly(d, [(16, 3), (30, 28), (2, 28)], YEL, YEL_D, 1.2)
    line(d, [(16, 11), (16, 20)], DARK, 3); circle(d, 16, 24.5, 1.8, DARK)

@icon("Error")
def _(d):
    circle(d, 16, 16, 13, RED, RED_D, 1.2)
    line(d, [(11, 11), (21, 21)], WHITE, 3); line(d, [(21, 11), (11, 21)], WHITE, 3)

@icon("Info")
def _(d):
    circle(d, 16, 16, 13, BLUE, BLUE_D, 1.2)
    line(d, [(16, 14), (16, 23)], WHITE, 3); circle(d, 16, 9.5, 2, WHITE)

@icon("Hub")
def _(d):
    rect(d, 3, 3, 14, 14, BLUE, None, 2.5); rect(d, 18, 3, 29, 14, GREEN, None, 2.5)
    rect(d, 3, 18, 14, 29, ORA, None, 2.5); rect(d, 18, 18, 29, 29, PUR, None, 2.5)

@icon("Diagnostics")
def _(d):
    rect(d, 2, 5, 30, 27, DARK, GRAY, 2, 1.4)
    line(d, [(4, 17), (10, 17), (13, 9), (17, 24), (20, 14), (23, 17), (28, 17)], GREEN, 2.0)

@icon("Tree")
def _(d):
    rect(d, 14, 20, 18, 29, WOOD_D)
    circle(d, 16, 12, 9, GREEN); circle(d, 11, 16, 6, GREEN_D); circle(d, 21, 16, 6, (60, 170, 80)); circle(d, 14, 9, 3, (130, 230, 140))

@icon("House")
def _(d):
    rect(d, 6, 14, 26, 28, (230, 220, 200), DARK, 0, 1.0)
    poly(d, [(3, 15), (16, 4), (29, 15)], RED, RED_D, 1.2)
    rect(d, 13, 19, 19, 28, WOOD_D); rect(d, 8.5, 17, 12, 20.5, BLUE_L)

@icon("Check")
def _(d): line(d, [(6, 17), (13, 24), (26, 8)], WHITE, 4)

@icon("Lock")
def _(d):
    rect(d, 6, 14, 26, 29, YEL, YEL_D, 2, 1.2)
    rect(d, 10, 4, 22, 18, None, GRAY, 5, 2.6)
    circle(d, 16, 21, 2, YEL_D)

@icon("Eye")
def _(d):
    poly(d, [(2, 16), (9, 9), (16, 7), (23, 9), (30, 16), (23, 23), (16, 25), (9, 23)], WHITE, GRAY_D, 1.2)
    circle(d, 16, 16, 5.5, BLUE); circle(d, 16, 16, 2.5, DARK)

@icon("Refresh")
def _(d):
    arc(d, 16, 16, 10, 30, 300, GREEN, 3)
    poly(d, [(27, 8), (27, 18), (18, 13)], GREEN)

# ---- Unreal-style monochrome icons -------------------------------------------
# Drawn in white so the UI can tint them (light gray normally, white on hover,
# blue when active), with color only where Unreal uses it (play, add, folders).
M = (255, 255, 255)
SW = 2.4    # stroke width on the 32-unit grid (~1.2 px at 16 px)

def mline(d, pts, w=SW): line(d, pts, M, w)
def mrect(d, x0, y0, x1, y1, r=2, w=SW): rect(d, x0, y0, x1, y1, None, M, r, w)
def mcircle(d, cx, cy, r, w=SW): circle(d, cx, cy, r, None, M, w)
def mcube(d, cx, cy, s, w=SW):
    h = s * 0.5; k = s * 0.87
    mline(d, [(cx, cy - s), (cx + k, cy - h), (cx + k, cy + h), (cx, cy + s), (cx - k, cy + h), (cx - k, cy - h), (cx, cy - s)], w)
    mline(d, [(cx - k, cy - h), (cx, cy), (cx + k, cy - h)], w)
    mline(d, [(cx, cy), (cx, cy + s)], w)

@icon("Floppy")
def _(d):
    mline(d, [(6, 5), (22, 5), (27, 10), (27, 27), (5, 27), (5, 6)])
    mrect(d, 10, 5, 21, 11, 1)
    mrect(d, 9, 17, 23, 27, 1)

@icon("BrowseFolder")
def _(d):
    mline(d, [(4, 26), (4, 7), (12, 7), (15, 10), (26, 10), (26, 15)])
    mline(d, [(4, 26), (15, 26)])
    mcircle(d, 21, 20, 4.5)
    mline(d, [(24.5, 23.5), (28.5, 27.5)], 2.8)

@icon("SelectMode")
def _(d):
    mcube(d, 20, 17, 8)
    poly(d, [(4, 4), (4, 19), (8, 15.5), (11, 22), (14, 20.5), (11, 14.5), (16, 14.5)], M)

@icon("QuickAdd")
def _(d):
    mcube(d, 14, 17, 10)
    circle(d, 24, 8, 6.5, (139, 194, 74))
    line(d, [(24, 4.6), (24, 11.4)], (20, 20, 20), 2.2); line(d, [(20.6, 8), (27.4, 8)], (20, 20, 20), 2.2)

@icon("PlayGreen")
def _(d): poly(d, [(8, 4), (27, 16), (8, 28)], (139, 194, 74))

@icon("StepFrame")
def _(d):
    poly(d, [(6, 6), (21, 16), (6, 26)], M)
    rect(d, 22, 6, 26, 26, M)

@icon("StopSquare")
def _(d): rect(d, 7, 7, 25, 25, M, None, 2)

@icon("PauseBars")
def _(d):
    rect(d, 8, 6, 13, 26, M, None, 1); rect(d, 19, 6, 24, 26, M, None, 1)

@icon("Kebab")
def _(d):
    for y in (8, 16, 24): circle(d, 16, y, 2.4, M)

@icon("Platforms")
def _(d):
    mrect(d, 3, 9, 29, 25, 7)
    mline(d, [(10, 14), (10, 20)]); mline(d, [(7, 17), (13, 17)])
    circle(d, 21, 15, 1.8, M); circle(d, 24, 19, 1.8, M)

@icon("Gear")
def _(d):
    import math as _m
    pts = []
    for i in range(16):
        a = i * _m.pi / 8
        r = 13 if i % 2 == 0 else 10
        pts.append((16 + _m.cos(a) * r, 16 + _m.sin(a) * r))
    poly(d, pts, None, M, SW)
    mcircle(d, 16, 16, 4.5)

@icon("Cursor")
def _(d): poly(d, [(9, 4), (9, 25), (14, 20.5), (18, 28.5), (21.5, 27), (17.5, 19), (24, 19)], M)

@icon("MoveArrows")
def _(d):
    for (x, y) in [(16, 3), (16, 29), (3, 16), (29, 16)]: arrow(d, 16, 16, x, y, M, 2.4, 6)

@icon("RotateArc")
def _(d):
    arc(d, 16, 16, 11, 160, 470, M, 2.6)
    poly(d, [(3, 13), (11, 13), (6.5, 20)], M)

@icon("ScaleBox")
def _(d):
    mrect(d, 4, 4, 28, 28, 2)
    rect(d, 4, 17, 15, 28, M, None, 1)
    arrow(d, 17, 15, 26, 6, M, 2.4, 6)

@icon("Globe")
def _(d):
    mcircle(d, 16, 16, 12)
    d.ellipse(p(11, 4, 21, 28), outline=M, width=W(SW))
    mline(d, [(4.5, 12), (27.5, 12)]); mline(d, [(4.5, 20), (27.5, 20)])

@icon("SurfaceSnap")
def _(d):
    mline(d, [(4, 26), (28, 26)])
    arc(d, 16, 16, 8, 180, 360, M, 2.4)
    arrow(d, 16, 6, 16, 21, M, 2.4, 5)

@icon("GridSnap")
def _(d):
    for v in (5, 12, 19, 26):
        mline(d, [(v, 4), (v, 28)], 1.8); mline(d, [(4, v), (28, v)], 1.8)

@icon("AngleSnap")
def _(d):
    mline(d, [(5, 27), (27, 27)]); mline(d, [(5, 27), (21, 7)])
    arc(d, 5, 27, 12, 308, 360, M, 2.2)

@icon("ScaleSnap")
def _(d):
    mrect(d, 4, 12, 20, 28, 1.5)
    arrow(d, 13, 19, 27, 5, M, 2.4, 6)

@icon("ViewCamera")
def _(d):
    mrect(d, 3, 9, 21, 24, 2)
    poly(d, [(21, 13), (29, 8.5), (29, 24.5), (21, 20)], M)

@icon("LitSphere")
def _(d):
    circle(d, 16, 16, 12, (90, 90, 90)); circle(d, 13.5, 13.5, 8.5, (190, 190, 190)); circle(d, 11.5, 11.5, 3.5, M)

@icon("Visible")
def _(d):
    # Two lid arcs through the eye corners (3,16) and (29,16), pupil in the middle.
    arc(d, 16, 22.56, 14.56, 206.8, 333.2, M, SW)
    arc(d, 16, 9.44, 14.56, 26.8, 153.2, M, SW)
    circle(d, 16, 16, 4.6, M)

@icon("Hamburger")
def _(d):
    for y in (8, 16, 24): mline(d, [(5, y), (27, y)], 2.6)

@icon("Layout")
def _(d):
    mrect(d, 4, 4, 28, 28, 2)
    mline(d, [(16, 4), (16, 28)]); mline(d, [(4, 16), (28, 16)])

@icon("Speed")
def _(d):
    arc(d, 16, 19, 12, 180, 360, M, 2.4)
    arrow(d, 16, 19, 23, 11, M, 2.4, 5)
    circle(d, 16, 19, 2.4, M)

@icon("Filter")
def _(d): poly(d, [(4, 6), (28, 6), (18.5, 17), (18.5, 27), (13.5, 24), (13.5, 17)], None, M, SW)

@icon("Magnifier")
def _(d):
    mcircle(d, 13, 13, 8)
    mline(d, [(19, 19), (27, 27)], 3.0)

@icon("AddFolder")
def _(d):
    mline(d, [(4, 26), (4, 7), (12, 7), (15, 10), (27, 10), (27, 26), (4, 26)])
    mline(d, [(15.5, 14), (15.5, 23)]); mline(d, [(11, 18.5), (20, 18.5)])

@icon("Star")
def _(d):
    import math as _m
    pts = []
    for i in range(10):
        a = -_m.pi / 2 + i * _m.pi / 5
        r = 13 if i % 2 == 0 else 5.5
        pts.append((16 + _m.cos(a) * r, 17 + _m.sin(a) * r))
    poly(d, pts, M)

@icon("Pin")
def _(d):
    poly(d, [(11, 4), (21, 4), (19, 13), (23, 18), (9, 18), (13, 13)], M)
    mline(d, [(16, 18), (16, 29)])

@icon("Unlock")
def _(d):
    rect(d, 6, 15, 26, 29, M, None, 2)
    arc(d, 12, 11, 6, 180, 360, M, 2.6)
    mline(d, [(18, 11), (18, 15)], 2.6)

@icon("Reset")
def _(d):
    arc(d, 17, 17, 9, 200, 470, M, 2.4)
    poly(d, [(3, 13), (12, 12), (8, 20)], M)

@icon("Cube")
def _(d): mcube(d, 16, 16, 12)

@icon("BulbMono")
def _(d):
    mcircle(d, 16, 12, 8)
    mline(d, [(12, 19), (13, 24), (19, 24), (20, 19)])
    mline(d, [(13, 28), (19, 28)])

@icon("SunMono")
def _(d):
    import math as _m
    mcircle(d, 16, 16, 6)
    for i in range(8):
        a = i * _m.pi / 4
        mline(d, [(16 + _m.cos(a) * 10, 16 + _m.sin(a) * 10), (16 + _m.cos(a) * 14, 16 + _m.sin(a) * 14)])

@icon("CameraMono")
def _(d):
    mrect(d, 4, 11, 22, 25, 2)
    poly(d, [(22, 15), (29, 11), (29, 25), (22, 21)], None, M, SW)
    mcircle(d, 9, 7, 3.2); mcircle(d, 17, 7, 3.2)

@icon("FolderColor")
def _(d):
    poly(d, [(3, 7), (12, 7), (15, 10), (29, 10), (29, 27), (3, 27)], (182, 143, 85))
    poly(d, [(3, 13), (29, 13), (29, 27), (3, 27)], (205, 166, 104))

@icon("Level")
def _(d):
    poly(d, [(3, 27), (12, 11), (17, 19), (21, 14), (29, 27)], (240, 150, 40))

@icon("ScriptMono")
def _(d):
    mline(d, [(7, 4), (20, 4), (26, 10), (26, 28), (7, 28), (7, 4)])
    mline(d, [(20, 4), (20, 10), (26, 10)])
    mline(d, [(11, 16), (22, 16)], 2); mline(d, [(11, 21), (19, 21)], 2)

@icon("EmptyActor")
def _(d):
    mcircle(d, 16, 16, 11)
    circle(d, 16, 16, 3, M)

@icon("TriggerBox")
def _(d):
    for x0, y0, x1, y1 in [(4, 4, 11, 4), (21, 4, 28, 4), (4, 28, 11, 28), (21, 28, 28, 28), (4, 4, 4, 11), (4, 21, 4, 28), (28, 4, 28, 11), (28, 21, 28, 28)]:
        mline(d, [(x0, y0), (x1, y1)])
    mline(d, [(14, 4), (18, 4)]); mline(d, [(14, 28), (18, 28)]); mline(d, [(4, 14), (4, 18)]); mline(d, [(28, 14), (28, 18)])

@icon("PhysicsBall")
def _(d):
    mcircle(d, 16, 16, 12)
    arc(d, 16, 16, 7, 200, 280, M, 2.2)

@icon("SphereMono")
def _(d):
    mcircle(d, 16, 16, 12)
    d.ellipse(p(4, 12, 28, 20), outline=M, width=W(1.8))

@icon("PlaneMono")
def _(d): poly(d, [(3, 22), (13, 10), (29, 10), (19, 22)], None, M, SW)

@icon("SpawnMono")
def _(d):
    mline(d, [(9, 4), (9, 28)], 2.6)
    poly(d, [(10, 5), (25, 9.5), (10, 14)], M)
    d.ellipse(p(4, 25, 20, 31), outline=M, width=W(2.0))

@icon("MeshMono")
def _(d):
    poly(d, [(16, 3), (28, 10), (28, 23), (16, 29), (4, 23), (4, 10)], None, M, SW)
    mline(d, [(4, 10), (16, 16), (28, 10)], 2.0); mline(d, [(16, 16), (16, 29)], 2.0)
    mline(d, [(10, 6.5), (22, 25.5)], 1.6)

@icon("ContentDrawer")
def _(d):
    mline(d, [(3, 25), (3, 6), (11, 6), (14, 9), (25, 9), (25, 13)])
    mline(d, [(3, 25), (8, 14), (29, 14), (24, 25), (3, 25)])

@icon("OutputLog")
def _(d):
    mrect(d, 5, 4, 27, 28, 2)
    mline(d, [(10, 11), (22, 11)], 2); mline(d, [(10, 16), (22, 16)], 2); mline(d, [(10, 21), (17, 21)], 2)

@icon("Console")
def _(d):
    mrect(d, 3, 6, 29, 26, 2)
    mline(d, [(8, 12), (13, 16), (8, 20)], 2.4); mline(d, [(15, 21), (23, 21)], 2.4)

@icon("DetailsPencil")
def _(d):
    poly(d, [(21, 4), (28, 11), (12, 27), (4, 28), (5, 20)], None, M, SW)
    mline(d, [(18, 7), (25, 14)], 2.0)

@icon("OutlinerList")
def _(d):
    for y in (8, 16, 24):
        rect(d, 4, y - 2, 8, y + 2, M, None, 1)
        mline(d, [(12, y), (28, y)])

@icon("PlaceActors")
def _(d):
    mcube(d, 13, 18, 9.5)
    mline(d, [(25, 3), (25, 13)], 2.6); mline(d, [(20, 8), (30, 8)], 2.6)

@icon("Tiles")
def _(d):
    for x in (4, 18):
        for y in (4, 18): rect(d, x, y, x + 10, y + 10, M, None, 1.5)

@icon("CaretDown")
def _(d): poly(d, [(7, 11), (25, 11), (16, 22)], M)

@icon("CaretRight")
def _(d): poly(d, [(11, 7), (22, 16), (11, 25)], M)

@icon("CaretLeft")
def _(d): poly(d, [(21, 7), (10, 16), (21, 25)], M)

@icon("CaretUp")
def _(d): poly(d, [(7, 21), (25, 21), (16, 10)], M)

@icon("Clock")
def _(d):
    mcircle(d, 16, 16, 12)
    mline(d, [(16, 9), (16, 16), (21, 19)])

@icon("Shapes")
def _(d):
    mcircle(d, 11, 11, 7)
    mrect(d, 15, 15, 28, 28, 1)

@icon("Flag")
def _(d):
    mline(d, [(9, 4), (9, 28)], 2.6)
    poly(d, [(10, 5), (25, 9.5), (10, 14)], None, M, SW)

@icon("SaveAll")
def _(d):
    mline(d, [(9, 3), (23, 3), (28, 8), (28, 22)])
    mline(d, [(4, 9), (18, 9), (23, 14), (23, 29), (4, 29), (4, 9)])
    mrect(d, 8, 21, 19, 29, 1, 2.0)

@icon("ImportArrow")
def _(d):
    mline(d, [(4, 20), (4, 28), (28, 28), (28, 20)])
    arrow(d, 16, 3, 16, 22, M, 2.4, 6)

@icon("PlusMono")
def _(d):
    mline(d, [(16, 5), (16, 27)], 3); mline(d, [(5, 16), (27, 16)], 3)

@icon("AddGreen")
def _(d):
    line(d, [(16, 5), (16, 27)], (139, 194, 74), 3.6); line(d, [(5, 16), (27, 16)], (139, 194, 74), 3.6)

@icon("CloseMono")
def _(d):
    mline(d, [(8, 8), (24, 24)], 2.6); mline(d, [(24, 8), (8, 24)], 2.6)

@icon("UndoMono")
def _(d):
    arc(d, 18, 18, 9, 180, 450, M, 2.4)
    poly(d, [(3, 18), (14, 18), (9, 11)], M)

@icon("RedoMono")
def _(d):
    arc(d, 14, 18, 9, 90, 360, M, 2.4)
    poly(d, [(29, 18), (18, 18), (23, 11)], M)

@icon("DuplicateMono")
def _(d):
    mrect(d, 4, 10, 20, 28, 2)
    mline(d, [(11, 4), (28, 4), (28, 21)])

@icon("TrashMono")
def _(d):
    mline(d, [(5, 8), (27, 8)])
    mline(d, [(12, 8), (13, 4), (19, 4), (20, 8)], 2)
    mline(d, [(8, 8), (9.5, 28), (22.5, 28), (24, 8)])

@icon("ExportBox")
def _(d):
    mline(d, [(4, 14), (4, 28), (28, 28), (28, 14)])
    arrow(d, 16, 22, 16, 3, M, 2.4, 6)

@icon("GroupMono")
def _(d):
    mrect(d, 3, 3, 29, 29, 3, 1.8)
    mrect(d, 8, 8, 16, 16, 1, 2.0)
    mrect(d, 16, 16, 24, 24, 1, 2.0)

@icon("FocusMono")
def _(d):
    for (x0, y0, dx, dy) in [(4, 4, 1, 1), (28, 4, -1, 1), (4, 28, 1, -1), (28, 28, -1, -1)]:
        mline(d, [(x0, y0 + dy * 7), (x0, y0), (x0 + dx * 7, y0)])
    mcircle(d, 16, 16, 4)

@icon("StatsMono")
def _(d):
    rect(d, 5, 18, 10, 28, M, None, 1); rect(d, 13.5, 10, 18.5, 28, M, None, 1); rect(d, 22, 4, 27, 28, M, None, 1)

@icon("InfoMono")
def _(d):
    mcircle(d, 16, 16, 12)
    circle(d, 16, 10, 1.9, M); mline(d, [(16, 15), (16, 23)], 2.8)

@icon("PythonMono")
def _(d):
    mline(d, [(7, 4), (20, 4), (26, 10), (26, 28), (7, 28), (7, 4)])
    mline(d, [(11, 14), (15, 18), (11, 22)], 2); mline(d, [(17, 22), (22, 22)], 2)

@icon("WorldMono")
def _(d):
    mline(d, [(3, 24), (11, 13), (16, 19), (21, 12), (29, 24), (3, 24)])
    mcircle(d, 23, 7, 2.6)

# ---- build --------------------------------------------------------------------
def main():
    rows = (len(ICONS) + COLS - 1) // COLS
    atlas = Image.new("RGBA", (COLS * CELL, rows * CELL), (0, 0, 0, 0))
    for i, (name, fn) in enumerate(ICONS):
        img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
        fn(ImageDraw.Draw(img))
        img = img.resize((CELL, CELL), Image.LANCZOS)
        atlas.paste(img, ((i % COLS) * CELL, (i // COLS) * CELL))

    root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    atlas.save(os.path.join(os.path.dirname(os.path.abspath(__file__)), "icons_preview.png"))

    # RLE: 0x00 n = n transparent pixels; 0x01 r g b a = one pixel.
    px = list(atlas.get_flattened_data()) if hasattr(atlas, 'get_flattened_data') else list(atlas.getdata())
    out = bytearray(); i = 0
    while i < len(px):
        if px[i][3] == 0:
            n = 0
            while i < len(px) and px[i][3] == 0 and n < 255: n += 1; i += 1
            out += bytes([0, n])
        else:
            r, g, b, a = px[i]; out += bytes([1, r, g, b, a]); i += 1
    b64 = base64.b64encode(bytes(out)).decode()
    chunks = [b64[k:k + 12000] for k in range(0, len(b64), 12000)]
    lines = ["#pragma once", "// GENERATED by Tools/Icons/make_icons.py - do not edit.",
             "// Editor icon atlas: RGBA, run-length encoded (0x00 n = n clear pixels,",
             "// 0x01 r g b a = one pixel), base64.", "", "namespace Lapis::IconData {", "",
             f"constexpr int Cell = {CELL};", f"constexpr int Columns = {COLS};",
             f"constexpr int AtlasWidth = {COLS * CELL};", f"constexpr int AtlasHeight = {rows * CELL};",
             f"constexpr int ChunkCount = {len(chunks)};", "inline const char* const Chunks[] = {"]
    for c in chunks:
        lines.append("    \"" + "\"\n    \"".join(c[k:k + 120] for k in range(0, len(c), 120)) + "\",")
    lines += ["};", "", "} // namespace Lapis::IconData", ""]
    with open(os.path.join(root, "Engine/Source/Lapis/UI/IconData.h"), "w") as f: f.write("\n".join(lines))

    enum = ["#pragma once", "// GENERATED by Tools/Icons/make_icons.py - do not edit.", "", "namespace Lapis {", "",
            "enum class Icon : int {"]
    enum += [f"    {name} = {i}," for i, (name, _) in enumerate(ICONS)]
    enum += ["    Count", "};", "", "} // namespace Lapis", ""]
    with open(os.path.join(root, "Engine/Source/Lapis/UI/Icons.h"), "w") as f: f.write("\n".join(enum))
    print(f"{len(ICONS)} icons, atlas {COLS * CELL}x{rows * CELL}, encoded {len(b64)} chars in {len(chunks)} chunks")

if __name__ == "__main__":
    main()
