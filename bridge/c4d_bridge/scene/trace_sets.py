# SPDX-License-Identifier: GPL-3.0-or-later
"""Trace sets: chosen objects do not affect chosen others (protocol.md, "Trace sets").

Cycles has no setting for it, so it is built of what Cycles has, after every request:

- Reflection, refraction and bounced light. The asking objects' meshes carry a mark (a face attribute that is 1). The hidden
  object wears a copy of its material that looks back along the arriving ray with a Raycast node: 2 mm long, around the point
  the ray started from. Where it reads the mark the copy is transparent, for the kinds of rays asked for. The node reads
  attributes since Blender 5.2; before that the start point is tested against the boxes around the asking objects.
- Shadows of lamps, and of the environments that are made of lights (environments.py). Every lamp is made as often as there are different sets of objects that cast no shadow, by light linking:
  one lamp for each group of asking objects, without the shadows of what is hidden from it, and the lamp itself for the rest.
- Shadows of the environment and of glowing objects. Cycles leaves the Raycast node out of shadow rays, except where shaders
  run as Open Shading Language, which casts rays on the CPU only: switched on while a scene needs it (osl.py).
  Where that does not work (a graphics card, an OSL camera) these shadows alone take the boxes, which need no ray.
- Light of a hidden object that glows: light linking on that object.

Nothing here is kept in the items: an object, a material or a lamp that is sent again is as it was sent, and this module makes
it what the trace sets say, after the request. Measurements: docs/reference/blender.md, "Trace sets".
"""

import os

import bpy
import numpy as np
from mathutils import Matrix, Vector

from ..errors import RequestError
from . import environments, osl, trace_lamps, trace_shader
from .trace_shader import KINDS, MARK, REACH

# The first Blender whose Raycast node reads attributes, and the environment variable that takes it away, for tests.
_RAYCAST_VERSION = (5, 2, 0)
NO_RAYCAST_SWITCH = "CYCLESRENDER_TEST_NO_RAYCAST"
# The kinds of items that change nothing here when they are sent again, an `object` as long as it shows what it showed.
_NO_CONCERN = ("object", "light", "environment", "empty", "image", "lines", "compositor")
# The boxes one material tests, and the copies of an instancer that get a box each (more share one), where boxes stand in.
_BOXES = 48
_COPY_BOXES = 8
# Cycles' "Transparent" bounces are raised for the hidden surfaces a ray may pass, up to this many in all; hair, particles and an
# instancer of many copies count as this many surfaces.
_TRANSPARENT_LIMIT = 256
_MANY_SURFACES = 64
# Nodes that make a world vary with the direction, besides the textures: only such a world is sampled with shadow rays
# (Cycles' ShaderNode::has_spatial_varying and LightManager::test_enabled_lights).
_VARYING = {"ShaderNodeAttribute", "ShaderNodeNewGeometry", "ShaderNodeTexCoord", "ShaderNodeUVMap", "ShaderNodeVertexColor", "ShaderNodeCameraData",
            "ShaderNodeFresnel", "ShaderNodeLayerWeight", "ShaderNodeBump", "ShaderNodeNormalMap", "ShaderNodeTangent", "ShaderNodeScript", "ShaderNodeRaycast"}


class TraceState:
    """What the trace sets of the scene made, so that it can follow the next request and be taken back."""

    def __init__(self):
        self.item = None
        self.names = {}             # item id -> what the user calls it, for the warnings
        self.told = set()           # warnings already given for this item
        self.materials = {}         # (material id, the rule as text) -> (id of the copy in Scene.materials, the item it was built from)
        self.wrapped = {}           # session_uid of such a copy -> id of the material it stands for
        self.material_ids = {}      # session_uid of a material -> its id, while the scene is worked on
        self.meshes = {}            # (mesh id, marks) -> a copy of the mesh, where objects share one and differ in their marks
        self.copied = {}            # session_uid of such a copy -> id of the mesh it stands for
        self.lamps = {}             # (id of the light or environment, number of the group, number of the light in it) -> the further lamp
        self.collections = {}       # (what it says, its role) -> the link collection made here
        self.linked = {}            # glowing item -> the items its light is linked away from
        self.glowing = set()        # those of them whose light is linked now (trace_lamps.py)
        self.shadow_groups = []     # [(asking ids, hidden ids)] for the lamps
        self.far_groups = []        # the same for the environments made of lights
        self.osl = False            # Open Shading Language is needed for shadows
        self.osl_why = ""           # for whom, for the notice (osl.tell)
        self.bounces = None         # (the setting before, what it was raised to)
        self.count = 0              # numbers the copies
        self.looks = {}             # `object` item -> what it shows and which Blender object it is (note_object)
        self.moved_only = False     # since the last request nothing but the places of objects changed
        self.boxes = False          # a material asks the boxes, which move with the objects

    def tell(self, scene, sentence):
        """A warning, once for each time the item was sent."""
        if sentence not in self.told:
            self.told.add(sentence)
            scene.warn(sentence)

    def name(self, item_id):
        """What the user calls an item."""
        return self.names.get(item_id) or item_id


def build(scene, item, _blobs):
    """A `trace_sets` item: checked and kept. What it asks for is done after the request (after_items)."""
    for entry in item.get("sets", ()):
        for side in ("objects", "hidden"):
            spec = entry.get(side)
            if not isinstance(spec, dict) or spec.get("mode", "INCLUDE") not in ("INCLUDE", "EXCLUDE") or not isinstance(spec.get("objects"), list):
                raise RequestError("bad_request", f"trace_sets {item['id']!r}: {side!r} needs a mode (INCLUDE or EXCLUDE) and a list of objects")
        rays = entry.get("rays", ())
        if not rays or any(kind not in KINDS for kind in rays):
            raise RequestError("bad_request", f"trace_sets {item['id']!r}: rays must name some of {', '.join(KINDS)}, not {rays!r}")
    state = scene.trace
    state.item = item
    state.names = dict(item.get("names") or {})
    state.told = set()


def remove(scene, item_id):
    """The item goes; what it made is taken back after the request."""
    if scene.trace.item is not None and scene.trace.item["id"] == item_id:
        scene.trace.item = None


def clear(scene):
    """The scene was emptied, with every copy made here."""
    bounces = scene.trace.bounces
    scene.trace = TraceState()
    scene.trace.bounces = bounces


def stands_for(scene, present, wanted):
    """Whether the mesh or material `present` is this module's copy of `wanted`: an object that is sent again with nothing but
    another place then keeps it, and Blender hears of a moved object only."""
    if present is None or wanted is None:
        return False
    state = scene.trace
    if isinstance(present, bpy.types.Mesh):
        base = state.copied.get(present.session_uid)
        return base is not None and scene.meshes.get(base) == wanted
    base = state.wrapped.get(present.session_uid)
    return base is not None and scene.materials.get(base) == wanted


def note_object(scene, item, obj):
    """An `object` item was built: whether it shows what it showed before, or only stands elsewhere."""
    state = scene.trace
    look = (item["mesh"], tuple(item.get("materials", ())), obj.session_uid)
    if state.looks.get(item["id"]) != look:
        state.looks[item["id"]] = look
        state.moved_only = False


def needs_osl(scene):
    """Whether the scene is to shade through Open Shading Language for the trace sets' shadows (osl.after_request)."""
    return scene.trace.osl


def why_osl(scene):
    """Whose shadows need it and for whom, in words (osl.tell)."""
    return scene.trace.osl_why


def further_lamps(scene, light_id):
    """The lamps made beside a light, in their order (for a saved file)."""
    return [lamp for (owner, _number, _index), lamp in sorted(scene.trace.lamps.items(), key=lambda entry: entry[0]) if owner == light_id]


def copies_of_material(scene, material_id):
    """The copies made of a material (for a saved file)."""
    return [scene.materials[copy_id] for (base, _rule), (copy_id, _source) in scene.trace.materials.items() if base == material_id]


def describe_for_file(scene):
    """What export_crs/traces.py writes onto a saved file: the sets and what was made for them, by the present names of Blender's
    datablocks. None without trace sets."""
    state = scene.trace
    if state.item is None:
        return None

    def named(spec):
        return {"mode": spec.get("mode", "INCLUDE"), "objects": sorted(trace_lamps.object_names(scene, spec["objects"]))}

    lamps = []
    for light_id in sorted({owner for owner, _number, _index in state.lamps}):
        specs = scene.light_links.get(light_id) or {}
        entry = {key: named(specs[role]) for key, role in (("linking", "light"), ("shadow_linking", "shadow")) if specs.get(role)}
        if "linking" in entry:
            entry.setdefault("shadow_linking", {"mode": "EXCLUDE", "objects": []})      # an environment's: every object casts its shadow
        lamps += [{"name": lamp.name, **entry} for lamp in environments.lights_of(scene, light_id)]
    settings = bpy.context.scene.cycles
    return {"sets": [{**entry, "objects": named(entry["objects"]), "hidden": named(entry["hidden"])} for entry in state.item["sets"]],
            "materials": [[scene.materials[copy_id].name, scene.materials[base].name] for (base, _rule), (copy_id, _source) in state.materials.items() if base in scene.materials],
            "further_lamps": [lamp.name for lamp in state.lamps.values()], "lamps": lamps,
            "transparent_max_bounces": state.bounces[0] if state.bounces is not None else settings.transparent_max_bounces,
            "shading_system": bool(scene.osl_before if scene.osl_before is not None else settings.shading_system)}


# --- after a request ------------------------------------------------------------------------------

def after_items(scene, header):
    """After the items of a request are built, before the lights are linked: marks, materials and what the lamps need to know."""
    state = scene.trace
    if state.item is None and not (state.materials or state.meshes or state.lamps or state.linked or state.shadow_groups or state.far_groups or state.bounces):
        return
    sent, moved_only = set(), state.moved_only and not state.boxes and not header.get("clear") and not header.get("remove")
    for item in header.get("items", ()):
        sent.add(item["mesh"] if item.get("kind") == "points" else item["id"])
        moved_only = moved_only and item.get("kind") in _NO_CONCERN
    state.moved_only = True         # until note_object says otherwise
    if not moved_only:              # (an object that is being dragged, a lamp: nothing here changes; the lamps follow in trace_lamps)
        _apply(scene, sent)


def after_settings(scene, header, warnings):
    """After a `settings` request: another device or engine may cast these rays or not, and the bounces may be new."""
    state = scene.trace
    if state.item is None:
        return
    settings = bpy.context.scene.cycles
    if state.bounces is not None and any(path == "cycles.transparent_max_bounces" for path, _value in header.get("values", ())):
        state.bounces = None        # what the request set is the user's
    said, scene.warnings = scene.warnings, []
    try:
        before = state.osl
        _apply(scene, set())
        if state.osl != before:
            osl.after_request(scene)
        warnings.extend(scene.warnings)
    finally:
        scene.warnings = said
    settings.id_data.update_tag()


def _apply(scene, sent):
    """Make the scene what the item says. `sent`: ids of the items, and of the meshes whose points, the request held."""
    state = scene.trace
    boxes = _why_boxes(scene)
    sets = _resolve(scene, state.item) if state.item is not None else []
    state.osl = False
    state.material_ids = {material.session_uid: material_id for material_id, material in scene.materials.items()}
    state.shadow_groups = trace_lamps.shadow_groups(sets, "shadow")
    state.far_groups = trace_lamps.shadow_groups(sets, "environment_shadow")
    shadows = _far_shadows(scene, state, sets, boxes)
    # The kinds of rays that ask the boxes around the asking objects, not the marks on them.
    near = frozenset(KINDS) if boxes else frozenset(("environment_shadow",) if shadows == "boxes" else ())

    # What each hidden item is hidden from: {(asking ids, whether from itself too): kinds}. Shadows are the lamps' unless something
    # else casts them.
    rules, askers = {}, {}
    for asking, hidden, rays, itself in sets:
        kinds = frozenset(kind for kind in rays if kind != "shadow" and (kind != "environment_shadow" or shadows))
        asking = frozenset(item_id for item_id in asking if _can_ask(scene, item_id))
        if not kinds or not asking:
            continue
        for item_id in hidden:
            if not _can_hide(scene, item_id) or (asking == {item_id} and not itself):
                continue
            askers.setdefault(asking, len(askers) + 1)
            rule = rules.setdefault(item_id, {})
            rule[asking, itself] = rule.get((asking, itself), frozenset()) | kinds
    state.boxes = any(kinds & near for rule in rules.values() for kinds in rule.values())
    if rules and boxes:
        scene.trace.tell(scene, f"Trace sets: {boxes}. The box around each object is used instead: this is approximate, and can be wrong where objects touch or lie in "
                     "each other's box.")

    marks = {}
    for rule in rules.values():
        for (asking, _itself), kinds in rule.items():
            for item_id in asking if kinds - near else ():
                marks.setdefault(item_id, set()).add(askers[asking])
    _mark_meshes(scene, marks, sent)
    _wrap_materials(scene, rules, askers, near)
    _find_glowing(scene, sets)
    _raise_bounces(state, sum(_surfaces(scene, item_id) for item_id in rules))


def _resolve(scene, item):
    """The item's sets with their objects as ids the bridge holds: [(asking ids, hidden ids, rays, itself)]."""
    everything = {item_id for item_id, obj in scene.objects.items() if item_id in scene.instancers or obj.type in ("MESH", "CURVES", "POINTCLOUD", "VOLUME")}
    everything |= set(scene.proxies)

    def ids(spec):
        named = {item_id for item_id in spec["objects"] if item_id in everything}
        return everything - named if spec.get("mode") == "EXCLUDE" else named

    return [(ids(entry["objects"]), ids(entry["hidden"]), frozenset(entry["rays"]), bool(entry.get("itself")))
            for entry in item.get("sets", ())]


def _can_ask(scene, item_id):
    """Whether the start of a ray on this item can be recognised: a mesh, copies of one, or points. Not hair (measured)."""
    return item_id in scene.instancers or item_id in scene.pointclouds or _mesh_item(scene, item_id)


def _can_hide(scene, item_id):
    """Whether the item wears materials of the bridge's making, on a surface."""
    return _can_ask(scene, item_id) or item_id in scene.curves


def _mesh_item(scene, item_id):
    """Whether the item is an `object`."""
    obj = scene.objects.get(item_id)
    if obj is None or obj.type != 'MESH' or item_id in scene.proxies or item_id in scene.splats:
        return False
    return item_id not in scene.pointclouds


def _shown(scene, item_id):
    """The Blender objects that carry the item's mesh and materials: the object itself, or an instancer's prototype or parts."""
    parts = scene.instancers.get(item_id)
    if parts is None:
        return [scene.objects[item_id]]
    return list(parts["part_objects"]) if parts["joined"] else [parts["prototype"]]


# --- shadows no lamp casts ------------------------------------------------------------------------

def _far_shadows(scene, state, sets, boxes):
    """How the shadow rays of the environment and of glowing objects are let through: None where there are none to let through, "marks"
    where the scene shades through Open Shading Language for it, and "boxes" where it cannot. `boxes`: why every ray asks those."""
    hidden, asks = set(), set()
    for asking, hides, rays, _itself in sets:
        if "environment_shadow" in rays:
            hidden |= {item_id for item_id in hides if _can_hide(scene, item_id)}
            asks |= {item_id for item_id in asking if _can_ask(scene, item_id)}
    render = bpy.context.scene
    if not hidden or not asks or render.render.engine != 'CYCLES':
        return None
    sources = []
    if _world_casts_shadows(render.world):
        sources.append("the environment")
    glowing = _glowing_items(scene)
    if len(glowing) > 1 or (glowing and hidden - glowing):
        sources.append("glowing objects")
    if not sources:
        return None
    if boxes:
        return "boxes"
    which = " and of ".join(sources)
    problem = _device_problem(render)
    if problem:
        state.tell(scene, f"Trace sets: {problem}. For the shadows of {which} the box around each object is used instead: this is approximate, and can be wrong where "
                   "objects touch or lie in each other's box. Everything else of the trace sets is exact.")
        return "boxes"
    state.osl = True
    names = osl.short_list(sorted(f'"{state.name(item_id)}"' for item_id in asks))
    state.osl_why = f"Trace Sets keep the shadows of {which} away from {names} (Environment Shadow)"
    return "marks"


def _osl_lens():
    """Whether the scene is seen through a custom (OSL) camera. A shader that casts a ray under Open Shading Language then ends
    Blender (5.3.1; read in the sources of 5.0 to 5.3: preparing the camera's script clears the pointer the ray is written to)."""
    camera = bpy.context.scene.camera
    return camera is not None and camera.type == 'CAMERA' and camera.data.type == 'CUSTOM'


def _why_boxes(scene):
    """Why the Raycast node cannot be used, or None. Under Open Shading Language it is a script's trace(), which must not meet an
    OSL lens, and which is empty with OptiX."""
    if bpy.app.version < _RAYCAST_VERSION or os.environ.get(NO_RAYCAST_SWITCH):
        return f"Blender {bpy.app.version_string} cannot tell which object a ray comes from (that needs 5.2 or newer)"
    settings = bpy.context.scene.cycles
    if not (osl.in_use(scene) or (scene.osl_before if scene.osl_before is not None else settings.shading_system)):
        return None
    if _osl_lens():
        return "with OSL nodes and an OSL lens in one scene Blender cannot look for the object a ray comes from"
    if settings.device == 'GPU' and _backend() == "OPTIX":
        return "with OSL nodes OptiX cannot look for the object a ray comes from"
    return None


def _backend():
    """The Cycles back end that renders, "NONE" for the CPU."""
    try:
        preferences = bpy.context.preferences.addons["cycles"].preferences
        return preferences.compute_device_type if preferences.has_active_device() else "NONE"
    except (KeyError, AttributeError):
        return "NONE"


def _device_problem(render):
    """Why shaders cannot cast these rays by Open Shading Language, or None. With OptiX scripts run, but their trace() is empty."""
    if _osl_lens():
        return "Cycles cannot find the shadows of the environment exactly while the camera has an OSL lens (the lens simulation or one of your own)"
    if os.environ.get(osl.NO_OSL_SWITCH):
        return f"Cycles finds the shadows of the environment exactly on the CPU only, and the test switch {osl.NO_OSL_SWITCH} says that this device cannot"
    backend = _backend() if render.cycles.device == 'GPU' else "NONE"
    if backend == "NONE":
        return None
    return f"Cycles finds the shadows of the environment exactly on the CPU only, and renders on {backend} here"


def _reached(tree, socket_name="Surface"):
    """The nodes that Cycles' output of the tree reaches through one of its inputs."""
    output = tree.get_output_node('CYCLES') if tree is not None else None
    if output is None or socket_name not in output.inputs:
        return []
    found, waiting = {}, [link.from_node for link in output.inputs[socket_name].links]
    while waiting:
        node = waiting.pop()
        if node.name in found:
            continue
        found[node.name] = node
        waiting += [link.from_node for socket in node.inputs for link in socket.links]
    return list(found.values())


def _gives(node, strength, color):
    """Whether a node's strength and colour, each a value or a wire, give light."""
    strength, color = node.inputs.get(strength), node.inputs.get(color)
    if strength is not None and not strength.is_linked and strength.default_value <= 0.0:
        return False
    return color is None or color.is_linked or max(color.default_value[:3]) > 0.0


def _world_casts_shadows(world):
    """Whether Cycles sends shadow rays to the world: one that varies with the direction and gives light. A world of one colour
    is only found by the rays objects send out, so its light comes past a hidden object with those."""
    if world is None or getattr(world.cycles, "sampling_method", "AUTOMATIC") == 'NONE':
        return False
    seen = getattr(world, "cycles_visibility", None)
    if seen is not None and not (seen.diffuse or seen.glossy or seen.transmission or seen.scatter):
        return False        # only the background: the environments that light are lights (environments.py), split by trace_lamps
    nodes = _reached(world.node_tree)
    if not any(node.bl_idname in ("ShaderNodeBackground", "ShaderNodeEmission") and _gives(node, "Strength", "Color") for node in nodes):
        return False
    return any(node.bl_idname in _VARYING or node.bl_idname.startswith("ShaderNodeTex") for node in nodes)


def _glows(material):
    """Whether a material gives light that Cycles samples."""
    if material is None or getattr(material.cycles, "emission_sampling", "AUTO") == 'NONE':
        return False
    for node in _reached(material.node_tree):
        if node.bl_idname == "ShaderNodeEmission" and _gives(node, "Strength", "Color"):
            return True
        if node.bl_idname == "ShaderNodeBsdfPrincipled" and _gives(node, "Emission Strength", "Emission Color"):
            return True
    return False


def _glowing_items(scene):
    """The ids of the items that wear a glowing material."""
    glowing = {material_id for material_id, material in scene.materials.items() if _glows(material)}
    if not glowing:
        return set()
    found = set()
    for item_id in scene.objects:
        if not _can_hide(scene, item_id):
            continue
        if any(_base_material(scene, slot.material) in glowing for obj in _shown(scene, item_id) for slot in obj.material_slots):
            found.add(item_id)
    return found


def _find_glowing(scene, sets):
    """Which hidden items give light that some do not get: with bounced light hidden, their light is linked away from the asking
    objects (rays that sample a light never ask the material's Raycast node)."""
    state = scene.trace
    state.linked = {}
    glowing = _glowing_items(scene) if any("diffuse" in rays for _asking, _hidden, rays, _itself in sets) else set()
    for asking, hidden, rays, _itself in sets:
        if "diffuse" not in rays:
            continue
        for item_id in hidden & glowing:
            state.linked.setdefault(item_id, set()).update(asking - {item_id})


# --- marks ----------------------------------------------------------------------------------------

def _mark_meshes(scene, marks, sent):
    """Give the asking items' meshes their marks and take them from the others. A mesh several objects show is marked itself
    where they agree; else those that are marked get a copy of it."""
    state = scene.trace
    owners = {}         # mesh id -> [(object, its marks)]
    base_of = {mesh.session_uid: mesh_id for mesh_id, mesh in scene.meshes.items()}
    for item_id in scene.objects:
        if item_id in scene.pointclouds:
            _set_marks(scene.pointclouds[item_id], marks.get(item_id, ()), 'POINT')
            continue
        if item_id not in scene.instancers and not _mesh_item(scene, item_id):
            continue
        wanted = tuple(sorted(marks.get(item_id, ())))
        for obj in _shown(scene, item_id):
            mesh_id = base_of.get(obj.data.session_uid) or state.copied.get(obj.data.session_uid)
            if mesh_id is not None and mesh_id in scene.meshes:
                owners.setdefault(mesh_id, []).append((obj, wanted))
    used = set()
    for mesh_id, shown in owners.items():
        mesh = scene.meshes[mesh_id]
        if len({wanted for _obj, wanted in shown}) == 1:
            _set_marks(mesh, shown[0][1], 'FACE')
            for obj, _wanted in shown:
                if obj.data != mesh:
                    obj.data = mesh
            continue
        _set_marks(mesh, (), 'FACE')
        for obj, wanted in shown:
            copy = mesh if not wanted else _mesh_copy(state, mesh_id, mesh, wanted, mesh_id in sent, used)
            if obj.data != copy:
                obj.data = copy
    for key in [key for key in state.meshes if key not in used]:
        copy = state.meshes.pop(key)
        try:
            state.copied.pop(copy.session_uid, None)
            bpy.data.meshes.remove(copy)
        except ReferenceError:
            pass


def _mesh_copy(state, mesh_id, mesh, wanted, changed, used):
    """The copy of a mesh with these marks, made anew when the mesh was sent again."""
    key = (mesh_id, wanted)
    copy = state.meshes.get(key)
    if key in used:
        return copy
    used.add(key)
    if copy is not None and not changed:
        return copy
    fresh = mesh.copy()
    _set_marks(fresh, wanted, 'FACE')
    if copy is not None:
        copy.user_remap(fresh)      # the objects first: a mesh that is removed takes them along
        state.copied.pop(copy.session_uid, None)
        bpy.data.meshes.remove(copy)
    state.meshes[key] = fresh
    state.copied[fresh.session_uid] = mesh_id
    return fresh


def _set_marks(data, numbers, domain):
    """The marks of a mesh or a point cloud: these and no others."""
    wanted = {f"{MARK}{number}" for number in numbers}
    for name in [attribute.name for attribute in data.attributes if attribute.name.startswith(MARK) and attribute.name not in wanted]:
        data.attributes.remove(data.attributes[name])
    if isinstance(data, bpy.types.Mesh) and data.polygons:
        size = len(data.polygons)
    else:
        size, domain = len(data.vertices) if isinstance(data, bpy.types.Mesh) else len(data.points), 'POINT'
    changed = False
    for name in sorted(wanted):
        if name in data.attributes or not size:
            continue
        data.attributes.new(name, 'FLOAT', domain).data.foreach_set("value", np.ones(size, dtype=np.float32))
        changed = True
    if changed:
        data.update_tag()


# --- materials ------------------------------------------------------------------------------------

def _base_material(scene, material):
    """The id of the material item a slot shows, itself or by its copy; "" for an empty slot, None for another material."""
    if material is None:
        return ""
    base = scene.trace.wrapped.get(material.session_uid)
    return base if base is not None else scene.trace.material_ids.get(material.session_uid)


def _wrap_materials(scene, rules, askers, near):
    """Every hidden item wears copies of its materials that let the rays of its rule through; every other wears its own."""
    from . import instancers, materials
    state = scene.trace
    if not rules and not state.materials:
        return
    used, foggy = set(), {}
    for item_id in list(scene.objects):
        if not _can_hide(scene, item_id):
            continue
        rule = rules.get(item_id)
        described = _describe(scene, item_id, rule, askers, near) if rule else None
        changed = False
        for obj in _shown(scene, item_id):
            for slot in obj.material_slots:
                base = _base_material(scene, slot.material)
                if base is None:
                    continue        # no material item's
                material = scene.materials.get(base) if described is None else _wrapped(scene, materials, base, described, used)
                if slot.material != material:
                    if slot.link != 'OBJECT':
                        slot.link = 'OBJECT'
                    slot.material = material
                    changed = True
                if described is None or material is None:
                    continue
                if material.session_uid not in foggy:
                    foggy[material.session_uid] = bool(_reached(material.node_tree, "Volume"))
                if foggy[material.session_uid]:
                    scene.trace.tell(scene, f'Object "{scene.trace.name(item_id)}" is hidden by a trace set, but its volume is still seen.')
        if changed and item_id in scene.instancers:
            instancers.follow_materials(scene.instancers[item_id])
    for key in [key for key in state.materials if key not in used]:
        copy_id, _source = state.materials.pop(key)
        _drop_material(scene, copy_id)
        original = scene.materials.get(key[0])
        if original is not None and not any(base == key[0] for base, _rule in state.materials):
            original.use_fake_user = False


def _drop_material(scene, copy_id):
    """Remove a copy and what the scene notes for materials under its id."""
    material = scene.materials.pop(copy_id, None)
    for store in (scene.node_objects, scene.osl_trees, scene.sequence_nodes, scene.material_items):
        store.pop(copy_id, None)
    if material is not None:
        scene.trace.wrapped.pop(material.session_uid, None)
        bpy.data.materials.remove(material)


# What an empty slot shows in Cycles: a grey diffuse surface.
_NO_MATERIAL = {"kind": "material", "id": "", "links": [["surface", "BSDF", "output", "Surface"]],
                "nodes": [{"name": "surface", "type": "ShaderNodeBsdfDiffuse", "inputs": {"Color": [0.8, 0.8, 0.8]}}, {"name": "output", "type": "ShaderNodeOutputMaterial"}]}


def _wrapped(scene, materials, base, described, used):
    """The copy of a material item ("": an empty slot) for a rule, built again when the item came again."""
    state = scene.trace
    source = scene.material_items.get(base) if base else _NO_MATERIAL
    if source is None:
        return scene.materials.get(base)
    key = (base, repr(described))
    known = state.materials.get(key)
    if known is not None and (key in used or known[1] is source):
        used.add(key)
        return scene.materials[known[0]]
    used.add(key)
    if known is None:
        state.count += 1
    copy_id = known[0] if known is not None else f"{base or 'none'}.trace{state.count}"
    # Built as the item itself is, so that its pictures, objects and scripts follow like the item's own; what there is to say
    # of it was said for the item.
    said, scene.warnings = scene.warnings, []
    try:
        materials.build_material(scene, {**source, "id": copy_id}, ())
    finally:
        scene.warnings = said
    material = scene.materials[copy_id]
    trace_shader.let_through(material, described)
    state.materials[key] = (copy_id, source)
    state.wrapped[material.session_uid] = base
    if base:
        # Often nothing else wears the original now, and Blender writes nothing unused into a file: save_blend wants it there.
        scene.materials[base].use_fake_user = True
    return material


def _describe(scene, item_id, rule, askers, near):
    """A rule as plain values, the same for all items a copy of a material serves: [(mark or boxes, kinds, whether the item is
    one of those that ask and sees itself all the same)]. `near`: the kinds that ask the boxes."""
    found = sorted((askers[asking], tuple(sorted(kinds - near)), item_id in asking and not itself) for (asking, itself), kinds in rule.items() if kinds - near)
    for (asking, itself), kinds in sorted(rule.items(), key=lambda entry: (askers[entry[0][0]], entry[0][1])):
        if not kinds & near:
            continue
        boxes = [box for other in sorted(asking if itself else asking - {item_id}) for box in _boxes(scene, other)]
        if len(boxes) > _BOXES:
            scene.trace.tell(scene, f'Object "{scene.trace.name(item_id)}": more than {_BOXES} objects do not see it by a trace set; with the box around each it is hidden from the first {_BOXES} only.')
        found.append((tuple(boxes[:_BOXES]), tuple(sorted(kinds & near)), False))
    return found


def _boxes(scene, item_id):
    """The boxes around an item: for each, along its three axes, (x, y, z, offset, half) with the point inside where
    |x px + y py + z pz + offset| < half, in metres. An instancer of more than _COPY_BOXES copies has one around all of them."""
    places = []
    parts = scene.instancers.get(item_id)
    for obj in _shown(scene, item_id):
        data = obj.data
        points = data.points if item_id in scene.pointclouds and not isinstance(data, bpy.types.Mesh) else data.vertices
        if not len(points):
            continue
        corners = np.empty(len(points) * 3, dtype=np.float32)
        points.foreach_get("co", corners)
        corners = corners.reshape(-1, 3)
        low, high = corners.min(axis=0), corners.max(axis=0)
        if item_id in scene.pointclouds and "radius" in data.attributes:
            radii = np.empty(len(points), dtype=np.float32)
            data.attributes["radius"].data.foreach_get("value", radii)
            low, high = low - radii.max(), high + radii.max()
        if parts is None:
            places.append((obj.matrix_basis.copy() if obj.parent is None else obj.matrix_world.copy(), low, high))
            continue
        values = np.empty(len(parts["points"].vertices) * 16, dtype=np.float32)
        parts["points"].attributes["c4d_transform"].data.foreach_get("value", values)
        copies = [Matrix(rows.reshape(4, 4).T.tolist()) @ obj.matrix_basis for rows in values.reshape(-1, 16)]
        if len(copies) <= _COPY_BOXES:
            places += [(copy, low, high) for copy in copies]
        elif copies:
            eight = np.array([[x, y, z, 1.0] for x in (low[0], high[0]) for y in (low[1], high[1]) for z in (low[2], high[2])])
            world = np.concatenate([eight @ np.array(copy).T for copy in copies])[:, :3]
            places.append((Matrix.Identity(4), world.min(axis=0), world.max(axis=0)))
    found = []
    for matrix, low, high in places:
        rows = []
        for axis in range(3):
            direction = matrix.col[axis].xyz
            others = matrix.col[(axis + 1) % 3].xyz.cross(matrix.col[(axis + 2) % 3].xyz)
            if direction.length < 1e-12 or others.length < 1e-24:
                break
            # The distance from the middle of the box, along the normal of the two faces of this axis.
            normal = others.normalized()
            middle = matrix @ Vector([(float(low[i]) + float(high[i])) / 2.0 for i in range(3)])
            half = (float(high[axis]) - float(low[axis])) / 2.0 * abs(direction.dot(normal)) + REACH
            rows.append(tuple(round(float(value), 6) for value in (*normal, -normal.dot(middle), half)))
        if len(rows) == 3:
            found.append(tuple(rows))
    return found


def _surfaces(scene, item_id):
    """About how many surfaces of a hidden item a ray passes: two of a mesh and of each copy, many of hair and of particles."""
    if item_id in scene.instancers:
        return min(2 * len(scene.instancers[item_id]["points"].vertices), _MANY_SURFACES)
    return 2 if _mesh_item(scene, item_id) else _MANY_SURFACES


def _raise_bounces(state, surfaces):
    """Every hidden surface a ray passes costs one of Cycles' "Transparent" bounces: raised while objects are hidden, put back after."""
    settings = bpy.context.scene.cycles
    present = settings.transparent_max_bounces
    own = state.bounces[0] if state.bounces is not None and present == state.bounces[1] else present
    wanted = max(own, min(own + surfaces, _TRANSPARENT_LIMIT))
    if wanted != present:
        settings.transparent_max_bounces = wanted
    state.bounces = (own, wanted) if wanted != own else None
