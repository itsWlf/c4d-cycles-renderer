# SPDX-License-Identifier: GPL-3.0-or-later
"""Image and material builders, and the generic node-graph builder they share with the world.

The plugin describes a node graph in Blender's own terms: node type names, property names,
socket identifiers. Nothing here knows about Cinema 4D materials.
"""

import os

import bpy

from ..errors import RequestError
from . import osl, sequences
from .common import give_name


def build_image(scene, item, blobs):
    """An `image` item: the file loaded with its colour space and alpha mode, for materials to name."""
    path = item["path"]
    if not os.path.isfile(path):
        scene.warn(f"Texture file not found: {path}")
        scene.images[item["id"]] = None
        sequences.note_image(scene, item, None)
        return
    # One image per item. The plugin sends one item per file and colour space, so one file can
    # come as two items (a texture as colour and as bump heights, or a bitmap whose colour
    # profile differs from another's); with check_existing both would share one image, and the
    # later item's colour space would apply to both.
    image = scene.images.get(item["id"])
    if sequences.moved_only(scene, item, image, path):
        return
    if image is not None and image.filepath != path:
        bpy.data.images.remove(image)
        image = None
    if image is None:
        image = bpy.data.images.load(path, check_existing=False)
    colorspace = item.get("colorspace")
    if colorspace:
        try:
            image.colorspace_settings.name = colorspace
        except TypeError:
            scene.warn(f"Blender has no colour space named {colorspace!r}; {os.path.basename(path)} keeps "
                       f"{image.colorspace_settings.name!r}.")
    if "alpha_mode" in item:
        image.alpha_mode = item["alpha_mode"]
    scene.images[item["id"]] = image
    sequences.note_image(scene, item, image)


def build_material(scene, item, blobs):
    """A `material` item: its node graph built anew and its properties set."""
    material = scene.materials.get(item["id"])
    if material is None:
        material = bpy.data.materials.new(item["id"])
        scene.materials[item["id"]] = material
    scene.material_items[item["id"]] = item
    give_name(material, item.get("name"))
    if material.node_tree is None:
        material.use_nodes = True
    build_nodes(scene, material.node_tree, item.get("nodes", ()), item.get("links", ()), item["id"])
    for name, value in item.get("props", {}).items():
        _set_property(material, name, value, item["id"])


def build_nodes(scene, tree, nodes, links, owner):
    """Replace the content of `tree` by the described nodes and links.

    nodes: [{"name", "type", "props": {property: value}, "inputs": {socket: value}, "outputs": {socket: value}, "script": {...}}]
    links: [[from node, output socket, to node, input socket]]
    A socket is named by its identifier or its visible name; an integer is its index.
    """
    tree.nodes.clear()
    made = {}
    named = {}      # node name -> id of the item whose object it names (resolve_objects)
    pictures = {}   # node name -> id of its image (sequences.py)
    scripts = {}    # Script node's name -> what warnings call it (osl.py)
    for spec in nodes:
        try:
            node = tree.nodes.new(spec["type"])
        except RuntimeError as error:
            raise RequestError("bad_request", f"{owner!r}: unknown node type {spec['type']!r}") from error
        node.name = spec["name"]
        made[spec["name"]] = node
        # Properties first: some of them (a Mix node's data type) decide which sockets exist.
        for name, value in spec.get("props", {}).items():
            if name == "image":
                node.image = scene.images.get(value)
                pictures[spec["name"]] = value
            elif name == "object":
                if not hasattr(node, "object") or not isinstance(value, str):
                    raise RequestError("bad_request", f"{owner}/{spec['name']}: 'object' needs a node that names an object, and an item id")
                named[spec["name"]] = value
            elif name == "color_ramp":
                _set_ramp(node, value, f"{owner}/{spec['name']}")
            elif name == "mapping":
                _set_mapping(node, value, f"{owner}/{spec['name']}")
            else:
                _set_property(node, name, value, f"{owner}/{spec['name']}")
        # A Script node's sockets are its script's parameters.
        if "script" in spec:
            scripts[spec["name"]] = osl.fill_node(scene, node, spec["script"], owner)
        elif node.bl_idname == osl.NODE:
            scripts[spec["name"]] = spec["name"]    # sent without its script (Eevee): it has no sockets, and nothing to say
        for key, value in spec.get("inputs", {}).items():
            if spec["name"] in scripts:
                osl.set_value(scene, node, key, value, scripts[spec["name"]], _set_default)
                continue
            socket = _find_socket(node.inputs, key, f"{owner}/{spec['name']}")
            _set_default(socket, _resolve(scene, value, f"{owner}/{spec['name']}"))
        # The Value, RGB and Normal nodes keep their value on an output socket.
        for key, value in spec.get("outputs", {}).items():
            _set_default(_find_socket(node.outputs, key, f"{owner}/{spec['name']}"), value)
    for from_node, from_socket, to_node, to_socket in links:
        try:
            source, target = made[from_node], made[to_node]
        except KeyError as missing:
            raise RequestError("bad_request", f"{owner!r}: a link names the unknown node {missing}") from missing
        ends = [osl.find_socket(sockets, key) if name in scripts else _find_socket(sockets, key, f"{owner}/{name}")
                for sockets, key, name in ((source.outputs, from_socket, from_node), (target.inputs, to_socket, to_node))]
        if None not in ends:
            tree.links.new(*ends)
    if scripts:
        scene.osl_trees[owner] = tree
    else:
        scene.osl_trees.pop(owner, None)
    sequences.fill_users(scene, owner, tree, pictures)
    # The objects the nodes name are set once the whole request is built (resolve_objects): their items may
    # come later in it.
    if named:
        scene.node_objects[owner] = (tree, named)
    else:
        scene.node_objects.pop(owner, None)


def resolve_objects(scene):
    """After every request: each node that names an object (the property `object`, the id of an `empty` or any
    other item that is an object in Blender) gets that object, whatever the order the items came in. An id
    the bridge does not hold leaves the node without an object, with a warning."""
    for owner, (tree, named) in list(scene.node_objects.items()):
        try:
            nodes = tree.nodes
        except ReferenceError:
            del scene.node_objects[owner]   # the material or world went with its tree
            continue
        for node_name, item_id in named.items():
            node = nodes.get(node_name)
            if node is None:
                continue
            obj = scene.objects.get(item_id)
            if obj is None:
                scene.warn(f"{owner}/{node_name}: names the object {item_id!r}, which was not sent; the node has none.")
            if node.object != obj:
                node.object = obj


# Numbers that only Blender knows: {"image": "<image id>", "is": "<what>"} stands for a property of
# a loaded image. The plugin uses it where a graph must step by one texel.
_IMAGE_VALUES = {
    "texel_width": lambda image: 1.0 / max(1, image.size[0]),
    "texel_height": lambda image: 1.0 / max(1, image.size[1]),
}


def _resolve(scene, value, owner):
    """Replace image-dependent placeholders inside a socket value by numbers."""
    if isinstance(value, list):
        return [_resolve(scene, element, owner) for element in value]
    if isinstance(value, dict):
        compute = _IMAGE_VALUES.get(value.get("is"))
        if compute is None:
            raise RequestError("bad_request", f"{owner}: unknown image value {value.get('is')!r}")
        image = scene.images.get(value.get("image"))
        return compute(image) if image is not None else 0.0
    return value


def _set_ramp(node, value, owner):
    """{"interpolation": ..., "elements": [[position, r, g, b, a], ...]} for a Color Ramp node."""
    ramp = getattr(node, "color_ramp", None)
    stops = value.get("elements", ())
    if ramp is None or not stops:
        raise RequestError("bad_request", f"{owner}: a colour ramp needs a Color Ramp node and at least one stop")
    _set_property(ramp, "interpolation", value.get("interpolation", "LINEAR"), owner)
    # A new ramp has two stops, and its last one cannot be removed.
    while len(ramp.elements) > 1:
        ramp.elements.remove(ramp.elements[-1])
    for index, (position, *color) in enumerate(stops):
        element = ramp.elements[0] if index == 0 else ramp.elements.new(position)
        element.position = position
        element.color = color


def _set_mapping(node, value, owner):
    """{"extend": ..., "clip": [min x, min y, max x, max y], "curves": [[[x, y, handle type], ...] or None, ...]}
    for the curves of an RGB Curves, Vector Curves or Float Curve node (`node.mapping`)."""
    mapping = getattr(node, "mapping", None)
    curves = value.get("curves", ())
    if mapping is None or len(curves) > len(mapping.curves):
        raise RequestError("bad_request", f"{owner}: a curve mapping of {len(curves)} curves needs a curve node with as many")
    if "extend" in value:
        _set_property(mapping, "extend", value["extend"], owner)
    clip = value.get("clip")
    if clip:
        # Each limit may not pass the opposite one (clip_min_x up to clip_max_x): open the
        # rectangle to Blender's limits first, then close it to the one sent.
        mapping.clip_min_x = mapping.clip_min_y = -100.0
        mapping.clip_max_x = mapping.clip_max_y = 100.0
        for name, limit in zip(("clip_min_x", "clip_min_y", "clip_max_x", "clip_max_y"), clip):
            _set_property(mapping, name, float(limit), owner)
    for curve, points in zip(mapping.curves, curves):
        if points is None:
            continue    # that curve stays as it is
        if len(points) < 2:
            raise RequestError("bad_request", f"{owner}: a curve needs at least two points")
        # A curve keeps at least two points (points.remove refuses the last two). Extra points go;
        # missing ones are added, and every point then gets its place in the order sent.
        while len(curve.points) > len(points):
            curve.points.remove(curve.points[len(curve.points) - 1])
        while len(curve.points) < len(points):
            curve.points.new(points[-1][0], points[-1][1])
        for point, (x, y, *handle) in zip(curve.points, points):
            point.location = (x, y)
            _set_property(point, "handle_type", handle[0] if handle else "AUTO", owner)
            # update() moves selected points into the clipping rectangle; a new point is selected.
            point.select = False
    mapping.update()


def _set_property(target, name, value, owner):
    """Set a property by its path ("cycles.emission_sampling"), or answer with a RequestError."""
    try:
        # "cycles.emission_sampling": a property of a part of the target.
        while "." in name:
            part, name = name.split(".", 1)
            target = getattr(target, part)
        setattr(target, name, value)
    except (AttributeError, TypeError, ValueError) as error:
        raise RequestError("bad_request", f"{owner}: cannot set {name!r} to {value!r} ({error})") from error


def _find_socket(sockets, key, owner):
    """A socket by its index, its identifier, or the name of an enabled one, in that order."""
    if isinstance(key, int):
        if 0 <= key < len(sockets):
            return sockets[key]
        raise RequestError("bad_request", f"{owner}: no socket number {key}")
    for socket in sockets:
        if socket.identifier == key:
            return socket
    for socket in sockets:
        if socket.name == key and socket.enabled:
            return socket
    raise RequestError("bad_request", f"{owner}: no socket named {key!r}")


def _set_default(socket, value):
    """A socket's own value, the sent value fitted to the socket's type and length."""
    if not hasattr(socket, "default_value"):
        return      # a shader socket: it has no value of its own
    current = socket.default_value
    if isinstance(value, (list, tuple)) and hasattr(current, "__len__"):
        value = list(value)
        # Colours are RGBA in Blender; the plugin may send RGB.
        if len(current) == 4 and len(value) == 3:
            value.append(1.0)
        # Any other length (a 2D vector) takes as many numbers as it has.
        value = (value + [0.0] * len(current))[:len(current)]
    elif isinstance(value, (list, tuple)):
        value = value[0] if value else 0.0
    if isinstance(current, bool):
        value = bool(value)
    elif isinstance(current, int) and isinstance(value, float):
        value = int(value)
    try:
        socket.default_value = value
    except (TypeError, ValueError) as error:
        raise RequestError("bad_request", f"{socket.node.bl_idname}: socket {socket.identifier!r} cannot take {value!r} ({error})") from error
