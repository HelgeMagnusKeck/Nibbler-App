#!/usr/bin/env python3
"""Draws Nibbler's application icon and writes it to

  packaging/windows/Nibbler.ico

Run it after changing the mark, and commit what it writes. It needs
nothing beyond Python's standard library:  python tools/make-icons.py

The mark: a brain seen from the side, facing right, with its mouth open
to the right -- the nibbler's wedge, cut from inside the brain out to the
edge. Its outline is an ellipse with a row of round bumps along its top
and back (the convolutions) and a small round cerebellum under the back;
grooves, drawn as curves with round ends, are cut out of it. No eye. One
colour, white, as the glyphs on Windows 11's dark taskbar are. Where the
application draws the mark itself it tints this image to the theme (the
title bar, the pages, the tray icon on a light taskbar); this file is
also what the shell shows where it does not ask the application: the
taskbar button, Alt+Tab, Explorer and the Start menu.

The grooves thin out with the size, so that the small icons stay a clear
shape rather than a grey blur: six from 48 px up, three from 24 to 40 px
(the lateral fissure, the central one and the temporal one), and only the
lateral fissure at 20 px and below.

Every size is drawn at that size rather than scaled from another, its
edges smoothed by the share of each pixel the shape covers: a pixel the
edge does not reach is solid or clear, one it crosses is sampled on a
fine grid inside it.

Windows 11's conventions for an application icon, which the file follows:

- No backplate: the glyph alone on a clear canvas.
- The canvas filled: the outline's bounding box centred, its larger side
  -- the width -- reaching both edges. Windows' guidance leaves a pixel
  (a thirty-second above 40 px) clear either side; the brain, wider than
  tall, then looked small on the taskbar, so at the user's wish it goes
  edge to edge.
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

# ----------------------------------------------------------------------
# The mark, in a unit box: x to the right, y up.
# ----------------------------------------------------------------------

# The brain's body: an ellipse, centre and radii.
ELLIPSE = (0.0, 0.06, 0.95, 0.76)
# The convolutions along its top and back: circles of one radius, centred
# a little inside the ellipse so each rises above it by the same amount.
BUMP_RADIUS = 0.30
BUMPS = [
    (0.704279, 0.185243), (0.572483, 0.385671), (0.322846, 0.537985),
    (0.0, 0.595), (-0.322846, 0.537985), (-0.572483, 0.385671),
    (-0.704279, 0.185243), (-0.715841, -0.023543), (-0.608886, -0.22773),
]
# The cerebellum under the back: centre and radius.
CEREBELLUM = (-0.50, -0.50, 0.30)
# The mouth: a wedge from this apex, opening to the right, this many
# degrees either side of the horizontal.
MOUTH_APEX = (0.16, -0.03)
MOUTH_HALF_ANGLE = 31.0
# The grooves: cubic Bezier curves, each its four control points, cut out
# this wide with round ends.
GROOVE_WIDTH = 0.075
LATERAL = ((0.18, 0.08), (-0.10, 0.02), (-0.36, 0.08), (-0.50, 0.34))
CENTRAL = ((-0.06, 0.88), (-0.22, 0.66), (0.06, 0.52), (-0.10, 0.28))
FRONTAL = ((0.46, 0.74), (0.30, 0.62), (0.52, 0.48), (0.40, 0.34))
PARIETAL = ((-0.58, 0.74), (-0.42, 0.60), (-0.74, 0.50), (-0.66, 0.26))
TEMPORAL = ((0.36, -0.34), (0.16, -0.42), (-0.02, -0.30), (-0.16, -0.33))
CEREBELLAR = ((-0.36, -0.44), (-0.46, -0.30), (-0.66, -0.28), (-0.82, -0.36))


def grooves_for(size):
    """The grooves the icon `size` across carries: fewer the smaller it is,
    so that the cuts never run together."""
    if size > 40:
        return [LATERAL, CENTRAL, FRONTAL, PARIETAL, TEMPORAL, CEREBELLAR]
    if size > 20:
        return [LATERAL, CENTRAL, TEMPORAL]
    return [LATERAL]


def bounds():
    """The outline's bounding box in the unit box: the union of the
    ellipse, the bumps and the cerebellum (the cuts do not reach past it)."""
    ex, ey, rx, ry = ELLIPSE
    circles = [(x, y, BUMP_RADIUS) for x, y in BUMPS] + [CEREBELLUM]
    left = min([ex - rx] + [x - r for x, y, r in circles])
    right = max([ex + rx] + [x + r for x, y, r in circles])
    bottom = min([ey - ry] + [y - r for x, y, r in circles])
    top = max([ey + ry] + [y + r for x, y, r in circles])
    return left, right, bottom, top


# ----------------------------------------------------------------------
# The mark at one size, in pixels: x to the right, y down, pixel (i, j)
# the square from (i, j) to (i + 1, j + 1).
# ----------------------------------------------------------------------

def bezier(points, steps=64):
    """The curve through `points` as a polyline of `steps` segments; a
    segment is under a hundredth of a pixel from the curve at 256 px."""
    (x0, y0), (x1, y1), (x2, y2), (x3, y3) = points
    out = []
    for i in range(steps + 1):
        t = i / steps
        u = 1 - t
        a, b, c, d = u * u * u, 3 * u * u * t, 3 * u * t * t, t * t * t
        out.append((a * x0 + b * x1 + c * x2 + d * x3, a * y0 + b * y1 + c * y2 + d * y3))
    return out


class Mark:
    """The mark laid out on the canvas `size` across."""

    def __init__(self, size):
        left, right, bottom, top = bounds()
        scale = size / max(right - left, top - bottom)
        ox = size / 2 - (left + right) / 2 * scale
        oy = size / 2 + (bottom + top) / 2 * scale

        def at(x, y):
            return ox + x * scale, oy - y * scale

        ex, ey, rx, ry = ELLIPSE
        self.ellipse = at(ex, ey) + (rx * scale, ry * scale)
        self.circles = ([at(x, y) + (BUMP_RADIUS * scale,) for x, y in BUMPS]
                        + [at(CEREBELLUM[0], CEREBELLUM[1]) + (CEREBELLUM[2] * scale,)])
        self.apex = at(*MOUTH_APEX)
        a = math.radians(MOUTH_HALF_ANGLE)
        self.mouth_sides = ((math.cos(a), math.sin(a)), (math.cos(a), -math.sin(a)))
        self.mouth_tan = math.tan(a)
        self.half_groove = GROOVE_WIDTH * scale / 2
        # Each groove as its polyline's segments, with the box round it
        # past which it is more than two pixels off.
        self.grooves = []
        for points in grooves_for(size):
            line = bezier([at(x, y) for x, y in points])
            pad = self.half_groove + 2
            box = (min(p[0] for p in line) - pad, max(p[0] for p in line) + pad,
                   min(p[1] for p in line) - pad, max(p[1] for p in line) + pad)
            self.grooves.append((box, list(zip(line, line[1:]))))

    def inside(self, x, y):
        """Whether the point (x, y) is in the mark: in the outline, and in
        neither the mouth nor a groove."""
        cx, cy, rx, ry = self.ellipse
        dx, dy = (x - cx) / rx, (y - cy) / ry
        body = dx * dx + dy * dy < 1
        if not body:
            for cx, cy, r in self.circles:
                if (x - cx) ** 2 + (y - cy) ** 2 < r * r:
                    body = True
                    break
        if not body:
            return False
        qx, qy = x - self.apex[0], y - self.apex[1]
        if qx > 0 and abs(qy) < qx * self.mouth_tan:
            return False
        limit = self.half_groove * self.half_groove
        for (x0, x1, y0, y1), segments in self.grooves:
            if x0 <= x <= x1 and y0 <= y <= y1 and segments_distance2(x, y, segments) < limit:
                return False
        return True

    def distance(self, x, y):
        """The signed distance from (x, y) to the mark's edge, negative
        inside -- or a figure nearer zero than it, which is as good: all
        that is asked is whether the edge comes within a pixel's
        half-diagonal."""
        d_body = ellipse_distance(x, y, *self.ellipse)
        for cx, cy, r in self.circles:
            d_body = min(d_body, math.hypot(x - cx, y - cy) - r)
        d = max(d_body, -self.mouth_distance(x, y))
        for (x0, x1, y0, y1), segments in self.grooves:
            # Outside its box a groove is more than two pixels off, so
            # leaving it out cannot move the answer across the
            # half-diagonal.
            if x0 <= x <= x1 and y0 <= y <= y1:
                d_groove = math.sqrt(segments_distance2(x, y, segments)) - self.half_groove
                d = max(d, -d_groove)
        return d

    def mouth_distance(self, x, y):
        """The signed distance from (x, y) to the mouth's wedge, negative
        inside it."""
        qx, qy = x - self.apex[0], y - self.apex[1]
        distance = math.inf
        for ux, uy in self.mouth_sides:
            t = qx * ux + qy * uy
            if t > 0:
                distance = min(distance, abs(qx * uy - qy * ux))
            else:
                distance = min(distance, math.hypot(qx, qy))
        inside = qx > 0 and abs(qy) < qx * self.mouth_tan
        return -distance if inside else distance


def segments_distance2(x, y, segments):
    """The squared distance from (x, y) to the nearest of `segments`."""
    best = math.inf
    for (ax, ay), (bx, by) in segments:
        vx, vy = bx - ax, by - ay
        wx, wy = x - ax, y - ay
        length2 = vx * vx + vy * vy
        t = 0.0 if length2 == 0 else max(0.0, min(1.0, (wx * vx + wy * vy) / length2))
        dx, dy = wx - t * vx, wy - t * vy
        best = min(best, dx * dx + dy * dy)
    return best


def ellipse_distance(x, y, cx, cy, rx, ry):
    """The signed distance from (x, y) to the ellipse's edge, negative
    inside: the nearest point found by Newton's method on its angle,
    starting from the point's own angle on the ellipse, which is close to
    it for a point near the edge -- the only one where the answer
    matters."""
    qx, qy = abs(x - cx), abs(y - cy)
    theta = math.atan2(rx * qy, ry * qx)
    for _ in range(6):
        c, s = math.cos(theta), math.sin(theta)
        f = (rx * rx - ry * ry) * s * c - qx * rx * s + qy * ry * c
        df = (rx * rx - ry * ry) * (c * c - s * s) - qx * rx * c - qy * ry * s
        if df == 0:
            break
        theta = max(0.0, min(math.pi / 2, theta - f / df))
    d = math.hypot(qx - rx * math.cos(theta), qy - ry * math.sin(theta))
    return -d if (qx / rx) ** 2 + (qy / ry) ** 2 < 1 else d


def render(size):
    """The icon at `size`, as rows of straight-alpha RGBA bytes."""
    mark = Mark(size)
    # Samples a side within a pixel the edge crosses: finer for the small
    # icons, whose every pixel shows.
    n = 16 if size <= 64 else 8
    offsets = [(i + 0.5) / n for i in range(n)]
    rows = []
    for py in range(size):
        row = bytearray()
        for px in range(size):
            d = mark.distance(px + 0.5, py + 0.5)
            if d <= -0.75:
                alpha = 255
            elif d >= 0.75:
                alpha = 0
            else:
                covered = sum(mark.inside(px + sx, py + sy) for sy in offsets for sx in offsets)
                alpha = round(255 * covered / (n * n))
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
