// SPDX-License-Identifier: Apache-2.0
// Development only: edits of the node graph panel for a script without a window, so that a test can see them arrive in the render
// (ipr/ipr_testhook.h).

#ifndef CYCLESRENDER_PANEL_TESTHOOK_H__
#define CYCLESRENDER_PANEL_TESTHOOK_H__

#include "c4d.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// Works on the active document's active material of Cycles nodes, through the panel's own source of graphs (material_graph.h):
///   value whole|first|next <port id> <value> <node title>    stores a value ("r,g,b" for a colour), as one change or as a step of a drag
///   cancel                                                   ends such a drag with Escape
///   wire <node id> <output> <node id> <input>                a wire, the nodes by the end of their paths
///   press <button id> <node title>                           a button of the node ("...command.image.detectframes")
///   drop <file>                                              drops the file on the first node with a picture
///   solo <node title>                                        switches the node's Solo on, or off when it is
/// @return  {"number", "solo", "ms" (what the edit took, with the IPR's step in it)} or {"problem"} as JSON text.
//----------------------------------------------------------------------------------------
maxon::String NodePanelAnswer(const maxon::String& command);

} // namespace cyclesrender

#endif // CYCLESRENDER_PANEL_TESTHOOK_H__
