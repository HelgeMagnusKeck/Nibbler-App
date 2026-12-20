#!/usr/bin/env python3
"""Draws Nibbler's application icon and writes it to

  packaging/windows/Nibbler.ico
  packaging/linux/nibbler-app-<size>.png   (the Linux desktop's, on a backplate)

Run it after changing the mark, and commit what it writes. It needs
nothing beyond Python's standard library:  python tools/make-icons.py

The mark: the nibble grid -- four rounded squares in two rows of two, a
nibble's four bits. Three are solid; the bottom-right one is hollow, a
ring as wide outside as the solid ones with a smaller rounded square cut
out of it. One colour, white, as the glyphs on Windows 11's dark taskbar
are; no text, no gradient, no shadow. Where the application draws the
mark itself it tints this image to the theme (the setup's last page, the
tray icon on a light taskbar); this file is also what the shell shows
where it does not ask the application: the taskbar button, Alt+Tab,
Explorer and the Start menu.

Its proportions, on a 1024 design grid: a margin of 120 on every side, a
gap of 120 between the cells, each cell 332 square with corners rounded
by 90; the ring 60 thick, its hole's corners rounded by 30, so the ring
is as thick at the corners as along the sides.

Every size is drawn at that size rather than scaled from another, with
its grid snapped to whole pixels: the margin, the gap, the cells and the
ring are each a whole number of pixels, so the cells' sides and the gaps
between them are crisp at every size, and the hole stays open at 16 px
(cells 5 px, a ring of 1 px round a hole of 3). Only the rounded corners
are smoothed, by the share of each pixel the shape covers: a pixel the
edge does not reach is solid or clear, one it crosses is sampled on a
fine grid inside it.

Windows 11's conventions for an application icon, which the file follows:

- No backplate: the glyph alone on a clear canvas.
- The glyph centred on the canvas, the design's margin round it (about
  an eighth of the side, 2 px at 16 px).
- Every size the shell asks for at its scale factors, from 16 (a small
  icon at 100 %) to 256 (Explorer's largest view).
- Each image stored as a PNG inside the .ico, 32-bit RGBA with straight
  alpha, which Windows reads at every size.

On Linux the desktop's icon (the launcher's, from packaging/linux, which
publish/Linux/package.sh packs; the window's, which the application draws
the same way in NativeAppIconLinux.cpp) stands the white mark on a
backplate: GNOME's docks and launchers may be light, where a white glyph
alone is lost. The plate is a rounded square in the application's own dark
ground (#202020, the Dark theme's window), 64 in from the edge on the
design grid with corners of 180; the mark is drawn, as above, on the 768
square 128 in from the edge, its hollow cell showing the plate. Both
insets are whole pixels at every size, so the mark keeps its crisp sides.

Numbers are rounded half up throughout, as the application's C++ does.
"""

import math
import os
import struct
import zlib

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUTPUT = os.path.join(REPO, 'packaging', 'windows', 'Nibbler.ico')
LINUX_OUTPUT = os.path.join(REPO, 'packaging', 'linux')

# The sizes Windows 11 asks for across its scale factors, from a small
# icon at 100 % (16) to Explorer's largest view (256).
SIZES = [16, 20, 24, 30, 32, 36, 40, 48, 60, 64, 72, 80, 96, 256]

# The sizes of the Linux desktop's icon theme (hicolor) that the archive
# installs.
LINUX_SIZES = [16, 24, 32, 48, 64, 96, 128, 256]

WHITE = (255, 255, 255)
PLATE = (0x20, 0x20, 0x20)

# ----------------------------------------------------------------------
# The mark on its design grid, DESIGN across.
# ----------------------------------------------------------------------

DESIGN = 1024.0
MARGIN = 120.0         # clear on every side
GAP = 120.0            # between the cells
CORNER = 90.0          # a cell's corner radius; the ring's outer one too
RING = 60.0            # the hollow cell's ring; its hole's corners CORNER - RING
PLATE_INSET = 64.0     # Linux: the backplate's edge, in from the canvas's
PLATE_CORNER = 180.0   # its corner radius
MARK_INSET = 128.0     # the square the mark is drawn on, in from the canvas's


def whole(x):
    """`x` rounded half up to a whole number (C's lround for x >= 0), not
    to even as Python's round() does."""
    return int(math.floor(x + 0.5))


def grid(size):
    """The grid on the canvas `size` across, in whole pixels: the margin,
    the gap, a cell's side and the ring's thickness. The margin and the gap
    are rounded from the design (the gap to an even number, so that the two
    margins match on an even canvas), the cells take what is left, the ring
    is at least a pixel."""
    scale = size / DESIGN
    margin = max(1, whole(MARGIN * scale))
    gap = max(2, 2 * whole(GAP * scale / 2))
    cell = (size - 2 * margin - gap) // 2
    margin = (size - gap - 2 * cell) // 2
    ring = max(1, whole(RING * scale))
    return margin, gap, cell, ring


# ----------------------------------------------------------------------
# The mark at one size, in pixels: x to the right, y down, pixel (i, j)
# the square from (i, j) to (i + 1, j + 1).
# ----------------------------------------------------------------------

def rounded_square(x, y, left, top, side, radius):
    """The signed distance from (x, y) to the edge of the square `side`
    across from (left, top), its corners rounded by `radius`; negative
    inside."""
    half = side / 2
    qx = abs(x - (left + half)) - (half - radius)
    qy = abs(y - (top + half)) - (half - radius)
    outside = math.hypot(max(qx, 0.0), max(qy, 0.0))
    return outside + min(max(qx, qy), 0.0) - radius


class Mark:
    """The mark laid out on the square `size` across whose corner is
    `offset` in from the canvas's."""

    def __init__(self, size, offset=0):
        margin, gap, cell, ring = grid(size)
        self.cell = cell
        self.ring = ring
        self.corner = cell * CORNER / 332.0
        self.inner_corner = max(0.0, self.corner - ring)
        near, far = offset + margin, offset + margin + cell + gap
        self.solid = [(near, near), (far, near), (near, far)]
        self.hollow = (far, far)

    def distance(self, x, y):
        """The signed distance from (x, y) to the mark's edge, negative
        inside."""
        d = min(rounded_square(x, y, left, top, self.cell, self.corner)
                for left, top in self.solid)
        left, top = self.hollow
        outer = rounded_square(x, y, left, top, self.cell, self.corner)
        hole = rounded_square(x, y, left + self.ring, top + self.ring,
                              self.cell - 2 * self.ring, self.inner_corner)
        return min(d, max(outer, -hole))

    def inside(self, x, y):
        """Whether the point (x, y) is in the mark."""
        return self.distance(x, y) < 0


def coverage(distance, px, py, n):
    """The share of pixel (px, py) inside the shape whose signed distance
    `distance` gives, 0 to 255. Samples a side within a pixel the edge
    crosses, `n` of them: a straight side lies on a pixel's border and so
    between samples, so the pixels either side of it come out solid and
    clear."""
    d = distance(px + 0.5, py + 0.5)
    if d <= -0.75:
        return 255
    if d >= 0.75:
        return 0
    offsets = [(i + 0.5) / n for i in range(n)]
    covered = sum(distance(px + sx, py + sy) < 0 for sy in offsets for sx in offsets)
    return whole(255 * covered / (n * n))


def samples(size):
    """Samples a side in a pixel an edge crosses: finer for the small icons,
    whose every pixel shows."""
    return 16 if size <= 64 else 8


def render(size):
    """The icon at `size`, as rows of straight-alpha RGBA bytes."""
    mark = Mark(size)
    n = samples(size)
    rows = []
    for py in range(size):
        row = bytearray()
        for px in range(size):
            alpha = coverage(mark.distance, px, py, n)
            row += bytes(WHITE + (alpha,)) if alpha else bytes(4)
        rows.append(bytes(row))
    return rows


def render_on_plate(size):
    """The Linux desktop's icon at `size`: the white mark over the
    backplate, as rows of straight-alpha RGBA bytes."""
    scale = size / DESIGN
    plate_inset = whole(PLATE_INSET * scale)
    mark_inset = whole(MARK_INSET * scale)
    plate_side = size - 2 * plate_inset
    plate_corner = PLATE_CORNER * scale
    mark = Mark(size - 2 * mark_inset, mark_inset)

    def plate(x, y):
        return rounded_square(x, y, plate_inset, plate_inset, plate_side, plate_corner)

    n = samples(size)
    rows = []
    for py in range(size):
        row = bytearray()
        for px in range(size):
            a = coverage(plate, px, py, n) / 255
            if a <= 0:
                row += bytes(4)
                continue
            m = coverage(mark.distance, px, py, n) / 255
            alpha = m + a * (1 - m)
            row += bytes([whole((255 * m + c * a * (1 - m)) / alpha) for c in PLATE]
                         + [whole(255 * alpha)])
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
    os.makedirs(LINUX_OUTPUT, exist_ok=True)
    for size in LINUX_SIZES:
        with open(os.path.join(LINUX_OUTPUT, 'nibbler-app-%d.png' % size), 'wb') as f:
            f.write(png(render_on_plate(size)))
    print('%s: nibbler-app-<size>.png at %s px, on the backplate'
          % (os.path.relpath(LINUX_OUTPUT, REPO), ', '.join(str(s) for s in LINUX_SIZES)))
    for size in SIZES:
        margin, gap, cell, ring = grid(size)
        print('  %3d px: margin %d, gap %d, cells %d, ring %d, hole %d'
              % (size, margin, gap, cell, ring, cell - 2 * ring))


if __name__ == '__main__':
    main()
