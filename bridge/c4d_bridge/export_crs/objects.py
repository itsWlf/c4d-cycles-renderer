# SPDX-License-Identifier: GPL-3.0-or-later
"""Lights, cameras and volumes read back as the protocol's `light`, `camera` and `volume` items, and
what every object item carries: its ray visibility and its custom properties."""

import os

import bpy

from . import traces
from .graphs import graph
from .values import number, numbers

# Optional fields of a `light` item: properties of Blender's light of the same name (protocol.md, `light`).
# Which a light has depends on its type; those it lacks are passed over.
_LIGHT_FIELDS = ("use_shadow", "shadow_soft_size", "spot_size", "spot_blend", "shape", "size", "size_y", "angle", "spread",
                 "use_soft_falloff", "exposure", "normalize", "use_temperature", "temperature", "diffuse_factor", "specular_factor",
                 "transmission_factor", "volume_factor", "use_custom_distance", "cutoff_distance", "use_shadow_jitter",
                 "shadow_jitter_overblur", "shadow_filter_radius", "shadow_maximum_resolution", "use_absolute_resolution")
_LIGHT_CYCLES = ("max_bounces", "use_multiple_importance_sampling", "is_caustics_light", "is_portal")
_RAY_VISIBILITY = (("camera", "visible_camera"), ("shadow", "visible_shadow"), ("diffuse", "visible_diffuse"),
                   ("glossy", "visible_glossy"), ("transmission", "visible_transmission"), ("volume_scatter", "visible_volume_scatter"))
_LIGHT_VISIBILITY = ("camera", "diffuse", "glossy", "transmission", "volume_scatter")

# Panorama settings of a camera the `camera` item carries (protocol.md, `camera`).
_PANORAMA = ("panorama_type", "fisheye_fov", "fisheye_lens", "latitude_min", "latitude_max", "longitude_min", "longitude_max",
             "fisheye_polynomial_k0", "fisheye_polynomial_k1", "fisheye_polynomial_k2", "fisheye_polynomial_k3",
             "fisheye_polynomial_k4", "central_cylindrical_range_u_min", "central_cylindrical_range_u_max",
             "central_cylindrical_range_v_min", "central_cylindrical_range_v_max", "central_cylindrical_radius")


def _value(value):
    if isinstance(value, bool) or isinstance(value, (int, str)):
        return value
    if isinstance(value, float):
        return number(value)
    return numbers(value)


# --- every object --------------------------------------------------------------------------------------------
def visibility(obj, holdout=False, indirect_only=False):
    """The `visibility` of an object item: what differs from "every ray sees it", or None."""
    found = {}
    for key, name in _RAY_VISIBILITY:
        if not getattr(obj, name, True):
            found[key] = False
    if indirect_only:
        found["camera"] = False
    if obj.is_holdout or holdout:
        found["holdout"] = True
    if obj.is_shadow_catcher:
        found["shadow_catcher"] = True
    if obj.pass_index:
        found["pass_index"] = obj.pass_index
    return found or None


def properties(state, original):
    """The custom properties of an object that are numbers, vectors or colours (`properties` of an object item,
    read by an Attribute node of type Object); the others are reported."""
    found = {}
    registered = original.bl_rna.properties
    for key in original.keys():
        if key.startswith("_") or key in registered:
            continue
        value = original[key]
        if isinstance(value, (int, float)) and not isinstance(value, bool):
            found[key] = number(value) if isinstance(value, float) else value
            continue
        try:
            values = [float(v) for v in value]
        except (TypeError, ValueError):
            values = None
        if values is not None and len(values) in (3, 4) and not isinstance(value, str):
            found[key] = numbers(values)
        else:
            state.report.add("Custom properties that are not numbers, vectors or colours are not written", f"{original.name}.{key}")
    return found or None


# --- lights -------------------------------------------------------------------------------------------------------
def _is_default_tree(tree):
    """A light's tree as Blender makes it: an Emission of white at strength 1 into the Light Output."""
    kinds = sorted(node.bl_idname for node in tree.nodes)
    if kinds != ["ShaderNodeEmission", "ShaderNodeOutputLight"]:
        return False
    emission = next(node for node in tree.nodes if node.bl_idname == "ShaderNodeEmission")
    color = list(emission.inputs["Color"].default_value)
    strength = emission.inputs["Strength"].default_value
    linked = any(link.from_node == emission and link.to_node.bl_idname == "ShaderNodeOutputLight" for link in tree.links)
    return linked and all(abs(c - 1.0) < 1e-6 for c in color[:3]) and abs(strength - 1.0) < 1e-6 and not emission.inputs["Color"].is_linked


def light_fields(state, obj, item, object_id):
    """Fill a `light` item from an evaluated light object."""
    light = obj.data
    original = obj.original
    item["type"] = light.type
    item["energy"] = number(light.energy)
    item["color"] = numbers(light.color)
    for name in _LIGHT_FIELDS:
        prop = light.bl_rna.properties.get(name)
        if prop is not None:
            item[name] = _value(getattr(light, name))
    cycles = getattr(light, "cycles", None)
    if cycles is not None:
        item["cycles"] = {name: _value(getattr(cycles, name)) for name in _LIGHT_CYCLES if cycles.bl_rna.properties.get(name)}
    # Every one of them: a light object's own default (camera) differs from an object's.
    item["visibility"] = {key: bool(getattr(original, "visible_" + key)) for key in _LIGHT_VISIBILITY}
    tree = getattr(original.data, "node_tree", None)
    if tree is not None and not _is_default_tree(tree):
        item["nodes"], item["links"] = graph(state, tree, original.name, object_id)
        state.count("lights with a node tree")
    _light_linking(state, original, item, object_id)
    state.count("lights")


def _linked_objects(state, collection, owner, object_id):
    """(mode, ids) of a light linking collection; mixed modes are reported and written as INCLUDE."""
    states, ids = set(), []
    for entry in collection.collection_objects:
        states.add(entry.light_linking.link_state)
    for entry in collection.collection_children:
        states.add(entry.light_linking.link_state)
    for member in collection.all_objects:
        item = object_id(member)
        if item is not None:
            ids.append(item)
    if len(states) > 1:
        state.report.add("Light linking that both includes and excludes objects is written as including them", owner)
    return ("EXCLUDE" if states == {"EXCLUDE"} else "INCLUDE"), ids


def _light_linking(state, original, item, object_id):
    """Blender's receivers and blockers as the item's `linking` and `shadow_linking`. Blender's receivers alone do not
    touch the shadows, so then `shadow_linking` says "all of them cast shadows" (no object excluded)."""
    linking = getattr(original, "light_linking", None)
    if linking is None:
        return
    before = traces.light_linking(bpy.context.scene, original, object_id)
    if before is not None:
        item.update(before)     # what trace sets made of it is said by them
        return
    receivers, blockers = linking.receiver_collection, linking.blocker_collection
    if receivers is not None:
        mode, ids = _linked_objects(state, receivers, original.name, object_id)
        item["linking"] = {"mode": mode, "objects": ids}
        if blockers is None:
            item["shadow_linking"] = {"mode": "EXCLUDE", "objects": []}
    if blockers is not None:
        mode, ids = _linked_objects(state, blockers, original.name, object_id)
        item["shadow_linking"] = {"mode": mode, "objects": ids}
    if receivers is not None or blockers is not None:
        state.count("lights with light linking")


# --- cameras ----------------------------------------------------------------------------------------------------
def camera_fields(state, scene, obj, item):
    """Fill a `camera` item from an evaluated camera object. The item's sensor always spans the picture's width
    (protocol.md): Blender's fit to the height (Vertical, or Auto for a picture taller than wide) is turned into it,
    with the lens shift and the parallel scale, as Cycles computes them (blender_camera_viewplane)."""
    camera = obj.data
    original = obj.original
    render = scene.render
    width = render.resolution_x * render.pixel_aspect_x
    height = render.resolution_y * render.pixel_aspect_y
    fit = camera.sensor_fit
    horizontal = fit == "HORIZONTAL" or (fit == "AUTO" and width > height)
    sensor = camera.sensor_height if fit == "VERTICAL" else camera.sensor_width
    across = 1.0 if horizontal else width / height       # the fitted size -> the picture's width
    kind = camera.type
    if kind not in ("PERSP", "ORTHO", "PANO"):
        state.report.add("Cameras of a type the items do not know are written as perspective cameras", original.name)
        kind = "PERSP"
    item["type"] = kind
    item["lens"] = number(camera.lens)
    item["sensor_width"] = number(sensor * across)
    item["shift_x"] = number(camera.shift_x / across)
    item["shift_y"] = number(camera.shift_y / across)
    item["clip_start"] = number(camera.clip_start)
    item["clip_end"] = number(camera.clip_end)
    if kind == "ORTHO":
        item["ortho_scale"] = number(camera.ortho_scale * across)
    if kind == "PANO":
        item["panorama"] = {name: _value(getattr(camera, name)) for name in _PANORAMA if camera.bl_rna.properties.get(name)}
    dof = camera.dof
    if dof.use_dof:
        distance = dof.focus_distance
        if dof.focus_object is not None:
            # Cycles' distance to a focus object: along the camera's axis (blender_camera_focal_distance).
            axis = obj.matrix_world.col[2].xyz.normalized()
            target = dof.focus_object.matrix_world
            if dof.focus_subtarget and dof.focus_object.pose is not None:
                bone = dof.focus_object.pose.bones.get(dof.focus_subtarget)
                if bone is not None:
                    target = target @ bone.matrix
            distance = abs(axis.dot(obj.matrix_world.col[3].xyz - target.col[3].xyz))
            state.report.add("Depth of field focused on an object is written as the distance at this frame", original.name, left_out=False)
        item["dof"] = {"focus_distance": number(distance), "fstop": number(dof.aperture_fstop), "blades": dof.aperture_blades,
                       "rotation": number(dof.aperture_rotation), "ratio": number(dof.aperture_ratio)}
    item["active"] = scene.camera is not None and scene.camera.original == original
    state.count("cameras")


# --- volumes ------------------------------------------------------------------------------------------------------
def volume_fields(state, obj, item):
    """Fill a `volume` item from an evaluated volume object; False (with a sentence) when it has no file."""
    original = obj.original
    volume = original.data
    if volume.packed_file is not None:
        absolute, relative = state.beside(os.path.splitext(volume.name)[0], ".vdb")
        with open(absolute, "wb") as handle:
            handle.write(volume.packed_file.data)
        item["path"] = relative
        state.count("packed volumes written beside the file")
    elif volume.filepath:
        source = bpy.path.abspath(volume.filepath, library=volume.library)
        if not os.path.isfile(source):
            state.report.add("Volumes whose file is not there are named by their path", original.name, left_out=False)
        item["path"] = state.file_path(source)
    else:
        state.report.add("Volumes Blender makes itself (not read from a file) are not written", original.name)
        return False
    if volume.is_sequence:
        state.report.add("Volume sequences are written as the file of the first frame", original.name)
    if any(modifier.show_render for modifier in original.modifiers):
        state.report.add("Volume modifiers are not applied (a volume is written as its file)", original.name)
    scale = obj.matrix_world.to_scale()
    if volume.render.space == "OBJECT" and any(abs(s - 1.0) > 1e-4 for s in scale):
        state.report.add("Scaled volumes whose density is per unit of the object (Blender's Object space) are written with "
                         "their density per metre, so they render thinner or thicker", original.name)
    state.count("volumes")
    return True
