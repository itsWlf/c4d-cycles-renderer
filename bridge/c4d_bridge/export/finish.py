# SPDX-License-Identifier: GPL-3.0-or-later
"""The second half of `save_blend` (export/__init__.py): run by a Blender of its own, never by the session.

    blender --background --factory-startup --python finish.py -- <plan.json>

It opens the copy of the session named in the plan without that copy's window layout (so the file opens in
Blender's default layout), does what the plan says, saves the file where the plan says and writes what it
did into the plan's result file: {"warnings": [...], "packed": [paths of the pictures packed]}, or
{"error": text}. Nothing here knows the session's items; the plan names Blender's datablocks:

    source, target, result   the copy to open, the file to write, where to write the result
    scene                    the scene to keep: every other scene goes, with what only it used
    remove_objects           objects to leave out (helpers of the session), with their data where only they used it
    volumes                  [volume name, new path]: volumes pointed at their copies beside the file
    pack_images              names of the pictures to pack into the file
    camera                   {"fields", "id", "name"} or None: the scene's camera, built as the bridge builds a `camera` item
    renames                  [{"collection", "name", "new", "follows", "suffix"}]: the names the items get (objects, materials, node groups)
    lines                    [{"object", "modifier", "render_camera", "radius"}]: Line Art as the file needs it
    resolution               [width, height, pixel aspect] or None
    motion_blur_shutter      the shutter in frames, centred on the frame, as the session renders motion blur
    trace_sets               what the trace sets made of materials and lamps (scene/trace_sets.py, describe_for_file), or None
    bookkeeping              custom properties of the bridge's own, removed from every object
"""

import json
import os
import sys
import traceback

import bpy

# The bridge's package, for its camera builder: this file lies in c4d_bridge/export.
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))


def main():
    plan_path = sys.argv[sys.argv.index("--") + 1]
    with open(plan_path, encoding="utf-8") as handle:
        plan = json.load(handle)
    result = {"warnings": [], "packed": []}
    try:
        finish(plan, result)
    except Exception:
        result["error"] = traceback.format_exc()
    with open(plan["result"], "w", encoding="utf-8") as handle:
        json.dump(result, handle)
    if "error" in result:
        sys.exit(1)


def finish(plan, result):
    warnings = result["warnings"]
    preferences = bpy.context.preferences.filepaths
    preferences.save_version = 0            # no "<file>.blend1" beside a file that is replaced
    bpy.ops.wm.open_mainfile(filepath=plan["source"], load_ui=False)

    scene = bpy.data.scenes[plan["scene"]]
    for window_manager in bpy.data.window_managers:
        for window in window_manager.windows:
            window.scene = scene
    for other in [s for s in bpy.data.scenes if s != scene]:
        bpy.data.scenes.remove(other)

    for name in plan["remove_objects"]:
        _remove_object(bpy.data.objects.get(name))

    for name, path in plan["volumes"]:
        volume = bpy.data.volumes.get(name)
        if volume is not None:
            volume.filepath = path

    if plan.get("camera"):
        _build_camera(scene, plan["camera"], warnings)

    if plan.get("trace_sets"):
        # What the trace sets' materials and lamps stand for, for an export from the file (export_crs/traces.py).
        from c4d_bridge.export_crs import traces
        traces.stamp(bpy.data, scene, plan["trace_sets"])

    _rename(plan["renames"])

    for entry in plan["lines"]:
        obj = bpy.data.objects.get(entry["object"])
        modifier = obj.modifiers.get(entry["modifier"]) if obj is not None else None
        if modifier is None:
            continue
        modifier.show_viewport = True
        if entry["render_camera"]:
            modifier.use_custom_camera = False
            modifier.source_camera = None
        if entry.get("radius"):
            modifier.radius = entry["radius"]

    render = scene.render
    if plan.get("resolution"):
        width, height, aspect = plan["resolution"]
        render.resolution_x, render.resolution_y, render.resolution_percentage = int(width), int(height), 100
        render.pixel_aspect_x = aspect if aspect >= 1.0 else 1.0
        render.pixel_aspect_y = 1.0 if aspect >= 1.0 else 1.0 / aspect
    if plan.get("motion_blur_shutter"):
        render.motion_blur_shutter = float(plan["motion_blur_shutter"])
        render.motion_blur_position = 'CENTER'
    # What the live render left on the scene: a region of the IPR, a pause.
    render.use_border = False
    if hasattr(scene, "cycles") and hasattr(scene.cycles, "preview_pause"):
        scene.cycles.preview_pause = False

    for obj in bpy.data.objects:
        for key in plan["bookkeeping"]:
            if key in obj:
                del obj[key]

    # What only the removed scenes and objects used goes with them.
    bpy.data.orphans_purge(do_local_ids=True, do_linked_ids=True, do_recursive=True)

    # Packed after that: a picture only a removed scene used is gone, not packed. A picture whose file is not
    # found is said once.
    for name in plan["pack_images"]:
        image = bpy.data.images.get(name)
        if image is None or image.packed_file is not None:
            continue
        if os.path.isfile(bpy.path.abspath(image.filepath)):
            image.pack()
            result["packed"].append(bpy.path.abspath(image.filepath))
    for image in bpy.data.images:
        if image.source == 'FILE' and image.packed_file is None and image.filepath and not os.path.isfile(bpy.path.abspath(image.filepath)):
            warnings.append(f"The picture {bpy.path.abspath(image.filepath)} was not found: the file names it, but shows nothing for it.")

    target = plan["target"]
    saved = bpy.ops.wm.save_as_mainfile(filepath=target, relative_remap=False, compress=False, check_existing=False)
    if 'FINISHED' not in saved or not os.path.isfile(target):
        raise RuntimeError(f"Blender could not write {target}")


def _remove_object(obj):
    """Remove an object; its data goes with the orphans when nothing else uses it."""
    if obj is not None:
        bpy.data.objects.remove(obj)


def _build_camera(scene, camera, warnings):
    """The scene's camera from the fields of a `camera` item, built by the bridge's own builder, then named."""
    from c4d_bridge.scene import Scene
    from c4d_bridge.scene.cameras import build_camera
    builder = Scene()
    temporary = "c4d_export_camera"
    build_camera(builder, {**camera["fields"], "kind": "camera", "id": temporary, "active": True}, ())
    warnings.extend(builder.warnings)
    obj = builder.objects.get(temporary)
    if obj is None:
        return
    scene.camera = obj
    obj.name = camera["name"]
    obj.data.name = camera["name"]
    if obj.parent is not None and obj.parent.name.startswith(temporary):
        obj.parent.name = camera["name"] + ".shear"


def _name_limit():
    """The longest name of a datablock in bytes of UTF-8: 255 in Blender 5.0 to 5.3 (MAX_ID_NAME 258 less the
    type code and the terminator), read from Blender itself."""
    length = bpy.types.ID.bl_rna.properties["name"].length_max
    return length - 1 if length > 1 else 63


def _fit(base, suffix, limit):
    """`base` cut so that it and `suffix` fit into `limit` bytes, at a character's boundary: Blender would
    cut the end, which is the suffix."""
    room = max(1, limit - len(suffix.encode("utf-8")))
    return base.encode("utf-8")[:room].decode("utf-8", "ignore") + suffix


def _rename(renames):
    """Give datablocks their new names (plan["renames"], export/__init__.py), in the order given, Blender adding
    ".001" and so on where two are the same. A datablock whose present name a new name could take (that name,
    or it with a suffix) first gets a name no datablock has, so that a new name is never taken by one renamed
    after it; only those, because a rename to such a name costs (10,000 of them 1.0 to 1.7 s, against 0.4 s for
    the new names themselves, Blender 5.2.3). A rename that follows another takes that one's result and its own
    suffix. An object's data that only it uses takes the object's name."""
    limit = _name_limit()
    wanted = {_fit(entry["new"], "", limit) for entry in renames if entry.get("new")}
    # By name, once per collection: a lookup by name walks the whole list (10,000 of them took 3 s).
    by_name = {}
    for entry in renames:
        name = entry["collection"]
        if name not in by_name:
            owner = getattr(bpy.data, name, None)
            by_name[name] = {datablock.name: datablock for datablock in owner} if owner is not None else {}
    found = []
    for index, entry in enumerate(renames):
        datablock = by_name[entry["collection"]].get(entry["name"])
        if datablock is not None and (datablock.name in wanted or datablock.name.rsplit(".", 1)[0] in wanted):
            datablock.name = f"c4d_export_rename_{index}"
        found.append(datablock)
    results = [None] * len(renames)
    for index, (entry, datablock) in enumerate(zip(renames, found)):
        follows = entry.get("follows")
        base = results[follows] if follows is not None else entry.get("new")
        if datablock is None or not base:
            continue
        datablock.name = _fit(base, entry.get("suffix") or "", limit)
        results[index] = datablock.name
        data = getattr(datablock, "data", None) if isinstance(datablock, bpy.types.Object) else None
        if data is not None and data.users == 1 and not data.library:
            data.name = datablock.name


main()
