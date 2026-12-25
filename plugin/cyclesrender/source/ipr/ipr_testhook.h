// SPDX-License-Identifier: Apache-2.0
// Lets test scripts drive the IPR without its window.

#ifndef CYCLESRENDER_IPR_TESTHOOK_H__
#define CYCLESRENDER_IPR_TESTHOOK_H__

#include "c4d.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// Runs the IPR command a test left in the plugin's preferences container and stores the
/// answer there. Only active with g_cyclesRenderIprTest=true. Returns false when there was
/// no command. Protocol, from Python:
///
///   bc = c4d.BaseContainer(); bc[9000] = "start"
///   c4d.plugins.SetWorldPluginData(1073816, bc)
///   c4d.GePluginMessage(1073816, None)
///   answer = c4d.plugins.GetWorldPluginData(1073816)[9001]     # JSON text
///
/// Commands: start, stop, pause, reload, tick, changed, status, kill, free,
/// pass <index>, engine <-1|0|1>, scale <factor>, fitwindow <0|1>, winsize <w>x<h> (the window's picture area, when there is no window), lock <0|1>, window <0|1>,
/// camera render|auto|<name of a camera object>, frame <file> (writes the newest frame as
/// "CRF1" raw floats), display <file> (the same frame as the window shows it, DisplayTransform,
/// display values 0..255 written as 0..1; works without a window), picture <file> (the frame
/// as the window's "Save Image" writes it, a 32-bit EXR; without a window), and the window's commands
/// (ipr_dialog.h): open, zoom <percent>, type_zoom <percent>,
/// fit, snapshot, save <file>. Every command answers with the status: state, message, idle, frame,
/// view (state in Blender), sample, samples, width, height, elapsed, scenes_sent, requests_sent, changes,
/// engine, pass, pass_count, ram, ram_total, vram, vram_total, mean (RGB of the newest frame), and
/// for the window zoom and zoom_field (the picture's zoom and what its zoom field holds, 1 = 100 %),
/// and bakes (shaders baked by this process). The commands whose answer is given below
/// answer with that instead: bakes [check|cleanup]
/// gives {"bakes": n, "store": the baked files (materials/baked_files.h, DescribeBakedFiles)}, and
/// curve <node> <port> [<knots> [<range>]] works on a curve setting (kind 'k') of the Cycles node
/// with that id in a material of the active document, because Python cannot make a
/// maxon::SplineMapper: with knots ("x,y,kind[,left tangent x,y,right tangent x,y];...", kind b
/// Bezier, l linear, c cubic, or "none"; range "min x,min y,max x,max y", 0..1 if left out) it
/// first sets the port as Cinema 4D's spline control does; it answers {"material", "range",
/// "area" (Blender's, nodespace/cycles_nodes.h), "tension", "knots" ([x, y, interpolation,
/// tangents, flags], sorted), "c4d" (SplineMapper::GetPoint at 1001 even positions across the
/// range and knots, in the control's coordinates), "sent" (the points the exporter sends, in
/// Blender's), "problems"}. Four answer {"material", ...} for the first material of Cycles
/// nodes of the active document: imagedrop <file> (what a drop of an image on the Node Editor
/// does with what the node space names: a node of NODESPACE::IMAGENODEASSETID with the file in
/// its IMAGENODEPORTS; "asset", "ports", "ports_found", "node"), pathcommand relative|absolute
/// <node id> (runs that button's command through maxon::CommandClasses: "result") and path
/// <node id> (both also give the file's "scheme" and "path"), and since 0.5.0 oslread <node id> (runs "Read Script" of an
/// OSL Script node, nodespace/osl_script.h: "result"). A setting that links an object of the scene
/// (kind 'o', nodespace/object_link.h; a script can neither drop an object into the field nor convert
/// between it and an object), always in the first material of Cycles nodes of the active document:
/// objectlink set <node id> [<object name>] sets the "prop.object" of the node with that id as a drop of
/// the object does (the material keeps the link; no name: empties it), objectlink get <node id> reads it,
/// both answering {"material", "uuid", "object" (the name of the object it finds, empty for none)};
/// objectlink probe <object name> answers what the link of that object is made of and finds: {"material",
/// "uuid", "same_uuid_again" (asked twice), "marker" (the object's marker as hex), "guid", "back_is_object",
/// "copy_resolves" and "copy_is_twin" (in a GetClone of the document: found, and the copy's object of that
/// name), "copy_marker", "copy_guid", "clone_uuid" (or "clone_problem"), "clone_marker", "clone_resolves" (a
/// copy of the object alone, in no document), "unknown_resolves" (a new Uuid)}.
/// handle <object name> [<index> <x> <y> <z>] answers the viewport handles of an object of the plugin in the active
/// document ({"moved", "count", "handles": [[x, y, z, direction x, y, z], ...]}, object space, as GetHandle gives
/// them) and, with an index and a place in the object's space, first moves that handle there as the end of a drag
/// does (GetHandle, then SetHandle; one undo step; a script cannot drag a handle).
/// add material|camera|camera_tag|
/// object_tag|light|light_tag|fog|environment|world_material|scatter|proxy|splat runs an entry of the window's "Add" menu (ipr_add.h): {"added", "message"};
/// add follow runs FollowAddedCameras() as the message plugin does after a change: {"views_set", "switches"}.
/// devices [find|type <n>|use <index> <0|1>|reset] works on the Preferences page's Cycles Render
/// Devices (prefs/devices.h; "find" starts a Blender as the page's button does) and answers with
/// them (DescribeDeviceSettings).
/// Measuring and checking the sync: trace on|off switches the IPR's timeline
/// (ipr_trace.h) and trace hands it over {"trace": [[time, name, value], ...], "now"}; verify exports
/// the active document whole and compares it with what Blender holds (IprController::VerifySync:
/// {"items", "differences"}); sources lists what each mesh leaf is made from
/// (SceneExporter::GetSourceListing); fognoise answers what the last export of a Cycles Fog with a noise
/// measured ({"cells", "sample_ms", "save_ms", "reused", "type", "seed"}: scene/fog_export.h); scatter [name] answers what
/// the Cycles Scatter object of that name in the active document (without a name: the active object) computed at its last
/// evaluation ({"found", "count", "candidates", "placed", "hidden", "triangles", "effectors_run", "fields_sampled",
/// "distribute_ms", "effector_ms", "evaluations", "builds", "stale", "sources", "skipped", "warnings", and per copy, in the object's axes, "positions" (x, y, z),
/// "axes" (X, Y and Z axes, 9 numbers), "colors" (MoGraph's, r, g, b), "copy_sources" (the index into "sources")}:
/// objects/scatter_object.h); proxy [name] answers what the Cycles Proxy object of that name holds of its file
/// ({"found", "proxy": {"state", "status", "file", "stamp", "blender", "entries", "box", "source"}}:
/// scene/proxy_export.h, DescribeProxy) and proxyread [name] first reads the file as its button "Read File" does
/// (starts a Blender; adds "read" or "error"); splat <name> answers what the Cycles Splat object of that name holds of its
/// file and draws in the viewport ({"found", "splat": {"status", "count", "sh_degree", "problem", "shown", "reads", "kept", "file", "sequence", "box", "first"}}:
/// objects/splat_object.h, DescribeSplat). The status also has meshes_exported, meshes_kept, hairs_generated, hairs_kept (Hair objects of the last
/// export whose hairs were generated, or left as Blender holds them), export_ms
/// and mesh_ms of the last export.
/// Blender versions: versioned <code> exports the active document as for a Blender of
/// that version (BlenderVersionCode(), 502 for 5.2), whatever Blender is installed, and answers
/// {"materials": the material items as they would be sent, "warnings"}: what that version lacks
/// is left out (materials/cycles_node_material.cpp).
/// Light values in a modal loop: lights runs IprController::FollowLights(), what the
/// scene hook has the window do while Cinema 4D is in a modal loop (only the lights, without a walk
/// of the document); the status's changes then counts the light items sent or removed, lights_ms
/// says how long writing and comparing them took, and lights_followed how many lights it writes.
/// Navigating from the picture: navigate orbit|pan|dolly <x> <y> <dx> <dy> [steps, at most 1000] [ctrl]
/// [cancel] runs a navigating drag as the window's picture does (ipr_navigation.h: the same checks,
/// Begin, a Step per step and End or, with "cancel", Cancel as on Escape), without the window: it
/// begins at the image point (x, y) of the size the IPR renders at, with the picture at 100 %, and
/// the mouse goes (dx, dy) screen pixels, right and down positive; the camera is sent after each
/// step. It answers {"refused" (empty when it navigated, else the status bar's text), "camera",
/// "editor_camera", "picked", "pivot", "pick_ms", "prefs" (the navigation preferences it followed)}.
/// The Preferences: blender [<path>|none|detect] stores the Blender as the page's
/// field does (none: empty; detect: the Detect button) and answers {"path", "in_use" (the path
/// detection gives while none is stored), "status" (the page's line), "problem" (GetBlenderProblem:
/// why none can be started; empty when one can), "detected"}; defaultengine [<0|1>] sets the
/// page's Default Engine and answers {"default_engine"}. The status has blender_missing
/// (IprController::IsBlenderMissing) and window_message (the text on the window's picture).
/// What renders, and what is left to Cinema 4D: the status has device, device_engine,
/// device_type, device_names, device_threads, display_gpu (Blender's reply to the last `settings`
/// request, IprWorker::GetDeviceInfo), device_text (the status line's words for it) and
/// window_device_text (what the window's line shows), osl_notice and window_osl_notice (why Open Shading Language is on,
/// IprController::GetOslNotice, and as the window's line has it), threads_free (the preference) and
/// logical_processors, c4d_priority, blender_priority (the classes FollowPriority saw and set, ranks of
/// platform/process_stats.h), blender_priority_now (Blender's class read now), blender_pid, state_block (the name of
/// the frame block's state block, for a test that reads the newest published frame itself) and shown_frame (the id of
/// the frame the window shows; 0 without a window); threadsfree [<n>] sets
/// the page's "CPU Threads Left Free" and answers {"threads_free"}.
/// A change in progress: redrawn tells the controller of a redraw (IprController::NoteRedraw,
/// what EVMSG_DOCUMENTRECALCULATED does: the next tick exports only if the document's change counters
/// moved), step runs IprController::FollowStep(true) (a tool's step: what moved is sent alone, or the
/// scene whole), evaluated runs FollowStep(false) (a step inside an evaluation, as the scene hook's:
/// never the whole scene). The status has optimized_updates (the preference), gated (redraws that
/// exported nothing), alone (updates of single items sent), settled (settle exports), all three since
/// the IPR started; settle_pending, whole_needed (the last step could not be sent alone), alone_ms and
/// alone_objects (of the last step: its time, the `object` items it wrote), objects_followed and
/// nodes_followed (what a step can write and what it compares), and meshes_by_data_hash (meshes of the
/// last export judged by Cinema 4D's data hashes, scene/mesh_export.h); manual_refresh (the manual
/// mode as the last tick read it: the Preferences' "Refresh Whole Scene Only on Reload" with the live
/// and the optimized updates) and refresh_waiting (in that mode: a change was not sent and waits for
/// reload; whole_reason says why).
/// Meshes in a change in progress: unevaluated runs FollowStep(false, false) (a step as a
/// frame's call makes it in a modal loop: no cache of the document is read, so nothing is collected
/// again), quiet <seconds> sets the time until a step may collect objects again (the guard after a step
/// that took long; 0: at once). The status has alone_owners, alone_meshes and alone_kept (of the last
/// step: the objects of the document collected again, the meshes exported for them and the meshes kept)
/// postponed (steps left out since the IPR started, by that guard or for want of readable caches),
/// whole_reason (why the last step could not go alone: IprController::WHOLE, 0 when it could) and
/// mesh_quiet_ms (for how long from now the guard leaves out steps that collect).
/// The export of a Blender file (0.4.0): exportblend <file> asks for it as File > "Export Blender File..."
/// does once the file is chosen (IprController::ExportBlendFile; a refusal is the status's problem; "tick" until
/// it ends), and the window's own export_blend <file> and click export_blend (ipr_dialog.h). The status has
/// export_state (none, running, done, failed), export_path, export_message, export_text (what the status line
/// says of it now), export_stale, export_possible (CanExportBlendFile: the entry is not greyed), export_bytes,
/// export_seconds (Blender's), export_round_trip (from the request to the answer), export_packed, export_files,
/// export_warnings.
/// The node graph panel (0.5.0): nodepanel value|cancel|solo ... edits the active material as the panel does and answers as
/// nodegraph_panel/panel_testhook.h, NodePanelAnswer, says.
/// "Import Texture Folders" (0.5.0): textureimport find|options|drop|create|open|... answers as texture_import/import_testhook.h, TextureImportAnswer, says.
/// "Create Cycles Proxy" (0.4.0; objects/proxy_command.h): proxyfile ask|refuse|<file> answers its file question without
/// a dialog (CreateProxyFileAnswer), proxylast tells what its last run did (CreateProxyLastAnswer).
/// The viewport IPR (0.4.0): viewport start [<view index>]|toggle|stop|window|scale <factor>|status|image <file>|redraw|reset
/// answers as ipr/viewport_ipr.h, ViewportIprAnswer, says; while the IPR shows in a view the status's frame is the view
/// driver's newest (no frame is taken here then).
/// With the window open the status also has image_rect (where the picture is on the screen: left,
/// top, width, height) and image_center (the image point in its middle), for tests that post mouse
/// messages to it.
//----------------------------------------------------------------------------------------
maxon::Bool RunIprTestCommand();

//----------------------------------------------------------------------------------------
/// "roundtrip [eevee] [insert] [noplaces] [nonames] [keep <folder>]" (0.4.0; ipr_testhook_convert.cpp): every material of
/// the active document translated (A: MaterialExporter::Translate, Cycles or with "eevee" Eevee, Blender version 0), written as
/// a material of Cycles nodes (materials/cycles_graph_writer.h; "keep": files of the session copied into that folder; "noplaces",
/// "nonames": without places or names) and that material translated again (B), without a Blender. Answers {"materials": [{"name",
/// "type", "a" and "b" (the material items as sent, each a list of one), "images_a", "images_b" (the image items), "warnings_a",
/// "warnings_b", "reads_a", "reads_b", "announced_a", "announced_b" (TranslatedMaterial), "converted", "report" (ConvertReport:
/// "nodes", "wires", "files", "empty", "lines", "texels", "kept": the files the keeper copied), or "problem"}]}. With "insert" each converted material is inserted after
/// its original, named "<name> (Cycles)", without an undo step.
//----------------------------------------------------------------------------------------
maxon::String RoundTripAnswer(const maxon::String& argument);

/// "focuspick <what>": "Pick in View" of the Cycles Camera tag, as a press or key in the active view (tags/focus_picker.h).
/// "places <material name>": where the Node Editor keeps the place of each node of that node material of the active document
/// (nodespace/node_place.h, DescribeNodePlace): {"nodes": [{"id", "place"}]}.
maxon::String PlacesAnswer(const maxon::String& name);

/// "convertfolder ask|refuse|<folder>" (0.4.0): what the folder question of "Convert to Cycles Material" answers for a
/// document never saved, without a dialog (materials/convert_command.h, SetConvertFolderAnswer); "ask" opens the dialog again.
maxon::String ConvertFolderAnswer(const maxon::String& argument);
/// "convertlast": what a convert command's last run did (ConvertRun): {"command", "made", "converted", "with_notes", "passed_cycles",
/// "passed_not_loaded", "passed_other", "passed_not_cycles", "passed_world", "failed", "tags", "files_copied", "files_reused",
/// "questions", "folder", "replace", "replace_option" (that command's remembered option now), "replace_option_redshift" ("Convert
/// to Redshift Material"'s), "status" (the status line), "console" (its lines)}.
maxon::String ConvertLastAnswer();
/// "convertkinds": {"materials": [{"name", "type", "type_name", "kind", "convertible"}]} of the active document (GetConvertibleKind).
maxon::String ConvertKindsAnswer();
/// "convertoptions show [<command id>]|close": a convert command's options dialog (by default "Convert to Cycles Material"'s) as
/// a window that does not wait, for a screenshot: {"open"}.
maxon::String ConvertOptionsAnswer(const maxon::String& argument);
/// "convertfrom redshift|octane|standard <material name>" (0.4.0): that material of Cycles nodes of the active document
/// converted (materials/convert_from_cycles.h, ConvertFromCyclesMaterial, for the engine of the render settings, no keeper) and the
/// result inserted after it, named "<name> (Redshift)", without an undo step: {"made" (the names), "report" ({"nodes", "wires",
/// "files", "empty", "lines"}), "problem"}.
maxon::String ConvertFromAnswer(const maxon::String& argument);
/// "cyclesview <material name>" (0.4.0): how the shared view reads that material (materials/cycles_graph_view.h): {"surface",
/// "volume", "displacement" ({"node", "socket"}), "output", "refusal" ("", "world", "not_cycles"), "nodes": [{"type", "label",
/// "inputs" (a wire as "<node>.<socket>", else the value), "settings", "image", "colorspace", "placement" ({"m_t": M by rows then
/// t, "known", "problem"}) for an Image Texture}], "problem"}.
maxon::String CyclesViewAnswer(const maxon::String& name);
/// "importsurface <name> <r> <g> <b> <metalness> <roughness> <specular>" (0.4.0): a node material of the Standard
/// node space made by Cinema 4D's own importer (maxon::material::NodeMaterialImporter) from a Standard Surface description with
/// those values, inserted into the active document under that name: {"problem"}.
maxon::String ImportSurfaceAnswer(const maxon::String& argument);
/// "exchange <name>" (0.4.0): Cinema 4D's exchange description of the material of that name in the active document as it
/// arrives, before the reader (materials/exchange_material.h), at 16 x 16 pixels: {"type", "space", "curve" and
/// "curve_measured" (ExchangeAppliesSrgbCurve), "parameters": [{"id", "value"
/// (as text; "textured " before it where a texture stands for it), "stamp" (its _dynamicTimestamp)}], "textures": [{"id", "file" or "width", "height", "mean" (RGBA),
/// "first_last" (the first and the last pixel)}], "instructions": [{"parameter", "id", "value", "texture"}], "problem"}.
maxon::String ExchangeAnswer(const maxon::String& name);

} // namespace cyclesrender

#endif // CYCLESRENDER_IPR_TESTHOOK_H__
