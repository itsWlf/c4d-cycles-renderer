# SPDX-License-Identifier: GPL-3.0-or-later
"""The way back (0.4.0, R1): the scene Blender has open, read into the protocol's scene items and written as a
Cycles Render Scene file (.crs), which the Cinema 4D plugin opens.

The file and its fields are defined in protocol/protocol.md, "A Cycles Render Scene file": the same items a
`scene` request carries, read the other way (plus `parent` and `name` for the hierarchy), the render settings
as a `settings` request's fields, and a report of what the items could not say.

This package is used by the add-on's File > Export entry in a person's Blender (bridge/__init__.py, which imports
it only when the export runs) and can be used by the bridge's own start; it imports relatively and does nothing
when imported. It reads the scene and writes files; it changes nothing in Blender.

    from c4d_bridge import export_crs
    result = export_crs.export("C:/scenes/shot.crs", selection_only=False)
    result.report       # sentences: what was left out or written otherwise
"""

import os
import time

import bpy

from .. import BRIDGE_VERSION
from . import crs_file, settings
from .state import ExportState
from .walk import Walker


class ExportResult:
    """What an export wrote: `path`, `bytes`, `seconds`, `counts` ({what: how many}), `files` (written beside the
    .crs), `report` (sentences), `left_out` (how many things the report counts as left out)."""

    def __init__(self, path, size, seconds, state):
        self.path, self.bytes, self.seconds = path, size, seconds
        self.counts = dict(state.counts)
        self.files = list(state.files)
        self.report = state.report.sentences()
        self.left_out = state.report.left_out

    def summary(self):
        """One line: what was written."""
        order = ("objects", "instancers", "instances", "lights", "cameras", "volumes", "hair curves", "points", "materials",
                 "pictures", "collections", "empties")
        parts = [f"{self.counts[key]} {key}" for key in order if self.counts.get(key)]
        size = f"{self.bytes / 1048576:.1f} MB" if self.bytes >= 1048576 else f"{max(1, self.bytes // 1024)} KB"
        return f"{os.path.basename(self.path)} ({size}, {self.seconds:.2f} s): " + (", ".join(parts) or "nothing to write")


def export(path, context=None, selection_only=False, copy_files=False):
    """Write the scene of `context` (default: Blender's current one) as a .crs file at `path`.

    selection_only: only the selected objects (and the instances they make); the world and the render settings
    are written all the same. copy_files: every picture and volume file is copied into the folder beside the .crs
    ("<name>_files") and named by a relative path, so that the folder can travel; without it only what Blender holds
    in memory is written there (packed and generated pictures, packed volumes, IES texts) and files on disk are
    named by their absolute paths. Modifiers and geometry nodes are always applied. Returns an ExportResult.
    """
    started = time.perf_counter()
    context = context or bpy.context
    path = os.path.abspath(path)
    scene, view_layer = context.scene, context.view_layer
    state = ExportState(path, copy_files)
    depsgraph = context.evaluated_depsgraph_get()
    Walker(state, scene, view_layer, depsgraph, selection_only).run()
    render_settings, render = settings.read(state, scene, view_layer)
    header = {
        "op": "scene_file",
        "items": state.items,
        "settings": render_settings,
        "render": render,
        "frame": scene.frame_current,
        "report": state.report.sentences(),
        "source": {"application": "Blender", "version": bpy.app.version_string, "bridge": BRIDGE_VERSION,
                   "file": os.path.basename(bpy.data.filepath), "scene": scene.name, "selection_only": bool(selection_only)},
    }
    size = crs_file.write(path, header, state.blobs)
    return ExportResult(path, size, time.perf_counter() - started, state)
