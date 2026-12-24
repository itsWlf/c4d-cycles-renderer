// SPDX-License-Identifier: Apache-2.0
// "Import Texture Folders" for a script, through the IPR's test hook (ipr/ipr_testhook.h).

#ifndef CYCLESRENDER_IMPORT_TESTHOOK_H__
#define CYCLESRENDER_IMPORT_TESTHOOK_H__

#include "c4d.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// Runs @p command and answers with JSON text. The commands, behind "textureimport ":
/// - find <folder>: what the names in it give, with the options as they are: {"problem", "skipped", "note", "folders": [{"name", "others",
///   "sets": [{"name", "notes", "maps": [{"map", "file", "size", "space", "directx", "alpha", "frames", "tiles"}]}], "unused": [{"file", "reason"}]}]}.
/// - options <height 0..3> <multiply 0|1> <directx 0|1> <size>: sets the window's options.
/// - drop <path>[|<path>...]: what the window does with a drop of these paths; dropmessage <type> <path>: the same through a drag message handed to
///   the open window (SendDropToImportDialog).
/// - remove <row>, clear, create (the window's button), open, close, state.
/// All but find answer with the state: {"open", "options", "rows": [{"folder", "note", "details", "sets"}], "said", "run": {"made", "failed", "unused",
/// "status", "console"}}.
//----------------------------------------------------------------------------------------
maxon::String TextureImportAnswer(const maxon::String& command);

} // namespace cyclesrender

#endif // CYCLESRENDER_IMPORT_TESTHOOK_H__
