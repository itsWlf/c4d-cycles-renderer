// SPDX-License-Identifier: Apache-2.0
// The window "Cycles Render - Node Graph" and the command that opens it: a dockable panel with a menu, a toolbar and the
// canvas (graph_canvas.h), showing the graph of the active Cycles material.

#ifndef CYCLESRENDER_NODE_GRAPH_DIALOG_H__
#define CYCLESRENDER_NODE_GRAPH_DIALOG_H__

#include "c4d.h"

namespace cyclesrender
{

/// Registers the command "Cycles Node Graph". Called once from PluginStart().
cinema::Bool RegisterNodeGraphCommand();

/// Opens the panel, or brings it to the front.
void OpenNodeGraphDialog();

/// Releases the panel. Called when Cinema 4D shuts down.
void FreeNodeGraphDialog();

/// With the development setting g_cyclesRenderNodeGraphMeasure (a folder): opens the panel, measures and tries it out
/// (panel_measurement.h), writes the results there and quits Cinema 4D. Called when Cinema 4D has started; otherwise nothing.
void StartNodeGraphMeasurement();

} // namespace cyclesrender

#endif // CYCLESRENDER_NODE_GRAPH_DIALOG_H__
