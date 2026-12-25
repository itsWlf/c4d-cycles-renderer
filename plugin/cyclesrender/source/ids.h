// SPDX-License-Identifier: Apache-2.0
// Plugin IDs of the Cycles Render module.
//
// Every hook a plugin registers with Cinema 4D needs an ID that is unique among all plugins of
// its type, and IDs are issued to a developer at developers.maxon.net: never invent one. All
// IDs below are issued. A fork that is published under another name needs IDs of its own,
// because two plugins with the same ID cannot be loaded together.
//
// What Cinema 4D allows to share an ID (both found by trying):
// - IDs are kept per plugin type, so hooks without a description (parameter page) may reuse an
//   ID that another plugin type has: the IPR command and the core message share the renderer's.
// - Two hooks that each have a description cannot share one: registered under the renderer's
//   ID, the Preferences page showed the renderer's settings.

#ifndef CYCLESRENDER_IDS_H__
#define CYCLESRENDER_IDS_H__

#include "c4d.h"

namespace cyclesrender
{

/// The renderer (VideoPostData). Stored in scene files as the render engine, and the key of
/// the plugin's own settings in Cinema 4D's preferences.
static const cinema::Int32 ID_CYCLES_VIDEOPOST = 1073816;

/// The command that opens the IPR window. A command plugin, so it can share the renderer's ID.
/// (The command that starts the IPR in a view has an id of its own: ID_VIEWPORT_IPR_COMMAND below.)
static const cinema::Int32 ID_IPR_COMMAND = ID_CYCLES_VIDEOPOST;

/// The core message the frame watcher thread sends to the IPR window when a frame has
/// arrived. Core messages are a namespace of their own, so the renderer's ID serves.
static const cinema::Int32 ID_CORE_MESSAGE = ID_CYCLES_VIDEOPOST;

/// The message plugin that watches Cinema 4D's document list to delete the baked textures of
/// closed documents (materials/baked_files.h). A message plugin has no description and is the
/// first of its type with this number, so the renderer's ID serves.
static const cinema::Int32 ID_BAKED_FILES_WATCH = ID_CYCLES_VIDEOPOST;

/// The Preferences page.
static const cinema::Int32 ID_PREFERENCES = 1073900;

/// The "Cycles Object" tag. Stored in scene files.
static const cinema::Int32 ID_OBJECT_TAG = 1073899;

/// The command "Cycles Material", which makes a new material of Cycles nodes. (Issued for a
/// material type of its own; Cinema 4D lets only its own material type carry a node graph, so
/// the ID serves the command: materials/cycles_material.h.)
static const cinema::Int32 ID_CYCLES_MATERIAL = 1073908;

/// The command "Cycles World Material": a material of Cycles nodes set up as a world, for the Cycles
/// Environment's Material type (materials/cycles_material.h).
static const cinema::Int32 ID_CYCLES_WORLD_MATERIAL = 1074759;

/// The "Cycles Preset Material": tabs of settings instead of nodes (materials/preset_material.h; 0.5.0).
/// Stored in scene files. The command that makes one is registered with the same number. (The number was issued
/// for the Cycles Native Material, which no release offered and the preset material replaced; 1073918, issued for that
/// material's timer, is the number of an icon now: ICON_TRACE_FAR_SHADOW_ON.)
static const cinema::Int32 ID_PRESET_MATERIAL = 1073916;

/// The "Cycles Camera" tag: depth of field and lens settings of a Blender camera, on a camera
/// (tags/camera_tag.h). Stored in scene files.
static const cinema::Int32 ID_CAMERA_TAG = 1073985;

/// The "Cycles Light" tag: Blender's light settings, on one of Cinema 4D's lights
/// (lights/light_tag.h). Stored in scene files.
static const cinema::Int32 ID_LIGHT_TAG = 1073986;
/// The "Cycles Light" object: a light with Blender's own types and settings
/// (lights/light_object.h). Stored in scene files.
static const cinema::Int32 ID_LIGHT_OBJECT = 1073987;
/// The "Cycles Fog" object: a box that renders as a volume (objects/fog_object.h). Stored in scene files.
static const cinema::Int32 ID_FOG_OBJECT = 1073988;
/// The "Cycles Environment" object: the world's colour, sky texture or HDRI (objects/environment_object.h).
/// Stored in scene files.
static const cinema::Int32 ID_ENVIRONMENT_OBJECT = 1074730;
/// The "Cycles Scatter" object: scatters the objects below it over a surface, with MoGraph's effectors
/// (objects/scatter_object.h). Stored in scene files.
static const cinema::Int32 ID_SCATTER_OBJECT = 1074728;

/// The "Cycles Proxy" object: shows a Blender file, linked, at its place (objects/proxy_object.h).
/// Stored in scene files.
static const cinema::Int32 ID_PROXY_OBJECT = 1074729;

/// The "Cycles Splat" object (objects/splat_object.h): names a Gaussian splat file (.ply, .spz, .splat), which
/// Blender 5.3 and newer render at the object's place. Stored in scene files.
static const cinema::Int32 ID_SPLAT_OBJECT = 1075995;

/// The command "Cycles Camera": adds a camera with a Cycles Camera tag, as the IPR window's menu
/// "Objects" does (ipr/ipr_add.h). Listed in the plugin's submenu of the Extensions menu
/// (plugin_menu.h).
static const cinema::Int32 ID_CAMERA_COMMAND = 1074797;

/// The scene saver "Blender (*.blend)" of Cinema 4D's File > Export (scene/blend_saver.h): the document as a .blend
/// file, written by a Blender of its own. It has a description of its own (its options, res/description/
/// fcyclesblendexport), so it cannot share an id with another hook that has one.
static const cinema::Int32 ID_BLEND_SAVER = 1075613;

/// The four convert commands (materials/convert_command.h): each a command of its own, so that each can have a shortcut
/// and a place in a palette (commands are one plugin type: two cannot share an id). The menus list those that are registered (GetConvertCommandIds).
/// "Convert to Cycles Material": the materials selected in the Material Manager (Standard, Redshift, Standard node and Octane
/// materials) each converted to a new material of Cycles nodes beside it.
static const cinema::Int32 ID_CONVERT_TO_CYCLES_MATERIAL = 1075614;
/// "Convert to Redshift Material": the selected materials of Cycles nodes each converted to a Redshift node material beside it
/// (materials/convert_from_cycles.h, redshift_writer.h).
static const cinema::Int32 ID_CONVERT_TO_REDSHIFT_MATERIAL = 1075615;
/// "Convert to Octane Material": the selected materials of Cycles nodes each converted to Octane materials beside it (an OpenPBR, or a
/// Mix material and its parts) (materials/convert_from_cycles.h, octane_writer.h).
static const cinema::Int32 ID_CONVERT_TO_OCTANE_MATERIAL = 1075616;
/// "Convert to Standard Node Material": a material of Cycles nodes converted to a node material of Cinema 4D's Standard node
/// space.
static const cinema::Int32 ID_CONVERT_TO_STANDARD_NODE_MATERIAL = 1075617;

/// The command "Viewport IPR" (0.4.0; ipr/viewport_ipr.h): starts the IPR in the view it is called for (the active
/// view), or stops it there; its submenu holds pause, the engine, the pass and "Show in Window" as entries of the same id
/// (CommandData::GetSubContainer), which need none of their own. In the menu "Cycles" of every view's menu bar, the Extensions
/// menu's "Cycles Render" submenu and the IPR window's menu "Viewport". Registered only while the viewport IPR is available
/// (prefs/settings.h, IsViewportIprAvailable: not in a released build).
static const cinema::Int32 ID_VIEWPORT_IPR_COMMAND = 1075933;

/// The command "Create Cycles Proxy" (0.4.0; objects/proxy_command.h): the selected objects, with what is below them and the
/// materials they use, written into a .blend file by a Blender of its own, and a Cycles Proxy linked to that file put where they
/// were, the originals switched off, in one undo step. In the menus "Cycles" (main menu bar, views' menu bar), the Extensions
/// menu's "Cycles Render" submenu and the IPR window's File menu.
static const cinema::Int32 ID_CREATE_PROXY_COMMAND = 1075943;

/// The scene loader "Cycles Render Scene (*.crs)" (0.4.0; scene/crs_loader.h): Cinema 4D's File > Open and Merge open the
/// file Blender's File > Export > "Cycles Render Scene (.crs)" writes (protocol/protocol.md, "A Cycles Render Scene file") and
/// build the document from it. For the loader only. It has no description (no options).
static const cinema::Int32 ID_CRS_LOADER = 1075944;

/// The scene hook that tells the IPR the document was evaluated during a modal loop
/// (ipr/ipr_scenehook.h), and since 0.4.0 draws the IPR's picture into a view (ipr/viewport_picture.h).
/// Stored in every scene file saved with the plugin, which is why it has a number of its own and does not
/// share the renderer's.
static const cinema::Int32 ID_IPR_SCENE_HOOK = 1074340;

/// The custom GUI that shows the Imager tab's layers as a list (0.5.0; tags/imager_list.h). A custom GUI's id is
/// also that of an installed library, so it shares none. Not stored in scene files: the entry it belongs to is made
/// at run time.
static const cinema::Int32 ID_IMAGER_LIST_GUI = 1076828;

/// The command that opens the node graph panel (nodegraph_panel/node_graph_dialog.h). Commands are one
/// plugin type and the IPR's command has the renderer's ID, so this one has its own. Also the panel's place in a
/// layout.
static const cinema::Int32 ID_NODE_GRAPH_COMMAND = 1076832;

/// The command "Import Texture Folders..." (0.5.0; texture_import/import_dialog.h): opens the window that makes materials of Cycles nodes from folders of
/// pictures. A command, so it has a number of its own; also the window's place in a layout, and the key of its options in Cinema 4D's
/// preferences.
static const cinema::Int32 ID_IMPORT_TEXTURE_FOLDERS = 1076968;

/// The pictures of a switch in the Cycles Object tag's trace sets list (0.5.0; tcyclesobject.res names them by number). Icons are a
/// namespace of their own (measured in 2024: neither number was an icon before), in which every command, tag and object with an icon
/// has its own number; these two issued numbers belong to nothing with an icon: 1073918 was issued for a timer that is gone, the other
/// is the scene hook's.
static const cinema::Int32 ICON_TRACE_FAR_SHADOW_ON = 1073918;
static const cinema::Int32 ICON_TRACE_FAR_SHADOW_OFF = ID_IPR_SCENE_HOOK;

} // namespace cyclesrender

#endif // CYCLESRENDER_IDS_H__
