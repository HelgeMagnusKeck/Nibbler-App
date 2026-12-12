#!/usr/bin/env python3
"""Draws Nibbler's application icon and writes it to

  packaging/windows/Nibbler.ico

Run it after changing the mark, and commit what it writes. It needs
nothing beyond Python's standard library:  python tools/make-icons.py

The mark: the nibbler, a solid white disc with its mouth open to the
right -- a wedge cut from the centre out -- and a round eye above the
mouth, cut out as well. One colour, white, as the glyphs on Windows 11's
dark taskbar are. Where the application draws the mark itself it tints
it to the theme (the title bar, the pages, the tray icon on a light
taskbar); this file is what the shell shows where it does not ask the
application: the taskbar button, Alt+Tab, Explorer and the Start menu.

Every size is drawn at that size rather than scaled from another, its
edges smoothed by the share of each pixel the shape covers. The disc's
radius is a whole number of pixels on a canvas an even number across, so
its top, bottom and sides land on pixel edges and stay sharp; the eye is
a whole number of pixels across, centred on the pixel grid, so even the
16 px icon has a clean one.

Windows 11's conventions for an application icon, which the file follows:

- No backplate: the glyph alone on a clear canvas.
- The canvas nearly filled: a pixel clear round the disc at 16 to 40 px,
  about a thirty-second of the side above that.
- Every size the shell asks for at its scale factors, from 16 (a small
  icon at 100 %) to 256 (Explorer's largest view).
- Each image stored as a PNG inside the .ico, 32-bit RGBA with straight
  alpha, which Windows reads at every size.
"""

import math
import os
import struct
import zlib

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUTPUT = os.path.join(REPO, 'packaging', 'windows', 'Nibbler.ico')

# The sizes Windows 11 asks for across its scale factors, from a small
# icon at 100 % (16) to Explorer's largest view (256).
SIZES = [16, 20, 24, 30, 32, 36, 40, 48, 60, 64, 72, 80, 96, 256]

WHITE = (255, 255, 255)

# The mouth: a wedge from the disc's centre, opening to the right, this
# many degrees either side of the horizontal.
MOUTH_HALF_ANGLE = 34.0
# The eye: its centre right of the disc's centre and above it, and its
# diameter, each a share of the disc's radius.
EYE_RIGHT = 0.12
EYE_UP = 0.50
EYE_DIAMETER = 0.28


# ----------------------------------------------------------------------
# The mark at one size.
# ----------------------------------------------------------------------

def geometry(size):
    """The disc's centre and radius, and the eye's centre and radius, in
    pixels, for the icon `size` across."""
    margin = max(1, round(size / 32))
    centre = size / 2
    radius = centre - margin

    diameter = max(1, round(EYE_DIAMETER * radius))
    # On the grid: an odd diameter centred on a pixel, an even one on a
    # pixel corner, so the eye covers whole pixels.
    ex = centre + EYE_RIGHT * radius
    ey = centre - EYE_UP * radius
    if diameter % 2:
        ex, ey = math.floor(ex) + 0.5, math.floor(ey) + 0.5
    else:
        ex, ey = float(round(ex)), float(round(ey))
    return (centre, centre, radius), (ex, ey, diameter / 2)


def wedge_distance(x, y, cx, cy):
    """The signed distance from (x, y) to the mouth's wedge, negative
    inside it."""
    qx, qy = x - cx, y - cy
    a = math.radians(MOUTH_HALF_ANGLE)
    distance = math.inf
    for ux, uy in ((math.cos(a), math.sin(a)), (math.cos(a), -math.sin(a))):
        t = qx * ux + qy * uy
        if t > 0:
            distance = min(distance, abs(qx * uy - qy * ux))
        else:
            distance = min(distance, math.hypot(qx, qy))
    inside = qx > 0 and abs(math.atan2(qy, qx)) < a
    return -distance if inside else distance


def coverage(x, y, disc, eye):
    """How much of the pixel centred on (x, y) the mark covers, 0 to 1: the
    disc less the mouth and the eye, from the signed distance to its
    edge."""
    cx, cy, radius = disc
    ex, ey, eye_radius = eye
    d_disc = math.hypot(x - cx, y - cy) - radius
    d_mouth = wedge_distance(x, y, cx, cy)
    d_eye = math.hypot(x - ex, y - ey) - eye_radius
    d = max(d_disc, -d_mouth, -d_eye)
    return min(1.0, max(0.0, 0.5 - d))


def render(size):
    """The icon at `size`, as rows of straight-alpha RGBA bytes."""
    disc, eye = geometry(size)
    rows = []
    for py in range(size):
        row = bytearray()
        for px in range(size):
            alpha = round(255 * coverage(px + 0.5, py + 0.5, disc, eye))
            row += bytes(WHITE + (alpha,)) if alpha else bytes(4)
        rows.append(bytes(row))
    return rows


# ----------------------------------------------------------------------
# PNG and ICO, written here with zlib and struct.
# ----------------------------------------------------------------------

def png(rows):
    """An 8-bit RGBA PNG of the rows, unfiltered."""
    height = len(rows)
    width = len(rows[0]) // 4

    def chunk(kind, data):
        return (struct.pack('>I', len(data)) + kind + data
                + struct.pack('>I', zlib.crc32(kind + data) & 0xffffffff))

    header = struct.pack('>IIBBBBB', width, height, 8, 6, 0, 0, 0)
    pixels = b''.join(b'\x00' + row for row in rows)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', header)
            + chunk(b'IDAT', zlib.compress(pixels, 9)) + chunk(b'IEND', b''))


def ico(images):
    """An .ico of (size, PNG) pairs: the directory, then the PNGs. A width
    and height of 256 are written 0, as the format has it."""
    directory = struct.pack('<HHH', 0, 1, len(images))
    offset = 6 + 16 * len(images)
    body = b''
    for size, data in images:
        side = 0 if size >= 256 else size
        directory += struct.pack('<BBBBHHII', side, side, 0, 0, 1, 32, len(data),
                                 offset + len(body))
        body += data
    return directory + body


def main():
    images = [(size, png(render(size))) for size in SIZES]
    with open(OUTPUT, 'wb') as f:
        f.write(ico(images))
    print('%s: %s px' % (os.path.relpath(OUTPUT, REPO), ', '.join(str(s) for s in SIZES)))


if __name__ == '__main__':
    main()
