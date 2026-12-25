# SPDX-License-Identifier: GPL-3.0-or-later
"""The shader of trace sets (trace_sets.py): the nodes that make a material transparent for rays that started on chosen objects."""

import os

import bpy

KINDS = ("glossy", "transmission", "diffuse", "shadow", "environment_shadow")
_LIGHT_PATH = {"glossy": "Is Glossy Ray", "transmission": "Is Transmission Ray", "diffuse": "Is Diffuse Ray",
               "environment_shadow": "Is Shadow Ray"}      # (Shadows of lamps are light linking: trace_lamps.py.)
# The marks on the asking objects' meshes: this and a number. Another name in every Blender: a .blend file saved from one can be
# linked into the scene of another (a `proxy` item), and its marks must not be taken for this scene's.
MARK = f"cr_trace_{os.urandom(3).hex()}_"
# How far before and behind the start of the arriving ray the short ray reaches, in metres. Fixed: 0.01 mm to 10 mm gave one
# picture, and a length that grew with the distance from the origin reached other objects there.
REACH = 0.001


def let_through(material, described):
    """Before Cycles' output of a material: transparent for the rays of the rule. Eevee keeps the material as it is."""
    tree = material.node_tree
    output = tree.get_output_node('CYCLES')
    if output is None or not output.inputs["Surface"].is_linked:
        return
    material.use_transparent_shadow = True
    nodes, links = tree.nodes, tree.links
    surface = output.inputs["Surface"].links[0].from_socket

    path = nodes.new("ShaderNodeLightPath")
    geometry = nodes.new("ShaderNodeNewGeometry")
    factors = []
    for ask, entries in ((_ask_marks, [entry for entry in described if isinstance(entry[0], int)]), (_ask_boxes, [entry for entry in described if not isinstance(entry[0], int)])):
        if entries:
            asked = [(source, _any_of(tree, [_ray_kind(tree, path, kind) for kind in kinds]), itself) for source, kinds, itself in entries]
            factors.append(ask(tree, path, geometry, asked, sorted({kind for _source, kinds, _itself in entries for kind in kinds})))
    factor = _any_of(tree, factors)

    transparent = nodes.new("ShaderNodeBsdfTransparent")
    mix = nodes.new("ShaderNodeMixShader")
    links.new(factor, mix.inputs[0])
    links.new(surface, mix.inputs[1])
    links.new(transparent.outputs[0], mix.inputs[2])
    if output.target == 'ALL':
        # An output of its own for Cycles: Eevee, where a file with these materials is opened in it, renders the surface.
        ours = nodes.new("ShaderNodeOutputMaterial")
        ours.target = 'CYCLES'
        for name in ("Volume", "Displacement"):
            if output.inputs[name].is_linked:
                links.new(output.inputs[name].links[0].from_socket, ours.inputs[name])
        output.target = 'EEVEE'
        output = ours
        output.is_active_output = True
    links.new(mix.outputs[0], output.inputs["Surface"])


def _math(tree, operation, first, second):
    """The output of a Math node; each operand a socket or a number."""
    node = tree.nodes.new("ShaderNodeMath")
    node.operation = operation
    for value, socket in zip((first, second), node.inputs):
        if isinstance(value, bpy.types.NodeSocket):
            tree.links.new(value, socket)
        else:
            socket.default_value = value
    return node.outputs[0]


def _vector(tree, operation, first, second=None, scale=None):
    """The output of a Vector Math node."""
    node = tree.nodes.new("ShaderNodeVectorMath")
    node.operation = operation
    operands = [(first, node.inputs[0]), (second, node.inputs[1])]
    if scale is not None:
        operands.append((scale, node.inputs["Scale"]))      # (there with the operation Scale only)
    for value, socket in operands:
        if isinstance(value, bpy.types.NodeSocket):
            tree.links.new(value, socket)
        elif value is not None:
            socket.default_value = value
    return node.outputs["Value" if operation == "DOT_PRODUCT" else "Vector"]


def _ray_kind(tree, path, kind):
    """1 for the rays of a kind, as Blender's own ray visibility tells them apart: a ray that goes through a surface is a
    transmission ray and nothing else. (The Light Path node calls it glossy, or diffuse, as well.)"""
    socket = path.outputs[_LIGHT_PATH[kind]]
    if kind not in ("glossy", "diffuse"):
        return socket
    only = _math(tree, 'SUBTRACT', socket, path.outputs[_LIGHT_PATH["transmission"]])
    only.node.use_clamp = True
    return only


def _any_of(tree, sockets):
    """The greatest of some values between 0 and 1."""
    result = sockets[0]
    for socket in sockets[1:]:
        result = _math(tree, 'MAXIMUM', result, socket)
    return result


def _ask_marks(tree, path, geometry, asked, kinds):
    """1 where the arriving ray started on a marked mesh: a Raycast node through its start, back the way it came, so that it meets
    the asking surface from outside (a particle is met from outside only: measured). Its length is 0, and no ray is cast, for the
    kinds of rays the rule does not name."""
    start = _vector(tree, 'ADD', geometry.outputs["Position"],
                    _vector(tree, 'SCALE', geometry.outputs["Incoming"], scale=_math(tree, 'SUBTRACT', path.outputs["Ray Length"], REACH)))
    cast = tree.nodes.new("ShaderNodeRaycast")
    # (Two sets of the same asking objects, one that hides an object from itself and one that does not, have one mark.)
    names = sorted({f"{MARK}{number}" for number, _kind, _itself in asked})
    for name in names:
        cast.sample_attribute_items.new('FLOAT', name)
    for socket, name in zip([socket for socket in cast.inputs if socket.type == 'STRING'], names):
        socket.default_value = name
    tree.links.new(start, cast.inputs["Position"])
    tree.links.new(geometry.outputs["Incoming"], cast.inputs["Direction"])
    any_kind = _any_of(tree, [_ray_kind(tree, path, kind) for kind in kinds])
    tree.links.new(_math(tree, 'MULTIPLY', any_kind, 2.0 * REACH), cast.inputs["Length"])
    found = []
    for number, kind, itself in asked:
        mark = _math(tree, 'MULTIPLY', next(socket for socket in cast.outputs if socket.name == f"{MARK}{number}"), kind)
        if itself:
            # The object asks itself too, as one of its set: what is its own it always sees.
            mark = _math(tree, 'MULTIPLY', mark, _math(tree, 'SUBTRACT', 1.0, cast.outputs["Self Hit"]))
        found.append(mark)
    return _any_of(tree, found)


def _ask_boxes(tree, path, geometry, asked, _kinds):
    """1 where the arriving ray started inside one of the boxes: for the kinds of rays that cannot ask the marks (trace_sets.py)."""
    start = _vector(tree, 'ADD', geometry.outputs["Position"], _vector(tree, 'SCALE', geometry.outputs["Incoming"], scale=path.outputs["Ray Length"]))
    found = []
    for boxes, kind, _itself in asked:
        for rows in boxes:
            inside = kind
            for x, y, z, offset, half in rows:
                along = _math(tree, 'ADD', _vector(tree, 'DOT_PRODUCT', start, (x, y, z)), offset)
                inside = _math(tree, 'MULTIPLY', inside, _math(tree, 'LESS_THAN', _math(tree, 'ABSOLUTE', along, 0.0), half))
            found.append(inside)
    return _any_of(tree, found) if found else _math(tree, 'MULTIPLY', path.outputs["Is Camera Ray"], 0.0)
