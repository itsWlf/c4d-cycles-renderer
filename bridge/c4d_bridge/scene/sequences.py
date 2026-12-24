# SPDX-License-Identifier: GPL-3.0-or-later
"""Pictures that are more than one file or frame: an `image` item with `source` (protocol.md, "Image sequences, movies and UDIM tiles").

Blender finds the file of a frame by the scene's frame and the settings of the node's image user. The scene has one
frame, which other things may need elsewhere (a linked file, proxies.py): then the nodes' start frames are moved by the
difference, so that each shows the file of the frame its item gives.
"""

import os

import bpy

from ..errors import RequestError
from . import proxies


def note_image(scene, item, image):
    """Remember what the image of `item` is a sequence of, or that it is none."""
    sequence, source = item.get("sequence"), item.get("source")
    if image is not None and source is not None and image.source != source:
        # (For tiles Blender finds the other files itself and puts its token into the path.)
        image.source = source
    if sequence is None or image is None:
        scene.sequences.pop(item["id"], None)
        return
    scene.sequences[item["id"]] = {"frame": int(item["frame"]), **sequence}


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
    for name in named.keys() - held.keys():
        node = tree.nodes[name]
        if node.image is not None and node.image.source == 'MOVIE':
            node.image_user.frame_duration = 1      # a movie sent as a single picture: its first one, whatever the scene's frame
    if not held:
        scene.sequence_nodes.pop(owner, None)
        return
    scene.sequence_nodes[owner] = (tree, held)      # after_request sets them


def after_request(scene):
    """After the items of a request are built: every node's settings, the start as the scene's frame turned out. (The other settings
    can change without the material too: a picture the plugin works out frame by frame is a sequence of one file with another offset.)"""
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
            for setting, value in (("frame_duration", sequence["frames"]), ("frame_start", sequence["start"] + current - sequence["frame"]),
                                   ("frame_offset", sequence["offset"]), ("use_cyclic", sequence["cyclic"]), ("use_auto_refresh", sequence["auto_refresh"])):
                # (Only a change is set: setting one starts a live render over.)
                if getattr(node.image_user, setting) != value:
                    setattr(node.image_user, setting, value)
        # A final render keeps Cycles' data from frame to frame (Persistent Data): without Auto Refresh it would keep the file of the
        # first one too (measured), which Blender's own render of an animation does not when that setting is off.
        if bpy.app.background:
            tree.update_tag()


def movie_info(header):
    """The `movie_info` request: how many pictures a movie has, and their size."""
    path = header["path"]
    if not os.path.isfile(path):
        raise RequestError("bad_request", f"The movie {path} was not found.")
    try:
        image = bpy.data.images.load(path, check_existing=False)
    except RuntimeError as error:
        raise RequestError("bad_request", f"Blender could not read {path}: {error}") from error
    try:
        width, height = image.size
        if image.source != 'MOVIE' or not width or not height:
            raise RequestError("bad_request", f"Blender cannot read {path} as a movie.")
        return {"frames": image.frame_duration, "width": width, "height": height}
    finally:
        bpy.data.images.remove(image)
