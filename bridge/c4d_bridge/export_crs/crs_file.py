# SPDX-License-Identifier: GPL-3.0-or-later
"""The Cycles Render Scene file (.crs): a file prefix and one frame of the bridge protocol on disk.

The format is defined in protocol/protocol.md, "A Cycles Render Scene file". Pure standard library
and free of bpy, like protocol.py, so tests and other tools can use it too.
"""

import json
import os
import struct

from .. import protocol

# What a .crs file starts with: eight bytes no text file starts with.
MAGIC = b"CRSCENE\x1a"
# The format version this writer writes, and the oldest reader version that can read what it writes:
# a reader of version N reads a file whose `compatible` is at most N and leaves out what it does not
# know; a file of a higher `compatible` it refuses.
VERSION = 1
COMPATIBLE = 1

# magic, version, compatible, byte length of the frame that follows
_PREFIX = struct.Struct("<8sIIQ")
# The frame prefix of protocol.py: magic, protocol version, flags, header length, blob count.
_FRAME = struct.Struct("<4sHHII")

# Limits of a file's frame (larger than the socket's: a file is read from disk, not from a peer).
MAX_HEADER_BYTES = 0x7FFFFFFF
MAX_BLOBS = 1 << 24


class CrsError(Exception):
    """The file is not a Cycles Render Scene this code can read."""


def write(path, header, blobs):
    """Write `header` (a JSON object) and `blobs` (bytes-like) as a .crs file. The file is written
    under a temporary name beside `path` and renamed, so a reader never sees half a file.
    Returns the file's size in bytes."""
    payload = json.dumps(header, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
    views = [memoryview(blob).cast("B") for blob in blobs]
    if len(payload) > MAX_HEADER_BYTES or len(views) > MAX_BLOBS:
        raise CrsError(f"the scene is too large for one file ({len(payload)} bytes of header, {len(views)} blobs)")
    lengths = struct.pack(f"<{len(views)}Q", *(view.nbytes for view in views))
    frame_length = _FRAME.size + len(lengths) + len(payload) + sum(view.nbytes for view in views)
    temporary = path + ".writing"
    with open(temporary, "wb") as handle:
        handle.write(_PREFIX.pack(MAGIC, VERSION, COMPATIBLE, frame_length))
        handle.write(_FRAME.pack(protocol.MAGIC, protocol.VERSION, 0, len(payload), len(views)))
        handle.write(lengths)
        handle.write(payload)
        for view in views:
            handle.write(view)
    os.replace(temporary, path)
    return _PREFIX.size + frame_length


def read(path):
    """Read a .crs file: (header, [blobs as bytes]). Raises CrsError for a file that is not one, that
    is cut short, or that needs a newer reader."""
    with open(path, "rb") as handle:
        data = handle.read()
    if len(data) < _PREFIX.size or data[:8] != MAGIC:
        raise CrsError(f"{path} is not a Cycles Render Scene file")
    _magic, version, compatible, frame_length = _PREFIX.unpack_from(data, 0)
    if compatible > VERSION:
        raise CrsError(f"{path} needs a reader of format version {compatible} (this one reads up to {VERSION}; written as {version})")
    at = _PREFIX.size
    if len(data) < at + frame_length or frame_length < _FRAME.size:
        raise CrsError(f"{path} is cut short")
    magic, protocol_version, _flags, header_length, blob_count = _FRAME.unpack_from(data, at)
    if magic != protocol.MAGIC or protocol_version != protocol.VERSION:
        raise CrsError(f"{path} holds a frame of another protocol version ({protocol_version})")
    at += _FRAME.size
    lengths = struct.unpack_from(f"<{blob_count}Q", data, at)
    at += 8 * blob_count
    header = json.loads(data[at:at + header_length].decode("utf-8"))
    at += header_length
    blobs = []
    for length in lengths:
        blobs.append(data[at:at + length])
        at += length
    if at > len(data):
        raise CrsError(f"{path} is cut short")
    return header, blobs
