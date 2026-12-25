# SPDX-License-Identifier: GPL-3.0-or-later
"""The walk over the evaluated scene: which objects are written, in which order, below which parent,
and what Blender's instances become.

- **What is written** is what renders: the objects Blender's depsgraph evaluates (modifiers and geometry
  nodes as the viewport has them: Blender's Python offers no evaluation for the render), whose render
  switch is on and that lie in a collection the view layer renders. An object the viewport does not
  evaluate (hidden in the viewport) is not there to be read, and the report says so.
- **The hierarchy**: every object item carries `parent`, the id of the item it hangs below: its parent
  object when that is written, else the collection it is in. Collections are `empty` items (with
  `collection: true`), below the collection that holds them, written first; only collections that hold
  something written are. Matrices stay world matrices.
- **Instances** (geometry nodes, collection instances, particles) become one `instancer` per object that
  makes them and per mesh and materials they show, below that object: many copies are one item. Instanced
  lights become lights of their own, instanced point clouds and hair the items of their own kind.
"""

import bpy
import numpy as np

from . import geometry, objects, traces
from .graphs import graph, material_id
from .values import matrix, number

# Object types written as an `empty` (they render nothing, but hold children).
_EMPTY_TYPES = {"EMPTY", "ARMATURE", "LATTICE", "SPEAKER", "LIGHT_PROBE", "GREASEPENCIL", "GPENCIL"}
# Object types whose evaluated geometry is a mesh.
_MESH_TYPES = {"MESH", "CURVE", "SURFACE", "META", "FONT"}


class Walker:
    def __init__(self, state, scene, view_layer, depsgraph, selection_only):
        self.state, self.scene, self.view_layer, self.depsgraph = state, scene, view_layer, depsgraph
        self.selection_only = selection_only
        self.object_ids = {}        # original object pointer -> item id
        self.collection_ids = {}    # collection pointer -> item id
        self.meshes = {}            # evaluated data pointer + materials -> (mesh id, material ids)
        self.rendered = {}          # collection pointer -> (holdout, indirect only), collections the view layer renders

    # --- ids ---------------------------------------------------------------------------------------------------
    def object_id(self, obj):
        """The item id of a written object (or of the object an evaluated one stands for), else None."""
        original = obj.original if obj.original is not None else obj
        return self.object_ids.get(original.as_pointer())

    # --- the walk ------------------------------------------------------------------------------------------------
    def run(self):
        self._rendered_collections(self.view_layer.layer_collection, False, False)
        chosen = self._choose()
        for obj, _show in chosen:
            prefix = {"LIGHT": "light", "CAMERA": "camera", "VOLUME": "volume", "CURVES": "curves", "POINTCLOUD": "points"}.get(obj.type, "object")
            self.object_ids[obj.original.as_pointer()] = self.state.new_id(prefix)
        self._write_collections(chosen)
        for obj, show in chosen:
            self._write_object(obj, show)
        self._write_instances()
        self._write_world()
        sets = traces.item(self.scene, self.object_id)
        if sets is not None:
            self.state.items.append(sets)
            self.state.count("trace sets", len(sets["sets"]))
        self._notes(chosen)

    def _rendered_collections(self, layer, holdout, indirect):
        """Collections the view layer renders, with their holdout and indirect-only switches (inherited)."""
        if layer.exclude or layer.collection.hide_render:
            return
        holdout = holdout or layer.holdout
        indirect = indirect or layer.indirect_only
        self.rendered[layer.collection.as_pointer()] = (holdout, indirect)
        for child in layer.children:
            self._rendered_collections(child, holdout, indirect)

    def _renders(self, original):
        """(renders, holdout, indirect only) of an original object by its switches and its collections."""
        if original.hide_render:
            return False, False, False
        found = [self.rendered[c.as_pointer()] for c in original.users_collection if c.as_pointer() in self.rendered]
        if not found:
            return False, False, False
        return True, all(h for h, _ in found), all(i for _, i in found)

    def _choose(self):
        """The evaluated objects to write, parents before children: [(object, shows itself)]."""
        chosen, seen = [], set()
        for instance in self.depsgraph.object_instances:
            if instance.is_instance:
                continue
            obj = instance.object
            original = obj.original
            seen.add(original.as_pointer())
            if not self._renders(original)[0] or traces.is_further_lamp(original):
                continue
            if self.selection_only and not original.select_get(view_layer=self.view_layer):
                continue
            chosen.append((obj, instance.show_self))
        # Objects that render but that the viewport did not evaluate (hidden in the viewport): not there to be read.
        for original in self.scene.objects:
            if original.as_pointer() in seen or not self._renders(original)[0]:
                continue
            if self.selection_only and not original.select_get(view_layer=self.view_layer):
                continue
            self.state.report.add("Objects hidden in the viewport are not written (Blender evaluates for export what the viewport shows)",
                                  original.name)

        def depth(original):
            d = 0
            while original.parent is not None:
                original, d = original.parent, d + 1
            return d
        chosen.sort(key=lambda entry: depth(entry[0].original))
        return chosen

    def _parent(self, original):
        """The item an object hangs below: its parent object when written, else its first written collection."""
        if original.parent is not None:
            parent = self.object_ids.get(original.parent.as_pointer())
            if parent is not None:
                return parent
        for collection in original.users_collection:
            found = self.collection_ids.get(collection.as_pointer())
            if found is not None:
                return found
        return None

    def _write_collections(self, chosen):
        """`empty` items for the collections that hold something written and the collections above them. A
        collection that is in two others hangs below the first met, in the order of the view layer's tree."""
        parent_of = {}      # collection pointer -> the collection above it (None: the scene's own)

        def note(collection, above):
            for child in collection.children:
                key = child.as_pointer()
                if key in self.rendered and key not in parent_of:
                    parent_of[key] = above
                    note(child, child)
        note(self.scene.collection, None)
        needed = set()
        for obj, _show in chosen:
            for collection in obj.original.users_collection:
                key = collection.as_pointer()
                while key in parent_of and key not in needed:
                    needed.add(key)
                    above = parent_of[key]
                    key = above.as_pointer() if above is not None else None

        def write(collection, above_id):
            for child in collection.children:
                key = child.as_pointer()
                if key not in needed or key in self.collection_ids:
                    continue
                item = {"kind": "empty", "id": self.state.new_id("collection"), "name": child.name, "collection": True,
                        "matrix": matrix(_IDENTITY)}
                if above_id is not None:
                    item["parent"] = above_id
                self.collection_ids[key] = item["id"]
                self.state.items.append(item)
                self.state.count("collections")
                if child.library is not None:
                    self.state.report.add("Linked collections are written as if they were this file's own", child.name, left_out=False)
                write(child, item["id"])
        write(self.scene.collection, None)

    def _base(self, kind, obj, item_id):
        original = obj.original
        item = {"kind": kind, "id": item_id, "name": original.name, "matrix": matrix(obj.matrix_world)}
        parent = self._parent(original)
        if parent is not None:
            item["parent"] = parent
        return item

    def _material_ids(self, materials):
        return [material_id(self.state, material, self.object_id) for material in materials]

    def _write_object(self, obj, show):
        original = obj.original
        item_id = self.object_ids[original.as_pointer()]
        kind = obj.type
        renders, holdout, indirect = self._renders(original)
        if kind in _MESH_TYPES and show:
            mesh_id, materials = self._mesh(obj)
            if mesh_id is not None:
                item = self._base("object", obj, item_id)
                item["mesh"] = mesh_id
                item["materials"] = self._material_ids(materials)
                self._extras(item, obj, holdout, indirect)
                self.state.items.append(item)
                self.state.count("objects")
                self._modifier_notes(original)
                return
        elif kind == "LIGHT":
            item = self._base("light", obj, item_id)
            objects.light_fields(self.state, obj, item, self.object_id)
            self.state.items.append(item)
            return
        elif kind == "CAMERA":
            item = self._base("camera", obj, item_id)
            objects.camera_fields(self.state, self.scene, obj, item)
            self.state.items.append(item)
            return
        elif kind == "VOLUME" and show:
            item = self._base("volume", obj, item_id)
            if objects.volume_fields(self.state, obj, item):
                item["materials"] = self._material_ids(slot.material for slot in obj.material_slots)
                self.state.items.append(item)
                return
        elif kind == "CURVES" and show:
            item = self._base("curves", obj, item_id)
            if geometry.write_curves(self.state, obj, item):
                item["materials"] = self._material_ids(slot.material for slot in obj.material_slots)
                self.state.items.append(item)
                return
        elif kind == "POINTCLOUD" and show:
            item = self._base("pointcloud", obj, item_id)
            if geometry.write_pointcloud(self.state, obj, item):
                item["materials"] = self._material_ids(slot.material for slot in obj.material_slots)
                self.state.items.append(item)
                return
        elif kind in ("GREASEPENCIL", "GPENCIL"):
            self.state.report.add("Grease Pencil objects are not written (an empty holds their place)", original.name)
        elif kind == "LIGHT_PROBE":
            self.state.report.add("Light probes are not written (an empty holds their place)", original.name)
        elif kind not in _EMPTY_TYPES and kind not in _MESH_TYPES and kind not in ("VOLUME", "CURVES", "POINTCLOUD"):
            self.state.report.add("Objects of a type the items do not know are written as empties", f"{original.name} ({kind.lower()})")
        # Everything else holds its place in the hierarchy as an empty: an object without faces, an empty, an armature.
        self.state.items.append(self._base("empty", obj, item_id))
        self.state.count("empties")

    def _extras(self, item, obj, holdout=False, indirect=False):
        """The visibility and the custom properties of an object item."""
        seen = objects.visibility(obj.original, holdout, indirect)
        if seen:
            item["visibility"] = seen
        found = objects.properties(self.state, obj.original)
        if found:
            item["properties"] = found

    def _mesh(self, obj):
        """The mesh item of an evaluated object, written once per evaluated mesh: (id, materials). Objects that show
        one mesh (linked duplicates, copies of a collection instance, a geometry instanced many times) share its item:
        an evaluated mesh object's data is its mesh as evaluated. A curve or text object's data is its curve, which
        objects with different modifiers can share, so those count per object too."""
        key = (obj.data.as_pointer() if obj.data is not None else 0, 0 if obj.type == "MESH" else obj.original.as_pointer())
        if key not in self.meshes:
            self.meshes[key] = geometry.write_mesh(self.state, obj, obj.original.name)
        mesh_id, materials = self.meshes[key]
        # Each object's own slots (a slot linked to the object differs between objects that share a mesh).
        own = [slot.material for slot in obj.material_slots]
        return mesh_id, own + list(materials[len(own):])

    # --- instances -----------------------------------------------------------------------------------------------
    def _write_instances(self):
        groups = {}     # (holder, mesh id, materials) -> [instanced object's name, matrices]
        for instance in self.depsgraph.object_instances:
            if not instance.is_instance:
                continue
            holder = instance.parent
            if holder is None or self.object_id(holder) is None:
                continue
            obj = instance.object
            holder_id = self.object_id(holder)
            world = matrix(instance.matrix_world)
            name = obj.original.name if obj.original is not None else obj.name
            if obj.type in _MESH_TYPES:
                mesh_id, materials = self._mesh(obj)
                if mesh_id is None:
                    continue
                material_ids = tuple(self._material_ids(materials))
                key = (holder_id, mesh_id, material_ids)
                if key not in groups:
                    groups[key] = [name, []]
                groups[key][1].append(world)
            elif obj.type == "LIGHT":
                item = {"kind": "light", "id": self.state.new_id("light"), "name": name, "matrix": world, "parent": holder_id}
                objects.light_fields(self.state, obj, item, self.object_id)
                self.state.items.append(item)
                self.state.count("instanced lights written as lights")
            elif obj.type in ("POINTCLOUD", "CURVES"):
                kind = "pointcloud" if obj.type == "POINTCLOUD" else "curves"
                item = {"kind": kind, "id": self.state.new_id("points" if kind == "pointcloud" else "curves"), "name": name,
                        "matrix": world, "parent": holder_id}
                write = geometry.write_pointcloud if kind == "pointcloud" else geometry.write_curves
                if write(self.state, obj, item):
                    item["materials"] = self._material_ids(slot.material for slot in obj.material_slots)
                    self.state.items.append(item)
            elif obj.type == "VOLUME":
                self.state.report.add("Instanced volumes and volumes made by geometry nodes are not written", name)
            elif obj.type in ("CAMERA",):
                self.state.report.add("Instanced cameras are not written", name)
        for (holder_id, mesh_id, material_ids), (name, matrices) in groups.items():
            base = self.state.first_blob()
            item = {"kind": "instancer", "id": self.state.new_id("instancer"), "name": name, "parent": holder_id, "blobs": base,
                    "mesh": mesh_id, "materials": list(material_ids),
                    "matrices": self.state.blob(np.array(matrices, dtype=np.float32), base, np.float32)}
            self.state.items.append(item)
            self.state.count("instancers")
            self.state.count("instances", len(matrices))

    # --- the world ----------------------------------------------------------------------------------------------------
    def _write_world(self):
        world = self.scene.world
        if world is None:
            return
        item = {"kind": "world", "id": "world", "name": world.name}
        if world.node_tree is not None:
            item["nodes"], item["links"] = graph(self.state, world.node_tree, world.name, self.object_id)
        else:
            item["nodes"] = [{"name": "Background", "type": "ShaderNodeBackground", "props": {},
                              "inputs": {"Color": [number(c) for c in world.color] + [1.0], "Strength": 1.0}},
                             {"name": "World Output", "type": "ShaderNodeOutputWorld", "props": {}, "inputs": {}}]
            item["links"] = [["Background", "Background", "World Output", "Surface"]]
        seen = getattr(world, "cycles_visibility", None)
        if seen is not None:
            off = {key: False for key, name in (("diffuse", "diffuse"), ("glossy", "glossy"), ("transmission", "transmission"), ("volume_scatter", "scatter"))
                   if not getattr(seen, name)}
            if off:
                item["visibility"] = off
            if not seen.camera:
                self.state.report.add("A world hidden from the camera is written as seen by it", world.name)
        self.state.items.append(item)
        self.state.count("world")

    # --- what the items cannot say ------------------------------------------------------------------------------------
    def _modifier_notes(self, original):
        for modifier in original.modifiers:
            if modifier.show_viewport != modifier.show_render:
                self.state.report.add("Modifiers switched differently for the viewport and the render are applied as the viewport has them",
                                      f"{original.name} ({modifier.name})")
            elif modifier.type in ("SUBSURF", "MULTIRES") and modifier.show_viewport:
                viewport, render = modifier.levels, modifier.render_levels
                if viewport != render:
                    self.state.report.add("Subdivision is applied at the viewport's level, not the render's",
                                          f"{original.name} ({modifier.name}: {viewport} instead of {render})")
            if modifier.type == "SUBSURF" and getattr(getattr(original, "cycles", None), "use_adaptive_subdivision", False):
                self.state.report.add("Adaptive subdivision is not written (the mesh is written as the viewport subdivides it)", original.name)
        for system in original.particle_systems:
            settings = system.settings
            if settings.type == "HAIR" and settings.render_type == "PATH":
                self.state.report.add("Hair of particle systems is not written (hair curves objects are)", f"{original.name} ({system.name})")
        if original.type == "MESH" and len(original.vertex_groups):
            self.state.report.add("Vertex groups are not written", original.name)

    def _notes(self, chosen):
        report, scene = self.state.report, self.scene
        for obj, _show in chosen:
            original = obj.original
            for owner in (original, original.data, getattr(original.data, "shape_keys", None)):
                data = getattr(owner, "animation_data", None) if owner is not None else None
                if data is not None and (data.action is not None or len(data.drivers)):
                    report.add(f"Animation and drivers are not written: the scene is written as it is at frame {scene.frame_current}",
                               original.name)
                    break
        compositor = getattr(scene, "compositing_node_group", None)
        if compositor is not None and scene.render.use_compositing:
            report.add("The compositor is not written", compositor.name)
        if len(bpy.data.scenes) > 1:
            report.add("Only the active scene is written", scene.name, left_out=False)
        layers = [layer.name for layer in scene.view_layers if layer.use]
        if len(layers) > 1:
            report.add("Only the active view layer is written", self.view_layer.name, left_out=False)
        for library in bpy.data.libraries:
            report.add("Data linked from other .blend files is written as if it were this file's own", library.filepath, left_out=False)
        if abs(scene.unit_settings.scale_length - 1.0) > 1e-6:
            report.note(f"The scene's unit scale ({scene.unit_settings.scale_length:g}) is not applied: one Blender unit is written as one metre.")


_IDENTITY = ((1.0, 0.0, 0.0, 0.0), (0.0, 1.0, 0.0, 0.0), (0.0, 0.0, 1.0, 0.0), (0.0, 0.0, 0.0, 1.0))
