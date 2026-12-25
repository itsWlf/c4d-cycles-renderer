# SPDX-License-Identifier: GPL-3.0-or-later
"""Scene builders: turn the `items` of a `scene` request into Blender data.

Each item kind has one builder function, registered in BUILDERS at the end of this file. The
plugin has already converted everything to Blender's coordinates, units and names, so a
builder only copies values. Item kinds and their fields are defined in protocol/protocol.md.
"""

import bpy

from ..errors import RequestError

# Datablock collections that hold what the plugin sends. Everything in them is removed by
# Scene.clear(), including what Blender's start-up file put there.
_OWNED_COLLECTIONS = ("objects", "meshes", "lights", "cameras", "materials", "images", "worlds", "node_groups", "actions", "volumes", "hair_curves", "pointclouds", "collections",
                      "grease_pencils")


class Scene:
    """Blender data created for the plugin, by the plugin's item ids."""

    def __init__(self):
        self.meshes = {}
        self.objects = {}
        self.materials = {}
        self.images = {}
        self.instancers = {}
        self.volumes = {}
        self.curves = {}
        self.pointclouds = {}
        self.light_links = {}
        self.environments = {}      # `environment` items by id: their lights and node group (environments.py)
        self.material_items = {}    # material items as they were sent, for the copies trace sets make of them (trace_sets.py)
        self.trace = trace_sets.TraceState()
        self.custom_lenses = {}     # camera item id -> (the item, what decided whether its custom (OSL) lens is used), for the cameras that have one (cameras.py)
        self.node_objects = {}      # material or world id -> (its node tree, {node name: item id}): objects nodes name (materials.py)
        self.osl_trees = {}         # material, light or world id -> its node tree, where it was built with a Script node (osl.py)
        self.osl_before = None      # the Open Shading Language setting before the bridge switched it on for them, None while it has not
        self.osl_names = {}         # (material, light or world id, node name) -> what warnings call that Script node
        self.osl_told = ()          # why Open Shading Language was on when the user was last told (osl.tell), and what was said
        self.osl_notice = ""
        self.osl_fresh = True       # the scene is a new one, whose user has not been told
        self.osl_reply = None       # what the last request's reply says of it
        self.sequences = {}         # image item id -> its image sequence and frame (sequences.py)
        self.sequence_nodes = {}    # material, light or world id -> (its node tree, {node name: image id}) where one shows a sequence
        self.proxies = {}           # proxy items by id (proxies.py)
        self.proxy_files = {}       # the .blend files they link
        self.compositor = None      # the compositor tree attached to the scene (compositor.py)
        self.compositor_action = None   # what the last request did to it: "built", "updated", "removed"
        self.lines = {}             # `lines` items by id (lines.py)
        self.line_groups = {}       # their Grease Pencil objects, by camera and crease angle
        self.splats = {}            # `splats` items by id (splats.py)
        self.splat_files = {}       # the point clouds of the files they show, by file and what is taken of it
        self.splat_results = []     # what the last request's `splats` items came to, for the reply
        self.splats_told = set()    # the items already told that this Blender renders no splats
        self.warnings = []

    def clear(self):
        """Remove everything in the file that renders, including Blender's start-up scene."""
        # Linked files first: a library goes with everything linked from it (proxies.py).
        proxies.clear(self)
        # The compositor's tree is a node group like the others below: the scene lets go of it first.
        compositor.before_clear(self)
        for name in _OWNED_COLLECTIONS:
            bpy.data.batch_remove(list(getattr(bpy.data, name)))
        compositor.detach(self, removed=True)
        self.meshes.clear()
        self.objects.clear()
        self.materials.clear()
        self.images.clear()
        self.instancers.clear()
        self.volumes.clear()
        self.curves.clear()
        self.pointclouds.clear()
        self.light_links.clear()
        self.environments.clear()
        self.custom_lenses.clear()
        self.node_objects.clear()
        self.osl_trees.clear()
        self.osl_names.clear()
        self.osl_fresh = True
        self.sequences.clear()
        self.sequence_nodes.clear()
        lines.clear(self)
        splats.clear(self)
        self.material_items.clear()
        trace_sets.clear(self)

    def apply(self, header, blobs):
        """Build every item of one request. Returns (item count, warnings)."""
        self.warnings = []
        self.compositor_action = None
        self.splat_results = []
        if header.get("clear"):
            self.clear()
        self.remove(header.get("remove", ()))
        items = header.get("items", [])
        # The scene's frame, which linked files play by, before anything is keyed around it.
        if not proxies.set_frame(self, header):
            sequences.set_frame(self, header)
        for item in items:
            builder = BUILDERS.get(item.get("kind"))
            if builder is None:
                raise RequestError("bad_request", f"unknown scene item kind {item.get('kind')!r}")
            # Blob indices inside an item count from the item's first blob.
            first = item.get("blobs", 0)
            try:
                builder(self, item, blobs[first:] if first else blobs)
            except KeyError as missing:
                raise RequestError("bad_request",
                                   f"{item.get('kind')} {item.get('id')!r} lacks the field {missing}") from missing
        cameras.after_items(self)
        trace_sets.after_items(self, header)
        lights.apply_links(self)
        lines.after_items(self)
        materials.resolve_objects(self)
        osl.after_request(self)
        sequences.after_request(self)
        proxies.after_items(self, header)
        osl.tell(self, self.warnings)
        return len(items), self.warnings

    def warn(self, message):
        """Report something the user should know without failing the request."""
        self.warnings.append(message)

    def remove(self, item_ids):
        """Remove items by id, whatever their kind. Unknown ids are ignored."""
        # Objects first: removing a mesh that an object still uses would take the object along.
        for item_id in item_ids:
            instancers.remove_instancer(self, item_id)
            lines.remove_lines(self, item_id)
            proxies.remove_proxy(self, item_id)
            compositor.remove_compositor(self, item_id)
            splats.remove_splats(self, item_id)
            environments.remove_environment(self, item_id)
            trace_sets.remove(self, item_id)
            self._remove_object(item_id)
        for item_id in item_ids:
            self.custom_lenses.pop(item_id, None)
            self.node_objects.pop(item_id, None)
            self.osl_trees.pop(item_id, None)
            self.material_items.pop(item_id, None)
            self.sequences.pop(item_id, None)
            self.sequence_nodes.pop(item_id, None)
            for collection, store in ((bpy.data.meshes, self.meshes), (bpy.data.materials, self.materials),
                                      (bpy.data.images, self.images), (bpy.data.volumes, self.volumes),
                                      (bpy.data.hair_curves, self.curves)):
                data = store.pop(item_id, None)
                if data is not None:
                    collection.remove(data)
            # A point cloud is a mesh in Blender 5.0 (pointclouds.py).
            data = self.pointclouds.pop(item_id, None)
            if data is not None:
                pointclouds.remove_data(data)

    def remove_object(self, item_id):
        """Remove the object of an item, with the light or camera data only it uses."""
        self._remove_object(item_id)

    def _remove_object(self, item_id):
        """Remove the object of an item, with the light or camera data only it uses."""
        old = self.objects.pop(item_id, None)
        if old is None:
            return
        data = old.data
        cameras.remove_shear_parent(old)
        bpy.data.objects.remove(old)
        # Lights and cameras belong to their object; meshes are items of their own.
        if isinstance(data, bpy.types.Light):
            bpy.data.lights.remove(data)
        elif isinstance(data, bpy.types.Camera):
            bpy.data.cameras.remove(data)

    def link(self, item_id, data):
        """Create or replace the object that carries `data` and put it in the scene."""
        old = self.objects.get(item_id)
        if old is not None and (old.data == data or trace_sets.stands_for(self, old.data, data)):
            return old
        self._remove_object(item_id)
        obj = bpy.data.objects.new(item_id, data)
        bpy.context.scene.collection.objects.link(obj)
        self.objects[item_id] = obj
        return obj


from . import cameras, compositor, curves, environments, instancers, lights, lines, materials, meshes, objects, osl, pointclouds, proxies, sequences, splats, trace_sets, volumes, world  # noqa: E402

BUILDERS = {
    "mesh": meshes.build_mesh,
    "points": meshes.build_points,
    "object": objects.build_object,
    "empty": objects.build_empty,
    "instancer": instancers.build_instancer,
    "proxy": proxies.build_proxy,
    "volume": volumes.build_volume,
    "curves": curves.build_curves,
    "pointcloud": pointclouds.build_pointcloud,
    "splats": splats.build_splats,
    "camera": cameras.build_camera,
    "light": lights.build_light,
    "environment": environments.build_environment,
    "image": materials.build_image,
    "material": materials.build_material,
    "world": world.build_world,
    "compositor": compositor.build_compositor,
    "lines": lines.build_lines,
    "trace_sets": trace_sets.build,
}
