# SPDX-License-Identifier: GPL-3.0-or-later
"""Node trees read back as the protocol's node graphs (protocol.md, "Node graphs"), and the `image`
and `material` items they need.

A graph of the protocol has no groups, reroutes, frames or muted nodes: what a material's tree holds
of them is resolved here. A group's nodes are written in its place (named "<group node>/<node>"), wires
through a group's inputs and outputs, through reroutes and through a muted node (by its internal links)
are followed to where they come from, and a value that reaches an input that way is written as that
input's value, converted to the input's type as Blender converts it. Only the nodes an output reaches are
written. The legacy Mix node (`ShaderNodeMixRGB`) is written as Blender's Mix node in colour mode, which
computes the same.
"""

import os

import bpy

from . import traces
from .values import number, numbers

# Output nodes a tree is evaluated from.
_OUTPUTS = {"ShaderNodeOutputMaterial", "ShaderNodeOutputWorld", "ShaderNodeOutputLight", "ShaderNodeOutputAOV"}

# Nodes the items cannot carry: left out with a sentence (wires from them are dropped, so what they fed keeps
# its own value).
_NOT_CARRIED = {
    "ShaderNodeScript": "OSL Script nodes are not written (a Cycles Render Scene does not carry scripts yet)",
    "ShaderNodeOutputAOV": "AOV Output nodes are not written (render passes of a material's own are not described)",
    "ShaderNodeTexPointDensity": "Point Density textures are not written (they read another object's points)",
}

# Node properties that are Blender's for every node, or that shader nodes do not use.
_IGNORED = {"texture_mapping", "color_mapping", "image_user", "node_tree", "interface"}

# The legacy Mix node's sockets, as Blender's Mix node in colour mode names them.
_MIX_RGB_SOCKETS = {"Fac": "Factor_Float", "Color1": "A_Color", "Color2": "B_Color", "Color": "Result_Color"}

# Luminance weights of Rec.709, for a colour that reaches a number input through a group's boundary.
_LUMA = (0.2126, 0.7152, 0.0722)

_base_properties = None


def _base():
    """The properties every shader node has (name, location, ...): never written as `props`."""
    global _base_properties
    if _base_properties is None:
        _base_properties = {p.identifier for p in bpy.types.ShaderNode.bl_rna.properties} | _IGNORED
    return _base_properties


# --- values ---------------------------------------------------------------------------------------------
def socket_value(socket):
    """A socket's own value as JSON: a number, a boolean, a string or a list of numbers; None when it has none."""
    if not hasattr(socket, "default_value"):
        return None
    value = socket.default_value
    if isinstance(value, bool) or isinstance(value, str):
        return value
    if isinstance(value, int):
        return value
    if isinstance(value, float):
        return number(value)
    try:
        return numbers(value)
    except TypeError:
        return None


def _fit(value, target):
    """`value` converted to the type of the input socket `target`, as Blender converts between sockets."""
    current = getattr(target, "default_value", None)
    if current is None or value is None:
        return None
    if isinstance(current, str):
        return value if isinstance(value, str) else None
    if hasattr(current, "__len__"):
        size = len(current)
        if isinstance(value, list):
            values = list(value)
        elif isinstance(value, (int, float)):
            values = [float(value)] * 3
        else:
            return None
        if size == 4 and len(values) == 3:
            values.append(1.0)
        return (values + [0.0] * size)[:size]
    if isinstance(value, list):
        if len(value) >= 4:     # a colour: its brightness
            value = sum(w * c for w, c in zip(_LUMA, value))
        else:                   # a vector: the mean of its numbers
            value = sum(value) / max(1, len(value))
    if isinstance(value, str):
        return None
    if isinstance(current, bool):
        return bool(value)
    if isinstance(current, int):
        return int(value)
    return number(float(value))


# --- images -------------------------------------------------------------------------------------------------
def image_id(state, image):
    """The id of the `image` item of a picture, written once per picture; None for one the items cannot say."""
    image = image.original if image.original is not None else image
    images = state.image_ids
    key = image.as_pointer()
    if key in images:
        return images[key]
    images[key] = None
    item = {"kind": "image", "id": None, "name": image.name, "path": None, "colorspace": image.colorspace_settings.name}
    if image.alpha_mode != "STRAIGHT":
        item["alpha_mode"] = image.alpha_mode
    if image.packed_file is not None:
        # The bytes of the file as it was packed: written beside the .crs.
        extension = os.path.splitext(image.filepath)[1] or "." + image.file_format.lower().replace("open_exr", "exr").replace("jpeg", "jpg")
        absolute, relative = state.beside(os.path.splitext(image.name)[0], extension)
        with open(absolute, "wb") as handle:
            handle.write(image.packed_file.data)
        item["path"] = relative
        state.count("packed pictures written beside the file")
    elif image.source == "GENERATED":
        path = _save_generated(state, image)
        if path is None:
            return None
        item["path"] = path
        state.count("generated pictures saved beside the file")
    elif image.source in ("FILE", "SEQUENCE", "MOVIE", "TILED"):
        source = bpy.path.abspath(image.filepath, library=image.library)
        if image.source == "TILED":
            source = source.replace("<UDIM>", str(image.tiles[0].number if len(image.tiles) else 1001))
            state.report.add("UDIM pictures are written as their first tile", image.name)
        elif image.source in ("SEQUENCE", "MOVIE"):
            state.report.add("Picture sequences and movies are written as one picture (the file Blender names)", image.name)
        if image.is_dirty:
            state.report.add("Pictures with unsaved changes are written as their file on disk", image.name)
        if not os.path.isfile(source):
            state.report.add("Pictures whose file is not there are named by their path", image.name, left_out=False)
        item["path"] = state.file_path(source)
    else:
        state.report.add("Pictures that are not files (Viewer nodes, render results) are not written", image.name)
        return None
    item["id"] = images[key] = state.new_id("image")
    state.items.append(item)
    state.count("pictures")
    return item["id"]


def _save_generated(state, image):
    """A picture Blender generated (a colour, a grid) saved beside the .crs through a copy, so that the
    user's picture is not changed. Floats as OpenEXR, the rest as PNG."""
    is_float = image.is_float
    absolute, relative = state.beside(image.name, ".exr" if is_float else ".png")
    copy = image.copy()
    try:
        copy.filepath_raw = absolute
        copy.file_format = "OPEN_EXR" if is_float else "PNG"
        copy.save()
    except RuntimeError as error:
        state.report.add(f"Generated pictures could not be saved ({error})", image.name)
        return None
    finally:
        bpy.data.images.remove(copy)
    return relative


# --- graphs ---------------------------------------------------------------------------------------------------
class _Context:
    """Where a node is: the top of the tree, or inside a group node (inside another, ...)."""

    def __init__(self, tree, prefix="", group=None, parent=None):
        self.tree, self.prefix, self.group, self.parent = tree, prefix, group, parent

    def inner(self, group_node):
        return _Context(group_node.node_tree, f"{self.prefix}{group_node.name}/", group_node, self)


def _links_into(cache, tree):
    """{input socket pointer: link} of a tree's working links."""
    key = tree.as_pointer()
    if key not in cache:
        found = {}
        for link in tree.links:
            if link.is_valid and not link.is_muted and not link.is_hidden:
                found[link.to_socket.as_pointer()] = link
        cache[key] = found
    return cache[key]


def _available(socket):
    return socket.enabled and not getattr(socket, "is_unavailable", False)


def _active_group_output(tree):
    outputs = [node for node in tree.nodes if node.bl_idname == "NodeGroupOutput"]
    for node in outputs:
        if node.is_active_output:
            return node
    return outputs[0] if outputs else None


class _Graph:
    """One node tree read as the protocol's `nodes` and `links`."""

    def __init__(self, state, tree, owner, object_id):
        self.state, self.tree, self.owner, self.object_id = state, tree, owner, object_id
        self.links_cache = {}
        self.names = {}         # (context prefix, node pointer) -> the node's name in the description
        self.used_names = set()
        self.groups = 0

    # Where a value comes from: ("node", context, node, output identifier), ("value", value), or None (nothing:
    # the input keeps its own value).
    def from_input(self, context, socket):
        link = _links_into(self.links_cache, context.tree).get(socket.as_pointer())
        if link is None:
            return ("value", socket_value(socket))
        if not _available(link.from_socket):
            return None
        return self.from_output(context, link.from_node, link.from_socket)

    def from_output(self, context, node, socket):
        kind = node.bl_idname
        if kind == "NodeReroute":
            link = _links_into(self.links_cache, context.tree).get(node.inputs[0].as_pointer())
            return self.from_output(context, link.from_node, link.from_socket) if link is not None else None
        if kind == "NodeGroupInput":
            if context.group is None:
                return None
            outer = next((s for s in context.group.inputs if s.identifier == socket.identifier), None)
            return self.from_input(context.parent, outer) if outer is not None else None
        if kind == "NodeFrame" or kind == "NodeGroupOutput":
            return None
        if node.mute:
            for internal in node.internal_links:
                if internal.to_socket.identifier == socket.identifier:
                    return self.from_input(context, internal.from_socket)
            self.state.report.add("Muted nodes without a way through give nothing", f"{self.owner}/{context.prefix}{node.name}")
            return None
        if kind.endswith("NodeGroup"):
            if node.node_tree is None:
                return None     # a group node without a group
            inner = context.inner(node)
            output = _active_group_output(node.node_tree)
            target = next((s for s in output.inputs if s.identifier == socket.identifier), None) if output else None
            return self.from_input(inner, target) if target is not None else None
        if kind in _NOT_CARRIED:
            self.state.report.add(_NOT_CARRIED[kind], f"{self.owner}/{context.prefix}{node.name}")
            return None
        identifier = _MIX_RGB_SOCKETS.get(socket.identifier, socket.identifier) if kind == "ShaderNodeMixRGB" else socket.identifier
        return ("node", context, node, identifier)

    def name_of(self, context, node):
        key = (context.prefix, node.as_pointer())
        if key not in self.names:
            name = context.prefix + node.name
            while name in self.used_names:
                name += "_"
            self.used_names.add(name)
            self.names[key] = name
        return self.names[key]

    def read(self):
        """(nodes, links): every node an output reaches, in the order Blender holds them."""
        top = _Context(self.tree)
        order = []
        self._collect(top, order)
        reached = set()
        pending = [(c, n) for c, n in order if c is top and n.bl_idname in _OUTPUTS]
        for context, node in pending:
            if node.bl_idname in _NOT_CARRIED:
                self.state.report.add(_NOT_CARRIED[node.bl_idname], f"{self.owner}/{node.name}")
        pending = [(c, n) for c, n in pending if n.bl_idname not in _NOT_CARRIED and not n.mute]
        inputs_of, links = {}, []
        while pending:
            context, node = pending.pop()
            key = (context.prefix, node.as_pointer())
            if key in reached:
                continue
            reached.add(key)
            values = {}
            for socket in node.inputs:
                if not _available(socket):
                    continue
                found = self.from_input(context, socket)
                identifier = _MIX_RGB_SOCKETS.get(socket.identifier, socket.identifier) if node.bl_idname == "ShaderNodeMixRGB" else socket.identifier
                if found is None:
                    continue
                if found[0] == "node":
                    _, source_context, source, output = found
                    links.append([self.name_of(source_context, source), output, self.name_of(context, node), identifier])
                    pending.append((source_context, source))
                else:
                    value = _fit(found[1], socket)
                    if value is not None:
                        values[identifier] = value
            inputs_of[key] = values
        nodes = []
        for context, node in order:
            key = (context.prefix, node.as_pointer())
            if key in reached:
                nodes.append(self._node(context, node, inputs_of[key]))
        if self.groups:
            self.state.count("node groups written as their nodes", self.groups)
        return nodes, links

    def _collect(self, context, order):
        for node in context.tree.nodes:
            kind = node.bl_idname
            if kind in ("NodeFrame", "NodeReroute", "NodeGroupInput", "NodeGroupOutput"):
                continue
            if kind.endswith("NodeGroup"):
                if node.node_tree is not None and not node.mute:
                    self.groups += 1
                    self._collect(context.inner(node), order)
                continue
            order.append((context, node))

    def _node(self, context, node, inputs):
        kind = node.bl_idname
        spec = {"name": self.name_of(context, node), "type": kind, "props": self._props(context, node), "inputs": inputs}
        if kind == "ShaderNodeMixRGB":
            props = spec["props"]
            spec["type"] = "ShaderNodeMix"
            spec["props"] = {"data_type": "RGBA", "blend_type": props.get("blend_type", "MIX"), "clamp_factor": True,
                             "clamp_result": bool(props.get("use_clamp", False))}
        if kind in ("ShaderNodeValue", "ShaderNodeRGB", "ShaderNodeNormal"):
            spec["outputs"] = {node.outputs[0].identifier: socket_value(node.outputs[0])}
        return spec

    def _props(self, context, node):
        props = {}
        where = f"{self.owner}/{context.prefix}{node.name}"
        for prop in node.bl_rna.properties:
            name = prop.identifier
            if name in _base():
                continue
            value = getattr(node, name, None)
            if name == "image":
                if value is not None:
                    image = image_id(self.state, value)
                    if image is not None:
                        props["image"] = image
                continue
            if name == "object" and prop.type == "POINTER":
                if value is not None:
                    item = self.object_id(value)
                    if item is not None:
                        props["object"] = item
                    else:
                        self.state.report.add("Nodes that name an object that is not written lose it", where)
                continue
            if name == "color_ramp" and value is not None:
                props["color_ramp"] = {"interpolation": value.interpolation,
                                       "elements": [[number(e.position), *numbers(e.color)] for e in value.elements]}
                if value.color_mode != "RGB":
                    self.state.report.add("Color Ramps that blend in HSV or HSL are written as blending in RGB", where)
                continue
            if name == "mapping" and value is not None:
                props["mapping"] = {"extend": value.extend,
                                    "clip": numbers((value.clip_min_x, value.clip_min_y, value.clip_max_x, value.clip_max_y)),
                                    "curves": [[[number(p.location[0]), number(p.location[1]), p.handle_type] for p in curve.points]
                                               for curve in value.curves]}
                continue
            if name == "ies" and node.bl_idname == "ShaderNodeTexIES":
                continue    # below, with the mode
            if prop.type == "POINTER":
                if value is not None:
                    self.state.report.add("Node settings that name other data are not written", f"{where} ({name})")
                continue
            if prop.type == "COLLECTION":
                if len(value):
                    self.state.report.add("Node settings that are lists are not written", f"{where} ({name})")
                continue
            if prop.is_readonly:
                continue
            if prop.type == "ENUM":
                if not prop.is_enum_flag:
                    props[name] = value
            elif prop.type in ("BOOLEAN", "INT", "STRING"):
                props[name] = list(value) if getattr(prop, "array_length", 0) else value
            elif prop.type == "FLOAT":
                props[name] = numbers(value) if getattr(prop, "array_length", 0) else number(value)
        if node.bl_idname == "ShaderNodeTexIES":
            self._ies(node, props, where)
        return props

    def _ies(self, node, props, where):
        """An IES texture: a file by its path; a text inside the .blend written out beside the .crs."""
        if node.mode == "EXTERNAL":
            props["filepath"] = self.state.file_path(bpy.path.abspath(node.filepath)) if node.filepath else ""
        elif node.ies is not None:
            absolute, relative = self.state.beside(os.path.splitext(node.ies.name)[0], ".ies")
            with open(absolute, "w", encoding="utf-8", newline="") as handle:
                handle.write(node.ies.as_string())
            props["mode"], props["filepath"] = "EXTERNAL", relative
            self.state.count("IES texts written beside the file")
        else:
            self.state.report.add("IES textures without a file or text give nothing", where, left_out=False)


def graph(state, tree, owner, object_id):
    """(nodes, links) of a node tree."""
    return _Graph(state, tree, owner, object_id).read()


# --- materials ---------------------------------------------------------------------------------------------------
# Properties of a material (and of its Cycles settings) that a `material` item carries in `props`, when they differ
# from Blender's default.
_MATERIAL_PROPS = ("displacement_method", "surface_render_method", "use_backface_culling", "use_backface_culling_shadow",
                   "use_backface_culling_lightprobe_volume", "use_transparency_overlap", "use_raytrace_refraction",
                   "thickness_mode", "volume_intersection_method", "pass_index", "use_transparent_shadow", "max_vertex_displacement",
                   "use_screen_refraction", "refraction_depth", "use_thickness_from_shadow")
_MATERIAL_CYCLES_PROPS = ("emission_sampling", "use_transparent_shadow", "homogeneous_volume", "volume_sampling",
                          "volume_interpolation", "volume_step_rate", "use_bump_map_correction")


def differing(owner, names, prefix=""):
    """{prefix + name: value} of the named properties of `owner` that differ from Blender's default (numbers,
    booleans, choices and strings; arrays as lists). A name `owner` lacks is passed over."""
    found = {}
    if owner is None:
        return found
    for name in names:
        prop = owner.bl_rna.properties.get(name)
        if prop is None or prop.is_readonly or prop.type not in ("BOOLEAN", "INT", "FLOAT", "ENUM", "STRING"):
            continue
        value = getattr(owner, name)
        if prop.type == "ENUM":
            # A choice whose options depend on the machine (a denoiser: no options listed without a context) is always
            # written: its default may not be one of them.
            if not prop.is_enum_flag and (len(prop.enum_items) == 0 or value != prop.default):
                found[prefix + name] = value
        elif getattr(prop, "array_length", 0):
            default = list(prop.default_array)
            value = list(value)
            if any(abs(float(a) - float(b)) > 1e-6 * max(1.0, abs(float(b))) for a, b in zip(value, default)):
                found[prefix + name] = numbers(value) if prop.type == "FLOAT" else value
        elif prop.type == "FLOAT":
            if abs(value - prop.default) > 1e-6 * max(1.0, abs(prop.default)):
                found[prefix + name] = number(value)
        elif value != prop.default:
            found[prefix + name] = value
    return found


def material_id(state, material, object_id):
    """The id of the `material` item of a Blender material, written once; None for an empty slot."""
    if material is None:
        return None
    material = traces.base_material(material.original if material.original is not None else material)
    materials = state.material_ids
    key = material.as_pointer()
    if key in materials:
        return materials[key]
    item_id = state.new_id("material")
    materials[key] = item_id
    if material.node_tree is not None:
        nodes, links = graph(state, material.node_tree, material.name, object_id)
    else:
        # A material without a tree renders its viewport colour as a diffuse surface.
        nodes = [{"name": "Principled BSDF", "type": "ShaderNodeBsdfPrincipled", "props": {},
                  "inputs": {"Base Color": numbers(material.diffuse_color), "Roughness": number(material.roughness),
                             "Metallic": number(material.metallic)}},
                 {"name": "Material Output", "type": "ShaderNodeOutputMaterial", "props": {}, "inputs": {}}]
        links = [["Principled BSDF", "BSDF", "Material Output", "Surface"]]
        state.report.add("Materials without nodes are written as a Principled BSDF of their viewport colour", material.name)
    props = differing(material, _MATERIAL_PROPS)
    props.update(differing(getattr(material, "cycles", None), _MATERIAL_CYCLES_PROPS, "cycles."))
    item ={"kind": "material", "id": item_id, "name": material.name, "nodes": nodes, "links": links}
    if props:
        item["props"] = props
    state.items.append(item)
    state.count("materials")
    return item_id
