# SPDX-License-Identifier: GPL-3.0-or-later
"""Compositor effects from .blend files: what a file offers (`blend_effects`), and one of its node
groups taken into this Blender for the compositor's tree (compositor.py).

A group is appended (`link=False`, `recursive=True`: what it uses from other files becomes local as
well), so nothing of it hangs on the file or on a `proxy` item that shows the same file. Appending
brings more than was asked for (measured in 5.3.1, docs/reference/blender.md, "The compositor"):

- the groups, pictures and animation the group uses, which stay as long as it does;
- a `Library` entry for the file, though nothing is linked from it any more: removed at once;
- for a group with a Render Layers node, the whole scene that node names, with its objects, world and
  materials. The node is pointed at the scene that renders, and the rest is removed at once.

An Appended remembers what stayed and release() removes all of it. Datablocks are remembered by their
session_uid, which an undo in the material editor does not change, never by name: two files may
each have a group of the same name.
"""

import math
import os

import bpy

from ..errors import RequestError

# The outputs of a Render Layers node that are there without a render pass switched on.
_ALWAYS_THERE = {"Image", "Alpha"}
# The nodes that give the scene's time, or a value by it.
_TIME_NODES = {"CompositorNodeSceneTime", "CompositorNodeTime", "GeometryNodeInputSceneTime"}
# The types of sockets a layer can show as a setting; a vector only with 2 or 3 numbers.
_SETTINGS = {'VALUE', 'INT', 'BOOLEAN', 'RGBA', 'MENU', 'VECTOR'}


class Lacking(Exception):
    """What was asked for is not there; the text is a sentence for the user, without its full stop."""


class Appended:
    """Datablocks taken into this Blender for the compositor's tree: the one asked for, and what it uses."""

    def __init__(self, main, others=(), passes=()):
        self._main = _key(main)
        self._data = [self._main, *(_key(data) for data in others)]
        self.passes = list(passes)      # render passes its Render Layers nodes read, but for picture and alpha
        # False: another tree takes it anew (a pass that was off has lost its links in the group;
        # colours are converted to the working space only when they are read from the file).
        self.reusable = not self.passes

    def find(self):
        """The datablock asked for, or None once it was removed behind the bridge's back."""
        found = _find([self._main])
        return found[0] if found else None

    def uids(self):
        """The session_uid of everything that came for it."""
        return {uid for _id_type, uid in self._data}

    def release(self):
        """Remove everything that came for it and is still there."""
        bpy.data.batch_remove(_find(self._data))
        self._data = []


def file_key(path):
    """One spelling per file."""
    return os.path.normcase(os.path.abspath(path))


# --- Blender's data, by identity ------------------------------------------------------------------

def _collections():
    """The names of bpy.data's lists of datablocks (`all_ids`, new in 5.3, repeats the others)."""
    return [prop.identifier for prop in bpy.data.bl_rna.properties if prop.type == 'COLLECTION' and prop.identifier != "all_ids"]


def _everything():
    return {data.session_uid for name in _collections() for data in getattr(bpy.data, name)}


def _new_since(before):
    return [data for name in _collections() for data in getattr(bpy.data, name) if data.session_uid not in before]


def _key(data):
    return data.id_type, data.session_uid


def _find(keys):
    """The datablocks of these keys that still exist, in the keys' order."""
    types = {id_type for id_type, _uid in keys}
    there = {}
    for name in _collections():
        for data in getattr(bpy.data, name):
            if data.id_type not in types:
                break       # a list holds one type
            there[_key(data)] = data
    return [there[key] for key in keys if key in there]


def _used_by(group, came):
    """Those of `came` that `group` uses, directly or through one another."""
    users = bpy.data.user_map(subset=came)
    used = {group}
    grew = True
    while grew:
        more = {data for data in came if data not in used and not used.isdisjoint(users.get(data, ()))}
        used |= more
        grew = bool(more)
    # A library stays as long as something kept is linked from it.
    used |= {data.library for data in used if data.library is not None} & set(came)
    used.discard(group)
    return used


# --- taking a group -------------------------------------------------------------------------------

def append_group(path, name, assets_only=False):
    """The compositor node group `name` of the file, as an Appended. Raises Lacking when it cannot be
    had; nothing is left behind then."""
    if not os.path.isfile(path):
        raise Lacking(f"The Blender file {path} was not found")
    before = _everything()
    kept = ()
    try:
        try:
            with bpy.data.libraries.load(path, link=False, recursive=True, assets_only=assets_only) as (source, target):
                if name in source.node_groups:
                    target.node_groups = [name]
        except (OSError, RuntimeError) as error:
            raise Lacking(f"Blender {bpy.app.version_string} could not read {path} ({str(error).strip()})") from error
        group = target.node_groups[0] if target.node_groups else None
        if group is None:
            raise Lacking(f"The Blender file {path} has no node group named \"{name}\"")
        if group.bl_idname != "CompositorNodeTree":
            raise Lacking(f"The node group \"{name}\" of the Blender file {path} is not one of the compositor's")
        came = _new_since(before)
        passes = set()
        for tree in came:
            if isinstance(tree, bpy.types.NodeTree) and tree.bl_idname == "CompositorNodeTree":
                passes |= _use_this_scene(tree)
        others = _used_by(group, came)
        for data in (group, *others):
            # An asset keeps itself alive (a fake user); here it lives only as long as the tree does.
            if data.asset_data is not None:
                data.asset_clear()
            data.use_fake_user = False
        appended = Appended(group, others, sorted(passes))
        kept = {group, *others}
        return appended
    finally:
        bpy.data.batch_remove([data for data in _new_since(before) if data not in kept])


def _use_this_scene(tree):
    """Point the nodes of `tree` that read a scene's render at the scene that renders. Returns the
    names of the render passes they read."""
    passes = set()
    for node in tree.nodes:
        if not hasattr(node, "scene"):
            continue
        if node.bl_idname == "CompositorNodeRLayers":
            passes |= {socket.name for socket in node.outputs if socket.is_linked} - _ALWAYS_THERE
        node.scene = bpy.context.scene
        if node.bl_idname == "CompositorNodeRLayers":
            node.layer = (bpy.context.view_layer or bpy.context.scene.view_layers[0]).name
    return passes


def passes_off(passes):
    """Those of the render passes `passes` that the scene's render does not give."""
    if not passes:
        return []
    tree = bpy.data.node_groups.new("c4d_passes", "CompositorNodeTree")
    try:
        node = tree.nodes.new("CompositorNodeRLayers")
        node.scene = bpy.context.scene
        there = {socket.name for socket in node.outputs if socket.enabled}
    finally:
        bpy.data.node_groups.remove(tree)
    return [name for name in passes if name not in there]


def load_image(path, colorspace, warn):
    """A picture a node of the tree reads, as an Appended. Raises Lacking when there is none."""
    if not os.path.isfile(path):
        raise Lacking(f"The picture {path} was not found")
    try:
        image = bpy.data.images.load(path, check_existing=False)
    except RuntimeError as error:
        raise Lacking(f"Blender could not read the picture {path} ({str(error).strip()})") from error
    if colorspace:
        try:
            image.colorspace_settings.name = colorspace
        except TypeError:
            warn(f"Blender has no colour space named {colorspace!r}; {os.path.basename(path)} keeps {image.colorspace_settings.name!r}.")
    if not image.size[0]:
        bpy.data.images.remove(image)
        raise Lacking(f"Blender could not read the picture {path}")
    return Appended(image)


# --- what a file offers ---------------------------------------------------------------------------

def info(header):
    """The `blend_effects` operation: the compositor node groups of a .blend file with their inputs. The
    file is linked for the question; afterwards Blender's data is what it was."""
    path = header["path"]
    if not os.path.isfile(path):
        raise RequestError("bad_request", f"The Blender file {path} was not found.")
    before = _everything()
    try:
        try:
            with bpy.data.libraries.load(path, link=True) as (source, target):
                target.node_groups = list(source.node_groups)
        except (OSError, RuntimeError) as error:
            raise RequestError("bad_request", f"Blender {bpy.app.version_string} could not read {path}: {str(error).strip()}") from error
        tree = bpy.data.node_groups.new("c4d_blend_effects", "CompositorNodeTree")
        groups = [group for group in target.node_groups if group is not None and group.bl_idname == "CompositorNodeTree"]
        return {"groups": [_describe(group, tree) for group in sorted(groups, key=lambda group: group.name)]}, ()
    finally:
        # Only what came with the question: a proxy may show the same file.
        bpy.data.batch_remove(_new_since(before))


def _describe(group, tree):
    """One group as `blend_effects` answers it, seen through a group node in `tree`."""
    node = tree.nodes.new("CompositorNodeGroup")
    node.node_tree = group
    declared = {item.identifier: item for item in group.interface.items_tree if item.item_type == 'SOCKET'}
    image_in = next((socket.identifier for socket in node.inputs if socket.type == 'RGBA'), None)
    image_out = next((socket.identifier for socket in node.outputs if socket.type == 'RGBA'), None)
    inputs, left_out = [], []
    for socket in node.inputs:
        if socket.identifier == image_in or socket.bl_idname == "NodeSocketVirtual":
            continue
        record = _describe_input(socket, declared.get(socket.identifier))
        if record is None:
            left_out.append(socket.name)
        else:
            inputs.append(record)
    tree.nodes.remove(node)
    reason = ""
    if image_in is None:
        reason = "has no Image input: put the effect into a group with one"
    elif image_out is None:
        reason = "has no Image output"
    asset = group.asset_data
    return {"name": group.name, "description": (asset.description if asset is not None else "") or getattr(group, "description", ""),
            "usable": not reason, "reason": reason, "image_in": image_in, "image_out": image_out,
            "render_layers": _reads_render(group, set()), "left_out": left_out, "inputs": inputs}


def _describe_input(socket, item):
    """An input as a setting, or None when a layer cannot show it: a further picture to wire (its value
    is hidden), or a kind that has no setting."""
    if socket.type not in _SETTINGS or socket.hide_value or item is None:
        return None
    default = socket.default_value
    options = []
    if socket.type == 'MENU':
        options = _menu_options(socket)
        if not options:
            return None     # a menu nothing inside the group gives options to
        socket.default_value = default
    elif socket.type in ('VECTOR', 'RGBA'):
        default = [_number(value) for value in default]
        if socket.type == 'VECTOR' and len(default) not in (2, 3):
            return None
    elif socket.type == 'VALUE':
        default = _number(default)
    return {"identifier": socket.identifier, "name": socket.name, "kind": socket.bl_idname,
            "panel": item.parent.name if item.parent is not None else "", "default": default,
            "min": _number(getattr(item, "min_value", None)), "max": _number(getattr(item, "max_value", None)),
            "subtype": getattr(item, "subtype", "NONE"), "description": item.description, "options": options}


def _number(value):
    """A number JSON can carry: None for infinity and for what is no number."""
    return value if value is None or math.isfinite(value) else None


def _menu_options(socket):
    """The options of a menu socket. Blender tells them only in the error it raises for an option that
    does not exist."""
    try:
        socket.default_value = "\x00no such option"
    except TypeError as error:
        _before, found, options = str(error).rpartition(" not found in (")
        if found:
            import ast
            try:
                options = ast.literal_eval("(" + options)       # written as a tuple of Python strings
            except (ValueError, SyntaxError):
                return []
            return [options] if isinstance(options, str) else list(options)
    return []


def reads_time(tree, seen=None):
    """Whether the tree, or a group it uses, shows another picture on another frame: a node that gives the
    time, an animated or driven value, a film or a sequence of pictures."""
    seen = set() if seen is None else seen
    seen.add(tree)
    animation = tree.animation_data
    if animation is not None and (animation.action is not None or len(animation.drivers)):
        return True
    for node in tree.nodes:
        if node.bl_idname in _TIME_NODES:
            return True
        image = getattr(node, "image", None)
        if image is not None and image.source in {'MOVIE', 'SEQUENCE'}:
            return True
        inner = getattr(node, "node_tree", None)
        if inner is not None and inner not in seen and reads_time(inner, seen):
            return True
    return False


def _reads_render(group, seen):
    """Whether a Render Layers node is in the group or in a group it uses."""
    seen.add(group)
    for node in group.nodes:
        if node.bl_idname == "CompositorNodeRLayers":
            return True
        inner = getattr(node, "node_tree", None)
        if inner is not None and inner not in seen and _reads_render(inner, seen):
            return True
    return False
