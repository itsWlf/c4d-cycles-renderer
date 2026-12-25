# SPDX-License-Identifier: GPL-3.0-or-later
"""A panorama cut into pieces, each lit by a Sun light of its own (environments.py).

A Sun light picks the directions it shines from evenly over its disc and knows nothing of the picture its node tree looks
up, so one light over half a panorama with a small bright lamp in it is very noisy. Cut, the lamp gets a light of its own,
as large as the lamp, and Cycles picks each light by how much it gives (measured: docs/reference/blender.md, "Linked
environments").

A piece is a rectangle in longitude and latitude; its light is the smallest cone that covers it. The cuts go where they
lower the noise most: with every light picked in proportion to the root of (its cone's solid angle x the integral of the
squared radiance in the piece), the best choice, the variance is the square of the sum of these roots, so each step is the
one that lowers the sum most for each light it adds: a cut in two, or a lamp cut out of what surrounds it.
"""

import math
import os
from collections import OrderedDict, namedtuple

import numpy as np

# One piece: its borders as fractions of the panorama (v from the bottom, u from the left), the axis of the cone that covers
# it (in the panorama's own axes, Blender's equirectangular ones), the cone's half angle, and what it gives (the root above).
Piece = namedtuple("Piece", ("v0", "v1", "u0", "u1", "axis", "half_angle", "weight"))

# The cuts are looked for on at most this many columns; a finer picture is gathered into them. The borders of the pieces then
# lie on that grid, what each holds is summed from every pixel.
_COLUMNS = 1024
# Places tried for a cut along each side of a piece: evenly spread ones, and those where what the lines hold changes most (the
# edges of lamps).
_EVEN_PLACES = 24
_EDGE_PLACES = 12

# A lamp is the brightest cell of a piece with the bright ones around it, down to these shares of its (squared) brightness.
_LAMP_EDGES = (0.25, 0.02)
# A step that lowers the noise by less than this part of it is not worth its light, which costs time in every sample.
_WORTH = 0.005

# The cuts of the last panoramas, by file and number of pieces: turning an environment, another strength or another frame of
# an animation does not cut again.
_KEEP = 32
_cuts = OrderedDict()
# How many panoramas were cut since Blender started, for tests (`environments` of a `scene` reply).
cut_count = 0


def pieces_of(image, count):
    """The panorama `image` (a Blender image) cut into at most `count` pieces, or None when its pixels cannot be read. A piece that
    is black is left out, so a black picture has none."""
    global cut_count
    key = _key(image, count)
    if key in _cuts:
        _cuts.move_to_end(key)
        return _cuts[key]
    squares = _squares(image)
    if squares is None:
        return None
    found = _cut(squares, count)
    cut_count += 1
    _cuts[key] = found
    while len(_cuts) > _KEEP:
        _cuts.popitem(last=False)
    return found


def _key(image, count):
    path = image.filepath_from_user()
    try:
        status = os.stat(path)
        stamp = (status.st_mtime_ns, status.st_size)
    except OSError:
        stamp = None
    return path, stamp, image.colorspace_settings.name, count


def _squares(image):
    """The squared radiance of the panorama, gathered into cells of at most _COLUMNS columns: the mean over each cell, bottom row
    first, as an array of rows and columns. Every pixel first counts as bright as the brightest of its neighbours: Cycles
    interpolates between pixels, which carries a bright one half a pixel over a cut, into a piece that is rarely picked
    (measured: fireflies without it)."""
    width, height = image.size
    if width < 2 or height < 2:
        return None
    channels = image.channels
    pixels = np.empty(width * height * channels, np.float32)
    try:
        image.pixels.foreach_get(pixels)
    except (RuntimeError, TypeError):
        return None
    image.buffers_free()        # Cycles reads the file itself; a picture of 8192 pixels is half a gigabyte
    pixels = pixels.reshape(height, width, channels)
    columns = min(width, _COLUMNS)
    rows = max(2, min(height, _COLUMNS // 2))
    rows -= rows % 2        # the first cut is the horizon
    x_edges = np.linspace(0, width, columns + 1).round().astype(int)
    y_edges = np.linspace(0, height, rows + 1).round().astype(int)
    colors = min(channels, 3)
    result = np.empty((rows, columns), np.float64)
    for row in range(rows):
        first, last = y_edges[row], y_edges[row + 1]
        low = max(first - 1, 0)
        band = pixels[low:min(last + 1, height), :, :colors].mean(axis=2)
        band = np.nan_to_num(band, nan=0.0, posinf=1e10, neginf=0.0).clip(min=0.0)
        if not image.is_float:
            band = band ** 2.2      # a picture of 8 or 16 bits gives its values as stored
        band = np.maximum(np.maximum(band, np.roll(band, 1, 1)), np.roll(band, -1, 1))
        wide = band.copy()
        wide[1:] = np.maximum(wide[1:], band[:-1])
        wide[:-1] = np.maximum(wide[:-1], band[1:])
        own = wide[first - low:first - low + last - first].astype(np.float64)
        result[row] = np.add.reduceat((own ** 2).mean(axis=0), x_edges[:-1]) / np.diff(x_edges)
    return result


def _direction(row, column, rows, columns):
    """Where the panorama's place (row from the bottom, column from the left) lies, as a unit vector: Blender's own way round."""
    theta = np.pi * row / rows
    phi = (0.5 - column / columns) * 2.0 * np.pi
    return np.stack([np.cos(phi) * np.sin(theta), np.sin(phi) * np.sin(theta), -np.cos(theta)], -1)


def _cone(piece, rows, columns):
    """The smallest of two cones that cover the piece: around its middle, or around the pole of its half of the sky."""
    y0, y1, x0, x1 = piece
    y, x = np.meshgrid(np.linspace(y0, y1, 5), np.linspace(x0, x1, 9 if x1 - x0 < columns * 0.6 else 33), indexing="ij")
    border = _direction(y, x, rows, columns).reshape(-1, 3)
    pole = np.array([0.0, 0.0, 1.0 if y0 >= rows / 2 else -1.0])
    reach = math.acos(float(np.clip((border @ pole).min(), -1.0, 1.0)))
    axis, half = pole, min(math.pi / 2, reach * 1.001 + 1e-4)
    middle = _direction(np.array((y0 + y1) / 2), np.array((x0 + x1) / 2), rows, columns)
    around = math.acos(float(np.clip((border @ middle).min(), -1.0, 1.0))) * 1.01 + 1e-4
    if around < half:
        axis, half = middle, around
    return axis, half


def _halves(piece, table):
    """The cuts of a piece in two, at the places tried. table: the summed squares."""
    y0, y1, x0, x1 = piece
    for axis, low, high in ((0, y0, y1), (1, x0, x1)):
        if high - low < 2:
            continue
        lines = table[low:high + 1, x1] - table[low:high + 1, x0] if axis == 0 else table[y1, low:high + 1] - table[y0, low:high + 1]
        changes = np.abs(np.diff(np.diff(lines)))
        places = np.unique(np.concatenate([np.linspace(low + 1, high - 1, _EVEN_PLACES).astype(int), low + 1 + np.argsort(changes)[-_EDGE_PLACES:]]))
        for place in places[(places > low) & (places < high)].tolist():
            yield ((y0, place, x0, x1), (place, y1, x0, x1)) if axis == 0 else ((y0, y1, x0, place), (y0, y1, place, x1))


def _lamp(piece, squares):
    """The brightest lamp of a piece cut out of it, with the rest around it in up to four parts: while several lamps lie in one piece,
    a cut in two lowers nothing and would never be made (measured: five bulbs stayed in one light)."""
    y0, y1, x0, x1 = piece
    held = squares[y0:y1, x0:x1]
    row, column = np.unravel_index(int(held.argmax()), held.shape)
    peak = held[row, column]
    if peak <= 0.0:
        return
    for share in _LAMP_EDGES:
        low, high, left, right = row, row + 1, column, column + 1
        bright = held > share * peak
        grown = True
        while grown:
            grown = False
            if low > 0 and bright[low - 1, left:right].any():
                low, grown = low - 1, True
            if high < held.shape[0] and bright[high, left:right].any():
                high, grown = high + 1, True
            if left > 0 and bright[low:high, left - 1].any():
                left, grown = left - 1, True
            if right < held.shape[1] and bright[low:high, right].any():
                right, grown = right + 1, True
        a, b, c, d = int(y0 + low), int(y0 + high), int(x0 + left), int(x0 + right)
        for parts in (((a, b, c, d), (y0, a, x0, x1), (b, y1, x0, x1), (a, b, x0, c), (a, b, d, x1)),
                      ((a, b, c, d), (y0, y1, x0, c), (y0, y1, d, x1), (y0, a, c, d), (b, y1, c, d))):
            parts = tuple(part for part in parts if part[1] > part[0] and part[3] > part[2])
            if len(parts) > 1:
                yield parts


def _cut(squares, count):
    """The pieces of a panorama whose cells hold `squares`."""
    rows, columns = squares.shape
    solid = np.sin(np.pi * (np.arange(rows) + 0.5) / rows)[:, None] * (2.0 * np.pi / columns) * (np.pi / rows)
    table = np.pad(np.cumsum(np.cumsum(squares * solid, 0), 1), ((1, 0), (1, 0)))
    cones = {}

    def cone(piece):
        if piece not in cones:
            cones[piece] = _cone(piece, rows, columns)
        return cones[piece]

    def cost(piece):
        y0, y1, x0, x1 = piece
        held = table[y1, x1] - table[y0, x1] - table[y1, x0] + table[y0, x0]
        return math.sqrt(max(0.0, 2.0 * math.pi * (1.0 - math.cos(cone(piece)[1])) * held))

    def best_cut(piece):
        """The way to take the piece apart that lowers its cost most for each piece it adds: (that gain, the new pieces)."""
        whole = cost(piece)
        best = (0.0, None)
        for parts in (*_halves(piece, table), *_lamp(piece, squares)):
            gain = (whole - sum(cost(part) for part in parts)) / (len(parts) - 1)
            if gain > best[0]:
                best = (gain, parts)
        return best

    open_pieces = {(0, rows // 2, 0, columns): None, (rows // 2, rows, 0, columns): None}
    while True:
        for piece, cut in open_pieces.items():
            if cut is None:
                open_pieces[piece] = best_cut(piece)
        fitting = [piece for piece, (gain, parts) in open_pieces.items() if parts is not None and len(open_pieces) + len(parts) - 1 <= count]
        piece = max(fitting, key=lambda one: open_pieces[one][0], default=None)
        if piece is None or open_pieces[piece][0] < _WORTH * sum(cost(one) for one in open_pieces):
            break
        for part in open_pieces.pop(piece)[1]:
            open_pieces[part] = None
    found = []
    for piece in open_pieces:
        weight = cost(piece)
        if weight <= 0.0:
            continue
        axis, half = cone(piece)
        y0, y1, x0, x1 = piece
        found.append(Piece(y0 / rows, y1 / rows, x0 / columns, x1 / columns, tuple(float(value) for value in axis), half, weight))
    return found
