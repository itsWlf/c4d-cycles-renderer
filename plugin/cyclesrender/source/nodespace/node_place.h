// SPDX-License-Identifier: Apache-2.0
// Where the Node Editor draws a node (0.4.0, C1): the one place that knows how the editor keeps a node's place.
//
// THE ATTRIBUTE IS NOT IN THE SDK. The Node Editor keeps a node's place in the node's own attribute "widgetDataBlackBox",
// which no header of the four SDKs and no part of the Python SDK names: a DataDictionary with one entry under the empty Id,
// holding a DataDictionary with one entry under the empty Id, holding the pair ((x, y), width) as
// maxon::Tuple<maxon::Vector2d32, maxon::Float32>. Measured (internal/c1/design.md, section 7; docs/reference/c4d-sdk.md,
// "Placing nodes"): read from graphs a person arranged in Cinema 4D 2024.5, 2026.3 and 2027.0, the same there; places written
// by a script are honoured and left alone by the editor in the three; 2025 not run. Should Maxon change it, a place written
// here is ignored or lost, and the editor arranges the graph itself when it first shows it, as for a graph without places:
// nothing else depends on it. Writing never fails a conversion: a place that cannot be written is not written.

#ifndef CYCLESRENDER_NODE_PLACE_H__
#define CYCLESRENDER_NODE_PLACE_H__

#include "c4d.h"
#include "maxon/graph.h"

namespace cyclesrender
{

/// The one switch: false leaves every place to the Node Editor (SetNodePlace writes nothing).
static const maxon::Bool NODE_PLACES_WRITTEN = true;

/// The width of a node as the editor stores it (its own nodes', measured: 128).
static const maxon::Float NODE_PLACE_WIDTH = 128.0;
/// Columns of the editor's own arrangement are this far apart (measured: 158).
static const maxon::Float NODE_PLACE_COLUMN = 158.0;

/// Sets where the Node Editor draws @p node, in the editor's units (x to the right, y down), inside a transaction of its
/// graph. False when nothing was written: switched off (NODE_PLACES_WRITTEN), or the attribute could not be set.
maxon::Bool SetNodePlace(const maxon::GraphNode& node, maxon::Float x, maxon::Float y);

/// What @p node's place attribute holds, for tests: {"found", "type" (the value's data type), "matches" (it is the type
/// SetNodePlace writes), "x", "y", "width"} as JSON text.
maxon::String DescribeNodePlace(const maxon::GraphNode& node);

} // namespace cyclesrender

#endif // CYCLESRENDER_NODE_PLACE_H__
