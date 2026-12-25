# SPDX-License-Identifier: GPL-3.0-or-later
"""The `save_blend` operation: the scene this Blender holds, saved as a .blend file that a plain Blender
opens and renders without the bridge (protocol/protocol.md, "Saving a Blender file").

The running session is never changed (docs/architecture.md, decision 49): this Blender only writes a copy
of everything it holds (`wm.save_as_mainfile` with `copy`) into a folder of its own. A second Blender, this
one's own program started in the background with factory settings, opens that copy without its window
layout and makes it a file a person can use (finish.py): every scene but the rendered one taken out, the
helpers only the session needs removed, Cinema 4D's names given, the camera and the resolution of the
document set, Line Art aimed at the scene's camera, the pictures that do not last packed and the volumes
that do not last pointed at copies beside the file; then it saves the file where it was asked to. What has
to be done is worked out here, where the bridge knows its items, and handed over as a plan; finish.py
knows nothing but the plan.

Why not change the session and change it back: what the file needs differs from what the live render reads
(another camera, another resolution, a volume pointed at another file, Line Art aimed elsewhere), and each
such change makes the live render start over or load data again, twice. The copy costs a Blender's start
and a load of the scene instead (measured: docs/reference/blender.md, "Saving a Blender file").
"""

import json
import os
import shutil
import subprocess
import sys
import tempfile
import time

import bpy

from ..errors import RequestError
from ..scene import environments, lines as line_art
from ..scene import trace_sets
from ..scene.common import MOTION_SHUTTER_FRAMES, matrix_from

FINISH_SCRIPT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "finish.py")

# The longest the second Blender may take: its start (about 1.5 s), loading the copy and saving the file,
# which for a scene of gigabytes is minutes.
FINISH_TIMEOUT_SECONDS = 1800.0

# The folder the copied volumes go into, beside the file: "<name of the file>_files".
FILES_SUFFIX = "_files"

# Custom properties the bridge keeps on objects for itself (scene/objects.py, scene/cameras.py): no use in a file.
BOOKKEEPING_PROPERTIES = ("_c4d_bridge_properties", "c4d_camera_shear")

# The fields of a `camera` item that place and frame it (protocol.md, `camera`); `camera` of the request
# takes them all.
_CAMERA_FIELDS = ("matrix", "type", "lens", "sensor_width", "ortho_scale", "panorama", "shift_x", "shift_y", "clip_start",
                  "clip_end", "dof", "motion")


def save(scene, header, window=None):
    """Handle a `save_blend` request (protocol.md). `scene` is the bridge's Scene, `window` the viewport's
    window in a windowed Blender (None in the background). Returns (reply fields, blobs)."""
    started = time.perf_counter()
    target = _target(header)
    folders = _folders(header.get("folders", ()))
    pack = bool(header.get("pack", False))
    names = header.get("names") or {}
    if not isinstance(names, dict) or not all(isinstance(key, str) and isinstance(value, str) for key, value in names.items()):
        raise RequestError("bad_request", "save_blend: names must map item ids to names")
    camera = header.get("camera")
    # `camera` false: a file without a camera (a Cycles Proxy's file, which a proxy shows without its camera).
    no_camera = camera is False
    if no_camera:
        camera = None
    elif camera is not None and (not isinstance(camera, dict) or "matrix" not in camera):
        raise RequestError("bad_request", "save_blend: camera must be the fields of a camera item, with its matrix, or false")
    width, height = header.get("width"), header.get("height")
    if (width is None) != (height is None) or (width is not None and (int(width) < 1 or int(height) < 1)):
        raise RequestError("bad_request", "save_blend: width and height go together and must be positive")
    aspect = float(header.get("pixel_aspect", 1.0))
    if aspect <= 0.0:
        raise RequestError("bad_request", "save_blend: pixel_aspect must be positive")

    blender_scene = bpy.context.scene
    render = blender_scene.render
    picture_width = int(width) if width is not None else int(render.resolution_x * render.resolution_percentage / 100)
    warnings = []
    plan = {
        "target": target,
        "scene": blender_scene.name,
        "resolution": [int(width), int(height), aspect] if width is not None else None,
        "remove_objects": [],
        "renames": [],
        "camera": None,
        "lines": [],
        "pack_images": [],
        "volumes": [],
        "trace_sets": trace_sets.describe_for_file(scene),
        "bookkeeping": list(BOOKKEEPING_PROPERTIES),
        # The shutter the session's motion keys are made for (one frame either side of the current frame,
        # scene/common.py), which the final driver sets only when it renders (final/__init__.py): without it
        # the file's motion blur would be a quarter of the render's (Blender's default shutter is 0.5 frames).
        "motion_blur_shutter": MOTION_SHUTTER_FRAMES,
    }

    # The camera of the document: built in the copy, and the one the session renders through left out.
    view = None
    if no_camera:
        current = blender_scene.camera
        if current is not None:
            plan["remove_objects"].append(current.name)
            if current.parent is not None and current.parent.get("c4d_camera_shear"):
                plan["remove_objects"].append(current.parent.name)
    elif camera is not None:
        fields = {key: camera[key] for key in _CAMERA_FIELDS if key in camera}
        camera_id = str(camera.get("id") or "camera")
        plan["camera"] = {"fields": fields, "id": camera_id, "name": names.get(camera_id) or "Camera"}
        current = blender_scene.camera
        if current is not None:
            plan["remove_objects"].append(current.name)
            if current.parent is not None and current.parent.get("c4d_camera_shear"):
                plan["remove_objects"].append(current.parent.name)
        view = (matrix_from(fields), fields.get("type", "PERSP"), float(fields.get("lens", 50.0)), float(fields.get("sensor_width", 36.0)),
                float(fields.get("ortho_scale", 6.0)), float(fields.get("clip_start", 0.1)))
    elif blender_scene.camera is not None and blender_scene.camera.type == 'CAMERA':
        data = blender_scene.camera.data
        view = (blender_scene.camera.matrix_world.copy(), data.type, data.lens, data.sensor_width, data.ortho_scale, data.clip_start)
    else:
        warnings.append("The scene has no camera: the file has none either.")

    _plan_names(scene, names, plan)
    _plan_lines(scene, view, picture_width, plan)
    files = _plan_files(target, folders, pack, plan, warnings)

    work = tempfile.mkdtemp(prefix="c4d_bridge_save_")
    try:
        source = os.path.join(work, "session.blend")
        _save_copy(source, window)
        plan["source"] = source
        plan["result"] = os.path.join(work, "result.json")
        plan_path = os.path.join(work, "plan.json")
        with open(plan_path, "w", encoding="utf-8") as handle:
            json.dump(plan, handle)
        result = _finish(plan_path, plan["result"], os.path.join(work, "finish.log"))
    finally:
        shutil.rmtree(work, ignore_errors=True)
    warnings.extend(result.get("warnings", ()))
    return {
        "path": target,
        "files": files,
        "packed": result.get("packed", []),
        "bytes": os.path.getsize(target) if os.path.isfile(target) else 0,
        "seconds": time.perf_counter() - started,
        "warnings": warnings,
    }, ()


def _target(header):
    """The file to write, absolute and ending in .blend; its folder is made."""
    path = header.get("path")
    if not isinstance(path, str) or not path.strip():
        raise RequestError("bad_request", "save_blend needs a path")
    path = os.path.abspath(path)
    if not path.lower().endswith(".blend"):
        raise RequestError("bad_request", f"save_blend: {path} is not a .blend file")
    if os.path.isdir(path):
        raise RequestError("bad_request", f"save_blend: {path} is a folder")
    folder = os.path.dirname(path)
    try:
        os.makedirs(folder, exist_ok=True)
    except OSError as error:
        raise RequestError("bad_request", f"save_blend: the folder {folder} cannot be made ({error})") from error
    return path


def _folders(values):
    """The session's folders as normalised absolute paths, each ending in a separator."""
    if not isinstance(values, (list, tuple)):
        raise RequestError("bad_request", "save_blend: folders must be a list of paths")
    found = []
    for value in values:
        if isinstance(value, str) and value.strip():
            found.append(os.path.join(os.path.normcase(os.path.abspath(value)), ""))
    return found


def _inside(path, folders):
    """True when the file at `path` lies in one of `folders` (or below)."""
    normal = os.path.normcase(os.path.abspath(path))
    return any(normal.startswith(folder) for folder in folders)


def _plan_names(scene, names, plan):
    """What each item's datablocks are called in the file: the object of an item that is an object, the
    material of a material. An instancer's prototype, parts and node groups take the name its object ends up
    with (after Blender made it unique), with a suffix: {"collection", "name" (now), "new", "follows" (the
    index of the rename whose result is the base, or None), "suffix"}."""
    renames = plan["renames"]

    def add(collection, current, new=None, follows=None, suffix=""):
        renames.append({"collection": collection, "name": current, "new": new, "follows": follows, "suffix": suffix})
        return len(renames) - 1

    for item_id, name in names.items():
        if not name:
            continue
        obj = scene.objects.get(item_id)
        if obj is not None and obj.name not in plan["remove_objects"]:
            holder = add("objects", obj.name, name)
            for number, lamp in enumerate(trace_sets.further_lamps(scene, item_id)):
                add("objects", lamp.name, follows=holder, suffix=f".trace{number + 1}")
            parts = scene.instancers.get(item_id)
            if parts is not None:
                add("objects", parts["prototype"].name, follows=holder, suffix=".prototype")
                add("node_groups", parts["group"].name, follows=holder)
                for index, part in enumerate(parts["part_objects"]):
                    add("objects", part.name, follows=holder, suffix=f".part{index}")
                if parts["join_group"] is not None:
                    add("node_groups", parts["join_group"].name, follows=holder, suffix=".join")
        environment = scene.environments.get(item_id)
        if environment is not None and environment["group"] is not None:
            holder = add("node_groups", environment["group"].name, name)
            add("collections", environment["collection"].name, name)
            for light in environments.lights_of(scene, item_id) + trace_sets.further_lamps(scene, item_id):
                add("objects", light.name, follows=holder, suffix=".light")
        material = scene.materials.get(item_id)
        if material is not None:
            holder = add("materials", material.name, name)
            for number, copy in enumerate(trace_sets.copies_of_material(scene, item_id)):
                add("materials", copy.name, follows=holder, suffix=f".trace{number + 1}")


def _plan_lines(scene, view, picture_width, plan):
    """Line Art in the file: the viewport's helper camera goes, the items that follow the render's camera
    follow the scene's camera (Line Art's own default), and a width in pixels is one of the file's picture
    as the file's camera sees it."""
    helper = line_art._view.get("camera")
    if helper is not None:
        try:
            plan["remove_objects"].append(helper.name)
        except ReferenceError:
            pass
    for item_id, entry in scene.lines.items():
        group = scene.line_groups.get(entry["group"])
        if group is None:
            continue
        radius = None
        if entry["pixels"] is not None and view is not None:
            size = line_art._pixel_size(view, line_art._centre(scene, entry), picture_width)
            if size:
                radius = max(1e-7, entry["pixels"] * size)
        plan["lines"].append({"object": group["object"].name, "modifier": entry["modifier"].name,
                              "render_camera": entry["camera_id"] == line_art._RENDER_CAMERA, "radius": radius})


def _plan_files(target, folders, pack, plan, warnings):
    """Which pictures are packed, and which volumes are copied beside the file (copied here, now).
    Returns the paths of the copies."""
    for image in bpy.data.images:
        if image.source not in ('FILE', 'SEQUENCE', 'TILED') or not image.filepath or image.packed_file is not None or image.users == 0:
            continue
        path = bpy.path.abspath(image.filepath)
        if _inside(path, folders) or pack:
            if image.source != 'FILE':
                warnings.append(f"The picture {path} is a sequence or has tiles: it is not packed and stays where it is.")
            else:
                plan["pack_images"].append(image.name)

    stem = os.path.splitext(os.path.basename(target))[0]
    beside = os.path.join(os.path.dirname(target), stem + FILES_SUFFIX)
    copies, taken = [], set()
    for volume in bpy.data.volumes:
        if not volume.filepath or volume.users == 0 or volume.packed_file is not None:
            continue
        path = bpy.path.abspath(volume.filepath)
        if not (_inside(path, folders) or pack):
            continue
        if volume.is_sequence:
            warnings.append(f"The volume {path} is a sequence of files: it is not copied and stays where it is.")
            continue
        if not os.path.isfile(path):
            warnings.append(f"The volume file {path} was not found: it is not copied, and the file shows nothing for it.")
            continue
        name = os.path.basename(path)
        base, extension = os.path.splitext(name)
        number = 1
        while name.lower() in taken:
            number += 1
            name = f"{base}_{number}{extension}"
        taken.add(name.lower())
        os.makedirs(beside, exist_ok=True)
        copy = os.path.join(beside, name)
        if os.path.normcase(os.path.abspath(copy)) != os.path.normcase(os.path.abspath(path)):
            shutil.copyfile(path, copy)
        copies.append(copy)
        plan["volumes"].append([volume.name, "//" + stem + FILES_SUFFIX + "/" + name])
    if pack:
        for library in bpy.data.libraries:
            warnings.append(f"The linked Blender file {bpy.path.abspath(library.filepath)} stays linked by its path; it is not packed.")
    return copies


def _save_copy(path, window):
    """Write everything this Blender holds to `path`, changing nothing of it: a copy, with every path as it
    is, and without a thumbnail (in a windowed Blender that would be a render of the camera's view)."""
    preferences = bpy.context.preferences.filepaths
    preview = preferences.file_preview_type
    preferences.file_preview_type = 'NONE'
    try:
        override = {"window": window} if window is not None else {}
        with bpy.context.temp_override(**override):
            result = bpy.ops.wm.save_as_mainfile(filepath=path, copy=True, relative_remap=False, compress=False, check_existing=False)
    finally:
        preferences.file_preview_type = preview
    if 'FINISHED' not in result or not os.path.isfile(path):
        raise RequestError("internal", f"Blender could not write the copy of its scene to {path}")


def _finish(plan_path, result_path, log_path):
    """Run finish.py in a Blender of its own and return what it reports."""
    command = [bpy.app.binary_path, "--background", "--factory-startup", "-noaudio", "--python-exit-code", "1",
               "--python", FINISH_SCRIPT, "--", plan_path]
    flags = getattr(subprocess, "CREATE_NO_WINDOW", 0) if sys.platform == "win32" else 0
    with open(log_path, "w", encoding="utf-8", errors="replace") as log:
        process = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT, creationflags=flags)
        try:
            code = process.wait(timeout=FINISH_TIMEOUT_SECONDS)
        except subprocess.TimeoutExpired:
            process.kill()      # this bridge's own child, by its handle
            process.wait()
            raise RequestError("internal", "the Blender that writes the file did not finish in time") from None
    result = None
    if os.path.isfile(result_path):
        with open(result_path, encoding="utf-8") as handle:
            result = json.load(handle)
    if code != 0 or result is None or result.get("error"):
        with open(log_path, encoding="utf-8", errors="replace") as handle:
            tail = handle.read()[-3000:]
        reason = (result or {}).get("error") or f"exit code {code}"
        raise RequestError("internal", f"the Blender that writes the file failed ({reason}):\n{tail}")
    return result
