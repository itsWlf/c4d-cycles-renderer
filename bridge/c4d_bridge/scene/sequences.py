# SPDX-License-Identifier: GPL-3.0-or-later
"""Image sequences: an `image` item with `sequence` (protocol.md, "Image sequences").

Blender finds the file of a frame by the scene's frame and the settings of the node's image user. The scene has one
frame, which other things may need elsewhere (a linked file, proxies.py): then the nodes' start frames are moved by the
difference, so that each shows the file of the frame its item gives.
"""

import bpy

from . import proxies


def note_image(scene, item, image):
    """Remember what the image of `item` is a sequence of, or that it is none."""
    sequence = item.get("sequence")
    if sequence is None or image is None:
        scene.sequences.pop(item["id"], None)
        return
    scene.sequences[item["id"]] = {"frame": int(item["frame"]), **sequence}
    if image.source != 'SEQUENCE':
        image.source = 'SEQUENCE'


def moved_only(scene, item, image, path):
    """Whether `item` is a sequence Blender holds, at another frame: then the image is left alone, since setting any property of it
    starts a live render over, also for nodes without Auto Refresh."""
    held, sequence = scene.sequences.get(item["id"]), item.get("sequence")
    if image is None or held is None or sequence is None or image.filepath != path or any(held.get(key) != value for key, value in sequence.items()):
        return False
    held["frame"] = int(item["frame"])
    return True


def set_frame(scene, header):
    """Before the items of a request are built: the scene's frame, where a sequence needs one and no linked file asks for its own."""
    for item in header.get("items", ()):
        if item.get("kind") == "image" and "sequence" in item:
            proxies.go_to(item["frame"])
            return


def fill_users(scene, owner, tree, named):
    """The nodes of the new `tree` that show a sequence. named: {node name: image id}."""
    held = {name: image_id for name, image_id in named.items() if image_id in scene.sequences}
    if not held:
        scene.sequence_nodes.pop(owner, None)
        return
    scene.sequence_nodes[owner] = (tree, held)
    for name, image_id in held.items():
        sequence, user = scene.sequences[image_id], tree.nodes[name].image_user
        user.frame_duration = sequence["frames"]
        user.frame_offset = sequence["offset"]
        user.use_cyclic = sequence["cyclic"]
        user.use_auto_refresh = sequence["auto_refresh"]


def after_request(scene):
    """After the items of a request are built: every node's start frame, as the scene's frame turned out."""
    current = bpy.context.scene.frame_current
    for owner, (tree, held) in list(scene.sequence_nodes.items()):
        try:
            nodes = tree.nodes
        except ReferenceError:
            del scene.sequence_nodes[owner]     # the material or world went with its tree
            continue
        for name, image_id in held.items():
            node, sequence = nodes.get(name), scene.sequences.get(image_id)
            if node is None or sequence is None:
                continue
            start = sequence["start"] + current - sequence["frame"]
            # (Only a change is set: setting it starts a live render over.)
            if node.image_user.frame_start != start:
                node.image_user.frame_start = start
        # A final render keeps Cycles' data from frame to frame (Persistent Data): without Auto Refresh it would keep the file of the
        # first one too (measured), which Blender's own render of an animation does not when that setting is off.
        if bpy.app.background:
            tree.update_tag()
