# SPDX-License-Identifier: GPL-3.0-or-later
"""Trace sets in a .blend file, and back into a Cycles Render Scene (protocol.md, "Trace sets").

Blender has no trace sets: what the bridge made of them (scene/trace_sets.py) is copies of materials with a Raycast node, marks on
meshes and further lamps, which a plain Blender renders but no other program reads. A file `save_blend` writes therefore also says
what they stand for, in custom properties: stamp() writes them (export/finish.py), the rest here reads them. They name Blender's
datablocks by pointers, so they stay right when something is renamed. In a file without them everything here says "nothing"."""

# On the scene: {"sets": [...], "lamps": [...], "transparent_max_bounces", "shading_system"}; the last two the settings without trace sets.
RECORD = "cyclesrender_trace_sets"
# On a copy of a material: the material it stands for. On a further lamp: true.
MATERIAL = "cyclesrender_trace_of"
LAMP = "cyclesrender_trace_lamp"
# What the marks on meshes and point clouds begin with (scene/trace_shader.py, MARK).
MARK_PREFIX = "cr_trace_"


def stamp(data, scene, plan):
    """Write what the plan says (scene/trace_sets.py, describe_for_file) onto the datablocks of the file that is being made."""
    def named(spec):
        return {"mode": spec["mode"], "objects": [{"object": data.objects[name]} for name in spec["objects"] if name in data.objects]}

    for copy, base in plan["materials"]:
        if copy in data.materials and base in data.materials:
            data.materials[copy][MATERIAL] = data.materials[base]
            data.materials[base].use_fake_user = False      # the copy's pointer keeps it from here on
    for name in plan["further_lamps"]:
        if name in data.objects:
            data.objects[name][LAMP] = True
    lamps = []
    for entry in plan["lamps"]:
        if entry["name"] in data.objects:
            lamps.append({"light": data.objects[entry["name"]], **{key: named(entry[key]) for key in ("linking", "shadow_linking") if entry.get(key)}})
    record = {"sets": [{"objects": named(entry["objects"]), "hidden": named(entry["hidden"]), "rays": " ".join(entry["rays"]),
                        "itself": bool(entry.get("itself"))} for entry in plan["sets"]],
              "transparent_max_bounces": int(plan["transparent_max_bounces"]), "shading_system": bool(plan["shading_system"])}
    if lamps:
        record["lamps"] = lamps
    scene[RECORD] = record


def record(scene):
    """What stamp() wrote on the scene, or None."""
    found = scene.get(RECORD)
    return found if found is not None and hasattr(found, "get") and found.get("sets") else None


def base_material(material):
    """The material a slot's material stands for: itself, but for a copy made for a trace set."""
    base = material.get(MATERIAL)
    return base if base is not None and hasattr(base, "node_tree") else material


def is_further_lamp(obj):
    return bool(obj.get(LAMP))


def _ids(spec, object_id):
    found = []
    for entry in spec.get("objects") or ():
        obj = entry.get("object")
        item = object_id(obj) if obj is not None else None
        if item is not None:
            found.append(item)
    return {"mode": spec.get("mode", "INCLUDE"), "objects": found}


def light_linking(scene, original, object_id):
    """The `linking` and `shadow_linking` a lamp had before the trace sets divided its light, or None where they did not."""
    held = record(scene)
    for entry in (held.get("lamps") or ()) if held is not None else ():
        if entry.get("light") == original:
            return {key: _ids(entry[key], object_id) for key in ("linking", "shadow_linking") if entry.get(key)}
    return None


def item(scene, object_id):
    """The `trace_sets` item of the scene, or None."""
    held = record(scene)
    if held is None:
        return None
    sets = []
    for entry in held["sets"]:
        spec = {"objects": _ids(entry["objects"], object_id), "hidden": _ids(entry["hidden"], object_id), "rays": entry["rays"].split(" ")}
        # A side that names nothing any more names nobody; of "all but" nothing it names everybody.
        if any(not side["objects"] and side["mode"] != "EXCLUDE" for side in (spec["objects"], spec["hidden"])):
            continue
        if entry.get("itself"):
            spec["itself"] = True
        sets.append(spec)
    return {"kind": "trace_sets", "id": "trace_sets", "sets": sets} if sets else None
