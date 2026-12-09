# SPDX-License-Identifier: GPL-3.0-or-later
"""Gaussian splats builder: a splat file shown as Blender's own splat point cloud.

Blender 5.3 renders Gaussian splats itself, in Cycles and Eevee: a point cloud whose `type` is
GAUSSIAN_SPLAT, with the attributes its importers write (measured, docs/reference/blender.md,
"Gaussian splats"): `position`, `scale` (the three sigmas), `rotation` (a quaternion w x y z),
`radiance:base` (the degree 0 harmonics coefficients of red, green and blue, and the opacity) and
`radiance:sh_0` to `radiance:sh_14` (the coefficients beyond, red green blue each). The bridge
reads the file (splat_files.py) and makes that point cloud; the item's matrix places it.

Blender 5.0 to 5.2 have nothing of the kind, and nothing is imitated there: the item builds
nothing and the reply says so, once per item.

One file is in memory once however many items show it, and it is not read again while its path,
date and size and what is taken of it (the degree, the lowest opacity) stay: an item sent again for
another place or another look only moves the object or sets its material.
"""

import os

import bpy
import numpy as np

from ..errors import RequestError
from . import splat_files
from .common import give_name, place
from .objects import assign_materials, set_visibility

# The attribute of a splat a material reads (Attribute node, type GEOMETRY): its colour as seen from where it is looked at.
RADIANCE = "radiance"
_FIRST_VERSION = "5.3"


def _supported():
    """Whether this Blender has splat point clouds."""
    kind = bpy.types.PointCloud.bl_rna.properties.get("type")
    return kind is not None and "GAUSSIAN_SPLAT" in kind.enum_items


SUPPORTED = _supported()


def build_splats(scene, item, blobs):
    """A `splats` item: the splats of the file at `path` as one object, placed by `matrix`."""
    item_id = item["id"]
    label = item.get("name") or item_id
    path = item["path"]
    if len(item["matrix"]) != 16:
        raise RequestError("bad_request", f"splats {item_id!r}: matrix is 16 numbers")
    degree, alpha_min, tint, lit = _fields(item)
    result = {"id": item_id, "built": False}
    scene.splat_results.append(result)

    if not SUPPORTED:
        result["reason"] = "blender"
        if item_id not in scene.splats_told:
            scene.splats_told.add(item_id)
            scene.warn(f"The Gaussian splats \"{label}\" need Blender {_FIRST_VERSION} or newer: Blender {bpy.app.version_string} "
                       "renders no splats, so they are left out.")
        return

    def fail(reason):
        # Nothing is shown, also not what the item showed before (the file of another frame).
        result["reason"] = "file"
        scene.warn(f"The splat file {path} {reason}; the Gaussian splats \"{label}\" are left out.")
        remove_splats(scene, item_id)

    file_format = item.get("format") or splat_files.format_of(path)
    if file_format not in splat_files.FORMATS:
        if "format" in item:
            raise RequestError("bad_request", f"splats {item_id!r}: the format {item['format']!r} is not one of {', '.join(splat_files.FORMATS)}")
        return fail("has a name that says no format that is read (" + ", ".join("." + name for name in splat_files.FORMATS) + ")")
    try:
        stat = os.stat(path)
    except OSError:
        return fail("was not found")
    if not os.path.isfile(path):
        return fail("is not a file")
    key = (os.path.normcase(os.path.abspath(path)), stat.st_mtime_ns, stat.st_size, file_format, degree, alpha_min)
    entry = scene.splat_files.get(key)
    loaded = entry is None
    if loaded:
        try:
            splats = splat_files.read(path, file_format)
        except splat_files.SplatFileError as error:
            return fail(str(error))
        except (OSError, ValueError, MemoryError) as error:
            return fail(f"could not be read ({type(error).__name__}: {error})")
        if splats.left_out:
            scene.warn(f"The splat file {path} has {splats.left_out} splats with values that are no numbers; they are left out.")
        if alpha_min > 0.0:
            splats.keep(splats.base[:, 3] >= alpha_min)
            if len(splats) == 0:
                return fail(f"has no splat with an opacity of {alpha_min:g} or more")
        used = min(degree, splats.sh_degree)
        entry = {"data": _point_cloud(item_id, splats, used), "count": len(splats), "sh_degree": used}
        scene.splat_files[key] = entry

    old = scene.splats.get(item_id)
    obj = scene.link(item_id, entry["data"])
    record = {"key": key, "material": old["material"] if old else None}
    scene.splats[item_id] = record
    if old is not None and old["key"] != key:
        _release(scene, old["key"])
    give_name(obj, item.get("name"))
    place(obj, {"matrix": item["matrix"]})
    _set_look(scene, obj, item, record, tint, lit)
    set_visibility(obj, item)
    result.update(built=True, count=entry["count"], sh_degree=entry["sh_degree"], loaded=loaded)


def _fields(item):
    """The item's own numbers, checked: (sh_degree, alpha_min, tint, lit)."""
    def number(value):
        return isinstance(value, (int, float)) and not isinstance(value, bool)

    degree = item.get("sh_degree", 3)
    if not isinstance(degree, int) or isinstance(degree, bool) or not 0 <= degree <= 3:
        raise RequestError("bad_request", f"splats {item['id']!r}: sh_degree is a whole number from 0 to 3")
    alpha_min = item.get("alpha_min", 0.0)
    if not number(alpha_min) or not 0.0 <= alpha_min <= 1.0:
        raise RequestError("bad_request", f"splats {item['id']!r}: alpha_min is a number from 0 to 1")
    tint = item.get("tint", [1.0, 1.0, 1.0])
    if not isinstance(tint, list) or len(tint) != 3 or not all(number(value) for value in tint):
        raise RequestError("bad_request", f"splats {item['id']!r}: tint is three numbers")
    return degree, float(alpha_min), tuple(float(value) for value in tint), bool(item.get("lit", False))


def _point_cloud(name, splats, degree):
    """Blender's splat point cloud of the arrays, with the harmonics up to `degree`."""
    data = bpy.data.pointclouds.new(name)
    data.resize(len(splats))
    data.points.foreach_set("co", splats.positions.ravel())
    attributes = data.attributes
    attributes.new("scale", 'FLOAT_VECTOR', 'POINT').data.foreach_set("vector", splats.scales.ravel())
    attributes.new("rotation", 'QUATERNION', 'POINT').data.foreach_set("value", splats.rotations.ravel())
    attributes.new("radiance:base", 'FLOAT4', 'POINT').data.foreach_set("vector", splats.base.ravel())
    for index in range(splat_files.SH_COUNTS[degree]):
        attributes.new(f"radiance:sh_{index}", 'FLOAT_VECTOR', 'POINT').data.foreach_set("vector", np.ascontiguousarray(splats.sh[:, index, :]).ravel())
    data.type = 'GAUSSIAN_SPLAT'
    # One slot, which every object that shows the file fills for itself.
    data.materials.append(None)
    return data


def _set_look(scene, obj, item, record, tint, lit):
    """What the splats wear: the plugin's material when it sends one; else nothing, which is the capture as
    it is (each splat emits its colour); else a material of the bridge's own that tints the colour or lights it."""
    slot = obj.material_slots[0]
    if slot.link != 'OBJECT':
        slot.link = 'OBJECT'
    own = record["material"]
    sent = [material_id for material_id in item.get("materials", ()) if material_id is not None]
    plain = not lit and tint == (1.0, 1.0, 1.0)
    if sent or plain:
        if sent:
            assign_materials(scene, obj, {**item, "materials": item["materials"][:1]})
        elif slot.material is not None:
            slot.material = None
        if own is not None:
            bpy.data.materials.remove(own)
            record["material"] = None
        return
    if own is None:
        own = record["material"] = bpy.data.materials.new(item["id"] + ".splats")
        if own.node_tree is None:
            own.use_nodes = True
    tree = own.node_tree
    shader = tree.nodes.get("shader")
    wanted = 'ShaderNodeBsdfDiffuse' if lit else 'ShaderNodeEmission'
    if shader is None or shader.bl_idname != wanted:
        tree.nodes.clear()
        radiance = tree.nodes.new('ShaderNodeAttribute')
        radiance.attribute_type, radiance.attribute_name = 'GEOMETRY', RADIANCE
        mix = tree.nodes.new('ShaderNodeMix')
        mix.name, mix.data_type, mix.blend_type = "tint", 'RGBA', 'MULTIPLY'
        _socket(mix.inputs, "Factor_Float").default_value = 1.0
        shader = tree.nodes.new(wanted)
        shader.name = "shader"
        output = tree.nodes.new('ShaderNodeOutputMaterial')
        tree.links.new(radiance.outputs["Color"], _socket(mix.inputs, "A_Color"))
        tree.links.new(_socket(mix.outputs, "Result_Color"), shader.inputs["Color"])
        tree.links.new(shader.outputs[0], output.inputs["Surface"])
    value = _socket(tree.nodes["tint"].inputs, "B_Color")
    if tuple(value.default_value[:3]) != tint:
        value.default_value = (*tint, 1.0)
    if slot.material != own:
        slot.material = own


def _socket(sockets, identifier):
    """A socket by its identifier (a Mix node has several of one name)."""
    return next(socket for socket in sockets if socket.identifier == identifier)


def _release(scene, key):
    """Free a file's point cloud when no item shows it any more."""
    if any(record["key"] == key for record in scene.splats.values()):
        return
    entry = scene.splat_files.pop(key, None)
    if entry is not None:
        bpy.data.pointclouds.remove(entry["data"])


def remove_splats(scene, item_id):
    """Remove a `splats` item: its object, its own material and, when no other item shows it, the file's point cloud."""
    scene.splats_told.discard(item_id)
    record = scene.splats.pop(item_id, None)
    if record is None:
        return
    scene.remove_object(item_id)
    if record["material"] is not None:
        bpy.data.materials.remove(record["material"])
    _release(scene, record["key"])


def clear(scene):
    """The scene was cleared: Blender's data is gone with it."""
    scene.splats.clear()
    scene.splat_files.clear()
    scene.splats_told.clear()
