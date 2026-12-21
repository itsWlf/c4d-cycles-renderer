# SPDX-License-Identifier: GPL-3.0-or-later
"""Camera builder."""

import hashlib
import os

import bpy
from mathutils import Matrix

from .common import matrix_from, place

# The custom property of a camera's data that says what its custom (OSL) lens was compiled from, so that a camera moved in the
# viewport is not compiled again (compiling takes a few tenths of a second).
_CUSTOM_KEY = "c4d_custom_lens"
# The Cycles back ends whose kernels run an OSL camera: the CPU and OptiX (measured with Blender 5.2.3 on an RTX 4090: the same
# picture as the CPU's with OptiX, black with CUDA; Cycles' devices with OSL are the CPU and OptiX).
_OSL_CAMERA_BACKENDS = ("OPTIX",)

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


def _osl_camera_device_problem(scene):
    """Why Cycles cannot run an OSL camera with the scene's device, or None where it can (or the engine is not Cycles)."""
    if scene.render.engine != 'CYCLES' or scene.cycles.device != 'GPU':
        return None
    try:
        backend = bpy.context.preferences.addons["cycles"].preferences.compute_device_type
    except (KeyError, AttributeError):
        return None
    if backend in _OSL_CAMERA_BACKENDS or backend == 'NONE':
        return None
    return f"Cycles runs a custom (OSL) camera on the CPU or with OptiX only, and renders on {backend} here"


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


def _custom_lens(scene, camera, item):
    """Blender's custom camera (Blender 5.0 and later) of the OSL script of the item's `custom` (protocol.md, `camera`), compiled by
    Cycles' own add-on as Blender's Lens panel compiles it, and its parameters set. Returns True when the camera is a custom one;
    False when it renders as a perspective camera instead, said in a warning: no script, a script that does not compile, a file
    that is not there, or a device that cannot run it."""
    custom = item.get("custom") or {}
    label = f"camera {item['id']!r}"
    from_file = custom.get("source") == "FILE"
    path = custom.get("filepath", "") if from_file else ""
    code = custom.get("code", "") if not from_file else ""
    if (from_file and not path) or (not from_file and not code.strip()):
        scene.warn(f"{label}: its custom (OSL) lens has no script; it renders as a perspective camera")
        return False
    if from_file and not os.path.isfile(path):
        scene.warn(f"{label}: the file {path!r} of its custom (OSL) lens is not there; it renders as a perspective camera")
        return False
    problem = _osl_camera_device_problem(bpy.context.scene)
    if problem:
        scene.warn(f"{label}: {problem}; it renders as a perspective camera. Choose the CPU, or OptiX in the Cycles Render preferences.")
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
            scene.warn(f"{label}: its custom (OSL) lens did not compile ({'; '.join(reports) or 'no report'}; Blender's console shows the "
                       f"compiler's errors); it renders as a perspective camera")
            return False
        camera[_CUSTOM_KEY] = key
    # The parameters: those given, as the type the script's default has; the others keep the script's defaults.
    properties = camera.cycles_custom
    known = list(properties.keys())
    for parameter in custom.get("parameters", ()):
        name, value = parameter.get("name"), parameter.get("value")
        if name not in known:
            scene.warn(f"{label}: its custom (OSL) lens has no parameter {name!r} (it has {', '.join(known) or 'none'})")
            continue
        converted = _custom_value(properties[name], value)
        if converted is None:
            scene.warn(f"{label}: the value {value!r} does not suit the parameter {name!r} of its custom (OSL) lens; the script's default is kept")
            continue
        properties[name] = converted
    camera.type = 'CUSTOM'
    return True


def build_camera(scene, item, blobs):
    """A `camera` item: lens, sensor, shift, clipping, panorama, custom lens and depth of field, and its place."""
    # A camera that exists is changed in place: moving the view is the most frequent edit of all.
    existing = scene.objects.get(item["id"])
    camera = existing.data if existing is not None and existing.type == 'CAMERA' else bpy.data.cameras.new(item["id"])
    kind = item.get("type", "PERSP")
    # A custom lens is set below, once the script is known to compile (a type Blender 5.0 and later have).
    camera.type = 'PERSP' if kind == "CUSTOM" else kind
    camera.sensor_fit = 'HORIZONTAL'
    camera.sensor_width = item.get("sensor_width", 36.0)
    camera.lens = item.get("lens", 50.0)
    camera.ortho_scale = item.get("ortho_scale", 6.0)
    camera.shift_x = item.get("shift_x", 0.0)
    camera.shift_y = item.get("shift_y", 0.0)
    camera.clip_start = item.get("clip_start", 0.1)
    camera.clip_end = item.get("clip_end", 1000.0)

    panorama = item.get("panorama") or {}
    for name, value in panorama.items():
        if name not in _PANORAMA_PROPERTIES:
            scene.warn(f"camera {item['id']!r}: unknown panorama setting {name!r}")
            continue
        setattr(camera, name, value)

    if kind == "CUSTOM":
        _custom_lens(scene, camera, item)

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
