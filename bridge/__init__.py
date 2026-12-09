# SPDX-License-Identifier: GPL-3.0-or-later
"""Cycles Render Bridge: the Blender side of the Cycles Render plugin for Cinema 4D.

Blender sees this folder as an extension (blender_manifest.toml), and this file is the add-on
it loads. Installing the extension is all a user does. That puts the package `c4d_bridge`
into Blender's extensions folder, where the Cinema 4D plugin finds it and starts a Blender of
its own with `c4d_bridge/main.py` as start-up script.

That Blender runs with factory settings, so this add-on is not even loaded there: the bridge is
started by its script, never by Blender's add-on system, and must never depend on the add-on.

In a person's own Blender the add-on does two things: it tells someone who finds it in Blender's
Preferences what it is, with a button that uninstalls it (for an update: uninstall, then install
the new .zip), and since 0.4.0 it adds File > Export > "Cycles Render Scene (.crs)", which writes
the scene as a description the Cinema 4D plugin opens (protocol/protocol.md, "A Cycles Render Scene
file"). The rule about `c4d_bridge` (docs/architecture.md, decision 65): this file imports the
package only inside the export operator's `execute`, when a person exports, never when the add-on
is enabled; and importing the package (or `c4d_bridge.export_crs`) adds no handler and changes
nothing in Blender, so enabling or disabling the add-on changes nothing but the menu entry.
"""

import bpy
from bpy.props import BoolProperty, StringProperty
from bpy_extras.io_utils import ExportHelper

# "bl_ext.<repository>.<extension id>": where Blender put this extension.
_REPOSITORY, _EXTENSION_ID = (__package__.split(".") + ["", ""])[1:3]


def uninstall(repository=_REPOSITORY, extension_id=_EXTENSION_ID):
    """Remove this extension from Blender, files and all, as the Uninstall entry of Blender's
    own extension list does. Returns None, so that it can run as a timer.

    Called through a timer and not from the button itself: the operator behind the button is
    part of the code that is removed.
    """
    repositories = bpy.context.preferences.extensions.repos
    index = next((i for i, repo in enumerate(repositories) if repo.module == repository), -1)
    if index < 0:
        print(f"Cycles Render Bridge: the extension repository {repository!r} was not found; nothing was uninstalled.")
        return None
    window = bpy.context.window_manager.windows[0] if bpy.context.window_manager.windows else None
    if window is not None:
        with bpy.context.temp_override(window=window):
            bpy.ops.extensions.package_uninstall(repo_index=index, pkg_id=extension_id)
    else:
        bpy.ops.extensions.package_uninstall(repo_index=index, pkg_id=extension_id)
    return None


class CYCLESRENDERBRIDGE_OT_uninstall(bpy.types.Operator):
    """Remove the Cycles Render Bridge from Blender. Cinema 4D cannot render with Cycles Render until it is installed again"""

    bl_idname = "cycles_render_bridge.uninstall"
    bl_label = "Uninstall Cycles Render Bridge"
    bl_options = {"INTERNAL"}

    def invoke(self, context, event):
        return context.window_manager.invoke_confirm(self, event)

    def execute(self, context):
        bpy.app.timers.register(uninstall, first_interval=0.1)
        return {"FINISHED"}


class CYCLESRENDERBRIDGE_OT_export_crs(bpy.types.Operator, ExportHelper):
    """Write the scene as a Cycles Render Scene, which Cinema 4D opens with the Cycles Render plugin"""

    bl_idname = "export_scene.cycles_render_scene"
    bl_label = "Export Cycles Render Scene"
    bl_options = {"PRESET"}

    filename_ext = ".crs"
    filter_glob: StringProperty(default="*.crs", options={"HIDDEN"})
    use_selection: BoolProperty(
        name="Selection Only",
        description="Write only the selected objects and the instances they make (the world and the render settings are written all the same)",
        default=False)
    copy_files: BoolProperty(
        name="Copy Files",
        description="Copy every picture and volume file into a folder beside the scene file, so that the two can be moved together",
        default=False)

    def draw(self, context):
        layout = self.layout
        layout.use_property_split = True
        layout.prop(self, "use_selection")
        layout.prop(self, "copy_files")
        column = layout.column(align=True)
        column.label(text="Modifiers and geometry nodes are always applied,", icon="INFO")
        column.label(text="as the viewport shows them, at the current frame.")

    def execute(self, context):
        # The bridge's package, imported only now (see this file's docstring).
        from .c4d_bridge import export_crs
        try:
            result = export_crs.export(self.filepath, context, selection_only=self.use_selection, copy_files=self.copy_files)
        except (OSError, export_crs.crs_file.CrsError) as error:
            self.report({"ERROR"}, f"The Cycles Render Scene could not be written: {error}")
            return {"CANCELLED"}
        print(f"Cycles Render Scene written: {result.summary()}")
        for sentence in result.report:
            print(f"  {sentence}")
        self.report({"INFO"}, f"Cycles Render Scene written: {result.summary()}")
        for sentence in result.report[:_REPORTED_IN_BLENDER]:
            self.report({"WARNING"}, sentence)
        if len(result.report) > _REPORTED_IN_BLENDER:
            self.report({"WARNING"}, f"... and {len(result.report) - _REPORTED_IN_BLENDER} more: the whole list is in the system console "
                                     "and in the file's report.")
        return {"FINISHED"}


# How many sentences of an export's report Blender's status bar and Info editor get (all of them go to the console).
_REPORTED_IN_BLENDER = 12


def _menu_export(self, context):
    self.layout.operator(CYCLESRENDERBRIDGE_OT_export_crs.bl_idname, text="Cycles Render Scene (.crs)")


class CyclesRenderBridgePreferences(bpy.types.AddonPreferences):
    """What the user sees when unfolding the add-on in Blender's Preferences."""

    bl_idname = __package__

    def draw(self, context):
        column = self.layout.column()
        column.label(text="The Blender side of Cycles Render, a render engine plugin for Cinema 4D.")
        column.label(text="There is nothing to set up here: Cinema 4D starts Blender when it renders.")
        column.label(text="Keep the extension installed. Cinema 4D renders whether or not it is enabled.")
        column.label(text="Enabled, it adds File > Export > Cycles Render Scene (.crs), which Cinema 4D opens.")
        column.separator()
        column.label(text="To update: uninstall here, then install the new .zip with Install from Disk.")
        column.operator(CYCLESRENDERBRIDGE_OT_uninstall.bl_idname, text="Uninstall", icon="TRASH")


_CLASSES = (CYCLESRENDERBRIDGE_OT_uninstall, CYCLESRENDERBRIDGE_OT_export_crs, CyclesRenderBridgePreferences)


def register():
    for cls in _CLASSES:
        bpy.utils.register_class(cls)
    bpy.types.TOPBAR_MT_file_export.append(_menu_export)


def unregister():
    bpy.types.TOPBAR_MT_file_export.remove(_menu_export)
    for cls in reversed(_CLASSES):
        bpy.utils.unregister_class(cls)
