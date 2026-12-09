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
file"). Beside it, File > Export > "Cinema 4D (.c4d)" writes the same file and has a Cinema 4D on
this machine turn it into a .c4d (c4d_bridge/export_crs/convert.py; protocol.md, "Converting without
a window"): the Preferences name that Cinema 4D. The rule about `c4d_bridge` (docs/architecture.md,
decision 65): this file imports the package only inside the export operators' `execute`, when a
person exports, never when the add-on is enabled or its Preferences are drawn; and importing the
package (or `c4d_bridge.export_crs`) adds no handler and changes nothing in Blender, so enabling or
disabling the add-on changes nothing but the menu entries.
"""

import os

import bpy
from bpy.props import BoolProperty, FloatProperty, StringProperty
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

# What the .c4d export says when it has no Cinema 4D, in its dialog and as its error.
_WHERE_TO_SET = ("Set the folder Cinema 4D is installed in under Edit > Preferences > Add-ons > Cycles Render Bridge. "
                 "File > Export > Cycles Render Scene (.crs) needs no Cinema 4D.")


def _program(path):
    """The program a "Cinema 4D" path of the Preferences names: the path itself when it is a file (whatever its
    name), the Commandline.exe in it when it is a folder, None when there is none. Only this path is looked at:
    nothing is searched for on the disk. Plain os.path, so that the Preferences need not import the package."""
    path = path.strip().strip('"')
    if not path:
        return None
    path = os.path.normpath(bpy.path.abspath(path))
    if os.path.isfile(path):
        return path
    candidate = os.path.join(path, "Commandline.exe")
    return candidate if os.path.isfile(candidate) else None


def _preferences(context):
    addon = context.preferences.addons.get(__package__)
    return addon.preferences if addon is not None else None


def _cinema4d(context):
    """(program, plugin folder, None), or (None, None, the sentence that says what is missing)."""
    preferences = _preferences(context)
    path = preferences.cinema4d.strip() if preferences is not None else ""
    if not path:
        return None, None, "Cinema 4D is not set. " + _WHERE_TO_SET
    program = _program(path)
    if program is None:
        return None, None, f"No Commandline.exe was found at {path}. " + _WHERE_TO_SET
    plugin_folder = preferences.plugin_folder.strip().strip('"')
    plugin_folder = os.path.normpath(bpy.path.abspath(plugin_folder)) if plugin_folder else ""
    return program, plugin_folder, None


class CYCLESRENDERBRIDGE_OT_export_c4d(bpy.types.Operator, ExportHelper):
    """Write the scene as a Cinema 4D file: a Cinema 4D with the Cycles Render plugin, named in the add-on's Preferences, converts it without a window (Esc cancels)"""

    bl_idname = "export_scene.cycles_render_c4d"
    bl_label = "Export Cinema 4D"
    bl_options = {"PRESET"}

    filename_ext = ".c4d"
    filter_glob: StringProperty(default="*.c4d", options={"HIDDEN"})
    use_selection: BoolProperty(
        name="Selection Only",
        description="Write only the selected objects and the instances they make (the world and the render settings are written all the same)",
        default=False)
    copy_files: BoolProperty(
        name="Copy Files",
        description="Copy every picture and volume file into the folder <name>_files beside the .c4d file, so that the two can be moved together",
        default=False)
    keep_crs: BoolProperty(
        name="Keep the Cycles Render Scene",
        description="Keep the Cycles Render Scene beside the .c4d file as <name>.crs. Off, it is written into a temporary folder and "
                    "removed after the conversion; pictures Blender holds only in memory (and with Copy Files every picture and "
                    "volume) still go into the folder <name>_files beside the .c4d file, which names them there",
        default=False)
    # For scripts and tests; the dialog does not show them.
    timeout: FloatProperty(name="Timeout", description="Seconds Cinema 4D may take before it is ended", default=600.0, min=1.0,
                           options={"HIDDEN", "SKIP_SAVE"})
    run_modal: BoolProperty(default=False, options={"HIDDEN", "SKIP_SAVE"})

    def draw(self, context):
        layout = self.layout
        _, _, problem = _cinema4d(context)
        if problem is not None:
            column = layout.column(align=True)
            column.label(text="Cinema 4D is not set." if problem.startswith("Cinema 4D is not set") else "No Commandline.exe found.",
                         icon="ERROR")
            column.label(text="Set the folder Cinema 4D is installed in under")
            column.label(text="Edit > Preferences > Add-ons > Cycles Render Bridge.")
            column.label(text="Cycles Render Scene (.crs) needs no Cinema 4D.")
            layout.separator()
        layout.use_property_split = True
        layout.prop(self, "use_selection")
        layout.prop(self, "copy_files")
        layout.prop(self, "keep_crs")
        column = layout.column(align=True)
        column.label(text="Modifiers and geometry nodes are always applied,", icon="INFO")
        column.label(text="as the viewport shows them, at the current frame.")
        column.label(text="Cinema 4D converts in a few seconds; Esc cancels.")

    def invoke(self, context, event):
        # From the menu: the file browser calls `execute`, which then runs modal so that Blender stays usable.
        self.run_modal = True
        return ExportHelper.invoke(self, context, event)

    def execute(self, context):
        program, plugin_folder, problem = _cinema4d(context)
        if problem is not None:
            self.report({"ERROR"}, problem)
            return {"CANCELLED"}
        if not os.path.isdir(os.path.dirname(os.path.abspath(self.filepath))):
            self.report({"ERROR"}, f"The folder of {self.filepath} does not exist.")
            return {"CANCELLED"}
        # The bridge's package, imported only now (see this file's docstring).
        from .c4d_bridge import export_crs
        from .c4d_bridge.export_crs import convert
        job = convert.Job(self.filepath, program, plugin_folder, keep_crs=self.keep_crs, timeout=self.timeout)
        try:
            result = export_crs.export(job.crs, context, selection_only=self.use_selection, copy_files=self.copy_files)
            job.exported(result.files)
        except (OSError, export_crs.crs_file.CrsError) as error:
            job.discard()
            self.report({"ERROR"}, f"The Cycles Render Scene could not be written: {error}")
            return {"CANCELLED"}
        try:
            job.start()
        except OSError as error:
            self.report({"ERROR"}, f"Cinema 4D could not be started ({program}): {error}")
            return {"CANCELLED"}
        print(f"Cycles Render Scene written for Cinema 4D: {result.summary()}")
        print("Cinema 4D started: " + " ".join(f'"{a}"' if " " in a else a for a in job.arguments))
        self._job, self._result = job, result
        window_manager = context.window_manager
        if self.run_modal and not bpy.app.background and context.window is not None:
            self._timer = window_manager.event_timer_add(0.1, window=context.window)
            window_manager.modal_handler_add(self)
            window_manager.progress_begin(0, 1000)
            self._show_progress(context)
            return {"RUNNING_MODAL"}
        return self._finish(job.wait())

    def modal(self, context, event):
        job = self._job
        if event.type == "ESC" and event.value == "PRESS":
            outcome = job.cancel()
            self._stop(context)
            return self._finish(outcome)
        if event.type == "TIMER":
            if job.poll() is None:
                self._show_progress(context)
                return {"PASS_THROUGH"}
            self._stop(context)
            return self._finish(job.finish())
        return {"PASS_THROUGH"}

    def cancel(self, context):
        # Blender ends the operator (its window closes, Blender quits): Cinema 4D is ended too.
        job = getattr(self, "_job", None)
        if job is not None and job.process is not None and job.process.returncode is None:
            job.cancel()
            self._stop(context)

    def _show_progress(self, context):
        elapsed = self._job.elapsed()
        # The time a conversion takes is not known: the bar approaches its end (a start takes 5 to 9 s).
        context.window_manager.progress_update(int(1000 * (1.0 - 0.5 ** (elapsed / 6.0))))
        if context.workspace is not None:
            context.workspace.status_text_set(f"Cinema 4D is converting {os.path.basename(self._job.output)} "
                                              f"({elapsed:.0f} s). Esc cancels.")

    def _stop(self, context):
        window_manager = context.window_manager
        if getattr(self, "_timer", None) is not None:
            window_manager.event_timer_remove(self._timer)
            self._timer = None
        window_manager.progress_end()
        if context.workspace is not None:
            context.workspace.status_text_set(None)

    def _finish(self, outcome):
        job, result = self._job, self._result
        kept = f" The Cycles Render Scene is kept: {os.path.basename(job.crs)}." if self.keep_crs else ""
        if not outcome.ok:
            print(f"Cinema 4D: {outcome.message}{kept}")
            for line in outcome.log:
                print(f"  | {line}")
            self.report({"WARNING"} if job.cancelled else {"ERROR"}, outcome.message + kept)
            return {"CANCELLED"}
        sentences = list(result.report) + outcome.left_out
        print(outcome.message + kept)
        for sentence in sentences:
            print(f"  {sentence}")
        self.report({"INFO"}, outcome.message + kept)
        for sentence in sentences[:_REPORTED_IN_BLENDER]:
            self.report({"WARNING"}, sentence)
        if len(sentences) > _REPORTED_IN_BLENDER:
            self.report({"WARNING"}, f"... and {len(sentences) - _REPORTED_IN_BLENDER} more: the whole list is in the system console.")
        return {"FINISHED"}


def _menu_export(self, context):
    self.layout.operator(CYCLESRENDERBRIDGE_OT_export_crs.bl_idname, text="Cycles Render Scene (.crs)")
    self.layout.operator(CYCLESRENDERBRIDGE_OT_export_c4d.bl_idname, text="Cinema 4D (.c4d)")


class CyclesRenderBridgePreferences(bpy.types.AddonPreferences):
    """What the user sees when unfolding the add-on in Blender's Preferences."""

    bl_idname = __package__

    cinema4d: StringProperty(
        name="Cinema 4D",
        subtype="FILE_PATH",
        description="The folder a Cinema 4D is installed in, or its Commandline.exe. File > Export > Cinema 4D (.c4d) starts it "
                    "to convert the scene; nothing is searched for on the disk")
    plugin_folder: StringProperty(
        name="Plugin Folder",
        subtype="DIR_PATH",
        description="Only for a Cinema 4D the Cycles Render plugin is not installed in: the folder that holds the plugin "
                    "(given to Cinema 4D as g_additionalModulePath). Empty for an installed plugin")

    def draw(self, context):
        column = self.layout.column()
        column.label(text="The Blender side of Cycles Render, a render engine plugin for Cinema 4D.")
        column.label(text="There is nothing to set up here: Cinema 4D starts Blender when it renders.")
        column.label(text="Keep the extension installed. Cinema 4D renders whether or not it is enabled.")
        column.label(text="Enabled, it adds File > Export > Cycles Render Scene (.crs), which Cinema 4D opens.")
        column.separator()
        box = column.box()
        box.label(text="File > Export > Cinema 4D (.c4d): a Cinema 4D with Cycles Render converts the scene.", icon="EXPORT")
        box.prop(self, "cinema4d")
        program = _program(self.cinema4d)
        if not self.cinema4d.strip():
            box.label(text="Not set: the .c4d export needs it. Cycles Render Scene (.crs) needs no Cinema 4D.", icon="INFO")
        elif program is not None:
            box.label(text=f"Found: {program}", icon="CHECKMARK")
        else:
            box.label(text="No Commandline.exe was found there: give the folder Cinema 4D is installed in.", icon="ERROR")
        box.prop(self, "plugin_folder")
        plugin_folder = self.plugin_folder.strip().strip('"')
        if plugin_folder and not os.path.isdir(bpy.path.abspath(plugin_folder)):
            box.label(text="That folder does not exist.", icon="ERROR")
        else:
            box.label(text="Only for a Cinema 4D the plugin is not installed in; empty otherwise.")
        column.separator()
        column.label(text="To update: uninstall here, then install the new .zip with Install from Disk.")
        column.operator(CYCLESRENDERBRIDGE_OT_uninstall.bl_idname, text="Uninstall", icon="TRASH")


_CLASSES = (CYCLESRENDERBRIDGE_OT_uninstall, CYCLESRENDERBRIDGE_OT_export_crs, CYCLESRENDERBRIDGE_OT_export_c4d,
            CyclesRenderBridgePreferences)


def register():
    for cls in _CLASSES:
        bpy.utils.register_class(cls)
    bpy.types.TOPBAR_MT_file_export.append(_menu_export)


def unregister():
    bpy.types.TOPBAR_MT_file_export.remove(_menu_export)
    for cls in reversed(_CLASSES):
        bpy.utils.unregister_class(cls)
