// SPDX-License-Identifier: Apache-2.0
// The window "Import Texture Folders" (0.5.0) and the command that opens it: a list of folders, to be dropped on it or chosen, what was found
// in each, the options, and the button that makes the materials (import_run.h).

#ifndef CYCLESRENDER_IMPORT_DIALOG_H__
#define CYCLESRENDER_IMPORT_DIALOG_H__

#include "c4d.h"

namespace cyclesrender
{

/// Registers the command "Import Texture Folders..." (ID_IMPORT_TEXTURE_FOLDERS). Called once from PluginStart().
cinema::Bool RegisterImportCommand();

/// Opens the window, or brings it to the front. It does not wait: folders are dragged into it from outside.
maxon::Bool OpenImportDialog();

/// Closes the window; the list stays.
void CloseImportDialog();

/// Deletes the window and the list at the plugin's end.
void FreeImportDialog();

/// Shows the list and the options in the window as they are now, when it is open: after a script changed them.
void UpdateImportDialog();

//----------------------------------------------------------------------------------------
/// For tests: hands the window a drag message made here, as Cinema 4D would at the end of a drag from the Explorer: the type is
/// @p type (DRAGTYPE_...) and the data @p path. What Cinema 4D itself sends is only known from a real drag.
/// @return  What the window's handler answered; false as well when there is no window.
//----------------------------------------------------------------------------------------
maxon::Bool SendDropToImportDialog(cinema::Int32 type, const maxon::String& path);

} // namespace cyclesrender

#endif // CYCLESRENDER_IMPORT_DIALOG_H__
