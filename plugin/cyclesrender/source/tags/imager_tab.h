// SPDX-License-Identifier: Apache-2.0
// The Imager tab of the Cycles Camera tag: what the Attribute Manager shows of the tag's layers
// (imager_effects.h) and what its menu and buttons do. tags/camera_tag.cpp calls these from the
// tag's own hooks.
//
// The tab, from top to bottom: the switch "Imager"; the menu "Add Effect", which adds a layer of the
// chosen effect on top; the list of layers; and the selected layer's settings: its name, its switch,
// its opacity, for a Custom layer the menu that chooses its effect (imager_menu.h), and the effect's own
// settings as Blender names them, in Blender's panels.
//
// The list is one of two, by version (sdk_compat.h, OWN_LAYER_LIST): the plugin's own widget (imager_list.h),
// or Cinema 4D's item tree, which the field list is made of. Both do the same: a checkbox in front of each
// row switches the layer, a click selects it, a drag moves it, a double click renames it, the Delete key
// removes it, a slider sets its opacity. The menu "Layer" and the buttons Remove, Move Up and Move Down, which
// act on the selected layer, are hidden behind either and still answer a script; they show only where the
// widget could not be registered and there is no item tree.

#ifndef CYCLESRENDER_IMAGER_TAB_H__
#define CYCLESRENDER_IMAGER_TAB_H__

#include "c4d.h"

namespace cyclesrender
{

/// What a tag remembers between the calls that make one change by hand, for its undo steps (SetImagerWidget).
/// Not stored; one per tag.
struct ImagerUndo
{
	maxon::Bool made = false;				///< the Attribute Manager has made an undo step for the command that comes next
	maxon::Int32 dragged = 0;				///< the layer whose opacity slider is being dragged (its step is made), or 0
};

/// The tab's defaults in a new tag: switched on, no layers.
void InitImagerTab(cinema::BaseContainer& data);

/// For GetDDescription, after the resource was loaded: fills the menus and adds every layer's
/// settings; only the selected layer's are shown.
maxon::Bool BuildImagerDescription(const cinema::BaseList2D* tag, cinema::Description* description);

/// For GetDEnabling: false for what is greyed out (everything while the tab's switch is off, a
/// button that can do nothing).
maxon::Bool IsImagerParameterEnabled(const cinema::BaseContainer& data, maxon::Int32 id);

/// For MSG_GETALLASSETS and MSG_MULTI_CLEARSUGGESTEDFOLDER: the files the layers read (a distortion's map; the .blend file
/// of a Custom layer) are assets of the scene. With @p assets they are named there; without, only their names are kept, as
/// after "Save Project with Assets", when they lie with the project and are found there (FindImagerFile).
void HandleImagerFiles(cinema::BaseList2D* tag, cinema::AssetData* assets);

/// For SetDParameter: a value set on the menu "Add Effect" adds a layer, one set on the menu "Effect" of a Custom layer
/// gives it that effect (tags/imager_menu.h), instead of being stored.
/// @return  True when @p id was a menu's (nothing is to be stored then).
maxon::Bool SetImagerMenu(cinema::BaseList2D* tag, maxon::Int32 id, const cinema::GeData& value);

/// For GetDParameter: what the menus and the status line of a Custom layer show, which store nothing.
/// @return  True when @p id was one of theirs.
maxon::Bool GetImagerMenu(const cinema::BaseList2D* tag, maxon::Int32 id, cinema::GeData& value);

/// For MSG_DESCRIPTION_COMMAND: the buttons, a Custom layer's "Read File" among them (it waits for a Blender). One undo step each. True when @p id was a button's.
maxon::Bool RunImagerCommand(cinema::BaseList2D* tag, maxon::Int32 id);

/// For GetDParameter: the value of the plugin's own list (CYCLESCAMERA_IMAGER_WIDGET), a description of the
/// layers (imager_commands.h). In every version, whichever list is shown.
/// @return  True when @p id was the list's.
maxon::Bool GetImagerWidget(const cinema::BaseList2D* tag, maxon::Int32 id, cinema::GeData& value);

/// For SetDParameter: runs the command the plugin's own list, or a script, has set as its value
/// (imager_commands.h); nothing is stored. A command by hand is one undo step, a drag of the slider one in all.
/// @return  True when @p id was the list's.
maxon::Bool SetImagerWidget(cinema::BaseList2D* tag, maxon::Int32 id, const cinema::GeData& value, cinema::DESCFLAGS_SET flags, ImagerUndo& undo);

/// For MSG_DESCRIPTION_INITUNDO: the Attribute Manager makes an undo step before it sets parameter @p id.
void ImagerUndoWasMade(maxon::Int32 id, ImagerUndo& undo);

/// For MSG_ITEMTREE_CALLBACK (where the item tree is the list): what the user did in it. An entry selected, switched, renamed or dragged is taken into the
/// layers; the Delete key removes the selected entries' layers; the opacity column's slider sets the
/// layer's opacity. (docs/reference/c4d-sdk.md has the order in which the list's messages come.)
/// @return  True when the message was answered here.
maxon::Bool HandleImagerList(cinema::BaseList2D* tag, void* message);

/// For SetDParameter, after the value was stored: the list itself was set (the Attribute Manager writes
/// it back when the user changed it): the layers take its switches, its order and its selected entry
/// where they differ. True when @p id was the list's.
maxon::Bool SetImagerList(cinema::BaseList2D* tag, maxon::Int32 id);

/// For MSG_DESCRIPTION_POSTSETPARAMETER: a value was set that changes what the tab shows (the
/// selected layer, a layer's name or switch): has the Attribute Manager build the tab again.
void ImagerParameterWasSet(cinema::BaseList2D* tag, maxon::Int32 id);

} // namespace cyclesrender

#endif // CYCLESRENDER_IMAGER_TAB_H__
