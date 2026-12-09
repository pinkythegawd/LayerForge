# LayerForge - icon sheet generator
# Copyright (c) 2024 MikePinku - MIT License
#
# Regenerates data/icons.bin: a 128x32 raw RGBA8 sheet holding 16 hand-drawn
# 16x16 glyphs (8 columns x 2 rows) in the app's "Electric" palette. The bin
# is compiled into the .3dsx/.cia by the Makefile (bin2s) and uploaded as a
# linear GPU_RGBA8 texture at startup (RGBA8 is a PICA linear format, so no
# swizzling is needed).
#
# Usage:  python tools/gen_icons.py     (run from the repository root)
#
# Glyph order (must match the IconId enum in include/ui.hpp):
#   0 Search   1 Folder    2 Cart     3 Gear
#   4 Info     5 Check     6 Cross    7 Plus
#   8 Trash    9 Warn     10 Refresh 11 Back
#  12 Sd      13 List     14 Download 15 Dot

import struct
import zlib

IW = 16  # icon edge size in pixels
COLS, ROWS = 8, 2
SHEET_W, SHEET_H = IW * COLS, IW * ROWS

# ---- palette (matches theme:: constants in ui.hpp) ----
C = {
 '.': None,
 'W': (244, 246, 250),   # TEXT
 'G': (154, 163, 181),   # TEXT_DIM
 'D': (70, 76, 95),      # dark outline
 'P': (255, 62, 138),    # ACCENT
 'K': (46, 229, 157),    # MINT
 'Y': (255, 176, 32),    # AMBER
 'p': (163, 42, 87),     # dim pink
}

sheet = [[None] * SHEET_W for _ in range(SHEET_H)]
ox = oy = 0

def put(px, py, ch):
    if 0 <= px < IW and 0 <= py < IW:
        sheet[oy + py][ox + px] = C[ch]

def hline(x0, x1, y, ch):
    for x in range(x0, x1 + 1):
        put(x, y, ch)

def vline(x, y0, y1, ch):
    for y in range(y0, y1 + 1):
        put(x, y, ch)

def rect(x0, y0, x1, y1, ch):
    hline(x0, x1, y0, ch); hline(x0, x1, y1, ch)
    vline(x0, y0, y1, ch); vline(x1, y0, y1, ch)

def fill(x0, y0, x1, y1, ch):
    for y in range(y0, y1 + 1):
        hline(x0, x1, y, ch)

def line(x0, y0, x1, y1, ch, thick=1):
    n = max(abs(x1 - x0), abs(y1 - y0))
    for i in range(n + 1):
        t = i / max(1, n)
        fx = x0 + (x1 - x0) * t
        fy = y0 + (y1 - y0) * t
        for dy in range(thick):
            for dx in range(thick):
                put(int(fx) + dx, int(fy) + dy, ch)

def disc(cx, cy, r, ch):
    for y in range(int(cy - r) - 1, int(cy + r) + 2):
        for x in range(int(cx - r) - 1, int(cx + r) + 2):
            if (x + 0.5 - cx) ** 2 + (y + 0.5 - cy) ** 2 <= r * r:
                put(x, y, ch)

def ring(cx, cy, r, ch, t=1.4):
    for y in range(int(cy - r - t) - 1, int(cy + r + t) + 2):
        for x in range(int(cx - r - t) - 1, int(cx + r + t) + 2):
            d = ((x + 0.5 - cx) ** 2 + (y + 0.5 - cy) ** 2) ** 0.5
            if r - t <= d <= r + t:
                put(x, y, ch)

# =====================================================================
ox, oy = 0, 0
# Icon 0: SEARCH - magnifier
# =====================================================================
ring(6.5, 6.5, 4.4, 'W')
line(10, 10, 13, 13, 'W', 2)
put(5, 5, 'p')

# =====================================================================
ox, oy = 16, 0
# Icon 1: FOLDER
# =====================================================================
vline(1, 4, 13, 'p'); vline(14, 4, 13, 'p'); hline(2, 13, 14, 'p')
hline(2, 5, 3, 'p'); vline(1, 3, 4, 'p')
fill(2, 5, 13, 13, 'P')
hline(2, 5, 4, 'P')
hline(3, 12, 6, 'p')

# =====================================================================
ox, oy = 32, 0
# Icon 2: CART - game card
# =====================================================================
vline(2, 1, 14, 'D'); vline(13, 1, 14, 'D'); hline(2, 13, 1, 'D'); hline(2, 13, 14, 'D')
fill(3, 2, 12, 13, 'W')
fill(4, 3, 11, 7, 'G')
hline(4, 11, 10, 'P')
hline(4, 8, 12, 'G')

# =====================================================================
ox, oy = 48, 0
# Icon 3: GEAR
# =====================================================================
ring(7.5, 7.5, 3.8, 'G')
fill(7, 1, 8, 3, 'W'); fill(7, 12, 8, 14, 'W')
fill(1, 7, 3, 8, 'W'); fill(12, 7, 14, 8, 'W')
fill(3, 3, 4, 4, 'W'); fill(11, 3, 12, 4, 'W')
fill(3, 11, 4, 12, 'W'); fill(11, 11, 12, 12, 'W')
disc(7.5, 7.5, 1.2, 'G')

# =====================================================================
ox, oy = 64, 0
# Icon 4: INFO
# =====================================================================
ring(7.5, 7.5, 5.4, 'G', 1.2)
fill(7, 4, 8, 5, 'W')
fill(7, 7, 8, 11, 'W')

# =====================================================================
ox, oy = 80, 0
# Icon 5: CHECK
# =====================================================================
line(2, 8, 6, 12, 'K', 2)
line(6, 12, 13, 4, 'K', 2)
put(2, 9, 'p'); put(13, 3, 'p')

# =====================================================================
ox, oy = 96, 0
# Icon 6: CROSS
# =====================================================================
line(3, 3, 12, 12, 'P', 2)
line(12, 3, 3, 12, 'P', 2)
put(3, 4, 'p'); put(12, 4, 'p'); put(4, 12, 'p'); put(11, 12, 'p')

# =====================================================================
ox, oy = 112, 0
# Icon 7: PLUS
# =====================================================================
fill(7, 2, 8, 13, 'P')
fill(2, 7, 13, 8, 'P')

# =====================================================================
ox, oy = 0, 16
# Icon 8: TRASH
# =====================================================================
fill(6, 1, 9, 2, 'W')
fill(2, 3, 13, 4, 'W')
fill(4, 5, 11, 13, 'G')
fill(5, 6, 10, 12, '.')
vline(6, 6, 12, 'G'); vline(9, 6, 12, 'G')
hline(4, 11, 13, 'D')
vline(4, 5, 13, 'W'); vline(11, 5, 13, 'W')

# =====================================================================
ox, oy = 16, 16
# Icon 9: WARN - triangle
# =====================================================================
for i, y in enumerate(range(4, 12)):
    half = i // 2
    hline(7 - half - (0 if i < 2 else 1), 8 + half + (0 if i < 2 else 1), y, 'Y')
hline(2, 13, 12, 'Y')
hline(4, 11, 11, 'Y')
hline(5, 10, 10, 'Y')
hline(6, 9, 9, 'Y')
hline(6, 9, 8, 'Y')
fill(7, 7, 8, 9, 'D')
fill(7, 10, 8, 10, 'D')

# =====================================================================
ox, oy = 32, 16
# Icon 10: REFRESH
# =====================================================================
ring(7.5, 7.5, 5.0, 'W', 1.5)
fill(6, 1, 9, 2, '.')   # gaps in the ring
fill(6, 13, 9, 14, '.')
fill(9, 2, 11, 3, 'K'); put(11, 3, 'K'); put(9, 3, 'K')
fill(4, 12, 6, 13, 'K'); put(4, 12, 'K'); put(6, 12, 'K')

# =====================================================================
ox, oy = 48, 16
# Icon 11: BACK - left arrow
# =====================================================================
fill(6, 7, 14, 8, 'W')
line(7, 7, 11, 3, 'W', 2)
line(7, 8, 11, 12, 'W', 2)
put(6, 7, 'W'); put(6, 8, 'W')

# =====================================================================
ox, oy = 64, 16
# Icon 12: SD card (cut top-left corner + contact pins)
# =====================================================================
hline(6, 12, 1, 'W'); hline(4, 12, 2, 'W')
fill(3, 3, 12, 13, 'W')
vline(3, 3, 13, 'D'); vline(12, 1, 13, 'D')
hline(3, 12, 13, 'D')
for i in range(4, 7):   # slanted top-left edge
    put(2 + (i - 3), i, 'D')
vline(5, 3, 5, 'G'); vline(7, 3, 5, 'G'); vline(9, 3, 5, 'G'); vline(11, 3, 5, 'G')
hline(4, 11, 12, 'G')

# =====================================================================
ox, oy = 80, 16
# Icon 13: LIST
# =====================================================================
for row in (3, 7, 11):
    fill(4, row, 14, row + 1, 'G')
    fill(1, row, 2, row + 1, 'P')

# =====================================================================
ox, oy = 96, 16
# Icon 14: DOWNLOAD (import from SD)
# =====================================================================
fill(7, 1, 8, 9, 'P')
line(3, 6, 7, 11, 'P', 2)
line(11, 6, 7, 11, 'P', 2)
fill(3, 13, 12, 14, 'G')

# =====================================================================
ox, oy = 112, 16
# Icon 15: DOT - spinner dot
# =====================================================================
disc(7.5, 7.5, 4.2, 'P')
disc(7.5, 7.5, 2.0, 'p')

# =====================================================================
# assemble raw RGBA8 sheet
# =====================================================================
raw = bytearray()
for y in range(SHEET_H):
    for x in range(SHEET_W):
        c = sheet[y][x]
        raw += bytes((0, 0, 0, 0)) if c is None else bytes((c[0], c[1], c[2], 255))

with open("data/icons.bin", "wb") as f:
    f.write(bytes(raw))
print(f"data/icons.bin written: {len(raw)} bytes ({COLS * ROWS} glyphs of {IW}x{IW})")
