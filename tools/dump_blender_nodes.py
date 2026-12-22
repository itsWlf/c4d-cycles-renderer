# SPDX-License-Identifier: GPL-3.0-or-later
"""Asks Blender for every shader node it has and writes them as JSON. Runs inside Blender:

    blender -b --factory-startup --python tools\\dump_blender_nodes.py -- <output.json>

For each node type that can be put into a material's node tree: its type name, its label,
its colour tag, its input and output sockets (identifier, name, kind, default) and its own
properties (the dropdowns and switches on the node itself), which of those settings show and hide
which sockets, and the node's place in Blender's Add menu; and the types Blender would not create in
a material's node tree, with its reason. tools\\make_nodes.py turns the file into the table the plugin
builds its Cinema 4D nodes from.
"""

import itertools
import json
import sys

import bpy

SKIP_PROPERTIES = {"rna_type", "type", "location", "width", "width_hidden", "height", "dimensions", "name", "label", "inputs", "outputs",
                   "internal_links", "parent", "use_custom_color", "color", "select", "show_options", "show_preview", "hide", "mute",
                   "show_texture", "bl_idname", "bl_label", "bl_description", "bl_icon", "bl_static_type", "bl_width_default",
                   "bl_width_min", "bl_width_max", "bl_height_default", "bl_height_min", "bl_height_max", "warning_propagation",
                   "location_absolute", "color_tag"}


def plain(value):
    if hasattr(value, "__len__") and not isinstance(value, str):
        return [float(v) for v in value]
    if isinstance(value, (bool, int, float, str)):
        return value
    return None


def number_ui(rna):
    """How Blender's interface treats a number property: its step (in hundredths of a unit for floats, as RNA
    keeps it), precision, subtype and soft and hard range."""
    ui = {"step": rna.step, "subtype": rna.subtype, "soft_min": rna.soft_min, "soft_max": rna.soft_max, "min": rna.hard_min, "max": rna.hard_max}
    if rna.type == "FLOAT":
        ui["precision"] = rna.precision
    return {key: (None if isinstance(value, float) and abs(value) > 1e30 else value) for key, value in ui.items()}


def describe(node):
    entry = {"type": node.bl_idname, "label": node.bl_label, "color_tag": getattr(node, "color_tag", ""), "inputs": [], "outputs": [], "properties": []}
    for socket in node.inputs:
        if not socket.enabled and socket.identifier.startswith("__"):
            continue
        described = {"identifier": socket.identifier, "name": socket.name, "kind": socket.bl_idname, "enabled": socket.enabled,
                     "default": plain(socket.default_value) if hasattr(socket, "default_value") else None}
        # Numbers (0.3.0): how Blender steps them and their range (make_nodes.py, number_plan). Only
        # the socket class's range can be read: a socket's own range (its declaration's min and max, which
        # Blender's field uses through rna_NodeSocketStandard_float_range) is not in bl_rna, and assigning a value
        # beyond it from Python is not clamped (measured on 5.2.3: a Principled BSDF's Roughness took 5.0). So a
        # factor socket has its class's 0..1, a plain float socket no range.
        if hasattr(socket, "default_value") and isinstance(socket.default_value, (float, int)) and not isinstance(socket.default_value, bool):
            described["ui"] = number_ui(socket.bl_rna.properties["default_value"])
        entry["inputs"].append(described)
    for socket in node.outputs:
        entry["outputs"].append({"identifier": socket.identifier, "name": socket.name, "kind": socket.bl_idname, "enabled": socket.enabled})
    for prop in node.bl_rna.properties:
        if prop.identifier in SKIP_PROPERTIES or prop.is_readonly or prop.is_hidden:
            continue
        if prop.type == "ENUM":
            try:
                items = [[item.identifier, item.name] for item in prop.enum_items]
            except Exception:   # noqa: BLE001
                items = []
            if items:
                entry["properties"].append({"identifier": prop.identifier, "name": prop.name, "kind": "ENUM", "items": items,
                                            "default": getattr(node, prop.identifier)})
        elif prop.type in ("BOOLEAN", "INT", "FLOAT", "STRING") and not getattr(prop, "is_array", False):
            described = {"identifier": prop.identifier, "name": prop.name, "kind": prop.type, "default": plain(getattr(node, prop.identifier))}
            if prop.type in ("INT", "FLOAT"):
                described["ui"] = number_ui(prop)
            entry["properties"].append(described)
    entry["show"], entry["show_any"], entry["show_unclear"] = availability(node, entry)
    return entry


def availability(node, entry):
    """Which sockets a setting of the node shows and hides: {"in:<identifier>": {property: [values]}}, the
    sockets of these that one of the settings shows by itself, and those neither reading describes.

    Blender switches sockets on and off with the dropdowns on the node (Mix: one set of inputs per
    data type). Each dropdown and switch is tried value by value, the others left at their defaults;
    a socket no single setting brings up is looked for with two settings at once. Where several settings
    act on one socket, every combination of them is tried: the socket shows when each has one of its values
    (Voronoi Texture: Position), or when any has (Sky Texture: Vector, for the sky types without a sun disc
    and for every type with the disc off).
    """
    def state():
        result = {"in:" + s.identifier: s.enabled for s in node.inputs}
        result.update({"out:" + s.identifier: s.enabled for s in node.outputs})
        return result

    choices = {}
    for prop in entry["properties"]:
        if prop["kind"] == "ENUM":
            choices[prop["identifier"]] = [item[0] for item in prop["items"]]
        elif prop["kind"] == "BOOLEAN":
            choices[prop["identifier"]] = [False, True]
    defaults = {name: getattr(node, name) for name in choices}

    def put(values):
        for name, value in defaults.items():
            try:
                setattr(node, name, values.get(name, value))
            except Exception:   # noqa: BLE001
                pass

    base = state()
    shown = {}
    for name, values in choices.items():
        seen = {}
        for value in values:
            put({name: value})
            for socket, enabled in state().items():
                seen.setdefault(socket, []).append(enabled)
        for socket, flags in seen.items():
            if any(flags) and not all(flags):
                shown.setdefault(socket, {})[name] = [value for value, flag in zip(values, flags) if flag]
    put({})
    # Sockets that are off and that no single setting switches on: two settings together.
    names = list(choices)
    for socket in [s for s, enabled in base.items() if not enabled and s not in shown]:
        for i, first in enumerate(names):
            for second in names[i + 1:]:
                if len(choices[first]) * len(choices[second]) > 400:
                    continue
                hits = []
                for a in choices[first]:
                    for b in choices[second]:
                        put({first: a, second: b})
                        if state().get(socket):
                            hits.append((a, b))
                if hits:
                    shown[socket] = {first: sorted({a for a, _ in hits}, key=choices[first].index),
                                     second: sorted({b for _, b in hits}, key=choices[second].index)}
                    break
            if socket in shown:
                break
    # Several settings on one socket: do all of them have to agree, or is one enough?
    show_any, unclear = [], []
    for socket, rule in shown.items():
        if len(rule) < 2:
            continue
        combinations = list(itertools.product(*[choices[name] for name in rule]))
        if len(combinations) > 2000:
            unclear.append(socket)
            continue
        every = one = True
        for values in combinations:
            put(dict(zip(rule, values)))
            enabled = bool(state().get(socket))
            fits = [value in rule[name] for name, value in zip(rule, values)]
            every = every and enabled == all(fits)
            one = one and enabled == any(fits)
        if one and not every:
            show_any.append(socket)
        elif not every:
            unclear.append(socket)
    put({})
    return shown, show_any, unclear


def menus():
    """Where Blender's Add menu of the Shader Editor keeps each node: {"ShaderNodeMath": "Utilities/Math"}."""
    import os
    import re
    path = os.path.join(bpy.utils.system_resource("SCRIPTS"), "startup", "bl_ui", "node_add_menu_shader.py")
    paths = {"NODE_MT_shader_node_input_constant_base": "Input/Constant", "NODE_MT_shader_node_math_base": "Utilities/Math",
             "NODE_MT_shader_node_vector_base": "Utilities/Vector"}
    result, current, label = {}, None, None
    for line in open(path, encoding="utf-8"):
        match = re.match(r"class (\w+)\(", line)
        if match:
            current, label = match.group(1), None
        match = re.match(r'\s+bl_label = "(.*)"', line)
        if match and current and label is None:
            label = paths.get(current, match.group(1))
        for name in re.findall(r'"(ShaderNode\w+)"', line):
            if label and (name not in result or label == "Utilities/Math"):
                result[name] = label
    return result


def main():
    output = sys.argv[sys.argv.index("--") + 1]
    material = bpy.data.materials.new("probe")
    material.use_nodes = True     # still needed in 5.2 for a node tree to exist
    tree = material.node_tree
    nodes = []
    failed = {}
    for name in sorted(dir(bpy.types)):
        if not name.startswith("ShaderNode") or name in ("ShaderNode", "ShaderNodeTree", "ShaderNodeCustomGroup", "ShaderNodeGroup"):
            continue
        try:
            node = tree.nodes.new(name)
        except Exception as error:   # noqa: BLE001  (not for this kind of tree, or abstract)
            failed[name] = str(error)
            continue
        nodes.append(describe(node))
        tree.nodes.remove(node)
    with open(output, "w", encoding="utf-8") as file:
        json.dump({"blender": bpy.app.version_string, "nodes": nodes, "failed": failed, "menus": menus()}, file, indent=1)
    print("NODES", len(nodes))


main()
