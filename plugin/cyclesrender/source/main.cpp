// SPDX-License-Identifier: Apache-2.0
// Module entry points of the Cycles Render plugin.
//
// Cinema 4D calls these while it loads and unloads the module. Each plugin hook the module
// provides is registered from PluginStart().
//
// The two that return a value are written with a trailing return type: with the 2024 SDK,
// where cinema:: reads as :: (sdk_compat.h), "cinema::Bool cinema::PluginStart()" would read as
// the one name ::Bool::PluginStart.

#include "c4d.h"
#include "c4d_plugin.h"
#include "c4d_resource.h"

#include "ids.h"
#include "materials/baked_files.h"
#include "ipr/ipr_add.h"
#include "ipr/ipr_controller.h"
#include "ipr/ipr_dialog.h"
#include "ipr/ipr_scenehook.h"
#include "ipr/ipr_testhook.h"
#include "ipr/viewport_ipr.h"
#include "lights/light_object.h"
#include "lights/light_tag.h"
#include "nodegraph_panel/node_graph_dialog.h"
#include "objects/environment_object.h"
#include "objects/fog_object.h"
#include "objects/proxy_command.h"
#include "objects/proxy_object.h"
#include "objects/splat_object.h"
#include "objects/scatter_object.h"
#include "plugin_menu.h"
#include "prefs/prefs_page.h"
#include "prefs/settings.h"
#include "scene/blend_saver.h"
#include "scene/crs_loader.h"
#include "scene/lens_simulation.h"
#include "scene/scene_dump.h"
#include "scene/volume_export.h"
#include "session/selftest.h"
#include "tags/camera_tag.h"
#include "tags/imager_list.h"
#include "tags/object_tag.h"
#include "texture_import/import_dialog.h"
#include "materials/convert_command.h"
#include "materials/cycles_material.h"
#include "materials/material_preview.h"
#include "materials/preset_material.h"
#include "sdk_compat.h"
#include "version.h"
#include "videopost/cycles_videopost.h"

// Registers every hook of the plugin. Only the renderer is essential: without it the module
// reports failure and Cinema 4D unloads it. Any other hook that cannot be registered is named
// in the console and the rest of the plugin keeps working.
auto cinema::PluginStart() -> cinema::Bool
{
	if (!cyclesrender::RegisterCyclesVideoPost())
	{
		ApplicationOutput("Cycles Render: could not register the renderer (id @).", cyclesrender::ID_CYCLES_VIDEOPOST);
		return false;
	}
	if (!cyclesrender::RegisterPreferencesPage())
		ApplicationOutput("Cycles Render: could not register the Preferences page (id @).", cyclesrender::ID_PREFERENCES);
	if (!cyclesrender::RegisterObjectTag())
		ApplicationOutput("Cycles Render: could not register the Cycles Object tag (id @).", cyclesrender::ID_OBJECT_TAG);
	if (!cyclesrender::RegisterCameraTag())
		ApplicationOutput("Cycles Render: could not register the Cycles Camera tag (id @).", cyclesrender::ID_CAMERA_TAG);
	// Without it the Imager tab shows its layers in Cinema 4D's own list (2027) or in the menu "Layer" (tags/imager_tab.cpp).
	if (!cyclesrender::RegisterImagerList())
		ApplicationOutput("Cycles Render: could not register the Imager tab's list of layers (id @).", cyclesrender::ID_IMAGER_LIST_GUI);
	if (!cyclesrender::RegisterLightObject())
		ApplicationOutput("Cycles Render: could not register the Cycles Light object (id @).", cyclesrender::ID_LIGHT_OBJECT);
	if (!cyclesrender::RegisterLightTag())
		ApplicationOutput("Cycles Render: could not register the Cycles Light tag (id @).", cyclesrender::ID_LIGHT_TAG);
	if (!cyclesrender::RegisterFogObject())
		ApplicationOutput("Cycles Render: could not register the Cycles Fog object (id @).", cyclesrender::ID_FOG_OBJECT);
	if (!cyclesrender::RegisterEnvironmentObject())
		ApplicationOutput("Cycles Render: could not register the Cycles Environment object (id @).", cyclesrender::ID_ENVIRONMENT_OBJECT);
	if (!cyclesrender::RegisterScatterObject())
		ApplicationOutput("Cycles Render: could not register the Cycles Scatter object (id @).", cyclesrender::ID_SCATTER_OBJECT);
	if (!cyclesrender::RegisterProxyObject())
		ApplicationOutput("Cycles Render: could not register the Cycles Proxy object (id @).", cyclesrender::ID_PROXY_OBJECT);
	if (!cyclesrender::RegisterSplatObject())
		ApplicationOutput("Cycles Render: could not register the Cycles Splat object (id @).", cyclesrender::ID_SPLAT_OBJECT);
	if (!cyclesrender::RegisterCyclesMaterial())
		ApplicationOutput("Cycles Render: could not register the Cycles Material command (id @).", cyclesrender::ID_CYCLES_MATERIAL);
	if (!cyclesrender::RegisterCyclesWorldMaterial())
		ApplicationOutput("Cycles Render: could not register the Cycles World Material command (id @).", cyclesrender::ID_CYCLES_WORLD_MATERIAL);
	if (!cyclesrender::RegisterConvertCommands())
		ApplicationOutput("Cycles Render: could not register the convert commands (ids @, @, @ and @).", cyclesrender::ID_CONVERT_TO_CYCLES_MATERIAL,
			cyclesrender::ID_CONVERT_TO_REDSHIFT_MATERIAL, cyclesrender::ID_CONVERT_TO_OCTANE_MATERIAL, cyclesrender::ID_CONVERT_TO_STANDARD_NODE_MATERIAL);
	if (!cyclesrender::RegisterPresetMaterial())
		ApplicationOutput("Cycles Render: could not register the Cycles Preset Material (id @).", cyclesrender::ID_PRESET_MATERIAL);
	if (!cyclesrender::RegisterImportCommand())
		ApplicationOutput("Cycles Render: could not register the Import Texture Folders command (id @).", cyclesrender::ID_IMPORT_TEXTURE_FOLDERS);
	if (!cyclesrender::RegisterIprCommand())
		ApplicationOutput("Cycles Render: could not register the IPR command.");
	if (!cyclesrender::RegisterNodeGraphCommand())
		ApplicationOutput("Cycles Render: could not register the Cycles Node Graph command (id @).", cyclesrender::ID_NODE_GRAPH_COMMAND);
	// The viewport IPR is not part of a released build (prefs/settings.h, IsViewportIprAvailable): without its command
	// the menus leave its entry out (plugin_menu.h).
	if (cyclesrender::IsViewportIprAvailable() && !cyclesrender::RegisterViewportIprCommand())
		ApplicationOutput("Cycles Render: could not register the Viewport IPR command (id @).", cyclesrender::ID_VIEWPORT_IPR_COMMAND);
	if (!cyclesrender::RegisterBlendSaver())
		ApplicationOutput("Cycles Render: could not register the scene saver \"Blender (*.blend)\" of File > Export (id @).", cyclesrender::ID_BLEND_SAVER);
	if (!cyclesrender::RegisterCrsLoader())
		ApplicationOutput("Cycles Render: could not register the scene loader \"Cycles Render Scene (*.crs)\" of File > Open (id @).", cyclesrender::ID_CRS_LOADER);
	if (!cyclesrender::RegisterCreateProxyCommand())
		ApplicationOutput("Cycles Render: could not register the command \"Create Cycles Proxy\" (id @).", cyclesrender::ID_CREATE_PROXY_COMMAND);
	if (!cyclesrender::RegisterCameraCommand())
		ApplicationOutput("Cycles Render: could not register the Cycles Camera command (id @).", cyclesrender::ID_CAMERA_COMMAND);
	// Without the hook no evaluation inside a modal loop is followed (ipr/ipr_scenehook.h): the meshes of
	// parametric objects and deformers arrive when the drag has ended, lights and the camera when a frame
	// happens to arrive during it (the frame thread's call still sends those) or at its end.
	if (!cyclesrender::RegisterIprSceneHook())
		ApplicationOutput("Cycles Render: could not register the IPR's scene hook (id @); values dragged in the Attribute Manager are not followed step by step in the IPR and may arrive only when the drag ends.", cyclesrender::ID_IPR_SCENE_HOOK);
	if (!cyclesrender::RegisterBakedFilesWatch())
		ApplicationOutput("Cycles Render: could not register the watch over closed documents; baked textures stay until Cinema 4D quits.");
	// Names the Cinema 4D version this build is for: several builds can sit side by side in one
	// plugin folder, and Cinema 4D loads the one that matches it (docs/reference/c4d-sdk.md).
	ApplicationOutput("Cycles Render @ for Cinema 4D @: module loaded (renderer id @).", maxon::String(CYCLESRENDER_VERSION), CYCLESRENDER_C4D_YEAR,
		cyclesrender::ID_CYCLES_VIDEOPOST);
	return true;
}

// Ends everything that runs on its own: windows, threads and the Blender processes the plugin
// started. Called at C4DPL_ENDACTIVITY, where the SDK asks for it (c4d_plugin.h: in PluginEnd() other plugins' resources
// may be gone already), and again from PluginEnd(), for a Cinema 4D that ends without that message: every call finds
// nothing left to do the second time.
// The order matters: the window uses the workers freed after it.
// For the IPR's scene hook, which may run on a thread that evaluates a document at this very moment:
// with the window gone it finds no modal loop to follow (IsIprInModalLoop), so no new call enters the
// controller; one that entered before is waited for by IprController::Free(), which deletes last.
static void EndActivity()
{
	cyclesrender::FreeIprDialog();
	cyclesrender::FreeNodeGraphDialog();
	cyclesrender::FreeConvertOptionsDialog();
	cyclesrender::FreeImportDialog();
	cyclesrender::FreeAddedCameraSwitches();
	cyclesrender::FreeMaterialPreviews();
	// Ends the IPR's worker thread, its frame thread and its Blender.
	cyclesrender::IprController::Free();
	// The final render's Blender kept for tests (g_cyclesRenderKeepBlender), if any.
	cyclesrender::FreeKeptFinalBlender();
}

void cinema::PluginEnd()
{
	EndActivity();
	// Last, once no Blender the plugin started runs any more.
	cyclesrender::FreeBakedFiles();
	cyclesrender::FreeVolumeFiles();
	// The texts of the lens simulation's shaders (scene/lens_simulation.h).
	cyclesrender::FreeLensShaders();
}

auto cinema::PluginMessage(cinema::Int32 id, void* data) -> cinema::Bool
{
	switch (id)
	{
		case C4DPL_INIT_SYS:
		{
			// The resource system must be up before any plugin of this module can register.
			return cinema::g_resource.Init();
		}
		case C4DPL_BUILDMENU:
		{
			// The plugin's commands and objects are hidden from the list Cinema 4D makes by itself; they
			// are listed in a submenu of the plugin's own (plugin_menu.h).
			cyclesrender::AddPluginMenu();
			// The menu "Cycles" of the main menu bar, as other renderers have one, and of every view's menu bar (0.4.0).
			cyclesrender::AddMainMenu();
			cyclesrender::AddViewMenu();
			return true;
		}
		case C4DPL_COMMANDLINEARGS:
		{
			// "-cyclesrender-convert <in.crs> <out.c4d>": a Cycles Render Scene converted without a window (scene/crs_loader.h).
			return cyclesrender::HandleConvertCommandLine(static_cast<cinema::C4DPL_CommandLineArgs*>(data));
		}
		case C4DPL_ENDACTIVITY:
		{
			// The viewport IPR's bitmaps, before Cinema 4D's drawing ends: one drawn and still alive when Cinema 4D 2027 quit
			// crashed it (ipr/viewport_picture.h).
			cyclesrender::FreeViewportIpr();
			// The files the plugin wrote stay until PluginEnd(): documents are still open here.
			EndActivity();
			return true;
		}
		case C4DPL_STARTACTIVITY:
		{
			// All plugins are registered and the preferences are loaded: a first start without a
			// Blender chosen looks for one, so that rendering works without any setting up.
			cyclesrender::DetectBlenderOnFirstStart();
			// Baked textures a crashed session left behind; the preferences folder is known now.
			cyclesrender::RemoveBakedFilesOfEarlierSessions();
			// And the .vdb files of volumes (scene/volume_export.h).
			cyclesrender::RemoveVolumeFilesOfEarlierSessions();
			return true;
		}
		case C4DPL_PROGRAM_STARTED:
		{
			// Development only: with its setting the node graph panel is opened and measured.
			cyclesrender::StartNodeGraphMeasurement();
			return true;
		}
		case cyclesrender::ID_CYCLES_VIDEOPOST:
		{
			// Development hook: tests send this message. With g_cyclesRenderIprTest set it runs an IPR
			// command; with g_cyclesRenderDumpFile set it lists what the exporter finds in the active
			// document; otherwise it runs the session self-test.
			if (cyclesrender::RunIprTestCommand())
				return true;
			if (cyclesrender::IsSceneDumpRequested())
				return cyclesrender::DumpActiveDocument();
			return cyclesrender::RunSessionSelfTest();
		}
	}
	return false;
}
