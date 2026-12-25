# SPDX-License-Identifier: GPL-3.0-or-later
"""An `environment` item: a world of its own that lights only the objects of its list, besides the scene's world.

Blender has one world and cannot link it to objects. A Sun light can be linked, may be as large as half the sky (`angle`
pi), and in Cycles its node tree may look a picture up by direction: two of them, one from above and one from below, light
an object exactly as a world does, with its reflections and refractions (measured: docs/reference/blender.md, "Linked
environments"). A picture is cut into pieces with a light each when the item asks for it (panorama.py), without which
small bright lights in it make the render very noisy. The disc of a Sky Texture's sun shines as a light more (sky_sun.py).

All lights of an item share one node group, which holds the item's graph made fit for a light, and one light linking
collection (lights.py): Blender takes 64 of those per scene. Each light's own tree only gives the group the piece it is for.

The lights are Cycles' only: Eevee ignores a light's node tree and would light the objects plain white. For Eevee the item
says `apart`: it is kept as a world of its own, and a final frame is rendered once more with it (final/apart.py).
"""

import math

import bpy
import numpy as np
from mathutils import Euler, Vector

from . import panorama, sky_sun
from .materials import build_nodes

# What a node of a world's tree gives for a direction, and which node of the light's tree gives the same: a light has
# neither a Generated coordinate nor a Normal that is the direction (measured); Geometry's Incoming is the way back.
_DIRECTION, _BACK = ("environment direction", "Vector"), ("environment geometry", "Incoming")
_DIRECTIONS = {
    "ShaderNodeTexCoord": {"Generated": _DIRECTION, "Object": _DIRECTION, "Normal": _BACK, "Reflection": _BACK},
    "ShaderNodeNewGeometry": {"Position": _DIRECTION, "Incoming": _BACK, "Normal": _BACK, "True Normal": _BACK},
}

# The group's inputs: what the light's own strength was made of is taken out of the picture again (Weight), and the borders
# of the light's piece in the panorama's own axes. The defaults hold every direction.
_WEIGHT = "Weight"
_BORDERS = (("Height Min", -2.0), ("Height Max", 2.0), ("Longitude Min", -4.0), ("Longitude Max", 4.0))


def build_environment(scene, item, blobs):
    """Builds an `environment` item, or brings the one there is up to date: its node group's graph, and its lights."""
    held = scene.environments.get(item["id"])
    if held is not None and (held["world"] is not None) != bool(item.get("apart")):
        remove_environment(scene, item["id"])
        held = None
    if item.get("apart"):
        if held is None:
            held = {"world": bpy.data.worlds.new(item["id"]), "lights": [], "sun": None, "group": None, "collection": None}
            scene.environments[item["id"]] = held
        if held["world"].node_tree is None:
            held["world"].use_nodes = True
        build_nodes(scene, held["world"].node_tree, item["nodes"], item.get("links", ()), item["id"])
        held["linking"] = item.get("linking")
        scene.light_links[item["id"]] = None
        return
    if held is None:
        held = {"world": None, "group": bpy.data.node_groups.new(item["id"], "ShaderNodeTree"), "collection": bpy.data.collections.new(item["id"]),
                "lights": [], "sun": None}
        bpy.context.scene.collection.children.link(held["collection"])
        scene.environments[item["id"]] = held
        _make_sockets(held["group"])
    pieces, lookup = _pieces(scene, item)
    _build_group(scene, held["group"], item, lookup if pieces is not None else None)
    suns = [_Sun((0.0, 0.0, 1.0), math.pi / 2, 1.0, {}), _Sun((0.0, 0.0, -1.0), math.pi / 2, 1.0, {})] if pieces is None else pieces
    lights = held["lights"]
    while len(lights) > len(suns):
        _remove_light(lights.pop())
    while len(lights) < len(suns):
        lights.append(_new_light(item["id"], held))
    for light, sun in zip(lights, suns):
        _set_light(light, sun)
    _set_sun(scene, held, item)
    linking = item.get("linking")
    # (Who is lit only: every object casts its shadow, as in a world, so that one kept from the environment still stands on the floor.)
    scene.light_links[item["id"]] = {"light": linking, "shadow": None} if linking else None


def lights_of(scene, item_id):
    """The light objects an item is in Blender: the lights of an environment, the object of a light, none for another id."""
    held = scene.environments.get(item_id)
    if held is not None:
        return held["lights"] + ([held["sun"]] if held["sun"] is not None else [])
    obj = scene.objects.get(item_id)
    return [obj] if obj is not None else []


def remove_environment(scene, item_id):
    """Takes an environment and everything made for it out of Blender; nothing for another id."""
    held = scene.environments.pop(item_id, None)
    if held is None:
        return
    for light in held["lights"] + ([held["sun"]] if held["sun"] is not None else []):
        _remove_light(light)
    if held["world"] is not None:
        bpy.data.worlds.remove(held["world"])
        return
    bpy.data.collections.remove(held["collection"])
    bpy.data.node_groups.remove(held["group"])


def counts(scene):
    """What a `scene` reply says of them, for tests: the lights there are, and the panoramas cut since Blender started."""
    return {"lights": sum(len(lights_of(scene, item_id)) for item_id in scene.environments), "cuts": panorama.cut_count}


# --- the lights ---------------------------------------------------------------------------------------------------------

class _Sun:
    """What one light is set to: where it shines from (in the scene's axes), its half angle, how much brighter it is than
    the picture it shows (which the group's Weight takes out again), and the borders of its piece."""

    def __init__(self, axis, half_angle, radiance, borders):
        self.axis = axis
        self.half_angle = half_angle
        self.radiance = radiance
        self.borders = borders


def _new_light(item_id, held):
    data = bpy.data.lights.new(item_id, 'SUN')
    if data.node_tree is None:
        data.use_nodes = True
    tree = data.node_tree
    tree.nodes.clear()
    group = tree.nodes.new("ShaderNodeGroup")
    group.name = "Environment"
    group.node_tree = held["group"]
    output = tree.nodes.new("ShaderNodeOutputLight")
    output.location = (240.0, 0.0)
    tree.links.new(group.outputs[0], output.inputs[0])
    return _new_object(item_id, data, held)


def _new_object(item_id, data, held):
    obj = bpy.data.objects.new(item_id, data)
    obj.visible_camera = False
    held["collection"].objects.link(obj)
    return obj


def _set_light(obj, sun):
    """Only what differs is set: a light that stays as it is costs the live render nothing."""
    data = obj.data
    # A Sun light's radiance is its energy / (pi sin²(angle / 2)).
    _set_shape(obj, sun.axis, sun.half_angle, sun.radiance * math.pi * math.sin(sun.half_angle) ** 2)
    inputs = data.node_tree.nodes["Environment"].inputs
    for name, value in ((_WEIGHT, 1.0 / sun.radiance), *((name, sun.borders.get(name, whole)) for name, whole in _BORDERS)):
        if not math.isclose(inputs[name].default_value, value, rel_tol=1e-6, abs_tol=1e-12):
            inputs[name].default_value = value


def _set_shape(obj, axis, half_angle, energy):
    for name, value in (("angle", 2.0 * half_angle), ("energy", energy)):
        if not math.isclose(getattr(obj.data, name), value, rel_tol=1e-6, abs_tol=1e-12):
            setattr(obj.data, name, value)
    # (A light shines along its local -Z, so its +Z is where it shines from.)
    turned = Vector(axis).to_track_quat('Z', 'Y').to_matrix().to_4x4()
    if any(abs(a - b) > 1e-6 for row, other in zip(obj.matrix_world, turned) for a, b in zip(row, other)):
        obj.matrix_world = turned


def _set_sun(scene, held, item):
    """The light that is the disc of a Sky Texture's sun, where the item's sky is the whole of its world; taken away where there is none.
    A disc in any other graph is left out, with a warning."""
    skies = [node for node in item["nodes"] if node["type"] == "ShaderNodeTexSky" and sky_sun.has_disc(node.get("props", {}))]
    strength, energy = _sky_strength(item, skies[0]) if len(skies) == 1 else None, 0.0
    if skies and strength is None:
        scene.warn(f"{_name(item)}: the sun disc of its Sky Texture is left out: an environment that lights only some objects has one where the sky "
                   "alone, at a strength, is its world.")
    if strength is not None:
        props = skies[0].get("props", {})
        color = [value * strength for value in sky_sun.irradiance(props)]
        energy = max(color)
    if energy <= 0.0:
        if held["sun"] is not None:
            _remove_light(held["sun"])
            held["sun"] = None
        return
    if held["sun"] is None:
        held["sun"] = _new_object(item["id"], bpy.data.lights.new(item["id"], 'SUN'), held)
    _set_shape(held["sun"], sky_sun.direction(props), float(props.get("sun_size", 0.009512)) / 2.0, energy)
    held["sun"].data.color = [value / energy for value in color]


def _sky_strength(item, sky):
    """The strength of the Background through which the Sky Texture alone is the item's world, or None for any other graph."""
    out = [link for link in item["links"] if link[0] == sky["name"]]
    if len(out) != 1 or out[0][3] != "Color":
        return None
    background = next(node for node in item["nodes"] if node["name"] == out[0][2])
    if background["type"] != "ShaderNodeBackground" or any(link[2] == background["name"] and link[3] != "Color" for link in item["links"]):
        return None
    kinds = {node["name"]: node["type"] for node in item["nodes"]}
    ends = [kinds[link[2]] for link in item["links"] if link[0] == background["name"]]
    return float(background.get("inputs", {}).get("Strength", 1.0)) if ends == ["ShaderNodeOutputWorld"] else None


def _remove_light(obj):
    data = obj.data
    bpy.data.objects.remove(obj)
    bpy.data.lights.remove(data)


# --- the pieces ---------------------------------------------------------------------------------------------------------

def _pieces(scene, item):
    """The lights of a panorama that is to be cut, and the socket that gives the place it is looked up at, as (node, output);
    None for an item that is lit whole, by two halves of the sky."""
    count = int(item.get("pieces", 0))
    image_id = item.get("image")
    if count < 2 or image_id is None:
        return None, None
    image = scene.images.get(image_id)
    if image is None:
        return None, None       # a missing file: said when the image was built, and black or pink all over
    place = _lookup(item, image_id)
    if place is None:
        scene.warn(f"{_name(item)}: its panorama is not looked up by a turned direction alone; it is lit whole, not in pieces.")
        return None, None
    lookup, to_scene = place
    cut = panorama.pieces_of(image, count)
    if cut is None:
        scene.warn(f"{_name(item)}: the pixels of its picture could not be read; it is lit whole, not in pieces.")
        return None, None
    suns = []
    for piece in cut:
        axis = to_scene @ np.array(piece.axis)
        radiance = piece.weight / (2.0 * math.pi * (1.0 - math.cos(piece.half_angle)))
        borders = {}
        # The panorama's borders themselves are left at the defaults: nothing lies beyond them.
        if piece.v0 > 0.0:
            borders["Height Min"] = -math.cos(math.pi * piece.v0)
        if piece.v1 < 1.0:
            borders["Height Max"] = -math.cos(math.pi * piece.v1)
        if piece.u1 < 1.0:
            borders["Longitude Min"] = (0.5 - piece.u1) * 2.0 * math.pi
        if piece.u0 > 0.0:
            borders["Longitude Max"] = (0.5 - piece.u0) * 2.0 * math.pi
        suns.append(_Sun(tuple(axis / np.linalg.norm(axis)), piece.half_angle, radiance, borders))
    return suns, lookup


def _name(item):
    return f"Environment \"{item.get('name') or item['id']}\""


def _lookup(item, image_id):
    """Where the Environment Texture that shows the image is looked up: the output that gives the place, and the matrix that takes
    a direction of the panorama to the scene's. Known for a direction that goes through one Mapping node at most; else None."""
    nodes = {node["name"]: node for node in item["nodes"]}
    shows = [node for node in item["nodes"] if node["type"] == "ShaderNodeTexEnvironment" and node.get("props", {}).get("image") == image_id]
    if len(shows) != 1 or shows[0]["props"].get("projection", "EQUIRECTANGULAR") != "EQUIRECTANGULAR":
        return None

    def into(node, socket):
        return next(((link[0], link[1]) for link in item["links"] if link[2] == node["name"] and link[3] == socket), None)

    source = into(shows[0], "Vector")
    if source is None:
        return None
    turn = np.identity(3)
    mapping = nodes[source[0]]
    start = source
    if mapping["type"] == "ShaderNodeMapping":
        values = mapping.get("inputs", {})
        if mapping.get("props", {}).get("vector_type", "POINT") != "POINT" or any(values.get("Location", ())) or \
                any(into(mapping, name) for name in ("Location", "Rotation", "Scale")):
            return None
        turn = np.array(Euler(values.get("Rotation", (0.0, 0.0, 0.0)), 'XYZ').to_matrix()) @ np.diag(values.get("Scale", (1.0, 1.0, 1.0)))
        # A turn, mirrored or not: only that keeps the cones cones.
        if not np.allclose(turn @ turn.T, np.identity(3), atol=1e-4):
            return None
        start = into(mapping, "Vector")
    if start is None or nodes[start[0]]["type"] != "ShaderNodeTexCoord" or start[1] != "Generated":
        return None
    return (_DIRECTION if start == source else source), turn.T


# --- the node group -----------------------------------------------------------------------------------------------------

def _make_sockets(group):
    group.interface.new_socket("Emission", in_out='OUTPUT', socket_type="NodeSocketShader")
    for name, value in ((_WEIGHT, 1.0), *_BORDERS):
        group.interface.new_socket(name, in_out='INPUT', socket_type="NodeSocketFloat").default_value = value


def _build_group(scene, group, item, lookup):
    """The item's graph (a world's) in the lights' node group. `lookup`: the output that gives the place in a panorama that is cut."""
    nodes, links = _as_light(item)
    build_nodes(scene, group, nodes, links, item["id"])
    direction = group.nodes[_DIRECTION[0]].outputs[_DIRECTION[1]]
    for node in group.nodes:
        # A texture looks itself up by the direction where nothing is wired in; in a light it would not.
        vector = node.inputs.get("Vector") if node.bl_idname.startswith("ShaderNodeTex") else None
        if vector is not None and vector.enabled and not vector.is_linked:
            group.links.new(direction, vector)
    own = group.nodes.new("NodeGroupInput")
    factor = own.outputs[_WEIGHT]
    if lookup is not None:
        factor = _inside(group, group.nodes[lookup[0]].outputs[lookup[1]], own.outputs, factor)
    for node in [node for node in group.nodes if node.bl_idname == "ShaderNodeEmission"]:
        strength = node.inputs["Strength"]
        times = _math(group, 'MULTIPLY', strength.links[0].from_socket if strength.is_linked else strength.default_value, factor)
        group.links.new(times, strength)


def _as_light(item):
    """The nodes and links of the item with a light's in place of a world's: an Emission for a Background, the group's output for the
    World Output, the direction from the Geometry node where a world's tree has it from the Texture Coordinate or Geometry node."""
    nodes, renamed, outputs = [], {}, set()
    for node in item["nodes"]:
        if node["type"] == "ShaderNodeBackground":
            node = {**node, "type": "ShaderNodeEmission"}
            renamed[node["name"], "Background"] = (node["name"], "Emission")
        elif node["type"] == "ShaderNodeOutputWorld":
            outputs.add(node["name"])
            node = {"name": node["name"], "type": "NodeGroupOutput"}
        elif node["type"] == "ShaderNodeTexSky" and sky_sun.has_disc(node.get("props", {})):
            node = {**node, "props": {**node.get("props", {}), "sun_disc": False}}      # _set_sun
        for name, stands_for in _DIRECTIONS.get(node["type"], {}).items():
            renamed[node["name"], name] = stands_for
        nodes.append(node)
    links = []
    for from_node, from_socket, to_node, to_socket in item["links"]:
        if to_node in outputs:
            if to_socket not in ("Surface", 0):
                continue        # a world's volume: a light has none
            to_socket = "Emission"
        links.append([*renamed.get((from_node, from_socket), (from_node, from_socket)), to_node, to_socket])
    # (The world's own coordinate nodes, where the direction took the place of all they gave.)
    used = {link[0] for link in links}
    nodes = [node for node in nodes if node["type"] not in _DIRECTIONS or node["name"] in used]
    nodes.append({"name": _BACK[0], "type": "ShaderNodeNewGeometry"})
    nodes.append({"name": _DIRECTION[0], "type": "ShaderNodeVectorMath", "props": {"operation": "SCALE"}, "inputs": {"Scale": -1.0}})
    links.append([*_BACK, _DIRECTION[0], "Vector"])
    return nodes, links


def _math(group, operation, first, second=None):
    """A Math node on one or two values, each an output of another node or a number; its output."""
    node = group.nodes.new("ShaderNodeMath")
    node.operation = operation
    for socket, value in zip(node.inputs, (first, second)):
        if isinstance(value, (int, float)):
            socket.default_value = value
        elif value is not None:
            group.links.new(value, socket)
    return node.outputs[0]


def _inside(group, place, borders, factor):
    """`factor` where the place in the panorama lies in the light's piece, else 0. Each border belongs to one side of it, so that the
    pieces cover every direction once."""
    split = group.nodes.new("ShaderNodeSeparateXYZ")
    group.links.new(place, split.inputs[0])
    longitude = _math(group, 'ARCTAN2', split.outputs[1], split.outputs[0])
    for value, low, high in ((split.outputs[2], "Height Min", "Height Max"), (longitude, "Longitude Min", "Longitude Max")):
        factor = _math(group, 'MULTIPLY', factor, _math(group, 'GREATER_THAN', value, borders[low]))
        factor = _math(group, 'MULTIPLY', factor, _math(group, 'SUBTRACT', 1.0, _math(group, 'GREATER_THAN', value, borders[high])))
    return factor
