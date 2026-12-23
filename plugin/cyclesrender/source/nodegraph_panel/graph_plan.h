// SPDX-License-Identifier: Apache-2.0
// Which wires a gesture of the node graph panel changes: worked out on the graph as it was read (graph_model.h), before
// anything is edited, so that the canvas can show it during the drag and refuse what cannot be. Nothing here draws, asks
// for the mouse or edits.
//
// Nothing is remembered about how a node came into a line: what it is taken out of is computed from the wires it has now.

#ifndef CYCLESRENDER_GRAPH_PLAN_H__
#define CYCLESRENDER_GRAPH_PLAN_H__

#include "c4d.h"

#include "graph_model.h"

namespace cyclesrender
{

/// The wires a gesture takes out and puts in.
struct WirePlan
{
	maxon::BaseArray<PanelWire> remove;
	maxon::BaseArray<PanelWire> add;

	maxon::Bool IsEmpty() const { return remove.IsEmpty() && add.IsEmpty(); }
	void Reset() { remove.Reset(); add.Reset(); }
};

/// Whether a row may be the end of a wire that is moved by the arrow keys (false: it is not in sight).
using RowFilter = maxon::Delegate<maxon::Bool(const RowRef& row)>;

/// The wires of @p graph after @p plan.
maxon::Result<void> GetWiresAfter(const PanelGraph& graph, const WirePlan& plan, maxon::BaseArray<PanelWire>& wires);

//----------------------------------------------------------------------------------------
/// The row of @p node on @p side that a wire from (or to) a socket of the kind @p socket fits best: one of the same kind and
/// without a wire, then one that converts without a wire, then the same with a wire. From the top down. NOTOK: none.
//----------------------------------------------------------------------------------------
maxon::Int FindFittingRow(const PanelGraph& graph, maxon::Int node, ROWSIDE side, SOCKET socket);

//----------------------------------------------------------------------------------------
/// The rows @p from, in their order, wired to one node (all on one side of their nodes). Into inputs: the first to @p target,
/// each next one to the next row below it that takes it and has no wire. Into an output @p target: all of them.
//----------------------------------------------------------------------------------------
maxon::Result<void> PlanDrop(const PanelGraph& graph, const maxon::BaseArray<RowRef>& from, const RowRef& target, WirePlan& plan);

//----------------------------------------------------------------------------------------
/// The selected values @p rows wired with each other ("Connect"): each input, in the order of the selection, takes the first
/// output among them that fits and is not used yet, else one that is; never one of its own node.
//----------------------------------------------------------------------------------------
maxon::Result<void> PlanConnect(const PanelGraph& graph, const maxon::BaseArray<RowRef>& rows, WirePlan& plan);

//----------------------------------------------------------------------------------------
/// @p nodes taken out of the line they are in: every node they fed gets what came into them, through the first wired input
/// of a kind that suits; their other wires to the rest of the graph go. The wires among them stay.
//----------------------------------------------------------------------------------------
maxon::Result<void> PlanTakeOut(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes, WirePlan& plan);

//----------------------------------------------------------------------------------------
/// @p nodes put into @p wire, a wire of the graph as PlanTakeOut() leaves it: taken out of where they are (the inputs the
/// line does not use keep their wires), then the wire runs through them.
/// @return  False, with an empty plan, without a way through or when it would close a loop. True with an empty plan: the wire is
///          the one they are in already.
//----------------------------------------------------------------------------------------
maxon::Result<maxon::Bool> PlanInsert(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes, const PanelWire& wire, WirePlan& plan);

//----------------------------------------------------------------------------------------
/// The arrow keys: the other end of every wire of @p rows one row up (@p direction -1) or down (1) on its node, passing over
/// rows it does not fit, that hold another wire, or that @p usable refuses.
//----------------------------------------------------------------------------------------
maxon::Result<void> PlanStep(const PanelGraph& graph, const maxon::BaseArray<RowRef>& rows, maxon::Int direction, const RowFilter& usable, WirePlan& plan);

/// Takes out of @p plan what would close a loop in the graph after it. How many wires those were.
maxon::Result<maxon::Int> RemoveLoops(const PanelGraph& graph, WirePlan& plan);

} // namespace cyclesrender

#endif // CYCLESRENDER_GRAPH_PLAN_H__
