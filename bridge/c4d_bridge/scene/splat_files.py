# SPDX-License-Identifier: GPL-3.0-or-later
"""Readers of Gaussian splat files, for the `splats` item (splats.py). numpy only, no Blender.

A file of any format is read into the same arrays, a Splats, in the terms Blender's splat point
cloud wants (measured against Blender 5.3's own importers, docs/reference/blender.md, "Gaussian
splats"), and in the axes of a 3DGS .ply, as the capture was trained (x right, y down, z forward
of its first camera, whatever unit it has): the item's matrix says where that is in the scene.

- `.ply`: the layout the 3D Gaussian Splatting reference code writes, one `vertex` element with the
  scalar properties x y z, f_dc_0..2, f_rest_*, opacity, scale_0..2, rot_0..3 (in any order, among
  others; binary, either byte order). scale is the logarithm of a sigma, opacity a logit, rot a
  quaternion w x y z that need not have length 1, f_dc and f_rest spherical harmonics coefficients,
  f_rest with all of red first, then green, then blue.
- `.spz`: a gzip stream holding a header of 16 bytes and the splats column by column in fixed
  point and bytes, versions 2 and 3. Its axes have y up and z towards the viewer; they are turned
  into the .ply's here (y and z negated, orientations and harmonics with them), so that one capture
  lands in one place whichever file holds it.
- `.splat`: 32 bytes per splat: position and sigmas as float32, colour and opacity as four bytes,
  the quaternion as four bytes. No harmonics beyond the colour.
"""

import gzip
import os
import zlib

import numpy as np

# The harmonics coefficient of degree 0: colour = 0.5 + SH_C0 * f_dc.
SH_C0 = 0.28209479177387814
# Coefficients per colour channel beyond degree 0, by the highest degree.
SH_COUNTS = (0, 3, 8, 15)
# Whether the basis function of each coefficient beyond degree 0 is odd in x, y and z. The functions, in 3DGS's order: y, z, x;
# xy, yz, 2zz-xx-yy, xz, xx-yy; y(3xx-yy), xyz, y(4zz-xx-yy), z(2zz-3xx-3yy), x(4zz-xx-yy), z(xx-yy), x(xx-3yy).
_SH_POWERS = np.array([(0, 1, 0), (0, 0, 1), (1, 0, 0),
                       (1, 1, 0), (0, 1, 1), (0, 0, 0), (1, 0, 1), (0, 0, 0),
                       (0, 1, 0), (1, 1, 1), (0, 1, 0), (0, 0, 1), (1, 0, 0), (0, 0, 1), (1, 0, 0)], np.float32)
FORMATS = ("ply", "spz", "splat")


class SplatFileError(Exception):
    """The file cannot be shown; the text is the reason, to follow "The splat file <path> "."""


class Splats:
    """The splats of one file: positions (n, 3), scales (n, 3; sigmas), rotations (n, 4; unit
    quaternions w x y z), base (n, 4; the degree 0 coefficients of red, green, blue and the
    opacity 0..1), sh (n, k, 3; the k coefficients beyond degree 0, red green blue each), all
    float32; and left_out, the number of splats of the file that had values that are no numbers."""

    def __init__(self, positions, scales, rotations, base, sh):
        self.positions, self.scales, self.rotations, self.base, self.sh = positions, scales, rotations, base, sh
        self.left_out = 0

    def __len__(self):
        return len(self.positions)

    @property
    def sh_degree(self):
        return degree_of(self.sh.shape[1])

    def keep(self, mask):
        """Only the splats the mask names."""
        if mask.all():
            return
        self.positions, self.scales, self.rotations = self.positions[mask], self.scales[mask], self.rotations[mask]
        self.base, self.sh = self.base[mask], self.sh[mask]

    def flip(self, signs):
        """Negate axes of the space the splats are in: `signs` is 1 or -1 for x, y and z. Positions go along,
        and so do the orientations (the rotation r becomes d r d, d the diagonal of the signs) and the
        harmonics (a coefficient changes its sign where its basis function does)."""
        signs = np.asarray(signs, np.float32)
        self.positions *= signs
        self.rotations[:, 1:] *= signs * np.prod(signs)
        count = self.sh.shape[1]
        if count:
            self.sh *= np.prod(signs ** _SH_POWERS[:count], axis=1)[:, None]


def degree_of(count):
    """The highest whole degree that `count` coefficients per channel hold."""
    return max(degree for degree, needed in enumerate(SH_COUNTS) if needed <= count)


def format_of(path):
    """The format a file's name says, or None."""
    extension = os.path.splitext(path)[1].lower().lstrip(".")
    return extension if extension in FORMATS else None


def read(path, file_format):
    """The splats of the file, finished: unit quaternions, and no splat with a value that is no
    number. Raises SplatFileError with the reason, OSError when the file cannot be opened."""
    splats = {"ply": _read_ply, "spz": _read_spz, "splat": _read_splat}[file_format](path)
    if len(splats) == 0:
        raise SplatFileError("holds no splats")
    lengths = np.linalg.norm(splats.rotations, axis=1, keepdims=True)
    good = np.isfinite(lengths[:, 0]) & (lengths[:, 0] > 0.0)
    for values in (splats.positions, splats.scales, splats.base):
        good &= np.isfinite(values).all(axis=1)
    if splats.sh.shape[1]:
        good &= np.isfinite(splats.sh).all(axis=(1, 2))
    np.divide(splats.rotations, lengths, out=splats.rotations, where=lengths > 0.0)
    count = len(splats)
    splats.keep(good)
    splats.left_out = count - len(splats)
    if len(splats) == 0:
        raise SplatFileError("holds no splat whose values are numbers")
    return splats


# --- .ply ---------------------------------------------------------------------------------------

_PLY_TYPES = {"char": "i1", "int8": "i1", "uchar": "u1", "uint8": "u1", "short": "i2", "int16": "i2", "ushort": "u2", "uint16": "u2",
              "int": "i4", "int32": "i4", "uint": "u4", "uint32": "u4", "float": "f4", "float32": "f4", "double": "f8", "float64": "f8"}
_PLY_HEADER_LIMIT = 1 << 20
_PLY_NEEDED = ("x", "y", "z", "f_dc_0", "f_dc_1", "f_dc_2", "opacity", "scale_0", "scale_1", "scale_2", "rot_0", "rot_1", "rot_2", "rot_3")


def _ply_header(path):
    """(byte order, [(element name, count, [(property name, numpy type or None for a list)])], where the data begins)."""
    with open(path, "rb") as file:
        head = file.read(_PLY_HEADER_LIMIT)
    if not head.startswith(b"ply"):
        raise SplatFileError("is not a .ply file")
    end = head.find(b"end_header")
    newline = head.find(b"\n", end)
    if end < 0 or newline < 0:
        raise SplatFileError("has no complete .ply header")
    order, elements = None, []
    for line in head[:end].decode("ascii", "replace").splitlines():
        words = line.split()
        if not words:
            continue
        if words[0] == "format" and len(words) > 1:
            order = {"binary_little_endian": "<", "binary_big_endian": ">"}.get(words[1])
            if order is None:
                raise SplatFileError(f"is a .ply of the format {words[1]!r}; only binary ones are read")
        elif words[0] == "element" and len(words) == 3 and words[2].isdigit():
            elements.append((words[1], int(words[2]), []))
        elif words[0] == "property" and elements and len(words) >= 3:
            elements[-1][2].append((words[-1], None if words[1] == "list" else _PLY_TYPES.get(words[1], "")))
    if order is None:
        raise SplatFileError("has a .ply header without a format")
    return order, elements, newline + 1


def _read_ply(path):
    order, elements, offset = _ply_header(path)
    names = [name for name, _count, _properties in elements]
    if "chunk" in names:
        raise SplatFileError("is a compressed .ply (chunks of packed splats), which is not read; a plain 3DGS .ply, .spz or .splat is")
    if "vertex" not in names:
        raise SplatFileError("is a .ply without a vertex element")
    for name, count, properties in elements:
        if any(kind is None or kind == "" for _name, kind in properties):
            raise SplatFileError(f"has a .ply element {name!r} with properties of a kind that is not read")
        row = np.dtype([(prop, order + kind) for prop, kind in properties])
        if name == "vertex":
            break
        offset += count * row.itemsize
    held = set(row.names)
    missing = [prop for prop in _PLY_NEEDED if prop not in held]
    if missing:
        raise SplatFileError("is a .ply without the properties of Gaussian splats (it lacks " + ", ".join(missing) + ")")
    if os.path.getsize(path) < offset + count * row.itemsize:
        raise SplatFileError(f"is cut short: its header promises {count} splats")
    if count == 0:
        raise SplatFileError("holds no splats")
    # Mapped, not read: only the columns used are ever in memory, each as it is copied.
    if all(kind == "f4" for _name, kind in properties):
        # All float, as the reference code writes it: one table, whose columns are picked in one go.
        table = np.memmap(path, dtype=order + "f4", mode="r", offset=offset, shape=(count, len(properties)))
        index = {prop: column for column, (prop, _kind) in enumerate(properties)}

        def columns(props):
            return table[:, [index[prop] for prop in props]].astype(np.float32)
    else:
        table = np.memmap(path, dtype=row, mode="r", offset=offset, shape=(count,))

        def columns(props):
            out = np.empty((count, len(props)), np.float32)
            for column, prop in enumerate(props):
                out[:, column] = table[prop]
            return out
    try:
        positions = columns(("x", "y", "z"))
        scales = columns(("scale_0", "scale_1", "scale_2"))
        np.exp(scales, out=scales)
        rotations = columns(("rot_0", "rot_1", "rot_2", "rot_3"))
        base = columns(("f_dc_0", "f_dc_1", "f_dc_2", "opacity"))
        with np.errstate(over="ignore"):
            base[:, 3] = 1.0 / (1.0 + np.exp(-base[:, 3]))
        # f_rest_<i>: all of red, then green, then blue; as many per channel as the file has.
        rest = 0
        while f"f_rest_{rest}" in held:
            rest += 1
        per_channel = rest // 3
        kept = SH_COUNTS[degree_of(per_channel)]
        sh = columns([f"f_rest_{channel * per_channel + index}" for index in range(kept) for channel in range(3)]).reshape(count, kept, 3)
    finally:
        table._mmap.close()
    return Splats(positions, scales, rotations, base, sh)


# --- .spz ---------------------------------------------------------------------------------------

_SPZ_MAGIC = 0x5053474E
_SPZ_COLOR_SCALE = 0.15


def _read_spz(path):
    try:
        with gzip.open(path, "rb") as file:
            data = file.read()
    except (OSError, EOFError, zlib.error) as error:
        if isinstance(error, FileNotFoundError):
            raise
        raise SplatFileError(f"is not a readable .spz file ({error})") from error
    if len(data) < 16 or int.from_bytes(data[0:4], "little") != _SPZ_MAGIC:
        raise SplatFileError("is not an .spz file")
    version, count = int.from_bytes(data[4:8], "little"), int.from_bytes(data[8:12], "little")
    degree, fraction_bits = data[12], data[13]
    if version not in (2, 3):
        raise SplatFileError(f"is an .spz of version {version}; versions 2 and 3 are read")
    if degree > 3:
        raise SplatFileError(f"is an .spz with harmonics of degree {degree}")
    per_channel = SH_COUNTS[degree]
    rotation_bytes = 3 if version == 2 else 4
    sizes = (9, 1, 3, 3, rotation_bytes, per_channel * 3)
    if len(data) < 16 + count * sum(sizes):
        raise SplatFileError(f"is cut short: its header promises {count} splats")
    if count == 0:
        raise SplatFileError("holds no splats")
    parts, at = [], 16
    for size in sizes:
        parts.append(np.frombuffer(data, np.uint8, count * size, at).reshape(count, size))
        at += count * size
    raw_positions, raw_alphas, raw_colors, raw_scales, raw_rotations, raw_sh = parts

    # Positions: three bytes each, a signed fixed point number.
    fixed = raw_positions.reshape(count, 3, 3).astype(np.int32)
    whole = fixed[:, :, 0] | (fixed[:, :, 1] << 8) | (fixed[:, :, 2] << 16)
    whole -= (whole & 0x800000) << 1
    positions = (whole / float(1 << fraction_bits)).astype(np.float32)
    base = np.empty((count, 4), np.float32)
    base[:, :3] = (raw_colors / 255.0 - 0.5) / _SPZ_COLOR_SCALE
    base[:, 3] = raw_alphas[:, 0] / 255.0
    scales = np.exp(raw_scales / 16.0 - 10.0).astype(np.float32)
    rotations = np.empty((count, 4), np.float32)        # w x y z
    if version == 2:
        # x y z as bytes; w is what is left of a unit quaternion, never negative.
        xyz = raw_rotations / 127.5 - 1.0
        rotations[:, 1:] = xyz
        rotations[:, 0] = np.sqrt(np.maximum(0.0, 1.0 - (xyz * xyz).sum(axis=1)))
    else:
        # The three smaller of x y z w, ten bits each (nine and a sign) from the low end, last one first; two bits name the largest.
        packed = raw_rotations.astype(np.uint32)
        packed = packed[:, 0] | (packed[:, 1] << 8) | (packed[:, 2] << 16) | (packed[:, 3] << 24)
        largest = (packed >> 30).astype(np.int64)
        xyzw = np.zeros((count, 4), np.float64)
        rows = np.arange(count)
        for index in (3, 2, 1, 0):
            stored = largest != index
            value = (packed & 0x1FF) / 511.0 * np.sqrt(0.5)
            value = np.where((packed >> 9) & 1, -value, value)
            xyzw[rows[stored], index] = value[stored]
            packed = np.where(stored, packed >> 10, packed)
        xyzw[rows, largest] = np.sqrt(np.maximum(0.0, 1.0 - (xyzw * xyzw).sum(axis=1)))
        rotations[:, 0], rotations[:, 1:] = xyzw[:, 3], xyzw[:, :3]
    sh = ((raw_sh.reshape(count, per_channel, 3).astype(np.float32) - 128.0) / 128.0)

    # From the file's axes (y up, z towards the viewer) to the .ply's (y down, z forward): half a turn about x.
    splats = Splats(positions, scales, rotations, base, sh)
    splats.flip((1, -1, -1))
    return splats


# --- .splat -------------------------------------------------------------------------------------

_SPLAT_ROW = np.dtype([("position", "<f4", 3), ("scale", "<f4", 3), ("color", "u1", 4), ("rotation", "u1", 4)])


def _read_splat(path):
    size = os.path.getsize(path)
    if size % _SPLAT_ROW.itemsize:
        raise SplatFileError(f"is not a .splat file (its size is no multiple of {_SPLAT_ROW.itemsize} bytes)")
    rows = np.fromfile(path, dtype=_SPLAT_ROW)
    count = len(rows)
    base = np.empty((count, 4), np.float32)
    base[:, :3] = (rows["color"][:, :3] / 255.0 - 0.5) / SH_C0
    base[:, 3] = rows["color"][:, 3] / 255.0
    rotations = ((rows["rotation"].astype(np.float32) - 128.0) / 128.0)       # w x y z
    return Splats(rows["position"].copy(), rows["scale"].copy(), rotations, base, np.empty((count, 0, 3), np.float32))
