# SPDX-License-Identifier: GPL-3.0-or-later
"""Line Art builder: feature lines of objects drawn by Grease Pencil's Line Art modifier.

A `lines` item (protocol.md) is one Line Art modifier and one Grease Pencil material: the lines of
the objects it names, seen from a camera, in a colour, an opacity and a width. Line Art computes the
lines from the whole scene (every object hides what is behind it) and keeps those of the objects in
its source collection: a collection of its own per item that no scene links, so its objects render
once, as they always did.

Modifiers that look through the same camera with the same crease angle share one Grease Pencil
object, the first one computing the lines and the others reading its cache (Blender's "Use Cache"):
the computation, which is what a change costs (docs/reference/blender.md, "Line Art"), is paid once
per camera and not once per item.

The camera. An item with `camera` looks through a camera object made for it, which stays where the
item puts it whatever the view does. An item without one follows the camera the render looks through:
in a final frame the scene's camera (Line Art's own default); in the viewport a camera object of this
module's (_view_camera) that stands where the viewport looks from, its own view (`view_camera` without
a camera, the IPR's fast way of following a camera, which is no object Line Art could look through)
or the scene's camera object.

What a change costs in the viewport. Line Art computes all its lines again whenever the camera or any
mesh of the scene moves, on Blender's main thread: about 80 ms at 60,000 triangles and 700 ms at a
million (measured). While that is cheap the lines follow every change. Once a computation took longer
than EXPENSIVE_SECONDS, a change waits: a camera move leaves the strokes where they are (they lie on
the objects in space, so creases, intersections and material borders stay right and only the outline
lags), a change of the scene's meshes hides them, and REST_SECONDS after the last change they are
computed once for what is there then.

The width is `width` in metres, or `pixels`: then the metres are worked out from the distance of the
item's objects to the camera the render looks through (the middle of the box around them, along the
camera's axis), its lens and the picture's width, whenever one of those may have changed (update_widths).
So the line is that many pixels wide at the objects' middle, wider in front of it and thinner behind.
Line Art's "radius" is the line's whole width: it gives the strokes half of it as their radius (its
lineart_cpu.cc), and a line is drawn as wide as that radius twice (measured: docs/reference/blender.md).
"""

import math
import time

import bpy
from mathutils import Vector

from ..errors import RequestError
from .common import give_name, matrix_from

# What the Grease Pencil object holds its strokes in.
_LAYER = "Lines"
# The edge types of a `lines` item's `edges` and the modifier's switch for each.
_EDGES = {"contour": "use_contour", "crease": "use_crease", "intersection": "use_intersection",
          "material": "use_material", "loose": "use_loose", "edge_mark": "use_edge_mark"}
# The camera of an item without `camera`, as a key of the groups.
_RENDER_CAMERA = ""
# Items that change nothing Line Art reads: a request of only these lets the lines stand.
_NOT_GEOMETRY = {"material", "image", "world", "compositor", "light", "lines", "camera"}

# In the viewport: a computation longer than this is not repeated at every step of a change, and a
# change is over when nothing came for REST_SECONDS (measured costs: docs/reference/blender.md).
EXPENSIVE_SECONDS = 0.05
REST_SECONDS = 0.3

# The viewport's view and how Line Art follows it (viewport only):
#   values  what `view_camera` last said of the viewport's own view, None while it looks through the camera
#   camera  the camera object Line Art looks through for the render's camera (_view_camera)
#   live    this is the viewport driver: changes may wait (set_live)
#   cost    the seconds the last computation of all items took (_measure)
#   held    a change is waiting for the rest; hidden: the strokes are hidden meanwhile
#   last    when the last change came; scene: the Scene to release; changed: what to call when the picture changed
_view = {"values": None, "camera": None, "live": False, "cost": 0.0, "held": False, "hidden": False,
         "timer": False, "last": 0.0, "scene": None, "changed": None}
# The objects left out of Line Art (_ignore).
_ignored = set()


def build_lines(scene, item, blobs):
    """A `lines` item: its modifier, material and collection made once, then set to what the item says.
    The objects it names are taken after the request (after_items): they may come later in it, and an
    object sent again is a new object of Blender's."""
    item_id = item["id"]
    camera = item.get("camera")
    if camera is not None and not isinstance(camera, dict):
        raise RequestError("bad_request", f"lines {item_id!r}: camera must be an object of camera fields")
    width, pixels = item.get("width"), item.get("pixels")
    if (width is None) == (pixels is None):
        raise RequestError("bad_request", f"lines {item_id!r} needs either width or pixels")
    if (width is not None and width <= 0.0) or (pixels is not None and pixels <= 0.0):
        raise RequestError("bad_request", f"lines {item_id!r}: the width must be positive")
    levels = item.get("occlusion", [0, 0])
    if not isinstance(levels, (list, tuple)) or len(levels) != 2 or not 0 <= int(levels[0]) <= int(levels[1]) <= 128:
        raise RequestError("bad_request", f"lines {item_id!r}: occlusion must be [first level, last level] within 0 to 128")
    camera_id = _RENDER_CAMERA
    if camera is not None:
        camera_id = camera.get("id") or (item_id + ".camera")
        _build_camera(scene, camera_id, camera)
    crease = float(item.get("crease_angle", math.radians(140.0)))
    key = (camera_id, round(crease, 6))

    entry = scene.lines.get(item_id)
    if entry is not None and entry["group"] != key:
        remove_lines(scene, item_id, keep_camera=camera_id)
        entry = None
    if entry is None:
        entry = _create(scene, item_id, key)
    entry["objects"] = [str(object_id) for object_id in item.get("objects", ())]
    entry["ignore"] = [str(object_id) for object_id in item.get("ignore", ())]
    entry["pixels"] = float(pixels) if pixels is not None else None
    entry["camera_id"] = camera_id
    give_name(entry["material"], item.get("name"))

    modifier, material = entry["modifier"], entry["material"]
    colour = [float(value) for value in list(item.get("color", (0.0, 0.0, 0.0)))[:3]]
    _set(material.grease_pencil, "color", tuple(colour) + (1.0,))
    _set(modifier, "opacity", float(item.get("opacity", 1.0)))
    if width is not None:
        _set(modifier, "radius", float(width))
    _set(modifier, "crease_threshold", crease)
    edges = item.get("edges", {})
    for name, prop in _EDGES.items():
        _set(modifier, prop, bool(edges.get(name, name == "contour")))
    _set(modifier, "use_multiple_levels", int(levels[1]) > int(levels[0]))
    _set(modifier, "level_start", int(levels[0]))
    _set(modifier, "level_end", int(levels[1]))
    _set(modifier, "show_viewport", not _view["hidden"])
    if not _view["held"]:
        _aim(scene, entry)


def remove_lines(scene, item_id, keep_camera=None):
    """Remove everything a `lines` item made, if `item_id` is one: its modifier, material and collection,
    the Grease Pencil object when no other item uses it, and its own camera when nothing looks through it."""
    entry = scene.lines.pop(item_id, None)
    if entry is None:
        return
    group = scene.line_groups.get(entry["group"])
    if group is not None:
        obj = group["object"]
        modifier = obj.modifiers.get(entry["modifier"].name)
        if modifier is not None:
            obj.modifiers.remove(modifier)
        group["items"].remove(item_id)
        if not group["items"]:
            data = obj.data
            bpy.data.objects.remove(obj)
            bpy.data.grease_pencils.remove(data)
            del scene.line_groups[entry["group"]]
        else:
            slots = [slot.material for slot in obj.material_slots]
            if entry["material"] in slots:
                obj.data.materials.pop(index=slots.index(entry["material"]))
    bpy.data.materials.remove(entry["material"])
    bpy.data.collections.remove(entry["collection"])
    camera_id = entry["camera_id"]
    if camera_id not in (_RENDER_CAMERA, keep_camera) and not any(e["camera_id"] == camera_id for e in scene.lines.values()):
        scene.remove_object(camera_id)
    if not scene.lines and _view["camera"] is not None:
        data = _view["camera"].data
        bpy.data.objects.remove(_view["camera"])
        bpy.data.cameras.remove(data)
        _view["camera"] = None


def clear(scene):
    """After the scene was cleared: nothing of this module's is left (its data went with the rest)."""
    _ignored.clear()
    scene.lines.clear()
    scene.line_groups.clear()
    _view["camera"] = None
    _view["cost"] = 0.0
    _view["held"] = _view["hidden"] = False


def after_items(scene):
    """After every request: every item's collection holds the Blender objects of the ids it names now
    (an object sent again is a new object; an id that names nothing is a warning), the items look
    through their cameras, and the widths in pixels follow what may have moved."""
    for item_id, entry in scene.lines.items():
        wanted = []
        for object_id in entry["objects"]:
            members = _members(scene, object_id)
            if not members:
                scene.warn(f"lines {item_id!r}: there is no object {object_id!r} to draw lines of")
            wanted.extend(members)
        collection = entry["collection"]
        current = set(collection.objects)
        if current != set(wanted):
            for obj in current - set(wanted):
                collection.objects.unlink(obj)
            for obj in wanted:
                if obj not in current:
                    collection.objects.link(obj)
                    current.add(obj)
    _ignore(scene)
    _take_in_prototypes(scene)
    if not _view["held"]:
        for entry in scene.lines.values():
            _aim(scene, entry)
        update_widths(scene)


# The collection that puts the instancers' prototypes where Line Art looks for objects (_take_in_prototypes).
_PROTOTYPES = "c4d_line_art_prototypes"


def _take_in_prototypes(scene):
    """Line Art takes the scene's objects from its collections, the copies of an instancer included only when the
    object they copy is among them (Blender's depsgraph iterator keeps a copy only if its object is one of the modifier's
    dependencies, which come from the scene's collections). An instancer's prototype is in none (instancers.py), so its
    copies would neither have lines nor hide any. While there are lines, every prototype is in a collection of the scene
    that the view layer excludes: Line Art finds them there, and nothing renders them by themselves (measured)."""
    holding = bpy.data.collections.get(_PROTOTYPES)
    if not scene.lines:
        if holding is not None:
            bpy.data.collections.remove(holding)
        return
    if holding is None:
        holding = bpy.data.collections.new(_PROTOTYPES)
        bpy.context.scene.collection.children.link(holding)
    for layer in bpy.context.scene.view_layers:
        child = layer.layer_collection.children.get(_PROTOTYPES)
        if child is not None and not child.exclude:
            child.exclude = True
    wanted = {parts["prototype"] for parts in scene.instancers.values()}
    for obj in list(holding.objects):
        if obj not in wanted:
            holding.objects.unlink(obj)
    for obj in wanted:
        if obj.name not in holding.objects:
            holding.objects.link(obj)


def _ignore(scene):
    """The objects the items' `ignore` names are left out of every computation (Line Art's usage "Exclude"), and those
    no longer named take part again."""
    wanted = set()
    for entry in scene.lines.values():
        for object_id in entry["ignore"]:
            wanted.update(_members(scene, object_id))
    for obj in list(_ignored):
        if obj in wanted:
            continue
        _ignored.discard(obj)
        try:
            if obj.lineart.usage == 'EXCLUDE':
                obj.lineart.usage = 'INHERIT'
        except ReferenceError:
            pass                    # removed since
    for obj in wanted:
        if obj.lineart.usage != 'EXCLUDE':
            obj.lineart.usage = 'EXCLUDE'
        _ignored.add(obj)


# --- the viewport ---------------------------------------------------------------------------------

def set_live(changed):
    """This is the viewport driver: Line Art follows the viewport's view, and changes may wait for the
    rest. `changed` is called when the lines change by themselves (at the rest), to show the picture."""
    _view["live"] = True
    _view["changed"] = changed


def before_request(scene, header):
    """A `scene` request is about to be applied in the viewport: decide whether Line Art waits for the
    rest. A change of the scene's meshes or places hides the strokes meanwhile."""
    items = header.get("items", ())
    geometry = bool(header.get("clear") or header.get("remove")) or any(item.get("kind") not in _NOT_GEOMETRY for item in items)
    camera = any(item.get("kind") == "camera" for item in items)
    if geometry or camera:
        _change(scene, hide=geometry)


def follow_view(scene, values):
    """The viewport looks through its own view (`values`: what `view_camera` said) or, with None,
    through the scene's camera object. Items without a camera of their own follow it."""
    _view["values"] = values
    if not scene.lines:
        return
    _change(scene, hide=False)
    if not _view["held"]:
        for entry in scene.lines.values():
            _aim(scene, entry)
        update_widths(scene)


def resized(scene):
    """The viewport's picture got another size: the widths in pixels follow (unless a change waits for the rest)."""
    if not _view["held"]:
        update_widths(scene)


def status():
    """For tests: the cost of the last computation in milliseconds, and whether a change waits."""
    return {"lines_ms": round(_view["cost"] * 1000.0, 1), "lines_held": _view["held"], "lines_hidden": _view["hidden"]}


def _change(scene, hide):
    """Something Line Art reads changes now: in the viewport, once its computation has turned out
    expensive, the change waits for the rest (hidden, or with the strokes left standing)."""
    if not _view["live"] or not scene.lines:
        return
    _measure(scene)
    if not _view["held"] and _view["cost"] <= EXPENSIVE_SECONDS:
        return
    _view["held"] = True
    _view["scene"] = scene
    _view["last"] = time.perf_counter()
    if hide and not _view["hidden"]:
        _view["hidden"] = True
        for entry in scene.lines.values():
            _set(entry["modifier"], "show_viewport", False)
    if not _view["timer"]:
        _view["timer"] = True
        bpy.app.timers.register(_rest, first_interval=REST_SECONDS)


def _rest():
    """Timer: once nothing changed for REST_SECONDS, the lines are computed for what is there."""
    remaining = _view["last"] + REST_SECONDS - time.perf_counter()
    if remaining > 0.0:
        return remaining + 0.01
    _view["timer"] = False
    scene = _view["scene"]
    _view["held"] = _view["hidden"] = False
    if scene is None or not scene.lines:
        return None
    for entry in scene.lines.values():
        _set(entry["modifier"], "show_viewport", True)
        _aim(scene, entry)
    update_widths(scene)
    if _view["changed"] is not None:
        _view["changed"]()
    return None


def _measure(scene):
    """What the last computation of the lines took: the first modifier of each Grease Pencil object
    computes, the others read its cache. Blender times every modifier of the object it evaluated; a
    modifier switched off (the strokes hidden) keeps the earlier measurement."""
    if _view["hidden"]:
        return
    depsgraph = bpy.context.view_layer.depsgraph
    total = 0.0
    for group in scene.line_groups.values():
        evaluated = group["object"].evaluated_get(depsgraph)
        for modifier in evaluated.modifiers:
            if modifier.type == 'LINEART':
                total += modifier.execution_time
                break
    if total > 0.0:
        _view["cost"] = total


def _view_camera(scene):
    """The camera object Line Art looks through for the render's camera in the viewport, where the
    viewport looks from: its own view, or the scene's camera. None while there is neither."""
    values = _view["values"]
    source = bpy.context.scene.camera
    if values is None and (source is None or source == _view["camera"]):
        return None
    obj = _view["camera"]
    if obj is None:
        obj = bpy.data.objects.new("lines_view", bpy.data.cameras.new("lines_view"))
        bpy.context.scene.collection.objects.link(obj)
        _view["camera"] = obj
    camera = obj.data
    _set(camera, "sensor_fit", 'HORIZONTAL')
    if values is not None:
        _set(camera, "type", 'PERSP')
        _set(camera, "sensor_width", float(values.get("sensor_width", 36.0)))
        _set(camera, "lens", float(values["lens"]))
        _set(camera, "shift_x", 0.0)
        _set(camera, "shift_y", 0.0)
        _set(camera, "clip_start", float(values.get("clip_start", 0.01)))
        _set(camera, "clip_end", float(values.get("clip_end", 10000.0)))
        matrix = matrix_from(values)
    else:
        for name in ("type", "sensor_width", "lens", "ortho_scale", "shift_x", "shift_y", "clip_start", "clip_end"):
            _set(camera, name, getattr(source.data, name))
        matrix = source.matrix_world.copy()
    if any(abs(a - b) > 1e-7 for row_a, row_b in zip(obj.matrix_world, matrix) for a, b in zip(row_a, row_b)):
        obj.matrix_world = matrix
    return obj


def _aim(scene, entry):
    """Point the item's modifier at its camera: its own, the viewport's (in the viewport), or Line Art's
    default, the scene's camera."""
    modifier = entry["modifier"]
    if entry["camera_id"] != _RENDER_CAMERA:
        camera = scene.objects.get(entry["camera_id"])
    elif _view["live"]:
        camera = _view_camera(scene)
    else:
        camera = None
    _set(modifier, "use_custom_camera", camera is not None)
    if camera is not None and modifier.source_camera != camera:
        modifier.source_camera = camera


def _seen_from():
    """What the picture is seen through, as (matrix, type, lens, sensor width, parallel width, clip start): the viewport's
    own view while it looks through it, else the scene's camera; None without either. A line's width in pixels is one of
    this picture, also for an item whose lines are computed from a camera of its own."""
    values = _view["values"] if _view["live"] else None
    if values is not None:
        return (matrix_from(values), 'PERSP', float(values["lens"]), float(values.get("sensor_width", 36.0)), 0.0,
                float(values.get("clip_start", 0.01)))
    camera = bpy.context.scene.camera
    if camera is None or camera.type != 'CAMERA':
        return None
    data = camera.data
    return (camera.matrix_world, data.type, data.lens, data.sensor_width, data.ortho_scale, data.clip_start)


# --- the parts ---------------------------------------------------------------------------------

def _create(scene, item_id, key):
    """A modifier on the group's Grease Pencil object (made with its first item), a material, a collection."""
    group = scene.line_groups.get(key)
    if group is None:
        data = bpy.data.grease_pencils.new("lines")
        layer = data.layers.new(_LAYER)
        # Lines in their own colour, not shaded by the scene's lights.
        layer.use_lights = False
        obj = bpy.data.objects.new("lines", data)
        # Line Art has already removed what is hidden: drawn over everything, a line on an outline is
        # not cut by the surface it outlines.
        obj.show_in_front = True
        bpy.context.scene.collection.objects.link(obj)
        group = {"object": obj, "items": []}
        scene.line_groups[key] = group
    obj = group["object"]
    material = bpy.data.materials.new(item_id)
    bpy.data.materials.create_gpencil_data(material)
    material.grease_pencil.show_stroke = True
    material.grease_pencil.show_fill = False
    obj.data.materials.append(material)
    collection = bpy.data.collections.new(item_id)       # linked to no scene: its objects render once
    # The modifier's pointer counts no user, and Blender saves no datablock without one: without a fake user a
    # .blend saved from this scene (`save_blend`) would lose the collection and its lines (measured, 0.4.0 E1).
    collection.use_fake_user = True
    modifier = obj.modifiers.new(item_id, 'LINEART')
    modifier.source_type = 'COLLECTION'
    modifier.source_collection = collection
    modifier.target_layer = _LAYER
    modifier.target_material = material
    # The first modifier of the object computes; the others take its lines (and the edge types and
    # levels all of them ask for).
    modifier.use_cache = True
    # A crease is wherever the faces meet at the angle, also on a smooth-shaded mesh (the plugin's
    # meshes are smooth with normals of their own wherever Cinema 4D's Phong smooths them).
    modifier.use_crease_on_smooth = True
    modifier.use_crease_on_sharp = True
    group["items"].append(item_id)
    entry = {"group": key, "modifier": modifier, "material": material, "collection": collection,
             "objects": [], "ignore": [], "pixels": None, "camera_id": key[0]}
    scene.lines[item_id] = entry
    return entry


def _members(scene, object_id):
    """The Blender objects an item id stands for: an object, or an instancer's object with what it
    instances (Line Art names an instance by the object it instances)."""
    parts = scene.instancers.get(object_id)
    if parts is not None:
        return [parts["holder"], parts["prototype"], *parts["part_objects"]]
    obj = scene.objects.get(object_id)
    return [obj] if obj is not None else []


def _build_camera(scene, camera_id, fields):
    """The camera object of an item with a camera of its own: not the render's."""
    from .cameras import build_camera
    build_camera(scene, {**fields, "id": camera_id, "active": False}, ())


def update_widths(scene, width=None):
    """Set the radius of every item with a width in pixels from its camera as it stands now. `width`:
    the picture's width in pixels (the final driver's, before a render sets it), else the scene's."""
    if width is None:
        render = bpy.context.scene.render
        width = render.resolution_x * render.resolution_percentage / 100.0
    view = None
    for entry in scene.lines.values():
        if entry["pixels"] is None:
            continue
        view = view or _seen_from()
        size = _pixel_size(view, _centre(scene, entry), width) if view is not None else None
        if size:
            _set(entry["modifier"], "radius", max(1e-7, entry["pixels"] * size))


def _centre(scene, entry):
    """The middle of the box around the item's objects, in the world; None without any."""
    low, high = None, None
    for object_id in entry["objects"]:
        parts = scene.instancers.get(object_id)
        if parts is not None:
            corners = _vertex_box(parts["holder"].data, parts["holder"].matrix_world)
        else:
            obj = scene.objects.get(object_id)
            corners = None if obj is None else _object_box(obj)
        for corner in corners or ():
            low = corner.copy() if low is None else Vector(map(min, low, corner))
            high = corner.copy() if high is None else Vector(map(max, high, corner))
    return None if low is None else (low + high) * 0.5


def _object_box(obj):
    """The corners of an object's box in the world: Blender's box of what it shows, or of its mesh's
    points when Blender has not worked that out yet (a mesh just sent)."""
    corners = [Vector(corner) for corner in obj.bound_box]
    if any(corner.length > 0.0 for corner in corners) or obj.type != 'MESH':
        return [obj.matrix_world @ corner for corner in corners]
    return _vertex_box(obj.data, obj.matrix_world)


def _vertex_box(mesh, matrix):
    """The corners of the box around a mesh's points, in the world."""
    import numpy as np
    count = len(mesh.vertices)
    if count == 0:
        return None
    points = np.empty(count * 3, dtype=np.float32)
    mesh.vertices.foreach_get("co", points)
    points = points.reshape(count, 3)
    low, high = points.min(axis=0), points.max(axis=0)
    return [matrix @ Vector((float(x), float(y), float(z))) for x in (low[0], high[0]) for y in (low[1], high[1]) for z in (low[2], high[2])]


def _pixel_size(view, centre, width):
    """The size of one pixel of the picture, in metres, at `centre` (at its depth along the view's axis): for a
    perspective view the depth times the sensor over the lens, per pixel of the width (the sensor spans the width,
    as the plugin sends every camera); for a parallel one the view's width per pixel. `view` is _seen_from()'s."""
    matrix, kind, lens, sensor_width, ortho_scale, clip_start = view
    if width <= 0:
        return None
    if kind == 'ORTHO':
        return ortho_scale / width
    if centre is None or lens <= 0.0:
        return None
    forward = -Vector(matrix.col[2][:3]).normalized()
    depth = (centre - matrix.translation).dot(forward)
    if depth <= clip_start:
        return None
    return depth * sensor_width / (lens * width)


def _set(owner, name, value):
    """Set a property only when it differs: every change of a Line Art modifier computes its lines again."""
    current = getattr(owner, name)
    if isinstance(value, float):
        if abs(current - value) <= 1e-9 * max(1.0, abs(value)):
            return
    elif isinstance(value, tuple):
        if all(abs(a - b) <= 1e-9 for a, b in zip(current, value)):
            return
    elif current == value:
        return
    setattr(owner, name, value)

