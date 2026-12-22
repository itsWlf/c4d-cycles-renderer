# SPDX-License-Identifier: GPL-3.0-or-later
"""The `compositor` item: effects on the rendered picture, built as the scene's compositor tree.

The plugin describes the tree as it describes a material: nodes and links in Blender's own names
(protocol/protocol.md, "The compositor"). Three things go beyond a material's graph:

- A node may name a `group`: a node group of Blender's bundled asset library (its compositor
  "essentials", the effects Blender's own Add menu offers), or with `file` one of a .blend file of
  the user's. It is appended when first used and removed again with the tree, together with
  everything it brought along (blend_effects.py). The same goes for a node's `image`.
- An item sent again with the same nodes, properties and links only has its values set. Blender
  then shows the change at the next redraw without starting the render's samples anew (measured,
  docs/reference/blender.md, "The compositor"); another tree is attached only when the structure
  differs.
- `view_layer` names render passes the tree reads (view layer properties such as `use_pass_z`):
  they are switched on before the tree is built (the Render Layers node has an output only for a
  pass that is on) and kept on while the tree is attached, also when a `settings` request switches
  them off (`after_settings`); with the tree they go back to what they were.

- `frame` is the scene's frame for the effects that read it (_follow_frame).

The final driver and the viewport driver read `active()` to know whether a composite exists.
Nothing here knows about Cinema 4D.
"""

import json
import os

import bpy

from ..errors import RequestError
from . import blend_effects, materials, proxies

TREE_NAME = "c4d_compositor"
# Blender's bundled compositor groups, below its data files folder.
ASSET_FILE = os.path.join("assets", "nodes", "compositing_nodes_essentials.blend")


class _State:
    """What the bridge has attached to the scene."""

    def __init__(self, item_id, tree, signature, appended, precision, item=None, passes=None):
        self.item_id = item_id
        self.tree = tree
        self.signature = signature      # the structure the tree was built from
        self.appended = appended        # {what it is: the blend_effects.Appended read for it}: node groups and pictures
        self.precision = precision      # the scene's compositor precision before it was attached
        self.item = item                # the item it was built from (built again when a pass it reads went)
        self.passes = passes or {}      # {view layer property switched on for it: its value before}


def active(scene):
    """True while the scene's picture goes through a compositor tree of this bridge."""
    return getattr(scene, "compositor", None) is not None


def is_alone(scene, header):
    """True when a `scene` request changes the compositor and nothing else: its items are the
    compositor's, what it removes is the attached tree's item, and no render pass is switched
    (`view_layer`, which is the render's to know). Such a request changes the picture, not what is
    rendered."""
    if header.get("clear"):
        return False
    items, removed = header.get("items", ()), header.get("remove", ())
    if not items and not removed:
        return False
    state = getattr(scene, "compositor", None)
    if state is not None and state.passes:
        return False
    if any(item.get("kind") != "compositor" or item.get("view_layer") for item in items):
        return False
    return all(state is not None and item_id == state.item_id for item_id in removed)


def own_data(scene):
    """The session_uid of every datablock that is there for the attached tree alone (groups and pictures
    read from files, with what they use): no engine renders any of it."""
    state = getattr(scene, "compositor", None)
    return set().union(*(entry.uids() for entry in state.appended.values())) if state is not None else set()


def build_compositor(scene, item, blobs):
    """A `compositor` item: the tree built anew, or only its values set when its structure is the
    one already attached."""
    nodes, links = item.get("nodes", ()), item.get("links", ())
    wanted = list(item.get("view_layer", ()))
    signature = _signature(nodes, links, wanted)
    state = getattr(scene, "compositor", None)
    # The passes the tree reads, on before its nodes are made (a pass that is off has no output to link).
    passes = dict(state.passes) if state is not None else {}
    _use_passes(scene, wanted, passes)
    if state is not None and state.signature == signature and _alive(state.tree):
        state.item_id = item["id"]
        state.item = item
        state.passes = passes
        _follow_frame(scene, item, state.tree)
        made = {node.name: node for node in state.tree.nodes}
        for spec in nodes:
            node = made.get(spec["name"])
            if node is not None:
                _set_inputs(scene, node, spec, item["id"])
        scene.compositor_action = "updated"
        return

    held = state.appended if state is not None else {}
    precision = state.precision if state is not None else bpy.context.scene.render.compositor_precision
    tree = bpy.data.node_groups.new(TREE_NAME, "CompositorNodeTree")
    appended = {}
    try:
        _build_tree(scene, tree, item, held, appended)
    except Exception:
        # Not built: what was attached stays as it is.
        bpy.data.node_groups.remove(tree)
        _release(appended, held)
        raise

    blender_scene = bpy.context.scene
    blender_scene.compositing_node_group = tree
    blender_scene.render.use_compositing = True
    # The viewport's compositor calculates with half floats unless told otherwise, the final
    # frame's with whole ones: with FULL the two pictures agree (measured).
    blender_scene.render.compositor_precision = 'FULL'
    if state is not None and _alive(state.tree) and state.tree != tree:
        bpy.data.node_groups.remove(state.tree)
    _release(held, appended)
    scene.compositor = _State(item["id"], tree, signature, appended, precision, item, passes)
    scene.compositor_action = "built"
    _follow_frame(scene, item, tree)


def _follow_frame(scene, item, tree):
    """The scene's frame as the item gives it (`frame`), when something in the tree reads it: a changed frame
    starts a live Cycles render over, so it is left alone for a tree that shows the same on every frame."""
    if item.get("frame") is not None and blend_effects.reads_time(tree):
        proxies.follow_frame(scene, item["frame"])


def _build_tree(scene, tree, item, held, appended):
    """Fill the new `tree` with the item's nodes and links. What it needs from files is taken from
    `held` (what the tree before it had) or read, and entered in `appended`."""
    nodes, links = item.get("nodes", ()), item.get("links", ())
    # The tree's one output is the picture.
    tree.interface.new_socket("Image", in_out="OUTPUT", socket_type="NodeSocketColor")
    made, missing = {}, set()
    for spec in nodes:
        owner = f"{item['id']}/{spec['name']}"
        group = image = None
        try:
            if "file" in spec:
                group = _file_group(scene, spec["file"], held, appended)
            elif "group" in spec:
                group = _bundled_group(spec["group"], held, appended)
        except blend_effects.Lacking as reason:
            scene.warn(f"{reason}; the effect is left out.")
            missing.add(spec["name"])
            continue
        try:
            node = tree.nodes.new("CompositorNodeGroup" if group is not None else spec["type"])
        except RuntimeError:
            scene.warn(f"Blender {bpy.app.version_string} has no compositor node of the type \"{spec.get('type')}\"; "
                       "it is left out.")
            missing.add(spec["name"])
            continue
        node.name = spec["name"]
        made[spec["name"]] = node
        if group is not None:
            node.node_tree = group
            lost = _lost_socket(node, spec, links) if "file" in spec else None
            if lost is not None:
                scene.warn(f"The node group \"{spec['file']['group']}\" of the Blender file {spec['file']['path']} has no "
                           f"socket \"{lost}\" for the picture any more; the effect is left out.")
                tree.nodes.remove(node)
                del made[spec["name"]]
                missing.add(spec["name"])
                continue
        if "image" in spec:
            try:
                image = _image(scene, spec["image"], held, appended)
            except blend_effects.Lacking as reason:
                scene.warn(f"{reason}; the effect that reads it gets nothing.")
            materials._set_property(node, "image", image, owner)
        for name, value in spec.get("props", {}).items():
            materials._set_property(node, name, value, owner)
        _set_inputs(scene, node, spec, item["id"])

    # A node that is left out is passed over: what it would have given is what its first input got.
    passed = {}
    for from_node, from_socket, to_node, _to_socket in links:
        if to_node in missing and to_node not in passed:
            passed[to_node] = (from_node, from_socket)
    for from_node, from_socket, to_node, to_socket in links:
        if to_node in missing:
            continue
        while from_node in missing:
            if from_node not in passed:
                break
            from_node, from_socket = passed[from_node]
        if from_node in missing:
            continue
        try:
            source, target = made[from_node], made[to_node]
        except KeyError as unknown:
            raise RequestError("bad_request", f"{item['id']!r}: a link names the unknown node {unknown}") from unknown
        tree.links.new(materials._find_socket(source.outputs, from_socket, f"{item['id']}/{from_node}"),
                       materials._find_socket(target.inputs, to_socket, f"{item['id']}/{to_node}"))


def _lost_socket(node, spec, links):
    """The first socket of a file's group that a link names and the group lacks: the file may have changed
    since the plugin read it. None when all are there."""
    for from_node, from_socket, to_node, to_socket in links:
        for name, sockets, key in ((from_node, node.outputs, from_socket), (to_node, node.inputs, to_socket)):
            if name == spec["name"]:
                try:
                    materials._find_socket(sockets, key, name)
                except RequestError:
                    return key
    return None


def _view_layer():
    return bpy.context.view_layer or bpy.context.scene.view_layers[0]


def _use_passes(scene, wanted, passes):
    """Switch on the view layer properties in `wanted`; `passes` records each one this switched on
    (with its value before) and loses the ones no longer wanted, which go back to that value."""
    layer = _view_layer()
    for name in list(passes):
        if name not in wanted:
            try:
                setattr(layer, name, passes.pop(name))
            except (AttributeError, TypeError):
                pass
    for name in wanted:
        try:
            current = getattr(layer, name)
        except AttributeError:
            scene.warn(f"Blender {bpy.app.version_string} has no render pass \"{name}\" for the compositor; the effect that reads it gets nothing.")
            continue
        if not current:
            setattr(layer, name, True)
            passes.setdefault(name, False)


def after_settings(scene):
    """A `settings` request has set the view layer's passes: those the tree reads are switched on
    again, and the tree is built anew when one had gone (its links to it went with it). A pass the
    settings switch on themselves is theirs from now on."""
    state = getattr(scene, "compositor", None)
    if state is None or not state.item or not state.item.get("view_layer"):
        return False
    layer = _view_layer()
    gone = False
    for name in state.item["view_layer"]:
        try:
            current = getattr(layer, name)
        except AttributeError:
            continue
        if current and name not in state.passes:
            continue
        if current:
            # On through the settings now: no longer the tree's to switch off.
            state.passes.pop(name, None)
            continue
        gone = True
    if not gone:
        return False
    state.signature = None
    build_compositor(scene, state.item, ())
    return True


def remove_compositor(scene, item_id):
    """Take the compositor away again when `item_id` is its item. Leaves no node group behind."""
    state = getattr(scene, "compositor", None)
    if state is None or state.item_id != item_id:
        return
    detach(scene)


def detach(scene, removed=False):
    """No compositor: the scene's picture is the render again. With `removed` the datablocks are
    gone already (the scene was cleared) and only the scene's settings are put back."""
    state = getattr(scene, "compositor", None)
    scene.compositor = None
    if state is None:
        return
    scene.compositor_action = "removed"
    blender_scene = bpy.context.scene
    blender_scene.compositing_node_group = None
    try:
        blender_scene.render.compositor_precision = state.precision
    except TypeError:
        pass
    _use_passes(scene, (), state.passes)
    if removed:
        return
    if _alive(state.tree):
        bpy.data.node_groups.remove(state.tree)
    state.tree = None
    _release(state.appended)


def after_working_space(scene):
    """The working colour space changed: Blender converts the colours inside a file's node group when it
    reads it, not when the space changes, so the tree is built anew with its groups read again."""
    state = getattr(scene, "compositor", None)
    if state is None or not any(key[0] == "file" for key in state.appended):
        return
    for key, entry in state.appended.items():
        if key[0] == "file":
            entry.reusable = False
    state.signature = None
    build_compositor(scene, state.item, ())


def before_clear(scene):
    """Scene.clear() removes every node group: let go of the tree first, so that the scene never
    points at a removed one. What came with a file's group goes here: Scene.clear() does not know
    every kind of datablock that may be."""
    state = getattr(scene, "compositor", None)
    if state is not None:
        bpy.context.scene.compositing_node_group = None
        if _alive(state.tree):
            bpy.data.node_groups.remove(state.tree)
        state.tree = None
        _release(state.appended)


def _alive(tree):
    """False once a tree was removed behind the bridge's back (a cleared scene)."""
    try:
        return tree is not None and tree.name in bpy.data.node_groups and bpy.data.node_groups[tree.name] == tree
    except ReferenceError:
        return False


def _signature(nodes, links, passes=()):
    """What decides whether a tree can be kept: its nodes with their types, groups, files, pictures
    and properties, its links and the passes it reads. The values of its inputs do not count."""
    return json.dumps([[[spec.get("name"), spec.get("type"), spec.get("group"), spec.get("file"), spec.get("image"),
                         spec.get("props", {})] for spec in nodes],
                       [list(link) for link in links], sorted(passes)], sort_keys=True)


def _set_inputs(scene, node, spec, item_id):
    """The values of a node's unlinked inputs. A value Blender does not take (a menu option this
    version lacks) is named and Blender's own stays."""
    owner = f"{item_id}/{spec['name']}"
    effect = spec["file"]["group"] if "file" in spec else spec.get("group") or spec.get("type")
    for key, value in spec.get("inputs", {}).items():
        try:
            socket = materials._find_socket(node.inputs, key, owner)
            materials._set_default(socket, value)
        except RequestError as error:
            scene.warn(f"The compositor effect \"{effect}\" does not take {value!r} for \"{key}\" "
                       f"in Blender {bpy.app.version_string}; Blender's own value is used. ({error})")


def _take(key, held, appended, read):
    """The datablock of `key`: the one the tree has already, else the tree's before it, else read now
    (`read` returns an Appended or raises Lacking)."""
    entry = appended.get(key) or held.get(key)
    data = entry.find() if entry is not None and (entry.reusable or key in appended) else None
    if data is None:
        entry = read()
        data = entry.find()
    appended[key] = entry
    return data


def _bundled_group(name, held, appended):
    """The node group of that name from Blender's own asset file."""
    path = os.path.join(bpy.utils.system_resource('DATAFILES'), ASSET_FILE)

    def read():
        try:
            return blend_effects.append_group(path, name, assets_only=True)
        except blend_effects.Lacking as reason:
            raise blend_effects.Lacking(f"Blender {bpy.app.version_string} has no compositor effect named \"{name}\"") from reason

    return _take(("bundled", name), held, appended, read)


def _file_group(scene, spec, held, appended):
    """The node group `spec` names ({"path", "stamp", "group"}) from a .blend file of the user's. The
    stamp is part of what it is: a file that changed on disk is read again."""
    path, name = spec["path"], spec["group"]

    def read():
        entry = blend_effects.append_group(path, name)
        for lacking in blend_effects.passes_off(entry.passes):
            scene.warn(f"The node group \"{name}\" of the Blender file {path} reads the render pass \"{lacking}\", "
                       "which is not rendered; it gets nothing there.")
        return entry

    return _take(("file", blend_effects.file_key(path), spec.get("stamp"), name), held, appended, read)


def _image(scene, spec, held, appended):
    """The picture of a node's `image` ({"path", "stamp", "colorspace"}): the tree's own, not an `image` item."""
    path, colorspace = spec["path"], spec.get("colorspace")
    return _take(("image", blend_effects.file_key(path), spec.get("stamp"), colorspace), held, appended,
                 lambda: blend_effects.load_image(path, colorspace, scene.warn))


def _release(appended, kept=None):
    """Remove what was appended, but for the entries `kept` holds too."""
    staying = set((kept or {}).values())
    for entry in appended.values():
        if entry not in staying:
            entry.release()
