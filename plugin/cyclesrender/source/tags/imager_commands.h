// SPDX-License-Identifier: Apache-2.0
// The two texts the Imager's list of layers and the Cycles Camera tag speak to each other in, through the
// tag's parameter CYCLESCAMERA_IMAGER_WIDGET: reading it gives the layers' description, setting it runs a
// command. A script can do both, and does then exactly what a click in the list does.
//
// The description, one line for the list and one per layer, the top layer first, separated by a line feed:
//     layers <selected>
//     <layer> <switch> <opacity> <engine> <name>
// <selected> and <layer> are layer numbers (<selected> 0 when there is none), <switch> 0 or 1, <opacity> 0 to 1,
// <engine> an IMAGERLAYER_ENGINE_... number. <name> is the rest of the line: it may hold spaces, and a
// backslash, line feed or carriage return in it is written \\, \n or \r, so no name can look like a line.
//
// The commands (a layer is named by its number, never by its place, and every value is the wanted state, not a
// change of it, so that a command run twice does nothing the second time):
//     select <layer>
//     switch <layer> <0 or 1>
//     opacity <layer> <0 to 1> [drag]   with "drag" one step of a slider's drag that goes on (for the undo step)
//     move <layer> <place>          the place it has afterwards, 0 the top; selects the layer too
//     rename <layer> <name>         everything after the second space, as it is
//     remove <layer>

#ifndef CYCLESRENDER_IMAGER_COMMANDS_H__
#define CYCLESRENDER_IMAGER_COMMANDS_H__

#include "c4d.h"

namespace cyclesrender
{

/// One layer as the list shows it.
struct ImagerListRow
{
	maxon::Int32 layer = 0;				///< its number
	maxon::Bool enabled = true;		///< its switch
	maxon::Float opacity = 1.0;		///< 0 to 1
	maxon::Int32 engine = 0;			///< IMAGERLAYER_ENGINE_...
	maxon::String name;						///< its name, or the effect's when it has none
};

/// What the list shows.
struct ImagerListValue
{
	maxon::Int32 selected = 0;							///< the selected layer's number, 0 for none
	maxon::BaseArray<ImagerListRow> rows;		///< the layers, the top one first
};

/// What a command does.
enum class IMAGERCOMMAND
{
	SELECT = 0,
	SWITCH = 1,
	OPACITY = 2,
	MOVE = 3,
	RENAME = 4,
	REMOVE = 5
} MAXON_ENUM_LIST(IMAGERCOMMAND);

/// A command, taken apart.
struct ImagerCommand
{
	IMAGERCOMMAND kind = IMAGERCOMMAND::SELECT;	///< what to do
	maxon::Int32 layer = 0;											///< the layer's number
	maxon::Float number = 0.0;									///< the switch, the opacity or the place
	maxon::String name;													///< RENAME: the new name
	maxon::Bool dragging = false;								///< OPACITY: a step of a drag that goes on
};

/// The list as the description text.
maxon::String WriteImagerList(const ImagerListValue& list);

/// Whether @p text is a description (by its first word), not a command.
maxon::Bool IsImagerListText(const maxon::String& text);

/// Takes a description text apart. An error when it is none; @p list is then of no use.
maxon::Result<void> ReadImagerList(const maxon::String& text, ImagerListValue& list);

/// A command as its text.
maxon::String WriteImagerCommand(const ImagerCommand& command);

/// Takes a command's text apart. An error, with a sentence for the console, when it is none.
maxon::Result<ImagerCommand> ReadImagerCommand(const maxon::String& text);

/// " (Cycles)" or " (Eevee)" behind the name of a layer that applies in one engine only; else nothing.
maxon::String ImagerEngineNote(maxon::Int32 engine);

} // namespace cyclesrender

#endif // CYCLESRENDER_IMAGER_COMMANDS_H__
