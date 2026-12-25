# SPDX-License-Identifier: GPL-3.0-or-later
"""World builder: the environment the scene sits in, as a node graph."""

import bpy

from .materials import build_nodes

# The world's ray visibility in Cycles that an item may switch off (protocol.md, `world`); the others stay on.
_VISIBILITY = {"diffuse": "diffuse", "glossy": "glossy", "transmission": "transmission", "volume_scatter": "scatter"}


def build_world(scene, item, blobs):
    """A `world` item: the scene's world, its node tree built from the item's nodes and links, and Cycles' ray
    visibility of the world from its `visibility` (every kind on where the item says nothing)."""
    world = bpy.context.scene.world
    if world is None:
        world = bpy.data.worlds.new("World")
        bpy.context.scene.world = world
    if world.node_tree is None:
        world.use_nodes = True
    build_nodes(scene, world.node_tree, item.get("nodes", ()), item.get("links", ()), item.get("id", "world"))
    visibility = item.get("visibility") or {}
    settings = getattr(world, "cycles_visibility", None)
    if settings is not None:
        for key, name in _VISIBILITY.items():
            wanted = bool(visibility.get(key, True))
            if getattr(settings, name) != wanted:
                setattr(settings, name, wanted)
