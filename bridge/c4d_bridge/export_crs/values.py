# SPDX-License-Identifier: GPL-3.0-or-later
"""Numbers as the description writes them: Blender keeps single precision, so each number is written
with the fewest digits that give back the same 32-bit float (0.8, not 0.800000011920929). Values JSON
cannot hold (infinity, not a number) become the largest finite float, or 0."""

import math

import numpy as np

_LARGEST = float(np.finfo(np.float32).max)


def number(value):
    """One number."""
    value = float(value)
    if not math.isfinite(value):
        return 0.0 if math.isnan(value) else math.copysign(_LARGEST, value)
    return float(str(np.float32(value)))


def numbers(values):
    """A list of numbers from any sequence of them."""
    return [number(v) for v in values]


def matrix(m):
    """A 4x4 matrix (mathutils) as 16 numbers in row-major order."""
    return [number(m[row][column]) for row in range(4) for column in range(4)]
