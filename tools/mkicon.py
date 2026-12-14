#!/usr/bin/env python3
"""Make amiga/IlaMED.info: a 4-colour Workbench tool icon (old-style planar
DiskObject, readable by every AmigaOS from 1.3 to 3.2) with the name IlaMED.

Colours are the standard Workbench 2/3 pens: 0 grey (background), 1 black,
2 white, 3 blue. The selected image swaps black/white for the "pressed" look.
usage: mkicon.py [out.info] [preview.png] [tool type...]
famios/IlaMED.info is made with the tool type "(SCREEN=WB)": off while it is in brackets.
License: GPL-2.0-or-later
"""
import struct, sys

W, H = 62, 31

# 5x7 bold-ish glyphs, '#' = ink
GLYPHS = {
    'I': ["###", ".#.", ".#.", ".#.", ".#.", ".#.", "###"],
    'l': ["##.", ".#.", ".#.", ".#.", ".#.", ".#.", "###"],
    'a': ["....", "....", "###.", "...#", ".###", "#..#", ".###"],
    'M': ["#...#", "##.##", "#.#.#", "#.#.#", "#...#", "#...#", "#...#"],
    'E': ["####", "#...", "#...", "###.", "#...", "#...", "####"],
    'D': ["###.", "#..#", "#..#", "#..#", "#..#", "#..#", "###."],
}


def draw():
    px = [[0] * W for _ in range(H)]

    def put(x, y, c):
        if 0 <= x < W and 0 <= y < H:
            px[y][x] = c

    def rect(x0, y0, x1, y1, c):
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                put(x, y, c)

    # window: blue title bar, white/black bevel (OctaMED-like panel)
    rect(0, 0, W - 1, H - 1, 1)                 # black outer edge
    rect(0, 0, W - 2, H - 2, 2)                 # white top-left light
    rect(1, 1, W - 2, H - 2, 0)                 # grey face
    rect(1, 1, W - 2, 4, 3)                     # title bar
    for x in range(3, 8, 2):                    # close / depth gadgets
        put(x, 2, 2); put(x, 3, 2)
    for x in range(W - 9, W - 3):
        put(x, 2, 2)
    # name, 2x vertical (bold, readable at Workbench size), blue shadow
    text = "IlaMED"
    x = 6
    for ch in text:
        g = GLYPHS[ch]
        for gy, row in enumerate(g):
            for gx, c in enumerate(row):
                if c == '#':
                    for dy in (0, 1):
                        put(x + gx + 1, 7 + gy * 2 + dy + 1, 3)   # shadow
        for gy, row in enumerate(g):
            for gx, c in enumerate(row):
                if c == '#':
                    for dy in (0, 1):
                        put(x + gx, 7 + gy * 2 + dy, 1)
        x += len(g[0]) + 2
    # a note on the right, like the tracker's note column
    nx, ny = 52, 8
    for y in range(ny, ny + 10):
        put(nx + 3, y, 1)                       # stem
    for y in range(ny, ny + 3):
        put(nx + 4, y + 1, 1); put(nx + 5, y + 2, 1)   # flag
    rect(nx, ny + 9, nx + 3, ny + 11, 1)        # head
    put(nx, ny + 9, 0); put(nx + 3, ny + 11, 0)
    # pattern rows at the bottom: "C-3 1" style blue dashes
    for i, y in enumerate((24, 27)):
        for col in range(4):
            x0 = 4 + col * 14
            rect(x0, y, x0 + 4, y + 1, 3 if (i + col) % 2 == 0 else 1)
            rect(x0 + 6, y, x0 + 8, y + 1, 1)
    return px


def selected(px):
    swap = {0: 0, 1: 2, 2: 1, 3: 3}
    out = [[swap[c] for c in row] for row in px]
    # pressed: the blue title bar turns to black, the face stays
    for y in range(1, 5):
        for x in range(1, W - 1):
            if px[y][x] == 3:
                out[y][x] = 1
    return out


def planes(px):
    words = (W + 15) // 16
    data = b''
    for bit in (0, 1):
        for row in px:
            v = 0
            for x in range(words * 16):
                c = row[x] if x < W else 0
                v = (v << 1) | ((c >> bit) & 1)
            data += v.to_bytes(words * 2, 'big')
    return data


def image_struct(px):
    # struct Image: LeftEdge, TopEdge, Width, Height, Depth, ImageData(ptr), PlanePick, PlaneOnOff, NextImage
    return struct.pack('>hhhhhIBBI', 0, 0, W, H, 2, 1, 3, 0, 0) + planes(px)


def info(normal, sel, types=()):
    gadget = struct.pack('>IhhhhHHHIIIIIHI',
                         0, 0, 0, W, H + 1,
                         0x0006,            # GFLG_GADGIMAGE | GFLG_GADGHIMAGE (second image)
                         0x0003,            # RELVERIFY | GADGIMMEDIATE
                         0x0001,            # BOOLGADGET
                         1, 1, 0, 0, 0,     # GadgetRender, SelectRender (present), text, mutex, special
                         0, 1)              # GadgetID, UserData = 1 (OS 2.x icon revision)
    disk = struct.pack('>HH', 0xE310, 1) + gadget + struct.pack('>BBIIiiIII',
                       3, 0,                # WBTOOL
                       0, 1 if types else 0,    # no default tool; tool types after the images
                       -0x80000000, -0x80000000,   # NO_ICON_POSITION
                       0, 0, 200000)        # drawer data, tool window, stack
    tail = b''
    if types:
        tail = struct.pack('>I', 4 * (len(types) + 1))
        for t in types:
            t = t.encode('latin-1') + b'\0'
            tail += struct.pack('>I', len(t)) + t
    return disk + image_struct(normal) + image_struct(sel) + tail


def preview(px, path, scale=6):
    pal = [(170, 170, 170), (0, 0, 0), (255, 255, 255), (102, 136, 187)]
    try:
        from PIL import Image
    except ImportError:
        return
    im = Image.new('RGB', (W, H))
    im.putdata([pal[c] for row in px for c in row])
    im.resize((W * scale, H * scale), Image.NEAREST).save(path)


if __name__ == '__main__':
    out = sys.argv[1] if len(sys.argv) > 1 else 'amiga/IlaMED.info'
    n = draw()
    s = selected(n)
    open(out, 'wb').write(info(n, s, sys.argv[3:]))
    if len(sys.argv) > 2 and sys.argv[2]:
        preview(n, sys.argv[2])
        preview(s, sys.argv[2].replace('.png', '_sel.png'))
