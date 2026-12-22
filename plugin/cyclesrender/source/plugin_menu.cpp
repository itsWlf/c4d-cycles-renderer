// SPDX-License-Identifier: Apache-2.0
// The plugin's three menus: in the Extensions menu, the main menu bar and the views' menu bars (plugin_menu.h).

#include "c4d.h"
#include "c4d_resource.h"
#include "gui.h"
#include "c4d_symbols.h"

#include "ids.h"
#include "materials/convert_command.h"
#include "plugin_menu.h"

namespace cyclesrender
{

// A menu entry that runs the command or makes the object registered under @p id; Cinema 4D shows
// its registered name and icon, and leaves the entry out when no plugin of that id is there.
static void AddCommand(cinema::BaseContainer& menu, cinema::Int32 id)
{
	menu.InsData(cinema::MENURESOURCE_COMMAND, FormatString("PLUGIN_CMD_@", id));
}

// The title of a submenu entry of @p menu at @p index; empty for anything else.
static maxon::String SubmenuTitle(const cinema::BaseContainer& menu, cinema::Int32 index)
{
	const cinema::GeData* const value = menu.GetIndexData(index);
	if (menu.GetIndexId(index) != cinema::MENURESOURCE_SUBMENU || !value || !value->GetContainer())
		return maxon::String();
	return value->GetContainer()->GetString(cinema::MENURESOURCE_SUBTITLE);
}

// Whether @p menu has a submenu titled @p title at its top: a menu built before (C4DPL_BUILDMENU comes more than once), or
// one the user customised and saved with it.
static maxon::Bool HasSubmenu(const cinema::BaseContainer& menu, const maxon::String& title)
{
	for (cinema::Int32 index = 0; menu.GetIndexId(index) != NOTOK; ++index)
	{
		if (SubmenuTitle(menu, index) == title)
			return true;
	}
	return false;
}

// The one list of the plugin's commands and objects, for the Extensions menu's submenu and the main menu's "Cycles", so that
// the two cannot drift apart: the IPR window, the viewport IPR (0.4.0), the node graph panel (0.5.0), then the material types with the convert
// commands, and the objects, in the order of the IPR window's menus, and below a line "Create Cycles Proxy" (0.4.0).
static cinema::BaseContainer PluginMenu(const maxon::String& title)
{
	cinema::BaseContainer materials;
	materials.InsData(cinema::MENURESOURCE_SUBTITLE, cinema::GeLoadString(IDS_MENU_MATERIALS));
	AddCommand(materials, ID_CYCLES_MATERIAL);
	AddCommand(materials, ID_CYCLES_WORLD_MATERIAL);
	// Only there while it is switched on for development (materials/native_material.h).
	if (cinema::FindPlugin(ID_NATIVE_MATERIAL, cinema::PLUGINTYPE::COMMAND))
		AddCommand(materials, ID_NATIVE_MATERIAL);

	// The convert commands (0.4.0), below a line: those registered, in their order (convert_command.h), so that the
	// commands converting the other way appear here once they are registered.
	maxon::Bool line = false;
	for (const cinema::Int32 id : GetConvertCommandIds())
	{
		if (!cinema::FindPlugin(id, cinema::PLUGINTYPE::COMMAND))
			continue;
		if (!line)
			materials.InsData(cinema::MENURESOURCE_SEPARATOR, true);
		line = true;
		AddCommand(materials, id);
	}

	// In the order of the IPR window's menu "Objects" (ipr/ipr_dialog.cpp).
	cinema::BaseContainer objects;
	objects.InsData(cinema::MENURESOURCE_SUBTITLE, cinema::GeLoadString(IDS_MENU_OBJECTS));
	AddCommand(objects, ID_CAMERA_COMMAND);
	AddCommand(objects, ID_LIGHT_OBJECT);
	AddCommand(objects, ID_ENVIRONMENT_OBJECT);
	AddCommand(objects, ID_FOG_OBJECT);
	AddCommand(objects, ID_SCATTER_OBJECT);
	AddCommand(objects, ID_PROXY_OBJECT);
	AddCommand(objects, ID_SPLAT_OBJECT);

	cinema::BaseContainer menu;
	menu.InsData(cinema::MENURESOURCE_SUBTITLE, title);
	AddCommand(menu, ID_IPR_COMMAND);
	// Only there while the viewport IPR is available (not in a released build: prefs/settings.h, IsViewportIprAvailable).
	if (cinema::FindPlugin(ID_VIEWPORT_IPR_COMMAND, cinema::PLUGINTYPE::COMMAND))
		AddCommand(menu, ID_VIEWPORT_IPR_COMMAND);
	AddCommand(menu, ID_NODE_GRAPH_COMMAND);
	menu.InsData(cinema::MENURESOURCE_SEPARATOR, true);
	menu.InsData(cinema::MENURESOURCE_SUBMENU, materials);
	menu.InsData(cinema::MENURESOURCE_SUBMENU, objects);
	menu.InsData(cinema::MENURESOURCE_SEPARATOR, true);
	AddCommand(menu, ID_CREATE_PROXY_COMMAND);
	return menu;
}

cinema::Bool AddPluginMenu()
{
	// Cinema 4D's own menu, which a plugin extends while the menus are built (the SDK's way: the
	// GeData it hands out is const, the container in it is Cinema 4D's and meant to be changed).
	const cinema::GeData* const found = cinema::SearchPluginMenuResource("IDS_EDITOR_PIPELINE"_s);
	cinema::BaseContainer* const extensions = found ? const_cast<cinema::BaseContainer*>(found->GetContainer()) : nullptr;
	if (!extensions)
		return false;
	const maxon::String title = cinema::GeLoadString(IDS_CYCLESRENDER_NAME);
	if (HasSubmenu(*extensions, title))
		return false;
	extensions->InsData(cinema::MENURESOURCE_SUBMENU, PluginMenu(title));
	return true;
}

cinema::Bool AddMainMenu()
{
	cinema::BaseContainer* const bar = cinema::GetMenuResource("M_EDITOR"_s);
	const maxon::String title = cinema::GeLoadString(IDS_MENU_CYCLES);
	if (!bar || HasSubmenu(*bar, title))
		return false;
	// After "Extensions" and after the menus other plugins put behind it (a renderer's), before Cinema 4D's next own menu
	// ("Window"): Cinema 4D's own menus are titled by a resource name (IDS_...), a plugin's by its text.
	const cinema::GeData* after = nullptr;
	maxon::Bool behindExtensions = false;
	for (cinema::Int32 index = 0; bar->GetIndexId(index) != NOTOK; ++index)
	{
		const maxon::String name = SubmenuTitle(*bar, index);
		if (name == "IDS_EDITOR_PIPELINE"_s)
			behindExtensions = true;
		else if (behindExtensions && (name.IsEmpty() || name.StartsWith("IDS_"_s)))
			break;
		if (behindExtensions)
			after = bar->GetIndexData(index);
	}
	// (Without "Extensions" in the bar, a layout's own main menu: at its end.)
	if (after)
		bar->InsDataAfter(cinema::MENURESOURCE_SUBMENU, PluginMenu(title), after);
	else
		bar->InsData(cinema::MENURESOURCE_SUBMENU, PluginMenu(title));
	return true;
}

cinema::Bool AddViewMenu()
{
	cinema::BaseContainer* const bar = cinema::GetMenuResource("M_VIEW_WINDOW"_s);
	const maxon::String title = cinema::GeLoadString(IDS_MENU_CYCLES);
	if (!bar || HasSubmenu(*bar, title))
		return false;
	cinema::BaseContainer menu;
	menu.InsData(cinema::MENURESOURCE_SUBTITLE, title);
	// The viewport IPR first, with a line below it, while it is available (not in a released build: prefs/settings.h,
	// IsViewportIprAvailable; its command is then not registered).
	if (cinema::FindPlugin(ID_VIEWPORT_IPR_COMMAND, cinema::PLUGINTYPE::COMMAND))
	{
		AddCommand(menu, ID_VIEWPORT_IPR_COMMAND);
		menu.InsData(cinema::MENURESOURCE_SEPARATOR, true);
	}
	AddCommand(menu, ID_IPR_COMMAND);
	// The selection as a Cycles Proxy (0.4.0), as in the main menu's "Cycles".
	menu.InsData(cinema::MENURESOURCE_SEPARATOR, true);
	AddCommand(menu, ID_CREATE_PROXY_COMMAND);
	bar->InsData(cinema::MENURESOURCE_SUBMENU, menu);
	return true;
}

} // namespace cyclesrender
