// SPDX-License-Identifier: Apache-2.0
// The plugin's menus: the submenu "Cycles Render" of Cinema 4D's Extensions menu and, since 0.4.0, the menu "Cycles" of the
// main menu bar, both with the same entries (the IPR window, the viewport IPR, a submenu of the material types and the
// convert commands, a submenu of the objects, in the order of the IPR window's menus, and "Create Cycles Proxy", E3); and the
// menu "Cycles" in every view's menu bar, with the viewport IPR, the IPR window (V2) and "Create Cycles Proxy".
//
// Cinema 4D lists every command and object of a plugin by itself in a submenu named after the
// plugin's folder ("cyclesrender"), in an order of its own. The plugin's commands and objects are
// therefore registered with PLUGINFLAG_HIDEPLUGINMENU, which leaves them out of that list only
// (docs/reference/c4d-sdk.md, "The plugin's menus"), and this submenu is put into the Extensions
// menu instead when Cinema 4D builds its menus (C4DPL_BUILDMENU).

#ifndef CYCLESRENDER_PLUGIN_MENU_H__
#define CYCLESRENDER_PLUGIN_MENU_H__

#include "c4d.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// Puts the submenu "Cycles Render" at the end of the Extensions menu, unless a submenu of that
/// title is there already (a menu the user customised and saved with it). Call on C4DPL_BUILDMENU.
/// @return  Whether the submenu was added.
//----------------------------------------------------------------------------------------
cinema::Bool AddPluginMenu();

//----------------------------------------------------------------------------------------
/// Puts the menu "Cycles" into the main menu bar (M_EDITOR), with the entries of the Extensions menu's submenu: after
/// "Extensions" and the plugin menus behind it, before Cinema 4D's next own menu; at the end of a bar without
/// "Extensions". Not when the bar has a "Cycles" already. Call on C4DPL_BUILDMENU. @return Whether it was added.
//----------------------------------------------------------------------------------------
cinema::Bool AddMainMenu();

//----------------------------------------------------------------------------------------
/// Puts the menu "Cycles" at the end of every view's menu bar (M_VIEW_WINDOW): the viewport IPR (its command with its
/// entries), the IPR window and "Create Cycles Proxy". Not when the bar has a "Cycles" already. Call on C4DPL_BUILDMENU. @return Whether it was added.
//----------------------------------------------------------------------------------------
cinema::Bool AddViewMenu();

} // namespace cyclesrender

#endif // CYCLESRENDER_PLUGIN_MENU_H__
