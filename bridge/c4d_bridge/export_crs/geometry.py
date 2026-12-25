# SPDX-License-Identifier: GPL-3.0-or-later
"""Geometry read back as the protocol's `mesh`, `curves` and `pointcloud` items, from evaluated objects
(modifiers and geometry nodes applied, shape keys and armatures at the current frame)."""

import numpy as np

from . import traces
from .values import number

# Mesh attributes Blender keeps for itself or that the `mesh` item says in its own fields.
_MESH_BUILT_IN = {"position", "sharp_face", "sharp_edge", "material_index", "custom_normal", "crease_vert", "crease_edge",
                  "bevel_weight_vert", "bevel_weight_edge", "freestyle_edge", "freestyle_face"}
_DOMAINS = {"POINT": "points", "EDGE": "edges", "FACE": "faces", "CORNER": "face corners", "CURVE": "curves", "INSTANCE": "instances"}
_TYPES = {"FLOAT": "number", "INT": "whole number", "FLOAT_VECTOR": "vector", "FLOAT_COLOR": "colour", "BYTE_COLOR": "colour",
          "BOOLEAN": "boolean", "FLOAT2": "2D vector", "INT8": "small whole number", "INT32_2D": "2D whole number",
          "QUATERNION": "rotation", "FLOAT4X4": "matrix", "STRING": "text", "INT16_2D": "2D whole number"}


def _get(collection, count, width, field, dtype=np.float32):
    """`field` of every element of a Blender collection as a flat numpy array."""
    values = np.empty(count * width, dtype=dtype)
    if count:
        collection.foreach_get(field, values)
    return values


def _other_attribute(state, owner, attribute):
    state.report.add("Attributes the items have no field for are not written",
                     f"{owner}.{attribute.name} ({_TYPES.get(attribute.data_type, attribute.data_type.lower())} on "
                     f"{_DOMAINS.get(attribute.domain, attribute.domain.lower())})")


def write_mesh(state, obj, owner):
    """The `mesh` item of an evaluated object: (item id, the materials of its slots), or (None, []) for a mesh
    without faces. `owner` names the object in the report."""
    # The evaluated mesh as it is, with every attribute geometry nodes made. (With `preserve_all_data_layers` Blender
    # evaluates the original object again, and an instance of geometry nodes then gives the instancer's own mesh.)
    mesh = obj.to_mesh()
    try:
        face_count = len(mesh.polygons)
        if face_count == 0:
            return None, []
        point_count, corner_count = len(mesh.vertices), len(mesh.loops)
        base = state.first_blob()
        item = {"kind": "mesh", "id": state.new_id("mesh"), "blobs": base}
        item["points"] = state.blob(_get(mesh.vertices, point_count, 3, "co"), base, np.float32)
        item["corner_verts"] = state.blob(_get(mesh.loops, corner_count, 1, "vertex_index", np.int32), base, np.int32)
        item["face_sizes"] = state.blob(_get(mesh.polygons, face_count, 1, "loop_total", np.int32), base, np.int32)
        smooth = _get(mesh.polygons, face_count, 1, "use_smooth", bool)
        if smooth.any() or mesh.has_custom_normals:
            # Corner normals say smooth, flat and custom normals alike; a mesh of flat faces only needs none.
            item["smooth"] = True
            item["normals"] = state.blob(_get(mesh.corner_normals, corner_count, 3, "vector"), base, np.float32)
        uv_names = set()
        if len(mesh.uv_layers):
            item["uvs"] = []
            for index, layer in enumerate(mesh.uv_layers):
                uv_names.add(layer.name)
                item["uvs"].append({"name": layer.name, "data": state.blob(_get(layer.uv, corner_count, 2, "vector"), base, np.float32)})
                if layer.active_render and index > 0:
                    item["uv_render"] = index
        colors, colour_names = [], set()
        for attribute in mesh.color_attributes:
            colour_names.add(attribute.name)
            if attribute.domain not in ("POINT", "CORNER"):
                _other_attribute(state, owner, attribute)
                continue
            count = point_count if attribute.domain == "POINT" else corner_count
            colors.append({"name": attribute.name, "domain": attribute.domain,
                           "data": state.blob(_get(attribute.data, count, 4, "color"), base, np.float32)})
        if colors:
            item["colors"] = colors
        floats = []
        for attribute in mesh.attributes:
            name = attribute.name
            if name.startswith((".", traces.MARK_PREFIX)) or name in _MESH_BUILT_IN or name in uv_names or name in colour_names or attribute.is_internal:
                continue
            if attribute.data_type == "FLOAT" and attribute.domain == "POINT":
                floats.append({"name": name, "domain": "POINT", "data": state.blob(_get(attribute.data, point_count, 1, "value"), base, np.float32)})
            else:
                _other_attribute(state, owner, attribute)
        if floats:
            item["floats"] = floats
        materials = [slot.material for slot in obj.material_slots]
        if len(mesh.materials) > len(materials):
            materials += list(mesh.materials)[len(materials):]
        slots = max(1, len(materials))
        if slots > 1:
            item["slots"] = slots
            item["material_indices"] = state.blob(_get(mesh.polygons, face_count, 1, "material_index", np.int32), base, np.int32)
        state.items.append(item)
        state.count("meshes")
        state.count("faces", face_count)
        return item["id"], materials
    finally:
        obj.to_mesh_clear()


def write_curves(state, obj, item):
    """Fill a `curves` item from an evaluated hair curves object. False (and a sentence) when the item
    cannot hold them."""
    data = obj.data
    curve_count = len(data.curves)
    if curve_count == 0:
        return False
    lengths = _get(data.curves, curve_count, 1, "points_length", np.int32)
    if not np.all(lengths == lengths[0]):
        state.report.add("Hair curves of different lengths are not written (the item wants one length for all curves of an object)", item["name"])
        return False
    if lengths[0] < 2:
        return False
    kinds = data.attributes.get("curve_type")
    if kinds is not None:
        types = _get(kinds.data, curve_count, 1, "value", np.int32)
        if np.any(types >= 2):
            state.report.add("Bezier and NURBS hair curves are written as their control points", item["name"])
    base = state.first_blob()
    point_count = len(data.points)
    item["blobs"] = base
    item["points_per_curve"] = int(lengths[0])
    item["points"] = state.blob(_get(data.points, point_count, 3, "position"), base, np.float32)
    radius = data.attributes.get("radius")
    if radius is not None and radius.domain == "POINT":
        item["radii"] = state.blob(_get(radius.data, point_count, 1, "value"), base, np.float32)
    state.count("hair curves", curve_count)
    return True


# Names a `pointcloud` item's builder uses itself.
_POINTCLOUD_RESERVED = {"position", "radius", "particle_color"}
_POINTCLOUD_TYPES = {"FLOAT": ("float", 1, "value"), "FLOAT_VECTOR": ("vector", 3, "vector"), "FLOAT_COLOR": ("color", 4, "color")}


def write_pointcloud(state, obj, item):
    """Fill a `pointcloud` item from an evaluated point cloud. False when it has no points."""
    data = obj.data
    count = len(data.points)
    if count == 0:
        return False
    base = state.first_blob()
    item["blobs"] = base
    position = data.attributes["position"]
    item["points"] = state.blob(_get(position.data, count, 3, "vector"), base, np.float32)
    radius = data.attributes.get("radius")
    if radius is not None:
        item["radii"] = state.blob(_get(radius.data, count, 1, "value"), base, np.float32)
    else:
        item["radius"] = number(0.01)       # Blender's radius of a point without one
    attributes = []
    for attribute in data.attributes:
        if attribute.name.startswith((".", traces.MARK_PREFIX)) or attribute.name in _POINTCLOUD_RESERVED or attribute.is_internal:
            continue
        kind = _POINTCLOUD_TYPES.get(attribute.data_type)
        if kind is None or attribute.domain != "POINT":
            _other_attribute(state, item["name"], attribute)
            continue
        attributes.append({"name": attribute.name, "type": kind[0], "data": state.blob(_get(attribute.data, count, kind[1], kind[2]), base, np.float32)})
    if attributes:
        item["attributes"] = attributes
    state.count("points", count)
    return True
