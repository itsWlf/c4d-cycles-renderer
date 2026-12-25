# SPDX-License-Identifier: GPL-3.0-or-later
"""Final frames of Eevee with `environment` items that light only some objects: one render more for each, added.

Eevee has one world and cannot link it to objects (docs/reference/blender.md, "Linked environments"). Light adds up, so the
frame is rendered in parts: each such environment as the world, alone, with every light and every glowing material off and the
objects it does not light held out (black, but still in the way), and last the scene as it is. Each part is only the light of
its environment, on nothing: the film is transparent. What the parts have in light is added to the scene's own render, in the
passes read from it and, where a compositor's tree or a file of Blender's is made from that render, inside the tree, behind the
Render Layers node: so the effects, the lines and the file are made once, of the sum. Everything that is no light (alpha,
depth, normals, Cryptomatte) is the scene's own render's.

Known faults: objects of different lists are black to each other in reflections; a material that reads its own lighting
(Shader to RGB) gets nothing from these environments, since its light does not add up; a world's fog does not dim them; a volume
that a linked file or an instancer shows is lit by every one of them.
"""

import contextlib

import bpy
import numpy as np

# The passes that are light, by Blender's names: these add up. (The picture's alpha is the scene's own.)
LIGHT_PASSES = ("Combined", "Diffuse Direct", "Diffuse Indirect", "Glossy Direct", "Glossy Indirect", "Transmission Direct",
                "Transmission Indirect", "Volume Direct", "Volume Indirect", "Transparent")
# What makes a material's node glow by itself.
_GLOW = {"ShaderNodeEmission": ("Strength",), "ShaderNodeBsdfPrincipled": ("Emission Strength",),
         "ShaderNodeVolumePrincipled": ("Emission Strength", "Blackbody Intensity"), "ShaderNodeEeveeSpecular": ("Emissive Color",)}


def environments_of(scene):
    """The environments of the bridge's Scene that are rendered apart."""
    return [held for held in scene.environments.values() if held["world"] is not None] if scene is not None else []


def render_light(scene, blender_scene, render, warnings):
    """The light of every environment rendered apart, added: {pass name: array}, r, g and b of the passes `render()` gives that
    are light. `render()` renders Blender's scene as it stands and returns its passes."""
    light = {}
    with _nothing_shines(warnings), _changed(blender_scene.render, film_transparent=True, use_compositing=False), \
            _changed(blender_scene, world=blender_scene.world):
        for held in environments_of(scene):
            blender_scene.world = held["world"]
            with _held_out(scene, held["linking"]):
                images = render()
            for name in LIGHT_PASSES:
                if name in images:
                    part = images[name][:, :, :3]
                    light[name] = light[name] + part if name in light else part.copy()
    return light


def add_to(images, light):
    """The light added to the passes of the scene's own render, in place."""
    for name, part in light.items():
        if name in images:
            image = images[name].copy()
            image[:, :, :3] += part
            images[name] = image


class InTree:
    """The light added inside a compositor's tree while the scene is rendered: every link from a Render Layers node's light goes
    through a node that adds it. `light`: arrays of the picture's full size, rows bottom-up."""

    def __init__(self, tree, light):
        self._made = []         # (tree, node)
        self._links = []        # (tree, from socket, to socket) as they were
        self._pictures = {}
        self._light = light
        self._add(tree, set())

    def _add(self, tree, seen):
        if tree is None or tree.name_full in seen:
            return
        seen.add(tree.name_full)
        for node in list(tree.nodes):
            if getattr(node, "node_tree", None) is not None:
                self._add(node.node_tree, seen)
            if node.bl_idname != "CompositorNodeRLayers":
                continue
            for output in node.outputs:
                name = "Combined" if output.name == "Image" else output.name
                if name not in self._light or not output.is_linked:
                    continue
                targets = [link.to_socket for link in output.links]
                picture = tree.nodes.new("CompositorNodeImage")
                picture.image = self._picture(name)
                add = tree.nodes.new("ShaderNodeMix")
                add.data_type, add.blend_type, add.clamp_result = 'RGBA', 'ADD', False
                sockets = {socket.identifier: socket for socket in add.inputs}
                sockets["Factor_Float"].default_value = 1.0
                self._made += [(tree, picture), (tree, add)]
                self._links += [(tree, output, target) for target in targets]
                result = next(socket for socket in add.outputs if socket.identifier == "Result_Color")
                for target in targets:
                    tree.links.new(result, target)
                tree.links.new(output, sockets["A_Color"])
                tree.links.new(picture.outputs[0], sockets["B_Color"])

    def _picture(self, name):
        if name not in self._pictures:
            part = self._light[name]
            height, width = part.shape[:2]
            image = bpy.data.images.new(f"c4d_bridge_{name}", width, height, alpha=True, float_buffer=True)
            image.colorspace_settings.name = "Non-Color"        # the working space's values, as the render's
            pixels = np.ones((height, width, 4), np.float32)
            pixels[:, :, :3] = part
            image.pixels.foreach_set(pixels.ravel())
            image.update()
            self._pictures[name] = image
        return self._pictures[name]

    def remove(self):
        """The tree as it was."""
        for tree, node in self._made:
            tree.nodes.remove(node)
        for tree, output, target in self._links:
            tree.links.new(output, target)
        for image in self._pictures.values():
            bpy.data.images.remove(image)


@contextlib.contextmanager
def _changed(owner, **values):
    before = {name: getattr(owner, name) for name in values}
    try:
        for name, value in values.items():
            setattr(owner, name, value)
        yield
    finally:
        for name, value in before.items():
            setattr(owner, name, value)


@contextlib.contextmanager
def _held_out(scene, linking):
    """The objects the environment does not light held out of the picture. By a collection of theirs, not by the objects' own
    switch: only that reaches the copies of an instancer and what a linked file shows (measured). A volume minds neither: it is
    in the way with a copy of its material that scatters nothing."""
    listed = set((linking or {}).get("objects", ()))
    include = (linking or {}).get("mode") == "INCLUDE"
    held = [obj for item_id, obj in scene.objects.items() if (item_id in listed) != include] if linking else []
    collection = bpy.data.collections.new("c4d_bridge_held_out")
    slots, black = [], {}
    try:
        for obj in held:
            collection.objects.link(obj)
            for slot in obj.material_slots:
                if slot.material is not None and slot.material.node_tree is not None and _is_volume(slot.material):
                    if slot.material not in black:
                        black[slot.material] = _black_volume(slot.material)
                    material = black[slot.material]
                    slots.append((slot, slot.link, slot.material))
                    slot.link = 'OBJECT'        # the data may be another object's too, which is lit
                    slot.material = material
        bpy.context.scene.collection.children.link(collection)
        bpy.context.view_layer.layer_collection.children[collection.name].holdout = True
        yield
    finally:
        for slot, link, material in slots:
            if link == 'OBJECT':
                slot.material = material
            else:
                slot.material = None
                slot.link = link
        for material in black.values():
            bpy.data.materials.remove(material)
        bpy.data.collections.remove(collection)


def _is_volume(material):
    return any(node.bl_idname == "ShaderNodeOutputMaterial" and node.inputs["Volume"].is_linked for node in material.node_tree.nodes)


def _black_volume(material):
    """A copy of the material whose volume takes light away as before and gives none."""
    black = material.copy()
    tree = black.node_tree
    for node in list(tree.nodes):
        if node.bl_idname == "ShaderNodeVolumePrincipled":
            _set_black(tree, node.inputs["Color"])
        elif node.bl_idname == "ShaderNodeVolumeScatter":
            absorbs = tree.nodes.new("ShaderNodeVolumeAbsorption")
            _set_black(tree, absorbs.inputs["Color"])
            density = node.inputs["Density"]
            if density.is_linked:
                tree.links.new(density.links[0].from_socket, absorbs.inputs["Density"])
            absorbs.inputs["Density"].default_value = density.default_value
            for link in list(node.outputs[0].links):
                tree.links.new(absorbs.outputs[0], link.to_socket)
    return black


def _set_black(tree, socket):
    if socket.is_linked:
        tree.links.remove(socket.links[0])
    socket.default_value = (0.0, 0.0, 0.0, 1.0)


@contextlib.contextmanager
def _nothing_shines(warnings):
    """Every light, every glowing material and every stroke of Line Art black, the files' of linked proxies as well."""
    values, links = [], []

    def put(owner, name, value):
        values.append((owner, name, getattr(owner, name) if not hasattr(getattr(owner, name), "__len__") else tuple(getattr(owner, name))))
        setattr(owner, name, value)

    toon = set()
    try:
        for light in bpy.data.lights:
            put(light, "energy", 0.0)
        trees = [group for group in bpy.data.node_groups if group.bl_idname == "ShaderNodeTree"]
        for material in bpy.data.materials:
            if material.grease_pencil is not None:
                # A stroke lies in front of what is lit: black here, it keeps the light behind it out of the sum.
                put(material.grease_pencil, "color", (0.0, 0.0, 0.0, material.grease_pencil.color[3]))
            elif material.node_tree is not None:
                trees.append(material.node_tree)
                if any(node.bl_idname == "ShaderNodeShaderToRGB" for node in material.node_tree.nodes):
                    toon.add(material.name)
        for tree in trees:
            for node in tree.nodes:
                for name in _GLOW.get(node.bl_idname, ()):
                    socket = node.inputs.get(name)
                    if socket is None:
                        continue
                    if socket.is_linked:
                        links.append((tree, socket.links[0].from_socket, socket))
                        tree.links.remove(socket.links[0])
                    if hasattr(socket.default_value, "__len__"):
                        put(socket, "default_value", (0.0, 0.0, 0.0, 1.0))
                    elif socket.default_value != 0.0:
                        put(socket, "default_value", 0.0)
        if toon:
            warnings.append("Eevee: materials that work with their own lighting (Shader to RGB) are not lit by the environments for some objects: "
                            + ", ".join(sorted(toon)) + ".")
        yield
    finally:
        for owner, name, value in reversed(values):
            setattr(owner, name, value)
        for tree, output, socket in links:
            tree.links.new(output, socket)
