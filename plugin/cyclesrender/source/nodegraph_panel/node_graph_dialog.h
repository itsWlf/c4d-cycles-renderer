// SPDX-License-Identifier: Apache-2.0
// The window "Cycles Render - Node Graph" and the command that opens it: a dockable panel with a menu, a toolbar and the
// canvas (graph_canvas.h), showing the graph of the active Cycles material.

#ifndef CYCLESRENDER_NODE_GRAPH_DIALOG_H__
#define CYCLESRENDER_NODE_GRAPH_DIALOG_H__

#include "c4d.h"
#include "maxon/nodesgraph.h"

/// The command behind the button "Open Node Graph" on a Cycles material (open_command.cpp; tools/make_nodes.py).
#define CYCLES_COMMAND_OPEN_PANEL "com.wolfnimations.cyclesrender.command.nodegraph.open"

namespace cyclesrender
{

/// Registers the command "Cycles Node Graph". Called once from PluginStart().
cinema::Bool RegisterNodeGraphCommand();

/// Opens the panel, or brings it to the front.
void OpenNodeGraphDialog();

/// Runs the button's command for the material of @p graph as pressing it does: a script cannot press it.
maxon::Result<maxon::Bool> PressOpenButton(const maxon::nodes::NodesGraphModelRef& graph);

/// Releases the panel. Called when Cinema 4D shuts down.
void FreeNodeGraphDialog();

/// With the development setting g_cyclesRenderNodeGraphMeasure (a folder): opens the panel, measures and tries it out
/// (panel_measurement.h), writes the results there and quits Cinema 4D. Called when Cinema 4D has started; otherwise nothing.
void StartNodeGraphMeasurement();

} // namespace cyclesrender

#endif // CYCLESRENDER_NODE_GRAPH_DIALOG_H__
