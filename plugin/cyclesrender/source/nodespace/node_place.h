// SPDX-License-Identifier: Apache-2.0
// Where the Node Editor draws a node (0.4.0): the one place that knows how the editor keeps a node's place.
//
// THE ATTRIBUTE IS NOT IN THE SDK. The Node Editor keeps a node's place in the node's own attribute "widgetDataBlackBox",
// which no header of the four SDKs and no part of the Python SDK names: a DataDictionary with one entry, holding a DataDictionary
// with one entry, holding the pair ((x, y), width) as maxon::Tuple<maxon::Vector2d32, maxon::Float32>. The entries' ids are
// net.maxon.mvp.serializationV2_1.blackbox.node and ...data.node (measured in 2024.5.1, 2026-12-22; docs/reference/c4d-sdk.md,
// "Placing nodes"); until then this file wrote them under the empty Id, which that editor passes over: it arranged the graph anew
// and overwrote the places. Both are written now, which it leaves alone. 2025 to 2027 not run with it. Should Maxon change it, a place written
// here is ignored or lost, and the editor arranges the graph itself when it first shows it, as for a graph without places:
// nothing else depends on it. Writing never fails a conversion: a place that cannot be written is not written.

#ifndef CYCLESRENDER_NODE_PLACE_H__
#define CYCLESRENDER_NODE_PLACE_H__

#include "c4d.h"
#include "maxon/graph.h"

namespace cyclesrender
{

/// The width of a node as the editor stores it (its own nodes', measured: 128).
static const maxon::Float NODE_PLACE_WIDTH = 128.0;
/// Columns of the editor's own arrangement are this far apart (measured: 158). PlaceNodesInColumns() leaves twice that gap
/// between its columns (188), so that the wires between them can be told apart.
static const maxon::Float NODE_PLACE_COLUMN = 158.0;

/// The height of a node's title in the editor's units, and of each port it shows (estimates for placing; the editor
/// draws each node at its own height).
static const maxon::Float NODE_PLACE_HEADER = 48.0;
static const maxon::Float NODE_PLACE_PORT = 22.0;

/// Sets where the Node Editor draws @p node, in the editor's units (x to the right, y down), inside a transaction of its
/// graph. @p width is how wide it draws the node (measured: it draws any width it is given); 0 leaves the one it has. False when nothing was written: the node is invalid, or the attribute could not be set.
maxon::Bool SetNodePlace(const maxon::GraphNode& node, maxon::Float x, maxon::Float y, maxon::Float width = 0.0);

/// Reads where the Node Editor draws @p node. False when it holds no place the editor would know: it has never shown the node.
maxon::Bool GetNodePlace(const maxon::GraphNode& node, maxon::Float& x, maxon::Float& y, maxon::Float* width = nullptr);

/// A node to place with PlaceNodesInColumns(): the node made (invalid: not placed), and how high the editor draws it.
struct ColumnNode
{
	maxon::GraphNode node;
	maxon::Float height = NODE_PLACE_HEADER;
};

/// A wire between two ColumnNodes (their indices): @p from feeds the input of @p to that is @p toRow ports below its title.
struct ColumnWire
{
	maxon::Int from = NOTOK;
	maxon::Int to = NOTOK;
	maxon::Int toRow = 0;
};

//----------------------------------------------------------------------------------------
/// Places a graph's nodes in columns (0.4.0, for every node space a conversion writes): columns by the longest way to
/// @p output (its end node, in the last column, at x = 0); in a column the nodes in the order of what they feed (the consumer's
/// place, then the input's row), so that wires cross little; nodes that feed nothing in a row below. Inside a transaction of the
/// nodes' graph. Knows nothing of a node space: the caller gives each node's height.
//----------------------------------------------------------------------------------------
maxon::Result<void> PlaceNodesInColumns(const maxon::BaseArray<ColumnNode>& nodes, const maxon::BaseArray<ColumnWire>& wires, maxon::Int output);

/// What @p node's place attribute holds, for tests: {"found", "type" (the value's data type), "matches" (it is the type
/// SetNodePlace writes), "x", "y", "width"} as JSON text.
maxon::String DescribeNodePlace(const maxon::GraphNode& node);

} // namespace cyclesrender

#endif // CYCLESRENDER_NODE_PLACE_H__
