// SPDX-License-Identifier: Apache-2.0
// What the templates of the "Cycles" node space's nodes share when they make a node: those of Blender's nodes
// (cycles_nodespace.cpp) and the OSL Script node's (osl_script_node.cpp).

#ifndef CYCLESRENDER_NODE_PORTS_H__
#define CYCLESRENDER_NODE_PORTS_H__

#include "c4d.h"
#include "maxon/nodesystem.h"
#include "maxon/nodesystem_class.h"

#include "cycles_nodes.h"

namespace cyclesrender
{

/// Whether @p cls is the node space's kind of node system: what a node of the space answers SupportsImpl with.
maxon::Bool IsCyclesNodeSystem(const maxon::nodes::NodeSystemClass& cls);

/// The colour of a node's header, after Blender's node categories (CyclesNode::tag).
maxon::Color GetCyclesTagColor(const maxon::Char* tag);

/// Gives a port the type of a socket's kind (CyclesSocket::kind).
maxon::Result<void> SetCyclesSocketType(const maxon::nodes::MutablePort& port, maxon::Char kind);

/// Adds the outputs of @p node to @p root.
maxon::Result<void> AddCyclesOutputs(const maxon::nodes::MutableRoot& root, const CyclesNode& node, maxon::BaseArray<maxon::nodes::MutablePort>& outputs);

/// Adds the inputs of @p node, each with its default, and tells Cinema 4D that every one of @p outputs depends on it.
/// @param[in,out] order  Where the last port stands; raised by one per port.
/// @param[out] inputs    The ports, when asked for.
maxon::Result<void> AddCyclesInputs(const maxon::nodes::MutableRoot& root, const CyclesNode& node, const maxon::BaseArray<maxon::nodes::MutablePort>& outputs,
	maxon::Int& order, maxon::BaseArray<maxon::nodes::MutablePort>* inputs = nullptr);

/// Adds the settings of @p node: values only, nothing can be wired into them.
maxon::Result<void> AddCyclesSettings(const maxon::nodes::MutableRoot& root, const CyclesNode& node, maxon::Int& order);

} // namespace cyclesrender

#endif // CYCLESRENDER_NODE_PORTS_H__
