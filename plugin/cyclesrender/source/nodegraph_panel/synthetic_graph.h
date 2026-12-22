// SPDX-License-Identifier: Apache-2.0
// A made-up graph of any size for the node graph panel, kept in memory: what the drawing is measured with
// (panel_measurement.h) and the gestures are tried on without a material.

#ifndef CYCLESRENDER_SYNTHETIC_GRAPH_H__
#define CYCLESRENDER_SYNTHETIC_GRAPH_H__

#include "c4d.h"

#include "graph_model.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// The graph. Its edits change only the memory and are no undo steps.
//----------------------------------------------------------------------------------------
class SyntheticGraph : public GraphSource
{
	MAXON_DISALLOW_COPY_AND_ASSIGN(SyntheticGraph);

public:
	SyntheticGraph() { }

	/// Makes @p nodes nodes like the ones of a real material, in columns, and @p wires wires between neighbouring columns. The same
	/// numbers give the same graph.
	maxon::Result<void> Make(maxon::Int nodes, maxon::Int wires);

	virtual maxon::Result<void> Load(PanelGraph& graph) override;
	virtual maxon::Bool HasChanged() const override { return false; }
	virtual maxon::Result<void> MoveNodes(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes) override;
	virtual maxon::Result<void> SetValue(const PanelGraph& graph, const RowRef& row) override;
	virtual maxon::Result<void> ChangeWires(const PanelGraph& graph, const maxon::BaseArray<PanelWire>& remove, const maxon::BaseArray<PanelWire>& add) override;
	virtual maxon::Result<void> GetAddable(const SOCKET* match, ROWSIDE side, maxon::BaseArray<AddableNode>& nodes) const override;
	virtual maxon::Result<void> AddNode(const PanelGraph& graph, const maxon::String& id, maxon::Float x, maxon::Float y, const RowRef& wireFrom, const maxon::BaseArray<PanelWire>& remove) override;

private:
	PanelGraph _graph;	///< the graph as it is now
};

} // namespace cyclesrender

#endif // CYCLESRENDER_SYNTHETIC_GRAPH_H__
