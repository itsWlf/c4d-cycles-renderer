# SPDX-License-Identifier: GPL-3.0-or-later
"""What one export collects: the items, their blobs, the ids handed out, the files written beside the
.crs file, and the report."""

import os
import re
import shutil

import numpy as np

from .report import Report


class ExportState:
    """The description being written to `path`."""

    def __init__(self, path, copy_files=False):
        self.path = os.path.abspath(path)
        self.folder = os.path.dirname(self.path)
        stem = os.path.splitext(os.path.basename(self.path))[0]
        # Files the description needs and Blender holds only in memory (packed pictures, generated
        # ones, an IES text, packed volumes) go here, and with `copy_files` every picture and volume.
        self.files_folder = stem + "_files"
        self.copy_files = copy_files
        self.items = []
        self.blobs = []
        self.report = Report()
        self.files = []             # absolute paths of the files written beside the .crs
        self.counts = {}            # what was written, for the summary
        self.image_ids = {}         # picture pointer -> item id (None: not written)
        self.material_ids = {}      # material pointer -> item id
        self._next = {}
        self._file_names = set()
        self._copied = {}           # source path -> the path written into the description

    # --- ids and counts ------------------------------------------------------------------------------
    def new_id(self, prefix):
        """A new item id: the prefix and a number (`object_3`)."""
        number = self._next.get(prefix, 0) + 1
        self._next[prefix] = number
        return f"{prefix}_{number}"

    def count(self, what, n=1):
        self.counts[what] = self.counts.get(what, 0) + n

    # --- blobs -----------------------------------------------------------------------------------------
    def first_blob(self):
        """The frame index the next blob gets: an item's `blobs`."""
        return len(self.blobs)

    def blob(self, array, base, dtype):
        """Add one blob (a numpy array or anything numpy can make one of) and return its index counted from
        `base`, the item's first blob."""
        data = np.ascontiguousarray(array, dtype=dtype)
        self.blobs.append(data.tobytes())
        return len(self.blobs) - 1 - base

    # --- files -----------------------------------------------------------------------------------------
    def beside(self, name, extension):
        """A new file in the folder beside the .crs: (absolute path to write, the path the description
        names, relative to the .crs file's folder with "/"). The folder is made."""
        base = re.sub(r'[\\/:*?"<>|\x00-\x1f]', "_", name).strip(" .") or "file"
        extension = extension if extension.startswith(".") or not extension else "." + extension
        candidate, number = base + extension, 1
        while candidate.lower() in self._file_names:
            number += 1
            candidate = f"{base}_{number}{extension}"
        self._file_names.add(candidate.lower())
        folder = os.path.join(self.folder, self.files_folder)
        os.makedirs(folder, exist_ok=True)
        absolute = os.path.join(folder, candidate)
        self.files.append(absolute)
        return absolute, f"{self.files_folder}/{candidate}"

    def file_path(self, source):
        """What the description names for a file on disk: its absolute path, or with `copy_files` a copy
        beside the .crs by its relative path. A file that is not there keeps its path (and is reported by
        the caller)."""
        source = os.path.normpath(os.path.abspath(source))
        if not self.copy_files or not os.path.isfile(source):
            return source
        if source not in self._copied:
            name, extension = os.path.splitext(os.path.basename(source))
            absolute, relative = self.beside(name, extension)
            shutil.copyfile(source, absolute)
            self._copied[source] = relative
        return self._copied[source]
