# SPDX-License-Identifier: GPL-3.0-or-later
"""The scene's render settings as a `settings` request's fields and a `render` request's size
(protocol.md, "Settings"): the engine, the working colour space, and every property of the engines'
settings (and a few of the scene's) that differs from Blender's default, by its path."""

import bpy

from . import traces
from .graphs import differing
from .values import number

_ENGINES = {"CYCLES": "CYCLES", "BLENDER_EEVEE": "EEVEE", "BLENDER_EEVEE_NEXT": "EEVEE"}

# Properties of the machine, not of the scene: never written.
_NOT_SCENE = {"device", "preview_pause"}

# Properties of `scene.render` the description carries; the rest are output, animation and Blender's interface.
_RENDER = ("film_transparent", "filter_size", "hair_type", "hair_subdiv", "use_high_quality_normals", "use_motion_blur",
           "motion_blur_shutter", "motion_blur_position", "use_simplify", "simplify_subdivision_render",
           "simplify_child_particles_render", "simplify_volumes", "fps", "fps_base",
           "use_freestyle", "line_thickness_mode", "line_thickness")
_VIEW = ("view_transform", "look", "exposure", "gamma")


def _all(owner, exclude=()):
    """The names of the settable properties of `owner`."""
    return [p.identifier for p in owner.bl_rna.properties if p.identifier != "rna_type" and p.identifier not in exclude]


def read(state, scene, view_layer):
    """(settings, render): a `settings` request's fields and a `render` request's size."""
    settings = {}
    engine = _ENGINES.get(scene.render.engine)
    if engine is None:
        state.report.add(f"The render engine {scene.render.engine} is not written: the description knows Cycles and Eevee")
    else:
        settings["engine"] = engine
    settings["working_space"] = bpy.data.colorspace.working_space
    values = {}
    values.update(differing(scene.cycles, _all(scene.cycles, _NOT_SCENE), "cycles."))
    held = traces.record(scene)
    for name in ("transparent_max_bounces", "shading_system") if held is not None else ():
        # Trace sets raise the one and switch the other on: the scene's own values.
        values["cycles." + name] = held.get(name)
    curves = getattr(scene, "cycles_curves", None)
    if curves is not None:
        values.update(differing(curves, _all(curves), "cycles_curves."))
    eevee = scene.eevee
    values.update(differing(eevee, _all(eevee), "eevee."))
    tracing = getattr(eevee, "ray_tracing_options", None)
    if tracing is not None:
        values.update(differing(tracing, _all(tracing), "eevee.ray_tracing_options."))
    values.update(differing(scene.render, _RENDER, "render."))
    # The view transform and the display always: a new scene's differ from their properties' defaults.
    for owner, prefix, names in ((scene.view_settings, "view_settings.", _VIEW), (scene.display_settings, "display_settings.", ("display_device",))):
        for name in names:
            value = getattr(owner, name)
            values[prefix + name] = number(value) if isinstance(value, float) else value
    settings["values"] = [[path, value] for path, value in values.items()]
    layer = {}
    layer.update(differing(view_layer, [name for name in _all(view_layer) if name.startswith(("use_pass_", "pass_"))]))
    if getattr(view_layer, "cycles", None) is not None:
        layer.update(differing(view_layer.cycles, _all(view_layer.cycles), "cycles."))
    if getattr(view_layer, "eevee", None) is not None:
        layer.update(differing(view_layer.eevee, _all(view_layer.eevee), "eevee."))
    if layer:
        settings["view_layer"] = [[path, value] for path, value in layer.items()]
    if len(view_layer.aovs):
        state.report.add("Shader AOVs of the view layer are not written", view_layer.name)
    if len(getattr(view_layer, "lightgroups", ())):
        state.report.add("Light groups of the view layer are not written", view_layer.name)
    if scene.render.use_freestyle:
        state.report.note("Freestyle lines are not written.")
    if scene.render.use_multiview:
        state.report.note("Stereoscopy and multi-view are not written: one camera renders.")
    if scene.render.use_border:
        state.report.note("The render region (border) is not written: the whole picture renders.")
    percentage = scene.render.resolution_percentage / 100.0
    render = {"width": max(1, int(scene.render.resolution_x * percentage)), "height": max(1, int(scene.render.resolution_y * percentage)),
              "pixel_aspect": number(scene.render.pixel_aspect_x / scene.render.pixel_aspect_y)}
    return settings, render
