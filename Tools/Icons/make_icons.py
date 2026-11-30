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
