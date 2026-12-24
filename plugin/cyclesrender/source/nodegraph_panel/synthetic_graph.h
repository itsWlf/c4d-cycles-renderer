// SPDX-License-Identifier: Apache-2.0
// A made-up graph of any size for the node graph panel, kept in memory: what the drawing is measured with
// (panel_measurement.h). Only to be looked at: it refuses every edit.

#ifndef CYCLESRENDER_SYNTHETIC_GRAPH_H__
#define CYCLESRENDER_SYNTHETIC_GRAPH_H__

#include "c4d.h"

#include "graph_model.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// The graph.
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
	virtual maxon::Result<void> Apply(const PanelGraph& graph, const GraphEdit& edit) override { return Refuse(); }
	virtual maxon::Result<void> SetValue(const PanelGraph& graph, const RowRef& row, VALUESTEP step) override { return Refuse(); }
	virtual maxon::Result<void> CancelValue() override { return Refuse(); }
	virtual maxon::Result<void> PressButton(const PanelGraph& graph, const RowRef& row) override { return Refuse(); }
	virtual maxon::Result<void> StoreDisplay(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes) override { return Refuse(); }
	virtual maxon::Result<void> StoreWidth(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes) override { return maxon::OK; }
	virtual maxon::Result<void> SetSolo(const PanelGraph& graph, maxon::Int node) override { return Refuse(); }
	virtual maxon::Result<void> GetAddable(const SOCKET* match, ROWSIDE side, maxon::BaseArray<AddableNode>& nodes) const override { return maxon::OK; }
	virtual maxon::Result<void> AddNode(const PanelGraph& graph, const maxon::String& id, maxon::Float x, maxon::Float y, const RowRef& wireFrom, const maxon::BaseArray<PanelWire>& remove, NodeKeys& made) override { return Refuse(); }
	virtual maxon::Result<void> Duplicate(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes, maxon::Float dx, maxon::Float dy, NodeKeys& made) override { return Refuse(); }
	virtual maxon::Result<void> MakeFolder(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes, NodeKeys& made) override { return Refuse(); }
	virtual maxon::Result<void> DissolveFolder(const PanelGraph& graph, maxon::Int node, NodeKeys& made) override { return Refuse(); }
	virtual void Enter(const PanelGraph& graph, maxon::Int node) override { }
	virtual void Leave(maxon::Int depth) override { }
	virtual maxon::Result<void> Drop(const PanelGraph& graph, const cinema::AtomArray& things, maxon::Float x, maxon::Float y, NodeKeys& made) override { return Refuse(); }

	virtual maxon::Result<void> DropFiles(const PanelGraph& graph, const maxon::BaseArray<maxon::Url>& files, const PictureTarget& target, const maxon::BaseArray<maxon::Vector2d>& places, NodeKeys& made) override { return Refuse(); }

private:
	static maxon::Result<void> Refuse() { return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, "a made-up graph cannot be changed"_s); }

	PanelGraph _graph;	///< the graph as it is now
};

} // namespace cyclesrender

#endif // CYCLESRENDER_SYNTHETIC_GRAPH_H__
