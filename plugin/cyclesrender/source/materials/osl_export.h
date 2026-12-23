// SPDX-License-Identifier: Apache-2.0
// Writes the script of an OSL Script node into Blender's node graph (nodespace/osl_script.h). Its sockets are written like any
// other node's (cycles_node_material.cpp), by the entry its interface gives.

#ifndef CYCLESRENDER_OSL_EXPORT_H__
#define CYCLESRENDER_OSL_EXPORT_H__

#include "c4d.h"
#include "maxon/graph.h"

namespace cyclesrender
{

class MaterialExporter;
class NodeGraph;

/// Gives the node @p index of @p graph the script of the OSL Script node @p node, or names in the console why it has none. In
/// Eevee, which has no OSL, the node is named and written without its script.
maxon::Result<void> WriteOslScript(MaterialExporter& exporter, NodeGraph& graph, maxon::Int index, const maxon::GraphNode& node, const maxon::String& materialName);

/// The file a script's parameter names, as text for the script: found as a picture's, or empty.
maxon::Result<maxon::String> OslFileValue(MaterialExporter& exporter, const maxon::Url& url, const maxon::String& materialName, const maxon::Char* parameter);

} // namespace cyclesrender

#endif // CYCLESRENDER_OSL_EXPORT_H__
