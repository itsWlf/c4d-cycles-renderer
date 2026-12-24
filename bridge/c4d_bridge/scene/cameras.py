# SPDX-License-Identifier: GPL-3.0-or-later
"""Camera builder."""

import hashlib
import os

import bpy
from mathutils import Matrix

from .common import matrix_from, place
from .osl import device_problem

# The custom property of a camera's data that says what its custom (OSL) lens was compiled from, so that a camera moved in the
# viewport is not compiled again (compiling takes a few tenths of a second).
_CUSTOM_KEY = "c4d_custom_lens"

# Blender's panorama settings a `camera` item may carry in `panorama` (properties of the camera
# since Blender 4.x; they used to live on camera.cycles).
_PANORAMA_PROPERTIES = (
    "panorama_type", "fisheye_fov", "fisheye_lens", "latitude_min", "latitude_max", "longitude_min", "longitude_max",
    "fisheye_polynomial_k0", "fisheye_polynomial_k1", "fisheye_polynomial_k2", "fisheye_polynomial_k3",
    "fisheye_polynomial_k4", "central_cylindrical_range_u_min", "central_cylindrical_range_u_max",
    "central_cylindrical_range_v_min", "central_cylindrical_range_v_max", "central_cylindrical_radius",
)

# The custom property that marks the empty a slanted camera hangs from.
_SHEAR_MARK = "c4d_camera_shear"


def _is_sheared(matrix):
    """True when the viewing axis is not perpendicular to the picture's axes: an oblique view."""
    x, y, z = (matrix.col[i].xyz for i in range(3))
    return abs(z.normalized().dot(x.normalized())) > 1e-6 or abs(z.normalized().dot(y.normalized())) > 1e-6


def _shear_parent(obj):
    """The empty an oblique camera hangs from. Blender stores an object's own matrix as
    location, rotation and scale, which cannot hold a slant; the parent inverse matrix can,
    and Cycles keeps the slant of the resulting world matrix (it only normalises its axes)."""
    parent = obj.parent
    if parent is None or not parent.get(_SHEAR_MARK):
        parent = bpy.data.objects.new(obj.name + ".shear", None)
        parent[_SHEAR_MARK] = True
        bpy.context.scene.collection.objects.link(parent)
        obj.parent = parent
    parent.matrix_world = Matrix.Identity(4)
    return parent


def remove_shear_parent(obj):
    """Detach and delete the empty of an oblique camera, if it has one."""
    parent = obj.parent
    if parent is not None and parent.get(_SHEAR_MARK):
        obj.parent = None
        obj.matrix_parent_inverse = Matrix.Identity(4)
        bpy.data.objects.remove(parent)


def _custom_value(current, value):
    """`value` of the protocol as the type of the parameter's value `current` holds, or None where it cannot be."""
    if isinstance(current, bool):
        return bool(value) if isinstance(value, (bool, int, float)) else None
    if isinstance(current, int):
        return int(round(value)) if isinstance(value, (bool, int, float)) else None
    if isinstance(current, float):
        return float(value) if isinstance(value, (bool, int, float)) else None
    if isinstance(current, str):
        return value if isinstance(value, str) else None
    # An array (a point, vector or colour): as many numbers.
    try:
        length = len(current)
    except TypeError:
        return None
    if isinstance(value, list) and len(value) == length and all(isinstance(v, (int, float)) for v in value):
        kind = type(current[0]) if length else float
        return tuple(kind(v) for v in value)
    return None


def _differs(current, value):
    """Whether a parameter's value `current` is another than `value`."""
    try:
        return tuple(current) != tuple(value)
    except TypeError:
        return current != value


def _custom_lens(scene, camera, item):
    """Blender's custom camera (Blender 5.0 and later) of the OSL script of the item's `custom` (protocol.md, `camera`), compiled by
    Cycles' own add-on as Blender's Lens panel compiles it, and its parameters set. Returns True when the camera can be a custom
    one; False when another camera stands in for it (a perspective one, or the `fallback` of its `custom`), said in a warning: no
    script, a script that does not compile, a file that is not there, or a device that cannot run it."""
    custom = item.get("custom") or {}
    label = f"camera {item['id']!r}"
    # What the warnings call the lens, and what they say stands in for it: the sender's words where it gave some.
    lens = custom.get("name") or "custom (OSL) lens"
    instead = (custom.get("fallback") or {}).get("note") or "it renders as a perspective camera"
    from_file = custom.get("source") == "FILE"
    path = custom.get("filepath", "") if from_file else ""
    code = custom.get("code", "") if not from_file else ""
    if (from_file and not path) or (not from_file and not code.strip()):
        scene.warn(f"{label}: its {lens} has no script; {instead}")
        return False
    if from_file and not os.path.isfile(path):
        scene.warn(f"{label}: the file {path!r} of its {lens} is not there; {instead}")
        return False
    # Measured with Blender 5.2.3 on an RTX 4090: with OptiX the same picture as the CPU's, with CUDA black.
    problem = device_problem(bpy.context.scene, f"a {lens}" if custom.get("name") else "a custom (OSL) camera")
    if problem:
        scene.warn(f"{label}: {problem}; {instead}. Choose the CPU, or OptiX in the Cycles Render preferences.")
        return False
    if from_file:
        key = "FILE:" + path + ":" + str(os.path.getmtime(path))
    else:
        key = "TEXT:" + hashlib.md5(code.encode("utf-8"), usedforsecurity=False).hexdigest()
    if camera.get(_CUSTOM_KEY) != key:
        # The mode first: changing it empties the file and the text (rna_camera.cc, rna_Camera_custom_mode_set).
        camera[_CUSTOM_KEY] = ""
        if from_file:
            camera.custom_mode = 'EXTERNAL'
            camera.custom_filepath = path
        else:
            name = item["id"] + ".osl"
            text = bpy.data.texts.get(name) or bpy.data.texts.new(name)
            text.clear()
            text.write(code)
            camera.custom_mode = 'INTERNAL'
            camera.custom_shader = text
        reports = []
        try:
            from cycles import osl as cycles_osl
            compiled = cycles_osl.update_custom_camera_shader(camera, lambda kind, message: reports.append(message))
        except Exception as error:  # noqa: BLE001 - whatever the add-on raises, the camera falls back
            compiled = False
            reports.append(repr(error))
        if not compiled or (not from_file and not camera.custom_bytecode_hash):
            scene.warn(f"{label}: its {lens} did not compile ({'; '.join(reports) or 'no report'}; Blender's console shows the "
                       f"compiler's errors); {instead}")
            return False
        camera[_CUSTOM_KEY] = key
    # The parameters: those given, as the type the script's default has; the others have the script's defaults, also one that
    # was given before (the camera is changed in place). A value is set only where it is another one: Cycles makes the camera's
    # shader anew for a changed value.
    properties = camera.cycles_custom
    known = list(properties.keys())
    given = set()
    for parameter in custom.get("parameters", ()):
        name, value = parameter.get("name"), parameter.get("value")
        if name not in known:
            scene.warn(f"{label}: its {lens} has no parameter {name!r} (it has {', '.join(known) or 'none'})")
            continue
        converted = _custom_value(properties[name], value)
        if converted is None:
            scene.warn(f"{label}: the value {value!r} does not suit the parameter {name!r} of its {lens}; the script's default is kept")
            continue
        given.add(name)
        if _differs(properties[name], converted):
            properties[name] = converted
    for name in known:
        if name in given:
            continue
        try:
            default = properties.id_properties_ui(name).as_dict().get("default")
        except TypeError:
            continue        # a kind of value Blender keeps no default for
        if default is not None and _differs(properties[name], default):
            properties[name] = default
    return True


def _set_lens(scene, camera, item):
    """The camera's type with what belongs to it: its panorama settings and its shift, or its custom lens (a `CUSTOM` item) and,
    where that cannot be used, the camera that stands in for it: the `fallback` of its `custom` (a type, panorama settings, a
    focal length and a shift of its own, each where given), else a perspective camera."""
    kind = item.get("type", "PERSP")
    source = item
    if kind == "CUSTOM":
        # Kept, with whether the device ran scripts, so that the choice is made again when that changes (after_settings).
        scene.custom_lenses[item["id"]] = (item, device_problem(bpy.context.scene) is None)
        if not _custom_lens(scene, camera, item):
            source = (item.get("custom") or {}).get("fallback") or {}
            kind = source.get("type", "PERSP")
            if kind not in ("PERSP", "PANO"):
                scene.warn(f"camera {item['id']!r}: the camera that stands in for its custom lens is PERSP or PANO, not {kind!r}; a perspective camera is used")
                kind = "PERSP"
    else:
        scene.custom_lenses.pop(item["id"], None)
    # (Only when it changes: a custom camera set again would be made anew by Cycles.)
    if camera.type != kind:
        camera.type = kind
    for name, value in (source.get("panorama") or {}).items():
        if name not in _PANORAMA_PROPERTIES:
            scene.warn(f"camera {item['id']!r}: unknown panorama setting {name!r}")
            continue
        setattr(camera, name, value)
    # The focal length is the item's, or the stand-in's own (a lens that shows less of the scene than its focal length says).
    camera.lens = source.get("lens", item.get("lens", 50.0))
    # Blender counts a shift otherwise for a perspective camera than for a custom or a panoramic one (docs/reference/blender.md,
    # "Lens simulation"), so the camera that stands in may bring its own.
    camera.shift_x = source.get("shift_x", item.get("shift_x", 0.0))
    camera.shift_y = source.get("shift_y", item.get("shift_y", 0.0))


def after_settings(scene, header, warnings):
    """After a `settings` request that chose a device or an engine: where the new one runs scripts and the last did not, or the
    other way round, every camera with a custom lens becomes the custom camera or what stands in for it, said in `warnings`
    where it is not the custom one. (Only on such a change: every render begins with a `settings` request, and a camera whose
    stand-in was named when it was built would be named again, as it was before the scene of the new render arrived.)"""
    if not scene.custom_lenses or not ("device" in header or "engine" in header):
        return
    runs = device_problem(bpy.context.scene) is None
    said, scene.warnings = scene.warnings, []
    try:
        for item_id, (item, ran) in list(scene.custom_lenses.items()):
            obj = scene.objects.get(item_id)
            if obj is None or obj.type != 'CAMERA':
                del scene.custom_lenses[item_id]
                continue
            if ran == runs:
                continue
            _set_lens(scene, obj.data, item)
        warnings.extend(scene.warnings)
    finally:
        scene.warnings = said


def build_camera(scene, item, blobs):
    """A `camera` item: lens, sensor, shift, clipping, panorama, custom lens and depth of field, and its place."""
    # A camera that exists is changed in place: moving the view is the most frequent edit of all.
    existing = scene.objects.get(item["id"])
    camera = existing.data if existing is not None and existing.type == 'CAMERA' else bpy.data.cameras.new(item["id"])
    camera.sensor_fit = 'HORIZONTAL'
    camera.sensor_width = item.get("sensor_width", 36.0)
    camera.ortho_scale = item.get("ortho_scale", 6.0)
    camera.clip_start = item.get("clip_start", 0.1)
    camera.clip_end = item.get("clip_end", 1000.0)
    _set_lens(scene, camera, item)

    dof = item.get("dof")
    camera.dof.use_dof = dof is not None
    if dof is not None:
        camera.dof.focus_distance = dof["focus_distance"]
        camera.dof.aperture_fstop = dof["fstop"]
        camera.dof.aperture_blades = dof.get("blades", 0)
        camera.dof.aperture_rotation = dof.get("rotation", 0.0)
        camera.dof.aperture_ratio = dof.get("ratio", 1.0)

    obj = scene.link(item["id"], camera)
    matrix = matrix_from(item)
    if _is_sheared(matrix):
        # An oblique view (protocol.md, `camera`): the world matrix is the parent inverse matrix.
        if obj.animation_data is not None:
            obj.animation_data_clear()
        parent = _shear_parent(obj)
        obj.matrix_parent_inverse = parent.matrix_world.inverted() @ matrix
        obj.matrix_basis = Matrix.Identity(4)
    else:
        remove_shear_parent(obj)
        place(obj, item)
    if item.get("active"):
        bpy.context.scene.camera = obj
