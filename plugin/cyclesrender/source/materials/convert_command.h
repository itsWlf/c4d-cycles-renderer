// SPDX-License-Identifier: Apache-2.0
// The convert commands (0.4.0): "Convert to Cycles Material" converts the materials selected in the Material Manager,
// each beside its original, in one undo step (materials/convert_material.h does one material); "Convert to Redshift Material"
// converts the selected materials of Cycles nodes the other way (materials/convert_from_cycles.h). Each has the option "Replace
// on Objects" (the command's options dialog, the cog beside its menu entry), which points the texture tags of each original at
// its conversion, remembered for each command apart. Pictures a conversion made (baked shaders) are copied into the "tex"
// folder beside the document, or a folder the user chooses for a document never saved. "Convert to Octane Material" and the
// command that converts to the Standard node space work as the one to Redshift does. The menus list every id of
// GetConvertCommandIds() that is registered.

#ifndef CYCLESRENDER_CONVERT_COMMAND_H__
#define CYCLESRENDER_CONVERT_COMMAND_H__

#include "c4d.h"

#include "../ids.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// The convert commands in the order of the menus (ids.h): to a Cycles material, then to Redshift, Octane and the Standard node
/// material. A menu lists those registered (cinema::FindPlugin), so a command registered later appears there by itself
/// (plugin_menu.cpp, ipr/ipr_dialog.cpp).
//----------------------------------------------------------------------------------------
maxon::Block<const cinema::Int32> GetConvertCommandIds();

/// Registers "Convert to Cycles Material" (ID_CONVERT_TO_CYCLES_MATERIAL), "Convert to Redshift Material"
/// (ID_CONVERT_TO_REDSHIFT_MATERIAL), "Convert to Octane Material" (ID_CONVERT_TO_OCTANE_MATERIAL) and the command that converts
/// to a Standard node material (ID_CONVERT_TO_STANDARD_NODE_MATERIAL); those to Redshift and Octane are greyed while their
/// renderer is not loaded. Called once from PluginStart(). False when one could not be registered.
cinema::Bool RegisterConvertCommands();

/// The option "Replace on Objects" of the command @p command, as its options dialog last left it: kept in Cinema 4D's
/// preferences (GetWorldPluginData of the command's id, key CONVERT_OPTION_REPLACE_ON_OBJECTS), off until chosen. Each command
/// keeps its own (convert_command.cpp, SettingsId, says why and is the one place to change it).
static const cinema::Int32 CONVERT_OPTION_REPLACE_ON_OBJECTS = 1000;
maxon::Bool GetConvertReplaceOnObjects(cinema::Int32 command = ID_CONVERT_TO_CYCLES_MATERIAL);

//----------------------------------------------------------------------------------------
/// What one run of the command did: for its status line, its console lines, and the tests (the test hook's "convertlast").
//----------------------------------------------------------------------------------------
struct ConvertRun
{
	cinema::Int32 command = 0;                     ///< the command that ran (ids.h)
	maxon::BaseArray<maxon::String> made;          ///< the names of the materials made, in the order of the originals
	maxon::Int converted = 0;                      ///< materials made
	maxon::Int withNotes = 0;                      ///< of them with lines in the console
	maxon::Int passedCycles = 0;                   ///< passed over: of Cycles nodes already
	maxon::Int passedNotLoaded = 0;                ///< passed over: Redshift's or Octane's while that plugin is not loaded
	maxon::Int passedOther = 0;                    ///< passed over: a kind that cannot be converted
	maxon::Int passedNotCycles = 0;                ///< passed over by a command that converts from Cycles nodes: not of Cycles nodes
	maxon::Int passedWorld = 0;                    ///< passed over by such a command: a world material of Cycles nodes
	maxon::Int failed = 0;                         ///< could not be made (nothing would reach its output, or an error)
	maxon::Int tags = 0;                           ///< texture tags pointed at a conversion ("Replace on Objects")
	maxon::Int filesCopied = 0;                    ///< pictures copied into the folder that keeps them
	maxon::Int filesReused = 0;                    ///< pictures found there already, of an earlier conversion
	maxon::Int questions = 0;                      ///< times the user was asked for a folder (at most once per run)
	maxon::String folder;                          ///< the folder that keeps the pictures, or empty
	maxon::Bool replace = false;                   ///< "Replace on Objects" was on
	maxon::String status;                          ///< the status line
	maxon::BaseArray<maxon::String> console;       ///< the console's lines, without the "Cycles Render: " in front
};

/// The last run of the command in this Cinema 4D; for tests.
const ConvertRun& GetLastConvertRun();

/// What the folder question of a run answers for a document never saved. ASK opens Cinema 4D's folder dialog; the others are
/// for tests, which must never open a dialog (the test hook's "convertfolder").
enum class CONVERTFOLDER
{
	ASK,
	FOLDER,   ///< the folder given
	REFUSE    ///< as if the dialog was cancelled
} MAXON_ENUM_LIST(CONVERTFOLDER);
void SetConvertFolderAnswer(CONVERTFOLDER answer, const maxon::String& folder);

/// Opens the options dialog of the command @p command as a window that does not wait (for a screenshot; the command opens it
/// modal), or closes it.
/// @return  Whether it is open afterwards.
maxon::Bool ShowConvertOptionsDialog(maxon::Bool show, cinema::Int32 command = ID_CONVERT_TO_CYCLES_MATERIAL);
/// Closes and frees that window; when the plugin is unloaded.
void FreeConvertOptionsDialog();

} // namespace cyclesrender

#endif // CYCLESRENDER_CONVERT_COMMAND_H__
